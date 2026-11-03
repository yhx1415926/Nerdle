/* 终端版共享状态的实现。 */
#if !defined(_WIN32) && !defined(_GNU_SOURCE)
#define _GNU_SOURCE
#endif
#define _CRT_SECURE_NO_WARNINGS

#include "common.h"
#include "term.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>

#ifdef _WIN32
#include <direct.h>
#include <windows.h>
#define PATH_SEP '\\'
#else
#include <unistd.h>
#define PATH_SEP '/'
#endif
#ifdef __APPLE__
#include <mach-o/dyld.h>
#endif

settings_t g_set = {NB_STRAT_EXPECTED, 1, COLOR_AUTO, 0, 1, 0};
stats_t g_stats;

static char g_data_dir[1024];
static char g_conf_dir[1024];
static nb_dict *g_dict[NB_MAX_LEN + 1];
static nb_book *g_book[NB_MAX_LEN + 1];
static nb_mlp *g_value[NB_MAX_LEN + 1], *g_policy[NB_MAX_LEN + 1];
static nb_curve g_curve[NB_MAX_LEN + 1];
static int g_has_curve[NB_MAX_LEN + 1], g_loaded[NB_MAX_LEN + 1];

static int file_exists(const char *p) {
    FILE *f = fopen(p, "rb");
    if (!f) return 0;
    fclose(f);
    return 1;
}

static void dirname_of(char *path) {
    char *a = strrchr(path, '/');
#ifdef _WIN32
    char *b = strrchr(path, '\\');
    if (b && (!a || b > a)) a = b;
#endif
    if (a) *a = 0;
    else strcpy(path, ".");
}

static int exe_dir(char *out, size_t n, const char *argv0) {
    out[0] = 0;
#if defined(_WIN32)
    DWORD k = GetModuleFileNameA(NULL, out, (DWORD)n);
    if (k == 0 || k >= n) out[0] = 0;
#elif defined(__APPLE__)
    uint32_t sz = (uint32_t)n;
    if (_NSGetExecutablePath(out, &sz) != 0) out[0] = 0;
#else
    ssize_t k = readlink("/proc/self/exe", out, n - 1);
    if (k > 0) out[k] = 0;
    else out[0] = 0;
#endif
    if (!out[0] && argv0) snprintf(out, n, "%s", argv0);
    if (!out[0]) return 0;
    dirname_of(out);
    return 1;
}

void data_init(const char *argv0) {
    const char *env = getenv("NERDLE_DATA");
    char exe[1024], cand[1100];
    if (env && *env) {
        snprintf(g_data_dir, sizeof g_data_dir, "%s", env);
    } else {
        const char *rel[] = {"%s/../core/data", "%s/core/data", "%s/data", "%s/../share/nerdle"};
        g_data_dir[0] = 0;
        if (exe_dir(exe, sizeof exe, argv0)) {
            for (size_t i = 0; i < sizeof rel / sizeof rel[0] && !g_data_dir[0]; i++) {
                snprintf(cand, sizeof cand, rel[i], exe);
                char probe[1200];
                snprintf(probe, sizeof probe, "%s/README.md", cand);
                if (file_exists(probe)) snprintf(g_data_dir, sizeof g_data_dir, "%.1000s", cand);
            }
        }
        const char *cwd_rel[] = {"core/data", "../core/data", "data"};
        for (size_t i = 0; i < sizeof cwd_rel / sizeof cwd_rel[0] && !g_data_dir[0]; i++) {
            char probe[256];
            snprintf(probe, sizeof probe, "%s/README.md", cwd_rel[i]);
            if (file_exists(probe)) snprintf(g_data_dir, sizeof g_data_dir, "%s", cwd_rel[i]);
        }
        if (!g_data_dir[0]) snprintf(g_data_dir, sizeof g_data_dir, "core/data");
    }
#ifdef _WIN32
    const char *app = getenv("APPDATA");
    snprintf(g_conf_dir, sizeof g_conf_dir, "%s\\nerdle", app ? app : ".");
    _mkdir(g_conf_dir);
#else
    const char *xdg = getenv("XDG_CONFIG_HOME"), *home = getenv("HOME");
    if (xdg && *xdg) snprintf(g_conf_dir, sizeof g_conf_dir, "%s/nerdle", xdg);
    else {
        char base[900];
        snprintf(base, sizeof base, "%s/.config", home ? home : ".");
        mkdir(base, 0755);
        snprintf(g_conf_dir, sizeof g_conf_dir, "%s/nerdle", base);
    }
    mkdir(g_conf_dir, 0755);
#endif
}

const char *data_dir(void) { return g_data_dir; }

static void load_models(int len) {
    if (g_loaded[len]) return;
    g_loaded[len] = 1;
    char p[1200];
    const nb_dict *d = data_dict(len);
    snprintf(p, sizeof p, "%s%cbook%d.bin", g_data_dir, PATH_SEP, len);
    g_book[len] = nb_book_load(p, d);
    snprintf(p, sizeof p, "%s%cvalue%d.bin", g_data_dir, PATH_SEP, len);
    g_value[len] = nb_mlp_load(p);
    if (g_value[len] && nb_mlp_inputs(g_value[len]) != NB_FEATURES) {
        nb_mlp_free(g_value[len]);
        g_value[len] = NULL;
    }
    snprintf(p, sizeof p, "%s%cpolicy%d.bin", g_data_dir, PATH_SEP, len);
    g_policy[len] = nb_mlp_load(p);
    if (g_policy[len] && nb_mlp_inputs(g_policy[len]) != NB_ACTION_FEATURES) {
        nb_mlp_free(g_policy[len]);
        g_policy[len] = NULL;
    }
    snprintf(p, sizeof p, "%s%ccurve%d.txt", g_data_dir, PATH_SEP, len);
    g_has_curve[len] = nb_curve_load(&g_curve[len], p) == NB_OK;
}

const nb_dict *data_dict(int len) {
    if (len < NB_MIN_LEN || len > NB_MAX_LEN) return NULL;
    if (!g_dict[len]) g_dict[len] = nb_dict_build(len, 0, 2);
    return g_dict[len];
}

int data_has_book(int len) {
    load_models(len);
    return g_book[len] != NULL;
}
int data_has_value(int len) {
    load_models(len);
    return g_value[len] != NULL;
}
int data_has_policy(int len) {
    load_models(len);
    return g_policy[len] != NULL;
}

void data_solver_opts(int len, int strategy, int commutative, nb_solver_opts *o) {
    nb_solver_opts_default(o, len);
    o->threads = 2;
    o->commutative = commutative;
    load_models(len);
    if (g_has_curve[len]) o->curve = &g_curve[len];
    o->value = g_value[len];
    o->policy = g_policy[len];
    if (g_book[len]) {
        o->book = g_book[len];
        /* 开局库的第 1、2 手按 E4 求得，只给“强”策略使用；其余策略只借用它的探测池 */
        o->book_moves = strategy == NB_STRAT_EXPECTED || strategy == NB_STRAT_LOOKAHEAD ||
                        strategy == NB_STRAT_VALUE || strategy == NB_STRAT_POLICY;
    }
}

void data_free(void) {
    for (int i = 0; i <= NB_MAX_LEN; i++) {
        nb_book_free(g_book[i]);
        nb_mlp_free(g_value[i]);
        nb_mlp_free(g_policy[i]);
        nb_dict_free(g_dict[i]);
        g_book[i] = NULL;
        g_value[i] = g_policy[i] = NULL;
        g_dict[i] = NULL;
    }
}

/* ---------------------------------------------------------------- 设置与统计 */

static FILE *conf_open(const char *name, const char *mode) {
    char p[1200];
    snprintf(p, sizeof p, "%s%c%s", g_conf_dir, PATH_SEP, name);
    return fopen(p, mode);
}

void settings_load(void) {
    FILE *f = conf_open("settings.txt", "r");
    if (!f) return;
    char k[64];
    int v;
    while (fscanf(f, "%63s %d", k, &v) == 2) {
        if (!strcmp(k, "strategy") && v >= 0 && v < NB_STRAT_COUNT) g_set.strategy = v;
        else if (!strcmp(k, "commutative")) g_set.commutative = v != 0;
        else if (!strcmp(k, "color") && v >= COLOR_AUTO && v <= COLOR_NONE) g_set.color_mode = v;
        else if (!strcmp(k, "tiles") && v >= 0 && v <= 2) g_set.tiles = v;
        else if (!strcmp(k, "mouse")) g_set.mouse = v != 0;
        else if (!strcmp(k, "ascii")) g_set.ascii = v != 0;
    }
    fclose(f);
}

void settings_save(void) {
    FILE *f = conf_open("settings.txt", "w");
    if (!f) return;
    fprintf(f, "strategy %d\ncommutative %d\ncolor %d\ntiles %d\nmouse %d\nascii %d\n", g_set.strategy,
            g_set.commutative, g_set.color_mode, g_set.tiles, g_set.mouse, g_set.ascii);
    fclose(f);
}

void stats_load(void) {
    memset(&g_stats, 0, sizeof g_stats);
    FILE *f = conf_open("stats.txt", "r");
    if (!f) return;
    char k[64];
    int v;
    while (fscanf(f, "%63s %d", k, &v) == 2) {
        if (!strcmp(k, "played")) g_stats.played = v;
        else if (!strcmp(k, "won")) g_stats.won = v;
        else if (!strcmp(k, "streak")) g_stats.streak = v;
        else if (!strcmp(k, "best_streak")) g_stats.best_streak = v;
        else if (!strcmp(k, "hints")) g_stats.hints = v;
        else if (!strncmp(k, "dist", 4)) {
            int i = atoi(k + 4);
            if (i >= 0 && i < NB_MAX_ROWS + 2) g_stats.dist[i] = v;
        }
    }
    fclose(f);
}

void stats_save(void) {
    FILE *f = conf_open("stats.txt", "w");
    if (!f) return;
    fprintf(f, "played %d\nwon %d\nstreak %d\nbest_streak %d\nhints %d\n", g_stats.played, g_stats.won,
            g_stats.streak, g_stats.best_streak, g_stats.hints);
    for (int i = 0; i < NB_MAX_ROWS + 2; i++) fprintf(f, "dist%d %d\n", i, g_stats.dist[i]);
    fclose(f);
}

int parse_date(const char *s, int *y, int *m, int *d) {
    if (!s || strlen(s) != 10 || s[4] != '-' || s[7] != '-') return 0;
    for (int i = 0; i < 10; i++) if (i != 4 && i != 7 && (s[i] < '0' || s[i] > '9')) return 0;
    if (sscanf(s, "%d-%d-%d", y, m, d) != 3 || *y < 2000 || *y > 9999 || *m < 1 || *m > 12) return 0;
    static const int days[] = {31,28,31,30,31,30,31,31,30,31,30,31};
    int limit = days[*m - 1] + (*m == 2 && (*y % 400 == 0 || (*y % 4 == 0 && *y % 100 != 0)));
    return *d >= 1 && *d <= limit;
}

void today(int *y, int *m, int *d) {
    time_t t = time(NULL);
    struct tm tmv;
#ifdef _WIN32
    localtime_s(&tmv, &t);
#else
    localtime_r(&t, &tmv);
#endif
    *y = tmv.tm_year + 1900;
    *m = tmv.tm_mon + 1;
    *d = tmv.tm_mday;
}
