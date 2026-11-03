/* 对局状态、出题（随机 / 每日 / 难度）与分享码。 */
#include "nb_internal.h"

void nb_game_config_default(nb_game_config *c, int len) {
    c->len = len;
    c->max_rows = NB_DEFAULT_ROWS;
    c->commutative = 1;
    c->rules = 0;
}

int nb_game_start(nb_game *g, const nb_game_config *c, const uint8_t *answer) {
    if (c->len < NB_MIN_LEN || c->len > NB_MAX_LEN || c->max_rows < 1 || c->max_rows > NB_MAX_ROWS) return NB_E_ARG;
    int e = nb_check(answer, c->len, c->rules, NULL, NULL);
    if (e != NB_OK) return e;
    memset(g, 0, sizeof(*g));
    g->cfg = *c;
    memcpy(g->answer, answer, (size_t)c->len);
    g->state = NB_PLAYING;
    return NB_OK;
}

int nb_game_guess(nb_game *g, const uint8_t *syms, nb_fb *fb_out) {
    if (g->state != NB_PLAYING) return NB_E_GAME_OVER;
    int len = g->cfg.len;
    int e = nb_check(syms, len, g->cfg.rules, NULL, NULL);
    if (e != NB_OK) return e;
    nb_fb fb = nb_fb_calc(syms, g->answer, len);
    int r = g->rows++;
    memcpy(g->guess[r], syms, (size_t)len);
    g->fb[r] = fb;
    uint8_t col[NB_MAX_LEN];
    nb_fb_decode(fb, len, col);
    for (int i = 0; i < len; i++) {
        uint8_t k = (uint8_t)(col[i] + 1); /* 1 黑 2 紫 3 绿 */
        if (k > g->key_color[syms[i]]) g->key_color[syms[i]] = k;
    }
    if (fb == nb_fb_win(len)) {
        g->state = NB_WON;
    } else if (g->cfg.commutative && nb_equivalent(syms, g->answer, len)) {
        g->state = NB_WON;
        g->won_commutative = 1;
    } else if (g->rows >= g->cfg.max_rows) {
        g->state = NB_LOST;
    }
    if (fb_out) *fb_out = fb;
    return NB_OK;
}

/* ---------------------------------------------------------------- 出题 */

static uint32_t member_of(const nb_dict *d, uint32_t rep, uint64_t *rng) {
    const uint32_t *m;
    uint32_t c = nb_dict_class_members(d, rep, &m);
    return c ? m[nb_rand_below(rng, c)] : rep;
}

uint32_t nb_pick_random(const nb_dict *d, uint64_t *rng, int difficulty) {
    if (d->nclass == 0) return NB_NONE;
    for (int tries = 0; tries < 10000; tries++) {
        uint32_t rep = d->reps[nb_rand_below(rng, d->nclass)];
        if (difficulty == NB_DIFF_ANY || d->difficulty[rep] == difficulty) return member_of(d, rep, rng);
    }
    return member_of(d, d->reps[nb_rand_below(rng, d->nclass)], rng);
}

uint32_t nb_pick_daily(const nb_dict *d, int year, int month, int day) {
    uint64_t seed = 0x4E6572646C65ULL; /* "Nerdle" */
    seed ^= (uint64_t)(year * 10000 + month * 100 + day) * 0x9E3779B97F4A7C15ULL;
    seed ^= (uint64_t)d->len << 56;
    nb_splitmix64(&seed);
    return nb_pick_random(d, &seed, NB_DIFF_ANY);
}

/* ---------------------------------------------------------------- 分享码 */

static const char B32[] = "0123456789ABCDEFGHJKMNPQRSTVWXYZ"; /* Crockford base32 */

static int b32_value(char c) {
    if (c >= 'a' && c <= 'z') c = (char)(c - 'a' + 'A');
    if (c == 'O') c = '0';
    if (c == 'I' || c == 'L') c = '1';
    for (int i = 0; i < 32; i++)
        if (B32[i] == c) return i;
    return -1;
}

static unsigned share_checksum(uint64_t payload) {
    uint64_t s = payload * 0x9E3779B97F4A7C15ULL;
    return (unsigned)(s >> 59); /* 5 bit */
}

int nb_share_encode(const uint8_t *syms, int len, char out[16]) {
    if (len < NB_MIN_LEN || len > NB_MAX_LEN) return NB_E_ARG;
    /* 3 bit 长度 + 40 bit 符号 + 5 bit 校验 = 48 bit，按 50 bit 输出 10 个字符 */
    uint64_t payload = (uint64_t)(len - NB_MIN_LEN);
    for (int i = 0; i < NB_MAX_LEN; i++) payload = (payload << 4) | (i < len ? syms[i] : 15u);
    uint64_t v = (payload << 5) | share_checksum(payload);
    memcpy(out, "NB-", 3);
    for (int i = 9; i >= 0; i--) {
        out[3 + i] = B32[v & 31u];
        v >>= 5;
    }
    out[13] = 0;
    return NB_OK;
}

int nb_share_decode(const char *code, uint8_t *syms, int *len) {
    while (*code == ' ') code++;
    if ((code[0] == 'N' || code[0] == 'n') && (code[1] == 'B' || code[1] == 'b') && code[2] == '-') code += 3;
    uint64_t v = 0;
    int n = 0;
    for (; *code && n < 10; code++) {
        if (*code == '-' || *code == ' ') continue;
        int x = b32_value(*code);
        if (x < 0) return NB_E_FORMAT;
        v = (v << 5) | (uint64_t)x;
        n++;
    }
    if (n != 10) return NB_E_FORMAT;
    while (*code == ' ' || *code == '-') code++;
    if (*code || (v >> 48)) return NB_E_FORMAT;
    uint64_t payload = v >> 5;
    if ((v & 31u) != share_checksum(payload)) return NB_E_FORMAT;
    int l = (int)((payload >> 40) & 7u) + NB_MIN_LEN;
    if (l > NB_MAX_LEN) return NB_E_FORMAT;
    for (int i = 0; i < NB_MAX_LEN; i++) {
        unsigned s = (unsigned)((payload >> (4 * (NB_MAX_LEN - 1 - i))) & 15u);
        if (i < l) {
            if (s >= NB_SYMBOLS) return NB_E_FORMAT;
            syms[i] = (uint8_t)s;
        }
    }
    *len = l;
    return nb_check(syms, l, NB_RULE_ALLOW_LONE_ZERO, NULL, NULL) == NB_OK ? NB_OK : NB_E_FORMAT;
}
