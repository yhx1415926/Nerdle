/* 符号编码、反馈编解码、错误信息、策略名称等基础工具。 */
#include "nb_internal.h"

#include <time.h>
#ifdef _WIN32
#include <windows.h>
#endif

const int nb_pow3_tab[NB_MAX_LEN + 1] = {1, 3, 9, 27, 81, 243, 729, 2187, 6561, 19683, 59049};
const int64_t nb_p10[11] = {1, 10, 100, 1000, 10000, 100000, 1000000, 10000000, 100000000, 1000000000, 10000000000LL};

static const char SYM_ASCII[NB_SYMBOLS] = {'0', '1', '2', '3', '4', '5', '6', '7', '8', '9', '+', '-', '*', '/', '='};
static const char *const SYM_DISPLAY[NB_SYMBOLS] = {"0", "1", "2", "3", "4", "5", "6", "7",
                                                    "8", "9", "+", "\xe2\x88\x92", "\xc3\x97", "\xc3\xb7", "="};

int nb_sym_from_char(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    switch (c) {
    case '+': return NB_SYM_PLUS;
    case '-': return NB_SYM_MINUS;
    case '*': case 'x': case 'X': return NB_SYM_TIMES;
    case '/': case ':': return NB_SYM_DIVIDE;
    case '=': return NB_SYM_EQUALS;
    default: return -1;
    }
}

char nb_char_from_sym(int sym) { return (sym >= 0 && sym < NB_SYMBOLS) ? SYM_ASCII[sym] : '?'; }
const char *nb_sym_display(int sym) { return (sym >= 0 && sym < NB_SYMBOLS) ? SYM_DISPLAY[sym] : "?"; }
int nb_pow3(int len) { return (len >= 0 && len <= NB_MAX_LEN) ? nb_pow3_tab[len] : 0; }
nb_fb nb_fb_win(int len) { return (nb_fb)(nb_pow3(len) - 1); }

int nb_parse_syms(const char *s, uint8_t *syms, int max_len) {
    int n = 0;
    const unsigned char *p = (const unsigned char *)s;
    while (*p) {
        int sym;
        if (p[0] == 0xC3 && p[1] == 0x97) { sym = NB_SYM_TIMES; p += 2; }
        else if (p[0] == 0xC3 && p[1] == 0xB7) { sym = NB_SYM_DIVIDE; p += 2; }
        else if (p[0] == 0xE2 && p[1] == 0x88 && p[2] == 0x92) { sym = NB_SYM_MINUS; p += 3; }
        else if (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') { p++; continue; }
        else {
            sym = nb_sym_from_char((char)*p);
            p++;
        }
        if (sym < 0 || n >= max_len) return -1;
        syms[n++] = (uint8_t)sym;
    }
    return n;
}

void nb_format_syms(const uint8_t *syms, int len, char *out) {
    for (int i = 0; i < len; i++) out[i] = nb_char_from_sym(syms[i]);
    out[len] = 0;
}

nb_eq nb_pack(const uint8_t *syms, int len) {
    nb_eq e = 0;
    for (int i = 0; i < NB_MAX_LEN; i++) e = (e << 4) | (i < len ? (nb_eq)(syms[i] & 15) : 15u);
    return e;
}

void nb_unpack(nb_eq e, int len, uint8_t *syms) {
    for (int i = 0; i < len; i++) syms[i] = (uint8_t)((e >> (4 * (NB_MAX_LEN - 1 - i))) & 15u);
}

nb_fb nb_feedback(const uint8_t *guess, const uint8_t *answer, int len) { return nb_fb_calc(guess, answer, len); }

void nb_fb_decode(nb_fb fb, int len, uint8_t *colors) {
    unsigned v = fb;
    for (int i = 0; i < len; i++) {
        colors[i] = (uint8_t)(v % 3);
        v /= 3;
    }
}

nb_fb nb_fb_encode(const uint8_t *colors, int len) {
    int code = 0;
    for (int i = 0; i < len; i++) code += (colors[i] % 3) * nb_pow3_tab[i];
    return (nb_fb)code;
}

int nb_fb_parse(const char *s, int len, nb_fb *out) {
    if (!s || !out) return NB_E_ARG;
    if (len < NB_MIN_LEN || len > NB_MAX_LEN) return NB_E_LENGTH;
    uint8_t col[NB_MAX_LEN];
    int n = 0;
    for (; *s; s++) {
        int c;
        switch (*s) {
        case 'g': case 'G': case '2': c = NB_GREEN; break;
        case 'p': case 'P': case 'y': case 'Y': case '1': c = NB_PURPLE; break;
        case 'b': case 'B': case 'x': case 'X': case '0': case '.': c = NB_BLACK; break;
        case ' ': continue;
        default: return NB_E_CHAR;
        }
        if (n >= len) return NB_E_LENGTH;
        col[n++] = (uint8_t)c;
    }
    if (n != len) return NB_E_LENGTH;
    *out = nb_fb_encode(col, len);
    return NB_OK;
}

void nb_fb_format(nb_fb fb, int len, char *out) {
    uint8_t col[NB_MAX_LEN];
    nb_fb_decode(fb, len, col);
    for (int i = 0; i < len; i++) out[i] = col[i] == NB_GREEN ? 'g' : col[i] == NB_PURPLE ? 'p' : 'b';
    out[len] = 0;
}

const char *nb_strerror(int code) {
    static const char *const msg[NB_E_COUNT] = {
        "成功",
        "长度不对",
        "含有不允许的字符",
        "缺少等号",
        "只能有一个等号",
        "运算符位置不合法（不能在开头、结尾或相邻）",
        "等号左侧至少要有一个运算符",
        "数字不能有前导零",
        "左侧不能出现单独的 0",
        "等号右侧必须是非负整数",
        "除数不能为 0",
        "等式不成立",
        "不在题库中",
        "本局已经结束",
        "文件读写失败",
        "文件格式不对，或与当前题库不匹配",
        "参数错误",
        "计算已停止",
    };
    return (code >= 0 && code < NB_E_COUNT) ? msg[code] : "未知错误";
}

static const char *const STRAT_NAME[NB_STRAT_COUNT] = {"random",  "freq",      "entropy", "entropy-hard", "expected",
                                                        "lookahead", "minimax", "value",   "policy"};
static const char *const STRAT_TITLE[NB_STRAT_COUNT] = {
    "E1 随机一致候选", "E2 位置频率",   "E3 最大熵",      "E3' 最大熵·仅候选", "E4 期望步数",
    "E5 两步前瞻",     "E8 最大桶最小", "ML-2 价值网络", "ML-3 策略网络"};

const char *nb_strategy_name(nb_strategy s) { return (s >= 0 && s < NB_STRAT_COUNT) ? STRAT_NAME[s] : "?"; }
const char *nb_strategy_title(nb_strategy s) { return (s >= 0 && s < NB_STRAT_COUNT) ? STRAT_TITLE[s] : "?"; }
int nb_strategy_from_name(const char *name) {
    for (int i = 0; i < NB_STRAT_COUNT; i++)
        if (strcmp(name, STRAT_NAME[i]) == 0) return i;
    return -1;
}

const char *nb_version(void) { return "1.0.0"; }

/* ---------------------------------------------------------------- 杂项 */

void *nb_xmalloc(size_t n) {
    void *p = malloc(n ? n : 1);
    if (!p) {
        fprintf(stderr, "libnerdle: 内存不足（%zu 字节）\n", n);
        abort();
    }
    return p;
}

void *nb_xcalloc(size_t n, size_t sz) {
    void *p = calloc(n ? n : 1, sz ? sz : 1);
    if (!p) {
        fprintf(stderr, "libnerdle: 内存不足（%zu×%zu 字节）\n", n, sz);
        abort();
    }
    return p;
}

void *nb_xrealloc(void *p, size_t n) {
    void *q = realloc(p, n ? n : 1);
    if (!q) {
        fprintf(stderr, "libnerdle: 内存不足（%zu 字节）\n", n);
        abort();
    }
    return q;
}

uint64_t nb_fnv1a(const void *data, size_t n, uint64_t h) {
    const unsigned char *p = (const unsigned char *)data;
    for (size_t i = 0; i < n; i++) {
        h ^= p[i];
        h *= 1099511628211ULL;
    }
    return h;
}

int64_t nb_gcd64(int64_t a, int64_t b) {
    if (a < 0) a = -a;
    if (b < 0) b = -b;
    while (b) {
        int64_t t = a % b;
        a = b;
        b = t;
    }
    return a;
}

double nb_now_ms(void) {
#ifdef _WIN32
    LARGE_INTEGER f, c;
    QueryPerformanceFrequency(&f);
    QueryPerformanceCounter(&c);
    return (double)c.QuadPart * 1000.0 / (double)f.QuadPart;
#else
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec * 1000.0 + (double)ts.tv_nsec / 1e6;
#endif
}

uint64_t nb_splitmix64(uint64_t *state) {
    uint64_t z = (*state += 0x9E3779B97F4A7C15ULL);
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
    return z ^ (z >> 31);
}

uint32_t nb_rand_below(uint64_t *state, uint32_t n) {
    if (n <= 1) return 0;
    /* Lemire 无偏映射 */
    uint64_t x = nb_splitmix64(state) >> 32;
    uint64_t m = x * (uint64_t)n;
    uint32_t l = (uint32_t)m;
    if (l < n) {
        uint32_t t = (uint32_t)(-n) % n;
        while (l < t) {
            x = nb_splitmix64(state) >> 32;
            m = x * (uint64_t)n;
            l = (uint32_t)m;
        }
    }
    return (uint32_t)(m >> 32);
}
