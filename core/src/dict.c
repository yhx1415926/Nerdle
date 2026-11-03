/* 题库：枚举全部合法等式，排序，计算交换律等价类与结构难度。 */
#include "nb_internal.h"

typedef struct {
    nb_eq *v;
    size_t n, cap;
} eqvec;

static int collect(void *ctx, const uint8_t *syms, int len) {
    eqvec *e = (eqvec *)ctx;
    if (e->n == e->cap) {
        e->cap = e->cap ? e->cap * 2 : 1u << 16;
        e->v = (nb_eq *)nb_xrealloc(e->v, e->cap * sizeof(nb_eq));
    }
    e->v[e->n++] = nb_pack(syms, len);
    return 0;
}

static int cmp_eq(const void *a, const void *b) {
    nb_eq x = *(const nb_eq *)a, y = *(const nb_eq *)b;
    return x < y ? -1 : x > y;
}

typedef struct {
    nb_dict *d;
} build_ctx;

static void class_range(void *ctx, uint32_t b, uint32_t e, int tid) {
    (void)tid;
    nb_dict *d = ((build_ctx *)ctx)->d;
    uint8_t canon[NB_MAX_LEN];
    for (uint32_t i = b; i < e; i++) {
        const uint8_t *s = nb_dsyms(d, i);
        d->difficulty[i] = (uint8_t)nb_difficulty(s, d->len);
        if (nb_canonical(s, d->len, canon) != NB_OK) {
            d->cls[i] = i;
            continue;
        }
        int64_t k = nb_dict_find(d, canon);
        d->cls[i] = k >= 0 ? (uint32_t)k : i;
    }
}

nb_dict *nb_dict_build(int len, unsigned rules, int threads) {
    if (len < NB_MIN_LEN || len > NB_MAX_LEN) return NULL;
    eqvec e = {0};
    nb_generate(len, rules, NULL, collect, &e);
    qsort(e.v, e.n, sizeof(nb_eq), cmp_eq);

    nb_dict *d = (nb_dict *)nb_xcalloc(1, sizeof(nb_dict));
    d->len = len;
    d->rules = rules;
    d->n = (uint32_t)e.n;
    d->packed = (nb_eq *)nb_xrealloc(e.v, (e.n ? e.n : 1) * sizeof(nb_eq));
    d->syms = (uint8_t *)nb_xmalloc((size_t)d->n * (size_t)len);
    for (uint32_t i = 0; i < d->n; i++) nb_unpack(d->packed[i], len, d->syms + (size_t)i * len);
    d->cls = (uint32_t *)nb_xmalloc((size_t)d->n * sizeof(uint32_t));
    d->difficulty = (uint8_t *)nb_xmalloc(d->n ? d->n : 1);
    build_ctx bc = {d};
    nb_parallel_for(threads, d->n, 4096, class_range, &bc);

    /* 规范式一定也是合法等式，所以代表自身 cls[r] == r。 */
    d->nclass = 0;
    for (uint32_t i = 0; i < d->n; i++)
        if (d->cls[i] == i) d->nclass++;
    d->reps = (uint32_t *)nb_xmalloc((size_t)(d->nclass ? d->nclass : 1) * sizeof(uint32_t));
    d->mstart = (uint32_t *)nb_xcalloc((size_t)d->nclass + 1, sizeof(uint32_t));
    d->members = (uint32_t *)nb_xmalloc((size_t)(d->n ? d->n : 1) * sizeof(uint32_t));
    uint32_t k = 0;
    for (uint32_t i = 0; i < d->n; i++)
        if (d->cls[i] == i) d->reps[k++] = i;
    /* 每个类的成员数 → 前缀和 → 填充 */
    uint32_t *slot = (uint32_t *)nb_xmalloc((size_t)(d->n ? d->n : 1) * sizeof(uint32_t));
    for (uint32_t i = 0; i < d->n; i++) {
        /* 二分找代表在 reps 中的位置 */
        uint32_t lo = 0, hi = d->nclass;
        while (lo < hi) {
            uint32_t mid = (lo + hi) / 2;
            if (d->reps[mid] < d->cls[i]) lo = mid + 1;
            else hi = mid;
        }
        slot[i] = lo;
        d->mstart[lo + 1]++;
    }
    for (uint32_t c = 0; c < d->nclass; c++) d->mstart[c + 1] += d->mstart[c];
    uint32_t *fill = (uint32_t *)nb_xmalloc((size_t)(d->nclass ? d->nclass : 1) * sizeof(uint32_t));
    memcpy(fill, d->mstart, (size_t)d->nclass * sizeof(uint32_t));
    for (uint32_t i = 0; i < d->n; i++) d->members[fill[slot[i]]++] = i;
    free(fill);
    free(slot);

    uint64_t h = 1469598103934665603ULL;
    h = nb_fnv1a(&len, sizeof(len), h);
    h = nb_fnv1a(&rules, sizeof(rules), h);
    h = nb_fnv1a(d->packed, (size_t)d->n * sizeof(nb_eq), h);
    d->hash = h;
    return d;
}

void nb_dict_free(nb_dict *d) {
    if (!d) return;
    free(d->syms);
    free(d->packed);
    free(d->cls);
    free(d->reps);
    free(d->mstart);
    free(d->members);
    free(d->difficulty);
    free(d);
}

int nb_dict_len(const nb_dict *d) { return d->len; }
unsigned nb_dict_rules(const nb_dict *d) { return d->rules; }
uint32_t nb_dict_size(const nb_dict *d) { return d->n; }
const uint8_t *nb_dict_syms(const nb_dict *d, uint32_t i) { return i < d->n ? nb_dsyms(d, i) : NULL; }
nb_eq nb_dict_packed(const nb_dict *d, uint32_t i) { return i < d->n ? d->packed[i] : 0; }
uint64_t nb_dict_hash(const nb_dict *d) { return d->hash; }

int64_t nb_dict_find(const nb_dict *d, const uint8_t *syms) {
    nb_eq key = nb_pack(syms, d->len);
    uint32_t lo = 0, hi = d->n;
    while (lo < hi) {
        uint32_t mid = lo + (hi - lo) / 2;
        if (d->packed[mid] < key) lo = mid + 1;
        else hi = mid;
    }
    return (lo < d->n && d->packed[lo] == key) ? (int64_t)lo : -1;
}

uint32_t nb_dict_class(const nb_dict *d, uint32_t i) { return i < d->n ? d->cls[i] : NB_NONE; }
uint32_t nb_dict_class_count(const nb_dict *d) { return d->nclass; }
uint32_t nb_dict_class_rep(const nb_dict *d, uint32_t k) { return k < d->nclass ? d->reps[k] : NB_NONE; }

uint32_t nb_dict_class_members(const nb_dict *d, uint32_t rep, const uint32_t **members) {
    uint32_t lo = 0, hi = d->nclass;
    while (lo < hi) {
        uint32_t mid = (lo + hi) / 2;
        if (d->reps[mid] < rep) lo = mid + 1;
        else hi = mid;
    }
    if (lo >= d->nclass || d->reps[lo] != rep) {
        *members = NULL;
        return 0;
    }
    *members = d->members + d->mstart[lo];
    return d->mstart[lo + 1] - d->mstart[lo];
}

uint32_t nb_class_of_syms(const nb_dict *d, const uint8_t *syms) {
    int64_t k = nb_dict_find(d, syms);
    if (k >= 0) return d->cls[k];
    uint8_t canon[NB_MAX_LEN];
    if (nb_canonical(syms, d->len, canon) != NB_OK) return NB_NONE;
    k = nb_dict_find(d, canon);
    return k >= 0 ? d->cls[k] : NB_NONE;
}
