/* 终端版共享状态：题库与模型的加载、设置、统计。 */
#ifndef NERDLE_COMMON_H
#define NERDLE_COMMON_H

#include "nerdle.h"

typedef struct {
    int strategy;    /* 提示与演示用的策略 */
    int commutative; /* 交换律等价判胜 */
    int color_mode;  /* COLOR_AUTO … COLOR_NONE */
    int tiles;       /* 0 自动，1 大方块，2 紧凑 */
    int mouse;
    int ascii;       /* 只用 ASCII 字符画边框 */
} settings_t;

typedef struct {
    int played, won, streak, best_streak, hints;
    int dist[NB_MAX_ROWS + 2]; /* dist[k]：第 k 步猜中；dist[0]：失败 */
} stats_t;

extern settings_t g_set;
extern stats_t g_stats;

void settings_load(void);
void settings_save(void);
void stats_load(void);
void stats_save(void);

void data_init(const char *argv0);
const char *data_dir(void);
/* 题库按需生成并缓存（10 格约 0.3 秒） */
const nb_dict *data_dict(int len);
/* 按策略填好求解器参数：开局库、价值/策略网络、f 曲线（存在时）。 */
void data_solver_opts(int len, int strategy, int commutative, nb_solver_opts *o);
int data_has_book(int len);
int data_has_value(int len);
int data_has_policy(int len);
void data_free(void);

/* 解析 YYYY-MM-DD；失败返回 0 */
int parse_date(const char *s, int *y, int *m, int *d);
void today(int *y, int *m, int *d);

#endif
