/* 全量开局库：与暴力参照逐项核对，断点续跑结果逐字节一致，联合模式自洽。 */
#include "nerdle.h"

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#include <direct.h>
#define mkdir_p(p) _mkdir(p)
#else
#include <sys/stat.h>
#define mkdir_p(p) mkdir(p, 0700)
#endif

static int fails = 0;
#define CHECK(c, ...)                                                                                                  \
    do {                                                                                                               \
        if (!(c)) {                                                                                                    \
            fails++;                                                                                                   \
            printf("  失败 %s:%d：", __FILE__, __LINE__);                                                              \
            printf(__VA_ARGS__);                                                                                       \
            printf("\n");                                                                                              \
        }                                                                                                              \
    } while (0)

static double crit_e4(const nb_guess_stats *st, int cand) { return -st->expected_guesses + (cand ? 1e-9 : 0); }

/* 暴力：当前候选下全部猜测逐个求 E4，返回最好的（同分取编号小的）。 */
static uint32_t brute_best(nb_solver *s, const nb_dict *d, const uint8_t *incand) {
    uint32_t best = 0;
    double bs = -1e300;
    for (uint32_t g = 0; g < nb_dict_size(d); g++) {
        nb_guess_stats st = nb_solver_eval(s, g);
        double c = crit_e4(&st, incand[g]);
        if (c > bs) {
            bs = c;
            best = g;
        }
    }
    return best;
}

static long file_bytes(const char *path, char **out) {
    FILE *f = fopen(path, "rb");
    if (!f) return -1;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    *out = (char *)malloc((size_t)n + 1);
    size_t got = fread(*out, 1, (size_t)n, f);
    fclose(f);
    return (long)got == n ? n : -1;
}

static int same_file(const char *a, const char *b) {
    char *x = NULL, *y = NULL;
    long nx = file_bytes(a, &x), ny = file_bytes(b, &y);
    int same = nx >= 0 && nx == ny && memcmp(x, y, (size_t)nx) == 0;
    free(x);
    free(y);
    return same;
}

static void test_top_select(void) {
    printf("部分排序与整体排序一致\n");
    uint64_t r = 12345;
    for (int trial = 0; trial < 50; trial++) {
        uint32_t m = 1 + (uint32_t)(nb_splitmix64(&r) % 3000), k = 1 + (uint32_t)(nb_splitmix64(&r) % 200);
        nb_suggestion *a = calloc(m, sizeof *a), *b = calloc(m, sizeof *b);
        for (uint32_t i = 0; i < m; i++) {
            a[i].guess = i;
            a[i].score = (double)(nb_splitmix64(&r) % 50); /* 大量同分，检验按编号决胜 */
        }
        memcpy(b, a, m * sizeof *a);
        /* 参照：选择排序取前 k */
        uint32_t kk = k < m ? k : m;
        for (uint32_t i = 0; i < kk; i++)
            for (uint32_t j = i + 1; j < m; j++)
                if (b[j].score > b[i].score || (b[j].score == b[i].score && b[j].guess < b[i].guess)) {
                    nb_suggestion t = b[i];
                    b[i] = b[j];
                    b[j] = t;
                }
        extern uint32_t nb_suggestion_top(nb_suggestion *, uint32_t, uint32_t);
        uint32_t got = nb_suggestion_top(a, m, k);
        CHECK(got == kk, "个数 %u ≠ %u", got, kk);
        for (uint32_t i = 0; i < kk; i++) CHECK(a[i].guess == b[i].guess, "m=%u k=%u 第 %u 名不同", m, k, i);
        free(a);
        free(b);
    }
}

/* 模式 A 与暴力逐项一致：第 1 手、探测池顺序、每个桶的第 2 手（endgame=0 时全部桶都按 E4）。 */
static void test_vs_brute(int len, uint32_t endgame) {
    printf("%d 格全量 vs 暴力（残局阈值 %u）\n", len, endgame);
    nb_dict *d = nb_dict_build(len, 0, 0);
    assert(d);
    uint32_t n = nb_dict_size(d);
    nb_solver_opts o;
    nb_solver_opts_default(&o, len);
    o.endgame = endgame;
    o.threads = 4;
    nb_exhaustive_opts x;
    nb_exhaustive_opts_default(&x);
    x.probes = 50;
    nb_exhaustive_report rep;
    int err = -1;
    nb_book *b = nb_book_build_exhaustive(d, &o, &x, &rep, NULL, NULL, NULL, &err);
    CHECK(b && err == NB_OK, "构建失败 %d", err);
    if (!b) return;

    nb_solver_opts ro = o;
    ro.pool_size = 0;
    ro.sample_size = 0;
    nb_solver *s = nb_solver_new(d, NB_STRAT_EXPECTED, &ro);
    uint8_t *incand = malloc(n);
    memset(incand, 1, n);
    uint32_t root = brute_best(s, d, incand);
    CHECK(nb_book_first(b) == root, "第 1 手 %u ≠ 暴力 %u", nb_book_first(b), root);
    CHECK(rep.ntop == (x.probes < n ? x.probes : n), "前 k 名个数 %u", rep.ntop);
    /* 前 k 名：分数单调，且第 k 名之后没有更好的 */
    for (uint32_t i = 1; i < rep.ntop; i++) CHECK(rep.top[i - 1].score >= rep.top[i].score, "排名不单调 %u", i);
    {
        uint8_t *in_top = calloc(n, 1);
        for (uint32_t i = 0; i < rep.ntop; i++) in_top[rep.top[i].guess] = 1;
        double kth = rep.top[rep.ntop - 1].score;
        for (uint32_t g = 0; g < n; g++) {
            if (in_top[g]) continue;
            nb_guess_stats st = nb_solver_eval(s, g);
            CHECK(crit_e4(&st, 1) <= kth, "猜测 %u 比第 %u 名更好却不在前列", g, rep.ntop);
        }
        for (uint32_t i = 0; i < rep.ntop; i++) {
            nb_guess_stats st = nb_solver_eval(s, rep.top[i].guess);
            CHECK(st.expected_guesses == rep.top[i].stats.expected_guesses, "第 %u 名统计不一致", i);
        }
        free(in_top);
    }

    /* 每个桶的第 2 手 */
    nb_fb win = nb_fb_win(len);
    uint32_t P = (uint32_t)nb_pow3(len), checked = 0, big = 0;
    uint32_t *hist = calloc(P, sizeof(uint32_t));
    {
        uint32_t *all = malloc(n * sizeof(uint32_t));
        for (uint32_t i = 0; i < n; i++) all[i] = i;
        nb_partition(d, root, all, n, o.commutative, hist);
        free(all);
    }
    for (uint32_t c = 0; c < P; c++) {
        if (!hist[c] || c == win) continue;
        nb_solver_reset(s);
        nb_solver_apply(s, root, (nb_fb)c);
        const uint32_t *ids;
        uint32_t m = nb_solver_candidates(s, &ids);
        CHECK(m == hist[c], "桶 %u 大小 %u ≠ %u", c, m, hist[c]);
        uint32_t g2;
        CHECK(nb_book_lookup(b, &root, (const nb_fb *)&c, 1, &g2), "桶 %u 没有第 2 手", c);
        if (m > 2 && m > endgame) {
            memset(incand, 0, n);
            for (uint32_t i = 0; i < m; i++) incand[ids[i]] = 1;
            uint32_t want = brute_best(s, d, incand);
            CHECK(g2 == want, "桶 %u（%u 个候选）第 2 手 %u ≠ 暴力 %u", c, m, g2, want);
            big++;
        } else if (m <= 2) {
            CHECK(g2 == ids[0], "小桶 %u 第 2 手 %u ≠ %u", c, g2, ids[0]);
        }
        checked++;
    }
    printf("  第 1 手 %u，核对 %u 个桶（其中 %u 个按 E4 暴力核对）\n", root, checked, big);
    free(hist);
    free(incand);
    nb_solver_free(s);
    nb_exhaustive_report_free(&rep);
    nb_book_free(b);
    nb_dict_free(d);
}

static int cancel_after(void *ctx) {
    int *calls = (int *)ctx;
    return ++*calls > 3;
}

/* 断点续跑：完整跑、全部读回、删掉部分状态后重跑、中途取消后续跑，四者产物逐字节相同。 */
static void test_resume(const char *tmpdir) {
    printf("断点续跑与联合模式\n");
    int len = 6;
    nb_dict *d = nb_dict_build(len, 0, 0);
    nb_solver_opts o;
    nb_solver_opts_default(&o, len);
    o.threads = 3;
    char dir1[1024], dir2[1024], p1[1100], p2[1100], p3[1100], p4[1100];
    snprintf(dir1, sizeof dir1, "%s/a", tmpdir);
    snprintf(dir2, sizeof dir2, "%s/b", tmpdir);
    mkdir_p(dir1);
    mkdir_p(dir2);
    snprintf(p1, sizeof p1, "%s/book1.bin", tmpdir);
    snprintf(p2, sizeof p2, "%s/book2.bin", tmpdir);
    snprintf(p3, sizeof p3, "%s/book3.bin", tmpdir);
    snprintf(p4, sizeof p4, "%s/book4.bin", tmpdir);
    nb_exhaustive_opts x;
    nb_exhaustive_opts_default(&x);
    x.probes = 40;
    x.joint_k = 5;
    x.state_dir = dir1;
    nb_exhaustive_report rep;
    int err;
    nb_book *b = nb_book_build_exhaustive(d, &o, &x, &rep, NULL, NULL, NULL, &err);
    CHECK(b && err == NB_OK, "第一次构建失败 %d", err);
    if (!b) return;
    nb_book_save(b, p1);
    /* 联合：按 J 升序，选中的是 J 最小的，且是开局库的第 1 手 */
    CHECK(rep.njoint == 5, "联合个数 %u", rep.njoint);
    for (uint32_t i = 1; i < rep.njoint; i++) CHECK(rep.joint[i - 1].joint <= rep.joint[i].joint, "J 不升序");
    CHECK(rep.joint[0].chosen && rep.joint[0].root == nb_book_first(b), "选中的第 1 手不是 J 最小的");
    for (uint32_t i = 0; i < rep.njoint; i++)
        CHECK(rep.joint[i].joint >= 2 && rep.joint[i].joint <= rep.joint[i].e4 + 1e-9 + 3, "J 不合理 %f",
              rep.joint[i].joint);
    printf("  联合最优第 1 手 %u（E4 排名 %u），J = %.6f；E4 第 1 名 J = ", rep.joint[0].root, rep.joint[0].rank,
           rep.joint[0].joint);
    for (uint32_t i = 0; i < rep.njoint; i++)
        if (rep.joint[i].rank == 0) printf("%.6f\n", rep.joint[i].joint);
    nb_exhaustive_report_free(&rep);
    nb_book_free(b);

    /* 全部读回 */
    b = nb_book_build_exhaustive(d, &o, &x, NULL, NULL, NULL, NULL, &err);
    CHECK(b && err == NB_OK, "读回失败 %d", err);
    if (b) {
        nb_book_save(b, p2);
        nb_book_free(b);
    }
    CHECK(same_file(p1, p2), "读回后的开局库与第一次不同");

    /* 删掉一部分状态再跑 */
    char f[1200];
    snprintf(f, sizeof f, "%s/s1_b00000.txt", dir1);
    CHECK(remove(f) == 0, "删除 %s 失败", f);
    b = nb_book_build_exhaustive(d, &o, &x, NULL, NULL, NULL, NULL, &err);
    CHECK(b && err == NB_OK, "部分重算失败 %d", err);
    if (b) {
        nb_book_save(b, p3);
        nb_book_free(b);
    }
    CHECK(same_file(p1, p3), "部分重算后的开局库不同");

    /* 新目录：中途取消，再续跑 */
    x.state_dir = dir2;
    int calls = 0;
    b = nb_book_build_exhaustive(d, &o, &x, NULL, NULL, &calls, cancel_after, &err);
    CHECK(!b && err == NB_E_CANCELLED, "应当被取消，实际 %d", err);
    b = nb_book_build_exhaustive(d, &o, &x, NULL, NULL, NULL, NULL, &err);
    CHECK(b && err == NB_OK, "取消后续跑失败 %d", err);
    if (b) {
        nb_book_save(b, p4);
        nb_book_free(b);
    }
    CHECK(same_file(p1, p4), "取消后续跑的开局库不同");

    /* 分片：两个分片共用新目录，先跑的分片等对方，后跑的分片汇总；结果与不分片相同 */
    {
        char dir3[1024], p5[1100];
        snprintf(dir3, sizeof dir3, "%s/c", tmpdir);
        snprintf(p5, sizeof p5, "%s/book5.bin", tmpdir);
        mkdir_p(dir3);
        nb_exhaustive_opts y = x;
        y.state_dir = dir3;
        y.nshards = 2;
        y.shard = 0;
        b = nb_book_build_exhaustive(d, &o, &y, &rep, NULL, NULL, NULL, &err);
        CHECK(!b && err == NB_OK && rep.missing == 2, "分片 0 应等待 2 个第 1 手，实际 b=%p err=%d missing=%u",
              (void *)b, err, rep.missing);
        y.shard = 1;
        b = nb_book_build_exhaustive(d, &o, &y, &rep, NULL, NULL, NULL, &err);
        CHECK(b && err == NB_OK && rep.missing == 0 && rep.njoint == 5, "分片 1 应汇总出开局库 err=%d", err);
        if (b) {
            nb_book_save(b, p5);
            nb_book_free(b);
            nb_exhaustive_report_free(&rep);
        }
        CHECK(same_file(p1, p5), "分片汇总的开局库与不分片不同");
    }

    /* 参数不同（交换律关）时拒绝使用旧状态 */
    o.commutative = 0;
    b = nb_book_build_exhaustive(d, &o, &x, NULL, NULL, NULL, NULL, &err);
    CHECK(!b && err == NB_E_FORMAT, "参数不符时应拒绝续跑，实际 %d", err);
    nb_dict_free(d);
}


/* 加速器接口：测试内按接口文档独立实现一个（逐个猜测、逐个答案），
 * 并让一部分集合返回失败以走 CPU 回退。产物应与纯 CPU 逐字节相同，且确有桶采用了加速器的结果。 */
typedef struct {
    const nb_dict *d;
    uint32_t calls, fails;
} ref_acc;

static int ref_sums(void *ctx, const uint32_t *ids, uint32_t n, const int64_t *G, int comm, int64_t *out) {
    ref_acc *a = (ref_acc *)ctx;
    a->calls++;
    if (n % 5 == 0) { /* 模拟加速器拒绝 */
        a->fails++;
        return -1;
    }
    const nb_dict *d = a->d;
    int len = nb_dict_len(d);
    nb_fb win = nb_fb_win(len);
    uint32_t P = (uint32_t)win + 1, N = nb_dict_size(d);
    uint32_t *h = (uint32_t *)calloc(P, sizeof(uint32_t)), *cls1 = (uint32_t *)malloc(P * sizeof(uint32_t));
    uint8_t *mixed = (uint8_t *)calloc(P, 1);
    nb_fb *code = (nb_fb *)malloc((size_t)n * sizeof(nb_fb));
    for (uint32_t g = 0; g < N; g++) {
        for (uint32_t k = 0; k < n; k++) {
            uint32_t c = nb_dict_class(d, ids[k]);
            nb_fb f = comm && c == nb_dict_class(d, g) ? win : nb_feedback(nb_dict_syms(d, g), nb_dict_syms(d, ids[k]), len);
            code[k] = f;
            if (!h[f]++) cls1[f] = c, mixed[f] = 0;
            else if (cls1[f] != c) mixed[f] = 1;
        }
        int64_t s = 0;
        for (uint32_t k = 0; k < n; k++) {
            nb_fb f = code[k];
            if (!h[f]) continue;
            if (f != win) s += comm && !mixed[f] && h[f] >= 2 ? (int64_t)h[f] * NB_EXHAUSTIVE_ONE : G[h[f]];
            h[f] = 0;
        }
        out[g] = (g * 2654435761u + n) % 7 == 0 ? NB_ACCEL_REDO : s; /* 一部分猜测留给 CPU 补算 */
    }
    free(h);
    free(cls1);
    free(mixed);
    free(code);
    return 0;
}

static void test_accel(const char *tmpdir, int comm) {
    printf("加速器接口（交换律%s）\n", comm ? "开" : "关");
    int len = 7;
    nb_dict *d = nb_dict_build(len, 0, 0);
    nb_solver_opts o;
    nb_solver_opts_default(&o, len);
    o.threads = 3;
    o.commutative = comm;
    char p1[1100], p2[1100];
    snprintf(p1, sizeof p1, "%s/acc_cpu.bin", tmpdir);
    snprintf(p2, sizeof p2, "%s/acc_ref.bin", tmpdir);
    nb_exhaustive_opts x;
    nb_exhaustive_opts_default(&x);
    x.probes = 30;
    x.joint_k = 3;
    int err;
    nb_book *b = nb_book_build_exhaustive(d, &o, &x, NULL, NULL, NULL, NULL, &err);
    CHECK(b && err == NB_OK, "纯 CPU 构建失败 %d", err);
    if (!b) return;
    nb_book_save(b, p1);
    nb_book_free(b);
    ref_acc ra = {d, 0, 0};
    nb_accel acc = {&ra, 3, 100000, ref_sums, NULL, "参照"};
    x.accel = &acc;
    nb_exhaustive_report rep;
    b = nb_book_build_exhaustive(d, &o, &x, &rep, NULL, NULL, NULL, &err);
    CHECK(b && err == NB_OK, "带加速器构建失败 %d", err);
    if (!b) return;
    nb_book_save(b, p2);
    nb_book_free(b);
    CHECK(same_file(p1, p2), "带加速器的开局库与纯 CPU 不同");
    CHECK(rep.accel_buckets > 0 && rep.accel_buckets + ra.fails <= ra.calls, "加速器结果未被采用：采用 %u，调用 %u",
          rep.accel_buckets, ra.calls);
    printf("  调用 %u 次，采用 %u 个桶，模拟失败 %u 次\n", ra.calls, rep.accel_buckets, ra.fails);
    nb_exhaustive_report_free(&rep);
    nb_dict_free(d);
}

static void test_estimate(void) {
    printf("估时\n");
    nb_dict *d = nb_dict_build(7, 0, 0);
    nb_solver_opts o;
    nb_solver_opts_default(&o, 7);
    o.threads = 2;
    nb_exhaustive_estimate_result r;
    int err = nb_exhaustive_estimate(d, &o, 0, 100, 20, NULL, &r, NULL, NULL);
    CHECK(err == NB_OK && r.step1_guesses == 100 && r.step2_buckets > 0 && r.step1_core_ms > 0 && r.ns_per_pair > 0,
          "估时结果不合理 err=%d", err);
    printf("  7 格：每次反馈 %.1f ns，第 1 步约 %.1f 核·秒，第 2 步约 %.1f 核·秒（抽 %u/%u 桶）\n", r.ns_per_pair,
           r.step1_core_ms / 1000, r.step2_core_ms / 1000, r.step2_buckets, r.step2_total_buckets);
    nb_dict_free(d);
}

/* 快速内核 vs 通用路径：随机候选集（含整类加入，制造“整桶同类”），前 k 名与选择、取值逐位一致 */
extern void nb_solver_set_full(nb_solver *s, int on);
extern void nb_solver_set_fast(nb_solver *s, int on);
extern uint32_t nb_solver_top_e4(nb_solver *s, uint32_t *ids, uint32_t k);
extern uint32_t nb_solver_choose_value(nb_solver *s, double *value);
extern void nb_solver_load_state(nb_solver *s, const uint32_t *gid, const nb_fb *fb, int rows, const uint32_t *cands,
                                 uint32_t n);
static void test_fast_vs_slow(int len, int comm, int trials, uint32_t maxn) {
    printf("%d 格快速内核 vs 通用路径（交换律 %s）\n", len, comm ? "开" : "关");
    nb_dict *d = nb_dict_build(len, 0, 0);
    uint32_t N = nb_dict_size(d);
    nb_solver_opts o;
    nb_solver_opts_default(&o, len);
    o.commutative = comm;
    o.pool_size = 0;
    o.sample_size = 0;
    o.threads = 1;
    o.endgame = 0;
    nb_solver *a = nb_solver_new(d, NB_STRAT_EXPECTED, &o), *b = nb_solver_new(d, NB_STRAT_EXPECTED, &o);
    nb_solver_set_full(a, 1);
    nb_solver_set_full(b, 1);
    nb_solver_set_fast(b, 0);
    uint64_t r = 99 + (uint64_t)len * 7 + (uint64_t)comm;
    uint32_t *ids = malloc(N * sizeof(uint32_t)), ta[64], tb[64];
    uint8_t *used = calloc(N, 1);
    for (int t = 0; t < trials; t++) {
        uint32_t want = 3 + nb_rand_below(&r, maxn), n = 0;
        if (want > N) want = N;
        memset(used, 0, N);
        while (n < want) {
            uint32_t x = nb_rand_below(&r, N);
            if (t % 2) { /* 整个等价类一起加入 */
                const uint32_t *m;
                uint32_t k = nb_dict_class_members(d, nb_dict_class(d, x), &m);
                for (uint32_t i = 0; i < k && n < want; i++)
                    if (!used[m[i]]) used[m[i]] = 1, ids[n++] = m[i];
            } else if (!used[x]) used[x] = 1, ids[n++] = x;
        }
        uint32_t root = 0;
        nb_fb fb = 0;
        nb_solver_load_state(a, &root, &fb, 1, ids, n);
        nb_solver_load_state(b, &root, &fb, 1, ids, n);
        uint32_t ka = nb_solver_top_e4(a, ta, 64), kb = nb_solver_top_e4(b, tb, 64);
        CHECK(ka == kb, "前 k 名个数不同 %u %u", ka, kb);
        for (uint32_t i = 0; i < ka && i < kb; i++) CHECK(ta[i] == tb[i], "n=%u 第 %u 名 %u ≠ %u", n, i, ta[i], tb[i]);
        double va, vb;
        uint32_t ga = nb_solver_choose_value(a, &va), gb = nb_solver_choose_value(b, &vb);
        CHECK(ga == gb && va == vb, "n=%u 选择 %u(%.17g) ≠ %u(%.17g)", n, ga, va, gb, vb);
    }
    free(ids);
    free(used);
    nb_solver_free(a);
    nb_solver_free(b);
    nb_dict_free(d);
}

int main(int argc, char **argv) {
    setvbuf(stdout, NULL, _IONBF, 0);
    const char *tmp = argc > 1 ? argv[1] : "exhaustive-test-tmp";
    mkdir_p(tmp);
    test_top_select();
    for (int len = 5; len <= 8; len++) {
        test_fast_vs_slow(len, 1, len == 8 ? 12 : 30, len == 8 ? 600 : 150);
        test_fast_vs_slow(len, 0, len == 8 ? 6 : 15, len == 8 ? 600 : 150);
    }
    test_vs_brute(6, 0);
    test_vs_brute(6, 12);
    test_vs_brute(7, 0);
    test_resume(tmp);
    test_accel(tmp, 1);
    test_accel(tmp, 0);
    test_estimate();
    printf(fails ? "\n失败 %d 项\n" : "\n全部通过\n", fails);
    return fails ? 1 : 0;
}
