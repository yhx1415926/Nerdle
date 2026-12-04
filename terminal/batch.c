/* 无界面批处理命令：selftest、bench、book、replay、suggest、play、daily、dict、learn。 */
#if !defined(_WIN32) && !defined(_GNU_SOURCE)
#define _GNU_SOURCE
#endif
#define _CRT_SECURE_NO_WARNINGS

#include "accel.h"
#include "common.h"
#include "term.h"

#include <math.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <direct.h>
#include <io.h>
#include <windows.h>
#define make_dir(p) _mkdir(p)
#define isatty _isatty
#define fileno _fileno
static void nap_ms(int ms) { Sleep((DWORD)ms); }
#else
#include <sys/stat.h>
#include <unistd.h>
#define make_dir(p) mkdir(p, 0755)
static void nap_ms(int ms) { usleep((useconds_t)ms * 1000); }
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

typedef struct {
    double t0, last;
    uint32_t last_total;
    double phase_t0;
} ex_prog;

/* 终端里原地刷新；重定向到日志时每 30 秒打一行，带预计剩余时间 */
static void ex_progress(void *ctx, uint32_t done, uint32_t total) {
    ex_prog *p = (ex_prog *)ctx;
    double now = term_now_ms();
    if (total != p->last_total || done == 0) {
        p->last_total = total;
        p->phase_t0 = now;
    }
    double el = (now - p->phase_t0) / 1000, eta = done ? el * (total - done) / done : 0;
    if (isatty(fileno(stderr)))
        fprintf(stderr, "\r  %u/%u (%.1f%%)  已用 %.0f 秒  预计还需 %.0f 秒   ", done, total, 100.0 * done / total, el,
                eta);
    else if (now - p->last >= 30000 || done == total) {
        p->last = now;
        fprintf(stderr, "[%7.0f 秒] %u/%u (%.1f%%)  预计还需 %.0f 秒\n", (now - p->t0) / 1000, done, total,
                100.0 * done / total, eta);
    }
    fflush(stderr);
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
    fflush(stdout);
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
        /* 写到文件（如 Slurm 日志）时每 30 秒一行进度，带预计剩余时间 */
        ex_prog pg;
        memset(&pg, 0, sizeof pg);
        pg.t0 = pg.phase_t0 = term_now_ms();
        pg.last_total = n;
        int tty = isatty(fileno(stderr));
        nb_bench(d, (nb_strategy)st, &o, ans, n, &r, steps, tty ? progress : ex_progress, tty ? NULL : &pg);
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

/* ---- 全量开局库 */

static volatile sig_atomic_t g_interrupted = 0;
static void on_sigint(int sig) {
    (void)sig;
    g_interrupted = 1;
}
static int ex_cancel(void *ctx) {
    (void)ctx;
    return g_interrupted;
}


static void ex_logmsg(void *ctx, const char *msg) {
    ex_prog *p = (ex_prog *)ctx;
    if (isatty(fileno(stderr))) fprintf(stderr, "\r%60s\r", "");
    printf("[%7.0f 秒] %s\n", (term_now_ms() - p->t0) / 1000, msg);
    fflush(stdout);
}

static void json_syms(FILE *f, const nb_dict *d, uint32_t g) {
    char buf[16];
    nb_format_syms(nb_dict_syms(d, g), nb_dict_len(d), buf);
    fprintf(f, "\"%s\"", buf);
}

static int write_ex_report(const char *path, const nb_dict *d, const nb_book *b, const nb_book *old,
                           const nb_exhaustive_report *r, const nb_exhaustive_opts *x, const nb_solver_opts *o) {
    FILE *f = fopen(path, "w");
    if (!f) return 0;
    uint32_t root = nb_book_first(b);
    fprintf(f, "{\n  \"len\": %d,\n  \"dict_size\": %u,\n  \"dict_hash\": \"%016llx\",\n", nb_dict_len(d),
            nb_dict_size(d), (unsigned long long)nb_dict_hash(d));
    fprintf(f, "  \"commutative\": %d,\n  \"endgame\": %u,\n  \"probes\": %u,\n  \"joint_k\": %u,\n",
            o->commutative, o->endgame, x->probes, x->joint_k);
    fprintf(f, "  \"threads\": %u,\n  \"seconds_step1_this_run\": %.1f,\n  \"seconds_step2_this_run\": %.1f,\n",
            r->threads, r->ms_step1 / 1000, r->ms_step2 / 1000);
    fprintf(f, "  \"root\": ");
    json_syms(f, d, root);
    fprintf(f, ",\n  \"old_root\": ");
    if (old) json_syms(f, d, nb_book_first(old));
    else fprintf(f, "null");
    /* 与旧库第 2 手的差异（仅当第 1 手相同） */
    if (old && nb_book_first(old) == root) {
        uint32_t P = (uint32_t)nb_pow3(nb_dict_len(d)), same = 0, diff = 0;
        for (uint32_t c = 0; c < P; c++) {
            uint32_t g1, g2;
            nb_fb fb = (nb_fb)c;
            if (!nb_book_lookup(b, &root, &fb, 1, &g1)) continue;
            if (nb_book_lookup(old, &root, &fb, 1, &g2) && g2 == g1) same++;
            else diff++;
        }
        fprintf(f, ",\n  \"second_moves_same_as_old\": %u,\n  \"second_moves_changed\": %u", same, diff);
    }
    fprintf(f, ",\n  \"step1_top\": [\n");
    uint32_t nt = r->ntop < 100 ? r->ntop : 100;
    for (uint32_t i = 0; i < nt; i++) {
        const nb_suggestion *s = &r->top[i];
        fprintf(f, "    {\"rank\": %u, \"guess\": ", i + 1);
        json_syms(f, d, s->guess);
        fprintf(f,
                ", \"expected_guesses\": %.9f, \"entropy\": %.6f, \"expected_rest\": %.3f, \"max_bucket\": %u, "
                "\"buckets\": %u}%s\n",
                s->stats.expected_guesses, s->stats.entropy, s->stats.expected_rest, s->stats.max_bucket,
                s->stats.buckets, i + 1 < nt ? "," : "");
    }
    fprintf(f, "  ],\n  \"joint\": [\n");
    for (uint32_t i = 0; i < r->njoint; i++) {
        const nb_joint_entry *j = &r->joint[i];
        fprintf(f, "    {\"guess\": ");
        json_syms(f, d, j->root);
        fprintf(f, ", \"e4_rank\": %u, \"e4\": %.9f, \"joint\": %.9f, \"buckets\": %u, \"chosen\": %s}%s\n",
                j->rank + 1, j->e4, j->joint, j->buckets, j->chosen ? "true" : "false", i + 1 < r->njoint ? "," : "");
    }
    fprintf(f, "  ]\n}\n");
    return fclose(f) == 0;
}

/* 全量开局库的加速器：macOS 默认用 GPU，--no-gpu 关闭；没有就返回 NULL（只用 CPU） */
static nb_accel *open_accel(int argc, char **argv, const nb_dict *d) {
    if (flag(argc, argv, "--no-gpu")) return NULL;
#if defined(NB_HAVE_METAL)
    char err[256] = "";
    nb_accel *a = accel_metal_new(d, err, sizeof err);
    if (a) printf("第 2 步：大小 %u–%u 的桶交给 GPU（%s），其余用 CPU；--no-gpu 可关闭\n", a->min_n, a->max_n, a->name);
    else fprintf(stderr, "GPU 不可用（%s），只用 CPU\n", err);
    return a;
#else
    (void)d;
    return NULL;
#endif
}

static int cmd_book_exhaustive(int argc, char **argv, int len, const nb_dict *d, nb_solver_opts *o,
                               const nb_book *old) {
    ex_prog pr;
    memset(&pr, 0, sizeof pr);
    pr.t0 = term_now_ms();
    if (flag(argc, argv, "--estimate")) {
        if (!old) {
            fprintf(stderr, "估时需要现有开局库的第 1 手（%s/book%d.bin）\n", data_dir(), len);
            return 2;
        }
        uint32_t g1 = (uint32_t)opt_int(argc, argv, "--est-guesses", 2000);
        uint32_t b2 = (uint32_t)opt_int(argc, argv, "--est-buckets", 200);
        nb_exhaustive_estimate_result r;
        printf("估时：%d 格，%d 线程；第 1 步抽 %u 个猜测，第 2 步抽约 %u 个桶（第 1 手用现有开局库的）\n", len,
               o->threads > 0 ? o->threads : nb_default_threads(), g1, b2);
        nb_accel *acc = open_accel(argc, argv, d);
        int e = nb_exhaustive_estimate(d, o, nb_book_first(old), g1, b2, acc, &r, ex_progress, &pr);
        progress_end();
        accel_free(acc);
        if (e != NB_OK) {
            fprintf(stderr, "估时失败：%s\n", nb_strerror(e));
            return 1;
        }
        double c1 = r.step1_core_ms / 3.6e6, c2 = r.step2_core_ms / 3.6e6;
        printf("每次反馈计算：%.1f ns（单核，含统计开销）\n", r.ns_per_pair);
        printf("第 1 步全量：约 %.1f 核·小时（本机 %u 线程约 %.1f 小时）\n", c1, r.threads, c1 / r.threads);
        printf("第 2 步全量（每个第 1 手）：约 %.1f 核·小时（抽样 %u/%u 桶；本机约 %.1f 小时）\n", c2,
               r.step2_buckets, r.step2_total_buckets, c2 / r.threads);
        int K = opt_int(argc, argv, "--joint", 0);
        if (acc) {
            double w2 = r.step2_wall_est_ms / 3.6e6;
            printf("本机 CPU + GPU：第 2 步每个第 1 手约 %.2f 小时（抽样中 %u 个桶用了 GPU）；第 1 步 + 联合 K=%d 约 %.1f 小时\n",
                   w2, r.step2_accel_buckets, K > 0 ? K : 100, c1 / r.threads + w2 * (K > 0 ? K : 100));
        }
        printf("外推到 256 核（按 100%% / 50%% 并行效率，且单核速度与本机相同）：\n");
        printf("  模式 A（第 1 步 + 1 个第 2 步）：%.1f / %.1f 小时\n", (c1 + c2) / 256, (c1 + c2) / 128);
        int ks[] = {K, 100, 1000};
        for (int i = 0; i < 3; i++)
            if (ks[i] > 0 && (i == 0 || ks[i] != K))
                printf("  联合 K=%d：%.1f / %.1f 小时\n", ks[i], (c1 + c2 * ks[i]) / 256, (c1 + c2 * ks[i]) / 128);
        return 0;
    }

    nb_exhaustive_opts x;
    nb_exhaustive_opts_default(&x);
    x.probes = (uint32_t)opt_int(argc, argv, "--probes", 3000);
    x.joint_k = (uint32_t)opt_int(argc, argv, "--joint", 0);
    const char *sh = opt(argc, argv, "--shard", NULL);
    if (sh) {
        unsigned a = 0, n = 0;
        if (sscanf(sh, "%u/%u", &a, &n) != 2 || n == 0 || a >= n) {
            fprintf(stderr, "--shard 的格式是 i/n，0 ≤ i < n，例如 0/4\n");
            return 2;
        }
        x.shard = a;
        x.nshards = n;
    }
    x.log = ex_logmsg;
    x.log_ctx = &pr;
    char sdef[256];
    snprintf(sdef, sizeof sdef, "exhaustive%d", len);
    const char *state = opt(argc, argv, "--state", sdef);
    make_dir(state);
    x.state_dir = state;
    char odef[1200], rpath[1300];
    snprintf(odef, sizeof odef, "%s/book%d.bin", state, len);
    const char *out = opt(argc, argv, "--out", odef);
    snprintf(rpath, sizeof rpath, "%s.report.json", out);
    printf("全量构建 %d 格开局库（E4）：状态目录 %s（中断后用同一命令续跑），产物 %s\n", len, state, out);
    if (x.nshards > 1) printf("分片 %u/%u：只算排名 %% %u == %u 的第 1 手\n", x.shard, x.nshards, x.nshards, x.shard);
    fflush(stdout);
    signal(SIGINT, on_sigint);
    signal(SIGTERM, on_sigint); /* Slurm 到时、scancel 先发 SIGTERM：存好已完成的部分再退出 */
    nb_exhaustive_report rep;
    int err = NB_OK;
    x.accel = open_accel(argc, argv, d);
    nb_book *b = nb_book_build_exhaustive(d, o, &x, &rep, ex_progress, &pr, ex_cancel, &err);
    progress_end();
    accel_free(x.accel);
    x.accel = NULL;
    signal(SIGINT, SIG_DFL);
    signal(SIGTERM, SIG_DFL);
    if (!b && err == NB_OK && rep.missing) {
        printf("本分片已完成。其余 %u 个第 1 手由别的分片计算；全部完成后运行不带 --shard 的同一命令汇总出开局库。\n",
               rep.missing);
        return 0;
    }
    if (!b) {
        fprintf(stderr, "%s：%s\n", err == NB_E_CANCELLED ? "已中断，已完成的部分保存在状态目录" : "构建失败",
                nb_strerror(err));
        return err == NB_E_CANCELLED ? 130 : 1;
    }
    char buf[16];
    nb_format_syms(nb_dict_syms(d, nb_book_first(b)), len, buf);
    int e = nb_book_save(b, out);
    printf("第 1 手：%s；%s：%s\n", buf, e == NB_OK ? "已保存" : nb_strerror(e), out);
    if (write_ex_report(rpath, d, b, old, &rep, &x, o)) printf("报告：%s\n", rpath);
    else fprintf(stderr, "无法写入 %s\n", rpath);
    nb_exhaustive_report_free(&rep);
    nb_book_free(b);
    return e == NB_OK ? 0 : 1;
}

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
    const nb_book *old = o.book;
    o.book = NULL;
    o.threads = opt_int(argc, argv, "--threads", 0);
    if (flag(argc, argv, "--exhaustive") || flag(argc, argv, "--estimate")) {
        if (st != NB_STRAT_EXPECTED) {
            fprintf(stderr, "全量开局库只支持 --strategy expected（E4）\n");
            return 2;
        }
        return cmd_book_exhaustive(argc, argv, len, d, &o, old);
    }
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

/* ---------------------------------------------------------------- learn（在线自主学习） */

static int parse_reward(const char *spec, nb_learn_config *c) {
    char buf[256];
    snprintf(buf, sizeof buf, "%s", spec);
    for (char *t = strtok(buf, ","); t; t = strtok(NULL, ",")) {
        char *eq = strchr(t, '=');
        if (!eq) return -1;
        *eq = 0;
        float v = (float)atof(eq + 1);
        if (!strcmp(t, "win")) c->r_win = v;
        else if (!strcmp(t, "step")) c->r_step = v;
        else if (!strcmp(t, "loss")) c->r_loss = v;
        else if (!strcmp(t, "info")) c->r_info = v;
        else return -1;
    }
    return 0;
}

static void show_episode(const nb_learn_episode *e, int delay_ms) {
    char ans[16];
    nb_format_syms(e->answer, e->len, ans);
    printf("  第 %llu 局训练（答案 %s）\n", (unsigned long long)e->episode, delay_ms ? "播放后显示" : ans);
    int color = isatty(fileno(stdout));
    for (int r = 0; r < e->rows; r++) {
        if (delay_ms) nap_ms(delay_ms);
        printf("  ");
        print_row(e->guess[r], e->fb[r], e->len, color);
        printf("    候选 %u → %u · 选中概率 %.0f%% · 奖励 %+.1f%s%s\n", e->cands_before[r], e->cands_after[r],
               100.0 * e->prob[r], e->reward[r], e->expert[r] >= 0 || e->explored[r] ? " · " : "",
               e->expert[r] >= 0 ? nb_learn_expert_title(e->expert[r]) : e->explored[r] ? "随机探索" : "");
    }
    printf("  %s · 答案 %s · 整局回报 %+.1f\n", e->won ? "解出" : "未解出", ans, e->total_return);
}

static int cmd_learn(int argc, char **argv) {
    int len = opt_int(argc, argv, "--len", 8);
    if (len < NB_MIN_LEN || len > 8) {
        fprintf(stderr, "在线学习支持 --len 5–8\n");
        return 2;
    }
    const nb_dict *d = need_dict(len);
    if (!d) return 2;
    int threads = opt_int(argc, argv, "--threads", 2);
    long episodes = (long)opt_int(argc, argv, "--episodes", 2000);
    const char *algo = opt(argc, argv, "--algo", "all");
    const char *load = opt(argc, argv, "--load", NULL);
    const char *save = opt(argc, argv, "--save", NULL);
    const char *reward = opt(argc, argv, "--reward", NULL);
    int watch = flag(argc, argv, "--watch");
    nb_learn_pool *p = nb_learn_pool_new(threads);
    int ids[NB_LEARN_ALGO_COUNT], n = 0;
    if (load && *load) {
        int id = nb_learn_load(p, d, load, NULL);
        if (id <= 0) {
            fprintf(stderr, "无法加载 %s（长度需为 %d）\n", load, len);
            nb_learn_pool_free(p);
            return 2;
        }
        ids[n++] = id;
    } else {
        for (int a = 0; a < NB_LEARN_ALGO_COUNT; a++) {
            if (strcmp(algo, "all") && strcmp(algo, nb_learn_algo_name(a))) continue;
            nb_learn_config c;
            nb_learn_preset(a, len, &c);
            if (reward && parse_reward(reward, &c) != 0) {
                fprintf(stderr, "--reward 格式：win=10,step=-1,loss=-10,info=0\n");
                nb_learn_pool_free(p);
                return 2;
            }
            ids[n++] = nb_learn_add(p, d, &c, nb_learn_algo_title(a));
        }
    }
    if (!n) {
        fprintf(stderr, "未知算法 %s；可选 all", algo);
        for (int a = 0; a < NB_LEARN_ALGO_COUNT; a++) fprintf(stderr, " %s", nb_learn_algo_name(a));
        fputc('\n', stderr);
        nb_learn_pool_free(p);
        return 2;
    }
    printf("在线学习 · %d 格 · %d 个线程 · 每个学习器 %ld 局\n", len, nb_learn_pool_threads(p), episodes);
    for (int i = 0; i < n; i++) nb_learn_run(p, ids[i], 1);
    for (int tick = 1;; tick++) {
        nap_ms(50);
        int done = 1;
        for (int i = 0; i < n; i++) {
            nb_learn_stats st;
            nb_learn_stats_get(p, ids[i], &st);
            if ((long)st.episodes >= episodes) nb_learn_run(p, ids[i], 0);
            else done = 0;
        }
        if (!done && tick % 20) continue;
        for (int i = 0; i < n; i++) {
            nb_learn_stats st;
            nb_learn_config c;
            nb_learn_stats_get(p, ids[i], &st);
            nb_learn_config_get(p, ids[i], &c);
            printf("  %-10s 局 %7llu  %5.0f 局/秒  胜率 %5.1f%%  平均 %.2f 步  ε %.2f\n", nb_learn_algo_name(c.algo),
                   (unsigned long long)st.episodes, st.eps_per_sec, 100 * st.win_rate, st.avg_guesses, st.epsilon);
        }
        if (done) break;
        printf("\n");
    }
    for (int i = 0; i < n; i++) {
        nb_learn_config c;
        nb_learn_config_get(p, ids[i], &c);
        nb_learn_episode e;
        printf("\n%s · 最近一局训练：\n", nb_learn_algo_title(c.algo));
        if (nb_learn_latest(p, ids[i], &e) == NB_OK) show_episode(&e, 0);
    }
    if (watch) {
        /* 继续训练，按人类速度回放最新的训练局；回车看下一局，q 退出 */
        for (int i = 0; i < n; i++) nb_learn_run(p, ids[i], 1);
        char line[64];
        for (int k = 0;; k = (k + 1) % n) {
            nb_learn_config c;
            nb_learn_config_get(p, ids[k], &c);
            nb_learn_episode e;
            printf("\n%s：\n", nb_learn_algo_title(c.algo));
            if (nb_learn_latest(p, ids[k], &e) == NB_OK) show_episode(&e, 700);
            printf("回车：播放下一个学习器最新的训练局；q：退出 ");
            fflush(stdout);
            if (!fgets(line, sizeof line, stdin) || line[0] == 'q') break;
        }
        for (int i = 0; i < n; i++) nb_learn_run(p, ids[i], 0);
    }
    int rc = 0;
    if (save && *save) {
        if (n != 1) {
            fprintf(stderr, "--save 只能用于单个学习器（请指定 --algo）\n");
            rc = 2;
        } else if (nb_learn_save(p, ids[0], save) != NB_OK) {
            fprintf(stderr, "保存失败：%s\n", save);
            rc = 1;
        } else printf("\n已保存到 %s\n", save);
    }
    nb_learn_pool_free(p);
    return rc;
}

int batch_usage(void) {
    printf("用法：nerdle [--batch 命令 [选项]]\n"
           "  不带参数：打开交互界面（需要终端）\n\n"
           "  --batch selftest                         快速自检\n"
           "  --batch bench   [--len 10] [--strategy all|名称,…] [--sample 10000|0] [--seed N]\n"
           "                  [--commutative 1|0] [--no-book] [--threads N] [--json 文件]\n"
           "  --batch book    [--len 10] [--strategy expected] [--root-guesses N] [--probes N] [--out 文件]\n"
           "  --batch book    --exhaustive [--len 10] [--joint K] [--state 目录] [--probes 3000] [--threads N]\n"
           "                  [--shard i/n]   多个作业共用一个状态目录时各算一部分第 1 手\n"
           "                  [--no-gpu]      macOS 默认把第 2 步的大桶交给 GPU（结果与纯 CPU 相同）；加此项只用 CPU\n"
           "                  [--out 文件]   全量：第 1 步全部猜测×全部答案，第 2 步每桶全部猜测；可中断续跑\n"
           "  --batch book    --estimate [--len 10] [--joint K] [--threads N]   抽样测速，外推全量耗时\n"
           "  --batch replay  [--len 10] [--strategy S] [--answer 等式|--share 码|--daily 日期|--seed N]\n"
           "                  [--top 8] [--out replay.json]\n"
           "  --batch suggest [--len 10] [--strategy S] --history \"等式:颜色;…\" [--top 5]\n"
           "  --batch play    [--len 10] [--daily 日期|--seed N|--share 码]   行模式游戏\n"
           "  --batch daily   [--len 10] [--date YYYY-MM-DD]                   每日题分享码\n"
           "  --batch dict    [--len 10] [--dump 文件]\n"
           "  --batch learn   [--algo all|qlearn|reinforce|cem|ucb] [--len 8] [--threads 2] [--episodes 2000]\n"
           "                  [--reward win=10,step=-1,loss=-10,info=0] [--save 文件] [--load 文件] [--watch]\n\n"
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
    if (!strcmp(c, "learn")) return cmd_learn(argc, argv);
    return batch_usage();
}
