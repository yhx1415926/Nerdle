/* libnerdle 内部声明，不对外公开。 */
#ifndef NB_INTERNAL_H
#define NB_INTERNAL_H

#include "nerdle.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define NB_NONE UINT32_MAX

extern const int nb_pow3_tab[NB_MAX_LEN + 1];
extern const int64_t nb_p10[11];

/* 反馈计算热点：先标绿，剩余字符按计数标紫（与 Wordle 相同的重复字符规则）。 */
static inline nb_fb nb_fb_calc(const uint8_t *g, const uint8_t *a, int len) {
    uint8_t cnt[16] = {0};
    unsigned green = 0;
    for (int i = 0; i < len; i++) {
        if (g[i] == a[i]) green |= 1u << i;
        else cnt[a[i]]++;
    }
    int code = 0;
    for (int i = 0; i < len; i++) {
        if (green & (1u << i)) code += 2 * nb_pow3_tab[i];
        else if (cnt[g[i]]) {
            cnt[g[i]]--;
            code += nb_pow3_tab[i];
        }
    }
    return (nb_fb)code;
}

struct nb_dict {
    int len;
    unsigned rules;
    uint32_t n;
    uint8_t *syms;       /* n * len */
    nb_eq *packed;       /* n，升序 */
    uint32_t *cls;       /* n：所在等价类代表的编号 */
    uint32_t nclass;
    uint32_t *reps;      /* nclass：代表编号，升序 */
    uint32_t *mstart;    /* nclass + 1：members 中的区间 */
    uint32_t *members;   /* n：按类分组的成员 */
    uint8_t *difficulty; /* n：1..3 */
    uint64_t hash;
};

static inline const uint8_t *nb_dsyms(const nb_dict *d, uint32_t i) { return d->syms + (size_t)i * (size_t)d->len; }

/* 线程 */
typedef void (*nb_range_fn)(void *ctx, uint32_t begin, uint32_t end, int tid);
int nb_resolve_threads(int threads);
void nb_parallel_for(int threads, uint32_t n, uint32_t chunk, nb_range_fn fn, void *ctx);
/* 原子加，返回相加后的值 */
uint32_t nb_atomic_add(volatile uint32_t *p, uint32_t v);

/* 内存与杂项 */
void *nb_xmalloc(size_t n);
void *nb_xcalloc(size_t n, size_t sz);
void *nb_xrealloc(void *p, size_t n);
uint64_t nb_fnv1a(const void *data, size_t n, uint64_t h);
int64_t nb_gcd64(int64_t a, int64_t b);
double nb_now_ms(void);

/* 等价类编号：猜测符号 → 所在类代表；不在题库返回 NB_NONE。 */
uint32_t nb_class_of_syms(const nb_dict *d, const uint8_t *syms);

/* 曲线插值（E4 的 f） */
float nb_curve_eval_log(const nb_curve *c, double log2n);

#endif
