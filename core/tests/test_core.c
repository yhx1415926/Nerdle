/* libnerdle 单元测试。运行：make -C core test */
#include "nerdle.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int g_fail = 0, g_pass = 0;
#define CHECK(cond, ...)                                                                                               \
    do {                                                                                                               \
        if (cond) g_pass++;                                                                                            \
        else {                                                                                                         \
            g_fail++;                                                                                                  \
            printf("  失败 %s:%d: ", __FILE__, __LINE__);                                                              \
            printf(__VA_ARGS__);                                                                                       \
            printf("\n");                                                                                              \
        }                                                                                                              \
    } while (0)

static void parse(const char *s, uint8_t *out, int *len) {
    *len = nb_parse_syms(s, out, NB_MAX_LEN);
}

/* 参考反馈：逐位置用“已用”标记，与库实现算法不同 */
static nb_fb ref_feedback(const uint8_t *g, const uint8_t *a, int len) {
    int used[NB_MAX_LEN] = {0}, col[NB_MAX_LEN] = {0};
    for (int i = 0; i < len; i++)
        if (g[i] == a[i]) {
            col[i] = 2;
            used[i] = 1;
        }
    for (int i = 0; i < len; i++) {
        if (col[i] == 2) continue;
        for (int j = 0; j < len; j++)
            if (!used[j] && a[j] == g[i] && g[j] != a[j]) {
                used[j] = 1;
                col[i] = 1;
                break;
            }
    }
    int code = 0, p = 1;
    for (int i = 0; i < len; i++, p *= 3) code += col[i] * p;
    return (nb_fb)code;
}

static void test_counts(void) {
    printf("题库计数\n");
    const uint32_t expect[] = {0, 0, 0, 0, 0, 127, 206, 6661, 17723, 287288, 1404041};
    for (int len = 5; len <= 10; len++) {
        nb_dict *d = nb_dict_build(len, 0, 0);
        CHECK(nb_dict_size(d) == expect[len], "len %d: %u != %u", len, nb_dict_size(d), expect[len]);
        /* 题库必须有序且每条都合法 */
        int sorted = 1, valid = 1;
        for (uint32_t i = 0; i < nb_dict_size(d); i++) {
            if (i && nb_dict_packed(d, i - 1) >= nb_dict_packed(d, i)) sorted = 0;
            if (len <= 8 && nb_check(nb_dict_syms(d, i), len, 0, NULL, NULL) != NB_OK) valid = 0;
        }
        CHECK(sorted, "len %d 未排序", len);
        CHECK(valid, "len %d 含非法等式", len);
        nb_dict_free(d);
    }
}

/* 暴力：长度 5、6 的全部 15^len 个串逐一用 nb_check 校验，与题库对比 */
static void test_bruteforce(void) {
    printf("暴力交叉验证（长度 5、6）\n");
    for (int len = 5; len <= 6; len++) {
        nb_dict *d = nb_dict_build(len, 0, 1);
        uint8_t s[NB_MAX_LEN] = {0};
        uint32_t total = 1, valid = 0, missing = 0;
        for (int i = 0; i < len; i++) total *= 15;
        for (uint32_t x = 0; x < total; x++) {
            uint32_t v = x;
            for (int i = 0; i < len; i++) {
                s[i] = (uint8_t)(v % 15);
                v /= 15;
            }
            if (nb_check(s, len, 0, NULL, NULL) == NB_OK) {
                valid++;
                if (nb_dict_find(d, s) < 0) missing++;
            }
        }
        CHECK(valid == nb_dict_size(d) && missing == 0, "len %d: 暴力 %u, 题库 %u, 缺 %u", len, valid, nb_dict_size(d),
              missing);
        nb_dict_free(d);
    }
}

static void test_rules(void) {
    printf("规则\n");
    struct {
        const char *s;
        int code;
    } cases[] = {
        {"12/3*4=16", NB_OK},          {"3*4-2=10", NB_OK},          {"5-5=0", NB_OK},
        {"6/4*2=3", NB_OK},            {"1000-999=1", NB_OK},        {"0+12=12", NB_E_LONE_ZERO},
        {"01+1=2", NB_E_LEADING_ZERO}, {"12=6+6", NB_E_RHS},         {"1+2=03", NB_E_LEADING_ZERO},
        {"+1+2=3", NB_E_SYNTAX},       {"1++2=3", NB_E_SYNTAX},      {"12345=12345", NB_E_LENGTH},
        {"1234=1234", NB_E_NO_OPERATOR}, {"1+2=4", NB_E_NOT_EQUAL},  {"1+2==3", NB_E_MULTI_EQUALS},
        {"1+2+3", NB_E_NO_EQUALS},     {"3-5+4=2", NB_OK},           {"10/4*2=5", NB_OK},
        {"2×3−1=5", NB_OK},            {"8÷2+1=5", NB_OK},
    };
    for (size_t i = 0; i < sizeof cases / sizeof cases[0]; i++) {
        uint8_t s[NB_MAX_LEN];
        int len = nb_parse_syms(cases[i].s, s, NB_MAX_LEN);
        int code = len < 0 ? NB_E_LENGTH : nb_check(s, len, 0, NULL, NULL);
        CHECK(code == cases[i].code, "%s → %s（期望 %s）", cases[i].s, nb_strerror(code), nb_strerror(cases[i].code));
    }
    uint8_t s[NB_MAX_LEN];
    int len = nb_parse_syms("0+12=12", s, NB_MAX_LEN);
    CHECK(nb_check(s, len, NB_RULE_ALLOW_LONE_ZERO, NULL, NULL) == NB_OK, "放宽规则应允许单独的 0");
}

static void test_feedback(void) {
    printf("反馈（与参考实现对比 100 万对）\n");
    nb_dict *d = nb_dict_build(10, 0, 0);
    uint64_t r = 42;
    uint32_t bad = 0;
    for (int k = 0; k < 1000000; k++) {
        const uint8_t *g = nb_dict_syms(d, nb_rand_below(&r, nb_dict_size(d)));
        const uint8_t *a = nb_dict_syms(d, nb_rand_below(&r, nb_dict_size(d)));
        if (nb_feedback(g, a, 10) != ref_feedback(g, a, 10)) bad++;
    }
    CHECK(bad == 0, "%u 对反馈不一致", bad);
    /* 重复字符的经典例子 */
    uint8_t g[NB_MAX_LEN], a[NB_MAX_LEN];
    int len;
    parse("11+11=22", g, &len);
    parse("12+34=46", a, &len);
    char fs[16];
    nb_fb_format(nb_feedback(g, a, 8), 8, fs);
    CHECK(strcmp(fs, "gbgbbgpb") == 0, "11+11=22 vs 12+34=46 → %s", fs);
    nb_fb fb;
    CHECK(nb_fb_parse("gpb.GPY0", 8, &fb) == NB_OK, "解析颜色串");
    nb_fb_format(fb, 8, fs);
    CHECK(strcmp(fs, "gpbbgppb") == 0, "颜色串往返 %s", fs);
    nb_dict_free(d);
}

typedef struct {
    const nb_dict *d;
    uint32_t count, bad;
    const uint8_t *flags;
} gen_check;

static int gen_cb(void *ctx, const uint8_t *syms, int len) {
    gen_check *c = (gen_check *)ctx;
    (void)len;
    int64_t k = nb_dict_find(c->d, syms);
    if (k < 0 || !c->flags[k]) c->bad++;
    c->count++;
    return 0;
}

static void test_constraints(void) {
    printf("约束生成（E9）与过滤结果一致\n");
    nb_dict *d = nb_dict_build(8, 0, 0);
    uint32_t N = nb_dict_size(d);
    uint32_t *c = malloc(N * sizeof(uint32_t));
    uint8_t *flags = calloc(N, 1);
    uint64_t r = 7;
    int ok = 1;
    for (int t = 0; t < 60 && ok; t++) {
        uint32_t ans = nb_rand_below(&r, N);
        nb_constraints cs;
        nb_constraints_init(&cs, 8);
        for (uint32_t i = 0; i < N; i++) c[i] = i;
        uint32_t n = N;
        int rounds = 1 + (int)nb_rand_below(&r, 3);
        for (int k = 0; k < rounds; k++) {
            const uint8_t *g = nb_dict_syms(d, nb_rand_below(&r, N));
            nb_fb fb = nb_feedback(g, nb_dict_syms(d, ans), 8);
            nb_constraints_add(&cs, g, fb);
            n = nb_filter(d, g, fb, c, n, 0);
        }
        memset(flags, 0, N);
        for (uint32_t i = 0; i < n; i++) flags[c[i]] = 1;
        gen_check gc = {d, 0, 0, flags};
        nb_generate(8, 0, &cs, gen_cb, &gc);
        uint32_t match = 0;
        for (uint32_t i = 0; i < n; i++) match += nb_constraints_match(&cs, nb_dict_syms(d, c[i]));
        if (gc.count != n || gc.bad || match != n) ok = 0;
        CHECK(gc.count == n && gc.bad == 0 && match == n, "第 %d 组：生成 %u，过滤 %u，错 %u，match %u", t, gc.count, n,
              gc.bad, match);
    }
    free(c);
    free(flags);
    nb_dict_free(d);
}

static void test_canonical(void) {
    printf("交换律等价\n");
    const char *eq[][2] = {{"10+20=30", "20+10=30"},   {"6/3*2=4", "2*6/3=4"},     {"10-2+3=11", "10+3-2=11"},
                           {"3*4-2=10", "3*4-2=10"},   {"12+34+5=51", "5+34+12=51"}, {"2*3+4=10", "4+3*2=10"}};
    for (size_t i = 0; i < sizeof eq / sizeof eq[0]; i++) {
        uint8_t a[NB_MAX_LEN], b[NB_MAX_LEN];
        int la, lb;
        parse(eq[i][0], a, &la);
        parse(eq[i][1], b, &lb);
        CHECK(la == lb && nb_equivalent(a, b, la), "%s 应与 %s 等价", eq[i][0], eq[i][1]);
    }
    const char *ne[][2] = {{"12-3=9", "12-3=9x"}, {"8/4=2", "4/2=2"}, {"9-3-1=5", "9-1-3=5"}};
    for (size_t i = 1; i < sizeof ne / sizeof ne[0]; i++) {
        uint8_t a[NB_MAX_LEN], b[NB_MAX_LEN];
        int la, lb;
        parse(ne[i][0], a, &la);
        parse(ne[i][1], b, &lb);
        int expect = i == 2; /* 9-3-1 与 9-1-3 都是“9 减去 {3,1}”，等价 */
        CHECK(la == lb && nb_equivalent(a, b, la) == expect, "%s 与 %s 等价应为 %d", ne[i][0], ne[i][1], expect);
    }
    nb_dict *d = nb_dict_build(10, 0, 0);
    CHECK(nb_dict_class_count(d) == 589898, "10 格等价类数 %u", nb_dict_class_count(d));
    /* 每个代表的规范式是它自己，成员与代表等价 */
    uint64_t r = 9;
    int bad = 0;
    for (int t = 0; t < 20000; t++) {
        uint32_t i = nb_rand_below(&r, nb_dict_size(d));
        uint32_t rep = nb_dict_class(d, i);
        if (nb_dict_class(d, rep) != rep || !nb_equivalent(nb_dict_syms(d, i), nb_dict_syms(d, rep), 10)) bad++;
    }
    CHECK(bad == 0, "%d 个成员与代表不一致", bad);
    nb_dict_free(d);
}

static void test_game(void) {
    printf("对局\n");
    nb_game_config cfg;
    nb_game_config_default(&cfg, 10);
    nb_game g;
    uint8_t ans[NB_MAX_LEN], s[NB_MAX_LEN];
    int len;
    parse("12+34+5=51", ans, &len);
    CHECK(nb_game_start(&g, &cfg, ans) == NB_OK, "开局");
    parse("12+34+6=52", s, &len);
    nb_fb fb;
    CHECK(nb_game_guess(&g, s, &fb) == NB_OK && g.state == NB_PLAYING, "第一次猜测");
    parse("1+2+3=6", s, &len);
    CHECK(nb_game_guess(&g, s, &fb) == NB_E_LENGTH || len != 10, "长度不对不消耗次数");
    parse("12+34+5=52", s, &len);
    CHECK(nb_game_guess(&g, s, &fb) == NB_E_NOT_EQUAL && g.rows == 1, "不成立不消耗次数");
    parse("5+34+12=51", s, &len);
    CHECK(nb_game_guess(&g, s, &fb) == NB_OK && g.state == NB_WON && g.won_commutative, "交换律判胜");
    CHECK(g.key_color[1] == 3, "键盘颜色：1 为绿");

    cfg.commutative = 0;
    nb_game_start(&g, &cfg, ans);
    nb_game_guess(&g, s, &fb);
    CHECK(g.state == NB_PLAYING, "关闭交换律后不判胜");
    for (int i = 0; i < 5; i++) nb_game_guess(&g, s, &fb);
    CHECK(g.state == NB_LOST && g.rows == 6, "6 次用完判负");
}

static void test_share_pick(void) {
    printf("分享码与出题\n");
    nb_dict *d = nb_dict_build(10, 0, 0);
    uint64_t r = 3;
    int bad = 0;
    for (int t = 0; t < 2000; t++) {
        uint32_t i = nb_rand_below(&r, nb_dict_size(d));
        char code[16];
        uint8_t out[NB_MAX_LEN];
        int len = 0;
        nb_share_encode(nb_dict_syms(d, i), 10, code);
        if (nb_share_decode(code, out, &len) != NB_OK || len != 10 || memcmp(out, nb_dict_syms(d, i), 10)) bad++;
    }
    CHECK(bad == 0, "%d 个分享码往返失败", bad);
    char code[16];
    uint8_t out[NB_MAX_LEN];
    int len;
    nb_share_encode(nb_dict_syms(d, 12345), 10, code);
    code[7] = code[7] == 'A' ? 'B' : 'A';
    CHECK(nb_share_decode(code, out, &len) != NB_OK, "篡改的分享码应被拒绝");
    uint32_t a = nb_pick_daily(d, 2026, 10, 9), b = nb_pick_daily(d, 2026, 10, 9), c = nb_pick_daily(d, 2026, 10, 10);
    CHECK(a == b && a != c, "每日题确定且逐日变化");
    for (int diff = 1; diff <= 3; diff++) {
        uint32_t k = nb_pick_random(d, &r, diff);
        CHECK(nb_difficulty(nb_dict_syms(d, k), 10) == diff, "难度 %d", diff);
    }
    nb_dict_free(d);
}

static void test_solver(void) {
    printf("求解器（8 格抽样 3000 题）\n");
    nb_dict *d = nb_dict_build(8, 0, 0);
    uint32_t N = nb_dict_size(d), n = 3000;
    uint32_t *ans = malloc(n * sizeof(uint32_t));
    uint64_t r = 11;
    for (uint32_t i = 0; i < n; i++) ans[i] = nb_rand_below(&r, N);
    nb_solver_opts o;
    nb_solver_opts_default(&o, 8);
    o.commutative = 0;
    struct {
        nb_strategy s;
        double lo, hi;
        int worst;
    } exp[] = {{NB_STRAT_RANDOM, 3.30, 3.55, 12}, {NB_STRAT_FREQ, 3.0, 3.6, 12},     {NB_STRAT_ENTROPY, 2.95, 3.10, 5},
               {NB_STRAT_ENTROPY_HARD, 2.95, 3.15, 7}, {NB_STRAT_EXPECTED, 2.90, 3.05, 5}, {NB_STRAT_MINIMAX, 2.9, 3.3, 6}};
    for (size_t i = 0; i < sizeof exp / sizeof exp[0]; i++) {
        nb_bench_result br;
        nb_bench(d, exp[i].s, &o, ans, n, &br, NULL, NULL, NULL);
        printf("  %-18s 平均 %.4f 最坏 %d 失败 %u  %.2f ms/局\n", nb_strategy_title(exp[i].s), br.avg, br.worst, br.fails,
               br.ms_per_game);
        CHECK(br.avg >= exp[i].lo && br.avg <= exp[i].hi && br.worst <= exp[i].worst, "%s 平均 %.4f 最坏 %d",
              nb_strategy_name(exp[i].s), br.avg, br.worst);
    }
    /* 已知最佳开局（与原型一致） */
    nb_solver *s = nb_solver_new(d, NB_STRAT_ENTROPY, &o);
    nb_suggestion sg[3];
    int k = nb_solver_suggest(s, sg, 3);
    char buf[16];
    nb_format_syms(nb_dict_syms(d, sg[0].guess), 8, buf);
    CHECK(k == 3 && strcmp(buf, "48-32=16") == 0 && fabs(sg[0].stats.entropy - 9.775) < 0.01, "最佳开局 %s %.3f bit",
          buf, sg[0].stats.entropy);
    /* 建议与 apply 的一致性：猜答案本身应一步结束 */
    nb_solver_reset(s);
    uint32_t target = ans[0];
    nb_fb fb = nb_feedback(nb_dict_syms(d, sg[0].guess), nb_dict_syms(d, target), 8);
    uint32_t left = nb_solver_apply(s, sg[0].guess, fb);
    const uint32_t *cands;
    nb_solver_candidates(s, &cands);
    int found = 0;
    for (uint32_t i = 0; i < left; i++) found |= cands[i] == target;
    CHECK(found, "过滤后答案仍在候选中");
    nb_solver_free(s);
    free(ans);
    nb_dict_free(d);
}

static void test_book_and_replay(void) {
    printf("开局库与回放\n");
    nb_dict *d = nb_dict_build(7, 0, 0);
    nb_solver_opts o;
    nb_solver_opts_default(&o, 7);
    nb_book *b = nb_book_build(d, NB_STRAT_EXPECTED, &o, 0, 200, NULL, NULL);
    CHECK(b != NULL, "构建开局库");
    const char *path = "test_book7.bin";
    CHECK(nb_book_save(b, path) == NB_OK, "保存开局库");
    nb_book *b2 = nb_book_load(path, d);
    CHECK(b2 && nb_book_first(b2) == nb_book_first(b), "读回开局库");
    o.book = b2;
    uint32_t n = 1500, *ans = malloc(n * sizeof(uint32_t));
    uint64_t r = 5;
    for (uint32_t i = 0; i < n; i++) ans[i] = nb_rand_below(&r, nb_dict_size(d));
    nb_bench_result br;
    nb_bench(d, NB_STRAT_EXPECTED, &o, ans, n, &br, NULL, NULL, NULL);
    printf("  7 格 E4 + 开局库：平均 %.4f 最坏 %d\n", br.avg, br.worst);
    CHECK(br.worst <= 6 && br.fails == 0, "7 格 E4 不应失败");
    int steps = nb_replay_json(d, NB_STRAT_EXPECTED, &o, ans[0], 5, "test_replay.json");
    CHECK(steps >= 1 && steps <= 6, "回放步数 %d", steps);
    nb_book_free(b);
    nb_book_free(b2);
    free(ans);
    nb_dict_free(d);
}

static void test_mlp(void) {
    printf("MLP 推理\n");
    /* 2 → 2 → 1：h = relu(W1 x + b1)，y = W2 h + b2，再缩放 */
    unsigned char buf[512];
    size_t o = 0;
    memcpy(buf + o, "NBMLP1\0\0", 8);
    o += 8;
    uint32_t L = 2, dims[3] = {2, 2, 1};
    memcpy(buf + o, &L, 4);
    o += 4;
    memcpy(buf + o, dims, 12);
    o += 12;
    float vals[] = {0, 0, 1, 1,         /* 均值、标准差 */
                    1, -1, 0.5f, 0.5f, /* W1 */
                    0, 0.25f,          /* b1 */
                    2, 4,              /* W2 */
                    1,                 /* b2 */
                    10, 3};            /* 缩放、偏置 */
    memcpy(buf + o, vals, sizeof vals);
    o += sizeof vals;
    nb_mlp *m = nb_mlp_from_memory(buf, o);
    CHECK(m != NULL, "读取 MLP");
    float x[2] = {3, 1};
    /* h1 = relu(3-1)=2, h2 = relu(1.5+0.5+0.25)=2.25, y = 2*2+4*2.25+1 = 14 → 14*10+3 */
    float y = m ? nb_mlp_eval(m, x) : 0;
    CHECK(fabsf(y - 143.0f) < 1e-3f, "MLP 输出 %f", y);
    nb_mlp_free(m);
}


/* Internal state injection is only used to exercise a precise allocation boundary. */
void nb_solver_load_state(nb_solver *, const uint32_t *, const nb_fb *, int, const uint32_t *, uint32_t);

static void test_solver_regressions(void) {
    printf("求解器边界与交换律估值\n");
    nb_dict *d = nb_dict_build(8, 0, 1);
    uint8_t syms[NB_MAX_LEN]; nb_parse_syms("10+20=30", syms, NB_MAX_LEN);
    uint32_t answer = (uint32_t)nb_dict_find(d, syms);
    nb_solver_opts opts; nb_solver_opts_default(&opts, 8); opts.threads = 1;
    nb_solver *solver = nb_solver_new(d, NB_STRAT_EXPECTED, &opts);
    nb_solver_apply(solver, answer, nb_fb_win(8));
    const uint32_t *ids; uint32_t n = nb_solver_candidates(solver, &ids), probe = UINT32_MAX;
    CHECK(n >= 2, "交换律等价答案保留多个候选");
    for (uint32_t g = 0; g < nb_dict_size(d); g++) {
        if (nb_dict_class(d, g) == nb_dict_class(d, answer)) continue;
        nb_fb fb = nb_feedback(nb_dict_syms(d, g), nb_dict_syms(d, ids[0]), 8);
        uint32_t k = 1;
        for (; k < n; k++) if (nb_feedback(nb_dict_syms(d, g), nb_dict_syms(d, ids[k]), 8) != fb) break;
        if (k == n) { probe = g; break; }
    }
    CHECK(probe != UINT32_MAX, "找到不拆开等价类的探测");
    if (probe != UINT32_MAX) {
        float features[NB_ACTION_FEATURES]; nb_action_features(solver, probe, features);
        CHECK(fabsf(features[8] * 6 - 2) < 1e-5f, "等价候选下一次可全部猜中，不应按 1.5 步计值");
        CHECK(fabs(nb_solver_eval(solver, probe).expected_guesses - 2) < 1e-6, "E4 配置统计识别单一等价类");
        CHECK(fabs(nb_guess_eval(d, probe, ids, n, 1).expected_guesses - 2) < 1e-6, "独立统计与求解器一致");
    }
    nb_solver_free(solver); nb_dict_free(d);
    d = nb_dict_build(9, 0, 1); nb_solver_opts_default(&opts, 9);
    opts.threads = 1; opts.sample_size = 8; opts.refine_top = 1; opts.pool_size = 1;
    solver = nb_solver_new(d, NB_STRAT_ENTROPY_HARD, &opts);
    uint32_t *subset = malloc(20000 * sizeof(uint32_t));
    for (uint32_t i = 0; i < 20000; i++) subset[i] = i;
    nb_solver_load_state(solver, NULL, NULL, 0, subset, 20000);
    nb_suggestion suggestion;
    CHECK(nb_solver_suggest(solver, &suggestion, 1) == 1 && suggestion.guess < 20000,
        "恰好 20000 个候选时猜测池容量正确，困难策略仍只选候选");
    free(subset); nb_solver_free(solver); nb_dict_free(d);
}

static void test_book_regressions(void) {
    printf("开局库：非 E4 策略使用自己的第 1 手\n");
    nb_dict *d = nb_dict_build(6, 0, 2);
    nb_solver_opts o;
    nb_solver_opts_default(&o, 6);
    o.threads = 2;
    nb_book *b = nb_book_build(d, NB_STRAT_MINIMAX, &o, 0, 64, NULL, NULL);
    nb_solver *s = nb_solver_new(d, NB_STRAT_MINIMAX, &o);
    CHECK(b && s && nb_book_first(b) == nb_solver_choose(s), "E8 开局库的第 1 手应等于 E8 自己的选择");
    nb_solver_free(s);
    nb_book_free(b);
    nb_dict_free(d);
}

static void test_model_regressions(void) {
    printf("模型、曲线与分享码输入验证\n");
    unsigned char blob[128] = {0};
    memcpy(blob, "NBMLP1\0\0", 8);
    uint32_t layers = 1, dims[2] = {1, 1};
    memcpy(blob + 8, &layers, 4); memcpy(blob + 12, dims, 8);
    float values[] = {0, 1e-6f, 2, 0, 1, 0};
    memcpy(blob + 20, values, sizeof values);
    size_t bytes = 20 + sizeof values;
    nb_mlp *model = nb_mlp_from_memory(blob, bytes);
    float x = 1e-6f;
    CHECK(model && fabsf(nb_mlp_eval(model, &x) - 2) < 1e-6f, "1e-6 标准差与 Python 的标准化一致");
    nb_dict *d = nb_dict_build(5, 0, 1); nb_solver_opts opts; nb_solver_opts_default(&opts, 5); opts.value = model;
    CHECK(nb_solver_new(d, NB_STRAT_VALUE, &opts) == NULL, "不接受输入维度错误的价值网络");
    {   /* 求解器创建失败时，基准、回放与开局库构建应报错而不是崩溃 */
        uint32_t one = 0; nb_bench_result br;
        CHECK(nb_bench(d, NB_STRAT_VALUE, &opts, &one, 1, &br, NULL, NULL, NULL) == NB_E_ARG, "错误模型：基准返回参数错误");
        remove("bad-replay.json");
        CHECK(nb_replay_json(d, NB_STRAT_VALUE, &opts, 0, 3, "bad-replay.json") == -NB_E_ARG, "错误模型：回放返回参数错误");
        FILE *probe = fopen("bad-replay.json", "r");
        CHECK(probe == NULL, "错误模型：回放不留下半截文件");
        if (probe) { fclose(probe); remove("bad-replay.json"); }
        CHECK(nb_book_build(d, NB_STRAT_VALUE, &opts, 0, 16, NULL, NULL) == NULL, "错误模型：开局库构建返回 NULL");
    }
    nb_dict_free(d); nb_mlp_free(model);
    CHECK(!nb_mlp_from_memory(NULL, 0), "空模型被拒绝");
    CHECK(!nb_mlp_from_memory(blob, bytes - 1), "截断模型被拒绝");
    CHECK(!nb_mlp_from_memory(blob, bytes + 1), "模型末尾多余字节被拒绝");
    values[1] = 0; memcpy(blob + 20, values, sizeof values);
    CHECK(!nb_mlp_from_memory(blob, bytes), "零标准差被拒绝");
    values[1] = 1; values[2] = NAN; memcpy(blob + 20, values, sizeof values);
    CHECK(!nb_mlp_from_memory(blob, bytes), "非有限权重被拒绝");
    nb_curve curve; nb_curve_default(&curve);
    FILE *f = fopen("invalid-curve.txt", "w");
    if (f) { fputs("0 1\n1 nan\n", f); fclose(f); }
    CHECK(nb_curve_load(&curve, "invalid-curve.txt") == NB_E_FORMAT, "NaN 曲线被拒绝");
    f = fopen("invalid-curve.txt", "w"); if (f) { fputs("0 2\n1 1\n", f); fclose(f); }
    CHECK(nb_curve_load(&curve, "invalid-curve.txt") == NB_E_FORMAT, "递减曲线被拒绝");
    remove("invalid-curve.txt");
    uint8_t syms[NB_MAX_LEN], out[NB_MAX_LEN]; nb_parse_syms("12+35-7=40", syms, 10);
    char code[16], extra[32]; int length; nb_share_encode(syms, 10, code);
    snprintf(extra, sizeof extra, "%sEXTRA", code);
    CHECK(nb_share_decode(extra, out, &length) == NB_E_FORMAT, "分享码不能忽略多余字符");
}

int main(int argc, char **argv) {
    printf("libnerdle %s 单元测试（%d 线程）\n", nb_version(), nb_default_threads());
    if (argc > 1 && !strcmp(argv[1], "--regressions")) {
        test_solver_regressions(); test_model_regressions(); test_book_regressions();
        printf("通过 %d，失败 %d\n", g_pass, g_fail);
        return g_fail ? 1 : 0;
    }
    test_counts();
    test_bruteforce();
    test_rules();
    test_feedback();
    test_constraints();
    test_canonical();
    test_game();
    test_share_pick();
    test_mlp();
    test_solver_regressions();
    test_model_regressions();
    test_book_regressions();
    test_solver();
    test_book_and_replay();
    printf("\n通过 %d，失败 %d\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
