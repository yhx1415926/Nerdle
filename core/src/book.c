/* 开局库（E7）：第 1 手 + 第 1 手每个反馈桶对应的第 2 手，另附一组优质探测猜测。
 *
 * 文件（小端）："NBBOOK01" | u32 len | u32 rules | u64 题库指纹 | u64 第 1 手(packed)
 *   | u32 探测数 | u64 探测[...] | u32 条目数 | 条目 {u32 反馈, u64 第 2 手(packed)}（按反馈升序）
 */
#include "nb_internal.h"

#include <stdarg.h>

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

/* ================================================================ 全量开局库
 *
 * 第 1 步：全部猜测 × 全部答案，精确 E4，取前 keep 名（第 1 名为第 1 手，前 probes 名为探测池）。
 * 第 2 步：第 1 手的每个反馈桶，在全部猜测上精确 E4 选第 2 手；候选不超过 endgame 的桶先用全量 E4
 *         取前 512 个作探测，再做残局精确解。
 * 联合：对第 1 步前 joint_k 名各做一遍第 2 步，J = 1 + Σ_{非胜利桶} p_b·V₂(b)，按 J 选第 1 手。
 *
 * 断点续跑：state_dir 下每完成一块（第 1 步 16384 个猜测 / 第 2 步一波桶）写一个文件，先写 .tmp
 * 再改名；重跑时读回已完成部分。文件头带参数指纹，不一致时拒绝续跑。浮点按位以十六进制保存。
 */

#define EX_BLOCK 16384u
#define EX_ENDGAME_PROBES 512u

static uint64_t dbits(double v) {
    uint64_t u;
    memcpy(&u, &v, sizeof u);
    return u;
}
static double bitsd(uint64_t u) {
    double v;
    memcpy(&v, &u, sizeof v);
    return v;
}

static void ex_log(const nb_exhaustive_opts *x, const char *fmt, ...) {
    if (!x || !x->log) return;
    char buf[512];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    x->log(x->log_ctx, buf);
}

static void ex_path(char *out, size_t n, const char *dir, const char *name) {
    size_t l = strlen(dir);
    int sep = l && (dir[l - 1] == '/' || dir[l - 1] == '\\');
    snprintf(out, n, "%s%s%s", dir, sep ? "" : "/", name);
}

static int ex_commit(FILE *f, const char *tmp, const char *path) {
    int ok = fflush(f) == 0 && !ferror(f);
    if (fclose(f) != 0) ok = 0;
    if (ok) {
        remove(path);
        ok = rename(tmp, path) == 0;
    }
    if (!ok) remove(tmp);
    return ok ? NB_OK : NB_E_IO;
}

/* ---------------------------------------------------------------- 第 1 步 */

static int s1_write(const char *path, uint64_t fp, uint32_t keep, const nb_suggestion *a, uint32_t n) {
    char tmp[1200];
    snprintf(tmp, sizeof tmp, "%s.tmp", path);
    FILE *f = fopen(tmp, "w");
    if (!f) return NB_E_IO;
    fprintf(f, "NBEX1 %016llx %u %u %u\n", (unsigned long long)fp, EX_BLOCK, keep, n);
    for (uint32_t i = 0; i < n; i++) {
        const nb_suggestion *s = &a[i];
        fprintf(f, "%u %016llx %016llx %016llx %016llx %016llx %u %u %d\n", s->guess, (unsigned long long)dbits(s->score),
                (unsigned long long)dbits(s->stats.entropy), (unsigned long long)dbits(s->stats.p_win),
                (unsigned long long)dbits(s->stats.expected_rest), (unsigned long long)dbits(s->stats.expected_guesses),
                s->stats.max_bucket, s->stats.buckets, s->is_candidate);
    }
    fprintf(f, "end %u\n", n);
    return ex_commit(f, tmp, path);
}

/* 返回读到的条数；文件不存在返回 -1；格式或指纹不符返回 -2。 */
static int64_t s1_read(const char *path, uint64_t fp, uint32_t keep, const nb_dict *d, nb_suggestion *a) {
    FILE *f = fopen(path, "r");
    if (!f) return -1;
    unsigned long long hfp;
    unsigned bs, k, n, e;
    int64_t r = -2;
    if (fscanf(f, "NBEX1 %llx %u %u %u", &hfp, &bs, &k, &n) != 4 || hfp != fp || bs != EX_BLOCK || k != keep ||
        n > keep)
        goto done;
    for (uint32_t i = 0; i < n; i++) {
        unsigned long long sc, en, pw, er, eg;
        unsigned g, mb, bk;
        int ic;
        if (fscanf(f, "%u %llx %llx %llx %llx %llx %u %u %d", &g, &sc, &en, &pw, &er, &eg, &mb, &bk, &ic) != 9 ||
            g >= d->n)
            goto done;
        nb_suggestion *s = &a[i];
        memset(s, 0, sizeof *s);
        s->guess = g;
        s->score = bitsd(sc);
        s->stats.entropy = bitsd(en);
        s->stats.p_win = bitsd(pw);
        s->stats.expected_rest = bitsd(er);
        s->stats.expected_guesses = bitsd(eg);
        s->stats.max_bucket = mb;
        s->stats.buckets = bk;
        s->is_candidate = ic;
    }
    if (fscanf(f, " end %u", &e) == 1 && e == n) r = n;
done:
    fclose(f);
    return r;
}

/* 第 1 步：返回前 keep 名（已排序）及个数。 */
static int step1(const nb_dict *d, const nb_solver_opts *o, const nb_exhaustive_opts *x, uint32_t keep,
                 nb_suggestion **top_out, uint32_t *ntop, nb_progress_fn progress, void *pctx, nb_cancel_fn cancel) {
    nb_solver_opts ro = *o;
    ro.pool_size = 0;
    ro.sample_size = 0;
    ro.book = NULL;
    ro.book_moves = 0;
    nb_solver *rs = nb_solver_new(d, NB_STRAT_EXPECTED, &ro);
    if (!rs) return NB_E_ARG;
    uint64_t fp = nb_solver_fingerprint(rs);
    uint32_t nblocks = (d->n + EX_BLOCK - 1) / EX_BLOCK;
    uint32_t per = keep < EX_BLOCK ? keep : EX_BLOCK;
    nb_suggestion *all = (nb_suggestion *)nb_xmalloc((size_t)nblocks * per * sizeof(nb_suggestion));
    nb_suggestion *buf = (nb_suggestion *)nb_xmalloc((size_t)EX_BLOCK * sizeof(nb_suggestion));
    uint32_t *ids = (uint32_t *)nb_xmalloc((size_t)EX_BLOCK * sizeof(uint32_t));
    uint32_t nall = 0, reused = 0, gdone = 0;
    int err = NB_OK;
    /* 块的顺序：分片时先算自己的块，再从各自不同的位置起补其余的块（别的分片可能已经写好，读回即可）。
     * 合并时按全序取前 keep 名，与顺序无关。 */
    uint32_t *border = (uint32_t *)nb_xmalloc((size_t)nblocks * sizeof(uint32_t)), no = 0;
    uint32_t ns = x->nshards > 1 ? x->nshards : 1, sh = x->shard % ns;
    for (uint32_t bi = 0; bi < nblocks; bi++)
        if (bi % ns == sh) border[no++] = bi;
    for (uint32_t j = 0; j < nblocks; j++) {
        uint32_t bi = (uint32_t)(((uint64_t)sh * nblocks / ns + j) % nblocks);
        if (bi % ns != sh) border[no++] = bi;
    }
    for (uint32_t oi = 0; oi < nblocks && err == NB_OK; oi++) {
        uint32_t bi = border[oi];
        uint32_t b0 = bi * EX_BLOCK, b1 = b0 + EX_BLOCK < d->n ? b0 + EX_BLOCK : d->n;
        char name[64], path[1200];
        path[0] = 0;
        if (x->state_dir) {
            snprintf(name, sizeof name, "s1_b%05u.txt", bi);
            ex_path(path, sizeof path, x->state_dir, name);
            int64_t got = s1_read(path, fp, keep, d, all + nall);
            if (got == -2) {
                ex_log(x, "状态文件 %s 与当前参数不符（题库、曲线、交换律或保留数不同），请换一个 --state 目录", path);
                err = NB_E_FORMAT;
                break;
            }
            if (got >= 0) {
                nall += (uint32_t)got;
                reused++;
                gdone += b1 - b0;
                if (progress) progress(pctx, gdone, d->n);
                continue;
            }
        }
        if (cancel && cancel(pctx)) {
            err = NB_E_CANCELLED;
            break;
        }
        for (uint32_t i = b0; i < b1; i++) ids[i - b0] = i;
        nb_solver_fast_e4(rs, ids, b1 - b0, buf);
        uint32_t k = nb_suggestion_top(buf, b1 - b0, per);
        memcpy(all + nall, buf, (size_t)k * sizeof(nb_suggestion));
        nall += k;
        if (path[0] && s1_write(path, fp, keep, buf, k) != NB_OK) {
            ex_log(x, "无法写入 %s", path);
            err = NB_E_IO;
        }
        gdone += b1 - b0;
        if (progress) progress(pctx, gdone, d->n);
    }
    free(border);
    if (reused) ex_log(x, "第 1 步：%u/%u 块从状态目录读回", reused, nblocks);
    free(ids);
    free(buf);
    if (err != NB_OK) {
        nb_solver_free(rs);
        free(all);
        return err;
    }
    *ntop = nb_suggestion_top(all, nall, keep);
    nb_suggestion *top = (nb_suggestion *)nb_xrealloc(all, (size_t)(*ntop ? *ntop : 1) * sizeof(nb_suggestion));
    /* 前 keep 名用通用路径补齐全部统计（熵、最大桶等），并核对期望步数与快速内核逐位相同 */
    {
        uint32_t k = *ntop;
        uint32_t *tid = (uint32_t *)nb_xmalloc((size_t)(k ? k : 1) * sizeof(uint32_t));
        nb_suggestion *full = (nb_suggestion *)nb_xmalloc((size_t)(k ? k : 1) * sizeof(nb_suggestion));
        for (uint32_t i = 0; i < k; i++) tid[i] = top[i].guess;
        nb_solver_score_e4(rs, tid, k, full);
        for (uint32_t i = 0; i < k; i++)
            if (full[i].stats.expected_guesses != top[i].stats.expected_guesses || full[i].score != top[i].score) {
                ex_log(x, "内部错误：快速内核与通用路径的 E4 不一致（猜测 %u）", tid[i]);
                err = NB_E_FORMAT;
                break;
            }
        memcpy(top, full, (size_t)k * sizeof(nb_suggestion));
        free(full);
        free(tid);
    }
    nb_solver_free(rs);
    if (err != NB_OK) {
        free(top);
        return err;
    }
    *top_out = top;
    return NB_OK;
}

/* ---------------------------------------------------------------- 第 2 步 */

typedef struct {
    uint32_t fb, guess;
    double value; /* 该桶的期望步数（含第 2 手） */
    uint32_t n;   /* 桶大小 */
    volatile uint32_t done; /* 写完 guess/value 后以 release 置 1 */
    uint8_t saved;          /* 已写入状态文件（只由保存者读写） */
} s2_rec;

typedef struct {
    const nb_dict *d;
    uint32_t root, endgame;
    int comm;
    const uint32_t *list, *start; /* 按桶分组的候选 */
    s2_rec *rec;                  /* 每个桶一条 */
    const uint32_t *order;        /* 本波要算的桶下标 */
    nb_solver **solvers;
    uint32_t *pool;               /* 每个角色 EX_ENDGAME_PROBES 个 */
    double *core_ms;              /* 每个角色累计用时 */
    nb_cancel_fn cancel;
    void *pctx;
    volatile int stop;
    /* 加速器模式：角色 0..threads-1 是 CPU 线程，从小桶一端取；角色 threads 带加速器，从大桶一端取。
     * 不分波（分波要等最慢的桶，GPU 会空等），由角色 0 定时保存与报告进度。 */
    nb_accel *acc;
    int threads;
    uint32_t wn;
    volatile uint32_t back;       /* CPU 已从末尾取走的个数 */
    volatile uint32_t *claimed;   /* 每个桶：被领取后变为 1 */
    int64_t *gsum;                /* 题库大小 */
    uint32_t nacc;                /* 交给加速器的桶数 */
    volatile uint32_t ndone;      /* 本次已算完的桶数 */
    /* 保存与进度 */
    const nb_exhaustive_opts *x;
    uint64_t fp, rootp;
    uint32_t nrec, seq, done0, total;
    int err;
    double last_save, last_prog;
    nb_progress_fn progress;
} s2_ctx;

/* 把已算完、尚未保存的桶写成一个新的状态文件 */
static void s2_save(s2_ctx *c) {
    const nb_exhaustive_opts *x = c->x;
    if (!x || !x->state_dir || c->err != NB_OK) return;
    uint32_t m = 0;
    for (uint32_t i = 0; i < c->nrec; i++) m += !c->rec[i].saved && nb_atomic_load_acq(&c->rec[i].done);
    if (!m) return;
    char name[96], path[1200], tmp[1300];
    snprintf(name, sizeof name, "s2_%016llx_w%05u.txt", (unsigned long long)c->rootp, c->seq++);
    ex_path(path, sizeof path, x->state_dir, name);
    snprintf(tmp, sizeof tmp, "%s.tmp", path);
    FILE *f = fopen(tmp, "w");
    int ok = f != NULL;
    if (f) {
        fprintf(f, "NBEX2 %016llx %016llx %u\n", (unsigned long long)c->fp, (unsigned long long)c->rootp, m);
        uint32_t w = 0;
        for (uint32_t i = 0; i < c->nrec && w < m; i++) {
            s2_rec *r = &c->rec[i];
            if (r->saved || !nb_atomic_load_acq(&r->done)) continue;
            fprintf(f, "%u %u %016llx %u\n", r->fb, r->guess, (unsigned long long)dbits(r->value), r->n);
            r->saved = 1;
            w++;
        }
        fprintf(f, "end %u\n", m);
        ok = ex_commit(f, tmp, path) == NB_OK;
    }
    if (!ok) {
        ex_log(x, "无法写入 %s", path);
        c->err = NB_E_IO;
        c->stop = 1;
    }
}

static void s2_item(s2_ctx *c, int role, uint32_t k) {
    nb_solver *s = c->solvers[role];
    uint32_t *pool = c->pool + (size_t)role * EX_ENDGAME_PROBES;
    double t0 = nb_now_ms();
    uint32_t q = c->order[k];
    s2_rec *r = &c->rec[q];
    nb_fb fb = r->fb;
    const uint32_t *ids = c->list + c->start[q];
    nb_solver_load_state(s, &c->root, &fb, 1, ids, r->n);
    /* 加速器算好全部猜测的 Σ，求解器的全量 E4 排序（第 2 手，或残局的前 512 名）直接取用 */
    int used = 0;
    if (role == c->threads && c->acc && r->n > 2 && r->n >= c->acc->min_n && r->n <= c->acc->max_n &&
        c->acc->sums(c->acc->ctx, ids, r->n, nb_solver_e4_gtab(s), c->comm, c->gsum) == 0) {
        nb_solver_set_sums(s, c->gsum);
        used = 1;
    }
    if (r->n > 2 && r->n <= c->endgame) {
        /* 残局：探测池换成本桶全量 E4 的前 512 名 */
        nb_solver_set_pool(s, NULL, 0);
        uint32_t m = nb_solver_top_e4(s, pool, EX_ENDGAME_PROBES);
        nb_solver_set_pool(s, pool, m);
        if (used && nb_solver_set_sums(s, NULL)) c->nacc++;
        used = 0;
    }
    r->guess = nb_solver_choose_value(s, &r->value);
    if (used && nb_solver_set_sums(s, NULL)) c->nacc++;
    nb_atomic_store_rel(&r->done, 1);
    nb_atomic_add(&c->ndone, 1);
    c->core_ms[role] += nb_now_ms() - t0;
}

static void s2_range(void *ctx, uint32_t b, uint32_t e, int tid) {
    s2_ctx *c = (s2_ctx *)ctx;
    for (uint32_t k = b; k < e; k++) {
        if (tid == 0 && c->cancel && c->cancel(c->pctx)) c->stop = 1;
        if (c->stop) return;
        s2_item(c, tid, k);
    }
}

/* 加速器模式：每个"项"是一个角色，跑到桶取完为止 */
static void s2_roles(void *ctx, uint32_t b, uint32_t e, int tid) {
    s2_ctx *c = (s2_ctx *)ctx;
    (void)tid;
    for (uint32_t role = b; role < e; role++) {
        int acc = (int)role == c->threads;
        uint32_t front = 0;
        for (;;) {
            if ((role == 0 || acc) && c->cancel && c->cancel(c->pctx)) c->stop = 1;
            if (c->stop) return;
            uint32_t k;
            if (acc) {
                while (front < c->wn && nb_atomic_add(&c->claimed[front], 0)) front++;
                if (front >= c->wn) break;
                k = front++;
            } else {
                uint32_t t = nb_atomic_add(&c->back, 1);
                if (t > c->wn) break;
                k = c->wn - t;
            }
            if (nb_atomic_add(&c->claimed[k], 1) != 1) {
                if (acc) continue;
                break; /* CPU 从末尾往前走，碰到已被领取的，说明两端已相遇 */
            }
            s2_item(c, (int)role, k);
            if (role == 0) {
                double now = nb_now_ms();
                if (now - c->last_save >= 60000) {
                    c->last_save = now;
                    s2_save(c);
                }
                if (c->progress && now - c->last_prog >= 1000) {
                    c->last_prog = now;
                    c->progress(c->pctx, c->done0 + nb_atomic_add(&c->ndone, 0), c->total);
                }
            }
        }
    }
}

static int cmp_u64(const void *a, const void *b) {
    uint64_t x = *(const uint64_t *)a, y = *(const uint64_t *)b;
    return x < y ? -1 : x > y;
}

static int s2_load(const char *path, uint64_t fp, uint64_t rootp, const nb_dict *d, s2_rec *rec, uint32_t nb,
                   const uint32_t *slot) {
    FILE *f = fopen(path, "r");
    if (!f) return -1;
    unsigned long long hfp, hr, v;
    unsigned n, e;
    int r = -2;
    if (fscanf(f, "NBEX2 %llx %llx %u", &hfp, &hr, &n) != 3 || hfp != fp || hr != rootp) goto done;
    for (uint32_t i = 0; i < n; i++) {
        unsigned fb, g, sz;
        if (fscanf(f, "%u %u %llx %u", &fb, &g, &v, &sz) != 4 || fb >= (unsigned)nb_pow3(d->len) || g >= d->n) goto done;
        uint32_t q = slot[fb];
        if (q >= nb || rec[q].n != sz) goto done;
        rec[q].guess = g;
        rec[q].value = bitsd(v);
        rec[q].done = 1;
    }
    if (fscanf(f, " end %u", &e) == 1 && e == n) r = 0;
done:
    fclose(f);
    return r;
}

/* 对第 1 手 root 的全部（或抽样的）桶求第 2 手。sample_stride > 0 时只算按大小排序后每隔 stride 个的桶（估时用）。
 * 输出每个桶的记录（按反馈码升序）与联合值 J。 */
static int step2(const nb_dict *d, const nb_solver_opts *o, const nb_exhaustive_opts *x, uint32_t root,
                 uint32_t sample_stride, int load_only, int *incomplete, s2_rec **rec_out, uint32_t *nrec,
                 double *joint, double *core_ms_out, uint32_t *nacc_out, nb_progress_fn progress, void *pctx,
                 nb_cancel_fn cancel) {
    if (incomplete) *incomplete = 0;
    int threads = nb_resolve_threads(o->threads);
    uint32_t P = (uint32_t)nb_pow3(d->len);
    nb_fb win = nb_fb_win(d->len);
    uint32_t rc = o->commutative ? d->cls[root] : NB_NONE;
    const uint8_t *rsy = nb_dsyms(d, root);
    nb_fb *codes = (nb_fb *)nb_xmalloc((size_t)d->n * sizeof(nb_fb));
    uint32_t *cnt = (uint32_t *)nb_xcalloc(P, sizeof(uint32_t));
    for (uint32_t i = 0; i < d->n; i++) {
        codes[i] = (rc != NB_NONE && d->cls[i] == rc) ? win : nb_fb_calc(rsy, nb_dsyms(d, i), d->len);
        cnt[codes[i]]++;
    }
    uint32_t nb = 0;
    for (uint32_t c = 0; c < P; c++)
        if (cnt[c] && c != win) nb++;
    s2_rec *rec = (s2_rec *)nb_xcalloc(nb ? nb : 1, sizeof(s2_rec));
    uint32_t *start = (uint32_t *)nb_xmalloc(((size_t)nb + 1) * sizeof(uint32_t));
    uint32_t *slot = (uint32_t *)nb_xmalloc((size_t)P * sizeof(uint32_t));
    uint32_t *pos = (uint32_t *)nb_xcalloc(P, sizeof(uint32_t));
    uint32_t off = 0, q = 0;
    for (uint32_t c = 0; c < P; c++) {
        slot[c] = NB_NONE;
        if (!cnt[c] || c == win) continue;
        rec[q].fb = c;
        rec[q].n = cnt[c];
        slot[c] = q;
        start[q++] = off;
        pos[c] = off;
        off += cnt[c];
    }
    start[nb] = off;
    uint32_t *list = (uint32_t *)nb_xmalloc((size_t)(off ? off : 1) * sizeof(uint32_t));
    for (uint32_t i = 0; i < d->n; i++)
        if (codes[i] != win) list[pos[codes[i]]++] = i;
    free(codes);
    free(cnt);
    free(pos);

    nb_solver_opts so = *o;
    so.threads = 1;
    so.book = NULL;
    so.book_moves = 0;
    so.pool_size = 0;
    so.sample_size = 0;
    /* 先只建一个求解器（取指纹）；确有要算的桶时再给其余线程建 */
    nb_accel *acc = x ? x->accel : NULL;
    int roles = threads + (acc ? 1 : 0);
    nb_solver **solvers = (nb_solver **)nb_xcalloc((size_t)roles, sizeof(nb_solver *));
    int err = NB_OK;
    solvers[0] = nb_solver_new(d, NB_STRAT_EXPECTED, &so);
    if (!solvers[0]) err = NB_E_ARG;
    else nb_solver_set_full(solvers[0], 1);
    uint64_t fp = err == NB_OK ? nb_solver_fingerprint(solvers[0]) : 0;
    uint64_t rootp = d->packed[root];

    /* 读回已完成的波 */
    char path[1200], name[96];
    uint32_t seq = 0;
    if (err == NB_OK && x && x->state_dir && !sample_stride) {
        for (;; seq++) {
            snprintf(name, sizeof name, "s2_%016llx_w%05u.txt", (unsigned long long)rootp, seq);
            ex_path(path, sizeof path, x->state_dir, name);
            int r = s2_load(path, fp, rootp, d, rec, nb, slot);
            if (r == -1) break;
            if (r == -2) {
                ex_log(x, "状态文件 %s 与当前参数不符，请换一个 --state 目录", path);
                err = NB_E_FORMAT;
                break;
            }
        }
    }

    /* 待算的桶：大桶先算 */
    uint32_t *order = (uint32_t *)nb_xmalloc((size_t)(nb ? nb : 1) * sizeof(uint32_t));
    uint32_t norder = 0, ndone = 0;
    {
        /* 键 = (大小取反, 下标)：大桶在前，同样大小按反馈码 */
        uint64_t *key = (uint64_t *)nb_xmalloc((size_t)(nb ? nb : 1) * sizeof(uint64_t));
        for (uint32_t i = 0; i < nb; i++) key[i] = ((uint64_t)(UINT32_MAX - rec[i].n) << 32) | i;
        qsort(key, nb, sizeof(uint64_t), cmp_u64);
        for (uint32_t i = 0; i < nb; i++) order[i] = (uint32_t)key[i];
        free(key);
    }
    for (uint32_t i = 0; i < nb; i++) {
        uint32_t k = order[i];
        if (rec[k].done) ndone++;
        else if (!sample_stride || i % sample_stride == sample_stride / 2) order[norder++] = k;
    }
    uint32_t total = sample_stride ? norder : nb;
    if (sample_stride) ndone = 0;
    if (load_only && norder) { /* 只读：有没算完的桶就不算，交给负责它的分片 */
        if (incomplete) *incomplete = 1;
        norder = 0;
    }
    for (int t = 1; t < roles && norder && err == NB_OK; t++) {
        solvers[t] = nb_solver_new(d, NB_STRAT_EXPECTED, &so);
        if (!solvers[t]) err = NB_E_ARG;
        else nb_solver_set_full(solvers[t], 1);
    }

    s2_ctx c;
    memset(&c, 0, sizeof c);
    c.d = d;
    c.root = root;
    c.endgame = so.endgame;
    c.list = list;
    c.start = start;
    c.rec = rec;
    c.solvers = solvers;
    c.pool = (uint32_t *)nb_xmalloc((size_t)roles * EX_ENDGAME_PROBES * sizeof(uint32_t));
    c.core_ms = (double *)nb_xcalloc((size_t)roles, sizeof(double));
    c.cancel = cancel;
    c.pctx = pctx;
    c.comm = o->commutative;
    c.acc = acc;
    c.threads = threads;
    if (acc) {
        c.claimed = (volatile uint32_t *)nb_xcalloc((size_t)(nb ? nb : 1), sizeof(uint32_t));
        c.gsum = (int64_t *)nb_xmalloc((size_t)d->n * sizeof(int64_t));
    }
    c.x = sample_stride ? NULL : x;
    c.fp = fp;
    c.rootp = rootp;
    c.nrec = nb;
    c.seq = seq;
    c.done0 = ndone;
    c.total = total;
    c.err = NB_OK;
    c.progress = progress;
    c.last_save = c.last_prog = nb_now_ms();
    for (uint32_t i = 0; i < nb; i++) rec[i].saved = rec[i].done; /* 读回的已在状态文件里 */
    if (progress && err == NB_OK && norder) progress(pctx, ndone, total);
    if (err == NB_OK && norder && acc) {
        c.order = order;
        c.wn = norder;
        c.back = 0;
        nb_parallel_for(roles, (uint32_t)roles, 1, s2_roles, &c);
        if (c.stop && c.err == NB_OK) err = NB_E_CANCELLED;
        s2_save(&c); /* 取消时也保存已算完的 */
        if (c.err != NB_OK) err = c.err;
        if (progress) progress(pctx, ndone + c.ndone, total);
    }
    for (uint32_t w0 = 0, wn; !acc && w0 < norder && err == NB_OK; w0 += wn) {
        wn = (uint32_t)threads * 4;
        if (wn > norder - w0) wn = norder - w0;
        c.order = order + w0;
        nb_parallel_for(threads, wn, 1, s2_range, &c);
        if (c.stop) err = NB_E_CANCELLED;
        s2_save(&c); /* 本波已完成的写成一个文件（取消时也保存已算完的） */
        if (c.err != NB_OK) err = c.err;
        for (uint32_t i = 0; i < wn; i++) ndone += rec[order[w0 + i]].done;
        if (progress) progress(pctx, ndone, total);
    }
    double core_ms = 0;
    for (int t = 0; t < threads; t++) core_ms += c.core_ms[t]; /* 只计 CPU 角色 */
    if (core_ms_out) *core_ms_out = core_ms;
    if (nacc_out) *nacc_out = c.nacc;
    if (acc && norder && !sample_stride)
        ex_log(x, "第 2 步：本次 %u 个桶交给 %s，%u 个用 CPU", c.nacc, acc->name ? acc->name : "加速器", norder - c.nacc);
    free(c.pool);
    free(c.core_ms);
    free((void *)c.claimed);
    free(c.gsum);
    for (int t = 0; t < roles; t++) nb_solver_free(solvers[t]);
    free(solvers);
    free(order);
    free(list);
    free(start);
    free(slot);

    if (err == NB_OK && !sample_stride && !(incomplete && *incomplete)) {
        double J = 1;
        for (uint32_t i = 0; i < nb; i++) J += (double)rec[i].n / d->n * rec[i].value;
        if (joint) *joint = J;
        *rec_out = rec;
        *nrec = nb;
    } else {
        if (sample_stride && nrec) *nrec = total;
        free(rec);
    }
    return err;
}

/* ---------------------------------------------------------------- 公开接口 */

void nb_exhaustive_opts_default(nb_exhaustive_opts *x) {
    memset(x, 0, sizeof *x);
    x->probes = 3000;
}

void nb_exhaustive_report_free(nb_exhaustive_report *r) {
    if (!r) return;
    free(r->top);
    free(r->joint);
    memset(r, 0, sizeof *r);
}

static int cmp_joint(const void *a, const void *b) {
    const nb_joint_entry *x = (const nb_joint_entry *)a, *y = (const nb_joint_entry *)b;
    if (x->joint != y->joint) return x->joint < y->joint ? -1 : 1;
    return x->rank < y->rank ? -1 : x->rank > y->rank;
}

nb_book *nb_book_build_exhaustive(const nb_dict *d, const nb_solver_opts *o, const nb_exhaustive_opts *x,
                                  nb_exhaustive_report *rep, nb_progress_fn progress, void *pctx, nb_cancel_fn cancel,
                                  int *err_out) {
    nb_exhaustive_opts dx;
    if (!x) {
        nb_exhaustive_opts_default(&dx);
        x = &dx;
    }
    int err = NB_OK;
    if (rep) memset(rep, 0, sizeof *rep);
    uint32_t probes = x->probes ? x->probes : 1;
    uint32_t keep = x->joint_k > probes ? x->joint_k : probes;
    if (keep > d->n) keep = d->n;
    int threads = nb_resolve_threads(o->threads);
    ex_log(x, "全量开局库：%u 个等式，%d 线程，第 1 步保留前 %u 名，联合计算前 %u 名", d->n, threads, keep,
           x->joint_k);

    double t0 = nb_now_ms();
    nb_suggestion *top = NULL;
    uint32_t ntop = 0;
    ex_log(x, "第 1 步：%u 个猜测 × %u 个答案", d->n, d->n);
    err = step1(d, o, x, keep, &top, &ntop, progress, pctx, cancel);
    double t1 = nb_now_ms();
    if (err != NB_OK || ntop == 0) {
        free(top);
        if (err_out) *err_out = err != NB_OK ? err : NB_E_ARG;
        return NULL;
    }
    {
        char buf[16];
        nb_format_syms(nb_dsyms(d, top[0].guess), d->len, buf);
        ex_log(x, "第 1 步完成（%.1f 秒）：E4 最优第 1 手 %s，期望 %.6f 步", (t1 - t0) / 1000, buf,
               top[0].stats.expected_guesses);
    }

    /* 第 2 步：模式 A 只算 E4 第 1 名；联合模式算前 joint_k 名 */
    uint32_t nroots = x->joint_k ? (x->joint_k < ntop ? x->joint_k : ntop) : 1;
    nb_joint_entry *je = (nb_joint_entry *)nb_xcalloc(nroots, sizeof(nb_joint_entry));
    s2_rec *best_rec = NULL;
    uint32_t best_n = 0, njoint = 0, chosen = top[0].guess, missing = 0;
    double best_j = 1e300;
    for (uint32_t r = 0; r < nroots && err == NB_OK; r++) {
        uint32_t root = top[r].guess;
        char buf[16];
        nb_format_syms(nb_dsyms(d, root), d->len, buf);
        double ts = nb_now_ms();
        s2_rec *rec = NULL;
        uint32_t nrec = 0;
        double J = 0;
        int mine = x->nshards <= 1 || r % x->nshards == x->shard, incomplete = 0;
        uint32_t nacc = 0;
        err = step2(d, o, x, root, 0, !mine, &incomplete, &rec, &nrec, &J, NULL, &nacc, progress, pctx, cancel);
        if (rep) rep->accel_buckets += nacc;
        if (err != NB_OK) break;
        if (incomplete) {
            missing++;
            continue;
        }
        je[njoint].root = root;
        je[njoint].rank = r;
        je[njoint].e4 = top[r].stats.expected_guesses;
        je[njoint].joint = J;
        je[njoint].buckets = nrec;
        njoint++;
        if (mine || x->nshards <= 1)
            ex_log(x, "第 2 步 [%u/%u] 第 1 手 %s：%u 个桶，E4 %.6f，两步联合 %.6f（%.1f 秒）", r + 1, nroots, buf, nrec,
                   top[r].stats.expected_guesses, J, (nb_now_ms() - ts) / 1000);
        if (J < best_j) { /* 相同 J 保留 E4 排名靠前的 */
            best_j = J;
            chosen = root;
            free(best_rec);
            best_rec = rec;
            best_n = nrec;
        } else free(rec);
    }
    double t2 = nb_now_ms();
    if (err == NB_OK && missing) ex_log(x, "本分片已完成；还有 %u 个第 1 手属于其它分片、尚未算完", missing);
    if (err != NB_OK || missing) { /* 分片未齐时不出开局库：返回 NULL、err = NB_OK、rep->missing > 0 */
        free(top);
        free(je);
        free(best_rec);
        if (rep) rep->missing = missing;
        if (err_out) *err_out = err;
        return NULL;
    }
    for (uint32_t i = 0; i < njoint; i++) je[i].chosen = je[i].root == chosen;
    qsort(je, njoint, sizeof(nb_joint_entry), cmp_joint);

    nb_book *b = (nb_book *)nb_xcalloc(1, sizeof(nb_book));
    b->d = d;
    b->root = chosen;
    b->nprobes = probes < ntop ? probes : ntop;
    b->probes = (uint32_t *)nb_xmalloc((size_t)b->nprobes * sizeof(uint32_t));
    for (uint32_t i = 0; i < b->nprobes; i++) b->probes[i] = top[i].guess;
    b->ne = best_n;
    b->e = (book_entry *)nb_xmalloc((size_t)(best_n ? best_n : 1) * sizeof(book_entry));
    for (uint32_t i = 0; i < best_n; i++) {
        b->e[i].fb = best_rec[i].fb;
        b->e[i].guess = best_rec[i].guess;
    }
    qsort(b->e, b->ne, sizeof(book_entry), cmp_entry);
    free(best_rec);
    if (rep) {
        rep->top = top;
        rep->ntop = ntop;
        rep->joint = je;
        rep->njoint = njoint;
        rep->ms_step1 = t1 - t0;
        rep->ms_step2 = t2 - t1;
        rep->threads = (uint32_t)threads;
    } else {
        free(top);
        free(je);
    }
    if (err_out) *err_out = NB_OK;
    return b;
}

int nb_exhaustive_estimate(const nb_dict *d, const nb_solver_opts *o, uint32_t root, uint32_t step1_guesses,
                           uint32_t step2_buckets, nb_accel *accel, nb_exhaustive_estimate_result *out,
                           nb_progress_fn progress, void *pctx) {
    memset(out, 0, sizeof *out);
    if (root >= d->n) return NB_E_ARG;
    int threads = nb_resolve_threads(o->threads);
    out->threads = (uint32_t)threads;
    double N = d->n;

    /* 第 1 步：按固定间隔取 step1_guesses 个猜测，用全部线程对全部答案精确计算 */
    nb_solver_opts ro = *o;
    ro.pool_size = 0;
    ro.sample_size = 0;
    ro.book = NULL;
    ro.book_moves = 0;
    nb_solver *rs = nb_solver_new(d, NB_STRAT_EXPECTED, &ro);
    if (!rs) return NB_E_ARG;
    if (step1_guesses == 0) step1_guesses = 1;
    if (step1_guesses > d->n) step1_guesses = d->n;
    uint32_t *ids = (uint32_t *)nb_xmalloc((size_t)step1_guesses * sizeof(uint32_t));
    for (uint32_t i = 0; i < step1_guesses; i++) ids[i] = (uint32_t)((uint64_t)i * d->n / step1_guesses);
    nb_suggestion *buf = (nb_suggestion *)nb_xmalloc((size_t)step1_guesses * sizeof(nb_suggestion));
    nb_solver_fast_e4(rs, ids, 1, buf); /* 预热：建表、打包答案，不计时 */
    double t0 = nb_now_ms();
    nb_solver_fast_e4(rs, ids, step1_guesses, buf);
    double ms = nb_now_ms() - t0;
    free(buf);
    free(ids);
    nb_solver_free(rs);
    out->step1_guesses = step1_guesses;
    out->step1_wall_ms = ms;
    out->step1_core_ms = ms * threads * (N / step1_guesses);
    out->ns_per_pair = ms * 1e6 * threads / ((double)step1_guesses * N);

    /* 第 2 步：桶按大小排序后等间隔抽样，每个桶在全部猜测上完整计算；按单线程累计用时外推 */
    uint32_t P = (uint32_t)nb_pow3(d->len), nb = 0;
    nb_fb win = nb_fb_win(d->len);
    uint32_t *cnt = (uint32_t *)nb_xcalloc(P, sizeof(uint32_t));
    uint32_t rc = o->commutative ? d->cls[root] : NB_NONE;
    for (uint32_t i = 0; i < d->n; i++) {
        nb_fb c = (rc != NB_NONE && d->cls[i] == rc) ? win : nb_fb_calc(nb_dsyms(d, root), nb_dsyms(d, i), d->len);
        cnt[c]++;
    }
    for (uint32_t c = 0; c < P; c++)
        if (cnt[c] && c != win) nb++;
    free(cnt);
    if (step2_buckets == 0) step2_buckets = 1;
    uint32_t stride = nb / step2_buckets;
    if (stride < 1) stride = 1;
    double core_ms = 0;
    uint32_t sampled = 0;
    nb_exhaustive_opts x;
    nb_exhaustive_opts_default(&x);
    x.accel = accel;
    t0 = nb_now_ms();
    uint32_t nacc = 0;
    int err = step2(d, o, &x, root, stride, 0, NULL, NULL, &sampled, NULL, &core_ms, &nacc, progress, pctx, NULL);
    out->step2_wall_ms = nb_now_ms() - t0;
    out->step2_accel_buckets = nacc;
    out->step2_wall_est_ms = sampled ? out->step2_wall_ms * ((double)nb / sampled) : 0;
    if (err != NB_OK) return err;
    out->step2_buckets = sampled;
    out->step2_total_buckets = nb;
    out->step2_core_ms = sampled ? core_ms * ((double)nb / sampled) : 0;
    return NB_OK;
}
