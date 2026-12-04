/* mc_bridge：Minecraft 模组使用的 libnerdle 封装，见 mc_bridge.h。 */
#include "mc_bridge.h"

#include <pthread.h>
#include <stdio.h>
#include <string.h>

#include "nerdle.h"

static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
static char g_data_dir[1024];

typedef struct {
    nb_dict *dict;
    nb_book *book;
    nb_mlp *value, *policy;
    nb_curve curve;
    int has_curve;
} assets;

static assets g_assets[NB_MAX_LEN + 1];

const char *mcb_version(void) { return nb_version(); }
const char *mcb_strerror(int code) { return nb_strerror(code); }
const char *mcb_strategy_title(int strategy) {
    if (strategy < 0 || strategy >= NB_STRAT_COUNT) return "";
    return nb_strategy_title((nb_strategy)strategy);
}

void mcb_set_data_dir(const char *dir) {
    pthread_mutex_lock(&g_lock);
    snprintf(g_data_dir, sizeof g_data_dir, "%s", dir ? dir : "");
    pthread_mutex_unlock(&g_lock);
}

static nb_mlp *load_model(const char *name, int len, int inputs) {
    char p[1200];
    snprintf(p, sizeof p, "%s/%s%d.bin", g_data_dir, name, len);
    nb_mlp *m = nb_mlp_load(p);
    if (m && nb_mlp_inputs(m) != inputs) {
        nb_mlp_free(m);
        m = NULL;
    }
    return m;
}

/* 调用者持锁 */
static assets *prepare_locked(int len) {
    if (len < NB_MIN_LEN || len > NB_MAX_LEN) return NULL;
    assets *a = &g_assets[len];
    if (a->dict) return a;
    a->dict = nb_dict_build(len, 0, 2);
    if (!a->dict) return NULL;
    if (g_data_dir[0]) {
        char p[1200];
        snprintf(p, sizeof p, "%s/book%d.bin", g_data_dir, len);
        a->book = nb_book_load(p, a->dict);
        a->value = load_model("value", len, NB_FEATURES);
        a->policy = load_model("policy", len, NB_ACTION_FEATURES);
        snprintf(p, sizeof p, "%s/curve%d.txt", g_data_dir, len);
        a->has_curve = nb_curve_load(&a->curve, p) == NB_OK;
    }
    return a;
}

int mcb_prepare(int len) {
    pthread_mutex_lock(&g_lock);
    assets *a = prepare_locked(len);
    pthread_mutex_unlock(&g_lock);
    return a ? NB_OK : NB_E_ARG;
}

int mcb_ready(int len) {
    if (len < NB_MIN_LEN || len > NB_MAX_LEN) return 0;
    pthread_mutex_lock(&g_lock);
    int r = g_assets[len].dict != NULL;
    pthread_mutex_unlock(&g_lock);
    return r;
}

uint32_t mcb_dict_size(int len) {
    pthread_mutex_lock(&g_lock);
    assets *a = prepare_locked(len);
    uint32_t n = a ? nb_dict_size(a->dict) : 0;
    pthread_mutex_unlock(&g_lock);
    return n;
}

/* 解析 + 规则校验。len=0 接受任意长度。返回长度或负的错误码。 */
static int parse_checked(const char *text, int len, uint8_t *syms) {
    if (!text) return -NB_E_ARG;
    /* 用更大的缓冲解析，好区分“太长”与“非法字符” */
    uint8_t buf[64];
    int n = nb_parse_syms(text, buf, (int)sizeof buf);
    if (n < 0) return -NB_E_CHAR;
    if (n < NB_MIN_LEN || n > NB_MAX_LEN || (len && n != len)) return -NB_E_LENGTH;
    memcpy(syms, buf, (size_t)n);
    int e = nb_check(syms, n, 0, NULL, NULL);
    return e == NB_OK ? n : -e;
}

int mcb_normalize(const char *text, int len, char *out) {
    uint8_t s[NB_MAX_LEN];
    int n = parse_checked(text, len, s);
    if (n < 0) return -n;
    nb_format_syms(s, n, out);
    return NB_OK;
}

static int emit_answer(const assets *a, uint32_t id, char *out, char *share) {
    if (id == UINT32_MAX || id >= nb_dict_size(a->dict)) return NB_E_ARG;
    const uint8_t *s = nb_dict_syms(a->dict, id);
    int len = nb_dict_len(a->dict);
    if (out) nb_format_syms(s, len, out);
    if (share) nb_share_encode(s, len, share);
    return NB_OK;
}

int mcb_pick(int len, int kind, int difficulty, int y, int m, int d, uint64_t seed, char *out, char *share) {
    if (difficulty < NB_DIFF_ANY || difficulty > NB_DIFF_HARD) return NB_E_ARG;
    pthread_mutex_lock(&g_lock);
    int e = NB_E_ARG;
    assets *a = prepare_locked(len);
    if (a) {
        uint32_t id;
        if (kind == 1) {
            id = nb_pick_daily(a->dict, y, m, d);
        } else {
            uint64_t rng = seed ? seed : 0x9E3779B97F4A7C15ULL;
            id = nb_pick_random(a->dict, &rng, difficulty);
        }
        e = emit_answer(a, id, out, share);
    }
    pthread_mutex_unlock(&g_lock);
    return e;
}

static int custom_syms(const uint8_t *s, int n, char *out, char *share) {
    pthread_mutex_lock(&g_lock);
    int e = NB_E_ARG;
    assets *a = prepare_locked(n);
    if (a) {
        int64_t id = nb_dict_find(a->dict, s);
        e = id < 0 ? NB_E_NOT_IN_DICT : emit_answer(a, (uint32_t)id, out, share);
    }
    pthread_mutex_unlock(&g_lock);
    return e;
}

int mcb_custom(const char *text, char *out, char *share) {
    uint8_t s[NB_MAX_LEN];
    int n = parse_checked(text, 0, s);
    if (n < 0) return -n;
    return custom_syms(s, n, out, share);
}

int mcb_share_decode(const char *code, char *out, char *share) {
    if (!code) return NB_E_ARG;
    uint8_t s[NB_MAX_LEN];
    int n = 0;
    int e = nb_share_decode(code, s, &n);
    if (e != NB_OK) return e;
    return custom_syms(s, n, out, share);
}

/* 把逗号分隔的历史解析成 rows 行；每行须为 len 格合法等式。返回行数或负的错误码。 */
static int parse_history(const char *history, int len, uint8_t rows[NB_MAX_ROWS][NB_MAX_LEN]) {
    int r = 0;
    if (!history) return 0;
    const char *p = history;
    while (*p) {
        const char *q = strchr(p, ',');
        size_t n = q ? (size_t)(q - p) : strlen(p);
        if (n > 0) {
            if (r >= NB_MAX_ROWS || n >= 64) return -NB_E_ARG;
            char buf[64];
            memcpy(buf, p, n);
            buf[n] = 0;
            int k = parse_checked(buf, len, rows[r]);
            if (k < 0) return k;
            r++;
        }
        if (!q) break;
        p = q + 1;
    }
    return r;
}

int mcb_guess(const char *answer, int commutative, const char *history, const char *guess,
              uint8_t *colors_out, int *state_out, int *equiv_out, uint8_t *keys_out) {
    uint8_t ans[NB_MAX_LEN], g[NB_MAX_LEN], hist[NB_MAX_ROWS][NB_MAX_LEN];
    int len = parse_checked(answer, 0, ans);
    if (len < 0) return NB_E_ARG;
    int rows = parse_history(history, len, hist);
    if (rows < 0) return NB_E_ARG;
    int n = parse_checked(guess, len, g);
    if (n < 0) return -n;

    nb_game game;
    nb_game_config cfg;
    nb_game_config_default(&cfg, len);
    cfg.commutative = commutative ? 1 : 0;
    if (nb_game_start(&game, &cfg, ans) != NB_OK) return NB_E_ARG;
    for (int i = 0; i < rows; i++)
        if (nb_game_guess(&game, hist[i], NULL) != NB_OK) return NB_E_GAME_OVER;
    nb_fb fb = 0;
    int e = nb_game_guess(&game, g, &fb);
    if (e != NB_OK) return e;

    if (colors_out) nb_fb_decode(fb, len, colors_out);
    if (state_out) *state_out = game.state == NB_WON ? 1 : game.state == NB_LOST ? 2 : 0;
    if (equiv_out) *equiv_out = game.won_commutative;
    if (keys_out) memcpy(keys_out, game.key_color, NB_SYMBOLS);
    return NB_OK;
}

int mcb_hint(int len, int strategy, int commutative, const char *history, const uint8_t *colors,
             char *out, uint32_t *cands_out, double *entropy_out) {
    if (strategy < 0 || strategy >= NB_STRAT_COUNT) return NB_E_ARG;
    uint8_t hist[NB_MAX_ROWS][NB_MAX_LEN];
    int rows = parse_history(history, len, hist);
    if (rows < 0) return NB_E_ARG;
    if (rows > 0 && !colors) return NB_E_ARG;

    pthread_mutex_lock(&g_lock);
    int e = NB_E_ARG;
    assets *a = prepare_locked(len);
    if (!a) goto done;
    if ((strategy == NB_STRAT_VALUE && !a->value) || (strategy == NB_STRAT_POLICY && !a->policy)) goto done;

    nb_solver_opts o;
    nb_solver_opts_default(&o, len);
    o.threads = 2;
    o.commutative = commutative ? 1 : 0;
    if (a->has_curve) o.curve = &a->curve;
    o.value = a->value;
    o.policy = a->policy;
    if (a->book) {
        o.book = a->book;
        o.book_moves = strategy == NB_STRAT_EXPECTED || strategy == NB_STRAT_LOOKAHEAD ||
                       strategy == NB_STRAT_VALUE || strategy == NB_STRAT_POLICY;
    }
    if (strategy == NB_STRAT_POLICY) o.top_k = 12;

    nb_solver *s = nb_solver_new(a->dict, (nb_strategy)strategy, &o);
    if (!s) goto done;
    for (int i = 0; i < rows; i++) nb_solver_apply_syms(s, hist[i], nb_fb_encode(colors + i * len, len));
    const uint32_t *ids;
    uint32_t count = nb_solver_candidates(s, &ids);
    if (cands_out) *cands_out = count;
    if (count == 0) {
        e = NB_E_NOT_IN_DICT;
    } else {
        uint32_t pick = nb_solver_choose(s);
        if (pick != UINT32_MAX) {
            if (entropy_out) *entropy_out = nb_solver_eval(s, pick).entropy;
            e = emit_answer(a, pick, out, NULL);
        }
    }
    nb_solver_free(s);
done:
    pthread_mutex_unlock(&g_lock);
    return e;
}
