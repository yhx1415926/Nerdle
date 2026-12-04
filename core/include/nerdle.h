/*
 * libnerdle — Nerdle 规则、题库枚举、反馈、求解器与对局的 C11 核心。
 *
 * 终端版直接链接本库；macOS 通过 SwiftPM 模块 CNerdle（core/include/module.modulemap）引用；
 * Python（ml/）通过共享库 + ctypes 调用。三处共用同一份实现，结果逐位一致。
 *
 * 约定
 *   - 符号编码：'0'..'9' → 0..9，'+' → 10，'-' → 11，'*' → 12，'/' → 13，'=' → 14。
 *   - 等式长度 len 取 NB_MIN_LEN..NB_MAX_LEN；本地游戏默认 10，Classic 为 8。
 *   - 反馈为三进制整数：第 i 位（权 3^i）是位置 i 的颜色，0 黑（不存在）、1 紫（位置不对）、2 绿。
 *     全绿 = 3^len − 1。
 *   - 题库按符号字典序排序；“等式编号”即其在题库中的下标（uint32）。
 *   - 所有字符串均为 UTF-8；错误信息为中文。
 *
 * 线程安全：nb_dict 构建后只读，可在多线程间共享；nb_solver / nb_game 不可跨线程共享。
 */
#ifndef NERDLE_H
#define NERDLE_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define NB_MIN_LEN 5
#define NB_MAX_LEN 10
#define NB_SYMBOLS 15
#define NB_MAX_ROWS 10
#define NB_DEFAULT_ROWS 6
#define NB_MAX_PATTERNS 59049 /* 3^10 */

enum {
    NB_SYM_PLUS = 10,
    NB_SYM_MINUS = 11,
    NB_SYM_TIMES = 12,
    NB_SYM_DIVIDE = 13,
    NB_SYM_EQUALS = 14
};

enum { NB_BLACK = 0, NB_PURPLE = 1, NB_GREEN = 2 };

typedef uint64_t nb_eq; /* 每符号 4 bit，位置 0 在最高有效的 4 bit，数值序 = 字典序 */
typedef uint16_t nb_fb; /* 反馈图案 */

/* ---------------------------------------------------------------- 符号与编码 */

int nb_sym_from_char(char c);  /* 未知字符返回 -1；接受 × ÷ 以外的 ASCII 别名 x X : */
char nb_char_from_sym(int sym);
const char *nb_sym_display(int sym); /* 显示用：× ÷ − 等 UTF-8 */
int nb_pow3(int len);
nb_fb nb_fb_win(int len);

/* 字符串 → 符号数组（不做语义校验）。成功返回 len，失败返回 -1。接受 UTF-8 的 × ÷ −。 */
int nb_parse_syms(const char *s, uint8_t *syms, int max_len);
void nb_format_syms(const uint8_t *syms, int len, char *out); /* out 至少 len+1 字节，ASCII */
nb_eq nb_pack(const uint8_t *syms, int len);
void nb_unpack(nb_eq e, int len, uint8_t *syms);

/* 反馈 */
nb_fb nb_feedback(const uint8_t *guess, const uint8_t *answer, int len);
void nb_fb_decode(nb_fb fb, int len, uint8_t *colors);
nb_fb nb_fb_encode(const uint8_t *colors, int len);
/* 解析颜色串：g/G/2 绿，p/P/y/Y/1 紫，b/B/x/X/0/. 黑。len 必须为 5–10；失败不改写 out。 */
int nb_fb_parse(const char *s, int len, nb_fb *out);
void nb_fb_format(nb_fb fb, int len, char *out); /* 输出 'g' 'p' 'b'，out 至少 len+1 */

/* ---------------------------------------------------------------- 规则 */

/* 规则开关（默认 0 = 本项目规则：无前导零、无单独 0、右侧为非负整数） */
enum {
    NB_RULE_ALLOW_LONE_ZERO = 1u << 0, /* 左侧允许单独的 0（放宽规则，供后备使用） */
};

enum {
    NB_OK = 0,
    NB_E_LENGTH,
    NB_E_CHAR,
    NB_E_NO_EQUALS,
    NB_E_MULTI_EQUALS,
    NB_E_SYNTAX,
    NB_E_NO_OPERATOR,
    NB_E_LEADING_ZERO,
    NB_E_LONE_ZERO,
    NB_E_RHS,
    NB_E_DIV_ZERO,
    NB_E_NOT_EQUAL,
    NB_E_NOT_IN_DICT,
    NB_E_GAME_OVER,
    NB_E_IO,
    NB_E_FORMAT,
    NB_E_ARG,
    NB_E_CANCELLED,
    NB_E_COUNT
};
const char *nb_strerror(int code);

/* 校验符号数组是否为合法等式；value_num/value_den 可为 NULL，返回左侧值（约分后）。 */
int nb_check(const uint8_t *syms, int len, unsigned rules, int64_t *value_num, int64_t *value_den);
int nb_check_str(const char *s, int len, unsigned rules);

/* 交换律规范式：项（带 +/−）可重排，项内乘因子与除因子各自可重排。规范式本身也是合法等式。
 * 输入须为合法等式；返回 0 成功。 */
int nb_canonical(const uint8_t *syms, int len, uint8_t *out);
int nb_equivalent(const uint8_t *a, const uint8_t *b, int len);

/* ---------------------------------------------------------------- 约束生成（E9） */

typedef struct {
    int len;
    uint16_t allowed[NB_MAX_LEN];   /* 每个位置允许的符号位掩码（bit s） */
    uint8_t min_count[NB_SYMBOLS];  /* 每个符号最少出现次数 */
    uint8_t max_count[NB_SYMBOLS];  /* 最多出现次数 */
} nb_constraints;

void nb_constraints_init(nb_constraints *c, int len);
/* 把一次 (猜测, 反馈) 并入约束；该约束与“反馈完全一致”严格等价。 */
void nb_constraints_add(nb_constraints *c, const uint8_t *guess, nb_fb fb);
int nb_constraints_match(const nb_constraints *c, const uint8_t *syms);

/* 枚举所有满足规则（与可选约束）的等式，每找到一个调用 cb；cb 返回非 0 则提前停止。
 * 返回找到的数量。不需要题库。 */
typedef int (*nb_emit_fn)(void *ctx, const uint8_t *syms, int len);
size_t nb_generate(int len, unsigned rules, const nb_constraints *c, nb_emit_fn cb, void *ctx);

/* ---------------------------------------------------------------- 题库 */

typedef struct nb_dict nb_dict;

nb_dict *nb_dict_build(int len, unsigned rules, int threads); /* 枚举、排序、计算等价类 */
void nb_dict_free(nb_dict *d);
int nb_dict_len(const nb_dict *d);
unsigned nb_dict_rules(const nb_dict *d);
uint32_t nb_dict_size(const nb_dict *d);
const uint8_t *nb_dict_syms(const nb_dict *d, uint32_t i); /* len 个符号 */
nb_eq nb_dict_packed(const nb_dict *d, uint32_t i);
int64_t nb_dict_find(const nb_dict *d, const uint8_t *syms); /* 不存在返回 -1 */
uint32_t nb_dict_class(const nb_dict *d, uint32_t i);       /* 等价类代表的编号 */
uint32_t nb_dict_class_count(const nb_dict *d);
uint32_t nb_dict_class_rep(const nb_dict *d, uint32_t k);   /* 第 k 个等价类的代表 */
uint32_t nb_dict_class_members(const nb_dict *d, uint32_t rep, const uint32_t **members);
uint64_t nb_dict_hash(const nb_dict *d); /* 题库指纹，用于校验开局库/模型 */

/* ---------------------------------------------------------------- 随机数与出题 */

uint64_t nb_splitmix64(uint64_t *state);
uint32_t nb_rand_below(uint64_t *state, uint32_t n);

enum { NB_DIFF_ANY = 0, NB_DIFF_EASY, NB_DIFF_NORMAL, NB_DIFF_HARD };
int nb_difficulty(const uint8_t *syms, int len); /* 结构难度分档 1..3 */

/* 按等价类均匀抽题，再在类内确定性地挑一个成员。 */
uint32_t nb_pick_random(const nb_dict *d, uint64_t *rng, int difficulty);
uint32_t nb_pick_daily(const nb_dict *d, int year, int month, int day);

/* 分享码：NB- 加 10 个 base32 字符，含长度与校验位。 */
int nb_share_encode(const uint8_t *syms, int len, char out[16]);
int nb_share_decode(const char *code, uint8_t *syms, int *len);

/* ---------------------------------------------------------------- 统计工具 */

/* 把候选集按猜测 g 的反馈分桶，hist 长度至少 3^len。commutative 时与 g 等价的答案计入全绿桶。
 * 返回不同桶的数量。 */
uint32_t nb_partition(const nb_dict *d, uint32_t guess, const uint32_t *cands, uint32_t n,
                      int commutative, uint32_t *hist);

typedef struct {
    double entropy;        /* 期望信息量（bit） */
    double p_win;          /* 本步直接猜中的概率 */
    double expected_rest;  /* 猜后期望剩余候选数（不含胜利） */
    double expected_guesses; /* E4：1 + Σ_{非胜利桶} p_b·f(|S_b|)，含本次猜测 */
    uint32_t max_bucket;
    uint32_t buckets;
} nb_guess_stats;

nb_guess_stats nb_guess_eval(const nb_dict *d, uint32_t guess, const uint32_t *cands, uint32_t n,
                             int commutative);

/* 过滤：保留与 (guess, fb) 一致的候选，就地写入 cands，返回新数量。 */
uint32_t nb_filter(const nb_dict *d, const uint8_t *guess, nb_fb fb, uint32_t *cands, uint32_t n,
                   int commutative);

/* ---------------------------------------------------------------- 模型（ML 导出） */

#define NB_FEATURES 48      /* 局面特征维数 */
#define NB_ACTION_FEATURES 12 /* 猜测（动作）特征维数 */

typedef struct nb_mlp nb_mlp;
nb_mlp *nb_mlp_load(const char *path);
nb_mlp *nb_mlp_from_memory(const void *data, size_t size);
void nb_mlp_free(nb_mlp *m);
int nb_mlp_inputs(const nb_mlp *m);
float nb_mlp_eval(const nb_mlp *m, const float *x);

/* 局面特征 φ(S)：Python 训练与 C 推理共用同一实现。返回 NB_FEATURES。 */
int nb_features(const nb_dict *d, const uint32_t *cands, uint32_t n, int rows_used, float *out);

/* f(H) 曲线：剩余候选数 → 期望还需猜测次数（含最后一次）。分段线性，按 log2(n) 插值。 */
typedef struct {
    int points;
    float x[64]; /* log2(n) */
    float y[64];
} nb_curve;
void nb_curve_default(nb_curve *c);
int nb_curve_load(nb_curve *c, const char *path);
float nb_curve_eval(const nb_curve *c, double n);

/* ---------------------------------------------------------------- 开局库 */

typedef struct nb_book nb_book;
nb_book *nb_book_load(const char *path, const nb_dict *d);
void nb_book_free(nb_book *b);
int nb_book_save(const nb_book *b, const char *path);
/* history 为已走的 (猜测编号, 反馈)；命中返回 1 并写 *guess。 */
int nb_book_lookup(const nb_book *b, const uint32_t *guesses, const nb_fb *fbs, int rows, uint32_t *guess);
uint32_t nb_book_first(const nb_book *b);

/* ---------------------------------------------------------------- 求解器 */

typedef enum {
    NB_STRAT_RANDOM = 0,   /* E1 随机挑一致候选 */
    NB_STRAT_FREQ,         /* E2 位置频率启发 */
    NB_STRAT_ENTROPY,      /* E3 最大熵（猜测池：全部/探测池 + 候选） */
    NB_STRAT_ENTROPY_HARD, /* E3' 最大熵，只在候选中选 */
    NB_STRAT_EXPECTED,     /* E4 期望步数（3b1b v2） */
    NB_STRAT_LOOKAHEAD,    /* E5 两步前瞻 */
    NB_STRAT_MINIMAX,      /* E8 最大桶最小 */
    NB_STRAT_VALUE,        /* ML-2 价值网络 */
    NB_STRAT_POLICY,       /* ML-3 策略网络 */
    NB_STRAT_COUNT
} nb_strategy;

const char *nb_strategy_name(nb_strategy s);  /* 短名，如 "entropy" */
const char *nb_strategy_title(nb_strategy s); /* 中文名 */
int nb_strategy_from_name(const char *name);  /* 未知返回 -1 */

typedef struct {
    int threads;          /* 0 = 自动 */
    int commutative;      /* 交换律等价判胜 */
    int max_rows;
    uint64_t seed;
    uint32_t pool_size;   /* 探测猜测池大小（0 = 全部题库） */
    uint32_t sample_size; /* 候选多于此值时先抽样估计（0 = 不抽样） */
    uint32_t refine_top;  /* 抽样后精确重算的前 k 个 */
    uint32_t lookahead_k; /* E5 展开的猜测数 */
    uint32_t endgame;     /* 候选不超过此值时精确求解（0 = 关闭） */
    uint32_t top_k;       /* ML 策略考虑的前 k 个猜测 */
    const nb_book *book;  /* 可为 NULL */
    int book_moves;       /* 1：走开局库里的第 1、2 手；0：只用它的探测池 */
    const nb_mlp *value;  /* ML-2 */
    const nb_mlp *policy; /* ML-3 */
    const nb_curve *curve;/* E4 用；NULL 用默认曲线 */
} nb_solver_opts;

void nb_solver_opts_default(nb_solver_opts *o, int len);

typedef struct {
    uint32_t guess;        /* 题库编号 */
    double score;          /* 策略自身的分数（越大越好） */
    nb_guess_stats stats;
    int is_candidate;
} nb_suggestion;

typedef struct nb_solver nb_solver;

nb_solver *nb_solver_new(const nb_dict *d, nb_strategy s, const nb_solver_opts *o);
void nb_solver_free(nb_solver *s);
void nb_solver_reset(nb_solver *s);
void nb_solver_seed(nb_solver *s, uint64_t seed); /* 重设随机数（基准中每题独立、可复现） */
nb_strategy nb_solver_strategy(const nb_solver *s);
/* 当前候选、交换律设置及 f 曲线下的统计，与策略实际评分保持一致。 */
nb_guess_stats nb_solver_eval(nb_solver *s, uint32_t guess);
/* 记录一步。guess 为题库编号。返回剩余候选数。 */
uint32_t nb_solver_apply(nb_solver *s, uint32_t guess, nb_fb fb);
/* 记录一步（猜测不在题库中时使用，如放宽规则）。 */
uint32_t nb_solver_apply_syms(nb_solver *s, const uint8_t *guess, nb_fb fb);
uint32_t nb_solver_candidates(const nb_solver *s, const uint32_t **ids);
int nb_solver_rows(const nb_solver *s);
/* 给出最多 k 条按评分排序的建议。choose 会优先考虑开局库、残局和最后机会，可能选择不同的首条。 */
int nb_solver_suggest(nb_solver *s, nb_suggestion *out, int k);
/* 只要策略的选择（比 suggest 快：可走开局库、残局精确解）。 */
uint32_t nb_solver_choose(nb_solver *s);
/* 指定空盘面时 choose 返回的第一手（例如事先算好并缓存的结果），省去开局的整轮计算；开局库优先。 */
void nb_solver_set_root(nb_solver *s, uint32_t root);

/* 动作特征（ML-3 用），对候选猜测 g 在当前局面下计算。返回 NB_ACTION_FEATURES。 */
int nb_action_features(nb_solver *s, uint32_t guess, float *out);

/* ---------------------------------------------------------------- 对局 */

typedef struct {
    int len;
    int max_rows;
    int commutative;
    unsigned rules;
} nb_game_config;

typedef enum { NB_PLAYING = 0, NB_WON, NB_LOST } nb_game_state;

typedef struct {
    nb_game_config cfg;
    uint8_t answer[NB_MAX_LEN];
    int rows;
    uint8_t guess[NB_MAX_ROWS][NB_MAX_LEN];
    nb_fb fb[NB_MAX_ROWS];
    nb_game_state state;
    int won_commutative;           /* 以交换律等价判胜 */
    uint8_t key_color[NB_SYMBOLS]; /* 键盘颜色：0 未用，1 黑，2 紫，3 绿 */
} nb_game;

void nb_game_config_default(nb_game_config *c, int len);
int nb_game_start(nb_game *g, const nb_game_config *c, const uint8_t *answer);
/* 提交一次猜测；非法返回错误码且不消耗次数。 */
int nb_game_guess(nb_game *g, const uint8_t *syms, nb_fb *fb_out);

/* ---------------------------------------------------------------- 基准与回放 */

typedef struct {
    uint32_t games;
    double avg;
    int worst;
    uint32_t fails;          /* 超过 max_rows 未解出 */
    uint32_t hist[NB_MAX_ROWS + 2]; /* hist[k] = 第 k 步解出；hist[max_rows+1] = 失败 */
    double ms_per_game;
    double ms_per_move;
} nb_bench_result;

typedef void (*nb_progress_fn)(void *ctx, uint32_t done, uint32_t total);

/* 对 answers 中每道题完整对局（不受 max_rows 截断，记录真实步数）。 */
int nb_bench(const nb_dict *d, nb_strategy s, const nb_solver_opts *o, const uint32_t *answers, uint32_t n,
             nb_bench_result *out, uint32_t *steps_out, nb_progress_fn progress, void *ctx);
/* cancel 在调用线程检查；非零后各工作线程在下一次猜测前结束。取消返回 NB_E_CANCELLED。 */
typedef int (*nb_cancel_fn)(void *ctx);
int nb_bench_interruptible(const nb_dict *d, nb_strategy s, const nb_solver_opts *o,
             const uint32_t *answers, uint32_t n, nb_bench_result *out, uint32_t *steps_out,
             nb_progress_fn progress, void *ctx, nb_cancel_fn cancel);

/* 构建开局库：在 root_guesses 个猜测（0 = 全部）中挑第 1 手，前 probes 名作探测池，
 * 再用策略 strat 为第 1 手的每个反馈桶求第 2 手。耗时较长，progress 可为 NULL。 */
nb_book *nb_book_build(const nb_dict *d, nb_strategy strat, const nb_solver_opts *o, uint32_t root_guesses,
                       uint32_t probes, nb_progress_fn progress, void *ctx);

/* ---- 全量开局库的计算加速器（如 GPU），由调用方提供；core 本身只用 CPU。
 * sums：对答案集合 ids（n 个），求题库中每个猜测 g 的 out[g] = Σ_{非胜利桶} G[h]，
 * 再加上整桶同属一个等价类（且 h ≥ 2）时的修正 h·ONE − G[h]；comm 为 0 时没有等价类、也不把同类答案计入胜利桶。
 * G 为 2^-23 定标的整数表，至少有 n+2 项。成功返回 0；返回非 0 时该集合改用 CPU。 */
#define NB_EXHAUSTIVE_ONE 8388608LL
#define NB_ACCEL_REDO INT64_MIN /* sums 可把个别猜测的 out[g] 设为此值，表示请 CPU 精确计算这一个 */
typedef struct nb_accel {
    void *ctx;
    uint32_t min_n, max_n; /* 只把大小在此范围内的集合交给加速器 */
    int (*sums)(void *ctx, const uint32_t *ids, uint32_t n, const int64_t *G, int comm, int64_t *out);
    void (*free)(void *ctx);
    const char *name;
} nb_accel;

/* ---- 全量开局库（E4）：第 1 步全部猜测 × 全部答案；第 2 步每个桶在全部猜测上精确计算。
 * 联合模式对第 1 步前 joint_k 名各做完整第 2 步，按 J = 1 + Σ p_b·V₂(b) 选第 1 手。
 * 计算量约 2·n² 次反馈（10 格 n = 1,404,041），可在 state_dir 断点续跑。 */
typedef struct {
    uint32_t probes;       /* 第 1 步前若干名作探测池，默认 3000 */
    uint32_t joint_k;      /* 0：只算 E4 第 1 名的第 2 步；>0：联合计算前 joint_k 名 */
    const char *state_dir; /* 已存在的目录；NULL 不保存、不续跑 */
    void (*log)(void *ctx, const char *msg); /* 阶段信息，可为 NULL */
    void *log_ctx;
    /* 分片（多个进程/作业共用同一 state_dir）：第 1 步先算 编号 % nshards == shard 的块，再补其余缺的块；
     * 第 2 步只算 排名 % nshards == shard 的第 1 手，其余只读状态。nshards ≤ 1 不分片。 */
    uint32_t shard, nshards;
    nb_accel *accel; /* 可为 NULL。第 2 步的大桶交给它，其余线程照常用 CPU；结果与纯 CPU 逐位相同 */
} nb_exhaustive_opts;

typedef struct {
    uint32_t root;   /* 第 1 手 */
    uint32_t rank;   /* 在第 1 步 E4 排名中的位置（0 起） */
    double e4;       /* 第 1 手的 E4 期望步数 */
    double joint;    /* 两步联合期望步数 */
    uint32_t buckets;
    int chosen;      /* 是否为开局库采用的第 1 手 */
} nb_joint_entry;

typedef struct {
    nb_suggestion *top;    /* 第 1 步排名前 ntop 名（精确统计） */
    uint32_t ntop;
    nb_joint_entry *joint; /* 已算完第 2 步的第 1 手，按 joint 升序 */
    uint32_t njoint;
    double ms_step1, ms_step2; /* 本次运行用时（续跑时不含以前的部分） */
    uint32_t threads;
    uint32_t missing;      /* 分片时其它分片尚未算完的第 1 手个数；> 0 时不出开局库 */
    uint32_t accel_buckets; /* 本次运行交给加速器的桶数 */
} nb_exhaustive_report;

void nb_exhaustive_opts_default(nb_exhaustive_opts *x);
/* 只支持 E4（o 里的曲线、交换律、残局阈值、线程数生效）。失败返回 NULL，原因写入 *err；
 * 分片且其它分片未齐时返回 NULL、*err = NB_OK、rep->missing > 0。 */
nb_book *nb_book_build_exhaustive(const nb_dict *d, const nb_solver_opts *o, const nb_exhaustive_opts *x,
                                  nb_exhaustive_report *rep, nb_progress_fn progress, void *ctx, nb_cancel_fn cancel,
                                  int *err);
void nb_exhaustive_report_free(nb_exhaustive_report *r);

typedef struct {
    uint32_t threads;
    uint32_t step1_guesses;     /* 抽样猜测数 */
    double step1_wall_ms;       /* 抽样实际用时 */
    double step1_core_ms;       /* 外推：第 1 步全量的核·毫秒 */
    double ns_per_pair;         /* 每次反馈计算的单核纳秒数（含统计开销） */
    uint32_t step2_buckets, step2_total_buckets;
    uint32_t step2_accel_buckets; /* 其中交给加速器的桶数 */
    double step2_wall_ms;
    double step2_wall_est_ms;   /* 外推：一个第 1 手的全量第 2 步在本机（含加速器）的墙钟毫秒 */
    double step2_core_ms;       /* 外推：一个第 1 手的全量第 2 步的核·毫秒 */
} nb_exhaustive_estimate_result;

/* 抽样测速并外推全量耗时（不写文件）。root 为第 2 步所用的第 1 手。 */
int nb_exhaustive_estimate(const nb_dict *d, const nb_solver_opts *o, uint32_t root, uint32_t step1_guesses,
                           uint32_t step2_buckets, nb_accel *accel, nb_exhaustive_estimate_result *out,
                           nb_progress_fn progress, void *ctx);

/* 用策略自动解一题，记录每步的建议与统计，写成 JSON（终端版 --batch replay 与回放导出使用）。返回步数，失败 <0。 */
int nb_replay_json(const nb_dict *d, nb_strategy s, const nb_solver_opts *o, uint32_t answer,
                   int top_k, const char *path);

/* ---------------------------------------------------------------- 在线自主学习（learn.c）
 *
 * 学习器从零权重开始，自己出题、自己猜、根据奖励更新。每步的动作集合是至多 actions 个猜测
 * （剩余候选的抽样 + 题库里随机抽的探测猜测），学习器只能在其中选择，不借助任何现成策略。
 * 多个学习器共享一个训练池；池里的 threads 个工作线程轮流为正在运行的学习器跑小批量对局。
 * 所有函数线程安全；统计与对局快照在学习器自己的锁下复制，不会长时间阻塞训练。 */

typedef enum {
    NB_LEARN_QLEARN = 0, /* 线性 Q 函数，ε-贪心，SARSA/TD(0) */
    NB_LEARN_REINFORCE,  /* softmax 策略（线性或单隐层），REINFORCE + 滑动基线 */
    NB_LEARN_CEM,        /* 交叉熵方法：线性权重种群，精英重拟合 */
    NB_LEARN_UCB,        /* 分阶段 UCB1 多臂老虎机，在若干打分专家间选择 */
    NB_LEARN_ALGO_COUNT
} nb_learn_algo;

/* 动作特征（每个候选猜测一行）。feature_mask 的第 i 位控制是否使用第 i 个特征。 */
enum {
    NB_LF_BIAS = 0,     /* 常数 1 */
    NB_LF_ENTROPY_REL,  /* 信息量 / log2(候选数) */
    NB_LF_ENTROPY,      /* 信息量 / 16 */
    NB_LF_PWIN,         /* 本步猜中概率 */
    NB_LF_CANDIDATE,    /* 是否仍是候选 */
    NB_LF_MAXBUCKET,    /* 最大桶 / 候选数 */
    NB_LF_REST,         /* log2(1+期望剩余)/16 */
    NB_LF_BUCKETS,      /* 桶数 / 候选数 */
    NB_LF_STATE_N,      /* log2(候选数)/16（局面） */
    NB_LF_STATE_ROW,    /* 已用行数/6（局面） */
    NB_LF_CAND_LATE,    /* 是候选 × 已用行数/6 */
    NB_LF_CAND_SMALL,   /* 是候选 × [候选数 ≤ 4] */
    NB_LEARN_FEATURES
};
#define NB_LEARN_ALL_FEATURES ((1u << NB_LEARN_FEATURES) - 1u)
#define NB_LEARN_MAX_ACTIONS 64
#define NB_LEARN_MAX_HIDDEN 32
#define NB_LEARN_EXPERTS 5 /* UCB：0 最大熵，1 候选中最大熵，2 最小最大桶，3 最大猜中率，4 随机候选 */

typedef struct {
    int algo;              /* nb_learn_algo */
    int len;               /* 5..8 */
    int max_rows;          /* 每局行数，默认 6 */
    int commutative;       /* 交换律等价判胜 */
    unsigned feature_mask; /* NB_LEARN_ALL_FEATURES 等 */
    /* 奖励 r = info·log2(n前/n后) + step（每步）；结束时 + win 或 + loss */
    float r_win, r_step, r_loss, r_info;
    float lr;              /* 学习率（Q / REINFORCE） */
    float gamma;           /* 折扣 */
    float eps_start, eps_end; /* ε-贪心（Q）或额外随机探索（其余） */
    uint32_t eps_decay;    /* ε 线性衰减的对局数 */
    float temperature;     /* softmax 温度（REINFORCE） */
    int hidden;            /* REINFORCE 隐层宽度，0 = 线性 */
    int population;        /* CEM 种群大小 */
    int elite;             /* CEM 精英个数 */
    float cem_sigma;       /* CEM 初始标准差 */
    int cem_games;         /* CEM 每个个体评估局数 */
    float ucb_c;           /* UCB 探索系数 */
    int actions;           /* 每步动作集合大小 ≤ NB_LEARN_MAX_ACTIONS */
    int batch;             /* 每次更新的对局数 */
    uint64_t seed;
} nb_learn_config;

const char *nb_learn_algo_name(int algo);  /* "qlearn" 等；未知返回 NULL */
const char *nb_learn_algo_title(int algo); /* 中文名 */
int nb_learn_algo_from_name(const char *name);
const char *nb_learn_feature_title(int f);
const char *nb_learn_expert_title(int e);
/* 各算法的默认配置。返回 NB_OK；参数非法返回 NB_E_ARG。 */
int nb_learn_preset(int algo, int len, nb_learn_config *c);
/* 规范化并检查配置（夹到合法范围）；无法修复时返回 NB_E_ARG。 */
int nb_learn_validate(nb_learn_config *c);

typedef struct {
    uint64_t episodes;
    uint64_t wins;
    double eps_per_sec;   /* 最近一段时间的训练速度 */
    double win_rate;      /* 最近 window 局 */
    double avg_guesses;   /* 最近 window 局中获胜局的平均步数 */
    double avg_return;    /* 最近 window 局的平均回报 */
    double epsilon;       /* 当前探索率 */
    uint32_t window;      /* 实际统计窗口大小 */
    int running;
    uint32_t updates;
} nb_learn_stats;

typedef struct {
    uint64_t episode;
    float win_rate;
    float avg_guesses;
    float avg_return;
} nb_learn_point;

typedef struct {
    uint64_t episode;      /* 第几局（从 1 开始） */
    int len, rows, won;
    uint8_t answer[NB_MAX_LEN];
    uint8_t guess[NB_MAX_ROWS][NB_MAX_LEN];
    nb_fb fb[NB_MAX_ROWS];
    uint32_t cands_before[NB_MAX_ROWS]; /* 猜之前剩余候选数 */
    uint32_t cands_after[NB_MAX_ROWS];
    int actions[NB_MAX_ROWS];           /* 本步动作集合大小 */
    float prob[NB_MAX_ROWS];            /* 选中动作的概率 */
    float reward[NB_MAX_ROWS];
    int explored[NB_MAX_ROWS];          /* 本步是否为探索（随机） */
    int expert[NB_MAX_ROWS];            /* UCB 选择的专家，其余为 -1 */
    float total_return;
} nb_learn_episode;

typedef struct nb_learn_pool nb_learn_pool;

nb_learn_pool *nb_learn_pool_new(int threads);
void nb_learn_pool_free(nb_learn_pool *p); /* 停止并等待所有线程 */
void nb_learn_pool_set_threads(nb_learn_pool *p, int threads);
int nb_learn_pool_threads(const nb_learn_pool *p);
/* 添加学习器，d 必须与 c->len 一致且在学习器存活期间有效。返回 id（>0），失败 <0。 */
int nb_learn_add(nb_learn_pool *p, const nb_dict *d, const nb_learn_config *c, const char *name);
int nb_learn_remove(nb_learn_pool *p, int id); /* 等待正在使用它的工作线程结束 */
int nb_learn_run(nb_learn_pool *p, int id, int on);
int nb_learn_reset(nb_learn_pool *p, int id);  /* 回到零权重并清空统计 */
int nb_learn_config_get(nb_learn_pool *p, int id, nb_learn_config *c);
int nb_learn_stats_get(nb_learn_pool *p, int id, nb_learn_stats *s);
/* 下采样后的学习曲线，返回点数（≤ max）。 */
int nb_learn_curve(nb_learn_pool *p, int id, nb_learn_point *out, int max);
/* 最近完成的一局训练对局。尚无对局时返回 NB_E_ARG。 */
int nb_learn_latest(nb_learn_pool *p, int id, nb_learn_episode *e);
/* 在不训练的情况下按当前权重贪心地解一题（演示/评测）。 */
int nb_learn_play(nb_learn_pool *p, int id, uint32_t answer, uint64_t seed, nb_learn_episode *e);
/* 当前局面下按学习器给出下一猜（rows 行历史）。返回题库编号，失败返回 UINT32_MAX。 */
uint32_t nb_learn_suggest(nb_learn_pool *p, int id, const uint8_t (*guess)[NB_MAX_LEN], const nb_fb *fb,
                          int rows, uint64_t seed);
int nb_learn_save(nb_learn_pool *p, int id, const char *path);
/* 从文件加载为新学习器（配置与权重均来自文件）；返回 id。 */
int nb_learn_load(nb_learn_pool *p, const nb_dict *d, const char *path, const char *name);
/* 只读文件里的配置（用来先准备对应长度的题库）。 */
int nb_learn_peek(const char *path, nb_learn_config *c);

/* ---------------------------------------------------------------- 杂项 */

int nb_default_threads(void);
const char *nb_version(void);

#ifdef __cplusplus
}
#endif
#endif /* NERDLE_H */
