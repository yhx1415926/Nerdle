/* 无界面批处理命令：selftest、bench、book、replay、suggest、play、daily、dict。 */
#if !defined(_WIN32) && !defined(_GNU_SOURCE)
#define _GNU_SOURCE
#endif
#define _CRT_SECURE_NO_WARNINGS

#include "common.h"
#include "term.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <io.h>
#define isatty _isatty
#define fileno _fileno
#else
#include <unistd.h>
#endif

/* printf 的 %s 宽度按字节计算；终端表格需要按实际显示列数补空格。 */
static void print_field(const char *text, int width, int right) {
    int pad = width - text_width(text);
    if (right && pad > 0) printf("%*s", pad, "");
    fputs(text, stdout);
    if (!right && pad > 0) printf("%*s", pad, "");
}

static const char *opt(int argc, char **argv, const char *name, const char *def) {
    for (int i = 1; i < argc; i++)
        if (!strcmp(argv[i], name)) return i + 1 < argc ? argv[i + 1] : "";
    return def;
}
static int flag(int argc, char **argv, const char *name) {
    for (int i = 1; i < argc; i++)
        if (!strcmp(argv[i], name)) return 1;
    return 0;
}
static int opt_int(int argc, char **argv, const char *name, int def) {
    const char *v = opt(argc, argv, name, NULL);
    return v && *v ? atoi(v) : def;
}

/* 取题库；长度不合法时给出说明（以前只返回 2，什么都不打印）。 */
static const nb_dict *need_dict(int len) {
    const nb_dict *d = data_dict(len);
    if (!d) fprintf(stderr, "--len 必须是 %d–%d，收到 %d\n", NB_MIN_LEN, NB_MAX_LEN, len);
    return d;
}

static void progress(void *ctx, uint32_t done, uint32_t total) {
    (void)ctx;
    if (isatty(fileno(stderr))) fprintf(stderr, "\r  进度 %u/%u (%.0f%%)   ", done, total, 100.0 * done / total);
}
static void progress_end(void) {
    if (isatty(fileno(stderr))) fprintf(stderr, "\r%40s\r", "");
}

static uint32_t *sample_answers(const nb_dict *d, uint32_t want, uint64_t seed, uint32_t *n) {
    uint32_t N = nb_dict_size(d);
    if (want == 0 || want >= N) {
        uint32_t *a = (uint32_t *)malloc((size_t)N * sizeof(uint32_t));
        for (uint32_t i = 0; i < N; i++) a[i] = i;
        *n = N;
        return a;
    }
    uint32_t *idx = (uint32_t *)malloc((size_t)N * sizeof(uint32_t));
    for (uint32_t i = 0; i < N; i++) idx[i] = i;
    uint64_t r = seed;
    for (uint32_t i = 0; i < want; i++) {
        uint32_t j = i + nb_rand_below(&r, N - i);
        uint32_t t = idx[i];
        idx[i] = idx[j];
        idx[j] = t;
    }
    *n = want;
    return (uint32_t *)realloc(idx, (size_t)want * sizeof(uint32_t));
}

/* 解析一个答案：--answer 等式 | --share 分享码 | --daily 日期 | --seed 随机 */
static int pick_answer(int argc, char **argv, const nb_dict *d, uint32_t *out) {
    int len = nb_dict_len(d);
    const char *a = opt(argc, argv, "--answer", NULL), *s = opt(argc, argv, "--share", NULL),
               *dy = opt(argc, argv, "--daily", NULL), *sd = opt(argc, argv, "--seed", NULL);
    uint8_t syms[NB_MAX_LEN];
    if (a) {
        if (nb_parse_syms(a, syms, NB_MAX_LEN) != len) return NB_E_LENGTH;
        int e = nb_check(syms, len, 0, NULL, NULL);
        if (e != NB_OK) return e;
        int64_t k = nb_dict_find(d, syms);
        if (k < 0) return NB_E_NOT_IN_DICT;
        *out = (uint32_t)k;
        return NB_OK;
    }
    if (s) {
        int l;
        int e = nb_share_decode(s, syms, &l);
        if (e != NB_OK) return e;
        if (l != len) return NB_E_LENGTH;
        int64_t k = nb_dict_find(d, syms);
        if (k < 0) return NB_E_NOT_IN_DICT;
        *out = (uint32_t)k;
        return NB_OK;
    }
    if (dy) {
        int y, m, dd;
        if (*dy == 0 || !strcmp(dy, "today")) today(&y, &m, &dd);
        else if (!parse_date(dy, &y, &m, &dd)) return NB_E_ARG;
        *out = nb_pick_daily(d, y, m, dd);
        return NB_OK;
    }
    uint64_t r = sd ? strtoull(sd, NULL, 10) : 1;
    *out = nb_pick_random(d, &r, NB_DIFF_ANY);
    return NB_OK;
}

static int strategies_from(const char *spec, int *list) {
    int n = 0;
    if (!spec || !strcmp(spec, "all")) {
        for (int s = 0; s < NB_STRAT_COUNT; s++) list[n++] = s;
        return n;
    }
    char buf[256];
    snprintf(buf, sizeof buf, "%s", spec);
    for (char *t = strtok(buf, ","); t; t = strtok(NULL, ",")) {
        int s = nb_strategy_from_name(t);
        if (s < 0) {
            fprintf(stderr, "未知策略：%s\n", t);
            return -1;
        }
        if (n >= NB_STRAT_COUNT) { fprintf(stderr, "策略数量过多\n"); return -1; }
        list[n++] = s;
    }
    return n;
}

static void print_strategies(void) {
    fprintf(stderr, "可用策略：");
    for (int s = 0; s < NB_STRAT_COUNT; s++) fprintf(stderr, "%s%s", s ? ", " : "", nb_strategy_name(s));
    fprintf(stderr, "\n");
}

/* ---------------------------------------------------------------- bench */

static int cmd_bench(int argc, char **argv) {
    int len = opt_int(argc, argv, "--len", 10);
    const nb_dict *d = need_dict(len);
    if (!d) return 2;
    int list[NB_STRAT_COUNT];
    int ns = strategies_from(opt(argc, argv, "--strategy", "all"), list);
    if (ns <= 0) {
        print_strategies();
        return 2;
    }
    int sample = opt_int(argc, argv, "--sample", len >= 9 ? 10000 : 0);
    if (sample < 0) { fprintf(stderr, "抽样数不能为负数\n"); return 2; }
    uint64_t seed = (uint64_t)opt_int(argc, argv, "--seed", 2026);
    int comm = opt_int(argc, argv, "--commutative", 1);
    uint32_t n;
    uint32_t *ans = sample_answers(d, (uint32_t)sample, seed, &n);
    const char *json = opt(argc, argv, "--json", NULL);
    FILE *jf = json ? fopen(json, "w") : NULL;
    if (json && !jf) {
        fprintf(stderr, "无法写入 %s\n", json);
        return 1;
    }
    printf("基准：%d 格，%u 道题（%s），交换律判胜 %s\n", len, n, sample ? "固定种子抽样" : "全部",
           comm ? "开" : "关");
    print_field("策略", 24, 0); print_field("平均步数", 10, 1); print_field("最坏", 7, 1);
    print_field("失败", 7, 1); printf("  "); print_field("分布 1..6", 34, 0); print_field("毫秒/局", 11, 1); printf("\n");
    if (jf) fprintf(jf, "{\n  \"len\": %d,\n  \"games\": %u,\n  \"seed\": %llu,\n  \"commutative\": %d,\n  \"results\": [", len, n,
                    (unsigned long long)seed, comm);
    uint32_t *steps = (uint32_t *)malloc((size_t)n * sizeof(uint32_t));
    int written = 0;
    for (int i = 0; i < ns; i++) {
        int st = list[i];
        if ((st == NB_STRAT_VALUE && !data_has_value(len)) || (st == NB_STRAT_POLICY && !data_has_policy(len))) {
            print_field(nb_strategy_title(st), 24, 0);
            printf(" （没有找到 %s%d.bin，跳过）\n", st == NB_STRAT_VALUE ? "value" : "policy", len);
            continue;
        }
        nb_solver_opts o;
        data_solver_opts(len, st, comm, &o);
        o.threads = opt_int(argc, argv, "--threads", 2);
        if (flag(argc, argv, "--no-book")) o.book = NULL;
        if (st == NB_STRAT_LOOKAHEAD && len >= 9 && !flag(argc, argv, "--full")) o.lookahead_k = 4;
        nb_bench_result r;
        nb_bench(d, (nb_strategy)st, &o, ans, n, &r, steps, progress, NULL);
        progress_end();
        char dist[128] = "";
        int p = 0;
        for (int k = 1; k <= 6; k++) p += snprintf(dist + p, sizeof dist - (size_t)p, "%s%u", k > 1 ? " " : "", r.hist[k]);
        print_field(nb_strategy_title(st), 24, 0);
        printf("%10.4f%7d%7u  ", r.avg, r.worst, r.fails);
        print_field(dist, 34, 0); printf("%11.2f\n", r.ms_per_game);
        fflush(stdout);
        if (jf) {
            fprintf(jf, "%s\n    {\"strategy\": \"%s\", \"title\": \"%s\", \"avg\": %.6f, \"worst\": %d, \"fails\": %u, "
                        "\"ms_per_game\": %.4f, \"ms_per_move\": %.4f, \"book\": %s, \"hist\": [",
                    written++ ? "," : "", nb_strategy_name(st), nb_strategy_title(st), r.avg, r.worst, r.fails, r.ms_per_game,
                    r.ms_per_move, o.book && o.book_moves ? "true" : "false");
            for (int k = 0; k <= NB_MAX_ROWS + 1; k++) fprintf(jf, "%s%u", k ? "," : "", r.hist[k]);
            fprintf(jf, "]}");
        }
    }
    if (jf) {
        fprintf(jf, "\n  ]\n}\n");
        fclose(jf);
        printf("结果已写入 %s\n", json);
    }
    free(steps);
    free(ans);
    return 0;
}

/* ---------------------------------------------------------------- book */

static int cmd_book(int argc, char **argv) {
    int len = opt_int(argc, argv, "--len", 10);
    const nb_dict *d = need_dict(len);
    if (!d) return 2;
    int st = nb_strategy_from_name(opt(argc, argv, "--strategy", "expected"));
    if (st < 0) {
        print_strategies();
        return 2;
    }
    nb_solver_opts o;
    data_solver_opts(len, st, opt_int(argc, argv, "--commutative", 1), &o);
    o.book = NULL;
    o.threads = opt_int(argc, argv, "--threads", 0);
    uint32_t rg = (uint32_t)opt_int(argc, argv, "--root-guesses", len >= 9 ? 30000 : 0);
    uint32_t pr = (uint32_t)opt_int(argc, argv, "--probes", len >= 9 ? 3000 : 1000);
    char def[1200];
    snprintf(def, sizeof def, "%s/book%d.bin", data_dir(), len);
    const char *out = opt(argc, argv, "--out", def);
    printf("构建 %d 格开局库：策略 %s，第 1 手候选 %u（0 = 全部），探测池 %u\n", len, nb_strategy_title(st), rg, pr);
    double t0 = term_now_ms();
    nb_book *b = nb_book_build(d, (nb_strategy)st, &o, rg, pr, progress, NULL);
    progress_end();
    if (!b) {
        fprintf(stderr, "构建失败\n");
        return 1;
    }
    char buf[16];
    nb_format_syms(nb_dict_syms(d, nb_book_first(b)), len, buf);
    printf("第 1 手：%s，用时 %.1f 秒\n", buf, (term_now_ms() - t0) / 1000);
    int e = nb_book_save(b, out);
    printf("%s：%s\n", e == NB_OK ? "已保存" : nb_strerror(e), out);
    nb_book_free(b);
    return e == NB_OK ? 0 : 1;
}

/* ---------------------------------------------------------------- replay */

static int cmd_replay(int argc, char **argv) {
    int len = opt_int(argc, argv, "--len", 10);
    const nb_dict *d = need_dict(len);
    if (!d) return 2;
    int st = nb_strategy_from_name(opt(argc, argv, "--strategy", "expected"));
    if (st < 0) {
        print_strategies();
        return 2;
    }
    uint32_t ans;
    int e = pick_answer(argc, argv, d, &ans);
    if (e != NB_OK) {
        fprintf(stderr, "答案无效：%s\n", nb_strerror(e));
        return 2;
    }
    nb_solver_opts o;
    data_solver_opts(len, st, opt_int(argc, argv, "--commutative", 1), &o);
    const char *out = opt(argc, argv, "--out", "replay.json");
    int steps = nb_replay_json(d, (nb_strategy)st, &o, ans, opt_int(argc, argv, "--top", 8), out);
    char buf[16];
    nb_format_syms(nb_dict_syms(d, ans), len, buf);
    printf("答案 %s，策略 %s：%s，%d 步，已写入 %s\n", buf, nb_strategy_title(st), steps > 0 ? "解出" : "未解出",
           steps > 0 ? steps : 0, out);
    return steps > 0 ? 0 : 1;
}

/* ---------------------------------------------------------------- suggest */

static int cmd_suggest(int argc, char **argv) {
    int len = opt_int(argc, argv, "--len", 10);
    const nb_dict *d = need_dict(len);
    if (!d) return 2;
    int st = nb_strategy_from_name(opt(argc, argv, "--strategy", "expected"));
    if (st < 0) {
        print_strategies();
        return 2;
    }
    nb_solver_opts o;
    data_solver_opts(len, st, opt_int(argc, argv, "--commutative", 1), &o);
    nb_solver *s = nb_solver_new(d, (nb_strategy)st, &o);
    char hist[1024];
    snprintf(hist, sizeof hist, "%s", opt(argc, argv, "--history", ""));
    for (char *t = strtok(hist, ";, "); t; t = strtok(NULL, ";, ")) {
        char *c = strchr(t, ':');
        if (!c) {
            fprintf(stderr, "历史格式应为 等式:颜色，如 12+34=46:gpbbgbbg\n");
            return 2;
        }
        *c = 0;
        uint8_t g[NB_MAX_LEN];
        nb_fb fb;
        if (nb_parse_syms(t, g, NB_MAX_LEN) != len || nb_fb_parse(c + 1, len, &fb) != NB_OK) {
            fprintf(stderr, "无法解析：%s:%s\n", t, c + 1);
            return 2;
        }
        nb_solver_apply_syms(s, g, fb);
    }
    const uint32_t *cands;
    uint32_t n = nb_solver_candidates(s, &cands);
    printf("剩余候选 %u 个（%.2f bit）\n", n, n ? log2((double)n) : 0.0);
    if (n == 0) {
        printf("没有与反馈一致的等式：请检查输入的颜色。\n");
        nb_solver_free(s);
        return 1;
    }
    for (uint32_t i = 0; i < n && i < 8; i++) {
        char buf[16];
        nb_format_syms(nb_dict_syms(d, cands[i]), len, buf);
        printf("  %s\n", buf);
    }
    if (n > 8) printf("  …\n");
    int k = opt_int(argc, argv, "--top", 5);
    nb_suggestion *sg = (nb_suggestion *)malloc((size_t)(k > 0 ? k : 1) * sizeof(nb_suggestion));
    uint32_t pick = nb_solver_choose(s);
    k = nb_solver_suggest(s, sg, k);
    char buf[16];
    nb_format_syms(nb_dict_syms(d, pick), len, buf);
    printf("策略 %s 建议：%s\n", nb_strategy_title(st), buf);
    printf("  "); print_field("猜测", 14, 0); print_field("信息量", 10, 1); print_field("猜中率", 10, 1);
    print_field("期望步数", 12, 1); print_field("最大桶", 9, 1); printf("  候选\n");
    for (int i = 0; i < k; i++) {
        nb_format_syms(nb_dict_syms(d, sg[i].guess), len, buf);
        printf("  "); print_field(buf, 14, 0);
        printf("%10.3f%9.1f%%%12.3f%9u  %s\n", sg[i].stats.entropy, 100 * sg[i].stats.p_win,
               sg[i].stats.expected_guesses, sg[i].stats.max_bucket, sg[i].is_candidate ? "是" : "");
    }
    free(sg);
    nb_solver_free(s);
    return 0;
}

/* ---------------------------------------------------------------- play（行模式） */

static void print_row(const uint8_t *g, nb_fb fb, int len, int color) {
    uint8_t col[NB_MAX_LEN];
    nb_fb_decode(fb, len, col);
    for (int i = 0; i < len; i++) {
        const char *c = nb_sym_display(g[i]);
        if (color) {
            const char *bg = col[i] == NB_GREEN ? "48;2;57;136;116" : col[i] == NB_PURPLE ? "48;2;130;4;88" : "48;2;22;24;3";
            printf("\x1b[%s;97;1m %s \x1b[0m", bg, c);
        } else {
            printf("%s%s", c, col[i] == NB_GREEN ? "!" : col[i] == NB_PURPLE ? "?" : ".");
        }
    }
    char f[16];
    nb_fb_format(fb, len, f);
    printf("  %s\n", f);
}

static int cmd_play(int argc, char **argv) {
    int len = opt_int(argc, argv, "--len", 10);
    const nb_dict *d = need_dict(len);
    if (!d) return 2;
    uint32_t ans;
    int e = pick_answer(argc, argv, d, &ans);
    if (e != NB_OK) {
        fprintf(stderr, "答案无效：%s\n", nb_strerror(e));
        return 2;
    }
    nb_game_config cfg;
    nb_game_config_default(&cfg, len);
    cfg.commutative = opt_int(argc, argv, "--commutative", 1);
    nb_game g;
    nb_game_start(&g, &cfg, nb_dict_syms(d, ans));
    int color = isatty(fileno(stdout)) && !getenv("NO_COLOR");
    nb_solver_opts o;
    data_solver_opts(len, g_set.strategy, cfg.commutative, &o);
    nb_solver *s = nb_solver_new(d, (nb_strategy)g_set.strategy, &o);
    printf("Nerdle %d 格：猜一个等式，%d 次机会。输入 hint 获得提示，quit 退出。\n", len, cfg.max_rows);
    char line[256];
    while (g.state == NB_PLAYING) {
        printf("第 %d 次> ", g.rows + 1);
        fflush(stdout);
        if (!fgets(line, sizeof line, stdin)) break;
        line[strcspn(line, "\r\n")] = 0;
        if (!strcmp(line, "quit") || !strcmp(line, "q")) break;
        if (!strcmp(line, "hint")) {
            uint32_t h = nb_solver_choose(s);
            char buf[16];
            nb_format_syms(nb_dict_syms(d, h), len, buf);
            const uint32_t *c;
            printf("提示：%s（剩余 %u 个候选）\n", buf, nb_solver_candidates(s, &c));
            continue;
        }
        uint8_t syms[NB_MAX_LEN];
        int n = nb_parse_syms(line, syms, NB_MAX_LEN);
        nb_fb fb;
        e = n == len ? nb_game_guess(&g, syms, &fb) : NB_E_LENGTH;
        if (e != NB_OK) {
            printf("无效：%s\n", nb_strerror(e));
            continue;
        }
        print_row(syms, fb, len, color);
        nb_solver_apply_syms(s, syms, fb);
    }
    char buf[16];
    nb_format_syms(g.answer, len, buf);
    if (g.state == NB_WON) printf("猜中了！用了 %d 次%s。\n", g.rows, g.won_commutative ? "（交换律等价）" : "");
    else printf("答案是 %s\n", buf);
    nb_solver_free(s);
    return g.state == NB_WON ? 0 : 1;
}

/* ---------------------------------------------------------------- selftest / daily / dict */

static int cmd_selftest(void) {
    int fail = 0;
    const uint32_t expect[] = {0, 0, 0, 0, 0, 127, 206, 6661, 17723, 287288, 1404041};
    for (int len = 8; len <= 10; len += 2) {
        double t0 = term_now_ms();
        const nb_dict *d = data_dict(len);
        int ok = nb_dict_size(d) == expect[len];
        fail |= !ok;
        printf("%s %d 格题库 %u 个等式，%u 个交换律等价类（%.0f ms）\n", ok ? "[通过]" : "[失败]", len, nb_dict_size(d),
               nb_dict_class_count(d), term_now_ms() - t0);
    }
    const nb_dict *d = data_dict(10);
    nb_solver_opts o;
    data_solver_opts(10, NB_STRAT_EXPECTED, 1, &o);
    uint32_t n;
    uint32_t *ans = sample_answers(d, 300, 7, &n);
    nb_bench_result r;
    double t0 = term_now_ms();
    nb_bench(d, NB_STRAT_EXPECTED, &o, ans, n, &r, NULL, NULL, NULL);
    int ok = r.fails == 0 && r.worst <= 6;
    fail |= !ok;
    printf("%s E4 解 300 道 10 格题：平均 %.3f 步，最坏 %d，失败 %u（%.1f 秒，开局库%s）\n", ok ? "[通过]" : "[失败]", r.avg,
           r.worst, r.fails, (term_now_ms() - t0) / 1000, o.book ? "已加载" : "未找到");
    free(ans);
    printf("数据目录：%s\n", data_dir());
    return fail;
}

static int cmd_daily(int argc, char **argv) {
    int len = opt_int(argc, argv, "--len", 10);
    const nb_dict *d = need_dict(len);
    if (!d) return 2;
    int y, m, dd;
    const char *dy = opt(argc, argv, "--date", NULL);
    if (dy) {
        if (!parse_date(dy, &y, &m, &dd)) {
            fprintf(stderr, "日期无效：%s（格式 YYYY-MM-DD，且须是真实存在的日期）\n", dy);
            return 2;
        }
    } else today(&y, &m, &dd);
    char code[16];
    nb_share_encode(nb_dict_syms(d, nb_pick_daily(d, y, m, dd)), len, code);
    printf("%04d-%02d-%02d 的 %d 格每日题：%s\n", y, m, dd, len, code);
    return 0;
}

static int cmd_dict(int argc, char **argv) {
    int len = opt_int(argc, argv, "--len", 10);
    const nb_dict *d = need_dict(len);
    if (!d) return 2;
    printf("%d 格：%u 个等式，%u 个交换律等价类\n", len, nb_dict_size(d), nb_dict_class_count(d));
    const char *dump = opt(argc, argv, "--dump", NULL);
    if (dump) {
        FILE *f = fopen(dump, "w");
        if (!f) return 1;
        char buf[16];
        for (uint32_t i = 0; i < nb_dict_size(d); i++) {
            nb_format_syms(nb_dict_syms(d, i), len, buf);
            fprintf(f, "%s\n", buf);
        }
        fclose(f);
        printf("已写入 %s\n", dump);
    }
    return 0;
}

int batch_usage(void) {
    printf("用法：nerdle [--batch 命令 [选项]]\n"
           "  不带参数：打开交互界面（需要终端）\n\n"
           "  --batch selftest                         快速自检\n"
           "  --batch bench   [--len 10] [--strategy all|名称,…] [--sample 10000|0] [--seed N]\n"
           "                  [--commutative 1|0] [--no-book] [--threads N] [--json 文件]\n"
           "  --batch book    [--len 10] [--strategy expected] [--root-guesses N] [--probes N] [--out 文件]\n"
           "  --batch replay  [--len 10] [--strategy S] [--answer 等式|--share 码|--daily 日期|--seed N]\n"
           "                  [--top 8] [--out replay.json]\n"
           "  --batch suggest [--len 10] [--strategy S] --history \"等式:颜色;…\" [--top 5]\n"
           "  --batch play    [--len 10] [--daily 日期|--seed N|--share 码]   行模式游戏\n"
           "  --batch daily   [--len 10] [--date YYYY-MM-DD]                   每日题分享码\n"
           "  --batch dict    [--len 10] [--dump 文件]\n\n"
           "  颜色串：g 绿（位置正确）、p 紫（存在但位置不对）、b 黑（不存在）\n");
    print_strategies();
    return 0;
}

int batch_main(int argc, char **argv) {
    if (argc < 1) return batch_usage();
    const char *c = argv[0];
    if (!strcmp(c, "selftest")) return cmd_selftest();
    if (!strcmp(c, "bench")) return cmd_bench(argc, argv);
    if (!strcmp(c, "book")) return cmd_book(argc, argv);
    if (!strcmp(c, "replay")) return cmd_replay(argc, argv);
    if (!strcmp(c, "suggest")) return cmd_suggest(argc, argv);
    if (!strcmp(c, "play")) return cmd_play(argc, argv);
    if (!strcmp(c, "daily")) return cmd_daily(argc, argv);
    if (!strcmp(c, "dict")) return cmd_dict(argc, argv);
    return batch_usage();
}
