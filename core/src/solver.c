/* 求解器：E1–E8 与 ML-2/ML-3 策略、残局精确解、开局库接入。 */
#include "nb_internal.h"

#define CAND_GUESS_LIMIT 20000u /* 候选不超过此数时全部加入猜测池 */
#define CAND_GUESS_SAMPLE 4096u /* 否则随机抽这么多候选加入 */
#define SMALL_POOL 512u         /* 前瞻 / 残局使用的小探测池 */
#define EXACT_PROBES 8u
#define CURVE_TAB 4096u
#define EXACT_MAX_DEPTH 5
#define MEMO_BITS 15

typedef struct {
    uint64_t key;
    uint32_t n, guess;
    double val;
} memo_e;

struct nb_solver {
    const nb_dict *d;
    nb_strategy strat;
    nb_solver_opts o;
    int len, nth;
    uint32_t *cands, n;
    uint8_t *incand; /* 题库大小的标记：是否仍是候选 */
    uint8_t *mark;   /* 构造猜测池去重用 */
    int rows;
    uint32_t gid[NB_MAX_ROWS];
    nb_fb gfb[NB_MAX_ROWS];
    int off_book;
    uint32_t *pool, pool_n; /* NULL 表示整个题库 */
    int full_guesses;       /* 1：猜测集合总是整个题库，pool 只供残局探测（全量开局库） */
    int no_fast;            /* 测试用：强制走通用路径 */
    uint64_t rng;
    nb_curve curve;
    float ftab[CURVE_TAB + 1];
    int64_t gqt[CURVE_TAB + 1]; /* h·f(h)·2^23（精确整数） */
    uint32_t **thist, **ttouch, **tclass;
    uint32_t root;
    int root_valid;
    uint32_t *gbuf;
    nb_suggestion *sbuf;
    size_t gcap;
    uint32_t *abuf;
    size_t acap;
    memo_e *memo;
    /* 快速内核（全量开局库） */
    nb_ftab ft;
    nb_fset *fset;
    nb_fscr *fscr;
    const int64_t *ext_sums; /* 非 NULL 时 rank_full_fast 直接取用 */
    uint32_t ext_used;
};

/* 内部接口（book.c / bench.c 使用） */
void nb_solver_load_state(nb_solver *s, const uint32_t *gid, const nb_fb *fb, int rows, const uint32_t *cands,
                          uint32_t n);
uint32_t nb_book_probes(const nb_book *b, const uint32_t **probes);

void nb_solver_opts_default(nb_solver_opts *o, int len) {
    memset(o, 0, sizeof(*o));
    o->threads = 0;
    o->commutative = 1;
    o->max_rows = NB_DEFAULT_ROWS;
    o->seed = 0x5EED2026ULL;
    o->pool_size = len >= 9 ? 3000 : 0;
    o->sample_size = len >= 9 ? 20000 : 0;
    o->refine_top = 64;
    o->lookahead_k = 8;
    o->endgame = 12;
    o->top_k = 16;
    o->book_moves = 1;
}

static float f_of(const nb_solver *s, uint32_t h) {
    return h <= CURVE_TAB ? s->ftab[h] : nb_curve_eval(&s->curve, (double)h);
}

/* h·f(h) 以 2^-23 为单位的整数，见 nb_internal.h 的 NB_FQ_ONE */
static int64_t gq_of(const nb_solver *s, uint32_t h) {
    return h <= CURVE_TAB ? s->gqt[h] : (int64_t)llround((double)h * (double)f_of(s, h) * (double)NB_FQ_ONE);
}

static void reserve_guesses(nb_solver *s, size_t m) {
    if (m <= s->gcap) return;
    s->gcap = m + m / 2 + 64;
    s->gbuf = (uint32_t *)nb_xrealloc(s->gbuf, s->gcap * sizeof(uint32_t));
    s->sbuf = (nb_suggestion *)nb_xrealloc(s->sbuf, s->gcap * sizeof(nb_suggestion));
}

nb_solver *nb_solver_new(const nb_dict *d, nb_strategy strat, const nb_solver_opts *o) {
    if (!d || !d->n || strat < 0 || strat >= NB_STRAT_COUNT) return NULL;
    if (o && ((o->value && nb_mlp_inputs(o->value) != NB_FEATURES) ||
              (o->policy && nb_mlp_inputs(o->policy) != NB_ACTION_FEATURES))) return NULL;
    nb_solver *s = (nb_solver *)nb_xcalloc(1, sizeof(nb_solver));
    s->d = d;
    s->strat = strat;
    if (o) s->o = *o;
    else nb_solver_opts_default(&s->o, d->len);
    s->len = d->len;
    s->nth = nb_resolve_threads(s->o.threads);
    s->cands = (uint32_t *)nb_xmalloc((size_t)(d->n ? d->n : 1) * sizeof(uint32_t));
    s->incand = (uint8_t *)nb_xmalloc(d->n ? d->n : 1);
    s->mark = (uint8_t *)nb_xcalloc(d->n ? d->n : 1, 1);
    if (s->o.curve) s->curve = *s->o.curve;
    else nb_curve_default(&s->curve);
    for (uint32_t h = 0; h <= CURVE_TAB; h++) s->ftab[h] = nb_curve_eval(&s->curve, (double)(h ? h : 1));
    for (uint32_t h = 0; h <= CURVE_TAB; h++) s->gqt[h] = (int64_t)llround((double)h * (double)s->ftab[h] * (double)NB_FQ_ONE);
    s->thist = (uint32_t **)nb_xcalloc((size_t)s->nth, sizeof(uint32_t *));
    s->ttouch = (uint32_t **)nb_xcalloc((size_t)s->nth, sizeof(uint32_t *));
    s->tclass = (uint32_t **)nb_xcalloc((size_t)s->nth, sizeof(uint32_t *));
    for (int t = 0; t < s->nth; t++) {
        s->thist[t] = (uint32_t *)nb_xcalloc((size_t)nb_pow3(s->len), sizeof(uint32_t));
        s->ttouch[t] = (uint32_t *)nb_xmalloc((size_t)nb_pow3(s->len) * sizeof(uint32_t));
        s->tclass[t] = (uint32_t *)nb_xmalloc((size_t)nb_pow3(s->len) * sizeof(uint32_t));
    }
    s->memo = (memo_e *)nb_xcalloc((size_t)1 << MEMO_BITS, sizeof(memo_e));

    /* 探测猜测池：开局库附带的优质探测，或按种子随机抽取 */
    uint32_t want = s->o.pool_size;
    const uint32_t *bp = NULL;
    uint32_t bn = s->o.book ? nb_book_probes(s->o.book, &bp) : 0;
    if (want > 0 && want < d->n) {
        if (bn > 0) {
            s->pool_n = bn < want ? bn : want;
            s->pool = (uint32_t *)nb_xmalloc(s->pool_n * sizeof(uint32_t));
            memcpy(s->pool, bp, s->pool_n * sizeof(uint32_t));
        } else {
            uint32_t *idx = (uint32_t *)nb_xmalloc((size_t)d->n * sizeof(uint32_t));
            for (uint32_t i = 0; i < d->n; i++) idx[i] = i;
            uint64_t r = s->o.seed ^ 0xB00C5EEDULL;
            for (uint32_t i = 0; i < want; i++) {
                uint32_t j = i + nb_rand_below(&r, d->n - i);
                uint32_t t = idx[i];
                idx[i] = idx[j];
                idx[j] = t;
            }
            s->pool_n = want;
            s->pool = (uint32_t *)nb_xrealloc(idx, want * sizeof(uint32_t));
        }
    }
    nb_solver_seed(s, s->o.seed);
    nb_solver_reset(s);
    return s;
}

void nb_solver_free(nb_solver *s) {
    if (!s) return;
    for (int t = 0; t < s->nth; t++) {
        free(s->thist[t]);
        free(s->ttouch[t]);
        free(s->tclass[t]);
    }
    free(s->thist);
    free(s->ttouch);
    free(s->tclass);
    free(s->cands);
    free(s->incand);
    free(s->mark);
    free(s->pool);
    free(s->gbuf);
    free(s->sbuf);
    free(s->abuf);
    free(s->memo);
    free(s->ft.G);
    free(s->ft.D);
    free(s->ft.F);
    nb_fset_free(s->fset);
    nb_fscr_free(s->fscr);
    free(s);
}

void nb_solver_seed(nb_solver *s, uint64_t seed) {
    s->rng = seed ^ 0xA5A5A5A55A5A5A5AULL;
    nb_splitmix64(&s->rng);
}

void nb_solver_reset(nb_solver *s) {
    s->n = s->d->n;
    for (uint32_t i = 0; i < s->n; i++) s->cands[i] = i;
    memset(s->incand, 1, s->d->n ? s->d->n : 1);
    s->rows = 0;
    s->off_book = 0;
}

void nb_solver_set_root(nb_solver *s, uint32_t root) {
    s->root = root;
    s->root_valid = 1;
}

void nb_solver_load_state(nb_solver *s, const uint32_t *gid, const nb_fb *fb, int rows, const uint32_t *cands,
                          uint32_t n) {
    for (uint32_t k = 0; k < s->n; k++) s->incand[s->cands[k]] = 0;
    memcpy(s->cands, cands, (size_t)n * sizeof(uint32_t));
    s->n = n;
    for (uint32_t k = 0; k < n; k++) s->incand[cands[k]] = 1;
    s->rows = rows < NB_MAX_ROWS ? rows : NB_MAX_ROWS;
    for (int r = 0; r < s->rows; r++) {
        s->gid[r] = gid[r];
        s->gfb[r] = fb[r];
    }
    s->off_book = 0;
}

nb_strategy nb_solver_strategy(const nb_solver *s) { return s->strat; }
int nb_solver_rows(const nb_solver *s) { return s->rows; }
uint32_t nb_solver_candidates(const nb_solver *s, const uint32_t **ids) {
    if (ids) *ids = s->cands;
    return s->n;
}

static uint32_t apply_common(nb_solver *s, const uint8_t *g, uint32_t gclass, nb_fb fb) {
    const nb_dict *d = s->d;
    nb_fb win = nb_fb_win(s->len);
    uint32_t m = 0;
    for (uint32_t k = 0; k < s->n; k++) {
        uint32_t a = s->cands[k];
        int same = s->o.commutative && gclass != NB_NONE && d->cls[a] == gclass;
        int keep = fb == win ? (same || nb_fb_calc(g, nb_dsyms(d, a), s->len) == win)
                             : (!same && nb_fb_calc(g, nb_dsyms(d, a), s->len) == fb);
        if (keep) s->cands[m++] = a;
        else s->incand[a] = 0;
    }
    s->n = m;
    return m;
}

uint32_t nb_solver_apply(nb_solver *s, uint32_t guess, nb_fb fb) {
    if (guess >= s->d->n) return s->n;
    if (s->rows < NB_MAX_ROWS) {
        s->gid[s->rows] = guess;
        s->gfb[s->rows] = fb;
    }
    s->rows++;
    return apply_common(s, nb_dsyms(s->d, guess), s->d->cls[guess], fb);
}

uint32_t nb_solver_apply_syms(nb_solver *s, const uint8_t *guess, nb_fb fb) {
    int64_t k = nb_dict_find(s->d, guess);
    if (k >= 0) return nb_solver_apply(s, (uint32_t)k, fb);
    s->off_book = 1;
    s->rows++;
    return apply_common(s, guess, nb_class_of_syms(s->d, guess), fb);
}

/* ---------------------------------------------------------------- 统计内核 */

typedef struct {
    nb_solver *s;
    const uint32_t *guesses;
    const uint32_t *ans;
    uint32_t na;
    nb_suggestion *out;
} score_job;

static void score_range(void *ctx, uint32_t b, uint32_t e, int tid) {
    score_job *j = (score_job *)ctx;
    nb_solver *s = j->s;
    const nb_dict *d = s->d;
    int len = s->len;
    uint32_t *hist = s->thist[tid], *touch = s->ttouch[tid], *classes = s->tclass[tid];
    nb_fb win = nb_fb_win(len);
    double n = (double)j->na, log2n = log2(n);
    for (uint32_t gi = b; gi < e; gi++) {
        uint32_t g = j->guesses[gi];
        const uint8_t *gs = nb_dsyms(d, g);
        uint32_t gc = s->o.commutative ? d->cls[g] : NB_NONE;
        uint32_t t = 0;
        for (uint32_t k = 0; k < j->na; k++) {
            uint32_t a = j->ans[k];
            nb_fb c = (gc != NB_NONE && d->cls[a] == gc) ? win : nb_fb_calc(gs, nb_dsyms(d, a), len);
            if (hist[c]++ == 0) { touch[t++] = c; classes[c] = d->cls[a]; }
            else if (classes[c] != d->cls[a]) classes[c] = NB_NONE;
        }
        nb_suggestion *o = &j->out[gi];
        memset(&o->stats, 0, sizeof(o->stats));
        double slog = 0, rest = 0;
        int64_t egq = 0;
        uint32_t mx = 0;
        for (uint32_t q = 0; q < t; q++) {
            uint32_t c = touch[q], h = hist[c];
            hist[c] = 0;
            slog += (double)h * log2((double)h);
            if (h > mx) mx = h;
            if (c == win) o->stats.p_win = h / n;
            else {
                rest += (double)h * h;
                egq += s->o.commutative && classes[c] != NB_NONE ? (int64_t)h * NB_FQ_ONE : gq_of(s, h);
            }
        }
        o->guess = g;
        o->is_candidate = s->incand[g];
        o->stats.entropy = log2n - slog / n;
        if (o->stats.entropy < 0) o->stats.entropy = 0;
        o->stats.expected_rest = rest / n;
        o->stats.expected_guesses = nb_fq_expected(egq, j->na);
        o->stats.max_bucket = mx;
        o->stats.buckets = t;
    }
}

static void score_guesses(nb_solver *s, const uint32_t *guesses, uint32_t ng, const uint32_t *ans, uint32_t na,
                          nb_suggestion *out, int threads) {
    score_job j = {s, guesses, ans, na, out};
    uint32_t chunk = na ? 200000u / na : 256u;
    if (chunk < 1) chunk = 1;
    if (chunk > 256) chunk = 256;
    if ((uint64_t)ng * na < 50000u) threads = 1;
    nb_parallel_for(threads < s->nth ? threads : s->nth, ng, chunk, score_range, &j);
}

nb_guess_stats nb_solver_eval(nb_solver *s, uint32_t guess) {
    nb_suggestion result;
    memset(&result, 0, sizeof result);
    if (!s || !s->n || guess >= s->d->n) return result.stats;
    score_guesses(s, &guess, 1, s->cands, s->n, &result, 1);
    return result.stats;
}

static double crit(nb_strategy st, const nb_suggestion *x) {
    switch (st) {
    case NB_STRAT_ENTROPY:
    case NB_STRAT_ENTROPY_HARD: return x->stats.entropy + (x->is_candidate ? 1e-6 : 0);
    case NB_STRAT_MINIMAX:
        return -(double)x->stats.max_bucket + 1e-4 * x->stats.entropy + (x->is_candidate ? 1e-7 : 0);
    default: return -x->stats.expected_guesses + (x->is_candidate ? 1e-9 : 0);
    }
}

static int cmp_sugg(const void *a, const void *b) {
    const nb_suggestion *x = (const nb_suggestion *)a, *y = (const nb_suggestion *)b;
    if (x->score != y->score) return x->score > y->score ? -1 : 1;
    return x->guess < y->guess ? -1 : x->guess > y->guess;
}

static uint32_t build_guess_set(nb_solver *s, int cands_only, uint64_t *rng) {
    const nb_dict *d = s->d;
    if (s->full_guesses && !cands_only) {
        reserve_guesses(s, d->n);
        for (uint32_t i = 0; i < d->n; i++) s->gbuf[i] = i;
        return d->n;
    }
    size_t cap = (s->n <= CAND_GUESS_LIMIT ? s->n : CAND_GUESS_SAMPLE) + (cands_only ? 0 : (s->pool ? s->pool_n : d->n));
    reserve_guesses(s, cap);
    uint32_t m = 0;
    if (s->n <= CAND_GUESS_LIMIT) {
        for (uint32_t k = 0; k < s->n; k++) {
            s->gbuf[m++] = s->cands[k];
            s->mark[s->cands[k]] = 1;
        }
    } else {
        for (uint32_t k = 0; k < CAND_GUESS_SAMPLE; k++) {
            uint32_t a = s->cands[nb_rand_below(rng, s->n)];
            if (s->mark[a]) continue;
            s->mark[a] = 1;
            s->gbuf[m++] = a;
        }
    }
    if (!cands_only) {
        if (s->pool) {
            for (uint32_t k = 0; k < s->pool_n; k++)
                if (!s->mark[s->pool[k]]) {
                    s->mark[s->pool[k]] = 1;
                    s->gbuf[m++] = s->pool[k];
                }
        } else {
            for (uint32_t i = 0; i < d->n; i++)
                if (!s->mark[i]) s->gbuf[m++] = i;
        }
    }
    for (uint32_t k = 0; k < m; k++) s->mark[s->gbuf[k]] = 0;
    return m;
}

static const uint32_t *answer_set(nb_solver *s, uint32_t *na, uint64_t *rng) {
    uint32_t want = s->o.sample_size;
    if (!want || s->n <= want) {
        *na = s->n;
        return s->cands;
    }
    if (s->acap < s->n) {
        s->acap = s->n;
        s->abuf = (uint32_t *)nb_xrealloc(s->abuf, s->acap * sizeof(uint32_t));
    }
    memcpy(s->abuf, s->cands, (size_t)s->n * sizeof(uint32_t));
    for (uint32_t i = 0; i < want; i++) {
        uint32_t j = i + nb_rand_below(rng, s->n - i);
        uint32_t t = s->abuf[i];
        s->abuf[i] = s->abuf[j];
        s->abuf[j] = t;
    }
    *na = want;
    return s->abuf;
}

static void sift_worst(nb_suggestion *a, uint32_t k, uint32_t i) {
    for (;;) {
        uint32_t l = 2 * i + 1, r = l + 1, w = i;
        if (l < k && cmp_sugg(&a[l], &a[w]) > 0) w = l;
        if (r < k && cmp_sugg(&a[r], &a[w]) > 0) w = r;
        if (w == i) return;
        nb_suggestion t = a[i];
        a[i] = a[w];
        a[w] = t;
        i = w;
    }
}

/* 把 a[0..m) 中按 cmp_sugg 最好的 k 个排好放到 a[0..k)；k 远小于 m 时用堆，不排整个数组。
 * 排序准则是全序（分数、编号），所以结果与整体 qsort 后取前 k 完全相同。返回 min(k, m)。 */
uint32_t nb_suggestion_top(nb_suggestion *a, uint32_t m, uint32_t k) {
    if (k >= m || (uint64_t)k * 4 >= m) {
        qsort(a, m, sizeof(nb_suggestion), cmp_sugg);
        return k < m ? k : m;
    }
    if (k == 0) return 0;
    for (uint32_t i = k / 2; i-- > 0;) sift_worst(a, k, i);
    for (uint32_t i = k; i < m; i++)
        if (cmp_sugg(&a[i], &a[0]) < 0) {
            a[0] = a[i];
            sift_worst(a, k, 0);
        }
    qsort(a, k, sizeof(nb_suggestion), cmp_sugg);
    return k;
}

/* 计算猜测池统计并按 st 的准则降序排好，结果在 s->sbuf[0..m)。
 * 只保证前 need 个（抽样时还有前 refine_top 个）有序，返回值不超过这个数。 */
static uint32_t rank_full_fast(nb_solver *s, uint32_t need);

static uint32_t rank_guesses(nb_solver *s, nb_strategy st, int cands_only, uint64_t *rng, uint32_t need) {
    /* 全量开局库：全题库猜测、不抽样、E4，候选不太多时走快速内核（结果与下面的通用路径逐位一致） */
    if (s->full_guesses && !cands_only && st == NB_STRAT_EXPECTED && s->n <= NB_FAST_SMALL_MAX &&
        (!s->o.sample_size || s->n <= s->o.sample_size) && !s->no_fast)
        return rank_full_fast(s, need);
    uint32_t m = build_guess_set(s, cands_only, rng);
    uint32_t na;
    const uint32_t *ans = answer_set(s, &na, rng);
    score_guesses(s, s->gbuf, m, ans, na, s->sbuf, s->nth);
    for (uint32_t i = 0; i < m; i++) s->sbuf[i].score = crit(st, &s->sbuf[i]);
    uint32_t keep = need ? need : 1;
    if (na < s->n) {
        uint32_t rt = s->o.refine_top ? s->o.refine_top : 64;
        if (rt > keep) keep = rt;
    }
    m = nb_suggestion_top(s->sbuf, m, keep);
    if (na < s->n) {
        uint32_t top = s->o.refine_top ? s->o.refine_top : 64;
        if (top > m) top = m;
        uint32_t *ids = (uint32_t *)nb_xmalloc((size_t)top * sizeof(uint32_t));
        for (uint32_t i = 0; i < top; i++) ids[i] = s->sbuf[i].guess;
        score_guesses(s, ids, top, s->cands, s->n, s->sbuf, s->nth);
        free(ids);
        for (uint32_t i = 0; i < top; i++) s->sbuf[i].score = crit(st, &s->sbuf[i]);
        qsort(s->sbuf, top, sizeof(nb_suggestion), cmp_sugg);
        m = top; /* 只保留精确统计过的部分，避免与抽样估计混排 */
    }
    return m;
}

/* ---------------------------------------------------------------- 分桶（物化） */

typedef struct {
    uint32_t *list;  /* 按桶分组的候选 */
    uint32_t *start; /* nb+1 */
    nb_fb *code;     /* nb */
    uint32_t nb;
} buckets_t;

static void buckets_free(buckets_t *B) {
    free(B->list);
    free(B->start);
    free(B->code);
}

static void make_buckets(nb_solver *s, uint32_t g, const uint32_t *S, uint32_t n, buckets_t *B) {
    const nb_dict *d = s->d;
    nb_fb win = nb_fb_win(s->len);
    uint32_t gc = s->o.commutative ? d->cls[g] : NB_NONE;
    const uint8_t *gs = nb_dsyms(d, g);
    nb_fb *codes = (nb_fb *)nb_xmalloc((size_t)(n ? n : 1) * sizeof(nb_fb));
    uint32_t *hist = s->thist[0], *touch = s->ttouch[0];
    uint32_t t = 0;
    for (uint32_t k = 0; k < n; k++) {
        uint32_t a = S[k];
        nb_fb c = (gc != NB_NONE && d->cls[a] == gc) ? win : nb_fb_calc(gs, nb_dsyms(d, a), s->len);
        codes[k] = c;
        if (hist[c]++ == 0) touch[t++] = c;
    }
    B->nb = t;
    B->start = (uint32_t *)nb_xmalloc(((size_t)t + 1) * sizeof(uint32_t));
    B->code = (nb_fb *)nb_xmalloc((size_t)(t ? t : 1) * sizeof(nb_fb));
    B->list = (uint32_t *)nb_xmalloc((size_t)(n ? n : 1) * sizeof(uint32_t));
    uint32_t off = 0;
    for (uint32_t q = 0; q < t; q++) {
        uint32_t c = touch[q], h = hist[c];
        B->code[q] = (nb_fb)c;
        B->start[q] = off;
        hist[c] = off; /* 暂存写入位置 */
        off += h;
    }
    B->start[t] = off;
    for (uint32_t k = 0; k < n; k++) B->list[hist[codes[k]]++] = S[k];
    for (uint32_t q = 0; q < t; q++) hist[B->code[q]] = 0;
    free(codes);
}

/* 候选按等式计数；开启交换律时，同类的多个等式可一次全部猜中。 */
static int one_winning_class(const nb_solver *s, const uint32_t *ids, uint32_t n) {
    if (n <= 1) return 1;
    if (!s->o.commutative) return 0;
    uint32_t cls = s->d->cls[ids[0]];
    for (uint32_t i = 1; i < n; i++) if (s->d->cls[ids[i]] != cls) return 0;
    return 1;
}

static double subset_lower_bound(const nb_solver *s, const uint32_t *ids, uint32_t n) {
    if (n <= 1) return 1;
    if (!s->o.commutative) return 2.0 - 1.0 / n;
    if (n > 64) return 1.0; /* 大集合使用保守界，避免为估值重复排序。 */
    uint32_t largest = 1;
    for (uint32_t i = 0; i < n; i++) {
        uint32_t count = 0;
        for (uint32_t j = 0; j < n; j++) count += s->d->cls[ids[i]] == s->d->cls[ids[j]];
        if (count > largest) largest = count;
    }
    return 2.0 - (double)largest / n;
}

/* 在集合 S 内，用小探测池 ∪ S 作为猜测，返回最佳 E4 期望步数（含下一次猜测）。 */
static double best_expected_in(nb_solver *s, const uint32_t *S, uint32_t n, uint32_t *best_guess) {
    if (one_winning_class(s, S, n)) {
        if (best_guess) *best_guess = S[0];
        return 1;
    }
    if (n == 2) {
        if (best_guess) *best_guess = S[0];
        return 1.5;
    }
    uint32_t np = s->pool ? (s->pool_n < SMALL_POOL ? s->pool_n : SMALL_POOL) : 0;
    uint32_t m = 0;
    uint32_t *gl = (uint32_t *)nb_xmalloc(((size_t)n + np) * sizeof(uint32_t));
    for (uint32_t k = 0; k < n; k++) {
        gl[m++] = S[k];
        s->mark[S[k]] = 1;
    }
    for (uint32_t k = 0; k < np; k++)
        if (!s->mark[s->pool[k]]) gl[m++] = s->pool[k];
    for (uint32_t k = 0; k < n; k++) s->mark[S[k]] = 0;
    nb_suggestion *st = (nb_suggestion *)nb_xmalloc((size_t)m * sizeof(nb_suggestion));
    /* 子集内“是否候选”按 S 判断 */
    uint8_t *saved = (uint8_t *)nb_xmalloc(m);
    for (uint32_t k = 0; k < m; k++) saved[k] = s->incand[gl[k]];
    for (uint32_t k = 0; k < m; k++) s->incand[gl[k]] = k < n;
    score_guesses(s, gl, m, S, n, st, s->nth);
    for (uint32_t k = 0; k < m; k++) s->incand[gl[k]] = saved[k];
    double best = 1e30;
    uint32_t bg = S[0];
    for (uint32_t k = 0; k < m; k++) {
        double v = st[k].stats.expected_guesses - (k < n ? 1e-9 : 0);
        if (v < best) {
            best = v;
            bg = gl[k];
        }
    }
    free(saved);
    free(st);
    free(gl);
    if (best_guess) *best_guess = bg;
    return best;
}

/* E5：两步前瞻的期望步数（含本次）。 */
static double two_step(nb_solver *s, uint32_t g) {
    buckets_t B;
    make_buckets(s, g, s->cands, s->n, &B);
    nb_fb win = nb_fb_win(s->len);
    double total = 1;
    for (uint32_t q = 0; q < B.nb; q++) {
        if (B.code[q] == win) continue;
        uint32_t sz = B.start[q + 1] - B.start[q];
        total += (double)sz / s->n * best_expected_in(s, B.list + B.start[q], sz, NULL);
    }
    buckets_free(&B);
    return total;
}

/* ML-2：用价值网络估计每个桶还需几步。没有模型时退化为 f 曲线（即 E4）。 */
static double value_of_set(nb_solver *s, const uint32_t *S, uint32_t n, int rows) {
    if (one_winning_class(s, S, n)) return 1;
    if (n == 2) return 1.5;
    if (!s->o.value) return f_of(s, n);
    float x[NB_FEATURES];
    nb_features(s->d, S, n, rows, x);
    double v = nb_mlp_eval(s->o.value, x);
    double lb = subset_lower_bound(s, S, n);
    if (!isfinite(v)) return f_of(s, n);
    return v < lb ? lb : v;
}

static double value_total(nb_solver *s, uint32_t g) {
    buckets_t B;
    make_buckets(s, g, s->cands, s->n, &B);
    nb_fb win = nb_fb_win(s->len);
    double total = 1;
    for (uint32_t q = 0; q < B.nb; q++) {
        if (B.code[q] == win) continue;
        uint32_t sz = B.start[q + 1] - B.start[q];
        total += (double)sz / s->n * value_of_set(s, B.list + B.start[q], sz, s->rows + 1);
    }
    buckets_free(&B);
    return total;
}

int nb_action_features(nb_solver *s, uint32_t g, float *out) {
    memset(out, 0, NB_ACTION_FEATURES * sizeof(float));
    if (s->n == 0 || g >= s->d->n) return NB_ACTION_FEATURES;
    nb_suggestion x;
    score_guesses(s, &g, 1, s->cands, s->n, &x, 1);
    double n = s->n, ln = log2(n);
    out[0] = (float)(ln > 0 ? x.stats.entropy / ln : 0);
    out[1] = (float)(x.stats.entropy / 16.0);
    out[2] = (float)x.stats.p_win;
    out[3] = (float)(x.stats.max_bucket / n);
    out[4] = (float)(log2(1 + x.stats.expected_rest) / 20.0);
    out[5] = (float)(x.stats.buckets / n);
    out[6] = (float)s->incand[g];
    out[7] = (float)(x.stats.expected_guesses / 6.0);
    out[8] = (float)(value_total(s, g) / 6.0);
    out[9] = (float)(ln / 20.0);
    out[10] = (float)s->rows / 6.0f;
    out[11] = (float)(x.stats.expected_rest / n);
    return NB_ACTION_FEATURES;
}

/* ---------------------------------------------------------------- 残局精确解 */

static uint64_t set_key(const uint32_t *S, uint32_t n) {
    uint64_t h = nb_fnv1a(S, (size_t)n * sizeof(uint32_t), 1469598103934665603ULL);
    return h ? h : 1;
}

static double exact_rec(nb_solver *s, const uint32_t *S, uint32_t n, int depth, double cutoff, uint32_t *best_guess) {
    if (one_winning_class(s, S, n)) {
        *best_guess = S[0];
        return 1;
    }
    if (n == 2) {
        *best_guess = S[0];
        return 1.5;
    }
    uint64_t key = set_key(S, n);
    uint32_t mask = (1u << MEMO_BITS) - 1, slot = (uint32_t)key & mask;
    for (uint32_t p = 0; p < 8; p++) {
        memo_e *e = &s->memo[(slot + p) & mask];
        if (e->key == 0) break;
        if (e->key == key && e->n == n) {
            *best_guess = e->guess;
            return e->val;
        }
    }
    if (depth >= EXACT_MAX_DEPTH) return best_expected_in(s, S, n, best_guess);

    /* 猜测：S 的全部成员 + 小探测池中按 E4 最好的几个 */
    uint32_t np = s->pool ? (s->pool_n < SMALL_POOL ? s->pool_n : SMALL_POOL) : 0;
    uint32_t *gl = (uint32_t *)nb_xmalloc(((size_t)n + np) * sizeof(uint32_t));
    uint32_t m = 0;
    for (uint32_t k = 0; k < n; k++) {
        gl[m++] = S[k];
        s->mark[S[k]] = 1;
    }
    for (uint32_t k = 0; k < np; k++)
        if (!s->mark[s->pool[k]]) gl[m++] = s->pool[k];
    for (uint32_t k = 0; k < n; k++) s->mark[S[k]] = 0;
    nb_suggestion *st = (nb_suggestion *)nb_xmalloc((size_t)m * sizeof(nb_suggestion));
    uint8_t *saved = (uint8_t *)nb_xmalloc(m);
    for (uint32_t k = 0; k < m; k++) saved[k] = s->incand[gl[k]];
    for (uint32_t k = 0; k < m; k++) s->incand[gl[k]] = k < n;
    score_guesses(s, gl, m, S, n, st, 1);
    for (uint32_t k = 0; k < m; k++) s->incand[gl[k]] = saved[k];
    free(saved);
    /* 探测只保留最好的 EXACT_PROBES 个；全部按 E4 排序 */
    for (uint32_t k = 0; k < m; k++) st[k].score = -st[k].stats.expected_guesses + (k < n ? 1e-9 : 0);
    qsort(st, m, sizeof(nb_suggestion), cmp_sugg);
    uint32_t kept = 0, probes = 0;
    for (uint32_t k = 0; k < m; k++) {
        int cand = 0;
        for (uint32_t q = 0; q < n; q++)
            if (S[q] == st[k].guess) {
                cand = 1;
                break;
            }
        if (!cand && (probes >= EXACT_PROBES || st[k].stats.buckets <= 1)) continue;
        if (!cand) probes++;
        st[kept++] = st[k];
    }

    double best = cutoff;
    uint32_t bg = S[0];
    int found = 0;
    nb_fb win = nb_fb_win(s->len);
    for (uint32_t k = 0; k < kept; k++) {
        uint32_t g = st[k].guess;
        buckets_t B;
        make_buckets(s, g, S, n, &B);
        double lb = 1;
        for (uint32_t q = 0; q < B.nb; q++)
            if (B.code[q] != win) lb += (double)(B.start[q + 1] - B.start[q]) / n * subset_lower_bound(s, B.list + B.start[q], B.start[q + 1] - B.start[q]);
        if (lb >= best) {
            buckets_free(&B);
            continue;
        }
        double val = 1, rem = lb - 1;
        int pruned = 0;
        for (uint32_t q = 0; q < B.nb && !pruned; q++) {
            if (B.code[q] == win) continue;
            uint32_t sz = B.start[q + 1] - B.start[q];
            double p = (double)sz / n;
            rem -= p * subset_lower_bound(s, B.list + B.start[q], sz);
            uint32_t sub_guess;
            double sub_cut = (best - val - rem) / p;
            double v = exact_rec(s, B.list + B.start[q], sz, depth + 1, sub_cut, &sub_guess);
            val += p * v;
            if (val + rem >= best) pruned = 1;
        }
        buckets_free(&B);
        if (!pruned && val < best) {
            best = val;
            bg = g;
            found = 1;
        }
    }
    free(st);
    free(gl);
    *best_guess = bg;
    if (found && cutoff >= 1e29) {
        memo_e *e = &s->memo[slot];
        for (uint32_t p = 0; p < 8; p++) {
            memo_e *c = &s->memo[(slot + p) & mask];
            if (c->key == 0 || (c->key == key && c->n == n)) {
                e = c;
                break;
            }
        }
        e->key = key;
        e->n = n;
        e->val = best;
        e->guess = bg;
    }
    return found ? best : cutoff;
}

static uint32_t exact_choose(nb_solver *s) {
    memset(s->memo, 0, ((size_t)1 << MEMO_BITS) * sizeof(memo_e));
    uint32_t g = s->cands[0];
    exact_rec(s, s->cands, s->n, 0, 1e30, &g);
    return g;
}

/* ---------------------------------------------------------------- 策略 */

static void fill_stats(nb_solver *s, nb_suggestion *out, uint32_t k) {
    uint32_t *ids = (uint32_t *)nb_xmalloc((size_t)(k ? k : 1) * sizeof(uint32_t));
    double *sc = (double *)nb_xmalloc((size_t)(k ? k : 1) * sizeof(double));
    for (uint32_t i = 0; i < k; i++) {
        ids[i] = out[i].guess;
        sc[i] = out[i].score;
    }
    score_guesses(s, ids, k, s->cands, s->n, out, s->nth);
    for (uint32_t i = 0; i < k; i++) out[i].score = sc[i];
    free(ids);
    free(sc);
}

static int suggest_freq(nb_solver *s, nb_suggestion *out, int k) {
    const nb_dict *d = s->d;
    int len = s->len;
    uint32_t pos[NB_MAX_LEN][NB_SYMBOLS], pres[NB_SYMBOLS];
    memset(pos, 0, sizeof(pos));
    memset(pres, 0, sizeof(pres));
    for (uint32_t q = 0; q < s->n; q++) {
        const uint8_t *x = nb_dsyms(d, s->cands[q]);
        unsigned seen = 0;
        for (int i = 0; i < len; i++) {
            pos[i][x[i]]++;
            seen |= 1u << x[i];
        }
        for (int c = 0; c < NB_SYMBOLS; c++)
            if (seen & (1u << c)) pres[c]++;
    }
    reserve_guesses(s, s->n);
    double n = s->n;
    for (uint32_t q = 0; q < s->n; q++) {
        const uint8_t *x = nb_dsyms(d, s->cands[q]);
        unsigned seen = 0;
        double sc = 0;
        for (int i = 0; i < len; i++) {
            sc += pos[i][x[i]] / n;
            if (!(seen & (1u << x[i]))) {
                /* 新字符：越接近“一半候选含有”越有信息 */
                double p = pres[x[i]] / n;
                sc += p * (1 - p) * 2;
                seen |= 1u << x[i];
            }
        }
        s->sbuf[q].guess = s->cands[q];
        s->sbuf[q].score = sc;
        s->sbuf[q].is_candidate = 1;
    }
    qsort(s->sbuf, s->n, sizeof(nb_suggestion), cmp_sugg);
    uint32_t m = (uint32_t)k < s->n ? (uint32_t)k : s->n;
    memcpy(out, s->sbuf, m * sizeof(nb_suggestion));
    fill_stats(s, out, m);
    return (int)m;
}

static int suggest_random(nb_solver *s, nb_suggestion *out, int k) {
    uint32_t m = (uint32_t)k < s->n ? (uint32_t)k : s->n;
    for (uint32_t i = 0; i < m; i++) {
        uint32_t g;
        int dup;
        do {
            g = s->cands[nb_rand_below(&s->rng, s->n)];
            dup = 0;
            for (uint32_t j = 0; j < i; j++)
                if (out[j].guess == g) dup = 1;
        } while (dup);
        out[i].guess = g;
        out[i].score = 0;
    }
    fill_stats(s, out, m);
    return (int)m;
}

typedef double (*rescore_fn)(nb_solver *s, uint32_t g);

static double policy_score(nb_solver *s, uint32_t g) {
    float x[NB_ACTION_FEATURES];
    nb_action_features(s, g, x);
    double score = nb_mlp_eval(s->o.policy, x);
    return isfinite(score) ? score : -1e30;
}

static int suggest_rescored(nb_solver *s, nb_suggestion *out, int k, uint32_t K, rescore_fn fn, int minimize,
                            uint64_t *rng) {
    uint32_t m = rank_guesses(s, NB_STRAT_EXPECTED, 0, rng, K);
    if (K > m) K = m;
    nb_suggestion *top = (nb_suggestion *)nb_xmalloc((size_t)(K ? K : 1) * sizeof(nb_suggestion));
    memcpy(top, s->sbuf, (size_t)K * sizeof(nb_suggestion));
    for (uint32_t i = 0; i < K; i++) {
        double v = fn(s, top[i].guess);
        top[i].score = minimize ? -v : v;
    }
    qsort(top, K, sizeof(nb_suggestion), cmp_sugg);
    uint32_t outn = (uint32_t)k < K ? (uint32_t)k : K;
    memcpy(out, top, outn * sizeof(nb_suggestion));
    free(top);
    return (int)outn;
}

static int suggest_impl(nb_solver *s, nb_suggestion *out, int k, uint64_t *rng) {
    if (s->n == 0 || k <= 0) return 0;
    switch (s->strat) {
    case NB_STRAT_RANDOM: return suggest_random(s, out, k);
    case NB_STRAT_FREQ: return suggest_freq(s, out, k);
    case NB_STRAT_LOOKAHEAD:
        return suggest_rescored(s, out, k, s->o.lookahead_k ? s->o.lookahead_k : 8, two_step, 1, rng);
    case NB_STRAT_VALUE: return suggest_rescored(s, out, k, s->o.top_k ? s->o.top_k : 16, value_total, 1, rng);
    default: {
        /* ML-3 没有策略模型时退化为 E4 */
        if (s->strat == NB_STRAT_POLICY && s->o.policy)
            return suggest_rescored(s, out, k, s->o.top_k ? s->o.top_k : 16, policy_score, 0, rng);
        nb_strategy st = s->strat == NB_STRAT_POLICY ? NB_STRAT_EXPECTED : s->strat;
        uint32_t m = rank_guesses(s, st, st == NB_STRAT_ENTROPY_HARD, rng, (uint32_t)k);
        uint32_t outn = (uint32_t)k < m ? (uint32_t)k : m;
        memcpy(out, s->sbuf, outn * sizeof(nb_suggestion));
        return (int)outn;
    }
    }
}

int nb_solver_suggest(nb_solver *s, nb_suggestion *out, int k) {
    if (s->rows == 0) {
        uint64_t r = s->o.seed ^ 0x0F0F0F0FULL;
        return suggest_impl(s, out, k, &r);
    }
    return suggest_impl(s, out, k, &s->rng);
}

static int uses_endgame(nb_strategy st) {
    return st == NB_STRAT_EXPECTED || st == NB_STRAT_LOOKAHEAD || st == NB_STRAT_VALUE || st == NB_STRAT_POLICY;
}

static uint32_t final_turn_guess(const nb_solver *s) {
    uint32_t best = s->cands[0];
    if (!s->o.commutative) return best;
    uint32_t *counts = (uint32_t *)nb_xcalloc(s->d->n, sizeof(uint32_t));
    for (uint32_t i = 0; i < s->n; i++) counts[s->d->cls[s->cands[i]]]++;
    for (uint32_t i = 1; i < s->n; i++)
        if (counts[s->d->cls[s->cands[i]]] > counts[s->d->cls[best]]) best = s->cands[i];
    free(counts);
    return best;
}

uint32_t nb_solver_choose(nb_solver *s) {
    if (s->n == 0) return NB_NONE;
    if (s->strat == NB_STRAT_RANDOM) return s->cands[nb_rand_below(&s->rng, s->n)];
    if (s->n <= 2) return s->cands[0];
    if (s->o.max_rows > 0 && s->rows + 1 >= s->o.max_rows) return final_turn_guess(s);
    if (s->o.book && s->o.book_moves && !s->off_book && s->rows <= 1) {
        uint32_t g;
        if (nb_book_lookup(s->o.book, s->gid, s->gfb, s->rows, &g)) return g;
    }
    if (s->rows == 0 && s->root_valid) return s->root;
    if (s->o.endgame && s->n <= s->o.endgame && uses_endgame(s->strat)) return exact_choose(s);
    nb_suggestion best;
    if (nb_solver_suggest(s, &best, 1) < 1) return s->cands[0];
    if (s->rows == 0) nb_solver_set_root(s, best.guess);
    return best.guess;
}

/* ---------------------------------------------------------------- 全量开局库用的内部接口 */

/* 快速内核的 G/D 表，覆盖 0..gmax */
static void ensure_ftab(nb_solver *s, uint32_t gmax) {
    if (s->ft.G && s->ft.gmax >= gmax) return;
    free(s->ft.G);
    free(s->ft.D);
    free(s->ft.F);
    s->ft.commutative = s->o.commutative;
    s->ft.win = nb_fb_win(s->len);
    s->ft.gmax = gmax;
    s->ft.G = (int64_t *)nb_xmalloc(((size_t)gmax + 2) * sizeof(int64_t));
    s->ft.D = (int64_t *)nb_xmalloc(((size_t)gmax + 2) * sizeof(int64_t));
    s->ft.F = (int64_t *)nb_xmalloc(((size_t)gmax + 2) * sizeof(int64_t));
    s->ft.G[0] = 0;
    for (uint32_t h = 1; h <= gmax + 1; h++) s->ft.G[h] = (s->o.commutative && h == 1) ? NB_FQ_ONE : gq_of(s, h);
    for (uint32_t h = 0; h <= gmax; h++) s->ft.D[h] = s->ft.G[h + 1] - s->ft.G[h];
    for (uint32_t h = 0; h <= gmax; h++) s->ft.F[h] = (int64_t)h * NB_FQ_ONE - s->ft.G[h];
}

void nb_solver_set_full(nb_solver *s, int on) { s->full_guesses = on; }

/* 外部（GPU）已算好的每个猜测的 Σ（与 nb_fast_sum_small 定义相同）；NULL 取消。返回此前被采用的次数。 */
uint32_t nb_solver_set_sums(nb_solver *s, const int64_t *sums) {
    uint32_t u = s->ext_used;
    s->ext_sums = sums;
    s->ext_used = 0;
    return u;
}

/* E4 的 G 表：G[h]（h ≤ NB_FAST_SMALL_MAX + 1），2^-23 定标 */
const int64_t *nb_solver_e4_gtab(nb_solver *s) {
    ensure_ftab(s, NB_FAST_SMALL_MAX);
    return s->ft.G;
}

/* 全题库猜测 × 当前候选（n ≤ NB_FAST_SMALL_MAX），单线程，直接维护前 need 名。返回个数。 */
static uint32_t rank_full_fast(nb_solver *s, uint32_t need) {
    const nb_dict *d = s->d;
    ensure_ftab(s, NB_FAST_SMALL_MAX);
    if (!s->fset) s->fset = nb_fset_new();
    if (!s->fscr) s->fscr = nb_fscr_new();
    int loaded = !s->ext_sums;
    if (loaded) nb_fset_load(s->fset, d, s->cands, s->n, s->o.commutative);
    else s->ext_used++;
    if (need < 1) need = 1;
    if (need > d->n) need = d->n;
    reserve_guesses(s, need);
    nb_suggestion *top = s->sbuf;
    uint32_t k = 0;
    for (uint32_t g = 0; g < d->n; g++) {
        int64_t sum = s->ext_sums ? s->ext_sums[g] : 0;
        if (!s->ext_sums || sum == NB_ACCEL_REDO) { /* 加速器没算的个别猜测由 CPU 补算 */
            if (!loaded) nb_fset_load(s->fset, d, s->cands, s->n, s->o.commutative);
            loaded = 1;
            sum = nb_fast_sum_small(&s->ft, s->fset, d, g, s->fscr);
        }
        nb_suggestion x;
        memset(&x, 0, sizeof x);
        x.guess = g;
        x.is_candidate = s->incand[g];
        x.stats.expected_guesses = nb_fq_expected(sum, s->n);
        x.score = crit(NB_STRAT_EXPECTED, &x);
        if (k < need) {
            top[k++] = x;
            if (k == need)
                for (uint32_t i = k / 2; i-- > 0;) sift_worst(top, k, i);
        } else if (cmp_sugg(&x, &top[0]) < 0) {
            top[0] = x;
            sift_worst(top, k, 0);
        }
    }
    qsort(top, k, sizeof(nb_suggestion), cmp_sugg);
    return k;
}

/* 第 1 步：全部候选（通常是整个题库）× ids，多线程，大集合内核 */
typedef struct {
    nb_solver *s;
    const uint32_t *ids;
    nb_suggestion *out;
    nb_fscr **scr;
} fast_job;

static void fast_range(void *ctx, uint32_t b, uint32_t e, int tid) {
    fast_job *j = (fast_job *)ctx;
    nb_solver *s = j->s;
    for (uint32_t i = b; i < e; i++) {
        uint32_t g = j->ids[i];
        int64_t sum = nb_fast_sum_big(&s->ft, s->fset, s->d, g, j->scr[tid]);
        nb_suggestion *x = &j->out[i];
        memset(x, 0, sizeof *x);
        x->guess = g;
        x->is_candidate = s->incand[g];
        x->stats.expected_guesses = nb_fq_expected(sum, s->n);
        x->score = crit(NB_STRAT_EXPECTED, x);
    }
}

void nb_solver_fast_e4(nb_solver *s, const uint32_t *ids, uint32_t n, nb_suggestion *out) {
    ensure_ftab(s, s->n);
    if (!s->fset) s->fset = nb_fset_new();
    if (nb_fset_size(s->fset) != s->n) nb_fset_load(s->fset, s->d, s->cands, s->n, 0);
    fast_job j = {s, ids, out, (nb_fscr **)nb_xmalloc((size_t)s->nth * sizeof(nb_fscr *))};
    for (int t = 0; t < s->nth; t++) j.scr[t] = nb_fscr_new();
    nb_parallel_for(s->nth, n, 8, fast_range, &j);
    for (int t = 0; t < s->nth; t++) nb_fscr_free(j.scr[t]);
    free(j.scr);
}

void nb_solver_set_pool(nb_solver *s, const uint32_t *ids, uint32_t n) {
    free(s->pool);
    s->pool = NULL;
    s->pool_n = 0;
    if (!n) return;
    s->pool = (uint32_t *)nb_xmalloc((size_t)n * sizeof(uint32_t));
    memcpy(s->pool, ids, (size_t)n * sizeof(uint32_t));
    s->pool_n = n;
}

/* ids 中每个猜测对当前全部候选的精确 E4 统计，score 为 E4 排序准则。 */
void nb_solver_score_e4(nb_solver *s, const uint32_t *ids, uint32_t n, nb_suggestion *out) {
    score_guesses(s, ids, n, s->cands, s->n, out, s->nth);
    for (uint32_t i = 0; i < n; i++) out[i].score = crit(NB_STRAT_EXPECTED, &out[i]);
}

/* 当前局面按 E4 最好的 k 个猜测（猜测集合由 full_guesses / pool 决定）。返回个数。 */
uint32_t nb_solver_top_e4(nb_solver *s, uint32_t *ids, uint32_t k) {
    if (!s->n || !k) return 0;
    uint64_t r = s->o.seed ^ 0x70B5EEDULL;
    uint32_t m = rank_guesses(s, NB_STRAT_EXPECTED, 0, &r, k);
    if (m > k) m = k;
    for (uint32_t i = 0; i < m; i++) ids[i] = s->sbuf[i].guess;
    return m;
}

/* 与 nb_solver_choose 的选择相同（不查开局库、不走最后机会），并给出该选择的期望步数（含本次）：
 * 残局为精确搜索值，否则为 E4 值。 */
uint32_t nb_solver_choose_value(nb_solver *s, double *value) {
    *value = 0;
    if (s->n == 0) return NB_NONE;
    if (one_winning_class(s, s->cands, s->n)) {
        *value = 1;
        return s->cands[0];
    }
    if (s->n == 2) {
        *value = 1.5;
        return s->cands[0];
    }
    if (s->o.endgame && s->n <= s->o.endgame && uses_endgame(s->strat)) {
        memset(s->memo, 0, ((size_t)1 << MEMO_BITS) * sizeof(memo_e));
        uint32_t g = s->cands[0];
        *value = exact_rec(s, s->cands, s->n, 0, 1e30, &g);
        return g;
    }
    nb_suggestion best;
    if (nb_solver_suggest(s, &best, 1) < 1) return s->cands[0];
    *value = best.stats.expected_guesses;
    return best.guess;
}

/* 影响评分结果的设置的指纹：f 曲线、交换律、残局阈值、题库。用于断点续跑时校验。 */
uint64_t nb_solver_fingerprint(const nb_solver *s) {
    uint64_t h = nb_fnv1a(s->ftab, sizeof(s->ftab), 1469598103934665603ULL);
    for (uint32_t x = CURVE_TAB + 1; x < (1u << 22); x *= 2) {
        float v = f_of(s, x);
        h = nb_fnv1a(&v, sizeof v, h);
    }
    int32_t cfg[5] = {s->len, s->o.commutative, (int32_t)s->o.endgame, (int32_t)s->strat, 2 /* 计分版本：整数精确累加 */};
    h = nb_fnv1a(cfg, sizeof cfg, h);
    return nb_fnv1a(&s->d->hash, sizeof s->d->hash, h);
}

void nb_solver_set_fast(nb_solver *s, int on) { s->no_fast = !on; }
