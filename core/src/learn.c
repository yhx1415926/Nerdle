/* 在线自主学习：Q 学习、REINFORCE、交叉熵方法、UCB 专家选择，以及共享的多线程训练池。
 *
 * 环境：随机出题（题库均匀），每步构造至多 K 个猜测组成的动作集合（剩余候选抽样 + 题库随机探测），
 * 学习器在集合中选择，规则与对局完全一致（交换律等价判胜、nb_filter 过滤）。
 *
 * 训练池：threads 个分离线程，轮流为“运行中”的学习器跑一个小批量。每个批量开始时在学习器的锁下
 * 复制一份权重快照，批量结束后再加锁合并梯度/统计。单线程 + 固定种子时结果可复现。
 *
 * 文件格式（小端）：
 *   "NBLRN1\0\0" | u32 sizeof(config) | config | u32 nw | float w[nw] | float mu[F] | float sd[F]
 *   | double ucb_n[P][E] | double ucb_s[P][E] | double baseline[NB_MAX_ROWS] | u64 episodes | u64 wins
 */
#include "nb_internal.h"

#ifdef _WIN32
#include <windows.h>
typedef SRWLOCK lk_t;
typedef CONDITION_VARIABLE cv_t;
static void lk_init(lk_t *l) { InitializeSRWLock(l); }
static void lk_destroy(lk_t *l) { (void)l; }
static void lk_lock(lk_t *l) { AcquireSRWLockExclusive(l); }
static void lk_unlock(lk_t *l) { ReleaseSRWLockExclusive(l); }
static void cv_init(cv_t *c) { InitializeConditionVariable(c); }
static void cv_destroy(cv_t *c) { (void)c; }
static void cv_wait(cv_t *c, lk_t *l) { SleepConditionVariableSRW(c, l, INFINITE, 0); }
static void cv_bcast(cv_t *c) { WakeAllConditionVariable(c); }
#else
#include <pthread.h>
typedef pthread_mutex_t lk_t;
typedef pthread_cond_t cv_t;
static void lk_init(lk_t *l) { pthread_mutex_init(l, NULL); }
static void lk_destroy(lk_t *l) { pthread_mutex_destroy(l); }
static void lk_lock(lk_t *l) { pthread_mutex_lock(l); }
static void lk_unlock(lk_t *l) { pthread_mutex_unlock(l); }
static void cv_init(cv_t *c) { pthread_cond_init(c, NULL); }
static void cv_destroy(cv_t *c) { pthread_cond_destroy(c); }
static void cv_wait(cv_t *c, lk_t *l) { pthread_cond_wait(c, l); }
static void cv_bcast(cv_t *c) { pthread_cond_broadcast(c); }
#endif

#define F NB_LEARN_FEATURES
#define E NB_LEARN_EXPERTS
#define PHASES 6
#define MAX_AGENTS 64
#define MAX_THREADS 64
#define WINDOW 200
#define CURVE_CAP 1024
#define MAX_POP 64
#define NW_MAX (NB_LEARN_MAX_HIDDEN * F + 2 * NB_LEARN_MAX_HIDDEN + F)

/* ---------------------------------------------------------------- 名称与预设 */

static const char *ALGO_NAME[NB_LEARN_ALGO_COUNT] = {"qlearn", "reinforce", "cem", "ucb"};
static const char *ALGO_TITLE[NB_LEARN_ALGO_COUNT] = {"Q 学习", "策略梯度", "交叉熵进化", "UCB 专家选择"};
static const char *FEATURE_TITLE[F] = {"常数项",     "相对信息量", "信息量",     "猜中率",
                                       "是候选",     "最大桶比例", "期望剩余",   "桶数比例",
                                       "剩余规模",   "已用行数",   "候选×行数", "候选×残局"};
static const char *EXPERT_TITLE[E] = {"最大信息量", "候选中最大信息量", "最小最大桶", "最大猜中率", "随机候选"};

const char *nb_learn_algo_name(int a) { return a >= 0 && a < NB_LEARN_ALGO_COUNT ? ALGO_NAME[a] : NULL; }
const char *nb_learn_algo_title(int a) { return a >= 0 && a < NB_LEARN_ALGO_COUNT ? ALGO_TITLE[a] : NULL; }
const char *nb_learn_feature_title(int f) { return f >= 0 && f < F ? FEATURE_TITLE[f] : NULL; }
const char *nb_learn_expert_title(int e) { return e >= 0 && e < E ? EXPERT_TITLE[e] : NULL; }

int nb_learn_algo_from_name(const char *name) {
    if (!name) return -1;
    for (int a = 0; a < NB_LEARN_ALGO_COUNT; a++)
        if (!strcmp(name, ALGO_NAME[a])) return a;
    return -1;
}

int nb_learn_preset(int algo, int len, nb_learn_config *c) {
    if (!c || algo < 0 || algo >= NB_LEARN_ALGO_COUNT || len < NB_MIN_LEN || len > 8) return NB_E_ARG;
    memset(c, 0, sizeof(*c));
    c->algo = algo;
    c->len = len;
    c->max_rows = NB_DEFAULT_ROWS;
    c->commutative = 1;
    c->feature_mask = NB_LEARN_ALL_FEATURES;
    c->r_win = 10;
    c->r_step = -1;
    c->r_loss = -10;
    c->r_info = 0;
    c->gamma = 1;
    c->actions = 24;
    c->batch = 8;
    c->temperature = 1;
    c->population = 16;
    c->elite = 4;
    c->cem_sigma = 1;
    c->cem_games = 8;
    c->ucb_c = 4;
    c->eps_decay = 3000;
    c->seed = 0x1EA27000ULL + (uint64_t)algo * 7919u + (uint64_t)len;
    switch (algo) {
    case NB_LEARN_QLEARN:
        c->lr = 0.01f;
        c->eps_start = 0.3f;
        c->eps_end = 0.02f;
        break;
    case NB_LEARN_REINFORCE:
        c->lr = 0.02f;
        c->hidden = 16;
        c->eps_start = 0.05f;
        c->eps_end = 0;
        break;
    case NB_LEARN_CEM:
        c->lr = 0;
        break;
    case NB_LEARN_UCB:
        c->lr = 0;
        break;
    }
    return NB_OK;
}

static float clampf(float v, float lo, float hi) { return !(v >= lo) ? lo : v > hi ? hi : v; }
static int clampi(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }

int nb_learn_validate(nb_learn_config *c) {
    if (!c || c->algo < 0 || c->algo >= NB_LEARN_ALGO_COUNT || c->len < NB_MIN_LEN || c->len > 8) return NB_E_ARG;
    c->max_rows = clampi(c->max_rows, 1, NB_MAX_ROWS);
    c->commutative = c->commutative != 0;
    c->feature_mask &= NB_LEARN_ALL_FEATURES;
    if (c->algo != NB_LEARN_UCB && !c->feature_mask) return NB_E_ARG;
    float *r[4] = {&c->r_win, &c->r_step, &c->r_loss, &c->r_info};
    for (int i = 0; i < 4; i++) *r[i] = clampf(*r[i], -100, 100);
    c->lr = clampf(c->lr, 0, 1);
    c->gamma = clampf(c->gamma, 0, 1);
    c->eps_start = clampf(c->eps_start, 0, 1);
    c->eps_end = clampf(c->eps_end, 0, 1);
    c->temperature = clampf(c->temperature, 0.05f, 20);
    c->hidden = clampi(c->hidden, 0, NB_LEARN_MAX_HIDDEN);
    c->population = clampi(c->population, 2, MAX_POP);
    c->elite = clampi(c->elite, 1, c->population);
    c->cem_sigma = clampf(c->cem_sigma, 0.01f, 10);
    c->cem_games = clampi(c->cem_games, 1, 64);
    c->ucb_c = clampf(c->ucb_c, 0, 100);
    c->actions = clampi(c->actions, 2, NB_LEARN_MAX_ACTIONS);
    c->batch = clampi(c->batch, 1, 256);
    return NB_OK;
}

/* ---------------------------------------------------------------- 模型参数 */

/* 参数布局：线性 w[F]；单隐层 W[H][F] | b[H] | v[H] | 线性旁路 u[F] */
static int param_count(const nb_learn_config *c) {
    if (c->algo == NB_LEARN_REINFORCE && c->hidden > 0) return c->hidden * F + 2 * c->hidden + F;
    return F;
}

static float model_score(const nb_learn_config *c, const float *w, const float *x, float *h_out) {
    if (c->algo == NB_LEARN_REINFORCE && c->hidden > 0) {
        int H = c->hidden;
        const float *W = w, *b = w + H * F, *v = b + H, *u = v + H;
        float s = 0;
        for (int j = 0; j < H; j++) {
            float a = b[j];
            for (int i = 0; i < F; i++) a += W[j * F + i] * x[i];
            float t = tanhf(a);
            if (h_out) h_out[j] = t;
            s += v[j] * t;
        }
        for (int i = 0; i < F; i++) s += u[i] * x[i];
        return s;
    }
    float s = 0;
    for (int i = 0; i < F; i++) s += w[i] * x[i];
    return s;
}

/* g += scale · ∂score/∂w */
static void model_grad(const nb_learn_config *c, const float *w, const float *x, float scale, float *g) {
    if (c->algo == NB_LEARN_REINFORCE && c->hidden > 0) {
        int H = c->hidden;
        float h[NB_LEARN_MAX_HIDDEN];
        model_score(c, w, x, h);
        const float *v = w + H * F + H;
        float *gW = g, *gb = g + H * F, *gv = gb + H, *gu = gv + H;
        for (int j = 0; j < H; j++) {
            float d = scale * v[j] * (1 - h[j] * h[j]);
            for (int i = 0; i < F; i++) gW[j * F + i] += d * x[i];
            gb[j] += d;
            gv[j] += scale * h[j];
        }
        for (int i = 0; i < F; i++) gu[i] += scale * x[i];
        return;
    }
    for (int i = 0; i < F; i++) g[i] += scale * x[i];
}

static double rand01(uint64_t *rng) { return (double)(nb_splitmix64(rng) >> 11) * (1.0 / 9007199254740992.0); }

static double randn(uint64_t *rng) {
    double u1 = rand01(rng), u2 = rand01(rng);
    if (u1 < 1e-300) u1 = 1e-300;
    return sqrt(-2 * log(u1)) * cos(6.283185307179586 * u2);
}

static void model_init(const nb_learn_config *c, float *w, uint64_t seed) {
    int nw = param_count(c);
    memset(w, 0, (size_t)nw * sizeof(float));
    if (c->algo == NB_LEARN_REINFORCE && c->hidden > 0) {
        uint64_t rng = seed ^ 0xA11CE5EEDULL;
        for (int k = 0; k < c->hidden * F; k++) w[k] = (float)(randn(&rng) * 0.3);
    }
}

/* ---------------------------------------------------------------- 环境 */

typedef struct {
    const nb_dict *d;
    const nb_learn_config *c;
    int len;
    uint32_t *cands, n;
    uint32_t *hist;
    uint32_t act[NB_LEARN_MAX_ACTIONS];
    float raw[NB_LEARN_MAX_ACTIONS][F]; /* 未屏蔽的特征 */
    float x[NB_LEARN_MAX_ACTIONS][F];   /* 屏蔽后的特征 */
    int K, rows;
} env_t;

static void env_init(env_t *v, const nb_dict *d, const nb_learn_config *c) {
    memset(v, 0, sizeof(*v));
    v->d = d;
    v->c = c;
    v->len = d->len;
    v->cands = (uint32_t *)nb_xmalloc((size_t)d->n * sizeof(uint32_t));
    v->hist = (uint32_t *)nb_xmalloc((size_t)nb_pow3(d->len) * sizeof(uint32_t));
}

static void env_free(env_t *v) {
    free(v->cands);
    free(v->hist);
}

static void env_reset(env_t *v) {
    for (uint32_t i = 0; i < v->d->n; i++) v->cands[i] = i;
    v->n = v->d->n;
    v->rows = 0;
}

static int is_cand(const env_t *v, uint32_t g) {
    /* 候选数组保持升序（nb_filter 保序），二分查找 */
    uint32_t lo = 0, hi = v->n;
    while (lo < hi) {
        uint32_t mid = (lo + hi) / 2;
        if (v->cands[mid] < g) lo = mid + 1;
        else hi = mid;
    }
    return lo < v->n && v->cands[lo] == g;
}

static void features(env_t *v, uint32_t g, float *out) {
    const nb_dict *d = v->d;
    uint32_t n = v->n;
    nb_partition(d, g, v->cands, n, v->c->commutative, v->hist);
    nb_fb win = nb_fb_win(v->len);
    double H = 0, rest = 0, pwin = 0;
    uint32_t mx = 0, buckets = 0;
    int P = nb_pow3(v->len);
    for (int k = 0; k < P; k++) {
        uint32_t h = v->hist[k];
        if (!h) continue;
        buckets++;
        double p = (double)h / n;
        H -= p * log2(p);
        if (h > mx) mx = h;
        if ((nb_fb)k == win) pwin = p;
        else rest += p * h;
    }
    double ln = log2((double)n);
    int cand = is_cand(v, g);
    float row = (float)v->rows / 6.0f;
    out[NB_LF_BIAS] = 1;
    out[NB_LF_ENTROPY_REL] = (float)(ln > 0 ? H / ln : 0);
    out[NB_LF_ENTROPY] = (float)(H / 16.0);
    out[NB_LF_PWIN] = (float)pwin;
    out[NB_LF_CANDIDATE] = (float)cand;
    out[NB_LF_MAXBUCKET] = (float)((double)mx / n);
    out[NB_LF_REST] = (float)(log2(1 + rest) / 16.0);
    out[NB_LF_BUCKETS] = (float)((double)buckets / n);
    out[NB_LF_STATE_N] = (float)(ln / 16.0);
    out[NB_LF_STATE_ROW] = row;
    out[NB_LF_CAND_LATE] = cand * row;
    out[NB_LF_CAND_SMALL] = (float)(cand && n <= 4);
}

static int in_set(const uint32_t *a, int k, uint32_t g) {
    for (int i = 0; i < k; i++)
        if (a[i] == g) return 1;
    return 0;
}

/* 构造动作集合并计算特征。 */
static void env_actions(env_t *v, uint64_t *rng) {
    int K = v->c->actions, k = 0;
    uint32_t n = v->n, N = v->d->n;
    if (n <= (uint32_t)K) {
        for (uint32_t i = 0; i < n; i++) v->act[k++] = v->cands[i];
    } else {
        int want = K / 2, tries = 0;
        while (k < want && tries++ < 8 * K) {
            uint32_t g = v->cands[nb_rand_below(rng, n)];
            if (!in_set(v->act, k, g)) v->act[k++] = g;
        }
    }
    if (n > 2) {
        int tries = 0;
        while (k < K && tries++ < 8 * K) {
            uint32_t g = nb_rand_below(rng, N);
            if (!in_set(v->act, k, g)) v->act[k++] = g;
        }
    }
    v->K = k;
    unsigned mask = v->c->feature_mask;
    for (int a = 0; a < k; a++) {
        features(v, v->act[a], v->raw[a]);
        for (int i = 0; i < F; i++) v->x[a][i] = (mask >> i) & 1u ? v->raw[a][i] : 0.0f;
    }
}

/* 执行猜测 g；返回 1 表示获胜。 */
static int env_step(env_t *v, uint32_t g, uint32_t answer, nb_fb *fb) {
    const nb_dict *d = v->d;
    int won = g == answer || (v->c->commutative && d->cls[g] == d->cls[answer]);
    *fb = won ? nb_fb_win(v->len) : nb_fb_calc(nb_dsyms(d, g), nb_dsyms(d, answer), v->len);
    v->n = nb_filter(d, nb_dsyms(d, g), *fb, v->cands, v->n, v->c->commutative);
    v->rows++;
    return won;
}

static int phase_of(uint32_t n, int row) {
    if (n <= 1) return 0;
    if (n <= 4) return 1;
    if (n <= 32) return 2;
    if (n <= 512) return 3;
    return row == 0 ? 5 : 4;
}

static int expert_pick(const env_t *v, int e, uint64_t *rng) {
    int best = -1;
    double bv = -1e300;
    int start = (int)nb_rand_below(rng, (uint32_t)v->K); /* 并列时随机 */
    int cands_seen = 0;
    for (int t = 0; t < v->K; t++) {
        int a = (start + t) % v->K;
        const float *r = v->raw[a];
        double s;
        switch (e) {
        case 0: s = r[NB_LF_ENTROPY] + 1e-3 * r[NB_LF_CANDIDATE]; break;
        case 1:
            if (!r[NB_LF_CANDIDATE]) continue;
            s = r[NB_LF_ENTROPY];
            break;
        case 2: s = -r[NB_LF_MAXBUCKET] + 1e-3 * r[NB_LF_CANDIDATE]; break;
        case 3: s = r[NB_LF_PWIN] + 1e-3 * r[NB_LF_ENTROPY]; break;
        default:
            if (!r[NB_LF_CANDIDATE]) continue;
            /* 蓄水池抽样：均匀随机候选 */
            cands_seen++;
            if (nb_rand_below(rng, (uint32_t)cands_seen) == 0) best = a;
            continue;
        }
        if (s > bv) {
            bv = s;
            best = a;
        }
    }
    if (best < 0) return expert_pick(v, 0, rng);
    return best;
}

/* ---------------------------------------------------------------- 学习器 */

typedef struct {
    int id;
    char name[64];
    const nb_dict *d;
    nb_learn_config c;
    lk_t lock;
    int nw;
    float w[NW_MAX];
    /* CEM */
    float mu[F], sd[F];
    float pop[MAX_POP][F];
    double pop_sum[MAX_POP];
    int pop_cnt[MAX_POP];
    int pop_next;
    uint32_t gen;
    /* UCB */
    double ucb_n[PHASES][E], ucb_s[PHASES][E];
    /* REINFORCE 基线（按行） */
    double baseline[NB_MAX_ROWS];
    /* 统计 */
    uint64_t episodes, wins, batches;
    uint32_t updates;
    uint8_t r_won[WINDOW], r_rows[WINDOW];
    float r_ret[WINDOW];
    uint32_t r_n, r_pos;
    nb_learn_point *curve;
    int ncurve;
    uint32_t curve_every;
    uint64_t curve_next;
    double sp_t0, speed;
    uint64_t sp_e0;
    nb_learn_episode latest;
    int has_latest;
    /* 池管理（池锁保护） */
    int running, removed, busy;
} agent_t;

struct nb_learn_pool {
    lk_t m;
    cv_t cv;
    agent_t *ag[MAX_AGENTS];
    int next_id, rr;
    int target, live;
    int alive[MAX_THREADS];
    int quit;
};

static double epsilon_at(const nb_learn_config *c, uint64_t ep) {
    if (c->eps_decay == 0 || ep >= c->eps_decay) return c->eps_end;
    double t = (double)ep / c->eps_decay;
    return c->eps_start + (c->eps_end - c->eps_start) * t;
}

static void cem_new_generation(agent_t *a) {
    uint64_t rng = a->c.seed ^ (0xCE3ULL + (uint64_t)a->gen * 0x9E3779B97F4A7C15ULL);
    for (int m = 0; m < a->c.population; m++) {
        for (int i = 0; i < F; i++)
            a->pop[m][i] = ((a->c.feature_mask >> i) & 1u) ? (float)(a->mu[i] + a->sd[i] * randn(&rng)) : 0.0f;
        a->pop_sum[m] = 0;
        a->pop_cnt[m] = 0;
    }
    a->pop_next = 0;
}

static void agent_zero(agent_t *a) {
    a->nw = param_count(&a->c);
    model_init(&a->c, a->w, a->c.seed);
    for (int i = 0; i < F; i++) {
        a->mu[i] = 0;
        a->sd[i] = a->c.cem_sigma;
    }
    a->gen = 0;
    cem_new_generation(a);
    memset(a->ucb_n, 0, sizeof(a->ucb_n));
    memset(a->ucb_s, 0, sizeof(a->ucb_s));
    memset(a->baseline, 0, sizeof(a->baseline));
    a->episodes = a->wins = a->batches = 0;
    a->updates = 0;
    a->r_n = a->r_pos = 0;
    a->ncurve = 0;
    a->curve_every = 25;
    a->curve_next = 25;
    a->sp_t0 = nb_now_ms();
    a->sp_e0 = 0;
    a->speed = 0;
    a->has_latest = 0;
}

/* 一步决策所需的权重快照 */
typedef struct {
    nb_learn_config c;
    float w[NW_MAX];
    double ucb_n[PHASES][E], ucb_s[PHASES][E];
    double eps;
    int greedy;
} snap_t;

typedef struct {
    int a;      /* 动作下标 */
    float prob;
    int explored;
    int expert;
} choice_t;

static choice_t choose(const snap_t *s, env_t *v, uint64_t *rng, float *pi) {
    choice_t ch = {0, 1, 0, -1};
    int K = v->K;
    const nb_learn_config *c = &s->c;
    if (c->algo == NB_LEARN_UCB) {
        int ph = phase_of(v->n, v->rows), e;
        if (!s->greedy && rand01(rng) < s->eps) {
            e = (int)nb_rand_below(rng, E);
            ch.explored = 1;
        } else {
            double tot = 0;
            for (int k = 0; k < E; k++) tot += s->ucb_n[ph][k];
            e = 0;
            double best = -1e300;
            int off = (int)nb_rand_below(rng, E);
            for (int t = 0; t < E; t++) {
                int k = (off + t) % E;
                double nk = s->ucb_n[ph][k], val;
                if (nk <= 0) val = s->greedy ? -1e200 : 1e200;
                else {
                    val = s->ucb_s[ph][k] / nk;
                    if (!s->greedy) val += c->ucb_c * sqrt(log(tot + 1) / nk);
                }
                if (val > best) {
                    best = val;
                    e = k;
                }
            }
            if (s->greedy && best <= -1e199) e = 0;
        }
        ch.expert = e;
        ch.a = expert_pick(v, e, rng);
        ch.prob = 1;
        return ch;
    }
    float sc[NB_LEARN_MAX_ACTIONS];
    for (int a = 0; a < K; a++) sc[a] = model_score(c, s->w, v->x[a], NULL);
    if (c->algo == NB_LEARN_REINFORCE) {
        float mx = -1e30f;
        for (int a = 0; a < K; a++)
            if (sc[a] / c->temperature > mx) mx = sc[a] / c->temperature;
        double z = 0;
        for (int a = 0; a < K; a++) {
            pi[a] = expf(sc[a] / c->temperature - mx);
            z += pi[a];
        }
        for (int a = 0; a < K; a++) pi[a] = (float)(pi[a] / z);
        if (s->greedy) {
            int b = 0;
            for (int a = 1; a < K; a++)
                if (pi[a] > pi[b]) b = a;
            ch.a = b;
            ch.prob = pi[b];
            return ch;
        }
        double eps = s->eps;
        if (rand01(rng) < eps) {
            ch.a = (int)nb_rand_below(rng, (uint32_t)K);
            ch.explored = 1;
        } else {
            double r = rand01(rng), acc = 0;
            ch.a = K - 1;
            for (int a = 0; a < K; a++) {
                acc += pi[a];
                if (r < acc) {
                    ch.a = a;
                    break;
                }
            }
        }
        ch.prob = (float)((1 - eps) * pi[ch.a] + eps / K);
        return ch;
    }
    /* Q / CEM：ε-贪心，并列随机 */
    if (!s->greedy && rand01(rng) < s->eps) {
        ch.a = (int)nb_rand_below(rng, (uint32_t)K);
        ch.explored = 1;
        ch.prob = (float)(s->eps / K);
        return ch;
    }
    int best = 0, ties = 0;
    for (int a = 0; a < K; a++) {
        if (a == 0 || sc[a] > sc[best] + 1e-7f) {
            best = a;
            ties = 1;
        } else if (fabsf(sc[a] - sc[best]) <= 1e-7f) {
            ties++;
            if (nb_rand_below(rng, (uint32_t)ties) == 0) best = a;
        }
    }
    ch.a = best;
    ch.prob = s->greedy ? 1.0f : (float)(1 - s->eps + s->eps / K);
    return ch;
}

/* 一局的轨迹（训练用） */
typedef struct {
    float x[NB_MAX_ROWS][F];
    float q[NB_MAX_ROWS];
    float qnext_max[NB_MAX_ROWS];
    float r[NB_MAX_ROWS];
    float glogp[NB_MAX_ROWS][NW_MAX]; /* REINFORCE：∇log π */
    int phase[NB_MAX_ROWS];
    int expert[NB_MAX_ROWS];
    int rows, won;
    float ret;
} traj_t;

static void play_episode(const snap_t *s, env_t *v, uint32_t answer, uint64_t *rng, traj_t *t, nb_learn_episode *ep) {
    const nb_learn_config *c = &s->c;
    const nb_dict *d = v->d;
    env_reset(v);
    memset(ep, 0, sizeof(*ep));
    ep->len = v->len;
    memcpy(ep->answer, nb_dsyms(d, answer), (size_t)v->len);
    if (t) {
        t->rows = 0;
        t->won = 0;
    }
    float pi[NB_LEARN_MAX_ACTIONS];
    int won = 0, nw = param_count(c);
    double total = 0;
    while (!won && v->rows < c->max_rows) {
        int row = v->rows;
        env_actions(v, rng);
        choice_t ch = choose(s, v, rng, pi);
        uint32_t g = v->act[ch.a];
        if (t) {
            memcpy(t->x[row], v->x[ch.a], sizeof(float) * F);
            if (c->algo == NB_LEARN_QLEARN) {
                t->q[row] = model_score(c, s->w, v->x[ch.a], NULL);
                if (row > 0) {
                    float mx = -1e30f;
                    for (int a = 0; a < v->K; a++) {
                        float q = model_score(c, s->w, v->x[a], NULL);
                        if (q > mx) mx = q;
                    }
                    t->qnext_max[row - 1] = mx;
                }
            } else if (c->algo == NB_LEARN_REINFORCE) {
                float *gl = t->glogp[row];
                memset(gl, 0, sizeof(float) * (size_t)nw);
                model_grad(c, s->w, v->x[ch.a], 1.0f / c->temperature, gl);
                for (int a = 0; a < v->K; a++) model_grad(c, s->w, v->x[a], -pi[a] / c->temperature, gl);
            }
            t->phase[row] = phase_of(v->n, row);
            t->expert[row] = ch.expert;
        }
        uint32_t before = v->n;
        ep->cands_before[row] = before;
        ep->actions[row] = v->K;
        ep->prob[row] = ch.prob;
        ep->explored[row] = ch.explored;
        ep->expert[row] = ch.expert;
        memcpy(ep->guess[row], nb_dsyms(d, g), (size_t)v->len);
        won = env_step(v, g, answer, &ep->fb[row]);
        uint32_t after = won ? 1 : v->n;
        ep->cands_after[row] = won ? 0 : v->n;
        float r = c->r_step + c->r_info * (float)(won ? log2((double)before) : log2((double)before / (after ? after : 1)));
        if (won) r += c->r_win;
        else if (v->rows >= c->max_rows) r += c->r_loss;
        ep->reward[row] = r;
        total += r;
        if (t) t->r[row] = r;
    }
    ep->rows = v->rows;
    ep->won = won;
    ep->total_return = (float)total;
    if (t) {
        t->rows = v->rows;
        t->won = won;
        t->ret = (float)total;
        if (t->rows > 0) t->qnext_max[t->rows - 1] = 0;
    }
}

/* ---------------------------------------------------------------- 批量训练 */

typedef struct {
    float g[NW_MAX];
    double ucb_n[PHASES][E], ucb_s[PHASES][E];
    double base_sum[NB_MAX_ROWS];
    int base_cnt[NB_MAX_ROWS];
} accum_t;

static void record_stats(agent_t *a, const nb_learn_episode *ep) {
    a->episodes++;
    if (ep->won) a->wins++;
    a->r_won[a->r_pos] = (uint8_t)ep->won;
    a->r_rows[a->r_pos] = (uint8_t)ep->rows;
    a->r_ret[a->r_pos] = ep->total_return;
    a->r_pos = (a->r_pos + 1) % WINDOW;
    if (a->r_n < WINDOW) a->r_n++;
    if (a->episodes >= a->curve_next) {
        if (!a->curve) a->curve = (nb_learn_point *)nb_xmalloc(CURVE_CAP * sizeof(nb_learn_point));
        if (a->ncurve == CURVE_CAP) {
            for (int i = 0; i < CURVE_CAP / 2; i++) a->curve[i] = a->curve[2 * i + 1];
            a->ncurve = CURVE_CAP / 2;
            a->curve_every *= 2;
        }
        uint32_t w = 0, g = 0;
        double ret = 0;
        for (uint32_t i = 0; i < a->r_n; i++) {
            w += a->r_won[i];
            if (a->r_won[i]) g += a->r_rows[i];
            ret += a->r_ret[i];
        }
        nb_learn_point p;
        p.episode = a->episodes;
        p.win_rate = (float)w / (float)a->r_n;
        p.avg_guesses = w ? (float)g / (float)w : 0;
        p.avg_return = (float)(ret / a->r_n);
        a->curve[a->ncurve++] = p;
        a->curve_next = a->episodes + a->curve_every;
    }
}

static void run_batch(agent_t *a) {
    snap_t *s = (snap_t *)nb_xmalloc(sizeof(snap_t));
    traj_t *t = (traj_t *)nb_xmalloc(sizeof(traj_t));
    accum_t *acc = (accum_t *)nb_xcalloc(1, sizeof(accum_t));
    double baseline[NB_MAX_ROWS];
    int member = -1;
    uint32_t gen = 0;

    lk_lock(&a->lock);
    s->c = a->c;
    memcpy(s->w, a->w, sizeof(float) * (size_t)a->nw);
    memcpy(s->ucb_n, a->ucb_n, sizeof(s->ucb_n));
    memcpy(s->ucb_s, a->ucb_s, sizeof(s->ucb_s));
    memcpy(baseline, a->baseline, sizeof(baseline));
    s->eps = epsilon_at(&a->c, a->episodes);
    s->greedy = 0;
    uint64_t rng = a->c.seed ^ ((a->batches + 1) * 0x9E3779B97F4A7C15ULL);
    a->batches++;
    if (a->c.algo == NB_LEARN_CEM) {
        gen = a->gen;
        if (a->pop_next < a->c.population) member = a->pop_next++;
        else { /* 全部发出但未收齐：补评一个评估次数最少的个体 */
            member = 0;
            for (int m = 1; m < a->c.population; m++)
                if (a->pop_cnt[m] < a->pop_cnt[member]) member = m;
        }
        memcpy(s->w, a->pop[member], sizeof(float) * F);
    }
    lk_unlock(&a->lock);

    const nb_learn_config *c = &s->c;
    int nw = param_count(c);
    int games = c->algo == NB_LEARN_CEM ? c->cem_games : c->batch;
    env_t v;
    env_init(&v, a->d, c);
    nb_learn_episode *eps = (nb_learn_episode *)nb_xmalloc((size_t)games * sizeof(nb_learn_episode));
    double ret_sum = 0;
    for (int gi = 0; gi < games; gi++) {
        uint32_t answer = nb_rand_below(&rng, a->d->n);
        play_episode(s, &v, answer, &rng, t, &eps[gi]);
        ret_sum += t->ret;
        /* 回报 G_t */
        float G[NB_MAX_ROWS];
        float run = 0;
        for (int r = t->rows - 1; r >= 0; r--) {
            run = t->r[r] + c->gamma * run;
            G[r] = run;
        }
        if (c->algo == NB_LEARN_QLEARN) {
            for (int r = 0; r < t->rows; r++) {
                float target = t->r[r] + (r + 1 < t->rows ? c->gamma * t->qnext_max[r] : 0);
                float delta = clampf(target - t->q[r], -20, 20);
                for (int i = 0; i < F; i++) acc->g[i] += delta * t->x[r][i];
            }
        } else if (c->algo == NB_LEARN_REINFORCE) {
            for (int r = 0; r < t->rows; r++) {
                float adv = clampf(G[r] - (float)baseline[r], -30, 30);
                for (int k = 0; k < nw; k++) acc->g[k] += adv * t->glogp[r][k];
                acc->base_sum[r] += G[r];
                acc->base_cnt[r]++;
            }
        } else if (c->algo == NB_LEARN_UCB) {
            for (int r = 0; r < t->rows; r++) {
                acc->ucb_n[t->phase[r]][t->expert[r]] += 1;
                acc->ucb_s[t->phase[r]][t->expert[r]] += G[r];
            }
        }
    }
    env_free(&v);

    lk_lock(&a->lock);
    if (c->algo == NB_LEARN_QLEARN || c->algo == NB_LEARN_REINFORCE) {
        /* 防止梯度爆炸：按范数裁剪 */
        double norm = 0;
        for (int k = 0; k < nw; k++) norm += (double)acc->g[k] * acc->g[k];
        norm = sqrt(norm) / games;
        double scale = c->lr / games * (norm > 10 ? 10 / norm : 1);
        for (int k = 0; k < nw; k++) {
            float nv = a->w[k] + (float)(scale * acc->g[k]);
            if (isfinite(nv)) a->w[k] = clampf(nv, -50, 50);
        }
        if (c->algo == NB_LEARN_REINFORCE)
            for (int r = 0; r < NB_MAX_ROWS; r++)
                if (acc->base_cnt[r])
                    a->baseline[r] = 0.9 * a->baseline[r] + 0.1 * acc->base_sum[r] / acc->base_cnt[r];
        a->updates++;
    } else if (c->algo == NB_LEARN_UCB) {
        for (int p = 0; p < PHASES; p++)
            for (int e = 0; e < E; e++) {
                a->ucb_n[p][e] += acc->ucb_n[p][e];
                a->ucb_s[p][e] += acc->ucb_s[p][e];
            }
        a->updates++;
    } else if (c->algo == NB_LEARN_CEM && gen == a->gen && member >= 0) {
        a->pop_sum[member] += ret_sum / games;
        a->pop_cnt[member]++;
        int done = 1;
        for (int m = 0; m < a->c.population; m++)
            if (!a->pop_cnt[m]) done = 0;
        if (done) {
            int P = a->c.population, idx[MAX_POP];
            double sc[MAX_POP];
            for (int m = 0; m < P; m++) {
                idx[m] = m;
                sc[m] = a->pop_sum[m] / a->pop_cnt[m];
            }
            for (int i = 1; i < P; i++) /* 插入排序，按得分降序 */
                for (int j = i; j > 0 && sc[idx[j]] > sc[idx[j - 1]]; j--) {
                    int tmp = idx[j];
                    idx[j] = idx[j - 1];
                    idx[j - 1] = tmp;
                }
            int el = a->c.elite;
            for (int i = 0; i < F; i++) {
                double m = 0, var = 0;
                for (int k = 0; k < el; k++) m += a->pop[idx[k]][i];
                m /= el;
                for (int k = 0; k < el; k++) var += (a->pop[idx[k]][i] - m) * (a->pop[idx[k]][i] - m);
                var /= el;
                a->mu[i] = (float)m;
                /* 加噪声防止过早收敛 */
                a->sd[i] = (float)sqrt(var) + a->c.cem_sigma * 0.05f / (1.0f + 0.1f * (float)a->gen);
            }
            memcpy(a->w, a->mu, sizeof(float) * F);
            a->gen++;
            a->updates++;
            cem_new_generation(a);
        }
    }
    for (int gi = 0; gi < games; gi++) {
        record_stats(a, &eps[gi]);
        eps[gi].episode = a->episodes;
    }
    a->latest = eps[games - 1];
    a->has_latest = 1;
    double now = nb_now_ms();
    if (now - a->sp_t0 >= 1000) {
        a->speed = (double)(a->episodes - a->sp_e0) * 1000.0 / (now - a->sp_t0);
        a->sp_t0 = now;
        a->sp_e0 = a->episodes;
    }
    lk_unlock(&a->lock);
    free(eps);
    free(acc);
    free(t);
    free(s);
}

/* ---------------------------------------------------------------- 训练池 */

typedef struct {
    nb_learn_pool *p;
    int tid;
} warg_t;

static void worker(nb_learn_pool *p, int tid) {
    lk_lock(&p->m);
    for (;;) {
        if (p->quit || tid >= p->target) break;
        agent_t *pick = NULL;
        for (int k = 0; k < MAX_AGENTS; k++) {
            int i = (p->rr + k) % MAX_AGENTS;
            agent_t *a = p->ag[i];
            if (a && a->running && !a->removed) {
                pick = a;
                p->rr = (i + 1) % MAX_AGENTS;
                break;
            }
        }
        if (!pick) {
            cv_wait(&p->cv, &p->m);
            continue;
        }
        pick->busy++;
        lk_unlock(&p->m);
        run_batch(pick);
        lk_lock(&p->m);
        pick->busy--;
        cv_bcast(&p->cv);
    }
    p->alive[tid] = 0;
    p->live--;
    cv_bcast(&p->cv);
    lk_unlock(&p->m);
}

#ifdef _WIN32
static DWORD WINAPI worker_main(LPVOID arg) {
    warg_t w = *(warg_t *)arg;
    free(arg);
    worker(w.p, w.tid);
    return 0;
}
#else
static void *worker_main(void *arg) {
    warg_t w = *(warg_t *)arg;
    free(arg);
    worker(w.p, w.tid);
    return NULL;
}
#endif

/* 调用者持有池锁 */
static void spawn_missing(nb_learn_pool *p) {
    for (int tid = 0; tid < p->target; tid++) {
        if (p->alive[tid]) continue;
        warg_t *w = (warg_t *)nb_xmalloc(sizeof(warg_t));
        w->p = p;
        w->tid = tid;
#ifdef _WIN32
        HANDLE h = CreateThread(NULL, 0, worker_main, w, 0, NULL);
        if (!h) {
            free(w);
            break;
        }
        CloseHandle(h);
#else
        pthread_t th;
        if (pthread_create(&th, NULL, worker_main, w) != 0) {
            free(w);
            break;
        }
        pthread_detach(th);
#endif
        p->alive[tid] = 1;
        p->live++;
    }
}

static int clamp_threads(int t) {
    int mx = nb_default_threads();
    if (mx > MAX_THREADS) mx = MAX_THREADS; /* alive[] 等按 MAX_THREADS 分配 */
    return t < 1 ? 1 : t > mx ? mx : t;
}

nb_learn_pool *nb_learn_pool_new(int threads) {
    nb_learn_pool *p = (nb_learn_pool *)nb_xcalloc(1, sizeof(nb_learn_pool));
    lk_init(&p->m);
    cv_init(&p->cv);
    p->next_id = 1;
    lk_lock(&p->m);
    p->target = clamp_threads(threads);
    spawn_missing(p);
    lk_unlock(&p->m);
    return p;
}

void nb_learn_pool_set_threads(nb_learn_pool *p, int threads) {
    if (!p) return;
    lk_lock(&p->m);
    p->target = clamp_threads(threads);
    spawn_missing(p);
    cv_bcast(&p->cv);
    lk_unlock(&p->m);
}

int nb_learn_pool_threads(const nb_learn_pool *p) { return p ? p->target : 0; }

static void agent_free(agent_t *a) {
    lk_destroy(&a->lock);
    free(a->curve);
    free(a);
}

void nb_learn_pool_free(nb_learn_pool *p) {
    if (!p) return;
    lk_lock(&p->m);
    p->quit = 1;
    cv_bcast(&p->cv);
    while (p->live > 0) cv_wait(&p->cv, &p->m);
    lk_unlock(&p->m);
    for (int i = 0; i < MAX_AGENTS; i++)
        if (p->ag[i]) agent_free(p->ag[i]);
    cv_destroy(&p->cv);
    lk_destroy(&p->m);
    free(p);
}

static agent_t *find(nb_learn_pool *p, int id) {
    for (int i = 0; i < MAX_AGENTS; i++)
        if (p->ag[i] && p->ag[i]->id == id && !p->ag[i]->removed) return p->ag[i];
    return NULL;
}

static int insert(nb_learn_pool *p, agent_t *a) {
    lk_lock(&p->m);
    int slot = -1;
    for (int i = 0; i < MAX_AGENTS; i++)
        if (!p->ag[i]) {
            slot = i;
            break;
        }
    if (slot < 0) {
        lk_unlock(&p->m);
        return -1;
    }
    a->id = p->next_id++;
    p->ag[slot] = a;
    lk_unlock(&p->m);
    return a->id;
}

static agent_t *agent_new(const nb_dict *d, const nb_learn_config *c, const char *name) {
    agent_t *a = (agent_t *)nb_xcalloc(1, sizeof(agent_t));
    a->d = d;
    a->c = *c;
    lk_init(&a->lock);
    snprintf(a->name, sizeof a->name, "%s", name ? name : nb_learn_algo_title(c->algo));
    agent_zero(a);
    return a;
}

int nb_learn_add(nb_learn_pool *p, const nb_dict *d, const nb_learn_config *cfg, const char *name) {
    if (!p || !d || !cfg) return -NB_E_ARG;
    nb_learn_config c = *cfg;
    if (nb_learn_validate(&c) != NB_OK || c.len != d->len) return -NB_E_ARG;
    agent_t *a = agent_new(d, &c, name);
    int id = insert(p, a);
    if (id < 0) agent_free(a);
    return id;
}

int nb_learn_remove(nb_learn_pool *p, int id) {
    if (!p) return NB_E_ARG;
    lk_lock(&p->m);
    agent_t *a = find(p, id);
    if (!a) {
        lk_unlock(&p->m);
        return NB_E_ARG;
    }
    a->removed = 1;
    a->running = 0;
    while (a->busy > 0) cv_wait(&p->cv, &p->m);
    for (int i = 0; i < MAX_AGENTS; i++)
        if (p->ag[i] == a) p->ag[i] = NULL;
    lk_unlock(&p->m);
    agent_free(a);
    return NB_OK;
}

int nb_learn_run(nb_learn_pool *p, int id, int on) {
    if (!p) return NB_E_ARG;
    lk_lock(&p->m);
    agent_t *a = find(p, id);
    if (!a) {
        lk_unlock(&p->m);
        return NB_E_ARG;
    }
    a->running = on != 0;
    cv_bcast(&p->cv);
    lk_unlock(&p->m);
    lk_lock(&a->lock);
    a->sp_t0 = nb_now_ms();
    a->sp_e0 = a->episodes;
    if (!on) a->speed = 0;
    lk_unlock(&a->lock);
    return NB_OK;
}

/* 在池锁下查找并占用学习器，防止被并发删除。 */
static agent_t *acquire(nb_learn_pool *p, int id) {
    if (!p) return NULL;
    lk_lock(&p->m);
    agent_t *a = find(p, id);
    if (a) a->busy++;
    lk_unlock(&p->m);
    return a;
}

static void release(nb_learn_pool *p, agent_t *a) {
    lk_lock(&p->m);
    a->busy--;
    cv_bcast(&p->cv);
    lk_unlock(&p->m);
}

int nb_learn_reset(nb_learn_pool *p, int id) {
    agent_t *a = acquire(p, id);
    if (!a) return NB_E_ARG;
    lk_lock(&a->lock);
    agent_zero(a);
    lk_unlock(&a->lock);
    release(p, a);
    return NB_OK;
}

int nb_learn_config_get(nb_learn_pool *p, int id, nb_learn_config *c) {
    agent_t *a = acquire(p, id);
    if (!a) return NB_E_ARG;
    *c = a->c;
    release(p, a);
    return NB_OK;
}

int nb_learn_stats_get(nb_learn_pool *p, int id, nb_learn_stats *s) {
    agent_t *a = acquire(p, id);
    if (!a) return NB_E_ARG;
    memset(s, 0, sizeof(*s));
    lk_lock(&p->m);
    s->running = a->running;
    lk_unlock(&p->m);
    lk_lock(&a->lock);
    s->episodes = a->episodes;
    s->wins = a->wins;
    double now = nb_now_ms();
    s->eps_per_sec = s->running ? a->speed : 0;
    if (s->running && a->speed == 0 && now - a->sp_t0 > 200)
        s->eps_per_sec = (double)(a->episodes - a->sp_e0) * 1000.0 / (now - a->sp_t0);
    uint32_t w = 0, g = 0;
    double ret = 0;
    for (uint32_t i = 0; i < a->r_n; i++) {
        w += a->r_won[i];
        if (a->r_won[i]) g += a->r_rows[i];
        ret += a->r_ret[i];
    }
    s->window = a->r_n;
    s->win_rate = a->r_n ? (double)w / a->r_n : 0;
    s->avg_guesses = w ? (double)g / w : 0;
    s->avg_return = a->r_n ? ret / a->r_n : 0;
    s->epsilon = epsilon_at(&a->c, a->episodes);
    s->updates = a->updates;
    lk_unlock(&a->lock);
    release(p, a);
    return NB_OK;
}

int nb_learn_curve(nb_learn_pool *p, int id, nb_learn_point *out, int max) {
    agent_t *a = acquire(p, id);
    if (!a) return -1;
    lk_lock(&a->lock);
    int n = a->ncurve, k = 0;
    if (max > 0 && n > 0) {
        if (n <= max) {
            memcpy(out, a->curve, (size_t)n * sizeof(nb_learn_point));
            k = n;
        } else {
            for (k = 0; k < max; k++) out[k] = a->curve[(size_t)k * (size_t)(n - 1) / (size_t)(max - 1 > 0 ? max - 1 : 1)];
        }
    }
    lk_unlock(&a->lock);
    release(p, a);
    return k;
}

int nb_learn_latest(nb_learn_pool *p, int id, nb_learn_episode *e) {
    agent_t *a = acquire(p, id);
    if (!a) return NB_E_ARG;
    lk_lock(&a->lock);
    int ok = a->has_latest;
    if (ok) *e = a->latest;
    lk_unlock(&a->lock);
    release(p, a);
    return ok ? NB_OK : NB_E_ARG;
}

static void greedy_snap(agent_t *a, snap_t *s) {
    lk_lock(&a->lock);
    s->c = a->c;
    memcpy(s->w, a->w, sizeof(float) * (size_t)a->nw);
    memcpy(s->ucb_n, a->ucb_n, sizeof(s->ucb_n));
    memcpy(s->ucb_s, a->ucb_s, sizeof(s->ucb_s));
    lk_unlock(&a->lock);
    s->eps = 0;
    s->greedy = 1;
}

int nb_learn_play(nb_learn_pool *p, int id, uint32_t answer, uint64_t seed, nb_learn_episode *e) {
    agent_t *a = acquire(p, id);
    if (!a) return NB_E_ARG;
    if (answer >= a->d->n) {
        release(p, a);
        return NB_E_ARG;
    }
    snap_t *s = (snap_t *)nb_xmalloc(sizeof(snap_t));
    greedy_snap(a, s);
    env_t v;
    env_init(&v, a->d, &s->c);
    uint64_t rng = seed;
    play_episode(s, &v, answer, &rng, NULL, e);
    env_free(&v);
    free(s);
    release(p, a);
    return NB_OK;
}

uint32_t nb_learn_suggest(nb_learn_pool *p, int id, const uint8_t (*guess)[NB_MAX_LEN], const nb_fb *fb, int rows,
                          uint64_t seed) {
    agent_t *a = acquire(p, id);
    if (!a) return UINT32_MAX;
    snap_t *s = (snap_t *)nb_xmalloc(sizeof(snap_t));
    greedy_snap(a, s);
    env_t v;
    env_init(&v, a->d, &s->c);
    env_reset(&v);
    for (int r = 0; r < rows && r < NB_MAX_ROWS; r++) {
        v.n = nb_filter(a->d, guess[r], fb[r], v.cands, v.n, s->c.commutative);
        v.rows++;
    }
    uint32_t g = UINT32_MAX;
    if (v.n > 0) {
        uint64_t rng = seed;
        float pi[NB_LEARN_MAX_ACTIONS];
        env_actions(&v, &rng);
        choice_t ch = choose(s, &v, &rng, pi);
        g = v.act[ch.a];
    }
    env_free(&v);
    free(s);
    release(p, a);
    return g;
}

/* ---------------------------------------------------------------- 存取 */

static const char MAGIC[8] = {'N', 'B', 'L', 'R', 'N', '1', 0, 0};

int nb_learn_save(nb_learn_pool *p, int id, const char *path) {
    agent_t *a = acquire(p, id);
    if (!a || !path) {
        if (a) release(p, a);
        return NB_E_ARG;
    }
    size_t plen = strlen(path);
    char *tmp = (char *)nb_xmalloc(plen + 16);
    snprintf(tmp, plen + 16, "%s.partial", path);
    FILE *f = fopen(tmp, "wb");
    int rc = NB_E_IO;
    if (f) {
        lk_lock(&a->lock);
        uint32_t cs = (uint32_t)sizeof(nb_learn_config), nw = (uint32_t)a->nw;
        int ok = fwrite(MAGIC, 1, 8, f) == 8 && fwrite(&cs, 4, 1, f) == 1 && fwrite(&a->c, cs, 1, f) == 1 &&
                 fwrite(&nw, 4, 1, f) == 1 && fwrite(a->w, sizeof(float), nw, f) == nw &&
                 fwrite(a->mu, sizeof(float), F, f) == F && fwrite(a->sd, sizeof(float), F, f) == F &&
                 fwrite(a->ucb_n, sizeof(a->ucb_n), 1, f) == 1 && fwrite(a->ucb_s, sizeof(a->ucb_s), 1, f) == 1 &&
                 fwrite(a->baseline, sizeof(a->baseline), 1, f) == 1 && fwrite(&a->episodes, 8, 1, f) == 1 &&
                 fwrite(&a->wins, 8, 1, f) == 1;
        lk_unlock(&a->lock);
        if (fclose(f) != 0) ok = 0;
        if (ok && rename(tmp, path) == 0) rc = NB_OK;
        else remove(tmp);
    }
    free(tmp);
    release(p, a);
    return rc;
}

static int read_header(FILE *f, nb_learn_config *c) {
    char m[8];
    uint32_t cs;
    if (fread(m, 1, 8, f) != 8 || memcmp(m, MAGIC, 8) != 0) return NB_E_FORMAT;
    if (fread(&cs, 4, 1, f) != 1 || cs != sizeof(nb_learn_config)) return NB_E_FORMAT;
    if (fread(c, cs, 1, f) != 1) return NB_E_FORMAT;
    nb_learn_config chk = *c;
    if (nb_learn_validate(&chk) != NB_OK) return NB_E_FORMAT;
    *c = chk;
    return NB_OK;
}

int nb_learn_peek(const char *path, nb_learn_config *c) {
    FILE *f = path ? fopen(path, "rb") : NULL;
    if (!f) return NB_E_IO;
    int rc = read_header(f, c);
    fclose(f);
    return rc;
}

int nb_learn_load(nb_learn_pool *p, const nb_dict *d, const char *path, const char *name) {
    if (!p || !d || !path) return -NB_E_ARG;
    FILE *f = fopen(path, "rb");
    if (!f) return -NB_E_IO;
    nb_learn_config c;
    int rc = read_header(f, &c);
    if (rc != NB_OK || c.len != d->len) {
        fclose(f);
        return rc != NB_OK ? -rc : -NB_E_ARG;
    }
    agent_t *a = agent_new(d, &c, name);
    uint32_t nw;
    int ok = fread(&nw, 4, 1, f) == 1 && (int)nw == a->nw && fread(a->w, sizeof(float), nw, f) == nw &&
             fread(a->mu, sizeof(float), F, f) == F && fread(a->sd, sizeof(float), F, f) == F &&
             fread(a->ucb_n, sizeof(a->ucb_n), 1, f) == 1 && fread(a->ucb_s, sizeof(a->ucb_s), 1, f) == 1 &&
             fread(a->baseline, sizeof(a->baseline), 1, f) == 1 && fread(&a->episodes, 8, 1, f) == 1 &&
             fread(&a->wins, 8, 1, f) == 1;
    fclose(f);
    for (uint32_t k = 0; ok && k < nw; k++)
        if (!isfinite(a->w[k])) ok = 0;
    if (!ok) {
        agent_free(a);
        return -NB_E_FORMAT;
    }
    cem_new_generation(a);
    a->sp_e0 = a->episodes;
    a->curve_next = a->episodes + a->curve_every;
    int id = insert(p, a);
    if (id < 0) agent_free(a);
    return id;
}
