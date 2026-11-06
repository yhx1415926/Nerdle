/* 基准测试与对局回放导出（JSON，供 Manim 使用）。 */
#include "nb_internal.h"

void nb_solver_set_root(nb_solver *s, uint32_t root);

#define BENCH_MAX_STEPS 20

typedef struct {
    const nb_dict *d;
    nb_strategy st;
    const nb_solver_opts *o;
    const uint32_t *answers;
    uint32_t *steps;
    nb_solver **solvers;
    double *ms;
    uint32_t total;
    nb_progress_fn progress;
    void *pctx;
    volatile uint32_t done;
    volatile uint32_t cancelled;
    nb_cancel_fn cancel;
} bench_ctx;

/* 用求解器完整解一题，返回步数（失败返回 BENCH_MAX_STEPS+1）。 */
static int play(nb_solver *s, const nb_dict *d, uint32_t answer, int commutative, bench_ctx *ctx) {
    int steps = 0;
    for (;;) {
        if (nb_atomic_add(&ctx->cancelled, 0)) return 0;
        uint32_t g = nb_solver_choose(s);
        steps++;
        if (g == NB_NONE) return BENCH_MAX_STEPS + 1;
        if (g == answer || (commutative && d->cls[g] == d->cls[answer])) return steps;
        if (steps >= BENCH_MAX_STEPS) return BENCH_MAX_STEPS + 1;
        nb_fb fb = nb_fb_calc(nb_dsyms(d, g), nb_dsyms(d, answer), d->len);
        nb_solver_apply(s, g, fb);
    }
}

static void bench_range(void *ctx, uint32_t b, uint32_t e, int tid) {
    bench_ctx *c = (bench_ctx *)ctx;
    nb_solver *s = c->solvers[tid];
    double t0 = nb_now_ms();
    for (uint32_t i = b; i < e; i++) {
        if (tid == 0 && c->cancel && c->cancel(c->pctx)) nb_atomic_add(&c->cancelled, 1);
        if (nb_atomic_add(&c->cancelled, 0)) break;
        nb_solver_reset(s);
        nb_solver_seed(s, c->o->seed ^ ((uint64_t)c->answers[i] * 0x9E3779B97F4A7C15ULL));
        c->steps[i] = (uint32_t)play(s, c->d, c->answers[i], c->o->commutative, c);
    }
    c->ms[tid] += nb_now_ms() - t0;
    uint32_t done = nb_atomic_add(&c->done, e - b);
    if (tid == 0 && c->progress) c->progress(c->pctx, done, c->total);
}

int nb_bench(const nb_dict *d, nb_strategy st, const nb_solver_opts *o, const uint32_t *answers, uint32_t n,
             nb_bench_result *out, uint32_t *steps_out, nb_progress_fn progress, void *ctx) {
    return nb_bench_interruptible(d, st, o, answers, n, out, steps_out, progress, ctx, NULL);
}

int nb_bench_interruptible(const nb_dict *d, nb_strategy st, const nb_solver_opts *o, const uint32_t *answers,
             uint32_t n, nb_bench_result *out, uint32_t *steps_out, nb_progress_fn progress, void *ctx,
             nb_cancel_fn cancel) {
    memset(out, 0, sizeof(*out));
    if (n == 0) return NB_E_ARG;
    if (cancel && cancel(ctx)) return NB_E_CANCELLED;
    int threads = nb_resolve_threads(o->threads);
    /* 第 1 手对所有题相同：先用多线程算一次，再交给各线程的单线程求解器 */
    uint32_t root = NB_NONE;
    nb_solver *rs = nb_solver_new(d, st, o);
    if (!rs) return NB_E_ARG; /* 例如模型维度不对：后面每个线程的求解器也会创建失败 */
    if (st != NB_STRAT_RANDOM && !(o->book && o->book_moves)) root = nb_solver_choose(rs);
    nb_solver_free(rs);
    nb_solver_opts so = *o;
    so.threads = 1;
    bench_ctx c;
    memset(&c, 0, sizeof(c));
    c.d = d;
    c.st = st;
    c.o = &so;
    c.answers = answers;
    c.total = n;
    c.progress = progress;
    c.pctx = ctx;
    c.cancel = cancel;
    c.steps = steps_out ? steps_out : (uint32_t *)nb_xmalloc((size_t)n * sizeof(uint32_t));
    c.solvers = (nb_solver **)nb_xmalloc((size_t)threads * sizeof(nb_solver *));
    c.ms = (double *)nb_xcalloc((size_t)threads, sizeof(double));
    for (int t = 0; t < threads; t++) {
        c.solvers[t] = nb_solver_new(d, st, &so);
        if (root != NB_NONE) nb_solver_set_root(c.solvers[t], root);
    }
    uint32_t chunk = n / (uint32_t)(threads * 16) + 1;
    if (chunk > 64) chunk = 64;
    nb_parallel_for(threads, n, chunk, bench_range, &c);

    if (nb_atomic_add(&c.cancelled, 0)) {
        for (int t = 0; t < threads; t++) nb_solver_free(c.solvers[t]);
        free(c.solvers); free(c.ms);
        if (!steps_out) free(c.steps);
        return NB_E_CANCELLED;
    }

    uint64_t sum = 0, moves = 0;
    int maxr = o->max_rows > 0 && o->max_rows <= NB_MAX_ROWS ? o->max_rows : NB_DEFAULT_ROWS;
    for (uint32_t i = 0; i < n; i++) {
        uint32_t k = c.steps[i];
        moves += k;
        if (k > BENCH_MAX_STEPS) {
            sum += k;
            if ((int)k > out->worst) out->worst = (int)k;
            out->fails++;
            out->hist[maxr + 1]++;
            continue;
        }
        sum += k;
        if ((int)k > out->worst) out->worst = (int)k;
        if ((int)k > maxr) {
            out->fails++;
            out->hist[maxr + 1]++;
        } else out->hist[k]++;
    }
    out->games = n;
    out->avg = (double)sum / (double)n;
    double cpu = 0;
    for (int t = 0; t < threads; t++) cpu += c.ms[t];
    out->ms_per_game = cpu / n;
    out->ms_per_move = moves ? cpu / (double)moves : 0;
    for (int t = 0; t < threads; t++) nb_solver_free(c.solvers[t]);
    free(c.solvers);
    free(c.ms);
    if (!steps_out) free(c.steps);
    return NB_OK;
}

/* ---------------------------------------------------------------- 回放 JSON */

static void json_eq(FILE *f, const nb_dict *d, uint32_t i) {
    char buf[NB_MAX_LEN + 1];
    nb_format_syms(nb_dsyms(d, i), d->len, buf);
    fprintf(f, "\"%s\"", buf);
}

static int cmp_desc(const void *a, const void *b) {
    uint32_t x = *(const uint32_t *)a, y = *(const uint32_t *)b;
    return x > y ? -1 : x < y;
}

int nb_replay_json(const nb_dict *d, nb_strategy st, const nb_solver_opts *o, uint32_t answer, int top_k,
                   const char *path) {
    if (answer >= d->n) return -NB_E_ARG;
    /* 先建求解器再开文件：参数无效时既不崩溃，也不留下半截 JSON。 */
    nb_solver *s = nb_solver_new(d, st, o);
    if (!s) return -NB_E_ARG;
    FILE *f = fopen(path, "w");
    if (!f) {
        nb_solver_free(s);
        return -NB_E_IO;
    }
    if (top_k < 1) top_k = 1;
    if (top_k > 50) top_k = 50;
    nb_suggestion *sg = (nb_suggestion *)nb_xmalloc((size_t)top_k * sizeof(nb_suggestion));
    uint32_t *hist = (uint32_t *)nb_xmalloc((size_t)nb_pow3(d->len) * sizeof(uint32_t));
    fprintf(f, "{\n  \"version\": 1,\n  \"len\": %d,\n  \"strategy\": \"%s\",\n  \"strategy_title\": \"%s\",\n", d->len,
            nb_strategy_name(st), nb_strategy_title(st));
    fprintf(f, "  \"dict_size\": %u,\n  \"answer\": ", d->n);
    json_eq(f, d, answer);
    fprintf(f, ",\n  \"steps\": [\n");
    int steps = 0, ok = 0;
    for (; steps < BENCH_MAX_STEPS;) {
        const uint32_t *cands;
        uint32_t n = nb_solver_candidates(s, &cands);
        uint32_t g = nb_solver_choose(s);
        if (g == NB_NONE) break;
        int k = st == NB_STRAT_RANDOM ? 0 : nb_solver_suggest(s, sg, top_k);
        nb_guess_stats gs = nb_solver_eval(s, g);
        uint32_t nbk = nb_partition(d, g, cands, n, o->commutative, hist);
        uint32_t *sizes = (uint32_t *)nb_xmalloc((size_t)(nbk ? nbk : 1) * sizeof(uint32_t));
        uint32_t m = 0;
        for (int c = 0; c < nb_pow3(d->len); c++)
            if (hist[c]) sizes[m++] = hist[c];
        qsort(sizes, m, sizeof(uint32_t), cmp_desc);
        steps++;
        nb_fb fb = nb_fb_calc(nb_dsyms(d, g), nb_dsyms(d, answer), d->len);
        int won = g == answer || (o->commutative && d->cls[g] == d->cls[answer]);
        char fbs[NB_MAX_LEN + 1];
        nb_fb_format(fb, d->len, fbs);
        fprintf(f, "%s    {\n      \"step\": %d,\n      \"candidates_before\": %u,\n      \"bits_before\": %.6f,\n",
                steps > 1 ? ",\n" : "", steps, n, log2((double)n));
        fprintf(f, "      \"guess\": ");
        json_eq(f, d, g);
        fprintf(f, ",\n      \"feedback\": \"%s\",\n      \"won\": %s,\n", fbs, won ? "true" : "false");
        fprintf(f,
                "      \"entropy\": %.6f,\n      \"p_win\": %.6f,\n      \"expected_guesses\": %.6f,\n"
                "      \"max_bucket\": %u,\n      \"buckets\": %u,\n",
                gs.entropy, gs.p_win, gs.expected_guesses, gs.max_bucket, gs.buckets);
        fprintf(f, "      \"bucket_sizes\": [");
        for (uint32_t i = 0; i < m && i < 200; i++) fprintf(f, "%s%u", i ? "," : "", sizes[i]);
        fprintf(f, "],\n      \"candidate_sample\": [");
        for (uint32_t i = 0; i < n && i < 24; i++) {
            if (i) fprintf(f, ",");
            json_eq(f, d, cands[(uint64_t)i * n / (n < 24 ? n : 24)]);
        }
        fprintf(f, "],\n      \"suggestions\": [");
        for (int i = 0; i < k; i++) {
            fprintf(f, "%s\n        {\"guess\": ", i ? "," : "");
            json_eq(f, d, sg[i].guess);
            fprintf(f,
                    ", \"score\": %.6f, \"entropy\": %.6f, \"p_win\": %.6f, \"expected_guesses\": %.6f, "
                    "\"max_bucket\": %u, \"candidate\": %s}",
                    sg[i].score, sg[i].stats.entropy, sg[i].stats.p_win, sg[i].stats.expected_guesses,
                    sg[i].stats.max_bucket, sg[i].is_candidate ? "true" : "false");
        }
        free(sizes);
        if (won) {
            fprintf(f, "],\n      \"candidates_after\": 1,\n      \"bits_gained\": %.6f\n    }", log2((double)n));
            ok = 1;
            break;
        }
        uint32_t after = nb_solver_apply(s, g, fb);
        fprintf(f, "],\n      \"candidates_after\": %u,\n      \"bits_gained\": %.6f\n    }", after,
                log2((double)n) - log2((double)(after ? after : 1)));
    }
    fprintf(f, "\n  ],\n  \"solved\": %s,\n  \"total_steps\": %d\n}\n", ok ? "true" : "false", steps);
    fclose(f);
    free(sg);
    free(hist);
    nb_solver_free(s);
    return ok ? steps : -1;
}
