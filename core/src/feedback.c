/* 候选分桶、猜测统计与过滤。 */
#include "nb_internal.h"

uint32_t nb_partition(const nb_dict *d, uint32_t guess, const uint32_t *cands, uint32_t n, int commutative,
                      uint32_t *hist) {
    int len = d->len;
    const uint8_t *g = nb_dsyms(d, guess);
    nb_fb win = nb_fb_win(len);
    uint32_t gc = commutative ? d->cls[guess] : NB_NONE;
    memset(hist, 0, (size_t)nb_pow3(len) * sizeof(uint32_t));
    uint32_t buckets = 0;
    for (uint32_t k = 0; k < n; k++) {
        uint32_t a = cands[k];
        nb_fb c = (gc != NB_NONE && d->cls[a] == gc) ? win : nb_fb_calc(g, nb_dsyms(d, a), len);
        if (hist[c]++ == 0) buckets++;
    }
    return buckets;
}

nb_guess_stats nb_guess_eval(const nb_dict *d, uint32_t guess, const uint32_t *cands, uint32_t n, int commutative) {
    nb_guess_stats st;
    memset(&st, 0, sizeof(st));
    if (n == 0) return st;
    uint32_t *hist = (uint32_t *)nb_xmalloc((size_t)nb_pow3(d->len) * sizeof(uint32_t));
    st.buckets = nb_partition(d, guess, cands, n, commutative, hist);
    nb_fb win = nb_fb_win(d->len);
    uint32_t *classes = NULL;
    if (commutative) {
        classes = (uint32_t *)nb_xcalloc((size_t)nb_pow3(d->len), sizeof(uint32_t));
        uint32_t gc = d->cls[guess];
        for (uint32_t k = 0; k < n; k++) {
            uint32_t a = cands[k], cls = d->cls[a];
            nb_fb code = cls == gc ? win : nb_fb_calc(nb_dsyms(d, guess), nb_dsyms(d, a), d->len);
            if (!classes[code]) classes[code] = cls + 1;
            else if (classes[code] != cls + 1) classes[code] = NB_NONE;
        }
    }
    nb_curve curve;
    nb_curve_default(&curve);
    double H = 0, rest = 0, eg = 0;
    for (int c = 0; c < nb_pow3(d->len); c++) {
        uint32_t h = hist[c];
        if (!h) continue;
        double p = (double)h / n;
        H -= p * log2(p);
        if (h > st.max_bucket) st.max_bucket = h;
        if ((nb_fb)c == win) st.p_win = p;
        else {
            rest += p * h;
            eg += p * (classes && classes[c] != NB_NONE ? 1.0 : nb_curve_eval(&curve, h));
        }
    }
    st.entropy = H;
    st.expected_rest = rest;
    st.expected_guesses = 1 + eg;
    free(classes);
    free(hist);
    return st;
}

uint32_t nb_filter(const nb_dict *d, const uint8_t *guess, nb_fb fb, uint32_t *cands, uint32_t n, int commutative) {
    int len = d->len;
    nb_fb win = nb_fb_win(len);
    uint32_t gc = commutative ? nb_class_of_syms(d, guess) : NB_NONE;
    uint32_t m = 0;
    for (uint32_t k = 0; k < n; k++) {
        uint32_t a = cands[k];
        int same_class = gc != NB_NONE && d->cls[a] == gc;
        int keep;
        if (fb == win) keep = same_class || nb_fb_calc(guess, nb_dsyms(d, a), len) == win;
        else keep = !same_class && nb_fb_calc(guess, nb_dsyms(d, a), len) == fb;
        if (keep) cands[m++] = a;
    }
    return m;
}
