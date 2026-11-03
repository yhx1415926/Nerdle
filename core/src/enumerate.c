/* 等式枚举器（也是 E9 约束生成）。
 *
 * 按等号位置 L 分组；左侧从左到右放数字与运算符，用精确有理数（约分的 int64 分子/分母）
 * 维护“已完成各项之和 s”和“当前项 t”。最后一个数不逐个枚举，而是按右侧目标值直接反解，
 * 因此 10 格全集只需不到 1 秒。所有中间量都是互不重叠的数字段之积，长度 ≤ 10 时不会溢出 int64。
 */
#include "nb_internal.h"

typedef struct {
    int len, L, R;
    unsigned rules;
    uint16_t allowed[NB_MAX_LEN];
    uint8_t min_count[NB_SYMBOLS], max_count[NB_SYMBOLS];
    int has_counts;
    int64_t vlo, vhi;
    uint8_t buf[NB_MAX_LEN];
    nb_emit_fn cb;
    void *ctx;
    size_t count;
    int stop;
} gen_t;

void nb_constraints_init(nb_constraints *c, int len) {
    memset(c, 0, sizeof(*c));
    c->len = len;
    for (int i = 0; i < NB_MAX_LEN; i++) c->allowed[i] = (uint16_t)((1u << NB_SYMBOLS) - 1);
    for (int s = 0; s < NB_SYMBOLS; s++) c->max_count[s] = (uint8_t)len;
}

void nb_constraints_add(nb_constraints *c, const uint8_t *guess, nb_fb fb) {
    uint8_t col[NB_MAX_LEN];
    uint8_t gp[NB_SYMBOLS] = {0}, black[NB_SYMBOLS] = {0};
    nb_fb_decode(fb, c->len, col);
    for (int i = 0; i < c->len; i++) {
        int s = guess[i];
        if (col[i] == NB_GREEN) {
            c->allowed[i] = (uint16_t)(1u << s);
            gp[s]++;
        } else {
            c->allowed[i] &= (uint16_t)~(1u << s);
            if (col[i] == NB_PURPLE) gp[s]++;
            else black[s] = 1;
        }
    }
    for (int s = 0; s < NB_SYMBOLS; s++) {
        if (gp[s] > c->min_count[s]) c->min_count[s] = gp[s];
        if (black[s] && gp[s] < c->max_count[s]) c->max_count[s] = gp[s];
    }
}

int nb_constraints_match(const nb_constraints *c, const uint8_t *syms) {
    uint8_t cnt[NB_SYMBOLS] = {0};
    for (int i = 0; i < c->len; i++) {
        if (!(c->allowed[i] & (1u << syms[i]))) return 0;
        cnt[syms[i]]++;
    }
    for (int s = 0; s < NB_SYMBOLS; s++)
        if (cnt[s] < c->min_count[s] || cnt[s] > c->max_count[s]) return 0;
    return 1;
}

/* 把恰好 d 位的 n 写到 buf[pos..]，并检查位置约束。 */
static int put_digits(gen_t *g, int pos, int64_t n, int d) {
    for (int k = d - 1; k >= 0; k--) {
        int dig = (int)(n % 10);
        n /= 10;
        if (!(g->allowed[pos + k] & (1u << dig))) return 0;
        g->buf[pos + k] = (uint8_t)dig;
    }
    return 1;
}

static void emit(gen_t *g, int p0, int64_t n, int d, int64_t v) {
    if (!put_digits(g, p0, n, d)) return;
    g->buf[g->L] = NB_SYM_EQUALS;
    if (!put_digits(g, g->L + 1, v, g->R)) return;
    if (g->has_counts) {
        uint8_t cnt[NB_SYMBOLS] = {0};
        for (int i = 0; i < g->len; i++) cnt[g->buf[i]]++;
        for (int s = 0; s < NB_SYMBOLS; s++)
            if (cnt[s] < g->min_count[s] || cnt[s] > g->max_count[s]) return;
    }
    g->count++;
    if (g->cb && g->cb(g->ctx, g->buf, g->len)) g->stop = 1;
}

static void norm(int64_t *n, int64_t *d) {
    int64_t q = nb_gcd64(*n, *d);
    if (q > 1) {
        *n /= q;
        *d /= q;
    }
    if (*d < 0) {
        *n = -*n;
        *d = -*d;
    }
}

static int64_t num_lo(const gen_t *g, int d) {
    if (d == 1) return (g->rules & NB_RULE_ALLOW_LONE_ZERO) ? 0 : 1;
    return nb_p10[d - 1];
}

/* 运算符在 pos，最后一个数占 pos+1 .. L-1：按目标值反解。 */
static void last_number(gen_t *g, int pos, int op, int64_t sn, int64_t sd, int64_t tn, int64_t td) {
    int p0 = pos + 1, d = g->L - p0;
    int64_t nlo = num_lo(g, d), nhi = nb_p10[d] - 1;
    int64_t vlo = g->vlo, vhi = g->vhi;
    if (op == NB_SYM_PLUS || op == NB_SYM_MINUS) {
        int64_t bn = sn * td + tn * sd, bd = sd * td;
        norm(&bn, &bd);
        if (bd != 1) return; /* s+t 非整数时加减一个整数不可能得到整数 */
        int64_t lo, hi;
        if (op == NB_SYM_PLUS) {
            lo = vlo - bn > nlo ? vlo - bn : nlo;
            hi = vhi - bn < nhi ? vhi - bn : nhi;
        } else {
            lo = bn - vhi > nlo ? bn - vhi : nlo;
            hi = bn - vlo < nhi ? bn - vlo : nhi;
        }
        for (int64_t n = lo; n <= hi && !g->stop; n++) emit(g, p0, n, d, op == NB_SYM_PLUS ? bn + n : bn - n);
        return;
    }
    if (nhi - nlo <= vhi - vlo) {
        for (int64_t n = nlo; n <= nhi && !g->stop; n++) {
            int64_t x, y;
            if (op == NB_SYM_TIMES) {
                x = tn * n;
                y = td;
            } else {
                if (n == 0) continue;
                x = tn;
                y = td * n;
            }
            int64_t vn = sn * y + x * sd, vd = sd * y;
            if (vd < 0) {
                vn = -vn;
                vd = -vd;
            }
            if (vn % vd) continue;
            int64_t v = vn / vd;
            if (v >= vlo && v <= vhi) emit(g, p0, n, d, v);
        }
    } else {
        for (int64_t v = vlo; v <= vhi && !g->stop; v++) {
            int64_t rn = v * sd - sn; /* t∘n = rn/sd */
            int64_t num, den;
            if (op == NB_SYM_TIMES) { /* tn·n/td = rn/sd → n = rn·td/(sd·tn) */
                num = rn * td;
                den = sd * tn;
            } else { /* tn/(td·n) = rn/sd → n = tn·sd/(td·rn) */
                if (rn == 0) continue;
                num = tn * sd;
                den = td * rn;
            }
            if (den == 0 || num % den) continue;
            int64_t n = num / den;
            if (n >= nlo && n <= nhi) emit(g, p0, n, d, v);
        }
    }
}

static void after_number(gen_t *g, int pos, int64_t sn, int64_t sd, int64_t tn, int64_t td);

/* 在 p0 起放一个 d 位数（非最后一个），对每个取值继续。op 为它前面的运算符，-1 表示首个数。 */
static void place_number(gen_t *g, int p0, int d, int op, int64_t sn, int64_t sd, int64_t tn, int64_t td) {
    uint8_t list[NB_MAX_LEN][10];
    int lc[NB_MAX_LEN], idx[NB_MAX_LEN];
    int lone = (g->rules & NB_RULE_ALLOW_LONE_ZERO) && d == 1;
    for (int k = 0; k < d; k++) {
        lc[k] = 0;
        idx[k] = 0;
        for (int dig = 0; dig <= 9; dig++) {
            if (k == 0 && dig == 0 && !lone) continue;
            if (g->allowed[p0 + k] & (1u << dig)) list[k][lc[k]++] = (uint8_t)dig;
        }
        if (lc[k] == 0) return;
    }
    /* 加减号先把当前项并入总和 */
    int64_t an = sn, ad = sd;
    if (op == NB_SYM_PLUS || op == NB_SYM_MINUS) {
        an = sn * td + tn * sd;
        ad = sd * td;
        norm(&an, &ad);
    }
    for (;;) {
        int64_t n = 0;
        for (int k = 0; k < d; k++) {
            g->buf[p0 + k] = list[k][idx[k]];
            n = n * 10 + list[k][idx[k]];
        }
        if (op < 0) after_number(g, p0 + d, 0, 1, n, 1);
        else if (op == NB_SYM_PLUS) after_number(g, p0 + d, an, ad, n, 1);
        else if (op == NB_SYM_MINUS) after_number(g, p0 + d, an, ad, -n, 1);
        else if (op == NB_SYM_TIMES) {
            int64_t x = tn * n, y = td;
            norm(&x, &y);
            after_number(g, p0 + d, sn, sd, x, y);
        } else if (n != 0) {
            int64_t x = tn, y = td * n;
            norm(&x, &y);
            after_number(g, p0 + d, sn, sd, x, y);
        }
        if (g->stop) return;
        int k = d - 1;
        while (k >= 0 && ++idx[k] == lc[k]) idx[k--] = 0;
        if (k < 0) return;
    }
}

/* buf[0..pos) 已填好，pos-1 是数字。在 pos 放运算符，再放数。 */
static void after_number(gen_t *g, int pos, int64_t sn, int64_t sd, int64_t tn, int64_t td) {
    int rem = g->L - pos - 1; /* 运算符之后剩余的左侧字符数 */
    if (rem < 1) return;
    for (int op = NB_SYM_PLUS; op <= NB_SYM_DIVIDE && !g->stop; op++) {
        if (!(g->allowed[pos] & (1u << op))) continue;
        g->buf[pos] = (uint8_t)op;
        last_number(g, pos, op, sn, sd, tn, td);
        for (int d = 1; d <= rem - 2 && !g->stop; d++) place_number(g, pos + 1, d, op, sn, sd, tn, td);
    }
}

size_t nb_generate(int len, unsigned rules, const nb_constraints *c, nb_emit_fn cb, void *ctx) {
    if (len < NB_MIN_LEN || len > NB_MAX_LEN) return 0;
    gen_t g;
    memset(&g, 0, sizeof(g));
    g.len = len;
    g.rules = rules;
    g.cb = cb;
    g.ctx = ctx;
    if (c) {
        memcpy(g.allowed, c->allowed, sizeof(g.allowed));
        memcpy(g.min_count, c->min_count, sizeof(g.min_count));
        memcpy(g.max_count, c->max_count, sizeof(g.max_count));
        for (int s = 0; s < NB_SYMBOLS; s++)
            if (g.min_count[s] > 0 || g.max_count[s] < len) g.has_counts = 1;
    } else {
        for (int i = 0; i < NB_MAX_LEN; i++) g.allowed[i] = (uint16_t)((1u << NB_SYMBOLS) - 1);
        for (int s = 0; s < NB_SYMBOLS; s++) g.max_count[s] = (uint8_t)len;
    }
    for (int L = 3; L <= len - 2 && !g.stop; L++) {
        g.L = L;
        g.R = len - 1 - L;
        if (!(g.allowed[L] & (1u << NB_SYM_EQUALS))) continue;
        g.vlo = g.R == 1 ? 0 : nb_p10[g.R - 1];
        g.vhi = nb_p10[g.R] - 1;
        for (int d1 = 1; d1 <= L - 2 && !g.stop; d1++) place_number(&g, 0, d1, -1, 0, 1, 0, 1);
    }
    return g.count;
}
