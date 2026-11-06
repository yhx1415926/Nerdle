/* 开局库（E7）：第 1 手 + 第 1 手每个反馈桶对应的第 2 手，另附一组优质探测猜测。
 *
 * 文件（小端）："NBBOOK01" | u32 len | u32 rules | u64 题库指纹 | u64 第 1 手(packed)
 *   | u32 探测数 | u64 探测[...] | u32 条目数 | 条目 {u32 反馈, u64 第 2 手(packed)}（按反馈升序）
 */
#include "nb_internal.h"

typedef struct {
    uint32_t fb;
    uint32_t guess;
} book_entry;

struct nb_book {
    const nb_dict *d;
    uint32_t root;
    uint32_t *probes, nprobes;
    book_entry *e;
    uint32_t ne;
};

/* solver.c 的内部接口 */
void nb_solver_set_root(nb_solver *s, uint32_t root);
void nb_solver_load_state(nb_solver *s, const uint32_t *gid, const nb_fb *fb, int rows, const uint32_t *cands,
                          uint32_t n);

uint32_t nb_book_probes(const nb_book *b, const uint32_t **probes) {
    *probes = b->probes;
    return b->nprobes;
}

uint32_t nb_book_first(const nb_book *b) { return b->root; }

void nb_book_free(nb_book *b) {
    if (!b) return;
    free(b->probes);
    free(b->e);
    free(b);
}

int nb_book_lookup(const nb_book *b, const uint32_t *guesses, const nb_fb *fbs, int rows, uint32_t *guess) {
    if (rows == 0) {
        *guess = b->root;
        return 1;
    }
    if (rows != 1 || guesses[0] != b->root) return 0;
    uint32_t lo = 0, hi = b->ne, key = fbs[0];
    while (lo < hi) {
        uint32_t mid = (lo + hi) / 2;
        if (b->e[mid].fb < key) lo = mid + 1;
        else hi = mid;
    }
    if (lo < b->ne && b->e[lo].fb == key) {
        *guess = b->e[lo].guess;
        return 1;
    }
    return 0;
}

static int wr(FILE *f, const void *p, size_t n) { return fwrite(p, 1, n, f) == n; }
static int rdf(FILE *f, void *p, size_t n) { return fread(p, 1, n, f) == n; }

int nb_book_save(const nb_book *b, const char *path) {
    FILE *f = fopen(path, "wb");
    if (!f) return NB_E_IO;
    const nb_dict *d = b->d;
    uint32_t len = (uint32_t)d->len, rules = d->rules;
    uint64_t h = d->hash, root = d->packed[b->root];
    int ok = wr(f, "NBBOOK01", 8) && wr(f, &len, 4) && wr(f, &rules, 4) && wr(f, &h, 8) && wr(f, &root, 8) &&
             wr(f, &b->nprobes, 4);
    for (uint32_t i = 0; ok && i < b->nprobes; i++) ok = wr(f, &d->packed[b->probes[i]], 8);
    ok = ok && wr(f, &b->ne, 4);
    for (uint32_t i = 0; ok && i < b->ne; i++) ok = wr(f, &b->e[i].fb, 4) && wr(f, &d->packed[b->e[i].guess], 8);
    if (fclose(f) != 0) ok = 0;
    return ok ? NB_OK : NB_E_IO;
}

static int64_t find_packed(const nb_dict *d, nb_eq key) {
    uint32_t lo = 0, hi = d->n;
    while (lo < hi) {
        uint32_t mid = lo + (hi - lo) / 2;
        if (d->packed[mid] < key) lo = mid + 1;
        else hi = mid;
    }
    return (lo < d->n && d->packed[lo] == key) ? (int64_t)lo : -1;
}

nb_book *nb_book_load(const char *path, const nb_dict *d) {
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    char magic[8];
    uint32_t len, rules, np, ne;
    uint64_t h, root;
    nb_book *b = NULL;
    if (!rdf(f, magic, 8) || memcmp(magic, "NBBOOK01", 8) != 0) goto fail;
    if (!rdf(f, &len, 4) || !rdf(f, &rules, 4) || !rdf(f, &h, 8) || !rdf(f, &root, 8)) goto fail;
    if ((int)len != d->len || rules != d->rules || h != d->hash) goto fail;
    b = (nb_book *)nb_xcalloc(1, sizeof(nb_book));
    b->d = d;
    int64_t r = find_packed(d, root);
    if (r < 0) goto fail;
    b->root = (uint32_t)r;
    if (!rdf(f, &np, 4) || np > d->n) goto fail;
    b->probes = (uint32_t *)nb_xmalloc((size_t)(np ? np : 1) * sizeof(uint32_t));
    for (uint32_t i = 0; i < np; i++) {
        uint64_t p;
        if (!rdf(f, &p, 8)) goto fail;
        int64_t k = find_packed(d, p);
        if (k < 0) goto fail;
        b->probes[b->nprobes++] = (uint32_t)k;
    }
    if (!rdf(f, &ne, 4) || ne > (uint32_t)NB_MAX_PATTERNS) goto fail;
    b->e = (book_entry *)nb_xmalloc((size_t)(ne ? ne : 1) * sizeof(book_entry));
    for (uint32_t i = 0; i < ne; i++) {
        uint64_t p;
        if (!rdf(f, &b->e[i].fb, 4) || !rdf(f, &p, 8)) goto fail;
        int64_t k = find_packed(d, p);
        if (k < 0) goto fail;
        b->e[i].guess = (uint32_t)k;
        b->ne++;
    }
    fclose(f);
    return b;
fail:
    fclose(f);
    nb_book_free(b);
    return NULL;
}

/* ---------------------------------------------------------------- 构建 */

typedef struct {
    const nb_dict *d;
    const nb_solver_opts *o;
    nb_strategy strat;
    nb_solver **solvers;
    uint32_t root;
    const uint32_t *list, *start;
    const nb_fb *code;
    book_entry *out;
    nb_progress_fn progress;
    void *pctx;
    uint32_t total;
    volatile uint32_t done;
} second_ctx;

static void second_range(void *ctx, uint32_t b, uint32_t e, int tid) {
    second_ctx *c = (second_ctx *)ctx;
    nb_solver *s = c->solvers[tid];
    for (uint32_t q = b; q < e; q++) {
        nb_fb fb = c->code[q];
        nb_solver_load_state(s, &c->root, &fb, 1, c->list + c->start[q], c->start[q + 1] - c->start[q]);
        c->out[q].fb = fb;
        c->out[q].guess = nb_solver_choose(s);
    }
    uint32_t done = nb_atomic_add(&c->done, e - b);
    if (tid == 0 && c->progress) c->progress(c->pctx, done, c->total);
}

static int cmp_entry(const void *a, const void *b) {
    const book_entry *x = (const book_entry *)a, *y = (const book_entry *)b;
    return x->fb < y->fb ? -1 : x->fb > y->fb;
}

nb_book *nb_book_build(const nb_dict *d, nb_strategy strat, const nb_solver_opts *o, uint32_t root_guesses,
                       uint32_t probes, nb_progress_fn progress, void *pctx) {
    int threads = nb_resolve_threads(o->threads);
    nb_book *b = (nb_book *)nb_xcalloc(1, sizeof(nb_book));
    b->d = d;
    if (probes == 0) probes = 1;

    /* 1. 在 root_guesses 个猜测（不足则全部）中按抽样 E4 排名，前 probes 个用全部答案精确重算：
     *    第 1 名作为 E4 的第 1 手，前 probes 名作为探测池。 */
    nb_solver_opts ro = *o;
    ro.pool_size = root_guesses && root_guesses < d->n ? root_guesses : 0;
    ro.refine_top = probes;
    ro.book = NULL;
    nb_solver *rs = nb_solver_new(d, NB_STRAT_EXPECTED, &ro);
    if (!rs) { /* 例如传入了输入维度不对的模型 */
        nb_book_free(b);
        return NULL;
    }
    nb_suggestion *top = (nb_suggestion *)nb_xmalloc((size_t)probes * sizeof(nb_suggestion));
    int got = nb_solver_suggest(rs, top, (int)probes);
    nb_solver_free(rs);
    if (got <= 0) {
        free(top);
        nb_book_free(b);
        return NULL;
    }
    b->root = top[0].guess;
    b->probes = (uint32_t *)nb_xmalloc((size_t)got * sizeof(uint32_t));
    for (int i = 0; i < got; i++) b->probes[b->nprobes++] = top[i].guess;
    free(top);
    if (strat != NB_STRAT_EXPECTED) {
        nb_solver_opts ao = ro;
        ao.book = b; /* 用刚得到的探测池；此时条目为空 */
        /* 只借探测池，不走库里的第 1 手：否则 choose 在第 0 行直接返回 E4 的 root，
         * 其它策略的开局库就永远沿用 E4 的第 1 手。 */
        ao.book_moves = 0;
        ao.pool_size = o->pool_size ? b->nprobes : 0;
        nb_solver *alt = nb_solver_new(d, strat, &ao);
        if (!alt) {
            nb_book_free(b);
            return NULL;
        }
        b->root = nb_solver_choose(alt);
        nb_solver_free(alt);
    }

    /* 2. 第 2 手：第 1 手的每个反馈桶各求一次 */
    uint32_t P = (uint32_t)nb_pow3(d->len);
    uint32_t *cnt = (uint32_t *)nb_xcalloc(P, sizeof(uint32_t));
    nb_fb *codes = (nb_fb *)nb_xmalloc((size_t)d->n * sizeof(nb_fb));
    nb_fb win = nb_fb_win(d->len);
    uint32_t rc = o->commutative ? d->cls[b->root] : NB_NONE;
    const uint8_t *rsy = nb_dsyms(d, b->root);
    for (uint32_t i = 0; i < d->n; i++) {
        codes[i] = (rc != NB_NONE && d->cls[i] == rc) ? win : nb_fb_calc(rsy, nb_dsyms(d, i), d->len);
        cnt[codes[i]]++;
    }
    uint32_t nbk = 0;
    for (uint32_t c = 0; c < P; c++)
        if (cnt[c] && c != win) nbk++;
    uint32_t *start = (uint32_t *)nb_xmalloc(((size_t)nbk + 1) * sizeof(uint32_t));
    nb_fb *bcode = (nb_fb *)nb_xmalloc((size_t)(nbk ? nbk : 1) * sizeof(nb_fb));
    uint32_t *pos = (uint32_t *)nb_xcalloc(P, sizeof(uint32_t));
    uint32_t off = 0, q = 0;
    for (uint32_t c = 0; c < P; c++) {
        if (!cnt[c] || c == win) continue;
        bcode[q] = (nb_fb)c;
        start[q++] = off;
        pos[c] = off;
        off += cnt[c];
    }
    start[nbk] = off;
    uint32_t *list = (uint32_t *)nb_xmalloc((size_t)(off ? off : 1) * sizeof(uint32_t));
    for (uint32_t i = 0; i < d->n; i++)
        if (codes[i] != win) list[pos[codes[i]]++] = i;

    /* 每线程一个单线程求解器；带着本开局库以取得探测池（条目为空，第 2 手查表必然落空，正常计算） */
    nb_solver_opts so = *o;
    so.threads = 1;
    so.book = b;
    so.pool_size = o->pool_size ? b->nprobes : 0;
    second_ctx sc;
    memset(&sc, 0, sizeof(sc));
    sc.d = d;
    sc.o = &so;
    sc.strat = strat;
    sc.root = b->root;
    sc.list = list;
    sc.start = start;
    sc.code = bcode;
    sc.total = nbk;
    sc.progress = progress;
    sc.pctx = pctx;
    sc.solvers = (nb_solver **)nb_xmalloc((size_t)threads * sizeof(nb_solver *));
    for (int t = 0; t < threads; t++) sc.solvers[t] = nb_solver_new(d, strat, &so);
    sc.out = (book_entry *)nb_xmalloc((size_t)(nbk ? nbk : 1) * sizeof(book_entry));
    nb_parallel_for(threads, nbk, 1, second_range, &sc);
    for (int t = 0; t < threads; t++) nb_solver_free(sc.solvers[t]);
    free(sc.solvers);
    qsort(sc.out, nbk, sizeof(book_entry), cmp_entry);
    b->e = sc.out;
    b->ne = nbk;

    free(cnt);
    free(codes);
    free(start);
    free(bcode);
    free(pos);
    free(list);
    return b;
}
