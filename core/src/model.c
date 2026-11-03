/* ML 导出模型的推理：多层感知机、局面特征、f(H) 曲线。
 *
 * MLP 文件（小端）：
 *   "NBMLP1\0\0" | u32 层数 L | u32 维度[L+1] | f32 输入均值[d0] | f32 输入标准差[d0]
 *   | 每层 f32 W[out][in], f32 b[out] | f32 输出缩放, f32 输出偏置
 * 隐藏层用 ReLU，最后一层线性；输出 = raw·缩放 + 偏置。
 */
#include "nb_internal.h"

#define MLP_MAX_LAYERS 8
#define MLP_MAX_DIM 512

struct nb_mlp {
    int layers;
    int dims[MLP_MAX_LAYERS + 1];
    float *mean, *std;
    float *w[MLP_MAX_LAYERS], *b[MLP_MAX_LAYERS];
    float out_scale, out_bias;
    float *blob;
};

static int rd(const unsigned char **p, const unsigned char *end, void *dst, size_t n) {
    if ((size_t)(end - *p) < n) return 0;
    memcpy(dst, *p, n);
    *p += n;
    return 1;
}

nb_mlp *nb_mlp_from_memory(const void *data, size_t size) {
    if (!data || size < 20) return NULL;
    const unsigned char *p = (const unsigned char *)data, *end = p + size;
    char magic[8];
    if (!rd(&p, end, magic, 8) || memcmp(magic, "NBMLP1\0\0", 8) != 0) return NULL;
    uint32_t L;
    if (!rd(&p, end, &L, 4) || L < 1 || L > MLP_MAX_LAYERS) return NULL;
    nb_mlp *m = (nb_mlp *)nb_xcalloc(1, sizeof(nb_mlp));
    m->layers = (int)L;
    size_t total = 0;
    for (uint32_t i = 0; i <= L; i++) {
        uint32_t v;
        if (!rd(&p, end, &v, 4) || v < 1 || v > MLP_MAX_DIM) {
            free(m);
            return NULL;
        }
        m->dims[i] = (int)v;
    }
    if (m->dims[L] != 1) { free(m); return NULL; }
    total += 2 * (size_t)m->dims[0];
    for (int i = 0; i < m->layers; i++) total += (size_t)m->dims[i] * m->dims[i + 1] + m->dims[i + 1];
    total += 2;
    m->blob = (float *)nb_xmalloc(total * sizeof(float));
    if (!rd(&p, end, m->blob, total * sizeof(float))) {
        free(m->blob);
        free(m);
        return NULL;
    }
    if (p != end) { nb_mlp_free(m); return NULL; }
    for (size_t i = 0; i < total; i++)
        if (!isfinite(m->blob[i])) { nb_mlp_free(m); return NULL; }
    for (int i = 0; i < m->dims[0]; i++)
        if (m->blob[m->dims[0] + i] <= 0) { nb_mlp_free(m); return NULL; }
    float *q = m->blob;
    m->mean = q;
    q += m->dims[0];
    m->std = q;
    q += m->dims[0];
    for (int i = 0; i < m->layers; i++) {
        m->w[i] = q;
        q += (size_t)m->dims[i] * m->dims[i + 1];
        m->b[i] = q;
        q += m->dims[i + 1];
    }
    m->out_scale = q[0];
    m->out_bias = q[1];
    return m;
}

nb_mlp *nb_mlp_load(const char *path) {
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (sz <= 0) {
        fclose(f);
        return NULL;
    }
    void *buf = nb_xmalloc((size_t)sz);
    size_t got = fread(buf, 1, (size_t)sz, f);
    fclose(f);
    nb_mlp *m = got == (size_t)sz ? nb_mlp_from_memory(buf, (size_t)sz) : NULL;
    free(buf);
    return m;
}

void nb_mlp_free(nb_mlp *m) {
    if (!m) return;
    free(m->blob);
    free(m);
}

int nb_mlp_inputs(const nb_mlp *m) { return m->dims[0]; }

float nb_mlp_eval(const nb_mlp *m, const float *x) {
    float a[MLP_MAX_DIM], b[MLP_MAX_DIM];
    for (int i = 0; i < m->dims[0]; i++) a[i] = (x[i] - m->mean[i]) / fmaxf(m->std[i], 1e-6f);
    float *in = a, *out = b;
    for (int l = 0; l < m->layers; l++) {
        int ni = m->dims[l], no = m->dims[l + 1];
        const float *w = m->w[l];
        for (int o = 0; o < no; o++) {
            float s = m->b[l][o];
            const float *row = w + (size_t)o * ni;
            for (int i = 0; i < ni; i++) s += row[i] * in[i];
            out[o] = (l + 1 < m->layers && s < 0) ? 0 : s;
        }
        float *t = in;
        in = out;
        out = t;
    }
    return in[0] * m->out_scale + m->out_bias;
}

/* ---------------------------------------------------------------- 局面特征 φ(S) */

static int cmp_u32(const void *a, const void *b) {
    uint32_t x = *(const uint32_t *)a, y = *(const uint32_t *)b;
    return x < y ? -1 : x > y;
}

int nb_features(const nb_dict *d, const uint32_t *cands, uint32_t n, int rows_used, float *out) {
    memset(out, 0, NB_FEATURES * sizeof(float));
    int len = d->len;
    if (n == 0) return NB_FEATURES;
    double ln = log2((double)n);
    out[0] = (float)(ln / 20.0);
    out[1] = n == 1;
    out[2] = n == 2;
    out[3] = n <= 4;
    out[4] = n <= 16;
    out[5] = (float)rows_used / 6.0f;

    uint32_t pos[NB_MAX_LEN][NB_SYMBOLS];
    uint32_t pres[NB_SYMBOLS];
    memset(pos, 0, sizeof(pos));
    memset(pres, 0, sizeof(pres));
    uint64_t ops = 0, divs = 0;
    for (uint32_t k = 0; k < n; k++) {
        const uint8_t *s = nb_dsyms(d, cands[k]);
        unsigned seen = 0;
        for (int i = 0; i < len; i++) {
            pos[i][s[i]]++;
            seen |= 1u << s[i];
            if (s[i] >= NB_SYM_PLUS && s[i] <= NB_SYM_DIVIDE) ops++;
        }
        for (int c = 0; c < NB_SYMBOLS; c++)
            if (seen & (1u << c)) pres[c]++;
        if (seen & (1u << NB_SYM_DIVIDE)) divs++;
    }
    int solved = 0;
    double maxfrac_sum = 0;
    for (int i = 0; i < len; i++) {
        double H = 0;
        uint32_t mx = 0;
        for (int c = 0; c < NB_SYMBOLS; c++) {
            uint32_t h = pos[i][c];
            if (!h) continue;
            double p = (double)h / n;
            H -= p * log2(p);
            if (h > mx) mx = h;
        }
        out[6 + i] = (float)(H / log2(15.0));
        if (H < 1e-12) solved++;
        maxfrac_sum += (double)mx / n;
        out[16 + i] = (float)pos[i][NB_SYM_EQUALS] / (float)n;
    }
    for (int c = 0; c < NB_SYMBOLS; c++) out[26 + c] = (float)pres[c] / (float)n;

    /* 不同等价类所占比例 */
    uint32_t *tmp = (uint32_t *)nb_xmalloc((size_t)n * sizeof(uint32_t));
    for (uint32_t k = 0; k < n; k++) tmp[k] = d->cls[cands[k]];
    qsort(tmp, n, sizeof(uint32_t), cmp_u32);
    uint32_t distinct = 0;
    for (uint32_t k = 0; k < n; k++)
        if (k == 0 || tmp[k] != tmp[k - 1]) distinct++;
    free(tmp);
    out[41] = (float)distinct / (float)n;
    out[42] = (float)((double)ops / n / 4.0);
    out[43] = (float)((double)divs / n);
    out[44] = (float)solved / (float)len;
    out[45] = (float)len / 10.0f;
    out[46] = (float)(maxfrac_sum / len);
    out[47] = (float)(ln * ln / 400.0);
    return NB_FEATURES;
}

/* ---------------------------------------------------------------- f(H) 曲线 */

void nb_curve_default(nb_curve *c) {
    /* 初始估计（ML-1 会用模拟数据重新拟合）：x = log2(候选数)，y = 还需猜测次数（含最后一次） */
    static const float X[] = {0, 1, 2, 3, 4, 6, 8, 10, 12, 14, 17, 21};
    static const float Y[] = {1.0f, 1.5f, 1.85f, 2.05f, 2.2f, 2.42f, 2.6f, 2.78f, 2.92f, 3.05f, 3.25f, 3.5f};
    c->points = (int)(sizeof(X) / sizeof(X[0]));
    for (int i = 0; i < c->points; i++) {
        c->x[i] = X[i];
        c->y[i] = Y[i];
    }
}

int nb_curve_load(nb_curve *c, const char *path) {
    FILE *f = fopen(path, "r");
    if (!f) return NB_E_IO;
    nb_curve t;
    t.points = 0;
    char line[256];
    while (fgets(line, sizeof line, f)) {
        if (line[0] == '#') continue;
        float x, y;
        if (sscanf(line, "%f %f", &x, &y) == 2 && t.points < 64) {
            if (!isfinite(x) || !isfinite(y) || x < 0 || y < 1) { fclose(f); return NB_E_FORMAT; }
            t.x[t.points] = x;
            t.y[t.points] = y;
            t.points++;
        }
    }
    fclose(f);
    if (t.points < 2) return NB_E_FORMAT;
    for (int i = 1; i < t.points; i++)
        if (t.x[i] <= t.x[i - 1] || t.y[i] < t.y[i - 1]) return NB_E_FORMAT;
    *c = t;
    return NB_OK;
}

float nb_curve_eval_log(const nb_curve *c, double x) {
    if (x <= c->x[0]) return c->y[0];
    int n = c->points;
    if (x >= c->x[n - 1]) {
        double slope = (c->y[n - 1] - c->y[n - 2]) / (c->x[n - 1] - c->x[n - 2]);
        return (float)(c->y[n - 1] + slope * (x - c->x[n - 1]));
    }
    int i = 1;
    while (c->x[i] < x) i++;
    double t = (x - c->x[i - 1]) / (c->x[i] - c->x[i - 1]);
    return (float)(c->y[i - 1] + t * (c->y[i] - c->y[i - 1]));
}

float nb_curve_eval(const nb_curve *c, double n) {
    if (n <= 1) return 1.0f;
    return nb_curve_eval_log(c, log2(n));
}
