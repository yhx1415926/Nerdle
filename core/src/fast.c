/* E4 快速统计内核（全量开局库用）。
 *
 * 答案按 16 个一组转置存放（每位一个 16 字节向量、每个符号一个 16 字节计数向量），一个猜测一次算出 16 个反馈码：
 * 绿 = 逐位相等；紫 = 从左到右，该符号在答案非绿位置的剩余个数 > 0。用 GCC/Clang 向量扩展书写，
 * arm64 编译成 NEON，x86 编译成 SSE；其它编译器走标量。
 *
 * E4 的 Σ_{非胜利桶} h·v(h) 用 2^-23 定标的整数精确累加（与 solver.c 的 score_range 完全相同的算法），
 * 结果与累加顺序无关，快速路径与原路径逐位一致。
 *   小集合（第 2 步，n ≤ 65535）：u16 计数，边计数边加增量 G(h+1)-G(h)；交换律下“整桶同一等价类”的修正
 *     事后只在集合内的同类答案组里检查。
 *   大集合（第 1 步）：u32 计数，循环中跟踪每桶的等价类。
 */
#include "nb_internal.h"

#if defined(__GNUC__) || defined(__clang__)
#define NB_VEC 1
typedef uint8_t v16 __attribute__((vector_size(16)));
typedef uint16_t v16w __attribute__((vector_size(32)));
#endif

#define LANES 16
#define PAD_SYM 0xEE

typedef struct {
#ifdef NB_VEC
    v16 P[NB_MAX_LEN]; /* 第 j 位的符号，16 个答案 */
    v16 C[16];         /* 符号 c 在答案中的个数 */
#else
    uint8_t P[NB_MAX_LEN][LANES];
    uint8_t C[16][LANES];
#endif
} fblk;

struct nb_fset {
    int len;
    uint32_t n, nblk, cap;
    fblk *B;
    uint32_t *cls;   /* n：每个答案的等价类 */
    /* 答案的存放顺序：先是集合内恰有 2 个成员的等价类（第 p 组在 p 与 npair+p，分开放以免连续计数同一个桶），
     * 再是 ≥3 个成员的类（各自连续），最后其余。 */
    uint32_t npair;  /* 两人组个数，占位置 [0, 2·npair) */
    uint32_t ngrp;   /* ≥3 人组个数，第 q 组占 [gstart[q], gstart[q+1]) */
    uint32_t *gstart;
    uint32_t *ucls;  /* 集合内出现的等价类，升序（查猜测所在类是否在集合里） */
    uint32_t nucls;
    uint32_t *order; /* 存放顺序 → 原下标 */
    uint32_t gcap;
};

struct nb_fscr {
    uint16_t *h16;   /* NB_MAX_PATTERNS */
    uint16_t *g16;   /* NB_MAX_PATTERNS：同类组内各反馈码的个数（用后清零） */
    uint16_t *codes; /* 小集合：每个答案的反馈码 */
    uint32_t ccap;
    struct hc { uint32_t cnt, cls; } *H; /* 大集合 */
    uint32_t *touch;
};

typedef struct {
    uint8_t s[NB_MAX_LEN];
    uint8_t dist[NB_MAX_LEN];
    int nd;
} gpre;

static void gprep(const uint8_t *g, int len, gpre *G) {
    unsigned seen = 0;
    G->nd = 0;
    for (int j = 0; j < len; j++) {
        G->s[j] = g[j];
        if (!(seen >> g[j] & 1u)) {
            seen |= 1u << g[j];
            G->dist[G->nd++] = g[j];
        }
    }
}

/* 16 个答案对猜测 G 的反馈码。len 为编译期常量时循环完全展开（见下面的 fb16） */
#if defined(__GNUC__) || defined(__clang__)
#define NB_ALWAYS_INLINE inline __attribute__((always_inline))
#else
#define NB_ALWAYS_INLINE inline
#endif
static NB_ALWAYS_INLINE void fb16_len(const fblk *B, const gpre *G, const int len, uint16_t *out) {
#ifdef NB_VEC
    v16 gr[NB_MAX_LEN], t[NB_MAX_LEN], av[16];
    for (int j = 0; j < len; j++) gr[j] = (v16)(B->P[j] == G->s[j]);
    for (int k = 0; k < G->nd; k++) av[G->dist[k]] = B->C[G->dist[k]];
    for (int j = 0; j < len; j++) av[G->s[j]] += gr[j]; /* 绿色位置不参与紫色：减 1 */
    for (int i = 0; i < len; i++) {
        v16 a = av[G->s[i]];
        v16 y = (v16)(a != 0) & ~gr[i];
        av[G->s[i]] = a + y; /* y = 0xFF 即减 1 */
        t[i] = (gr[i] & 2) | (y & 1);
    }
    v16 lo = t[0] * 0, hi = lo;
    int m = len < 5 ? len : 5;
    for (int i = m - 1; i >= 0; i--) lo = lo + lo + lo + t[i];
    for (int i = len - 1; i >= 5; i--) hi = hi + hi + hi + t[i];
    v16w code = __builtin_convertvector(lo, v16w) + __builtin_convertvector(hi, v16w) * 243;
    memcpy(out, &code, sizeof code);
#else
    for (int l = 0; l < LANES; l++) {
        uint8_t a[NB_MAX_LEN];
        for (int j = 0; j < len; j++) a[j] = B->P[j][l];
        out[l] = (uint16_t)nb_fb_calc(G->s, a, len);
    }
#endif
}

static void fb16_5(const fblk *B, const gpre *G, uint16_t *o) { fb16_len(B, G, 5, o); }
static void fb16_6(const fblk *B, const gpre *G, uint16_t *o) { fb16_len(B, G, 6, o); }
static void fb16_7(const fblk *B, const gpre *G, uint16_t *o) { fb16_len(B, G, 7, o); }
static void fb16_8(const fblk *B, const gpre *G, uint16_t *o) { fb16_len(B, G, 8, o); }
static void fb16_9(const fblk *B, const gpre *G, uint16_t *o) { fb16_len(B, G, 9, o); }
static void fb16_10(const fblk *B, const gpre *G, uint16_t *o) { fb16_len(B, G, 10, o); }
typedef void (*fb16_fn)(const fblk *, const gpre *, uint16_t *);
static fb16_fn fb16_for(int len) {
    switch (len) {
    case 5: return fb16_5;
    case 6: return fb16_6;
    case 7: return fb16_7;
    case 8: return fb16_8;
    case 9: return fb16_9;
    default: return fb16_10;
    }
}
/* 一个猜测对整个集合：按长度分派一次，块循环在专用版本里 */
#define DEF_ALL(L)                                                                                                     \
    static void fball_##L(const fblk *B, uint32_t nblk, const gpre *G, uint16_t *out) {                                \
        for (uint32_t b = 0; b < nblk; b++) fb16_len(&B[b], G, L, out + (size_t)b * LANES);                            \
    }
DEF_ALL(5)
DEF_ALL(6)
DEF_ALL(7)
DEF_ALL(8)
DEF_ALL(9)
DEF_ALL(10)
static void fball(const fblk *B, uint32_t nblk, const gpre *G, int len, uint16_t *out) {
    switch (len) {
    case 5: fball_5(B, nblk, G, out); break;
    case 6: fball_6(B, nblk, G, out); break;
    case 7: fball_7(B, nblk, G, out); break;
    case 8: fball_8(B, nblk, G, out); break;
    case 9: fball_9(B, nblk, G, out); break;
    default: fball_10(B, nblk, G, out); break;
    }
}

/* ---------------------------------------------------------------- 答案集合 */

nb_fset *nb_fset_new(void) { return (nb_fset *)nb_xcalloc(1, sizeof(nb_fset)); }

void nb_fset_free(nb_fset *S) {
    if (!S) return;
    free(S->B);
    free(S->cls);
    free(S->gstart);
    free(S->ucls);
    free(S->order);
    free(S);
}

static int cmp_u64f(const void *a, const void *b) {
    uint64_t x = *(const uint64_t *)a, y = *(const uint64_t *)b;
    return x < y ? -1 : x > y;
}

void nb_fset_load(nb_fset *S, const nb_dict *d, const uint32_t *ids, uint32_t n, int groups) {
    int len = d->len;
    uint32_t nblk = (n + LANES - 1) / LANES;
    if (nblk > S->cap) {
        free(S->B);
        free(S->cls);
        S->cap = nblk + nblk / 4 + 4;
        S->B = (fblk *)nb_xmalloc((size_t)S->cap * sizeof(fblk));
        S->cls = (uint32_t *)nb_xmalloc((size_t)S->cap * LANES * sizeof(uint32_t));
    }
    if (S->gcap < n + 1) {
        free(S->gstart);
        free(S->ucls);
        free(S->order);
        S->gcap = n + 1;
        S->gstart = (uint32_t *)nb_xmalloc((size_t)S->gcap * sizeof(uint32_t));
        S->ucls = (uint32_t *)nb_xmalloc((size_t)S->gcap * sizeof(uint32_t));
        S->order = (uint32_t *)nb_xmalloc((size_t)S->gcap * sizeof(uint32_t));
    }
    S->len = len;
    S->n = n;
    S->nblk = nblk;
    S->npair = S->ngrp = S->nucls = 0;
    if (!groups || n < 2) {
        for (uint32_t k = 0; k < n; k++) S->order[k] = k;
    } else {
        /* 按 (类, 下标) 排序，分出两人组、≥3 人组和其余 */
        uint64_t *key = (uint64_t *)nb_xmalloc((size_t)n * sizeof(uint64_t));
        for (uint32_t k = 0; k < n; k++) key[k] = ((uint64_t)d->cls[ids[k]] << 32) | k;
        qsort(key, n, sizeof(uint64_t), cmp_u64f);
        uint32_t m = 0, pass;
        for (pass = 0; pass < 3; pass++) {
            for (uint32_t i = 0; i < n;) {
                uint32_t j = i + 1;
                while (j < n && key[j] >> 32 == key[i] >> 32) j++;
                uint32_t sz = j - i;
                if (pass == 0) S->ucls[S->nucls++] = (uint32_t)(key[i] >> 32);
                if (pass == 0 && sz == 2) {
                    S->order[S->npair] = (uint32_t)key[i]; /* 第二个成员先暂存在后半段 */
                    S->gstart[S->npair++] = (uint32_t)key[i + 1];
                } else if ((pass == 1 && sz >= 3) || (pass == 2 && sz == 1)) {
                    if (pass == 1) S->gstart[S->ngrp++] = m;
                    for (uint32_t q = i; q < j; q++) S->order[m++] = (uint32_t)key[q];
                }
                i = j;
            }
            if (pass == 0) {
                for (uint32_t p = 0; p < S->npair; p++) S->order[S->npair + p] = S->gstart[p];
                m = 2 * S->npair;
            }
            if (pass == 1) S->gstart[S->ngrp] = m;
        }
        free(key);
    }
    for (uint32_t b = 0; b < nblk; b++) {
        uint8_t P[NB_MAX_LEN][LANES], C[16][LANES];
        memset(P, PAD_SYM, sizeof P);
        memset(C, 0, sizeof C);
        for (int l = 0; l < LANES; l++) {
            uint32_t k = b * LANES + (uint32_t)l;
            if (k >= n) break;
            const uint8_t *a = nb_dsyms(d, ids[S->order[k]]);
            for (int j = 0; j < len; j++) {
                P[j][l] = a[j];
                C[a[j]][l]++;
            }
        }
        memcpy(S->B[b].P, P, sizeof S->B[b].P);
        memcpy(S->B[b].C, C, sizeof S->B[b].C);
    }
    for (uint32_t k = 0; k < n; k++) S->cls[k] = d->cls[ids[S->order[k]]];
}

static int has_class(const nb_fset *S, uint32_t c) {
    uint32_t lo = 0, hi = S->nucls;
    while (lo < hi) {
        uint32_t mid = (lo + hi) / 2;
        if (S->ucls[mid] < c) lo = mid + 1;
        else hi = mid;
    }
    return lo < S->nucls && S->ucls[lo] == c;
}

uint32_t nb_fset_size(const nb_fset *S) { return S->n; }

/* ---------------------------------------------------------------- 线程暂存 */

nb_fscr *nb_fscr_new(void) {
    nb_fscr *w = (nb_fscr *)nb_xcalloc(1, sizeof(nb_fscr));
    w->h16 = (uint16_t *)nb_xcalloc(NB_MAX_PATTERNS, sizeof(uint16_t));
    w->g16 = (uint16_t *)nb_xcalloc(NB_MAX_PATTERNS, sizeof(uint16_t));
    return w;
}

void nb_fscr_free(nb_fscr *w) {
    if (!w) return;
    free(w->h16);
    free(w->g16);
    free(w->codes);
    free(w->H);
    free(w->touch);
    free(w);
}

/* ---------------------------------------------------------------- 统计 */

/* 小集合：返回 Σ_{非胜利桶} h·v(h)（2^-23 定标）。T->G/T->D 至少覆盖 n+1。 */
int64_t nb_fast_sum_small(const nb_ftab *T, const nb_fset *S, const nb_dict *d, uint32_t guess, nb_fscr *w) {
    int len = S->len;
    uint32_t n = S->n;
    if (w->ccap < S->nblk * LANES) {
        free(w->codes);
        w->ccap = S->nblk * LANES;
        w->codes = (uint16_t *)nb_xmalloc((size_t)w->ccap * sizeof(uint16_t));
    }
    gpre G;
    gprep(nb_dsyms(d, guess), len, &G);
    const uint16_t WIN = (uint16_t)T->win;
    /* 只有猜测所在的等价类出现在集合里时，才需要逐个比较类别 */
    uint32_t gc = T->commutative && has_class(S, d->cls[guess]) ? d->cls[guess] : NB_NONE;
    uint16_t *restrict codes = w->codes, *restrict h = w->h16;
    const int64_t *restrict D = T->D;
    fball(S->B, S->nblk, &G, len, codes);
    int64_t a0 = 0, a1 = 0;
    uint32_t k = 0;
    if (gc != NB_NONE) {
        for (; k + 1 < n; k += 2) {
            uint16_t c0 = S->cls[k] == gc ? WIN : codes[k], c1 = S->cls[k + 1] == gc ? WIN : codes[k + 1];
            codes[k] = c0;
            codes[k + 1] = c1;
            a0 += D[h[c0]++];
            a1 += D[h[c1]++];
        }
        if (k < n) {
            uint16_t c0 = S->cls[k] == gc ? WIN : codes[k];
            codes[k] = c0;
            a0 += D[h[c0]++];
        }
    } else {
        for (; k + 1 < n; k += 2) {
            a0 += D[h[codes[k]]++];
            a1 += D[h[codes[k + 1]]++];
        }
        if (k < n) a0 += D[h[codes[k]]++];
    }
    int64_t sum = a0 + a1 - T->G[h[WIN]]; /* 胜利桶不计 */
    if (T->commutative) {
        /* 整桶同属一个等价类的按 1 步计：只可能出现在集合内的同类答案组里 */
        const int64_t fix2 = 2 * NB_FQ_ONE - T->G[2];
        int64_t fixes = 0; /* 无分支：两人组反馈相同的情况很常见，分支难以预测 */
        for (uint32_t p = 0; p < S->npair; p++) {
            uint16_t c = codes[p];
            fixes += (c == codes[S->npair + p]) & (c != WIN) & (h[c] == 2);
        }
        sum += fixes * fix2;
        /* ≥3 人组：先数组内每个反馈码的个数 μ，再逐个检查 μ == h（整桶都是本组成员）。检查后清零，每桶只算一次。 */
        uint16_t *restrict g = w->g16;
        const int64_t *F = T->F;
        for (uint32_t q = 0; q < S->ngrp; q++) {
            uint32_t a = S->gstart[q], e = S->gstart[q + 1];
            for (uint32_t i = a; i < e; i++) g[codes[i]]++;
            for (uint32_t i = a; i < e; i++) {
                uint16_t c = codes[i];
                uint32_t mu = g[c];
                g[c] = 0;
                sum += F[mu] & -(int64_t)((mu >= 2) & (mu == h[c]) & (c != WIN));
            }
        }
    }
    for (k = 0; k < n; k++) h[codes[k]] = 0;
    return sum;
}

/* 大集合（任意 n）：循环中跟踪每桶的等价类。T->G 至少覆盖 n+1。 */
int64_t nb_fast_sum_big(const nb_ftab *T, const nb_fset *S, const nb_dict *d, uint32_t guess, nb_fscr *w) {
    int len = S->len;
    uint32_t n = S->n;
    if (!w->H) {
        w->H = (struct hc *)nb_xcalloc(NB_MAX_PATTERNS, sizeof(struct hc));
        w->touch = (uint32_t *)nb_xmalloc(NB_MAX_PATTERNS * sizeof(uint32_t));
    }
    gpre G;
    gprep(nb_dsyms(d, guess), len, &G);
    const uint32_t WIN = T->win;
    uint32_t gc = T->commutative ? d->cls[guess] : NB_NONE;
    struct hc *H = w->H;
    uint32_t *touch = w->touch, t = 0;
    uint16_t cc[LANES];
    fb16_fn fb = fb16_for(len);
    for (uint32_t b = 0; b < S->nblk; b++) {
        fb(&S->B[b], &G, cc);
        uint32_t base = b * LANES, m = n - base < LANES ? n - base : LANES;
        for (uint32_t l = 0; l < m; l++) {
            uint32_t a = S->cls[base + l];
            uint32_t c = a == gc ? WIN : cc[l];
            struct hc *e = &H[c];
            if (e->cnt++ == 0) {
                touch[t++] = c;
                e->cls = a;
            } else if (e->cls != a) e->cls = NB_NONE;
        }
    }
    int64_t sum = 0;
    for (uint32_t q = 0; q < t; q++) {
        struct hc *e = &H[touch[q]];
        uint32_t hh = e->cnt;
        e->cnt = 0;
        if (touch[q] == WIN) continue;
        sum += (T->commutative && e->cls != NB_NONE) ? (int64_t)hh * NB_FQ_ONE : T->G[hh];
    }
    return sum;
}
