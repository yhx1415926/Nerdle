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

/* 线程（服务器可能有数百个核） */
#define NB_MAX_THREADS 1024
typedef void (*nb_range_fn)(void *ctx, uint32_t begin, uint32_t end, int tid);
int nb_resolve_threads(int threads);
void nb_parallel_for(int threads, uint32_t n, uint32_t chunk, nb_range_fn fn, void *ctx);
/* 原子加，返回相加后的值 */
uint32_t nb_atomic_add(volatile uint32_t *p, uint32_t v);
/* 发布/获取：写完数据再 store_rel 标记，另一线程 load_acq 见到标记后读到的数据是完整的 */
void nb_atomic_store_rel(volatile uint32_t *p, uint32_t v);
uint32_t nb_atomic_load_acq(volatile uint32_t *p);

/* 内存与杂项 */
void *nb_xmalloc(size_t n);
void *nb_xcalloc(size_t n, size_t sz);
void *nb_xrealloc(void *p, size_t n);
uint64_t nb_fnv1a(const void *data, size_t n, uint64_t h);
int64_t nb_gcd64(int64_t a, int64_t b);
double nb_now_ms(void);

/* 等价类编号：猜测符号 → 所在类代表；不在题库返回 NB_NONE。 */
uint32_t nb_class_of_syms(const nb_dict *d, const uint8_t *syms);

/* E4 精确累加：Σ h·v(h) 以 2^-23 为单位存成整数（f 为 float，h·f·2^23 在 f ≥ 1 时是精确整数），
 * 与累加顺序无关；期望步数 = 1 + Σ/2^23/n，各条路径用同一个式子，结果逐位一致。 */
#define NB_FQ_ONE 8388608LL
static inline double nb_fq_expected(int64_t sum, uint32_t n) {
    return 1 + ((double)sum / (double)NB_FQ_ONE) / (double)n;
}

/* 快速统计内核（fast.c） */
typedef struct {
    int commutative;
    uint32_t win;
    uint32_t gmax; /* G、D 覆盖 0..gmax */
    int64_t *G;    /* G[h] = h·v(h)（交换律下 G[1] = 1） */
    int64_t *D;    /* D[h] = G[h+1] - G[h] */
    int64_t *F;    /* F[μ] = μ·1 - G[μ]：整桶同类时的修正，μ ≤ NB_MAX_PATTERNS 不必，取到 gmax */
} nb_ftab;
typedef struct nb_fset nb_fset;
typedef struct nb_fscr nb_fscr;
nb_fset *nb_fset_new(void);
void nb_fset_free(nb_fset *S);
void nb_fset_load(nb_fset *S, const nb_dict *d, const uint32_t *ids, uint32_t n, int groups);
uint32_t nb_fset_size(const nb_fset *S);
nb_fscr *nb_fscr_new(void);
void nb_fscr_free(nb_fscr *w);
int64_t nb_fast_sum_small(const nb_ftab *T, const nb_fset *S, const nb_dict *d, uint32_t guess, nb_fscr *w);
int64_t nb_fast_sum_big(const nb_ftab *T, const nb_fset *S, const nb_dict *d, uint32_t guess, nb_fscr *w);
#define NB_FAST_SMALL_MAX 65535u

/* 求解器内部接口（solver.c 实现，book.c 全量开局库使用） */
uint32_t nb_solver_set_sums(nb_solver *s, const int64_t *sums);
const int64_t *nb_solver_e4_gtab(nb_solver *s);
void nb_solver_set_full(nb_solver *s, int on);
void nb_solver_set_fast(nb_solver *s, int on); /* 默认开；关掉后全量路径走通用实现（测试对照） */
void nb_solver_set_pool(nb_solver *s, const uint32_t *ids, uint32_t n);
void nb_solver_score_e4(nb_solver *s, const uint32_t *ids, uint32_t n, nb_suggestion *out);
uint32_t nb_solver_top_e4(nb_solver *s, uint32_t *ids, uint32_t k);
uint32_t nb_solver_choose_value(nb_solver *s, double *value);
/* 对当前全部候选，用快速内核求 ids 中每个猜测的 E4（只填 guess、score、is_candidate、expected_guesses） */
void nb_solver_fast_e4(nb_solver *s, const uint32_t *ids, uint32_t n, nb_suggestion *out);
uint64_t nb_solver_fingerprint(const nb_solver *s);
uint32_t nb_suggestion_top(nb_suggestion *a, uint32_t m, uint32_t k);

/* 曲线插值（E4 的 f） */
float nb_curve_eval_log(const nb_curve *c, double log2n);

#endif
