/*
 * mc_bridge — 给 Minecraft 模组（Java FFM）用的 libnerdle 薄封装。
 *
 * 只暴露基本类型与 C 字符串，Java 端不需要描述 nb_game / nb_solver_opts 的结构体布局。
 * 约定
 *   - 等式一律用 ASCII 形式（'+' '-' '*' '/' '='），输出缓冲至少 NB_MAX_LEN+1 字节。
 *   - history 为已提交猜测，用英文逗号分隔，如 "12+35-7=40,56+4-31=29"；空串表示没有。
 *   - colors 为 rows×len 个字节，行优先，0 黑 1 紫 2 绿。
 *   - 返回 NB_OK(0) 或 nerdle.h 中的错误码；mcb_strerror 给出中文说明。
 * 所有函数线程安全（共享一把全局锁）。
 */
#ifndef MC_BRIDGE_H
#define MC_BRIDGE_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

const char *mcb_version(void);
const char *mcb_strerror(int code);
const char *mcb_strategy_title(int strategy);

/* 设置数据目录（bookN.bin 等所在目录）。之后准备的题库会加载这些数据。 */
void mcb_set_data_dir(const char *dir);
/* 构建 len 格题库并加载数据；已准备好时立即返回。10 格需要数秒。 */
int mcb_prepare(int len);
int mcb_ready(int len);
uint32_t mcb_dict_size(int len);

/* 解析并校验等式（不要求在题库中）。len=0 表示接受 5–10 任意长度。成功时 out 为规范 ASCII。 */
int mcb_normalize(const char *text, int len, char *out);

/* 出题。kind 0 随机（difficulty 0 任意 1 简单 2 普通 3 困难，seed 为随机种子），1 每日（y/m/d）。
 * 自动准备题库。out 为答案，share 为分享码（至少 16 字节）。 */
int mcb_pick(int len, int kind, int difficulty, int y, int m, int d, uint64_t seed, char *out, char *share);
/* 自定义题：等式须在本地题库中。 */
int mcb_custom(const char *text, char *out, char *share);
/* 分享码 → 答案（并核对在题库中）。 */
int mcb_share_decode(const char *code, char *out, char *share);

/* 在已有 history 后提交 guess。非法等式返回错误码且不改变任何输出。
 * colors_out：len 字节；state_out：0 进行中 1 胜 2 负；equiv_out：是否以交换律等价判胜；
 * keys_out：15 字节键盘颜色（0 未用 1 黑 2 紫 3 绿），包含本次猜测。 */
int mcb_guess(const char *answer, int commutative, const char *history, const char *guess,
              uint8_t *colors_out, int *state_out, int *equiv_out, uint8_t *keys_out);

/* 给出下一猜。strategy 为 nb_strategy 编号（推荐 4 = E4 期望步数）。
 * cands_out：与反馈一致的剩余候选数；entropy_out：建议猜测的期望信息量（bit）。 */
int mcb_hint(int len, int strategy, int commutative, const char *history, const uint8_t *colors,
             char *out, uint32_t *cands_out, double *entropy_out);

#ifdef __cplusplus
}
#endif
#endif
