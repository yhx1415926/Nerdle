/* 规则校验（精确有理数求值）与交换律规范式。 */
#include "nb_internal.h"

static void q_norm(int64_t *n, int64_t *d) {
    int64_t g = nb_gcd64(*n, *d);
    if (g > 1) {
        *n /= g;
        *d /= g;
    }
    if (*d < 0) {
        *n = -*n;
        *d = -*d;
    }
}

int nb_check(const uint8_t *s, int len, unsigned rules, int64_t *value_num, int64_t *value_den) {
    if (len < NB_MIN_LEN || len > NB_MAX_LEN) return NB_E_LENGTH;
    int eq = -1, neq = 0;
    for (int i = 0; i < len; i++) {
        if (s[i] >= NB_SYMBOLS) return NB_E_CHAR;
        if (s[i] == NB_SYM_EQUALS) {
            neq++;
            eq = i;
        }
    }
    if (neq == 0) return NB_E_NO_EQUALS;
    if (neq > 1) return NB_E_MULTI_EQUALS;
    if (eq == len - 1) return NB_E_RHS;
    for (int i = eq + 1; i < len; i++)
        if (s[i] > 9) return NB_E_RHS;
    if (len - 1 - eq > 1 && s[eq + 1] == 0) return NB_E_LEADING_ZERO;
    if (eq == 0 || s[0] > 9 || s[eq - 1] > 9) return NB_E_SYNTAX;
    int ops = 0;
    for (int i = 0; i < eq; i++) {
        if (s[i] > 9) {
            ops++;
            if (i > 0 && s[i - 1] > 9) return NB_E_SYNTAX;
        }
    }
    if (ops == 0) return NB_E_NO_OPERATOR;

    int64_t sn = 0, sd = 1, tn = 0, td = 1;
    int sign = NB_SYM_PLUS, mulop = -1;
    int i = 0;
    while (i < eq) {
        int st = i;
        int64_t v = 0;
        while (i < eq && s[i] <= 9) v = v * 10 + s[i++];
        int dl = i - st;
        if (dl > 1 && s[st] == 0) return NB_E_LEADING_ZERO;
        if (dl == 1 && s[st] == 0 && !(rules & NB_RULE_ALLOW_LONE_ZERO)) return NB_E_LONE_ZERO;
        if (mulop < 0) {
            tn = v;
            td = 1;
        } else if (mulop == NB_SYM_TIMES) {
            tn *= v;
            q_norm(&tn, &td);
        } else {
            if (v == 0) return NB_E_DIV_ZERO;
            td *= v;
            q_norm(&tn, &td);
        }
        if (i < eq) {
            int op = s[i++];
            if (op == NB_SYM_PLUS || op == NB_SYM_MINUS) {
                sn = sn * td + (sign == NB_SYM_MINUS ? -tn : tn) * sd;
                sd = sd * td;
                q_norm(&sn, &sd);
                sign = op;
                mulop = -1;
            } else {
                mulop = op;
            }
        }
    }
    sn = sn * td + (sign == NB_SYM_MINUS ? -tn : tn) * sd;
    sd = sd * td;
    q_norm(&sn, &sd);
    if (value_num) *value_num = sn;
    if (value_den) *value_den = sd;

    int64_t r = 0;
    for (int k = eq + 1; k < len; k++) r = r * 10 + s[k];
    if (sd != 1 || sn != r) return NB_E_NOT_EQUAL;
    return NB_OK;
}

int nb_check_str(const char *s, int len, unsigned rules) {
    uint8_t syms[NB_MAX_LEN];
    int n = nb_parse_syms(s, syms, NB_MAX_LEN);
    if (n < 0) return NB_E_CHAR;
    if (n != len) return NB_E_LENGTH;
    return nb_check(syms, len, rules, NULL, NULL);
}

/* ---------------------------------------------------------------- 交换律规范式 */

typedef struct {
    int start, len;
} numref;

typedef struct {
    int neg;
    uint8_t str[NB_MAX_LEN];
    int slen;
} term_t;

static int cmp_num_with(const uint8_t *src, const numref *a, const numref *b) {
    if (a->len != b->len) return a->len < b->len ? -1 : 1;
    return memcmp(src + a->start, src + b->start, (size_t)a->len);
}

static void sort_nums(const uint8_t *src, numref *v, int n) {
    for (int i = 1; i < n; i++) { /* 插入排序：n 很小 */
        numref x = v[i];
        int j = i - 1;
        while (j >= 0 && cmp_num_with(src, &v[j], &x) > 0) {
            v[j + 1] = v[j];
            j--;
        }
        v[j + 1] = x;
    }
}

static int cmp_term(const term_t *a, const term_t *b) {
    int m = a->slen < b->slen ? a->slen : b->slen;
    int c = memcmp(a->str, b->str, (size_t)m);
    if (c) return c;
    return a->slen - b->slen;
}

static void sort_terms(term_t *v, int n) {
    for (int i = 1; i < n; i++) {
        term_t x = v[i];
        int j = i - 1;
        while (j >= 0 && cmp_term(&v[j], &x) > 0) {
            v[j + 1] = v[j];
            j--;
        }
        v[j + 1] = x;
    }
}

int nb_canonical(const uint8_t *s, int len, uint8_t *out) {
    int eq = -1;
    for (int i = 0; i < len; i++)
        if (s[i] == NB_SYM_EQUALS) eq = i;
    if (eq <= 0) return NB_E_NO_EQUALS;

    term_t pos[NB_MAX_LEN], neg[NB_MAX_LEN];
    int npos = 0, nneg = 0;
    int i = 0, sign = NB_SYM_PLUS;
    while (i < eq) {
        numref num[NB_MAX_LEN], den[NB_MAX_LEN];
        int nn = 0, nd = 0, isden = 0;
        for (;;) {
            numref r;
            r.start = i;
            while (i < eq && s[i] <= 9) i++;
            r.len = i - r.start;
            if (r.len == 0) return NB_E_SYNTAX;
            if (isden) den[nd++] = r;
            else num[nn++] = r;
            if (i >= eq) break;
            int op = s[i];
            if (op == NB_SYM_TIMES || op == NB_SYM_DIVIDE) {
                isden = op == NB_SYM_DIVIDE;
                i++;
                continue;
            }
            break; /* + 或 −：当前项结束 */
        }
        sort_nums(s, num, nn);
        sort_nums(s, den, nd);
        term_t t;
        t.neg = sign == NB_SYM_MINUS;
        t.slen = 0;
        for (int k = 0; k < nn; k++) {
            if (k) t.str[t.slen++] = NB_SYM_TIMES;
            memcpy(t.str + t.slen, s + num[k].start, (size_t)num[k].len);
            t.slen += num[k].len;
        }
        for (int k = 0; k < nd; k++) {
            t.str[t.slen++] = NB_SYM_DIVIDE;
            memcpy(t.str + t.slen, s + den[k].start, (size_t)den[k].len);
            t.slen += den[k].len;
        }
        if (t.neg) neg[nneg++] = t;
        else pos[npos++] = t;
        if (i < eq) {
            sign = s[i];
            i++;
        }
    }
    if (npos == 0) return NB_E_SYNTAX;
    sort_terms(pos, npos);
    sort_terms(neg, nneg);
    int o = 0;
    for (int k = 0; k < npos; k++) {
        if (k) out[o++] = NB_SYM_PLUS;
        memcpy(out + o, pos[k].str, (size_t)pos[k].slen);
        o += pos[k].slen;
    }
    for (int k = 0; k < nneg; k++) {
        out[o++] = NB_SYM_MINUS;
        memcpy(out + o, neg[k].str, (size_t)neg[k].slen);
        o += neg[k].slen;
    }
    if (o != eq) return NB_E_SYNTAX;
    memcpy(out + eq, s + eq, (size_t)(len - eq));
    return NB_OK;
}

int nb_equivalent(const uint8_t *a, const uint8_t *b, int len) {
    if (memcmp(a, b, (size_t)len) == 0) return 1;
    uint8_t ca[NB_MAX_LEN], cb[NB_MAX_LEN];
    if (nb_canonical(a, len, ca) != NB_OK || nb_canonical(b, len, cb) != NB_OK) return 0;
    return memcmp(ca, cb, (size_t)len) == 0;
}

/* ---------------------------------------------------------------- 结构难度 */

int nb_difficulty(const uint8_t *s, int len) {
    int ops = 0, mul = 0, div = 0, add = 0, distinct = 0;
    int seen[NB_SYMBOLS] = {0};
    for (int i = 0; i < len; i++) {
        if (!seen[s[i]]++) distinct++;
        if (s[i] == NB_SYM_PLUS || s[i] == NB_SYM_MINUS) { ops++; add = 1; }
        if (s[i] == NB_SYM_TIMES) { ops++; mul = 1; }
        if (s[i] == NB_SYM_DIVIDE) { ops++; div = 1; }
    }
    /* 运算符越多、含除法、先乘除后加减混合、重复字符多（不同字符少）都更难。 */
    int score = 2 * ops + 2 * div + mul + ((mul || div) && add ? 2 : 0) + (distinct <= len - 3 ? 2 : 0);
    if (score <= 4) return NB_DIFF_EASY;
    if (score <= 7) return NB_DIFF_NORMAL;
    return NB_DIFF_HARD;
}
