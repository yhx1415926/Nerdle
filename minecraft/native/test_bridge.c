/* mc_bridge 测试：用法 test_bridge <数据目录> */
#include <stdio.h>
#include <string.h>

#include "mc_bridge.h"
#include "nerdle.h"

static int fails;
#define CHECK(cond)                                                                     \
    do {                                                                                \
        if (!(cond)) {                                                                  \
            fprintf(stderr, "失败 %s:%d: %s\n", __FILE__, __LINE__, #cond);             \
            fails++;                                                                    \
        }                                                                               \
    } while (0)

int main(int argc, char **argv) {
    mcb_set_data_dir(argc > 1 ? argv[1] : "../../core/data");
    char out[16], share[16];
    uint8_t col[NB_MAX_LEN], keys[NB_SYMBOLS];
    int state, equiv;

    /* 规范化与错误码 */
    CHECK(mcb_normalize("12+35-7=40", 10, out) == NB_OK && !strcmp(out, "12+35-7=40"));
    CHECK(mcb_normalize("3×4=12", 0, out) == NB_OK && !strcmp(out, "3*4=12"));
    CHECK(mcb_normalize("12+35-7=41", 10, out) == NB_E_NOT_EQUAL);
    CHECK(mcb_normalize("12+35-7=40", 8, out) == NB_E_LENGTH);
    CHECK(mcb_normalize("12+35-7=40123", 0, out) == NB_E_LENGTH);
    CHECK(mcb_normalize("12a35-7=40", 10, out) == NB_E_CHAR);

    /* 交换律判胜 */
    CHECK(mcb_guess("12+35-7=40", 1, "", "35-7+12=40", col, &state, &equiv, keys) == NB_OK);
    CHECK(state == 1 && equiv == 1);
    CHECK(mcb_guess("12+35-7=40", 0, "", "35-7+12=40", col, &state, &equiv, keys) == NB_OK);
    CHECK(state == 0 && equiv == 0);
    /* 完全命中 */
    CHECK(mcb_guess("12+35-7=40", 1, "56+4-31=29", "12+35-7=40", col, &state, &equiv, keys) == NB_OK);
    CHECK(state == 1 && equiv == 0);
    for (int i = 0; i < 10; i++) CHECK(col[i] == NB_GREEN);
    /* 非法猜测不改变输出 */
    state = 7;
    CHECK(mcb_guess("12+35-7=40", 1, "", "11+11=23", col, &state, &equiv, keys) == NB_E_LENGTH);
    CHECK(state == 7);
    /* 第 6 次猜错 → 负 */
    CHECK(mcb_guess("12+35-7=40", 1, "56+4-31=29,56+4-31=29,56+4-31=29,56+4-31=29,56+4-31=29",
                    "56+4-31=29", col, &state, &equiv, keys) == NB_OK);
    CHECK(state == 2);
    CHECK(mcb_guess("12+35-7=40", 1, "56+4-31=29,56+4-31=29,56+4-31=29,56+4-31=29,56+4-31=29,56+4-31=29",
                    "56+4-31=29", col, &state, &equiv, keys) == NB_E_GAME_OVER);

    /* 8 格：开局库第 1 手 */
    uint32_t cands = 0;
    double ent = 0;
    CHECK(mcb_hint(8, NB_STRAT_EXPECTED, 1, "", NULL, out, &cands, &ent) == NB_OK);
    printf("8 格首手 %s，候选 %u，信息量 %.2f bit\n", out, cands, ent);
    CHECK(!strcmp(out, "48-32=16") && cands == 17723);

    /* 出题与分享码往返 */
    CHECK(mcb_pick(8, 0, 0, 0, 0, 0, 42, out, share) == NB_OK);
    char back[16], share2[16];
    CHECK(mcb_share_decode(share, back, share2) == NB_OK && !strcmp(back, out) && !strcmp(share, share2));
    CHECK(mcb_pick(8, 1, 0, 2026, 11, 17, 0, out, share) == NB_OK);
    printf("8 格每日题 2026-11-17：%s %s\n", out, share);
    CHECK(mcb_custom("48-32=16", out, share) == NB_OK && !strcmp(out, "48-32=16"));

    /* 一步之后的提示仍与反馈一致 */
    uint8_t c2[8];
    CHECK(mcb_guess(back, 1, "", "48-32=16", c2, &state, &equiv, keys) == NB_OK);
    CHECK(mcb_hint(8, NB_STRAT_EXPECTED, 1, "48-32=16", c2, out, &cands, &ent) == NB_OK);
    printf("第 2 手 %s，剩余 %u\n", out, cands);
    CHECK(cands >= 1 && cands < 17723);

    if (argc > 2 && !strcmp(argv[2], "--ten")) {
        CHECK(mcb_hint(10, NB_STRAT_EXPECTED, 1, "", NULL, out, &cands, &ent) == NB_OK);
        printf("10 格首手 %s，候选 %u\n", out, cands);
        CHECK(!strcmp(out, "76+3-21=58") && cands == 1404041);
        CHECK(mcb_pick(10, 1, 0, 2026, 11, 17, 0, out, share) == NB_OK);
        printf("10 格每日题 2026-11-17：%s %s\n", out, share);
    }

    if (fails) {
        fprintf(stderr, "%d 项失败\n", fails);
        return 1;
    }
    printf("mc_bridge 全部通过\n");
    return 0;
}
