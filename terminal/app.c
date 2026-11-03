/* 交互界面：菜单、游戏、机器解题演示、辅助模式、基准、设置、统计、帮助。 */
#if !defined(_WIN32) && !defined(_GNU_SOURCE)
#define _GNU_SOURCE
#endif
#define _CRT_SECURE_NO_WARNINGS

#include "common.h"
#include "term.h"

#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ---------------------------------------------------------------- 配色 */

#define COL_GREEN 0x398874u
#define COL_PURPLE 0x820458u
#define COL_ABSENT 0x161803u
#define COL_EMPTY 0x2A2A30u
#define COL_PENDING 0x50505Au
#define COL_KEY 0x5C5C68u
#define COL_TEXT 0xF2F2F2u
#define COL_DIM 0x8C8C96u
#define COL_TITLE 0xD25FA8u
#define COL_ACCENT 0x46B39Au
#define COL_WARN 0xE8B04Bu
#define COL_BAR 0x6E7BD9u
#define COL_SEL 0x3B3B48u

enum { T_EMPTY, T_PENDING, T_ABSENT, T_PURPLE, T_GREEN };

enum { SCR_MENU, SCR_GAME, SCR_DEMO, SCR_ASSIST, SCR_BENCH, SCR_SETTINGS, SCR_STATS, SCR_HELP, SCR_INPUT, SCR_PICK };

#define K_ITEM 0x2000000 /* 鼠标点中菜单项 */

static int g_screen = SCR_MENU;
static char g_msg[256];
static uint32_t g_msg_col = COL_TEXT;
static double g_msg_until = 0;
static unsigned g_msg_serial = 0;

static void msg(uint32_t col, const char *fmt, ...) {
    g_msg_serial++;
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(g_msg, sizeof g_msg, fmt, ap);
    va_end(ap);
    g_msg_col = col;
    g_msg_until = term_now_ms() + 6000;
}

/* ---------------------------------------------------------------- 鼠标热区 */

typedef struct {
    int x, y, w, h, key;
} hit_t;
static hit_t g_hits[256];
static int g_nhits;

static void add_hit(int x, int y, int w, int h, int key) {
    if (g_nhits < (int)(sizeof g_hits / sizeof g_hits[0])) g_hits[g_nhits++] = (hit_t){x, y, w, h, key};
}

static int hit_key(int mx, int my) {
    for (int i = g_nhits - 1; i >= 0; i--) {
        hit_t *h = &g_hits[i];
        if (mx >= h->x && mx < h->x + h->w && my >= h->y && my < h->y + h->h) return h->key;
    }
    return K_NONE;
}

/* ---------------------------------------------------------------- 方块与键盘 */

static int g_big = 1; /* 本帧是否用大方块 */

static uint32_t tile_bg(int st) {
    switch (st) {
    case T_GREEN: return COL_GREEN;
    case T_PURPLE: return COL_PURPLE;
    case T_ABSENT: return COL_ABSENT;
    case T_PENDING: return COL_PENDING;
    default: return COL_EMPTY;
    }
}

static int tile_w(void) { return g_big ? 5 : 3; }
static int tile_pitch_y(void) { return g_big ? 3 : 2; }

static void draw_tile(int x, int y, int sym, int st, int highlight) {
    const char *ch = sym >= 0 ? nb_sym_display(sym) : (g_color_mode == COLOR_NONE ? "." : " ");
    if (g_color_mode == COLOR_NONE) {
        char b[16];
        const char *l = " ", *r = " ";
        int attr = 0;
        if (st == T_GREEN) l = "[", r = "]", attr = A_BOLD | A_REV;
        else if (st == T_PURPLE) l = "(", r = ")", attr = A_BOLD | A_UNDER;
        else if (st == T_ABSENT) attr = A_DIM;
        else if (st == T_PENDING) attr = A_BOLD;
        if (highlight) attr |= A_REV;
        snprintf(b, sizeof b, "%s%s%s", l, ch, r);
        put_text(x + (g_big ? 1 : 0), y + (g_big ? 1 : 0), 3, b, C_DEFAULT, C_DEFAULT, attr);
        return;
    }
    uint32_t bg = tile_bg(st);
    uint32_t fg = st == T_ABSENT ? COL_DIM : COL_TEXT;
    int w = tile_w();
    if (g_big) {
        const char *top = g_ascii ? " " : "▄", *bot = g_ascii ? " " : "▀";
        for (int i = 0; i < w; i++) {
            put_cell(x + i, y, top, (int)strlen(top), 1, highlight ? COL_WARN : bg, g_ascii ? bg : C_DEFAULT, 0);
            put_cell(x + i, y + 2, bot, (int)strlen(bot), 1, highlight ? COL_WARN : bg, g_ascii ? bg : C_DEFAULT, 0);
        }
        fill_rect(x, y + 1, w, 1, bg);
        put_text(x + 2, y + 1, 1, ch, fg, bg, A_BOLD);
    } else {
        fill_rect(x, y, w, 1, bg);
        put_text(x + 1, y, 1, ch, fg, bg, A_BOLD | (highlight ? A_UNDER : 0));
    }
}

static int fb_state(nb_fb fb, int len, int i) {
    uint8_t col[NB_MAX_LEN];
    nb_fb_decode(fb, len, col);
    return col[i] == NB_GREEN ? T_GREEN : col[i] == NB_PURPLE ? T_PURPLE : T_ABSENT;
}

static int board_width(int len) { return len * tile_w() + (len - 1); }
static int board_height(int rows) { return rows * tile_pitch_y() - (g_big ? 0 : 1); }

static const int KB_ROW1[] = {1, 2, 3, 4, 5, 6, 7, 8, 9, 0};
static const int KB_ROW2[] = {NB_SYM_PLUS, NB_SYM_MINUS, NB_SYM_TIMES, NB_SYM_DIVIDE, NB_SYM_EQUALS};

static int sym_key(int sym) { return nb_char_from_sym(sym); }

/* 屏幕键盘；key_color 为 NULL 时全部用默认色。返回占用行数。 */
static int draw_keyboard(int x, int y, const uint8_t *key_color, int with_actions) {
    int kw = g_big ? 5 : 3;
    for (int i = 0; i < 10; i++) {
        int sym = KB_ROW1[i], kc = key_color ? key_color[sym] : 0;
        uint32_t bg = kc == 3 ? COL_GREEN : kc == 2 ? COL_PURPLE : kc == 1 ? COL_ABSENT : COL_KEY;
        int kx = x + i * (kw + 1);
        if (g_color_mode == COLOR_NONE) {
            char b[8];
            snprintf(b, sizeof b, kc == 3 ? "[%s]" : kc == 2 ? "(%s)" : kc == 1 ? " %s " : "<%s>", nb_sym_display(sym));
            put_text(kx, y, kw, b, C_DEFAULT, C_DEFAULT, kc == 1 ? A_DIM : 0);
        } else {
            fill_rect(kx, y, kw, 1, bg);
            put_text(kx + kw / 2, y, 1, nb_sym_display(sym), kc == 1 ? COL_DIM : COL_TEXT, bg, A_BOLD);
        }
        add_hit(kx, y, kw, 1, sym_key(sym));
    }
    int y2 = y + 2;
    for (int i = 0; i < 5; i++) {
        int sym = KB_ROW2[i], kc = key_color ? key_color[sym] : 0;
        uint32_t bg = kc == 3 ? COL_GREEN : kc == 2 ? COL_PURPLE : kc == 1 ? COL_ABSENT : COL_KEY;
        int kx = x + i * (kw + 1);
        if (g_color_mode == COLOR_NONE) {
            char b[16];
            snprintf(b, sizeof b, kc == 3 ? "[%s]" : kc == 2 ? "(%s)" : kc == 1 ? " %s " : "<%s>", nb_sym_display(sym));
            put_text(kx, y2, kw, b, C_DEFAULT, C_DEFAULT, kc == 1 ? A_DIM : 0);
        } else {
            fill_rect(kx, y2, kw, 1, bg);
            put_text(kx + kw / 2, y2, 1, nb_sym_display(sym), kc == 1 ? COL_DIM : COL_TEXT, bg, A_BOLD);
        }
        add_hit(kx, y2, kw, 1, sym_key(sym));
    }
    if (with_actions) {
        int ax = x + 5 * (kw + 1);
        const char *del = " ⌫ 删除 ", *ent = " ⏎ 提交 ";
        if (g_ascii) del = " <- 删除 ", ent = " Enter 提交 ";
        int w1 = text_width(del), w2 = text_width(ent);
        put_text(ax, y2, w1, del, COL_TEXT, g_color_mode == COLOR_NONE ? C_DEFAULT : COL_KEY, A_BOLD);
        add_hit(ax, y2, w1, 1, K_BS);
        put_text(ax + w1 + 1, y2, w2, ent, COL_TEXT, g_color_mode == COLOR_NONE ? C_DEFAULT : COL_ACCENT, A_BOLD);
        add_hit(ax + w1 + 1, y2, w2, 1, K_ENTER);
    }
    return 3;
}

static int keyboard_width(void) {
    int kw = g_big ? 5 : 3;
    return 10 * kw + 9;
}

static void choose_tiles(int len, int need_h, int side_w) {
    if (g_set.tiles == 1) g_big = 1;
    else if (g_set.tiles == 2) g_big = 0;
    else {
        g_big = 1;
        int bw = len * 5 + len - 1;
        if (SH < need_h || SW < bw + side_w + 4) g_big = 0;
    }
}

static void draw_header(const char *title, const char *sub) {
    fill_rect(0, 0, SW, 1, g_color_mode == COLOR_NONE ? C_DEFAULT : 0x1C1C24);
    int x = put_text(1, 0, 0, g_ascii ? "NERDLE" : "▚ NERDLE", COL_TITLE, g_color_mode == COLOR_NONE ? C_DEFAULT : 0x1C1C24, A_BOLD);
    x += 2;
    x += put_text(1 + x, 0, 0, title, COL_TEXT, g_color_mode == COLOR_NONE ? C_DEFAULT : 0x1C1C24, A_BOLD);
    if (sub && *sub) put_text(3 + x, 0, SW - x - 4, sub, COL_DIM, g_color_mode == COLOR_NONE ? C_DEFAULT : 0x1C1C24, 0);
}

static void draw_footer(const char *keys) {
    put_text(1, SH - 1, SW - 2, keys, COL_DIM, C_DEFAULT, 0);
    if (g_msg[0] && term_now_ms() < g_msg_until) put_text(1, SH - 2, SW - 2, g_msg, g_msg_col, C_DEFAULT, A_BOLD);
}

/* 把 ASCII 等式转成显示用（× ÷ −） */
static void display_eq(const uint8_t *syms, int len, char *out, size_t n) {
    size_t o = 0;
    out[0] = 0;
    for (int i = 0; i < len; i++) {
        const char *s = nb_sym_display(syms[i]);
        size_t l = strlen(s);
        if (o + l + 1 >= n) break;
        memcpy(out + o, s, l);
        o += l;
    }
    out[o] = 0;
}

static void display_idx(const nb_dict *d, uint32_t i, char *out, size_t n) {
    display_eq(nb_dict_syms(d, i), nb_dict_len(d), out, n);
}

/* 剪贴板：OSC 52（多数现代终端支持） */
static void osc52_copy(const char *text) {
    static const char *B64 = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    size_t n = strlen(text);
    char *out = (char *)malloc(n * 4 / 3 + 16);
    size_t o = 0;
    for (size_t i = 0; i < n; i += 3) {
        uint32_t v = (uint32_t)(unsigned char)text[i] << 16;
        if (i + 1 < n) v |= (uint32_t)(unsigned char)text[i + 1] << 8;
        if (i + 2 < n) v |= (unsigned char)text[i + 2];
        out[o++] = B64[(v >> 18) & 63];
        out[o++] = B64[(v >> 12) & 63];
        out[o++] = i + 1 < n ? B64[(v >> 6) & 63] : '=';
        out[o++] = i + 2 < n ? B64[v & 63] : '=';
    }
    out[o] = 0;
    printf("\x1b]52;c;%s\x07", out);
    fflush(stdout);
    free(out);
}

/* ================================================================ 输入框（分享码、等式） */

typedef void (*input_done_fn)(const char *text);
static struct {
    char title[128], prompt[256], text[64];
    int back;
    input_done_fn done;
} g_in;

static void open_input(const char *title, const char *prompt, int back, input_done_fn done) {
    snprintf(g_in.title, sizeof g_in.title, "%s", title);
    snprintf(g_in.prompt, sizeof g_in.prompt, "%s", prompt);
    g_in.text[0] = 0;
    g_in.back = back;
    g_in.done = done;
    g_screen = SCR_INPUT;
}

static void draw_input(void) {
    draw_header(g_in.title, "");
    int w = SW - 8 < 70 ? SW - 8 : 70, x = (SW - w) / 2, y = SH / 2 - 3;
    draw_box(x, y, w, 6, COL_DIM, g_in.title);
    put_text(x + 2, y + 1, w - 4, g_in.prompt, COL_DIM, C_DEFAULT, 0);
    fill_rect(x + 2, y + 3, w - 4, 1, g_color_mode == COLOR_NONE ? C_DEFAULT : COL_EMPTY);
    put_text(x + 3, y + 3, w - 6, g_in.text, COL_TEXT, g_color_mode == COLOR_NONE ? C_DEFAULT : COL_EMPTY, A_BOLD);
    draw_footer("Enter 确认   Esc 返回   Backspace 删除");
}

static void key_input(int k) {
    size_t n = strlen(g_in.text);
    if (k == K_ESC) g_screen = g_in.back;
    else if (k == K_ENTER) g_in.done(g_in.text);
    else if (k == K_BS) {
        if (n) g_in.text[n - 1] = 0;
    } else if (k >= 32 && k < 127 && n + 1 < sizeof g_in.text) {
        g_in.text[n] = (char)k;
        g_in.text[n + 1] = 0;
    }
}

/* ================================================================ 游戏 */

static struct {
    int len, active;
    const nb_dict *d;
    nb_game g;
    uint32_t answer;
    uint8_t in[NB_MAX_LEN];
    int in_len;
    char label[96];
    double reveal_start;
    int reveal_row, recorded, hints;
    nb_solver *solver;
    int solver_strategy;
} G;

static void game_free_solver(void) {
    nb_solver_free(G.solver);
    G.solver = NULL;
}

static void start_game(int len, uint32_t answer, const char *label) {
    G.len = len;
    G.d = data_dict(len);
    G.answer = answer;
    nb_game_config cfg;
    nb_game_config_default(&cfg, len);
    cfg.commutative = g_set.commutative;
    nb_game_start(&G.g, &cfg, nb_dict_syms(G.d, answer));
    G.in_len = 0;
    G.reveal_row = -1;
    G.recorded = 0;
    G.hints = 0;
    G.active = 1;
    snprintf(G.label, sizeof G.label, "%s", label);
    game_free_solver();
    g_screen = SCR_GAME;
    g_msg[0] = 0;
}

static void start_daily(int len) {
    int y, m, d;
    today(&y, &m, &d);
    char label[96];
    snprintf(label, sizeof label, "%d 格 · 每日一题 %04d-%02d-%02d", len, y, m, d);
    start_game(len, nb_pick_daily(data_dict(len), y, m, d), label);
}

static uint64_t g_rng = 0;
static void start_random(int len, int diff) {
    if (!g_rng) g_rng = (uint64_t)term_now_ms() * 2654435761u + 12345;
    static const char *dn[] = {"随机", "简单", "普通", "困难"};
    char label[96];
    snprintf(label, sizeof label, "%d 格 · %s", len, dn[diff]);
    start_game(len, nb_pick_random(data_dict(len), &g_rng, diff), label);
}

static void share_done(const char *text) {
    uint8_t syms[NB_MAX_LEN];
    int len;
    int e = nb_share_decode(text, syms, &len);
    if (e != NB_OK) {
        msg(COL_WARN, "分享码无效：%s", nb_strerror(e));
        return;
    }
    const nb_dict *d = data_dict(len);
    int64_t k = nb_dict_find(d, syms);
    if (k < 0) {
        msg(COL_WARN, "这道题不符合本地规则（%s）", nb_strerror(NB_E_NOT_IN_DICT));
        return;
    }
    char label[96];
    snprintf(label, sizeof label, "%d 格 · 分享码 %s", len, text);
    start_game(len, (uint32_t)k, label);
}

static void record_result(void) {
    if (G.recorded || G.g.state == NB_PLAYING) return;
    G.recorded = 1;
    g_stats.played++;
    if (G.g.state == NB_WON) {
        g_stats.won++;
        g_stats.streak++;
        if (g_stats.streak > g_stats.best_streak) g_stats.best_streak = g_stats.streak;
        if (G.g.rows <= NB_MAX_ROWS) g_stats.dist[G.g.rows]++;
    } else {
        g_stats.streak = 0;
        g_stats.dist[0]++;
    }
    g_stats.hints += G.hints;
    stats_save();
}

static int revealing(void) {
    if (G.reveal_row < 0) return 0;
    double t = term_now_ms() - G.reveal_start;
    if (t > 90.0 * G.len + 120) {
        G.reveal_row = -1;
        return 0;
    }
    return 1;
}

static void ensure_game_solver(void) {
    if (G.solver && G.solver_strategy == g_set.strategy) return;
    game_free_solver();
    nb_solver_opts o;
    data_solver_opts(G.len, g_set.strategy, g_set.commutative, &o);
    G.solver = nb_solver_new(G.d, (nb_strategy)g_set.strategy, &o);
    G.solver_strategy = g_set.strategy;
    for (int r = 0; r < G.g.rows; r++) nb_solver_apply_syms(G.solver, G.g.guess[r], G.g.fb[r]);
}

static void share_text(char *out, size_t n) {
    int y, m, d;
    today(&y, &m, &d);
    size_t o = (size_t)snprintf(out, n, "Nerdle %d 格 %s %c/%d\n", G.len, G.label,
                                G.g.state == NB_WON ? '0' + G.g.rows : 'X', G.g.cfg.max_rows);
    for (int r = 0; r < G.g.rows && o < n; r++) {
        uint8_t col[NB_MAX_LEN];
        nb_fb_decode(G.g.fb[r], G.len, col);
        for (int i = 0; i < G.len && o + 5 < n; i++) {
            const char *e = col[i] == NB_GREEN ? "🟩" : col[i] == NB_PURPLE ? "🟪" : "⬛";
            o += (size_t)snprintf(out + o, n - o, "%s", e);
        }
        if (o + 2 < n) out[o++] = '\n';
    }
    out[o < n ? o : n - 1] = 0;
}

static void demo_open_with(int len, uint32_t answer);

static void draw_game(void) {
    int len = G.len, rows = G.g.cfg.max_rows;
    choose_tiles(len, 3 * rows + 9, 0);
    draw_header("游戏", G.label);
    int bw = board_width(len), bx = (SW - bw) / 2 > 0 ? (SW - bw) / 2 : 0, by = 2;
    double t = term_now_ms() - G.reveal_start;
    for (int r = 0; r < rows; r++) {
        int y = by + r * tile_pitch_y();
        for (int i = 0; i < len; i++) {
            int x = bx + i * (tile_w() + 1), sym = -1, st = T_EMPTY;
            if (r < G.g.rows) {
                sym = G.g.guess[r][i];
                st = fb_state(G.g.fb[r], len, i);
                if (r == G.reveal_row && t < 90.0 * i) st = T_PENDING;
            } else if (r == G.g.rows && G.g.state == NB_PLAYING) {
                if (i < G.in_len) {
                    sym = G.in[i];
                    st = T_PENDING;
                }
            }
            draw_tile(x, y, sym, st, r == G.g.rows && i == G.in_len && G.g.state == NB_PLAYING);
        }
    }
    int ky = by + board_height(rows) + 1;
    int kx = (SW - keyboard_width()) / 2 > 0 ? (SW - keyboard_width()) / 2 : 0;
    /* 动画进行中键盘颜色先不更新到最新一行 */
    draw_keyboard(kx, ky, G.g.key_color, G.g.state == NB_PLAYING);
    int iy = ky + 4;
    if (G.g.state != NB_PLAYING && !revealing()) {
        char ans[64];
        display_eq(G.g.answer, len, ans, sizeof ans);
        if (G.g.state == NB_WON)
            put_fmt(kx, iy, SW - kx, COL_ACCENT, C_DEFAULT, A_BOLD, "猜中了！第 %d 次%s。答案 %s", G.g.rows,
                    G.g.won_commutative ? "（交换律等价）" : "", ans);
        else put_fmt(kx, iy, SW - kx, COL_WARN, C_DEFAULT, A_BOLD, "六次用完了。答案是 %s", ans);
        char code[16];
        nb_share_encode(G.g.answer, len, code);
        put_fmt(kx, iy + 1, SW - kx, COL_DIM, C_DEFAULT, 0, "分享码 %s    N 再来一局   R 看机器怎么解   C 复制成绩", code);
        add_hit(kx, iy + 1, SW - kx, 1, 'n');
        draw_footer("N 新的一局   R 机器解题回放   C 复制成绩   Esc 菜单");
    } else {
        draw_footer("输入数字与运算符   Enter 提交   Backspace 删除   Tab 提示   Esc 菜单");
    }
}

static void game_submit(void) {
    if (G.in_len < G.len) {
        msg(COL_WARN, "还差 %d 个字符", G.len - G.in_len);
        return;
    }
    nb_fb fb;
    int e = nb_game_guess(&G.g, G.in, &fb);
    if (e != NB_OK) {
        msg(COL_WARN, "%s", nb_strerror(e));
        return;
    }
    if (G.solver) nb_solver_apply_syms(G.solver, G.in, fb);
    g_msg[0] = 0;
    G.reveal_row = G.g.rows - 1;
    G.reveal_start = term_now_ms();
    G.in_len = 0;
    record_result();
}

static void game_hint(void) {
    if (G.g.state != NB_PLAYING) return;
    msg(COL_DIM, "正在计算提示…");
    screen_clear(C_DEFAULT);
    g_nhits = 0;
    draw_game();
    screen_flush();
    ensure_game_solver();
    uint32_t h = nb_solver_choose(G.solver);
    const uint32_t *c;
    uint32_t n = nb_solver_candidates(G.solver, &c);
    if (h == UINT32_MAX) {
        msg(COL_WARN, "没有候选了");
        return;
    }
    char buf[64];
    display_idx(G.d, h, buf, sizeof buf);
    msg(COL_ACCENT, "提示（%s）：%s    剩余 %u 个候选，约 %.1f bit", nb_strategy_title(g_set.strategy), buf, n,
        log2((double)n));
    G.hints++;
}

static void key_game(int k) {
    if (revealing()) return;
    if (k == K_ESC) {
        g_screen = SCR_MENU;
        return;
    }
    if (G.g.state != NB_PLAYING) {
        if (k == 'n' || k == 'N') start_random(G.len, NB_DIFF_ANY);
        else if (k == 'r' || k == 'R') demo_open_with(G.len, G.answer);
        else if (k == 'c' || k == 'C') {
            char t[2048];
            share_text(t, sizeof t);
            osc52_copy(t);
            msg(COL_ACCENT, "成绩已复制（终端需支持 OSC 52）");
        }
        return;
    }
    if (k == K_BS) {
        if (G.in_len) G.in_len--;
    } else if (k == K_ENTER) game_submit();
    else if (k == K_TAB || k == '?') game_hint();
    else if (k >= 0 && k < 128) {
        int sym = nb_sym_from_char((char)k);
        if (sym >= 0 && G.in_len < G.len) G.in[G.in_len++] = (uint8_t)sym;
    }
}

/* ================================================================ 机器解题演示 */

#define DEMO_MAX 12
static struct {
    int len, strategy;
    const nb_dict *d;
    uint32_t answer;
    nb_solver *s;
    int rows, done, autoplay;
    uint32_t guess[DEMO_MAX];
    nb_fb fb[DEMO_MAX];
    uint32_t before[DEMO_MAX], after[DEMO_MAX];
    nb_guess_stats st[DEMO_MAX];
    double ms[DEMO_MAX];
    nb_suggestion sug[DEMO_MAX][6];
    int nsug[DEMO_MAX];
    uint32_t *sizes; /* 最近一步的桶大小（降序） */
    uint32_t nsizes, hit_size;
    double reveal_start, next_auto;
    int view; /* 0 最新一步，k>0 查看第 k 步 */
} D;

static int cmp_desc_u32(const void *a, const void *b) {
    uint32_t x = *(const uint32_t *)a, y = *(const uint32_t *)b;
    return x > y ? -1 : x < y;
}

static void demo_reset(void) {
    nb_solver_free(D.s);
    D.s = NULL;
    free(D.sizes);
    D.sizes = NULL;
    D.nsizes = 0;
    D.rows = 0;
    D.done = 0;
    D.autoplay = 0;
    D.view = 0;
}

static void demo_start(int len, uint32_t answer) {
    demo_reset();
    D.len = len;
    D.d = data_dict(len);
    D.answer = answer;
    D.strategy = g_set.strategy;
    nb_solver_opts o;
    data_solver_opts(len, D.strategy, g_set.commutative, &o);
    D.s = nb_solver_new(D.d, (nb_strategy)D.strategy, &o);
    g_screen = SCR_DEMO;
}

static void demo_open_with(int len, uint32_t answer) { demo_start(len, answer); }

static void demo_step(void) {
    if (D.done || D.rows >= DEMO_MAX) return;
    const uint32_t *c;
    uint32_t n = nb_solver_candidates(D.s, &c);
    int r = D.rows;
    double t0 = term_now_ms();
    uint32_t g = nb_solver_choose(D.s);
    D.ms[r] = term_now_ms() - t0;
    if (g == UINT32_MAX) {
        D.done = 1;
        msg(COL_WARN, "没有候选了");
        return;
    }
    D.nsug[r] = D.strategy == NB_STRAT_RANDOM ? 0 : nb_solver_suggest(D.s, D.sug[r], 6);
    D.st[r] = nb_guess_eval(D.d, g, c, n, g_set.commutative);
    uint32_t *hist = (uint32_t *)calloc((size_t)nb_pow3(D.len), sizeof(uint32_t));
    uint32_t nb = nb_partition(D.d, g, c, n, g_set.commutative, hist);
    nb_fb fb = nb_feedback(nb_dict_syms(D.d, g), nb_dict_syms(D.d, D.answer), D.len);
    int won = g == D.answer || (g_set.commutative && nb_dict_class(D.d, g) == nb_dict_class(D.d, D.answer));
    nb_fb key = won ? nb_fb_win(D.len) : fb;
    D.hit_size = hist[key];
    free(D.sizes);
    D.sizes = (uint32_t *)malloc((size_t)(nb ? nb : 1) * sizeof(uint32_t));
    D.nsizes = 0;
    for (int k = 0; k < nb_pow3(D.len); k++)
        if (hist[k]) D.sizes[D.nsizes++] = hist[k];
    qsort(D.sizes, D.nsizes, sizeof(uint32_t), cmp_desc_u32);
    free(hist);
    D.guess[r] = g;
    D.fb[r] = won ? nb_fb_win(D.len) : fb;
    D.before[r] = n;
    D.after[r] = won ? 1 : nb_solver_apply(D.s, g, fb);
    D.rows++;
    D.view = 0;
    D.reveal_start = term_now_ms();
    if (won) {
        D.done = 1;
        D.autoplay = 0;
    }
}

static void draw_bars(int x, int y, int w, int h, const uint32_t *v, uint32_t n, uint32_t hit) {
    /* 横轴：按大小排序的反馈桶；纵轴：桶内候选数（对数刻度） */
    if (n == 0 || w < 4 || h < 3) return;
    static const char *BL[] = {" ", "▁", "▂", "▃", "▄", "▅", "▆", "▇", "█"};
    double top = log2((double)v[0] + 1);
    uint32_t cols = (uint32_t)w < n ? (uint32_t)w : n;
    int marked = 0;
    for (uint32_t i = 0; i < cols; i++) {
        uint32_t lo = (uint32_t)((uint64_t)i * n / cols), hi = (uint32_t)((uint64_t)(i + 1) * n / cols);
        uint32_t m = v[lo];
        int has_hit = 0;
        for (uint32_t k = lo; k < hi; k++)
            if (v[k] == hit) has_hit = 1;
        double frac = top > 0 ? log2((double)m + 1) / top : 0;
        int eighths = (int)(frac * h * 8 + 0.5);
        uint32_t col = (has_hit && !marked) ? COL_WARN : COL_BAR;
        if (has_hit && !marked) marked = 1;
        for (int j = 0; j < h; j++) {
            int e = eighths - j * 8;
            if (e <= 0) break;
            const char *b = g_ascii ? "#" : BL[e > 8 ? 8 : e];
            put_cell(x + (int)i, y + h - 1 - j, b, (int)strlen(b), 1, col, C_DEFAULT, 0);
        }
    }
}

static void draw_demo(void) {
    int len = D.len, rows = 6;
    int side = 50;
    choose_tiles(len, 3 * rows + 6, side);
    int bw = board_width(len);
    int stacked = SW < bw + side + 16;
    char sub[160];
    char ans[64];
    display_idx(D.d, D.answer, ans, sizeof ans);
    snprintf(sub, sizeof sub, "%d 格 · 策略 %s · 答案 %s", len, nb_strategy_title(D.strategy), ans);
    draw_header("机器解题演示", sub);
    int bx = stacked ? (SW - bw) / 2 : 2, by = 2;
    double t = term_now_ms() - D.reveal_start;
    int shown_rows = D.rows > rows ? D.rows : rows;
    if (shown_rows > DEMO_MAX) shown_rows = DEMO_MAX;
    for (int r = 0; r < shown_rows && by + r * tile_pitch_y() + (g_big ? 2 : 0) < SH - 3; r++) {
        int y = by + r * tile_pitch_y();
        for (int i = 0; i < len; i++) {
            int x = bx + i * (tile_w() + 1), sym = -1, st = T_EMPTY;
            if (r < D.rows) {
                sym = nb_dict_syms(D.d, D.guess[r])[i];
                st = fb_state(D.fb[r], len, i);
                if (r == D.rows - 1 && t < 70.0 * i) st = T_PENDING;
            }
            draw_tile(x, y, sym, st, 0);
        }
        if (r < D.rows && !stacked) {
            /* 每行右侧：候选数变化 */
            put_fmt(bx + bw + 1, y + (g_big ? 1 : 0), 0, COL_DIM, C_DEFAULT, 0, "%u→%u", D.before[r], D.after[r]);
        }
    }
    int px = stacked ? 2 : bx + bw + 16, py = stacked ? by + board_height(shown_rows) + 1 : 2;
    int pw = SW - px - 1;
    if (pw > 64) pw = 64;
    int view = D.view ? D.view - 1 : D.rows - 1;
    if (D.rows == 0) {
        const uint32_t *c;
        uint32_t n = nb_solver_candidates(D.s, &c);
        put_fmt(px, py, pw, COL_TEXT, C_DEFAULT, A_BOLD, "开始前：%u 个候选，不确定性 %.2f bit", n, log2((double)n));
        put_text(px, py + 2, pw, "空格 走一步   A 自动播放   S 换策略", COL_DIM, C_DEFAULT, 0);
        put_text(px, py + 3, pw, "每一步选“反馈分布最分散”的等式：", COL_DIM, C_DEFAULT, 0);
        put_text(px, py + 4, pw, "熵 H = −Σ p·log₂p 越大，平均剩下的候选越少。", COL_DIM, C_DEFAULT, 0);
    } else if (view >= 0) {
        char g[64];
        display_idx(D.d, D.guess[view], g, sizeof g);
        double gained = log2((double)D.before[view]) - log2((double)(D.after[view] ? D.after[view] : 1));
        int y = py;
        put_fmt(px, y++, pw, COL_TEXT, C_DEFAULT, A_BOLD, "第 %d 步：%s", view + 1, g);
        put_fmt(px, y++, pw, COL_DIM, C_DEFAULT, 0, "候选 %u → %u      用时 %.0f ms", D.before[view], D.after[view],
                D.ms[view]);
        put_fmt(px, y++, pw, COL_ACCENT, C_DEFAULT, 0, "期望信息 %.2f bit   实际获得 %.2f bit", D.st[view].entropy, gained);
        put_fmt(px, y++, pw, COL_DIM, C_DEFAULT, 0, "直接猜中概率 %.1f%%   %u 个反馈桶，最大 %u", 100 * D.st[view].p_win,
                D.st[view].buckets, D.st[view].max_bucket);
        if (view == D.rows - 1 && D.nsizes) {
            y++;
            put_text(px, y++, pw, "反馈分布（按桶大小排序，对数高度；黄色为实际出现的桶）", COL_DIM, C_DEFAULT, 0);
            draw_bars(px, y, pw, 5, D.sizes, D.nsizes, D.hit_size);
            y += 6;
        }
        if (D.nsug[view] > 0 && y + 2 < SH - 3) {
            put_fmt(px, y++, pw, COL_DIM, C_DEFAULT, A_UNDER, "%-14s %7s %7s %8s", "当时的推荐", "信息量", "猜中率", "期望步数");
            for (int i = 0; i < D.nsug[view] && y < SH - 3; i++) {
                char s[64];
                display_idx(D.d, D.sug[view][i].guess, s, sizeof s);
                int chosen = D.sug[view][i].guess == D.guess[view];
                put_fmt(px, y++, pw, chosen ? COL_ACCENT : COL_TEXT, C_DEFAULT, chosen ? A_BOLD : 0, "%-14s %7.2f %6.1f%% %8.3f",
                        s, D.sug[view][i].stats.entropy, 100 * D.sug[view][i].stats.p_win,
                        D.sug[view][i].stats.expected_guesses);
            }
        }
        if (D.done && y + 1 < SH - 2)
            put_fmt(px, y + 1, pw, COL_ACCENT, C_DEFAULT, A_BOLD, "解出！共 %d 步。", D.rows);
    }
    draw_footer(D.done ? "N 换一题   S 换策略后重解   ↑↓ 查看各步   E 导出回放 JSON   Esc 菜单"
                       : "空格 走一步   A 自动播放/暂停   S 换策略   ↑↓ 查看各步   Esc 菜单");
}

static void demo_export(void) {
    char path[256];
    snprintf(path, sizeof path, "replay-%d-%s.json", D.len, nb_strategy_name(D.strategy));
    nb_solver_opts o;
    data_solver_opts(D.len, D.strategy, g_set.commutative, &o);
    int steps = nb_replay_json(D.d, (nb_strategy)D.strategy, &o, D.answer, 8, path);
    if (steps > 0) msg(COL_ACCENT, "回放已写入 %s（可用 manim/ 渲染）", path);
    else msg(COL_WARN, "导出失败");
}

static void key_demo(int k) {
    if (k == K_ESC) {
        D.autoplay = 0;
        g_screen = SCR_MENU;
    } else if (k == ' ' || k == K_ENTER) demo_step();
    else if (k == 'a' || k == 'A') {
        D.autoplay = !D.autoplay && !D.done;
        D.next_auto = term_now_ms();
    } else if (k == 's' || k == 'S') {
        int st = (D.strategy + 1) % NB_STRAT_COUNT;
        while ((st == NB_STRAT_VALUE && !data_has_value(D.len)) || (st == NB_STRAT_POLICY && !data_has_policy(D.len)))
            st = (st + 1) % NB_STRAT_COUNT;
        g_set.strategy = st;
        settings_save();
        demo_start(D.len, D.answer);
        msg(COL_DIM, "策略：%s", nb_strategy_title(st));
    } else if (k == 'n' || k == 'N') {
        if (!g_rng) g_rng = (uint64_t)term_now_ms() * 2654435761u + 1;
        demo_start(D.len, nb_pick_random(D.d, &g_rng, NB_DIFF_ANY));
    } else if (k == K_UP) {
        int v = D.view ? D.view : D.rows;
        if (v > 1) D.view = v - 1;
    } else if (k == K_DOWN) {
        if (D.view && D.view < D.rows) D.view++;
        if (D.view == D.rows) D.view = 0;
    } else if (k == 'e' || k == 'E') demo_export();
}

static void demo_tick(void) {
    if (g_screen == SCR_DEMO && D.autoplay && !D.done && term_now_ms() >= D.next_auto) {
        demo_step();
        D.next_auto = term_now_ms() + 1400;
    }
}

/* ================================================================ 辅助模式 */

static struct {
    int len, rows, stage, cursor, in_len;
    const nb_dict *d;
    nb_solver *s;
    uint8_t guess[NB_MAX_ROWS][NB_MAX_LEN], col[NB_MAX_ROWS][NB_MAX_LEN];
    uint8_t in[NB_MAX_LEN], cur[NB_MAX_LEN];
    nb_suggestion sug[8];
    int nsug;
    uint32_t ncand;
    uint32_t pick;
} A;

static void assist_rebuild(void) {
    nb_solver_free(A.s);
    nb_solver_opts o;
    data_solver_opts(A.len, g_set.strategy, g_set.commutative, &o);
    A.s = nb_solver_new(A.d, (nb_strategy)g_set.strategy, &o);
    for (int r = 0; r < A.rows; r++) nb_solver_apply_syms(A.s, A.guess[r], nb_fb_encode(A.col[r], A.len));
    const uint32_t *c;
    A.ncand = nb_solver_candidates(A.s, &c);
    A.nsug = 0;
    A.pick = UINT32_MAX;
    if (A.ncand) {
        A.pick = nb_solver_choose(A.s);
        A.nsug = g_set.strategy == NB_STRAT_RANDOM ? 0 : nb_solver_suggest(A.s, A.sug, 6);
        if (A.pick != UINT32_MAX) {
            memcpy(A.in, nb_dict_syms(A.d, A.pick), (size_t)A.len);
            A.in_len = A.len;
        }
    }
}

static void assist_start(int len) {
    memset(&A, 0, sizeof A);
    A.len = len;
    A.d = data_dict(len);
    g_screen = SCR_ASSIST;
    assist_rebuild();
}

static void draw_assist(void) {
    int len = A.len, rows = 6;
    choose_tiles(len, 3 * rows + 6, 40);
    char sub[96];
    snprintf(sub, sizeof sub, "%d 格 · 策略 %s", len, nb_strategy_title(g_set.strategy));
    draw_header("辅助模式", sub);
    int bw = board_width(len), bx = 2, by = 2;
    for (int r = 0; r < rows; r++) {
        int y = by + r * tile_pitch_y();
        for (int i = 0; i < len; i++) {
            int x = bx + i * (tile_w() + 1), sym = -1, st = T_EMPTY, hl = 0;
            if (r < A.rows) {
                sym = A.guess[r][i];
                st = A.col[r][i] == NB_GREEN ? T_GREEN : A.col[r][i] == NB_PURPLE ? T_PURPLE : T_ABSENT;
            } else if (r == A.rows) {
                if (i < A.in_len) {
                    sym = A.in[i];
                    st = T_PENDING;
                }
                if (A.stage == 1) {
                    st = A.cur[i] == NB_GREEN ? T_GREEN : A.cur[i] == NB_PURPLE ? T_PURPLE : T_ABSENT;
                    hl = i == A.cursor;
                    add_hit(x, y, tile_w(), g_big ? 3 : 1, K_ITEM | i);
                }
            }
            draw_tile(x, y, sym, st, hl);
        }
    }
    int px = bx + bw + 4, py = 2, pw = SW - px - 1;
    if (pw < 30) {
        px = 2;
        py = by + board_height(rows) + 1;
        pw = SW - 3;
    }
    int y = py;
    put_fmt(px, y++, pw, COL_TEXT, C_DEFAULT, A_BOLD, "剩余候选 %u 个（%.2f bit）", A.ncand, A.ncand ? log2((double)A.ncand) : 0.0);
    if (A.ncand == 0) put_text(px, y++, pw, "没有与反馈一致的等式：请按 U 撤销并检查颜色。", COL_WARN, C_DEFAULT, 0);
    if (A.ncand && A.ncand <= 6) {
        const uint32_t *c;
        nb_solver_candidates(A.s, &c);
        for (uint32_t i = 0; i < A.ncand; i++) {
            char s[64];
            display_idx(A.d, c[i], s, sizeof s);
            put_fmt(px + 2, y++, pw - 2, COL_ACCENT, C_DEFAULT, 0, "%s", s);
        }
    }
    y++;
    if (A.nsug) {
        put_fmt(px, y++, pw, COL_DIM, C_DEFAULT, A_UNDER, "%-14s %7s %7s %8s", "推荐", "信息量", "猜中率", "期望步数");
        for (int i = 0; i < A.nsug && y < SH - 4; i++) {
            char s[64];
            display_idx(A.d, A.sug[i].guess, s, sizeof s);
            put_fmt(px, y++, pw, i == 0 ? COL_ACCENT : COL_TEXT, C_DEFAULT, i == 0 ? A_BOLD : 0, "%-14s %7.2f %6.1f%% %8.3f", s,
                    A.sug[i].stats.entropy, 100 * A.sug[i].stats.p_win, A.sug[i].stats.expected_guesses);
        }
    }
    y++;
    if (A.stage == 0)
        put_text(px, y, pw, "① 输入你在游戏里猜的等式（已预填推荐），按 Enter", COL_DIM, C_DEFAULT, 0);
    else
        put_text(px, y, pw, "② 标颜色：G 绿 P 紫 B 黑（空格/点击切换，←→ 移动），Enter 确认", COL_DIM, C_DEFAULT, 0);
    draw_footer(A.stage == 0 ? "Enter 下一步   Tab 填入推荐   Backspace 删除   U 撤销上一行   Esc 菜单"
                             : "G/P/B 标色   空格 切换   ←→ 移动   Enter 确认   Esc 返回输入");
}

static void key_assist(int k) {
    if (A.stage == 0) {
        if (k == K_ESC) g_screen = SCR_MENU;
        else if (k == K_BS) {
            if (A.in_len) A.in_len--;
        } else if (k == K_TAB && A.pick != UINT32_MAX) {
            memcpy(A.in, nb_dict_syms(A.d, A.pick), (size_t)A.len);
            A.in_len = A.len;
        } else if ((k == 'u' || k == 'U') && A.rows > 0) {
            A.rows--;
            assist_rebuild();
        } else if (k == K_ENTER) {
            if (A.in_len != A.len) msg(COL_WARN, "还差 %d 个字符", A.len - A.in_len);
            else if (A.rows >= NB_MAX_ROWS) msg(COL_WARN, "行数已满");
            else {
                A.stage = 1;
                A.cursor = 0;
                memset(A.cur, NB_BLACK, sizeof A.cur);
            }
        } else if (k >= 0 && k < 128) {
            int sym = nb_sym_from_char((char)k);
            if (sym >= 0 && A.in_len < A.len) A.in[A.in_len++] = (uint8_t)sym;
        }
        return;
    }
    if (k == K_ESC) A.stage = 0;
    else if (k == K_LEFT) A.cursor = A.cursor > 0 ? A.cursor - 1 : 0;
    else if (k == K_RIGHT) A.cursor = A.cursor + 1 < A.len ? A.cursor + 1 : A.cursor;
    else if (k == 'g' || k == 'G' || k == 'p' || k == 'P' || k == 'b' || k == 'B' || k == 'y' || k == 'Y') {
        A.cur[A.cursor] = (k == 'g' || k == 'G') ? NB_GREEN : (k == 'b' || k == 'B') ? NB_BLACK : NB_PURPLE;
        if (A.cursor + 1 < A.len) A.cursor++;
    } else if (k == ' ') A.cur[A.cursor] = (uint8_t)((A.cur[A.cursor] + 1) % 3);
    else if ((k & 0xFF) == 'c' && k >= 256) {
        int i = k >> 8;
        if (i < A.len) {
            A.cursor = i;
            A.cur[i] = (uint8_t)((A.cur[i] + 1) % 3);
        }
    } else if (k == K_ENTER) {
        memcpy(A.guess[A.rows], A.in, (size_t)A.len);
        memcpy(A.col[A.rows], A.cur, (size_t)A.len);
        A.rows++;
        A.stage = 0;
        A.in_len = 0;
        int allg = 1;
        for (int i = 0; i < A.len; i++) allg &= A.cur[i] == NB_GREEN;
        if (allg) msg(COL_ACCENT, "恭喜，解出来了！");
        assist_rebuild();
    }
}

/* ================================================================ 基准测试 */

static struct {
    int len, sample_idx, running;
    int done;
    nb_bench_result res[NB_STRAT_COUNT];
    int have[NB_STRAT_COUNT];
    int current;
    uint32_t prog_done, prog_total;
} B = {10, 1, 0, 0, {{0}}, {0}, -1, 0, 0};

static const int SAMPLES[] = {500, 2000, 10000, 0};

static void draw_bench(void);
static void bench_progress(void *ctx, uint32_t done, uint32_t total) {
    (void)ctx;
    B.prog_done = done;
    B.prog_total = total;
    static double last = 0;
    double now = term_now_ms();
    if (now - last < 80 && done < total) return;
    last = now;
    screen_clear(C_DEFAULT);
    g_nhits = 0;
    draw_bench();
    screen_flush();
}

static void bench_run(void) {
    const nb_dict *d = data_dict(B.len);
    uint32_t N = nb_dict_size(d), want = (uint32_t)SAMPLES[B.sample_idx];
    if (want == 0 || want > N) want = N;
    uint32_t *ans = (uint32_t *)malloc((size_t)N * sizeof(uint32_t));
    for (uint32_t i = 0; i < N; i++) ans[i] = i;
    uint64_t r = 2026;
    for (uint32_t i = 0; i < want && want < N; i++) {
        uint32_t j = i + nb_rand_below(&r, N - i);
        uint32_t t = ans[i];
        ans[i] = ans[j];
        ans[j] = t;
    }
    memset(B.have, 0, sizeof B.have);
    B.running = 1;
    for (int st = 0; st < NB_STRAT_COUNT && !g_quit; st++) {
        if ((st == NB_STRAT_VALUE && !data_has_value(B.len)) || (st == NB_STRAT_POLICY && !data_has_policy(B.len))) continue;
        if (st == NB_STRAT_LOOKAHEAD && B.len >= 9 && want > 2000) continue; /* 太慢，留给批处理 */
        B.current = st;
        nb_solver_opts o;
        data_solver_opts(B.len, st, g_set.commutative, &o);
        if (st == NB_STRAT_LOOKAHEAD) o.lookahead_k = 4;
        nb_bench(d, (nb_strategy)st, &o, ans, want, &B.res[st], NULL, bench_progress, NULL);
        B.have[st] = 1;
    }
    B.running = 0;
    B.current = -1;
    B.done = 1;
    free(ans);
}

static void draw_bench(void) {
    draw_header("基准测试", "同一组题目上比较各策略");
    int x = 3, y = 2;
    const nb_dict *d = data_dict(B.len);
    uint32_t want = (uint32_t)SAMPLES[B.sample_idx];
    char sample[32];
    if (want) snprintf(sample, sizeof sample, "%u 道", want);
    else snprintf(sample, sizeof sample, "全部 %u 道", nb_dict_size(d));
    put_fmt(x, y++, SW - 4, COL_TEXT, C_DEFAULT, 0, "长度 %d 格（L 切换）   题目 %s（M 切换）   交换律判胜 %s", B.len, sample,
            g_set.commutative ? "开" : "关");
    put_fmt(x, y++, SW - 4, COL_DIM, C_DEFAULT, 0, "题库 %u 个等式；开局库%s；价值网络%s；策略网络%s", nb_dict_size(d),
            data_has_book(B.len) ? "已加载" : "未找到", data_has_value(B.len) ? "已加载" : "未找到",
            data_has_policy(B.len) ? "已加载" : "未找到");
    y++;
    put_fmt(x, y++, SW - 4, COL_DIM, C_DEFAULT, A_UNDER, "%-20s %8s %5s %5s  %-28s %9s", "策略", "平均步数", "最坏", "失败",
            "步数分布 1·2·3·4·5·6", "毫秒/局");
    for (int st = 0; st < NB_STRAT_COUNT; st++) {
        if (B.current == st) {
            int bw = 30;
            double f = B.prog_total ? (double)B.prog_done / B.prog_total : 0;
            put_fmt(x, y, 22, COL_WARN, C_DEFAULT, A_BOLD, "%-20s", nb_strategy_title(st));
            for (int i = 0; i < bw; i++)
                put_text(x + 22 + i, y, 1, i < (int)(f * bw) ? (g_ascii ? "#" : "█") : (g_ascii ? "." : "░"), COL_WARN, C_DEFAULT, 0);
            put_fmt(x + 23 + bw, y, 20, COL_DIM, C_DEFAULT, 0, "%u/%u", B.prog_done, B.prog_total);
            y++;
            continue;
        }
        if (!B.have[st]) {
            put_fmt(x, y++, SW - 4, COL_DIM, C_DEFAULT, 0, "%-20s %8s", nb_strategy_title(st), "—");
            continue;
        }
        nb_bench_result *r = &B.res[st];
        int cx = x + put_fmt(x, y, SW - 4, COL_TEXT, C_DEFAULT, 0, "%-20s %8.4f %5d %5u  ", nb_strategy_title(st), r->avg,
                             r->worst, r->fails);
        uint32_t mx = 1;
        for (int k = 1; k <= 6; k++)
            if (r->hist[k] > mx) mx = r->hist[k];
        static const char *BL[] = {" ", "▁", "▂", "▃", "▄", "▅", "▆", "▇", "█"};
        for (int k = 1; k <= 6; k++) {
            int e = (int)(8.0 * r->hist[k] / mx + 0.5);
            const char *b = g_ascii ? (e > 4 ? "#" : e > 0 ? "+" : ".") : BL[e];
            put_text(cx + (k - 1) * 4, y, 4, b, COL_BAR, C_DEFAULT, 0);
            put_text(cx + (k - 1) * 4 + 1, y, 3, b, COL_BAR, C_DEFAULT, 0);
        }
        put_fmt(cx + 24, y, 20, COL_DIM, C_DEFAULT, 0, "%9.2f", r->ms_per_game);
        y++;
    }
    draw_footer(B.running ? "运行中…" : "Enter 开始   L 长度   M 题目数   Esc 菜单（命令行：nerdle --batch bench）");
}

static void key_bench(int k) {
    if (B.running) return;
    if (k == K_ESC) g_screen = SCR_MENU;
    else if (k == 'l' || k == 'L') {
        B.len = B.len == 10 ? 8 : B.len == 8 ? 7 : 10;
        memset(B.have, 0, sizeof B.have);
        msg(COL_DIM, "正在生成 %d 格题库…", B.len);
    } else if (k == 'm' || k == 'M') B.sample_idx = (B.sample_idx + 1) % 4;
    else if (k == K_ENTER) bench_run();
}

/* ================================================================ 设置、统计、帮助 */

static int g_set_sel = 0;
static const char *COLOR_NAMES[] = {"自动", "真彩色", "256 色", "16 色", "黑白"};
static const char *TILE_NAMES[] = {"自动", "大方块", "紧凑"};

static void apply_color(void) {
    g_color_mode = g_set.color_mode == COLOR_AUTO ? term_detect_color() : g_set.color_mode;
    g_ascii = g_set.ascii;
    screen_force_redraw();
}

static void draw_settings(void) {
    draw_header("设置", "←→ 修改，自动保存");
    char v[6][96];
    snprintf(v[0], 96, "%s", nb_strategy_title(g_set.strategy));
    snprintf(v[1], 96, "%s", g_set.commutative ? "开（如 20+10=30 也算猜中 10+20=30）" : "关（必须逐字符一致）");
    snprintf(v[2], 96, "%s", COLOR_NAMES[g_set.color_mode]);
    snprintf(v[3], 96, "%s", TILE_NAMES[g_set.tiles]);
    snprintf(v[4], 96, "%s", g_set.mouse ? "开（下次启动生效）" : "关（下次启动生效）");
    snprintf(v[5], 96, "%s", g_set.ascii ? "ASCII" : "Unicode");
    const char *names[] = {"提示 / 演示策略", "交换律等价判胜", "颜色", "方块大小", "鼠标", "边框字符"};
    int x = 4, y = 3;
    for (int i = 0; i < 6; i++) {
        int sel = i == g_set_sel;
        if (sel) fill_rect(x - 2, y + i * 2, SW - x, 1, g_color_mode == COLOR_NONE ? C_DEFAULT : COL_SEL);
        uint32_t bg = sel && g_color_mode != COLOR_NONE ? COL_SEL : C_DEFAULT;
        put_fmt(x, y + i * 2, 20, COL_DIM, bg, sel ? A_BOLD : 0, "%s", names[i]);
        put_fmt(x + 20, y + i * 2, SW - x - 22, COL_TEXT, bg, sel ? A_BOLD | (g_color_mode == COLOR_NONE ? A_REV : 0) : 0,
                "‹ %s ›", v[i]);
        add_hit(x - 2, y + i * 2, SW - x, 1, K_ITEM | i);
    }
    y += 13;
    put_text(x, y, SW - x - 2, "颜色说明：绿 = 字符和位置都对；紫 = 有这个字符但位置不对；黑 = 没有这个字符。", COL_DIM, C_DEFAULT, 0);
    draw_footer("↑↓ 选择   ←→ / Enter 修改   Esc 返回");
}

static void key_settings(int k) {
    int d = 0;
    if (k == K_ESC) {
        g_screen = SCR_MENU;
        return;
    }
    if (k == K_UP) g_set_sel = (g_set_sel + 5) % 6;
    else if (k == K_DOWN) g_set_sel = (g_set_sel + 1) % 6;
    else if (k == K_LEFT) d = -1;
    else if (k == K_RIGHT || k == K_ENTER || k == ' ') d = 1;
    else if (k & K_ITEM) {
        g_set_sel = k & 0xFF;
        d = 1;
    }
    if (!d) return;
    switch (g_set_sel) {
    case 0: g_set.strategy = (g_set.strategy + NB_STRAT_COUNT + d) % NB_STRAT_COUNT; break;
    case 1: g_set.commutative = !g_set.commutative; break;
    case 2: g_set.color_mode = (g_set.color_mode + 5 + d) % 5; break;
    case 3: g_set.tiles = (g_set.tiles + 3 + d) % 3; break;
    case 4: g_set.mouse = !g_set.mouse; break;
    case 5: g_set.ascii = !g_set.ascii; break;
    }
    apply_color();
    settings_save();
}

static void draw_stats(void) {
    draw_header("统计", "");
    int x = 4, y = 3;
    int win = g_stats.played ? (int)(100.0 * g_stats.won / g_stats.played + 0.5) : 0;
    put_fmt(x, y, 0, COL_TEXT, C_DEFAULT, A_BOLD, "已玩 %d 局   胜率 %d%%   当前连胜 %d   最长连胜 %d   用过提示 %d 次", g_stats.played,
            win, g_stats.streak, g_stats.best_streak, g_stats.hints);
    y += 2;
    int mx = 1;
    for (int i = 0; i <= 6; i++)
        if (g_stats.dist[i] > mx) mx = g_stats.dist[i];
    int bw = SW - x - 16;
    if (bw > 50) bw = 50;
    for (int i = 1; i <= 7; i++) {
        int v = i == 7 ? g_stats.dist[0] : g_stats.dist[i];
        put_fmt(x, y, 8, COL_DIM, C_DEFAULT, 0, i == 7 ? "失败" : "第 %d 次", i);
        int w = (int)((double)v / mx * bw + 0.5);
        if (v && w < 1) w = 1;
        if (g_color_mode == COLOR_NONE) {
            for (int j = 0; j < w; j++) put_text(x + 9 + j, y, 1, "#", C_DEFAULT, C_DEFAULT, 0);
        } else fill_rect(x + 9, y, w, 1, i == 7 ? COL_PURPLE : COL_GREEN);
        put_fmt(x + 10 + w, y, 8, COL_TEXT, C_DEFAULT, 0, "%d", v);
        y += 2;
    }
    draw_footer("Esc 返回");
}

static void draw_help(void) {
    draw_header("规则与帮助", "");
    const char *lines[] = {
        "目标：猜出一个 10 字符的等式，最多 6 次。每次猜测本身也必须是成立的等式。",
        "字符：数字 0–9、+ − × ÷ 和一个 =。键盘输入 * 和 / 即 × ÷，x 也可代表 ×。",
        "规则：先乘除后加减；中间结果可以是分数或负数；等号右边是非负整数（可以是 0）。",
        "      数字不能有前导零（如 05），左侧也不能出现单独的 0。",
        "反馈：绿 = 字符和位置都对；紫 = 等式里有这个字符但位置不对；黑 = 没有（或已用完）。",
        "      重复字符按 Wordle 规则：先标绿，再按答案里剩余的个数标紫。",
        "交换律：设置中开启时，猜到与答案只差加法/乘法交换的等式（如 20+10=30 对 10+20=30）也算赢。",
        "",
        "机器解题的思路（详见 docs/解题思路与方案.md）：",
        "  · 枚举出全部 1,404,041 个合法等式；与所有反馈一致的等式就是“候选集”。",
        "  · 每个猜测按反馈把候选集分成若干桶；桶越分散，平均剩下的候选越少。",
        "  · 用信息熵 H = −Σ p·log₂p 衡量分散程度（3Blue1Brown 解 Wordle 的方法），",
        "    再考虑“这一步就猜中”的概率，选期望总步数最少的猜测。",
        "  · 机器学习版本通过自我对弈学习“还剩这样的候选集时还需要几步”。",
        "",
        "快捷键：Tab 提示（游戏中）  Esc 返回  鼠标可以点击屏幕键盘与菜单。",
        "命令行：nerdle --batch help 查看批处理命令（基准、开局库、回放导出等）。",
    };
    int y = 2;
    for (size_t i = 0; i < sizeof lines / sizeof lines[0] && y < SH - 2; i++, y++)
        put_text(3, y, SW - 5, lines[i], i >= 8 && i <= 13 ? COL_DIM : COL_TEXT, C_DEFAULT, 0);
    draw_footer("Esc 返回");
}

/* ================================================================ 菜单与选择 */

typedef struct {
    const char *label, *hint;
} item_t;

static const item_t MENU[] = {
    {"每日一题", "10 格，每天一道，与 macOS 接口同一算法出题"},
    {"随机一题", "10 格，按交换律等价类均匀抽题"},
    {"按难度出题", "简单 / 普通 / 困难"},
    {"输入分享码", "NB- 开头的 10 位码，可分享给朋友"},
    {"经典 8 格", "官方 Classic 的长度"},
    {"机器解题演示", "看求解器一步步缩小候选集"},
    {"辅助模式", "帮你玩任意 Nerdle：输入猜测与颜色，给出推荐"},
    {"基准测试", "在同一组题目上比较各策略的平均步数"},
    {"设置", "策略、交换律、颜色、方块大小"},
    {"统计", "胜率与步数分布"},
    {"规则与帮助", ""},
    {"退出", ""},
};
#define MENU_N ((int)(sizeof MENU / sizeof MENU[0]))
static int g_menu_sel = 0;

/* 通用选择页（难度、演示的题目来源、辅助模式长度） */
static struct {
    char title[64];
    const char *items[8];
    int n, sel, kind;
} P;

enum { PICK_DIFF, PICK_DEMO, PICK_ASSIST_LEN };

static void open_pick(int kind) {
    P.kind = kind;
    P.sel = 0;
    if (kind == PICK_DIFF) {
        snprintf(P.title, sizeof P.title, "按难度出题");
        P.items[0] = "简单：运算符少，没有除法";
        P.items[1] = "普通";
        P.items[2] = "困难：多个运算符、含除法、先乘除后加减混合";
        P.n = 3;
    } else if (kind == PICK_DEMO) {
        snprintf(P.title, sizeof P.title, "机器解题演示：选择题目");
        P.items[0] = "随机一道 10 格题";
        P.items[1] = "今天的每日题（10 格）";
        P.items[2] = "输入等式或分享码";
        P.items[3] = "随机一道经典 8 格题";
        P.n = 4;
    } else {
        snprintf(P.title, sizeof P.title, "辅助模式：选择等式长度");
        P.items[0] = "8 格（官方 Classic）";
        P.items[1] = "10 格（本项目 / 官方自定义）";
        P.items[2] = "7 格（Midi）";
        P.items[3] = "6 格（Mini）";
        P.items[4] = "5 格（Micro）";
        P.n = 5;
    }
    g_screen = SCR_PICK;
}

static void demo_eq_done(const char *text) {
    uint8_t syms[NB_MAX_LEN];
    int len = 0;
    if (nb_share_decode(text, syms, &len) != NB_OK) len = nb_parse_syms(text, syms, NB_MAX_LEN);
    if (len < NB_MIN_LEN) {
        msg(COL_WARN, "无法识别：%s", text);
        return;
    }
    int e = nb_check(syms, len, 0, NULL, NULL);
    if (e != NB_OK) {
        msg(COL_WARN, "%s", nb_strerror(e));
        return;
    }
    const nb_dict *d = data_dict(len);
    int64_t k = nb_dict_find(d, syms);
    if (k < 0) {
        msg(COL_WARN, "不在题库中");
        return;
    }
    demo_start(len, (uint32_t)k);
}

static void loading(const char *what) {
    screen_clear(C_DEFAULT);
    put_center(SH / 2, what, COL_DIM, C_DEFAULT, 0);
    screen_flush();
}

static void pick_activate(int i) {
    if (P.kind == PICK_DIFF) {
        start_random(10, i + 1);
    } else if (P.kind == PICK_DEMO) {
        if (!g_rng) g_rng = (uint64_t)term_now_ms() * 2654435761u + 7;
        if (i == 0) demo_start(10, nb_pick_random(data_dict(10), &g_rng, NB_DIFF_ANY));
        else if (i == 1) {
            int y, m, d;
            today(&y, &m, &d);
            demo_start(10, nb_pick_daily(data_dict(10), y, m, d));
        } else if (i == 2) open_input("机器解题演示", "输入一个等式（如 12+34+5=51）或分享码", SCR_MENU, demo_eq_done);
        else {
            loading("正在准备 8 格题库…");
            demo_start(8, nb_pick_random(data_dict(8), &g_rng, NB_DIFF_ANY));
        }
    } else {
        static const int L[] = {8, 10, 7, 6, 5};
        loading("正在准备题库…");
        assist_start(L[i]);
    }
}

static void draw_pick(void) {
    draw_header(P.title, "");
    int x = 6, y = 4;
    for (int i = 0; i < P.n; i++) {
        int sel = i == P.sel;
        uint32_t bg = sel && g_color_mode != COLOR_NONE ? COL_SEL : C_DEFAULT;
        if (sel) fill_rect(x - 2, y + i * 2, SW - x - 2, 1, bg);
        put_fmt(x, y + i * 2, SW - x - 4, sel ? COL_TEXT : COL_DIM, bg, sel ? A_BOLD | (g_color_mode == COLOR_NONE ? A_REV : 0) : 0,
                "%s %s", sel ? "▶" : " ", P.items[i]);
        add_hit(x - 2, y + i * 2, SW - x - 2, 1, K_ITEM | i);
    }
    draw_footer("↑↓ 选择   Enter 确定   Esc 返回");
}

static void key_pick(int k) {
    if (k == K_ESC) g_screen = SCR_MENU;
    else if (k == K_UP) P.sel = (P.sel + P.n - 1) % P.n;
    else if (k == K_DOWN) P.sel = (P.sel + 1) % P.n;
    else if (k == K_ENTER) pick_activate(P.sel);
    else if (k & K_ITEM) {
        P.sel = k & 0xFF;
        pick_activate(P.sel);
    }
}

static void draw_menu(void) {
    draw_header("主菜单", "10 格四则运算等式猜谜 · 本地出题 · 人工解题 · 机器解题");
    int x = SW > 70 ? (SW - 64) / 2 : 2, y = 3;
    /* 标题方块 */
    const char *word = "NERDLE";
    for (int i = 0; i < 6; i++) {
        int st = i % 3 == 0 ? T_GREEN : i % 3 == 1 ? T_PURPLE : T_ABSENT;
        uint32_t bg = tile_bg(st);
        char c[2] = {word[i], 0};
        if (g_color_mode == COLOR_NONE) put_text(x + i * 4, y, 3, c, C_DEFAULT, C_DEFAULT, A_BOLD);
        else {
            fill_rect(x + i * 4, y, 3, 1, bg);
            put_text(x + i * 4 + 1, y, 1, c, COL_TEXT, bg, A_BOLD);
        }
    }
    y += 2;
    int rows_avail = SH - y - 3, gap = rows_avail >= MENU_N * 2 ? 2 : 1;
    for (int i = 0; i < MENU_N; i++) {
        int sel = i == g_menu_sel, yy = y + i * gap;
        if (yy >= SH - 2) break;
        uint32_t bg = sel && g_color_mode != COLOR_NONE ? COL_SEL : C_DEFAULT;
        if (sel) fill_rect(x - 2, yy, 64, 1, bg);
        int w = put_fmt(x, yy, 20, sel ? COL_TEXT : 0xC8C8D0, bg, sel ? A_BOLD | (g_color_mode == COLOR_NONE ? A_REV : 0) : 0,
                        "%s %s", sel ? "▶" : " ", MENU[i].label);
        if (MENU[i].hint[0]) put_text(x + 20, yy, 44, MENU[i].hint, COL_DIM, bg, 0);
        (void)w;
        add_hit(x - 2, yy, 64, 1, K_ITEM | i);
    }
    draw_footer("↑↓ 选择   Enter 确定   Q 退出   鼠标可点击");
}

static void menu_activate(int i) {
    switch (i) {
    case 0:
        loading("正在生成 10 格题库（约 1.4 百万个等式）…");
        start_daily(10);
        break;
    case 1:
        loading("正在生成 10 格题库…");
        start_random(10, NB_DIFF_ANY);
        break;
    case 2: open_pick(PICK_DIFF); break;
    case 3: open_input("输入分享码", "例如 NB-1A2B3C4D5E", SCR_MENU, share_done); break;
    case 4: start_random(8, NB_DIFF_ANY); break;
    case 5: open_pick(PICK_DEMO); break;
    case 6: open_pick(PICK_ASSIST_LEN); break;
    case 7:
        loading("正在准备题库…");
        data_dict(B.len);
        g_screen = SCR_BENCH;
        break;
    case 8: g_screen = SCR_SETTINGS; break;
    case 9: g_screen = SCR_STATS; break;
    case 10: g_screen = SCR_HELP; break;
    default: g_quit = 1;
    }
}

static void key_menu(int k) {
    if (k == K_UP) g_menu_sel = (g_menu_sel + MENU_N - 1) % MENU_N;
    else if (k == K_DOWN || k == K_TAB) g_menu_sel = (g_menu_sel + 1) % MENU_N;
    else if (k == K_ENTER || k == ' ') menu_activate(g_menu_sel);
    else if (k == 'q' || k == 'Q') g_quit = 1;
    else if (k == K_ESC) msg(COL_DIM, "按 Q 退出");
    else if (k & K_ITEM) {
        g_menu_sel = k & 0xFF;
        menu_activate(g_menu_sel);
    } else if (k >= '1' && k <= '9') {
        g_menu_sel = k - '1';
        menu_activate(g_menu_sel);
    }
}

/* ================================================================ 主循环 */

static void draw(void) {
    screen_clear(C_DEFAULT);
    g_nhits = 0;
    if (SW < 44 || SH < 16) {
        put_center(SH / 2, "终端太小：至少需要 44×16", COL_WARN, C_DEFAULT, A_BOLD);
        return;
    }
    switch (g_screen) {
    case SCR_MENU: draw_menu(); break;
    case SCR_GAME: draw_game(); break;
    case SCR_DEMO: draw_demo(); break;
    case SCR_ASSIST: draw_assist(); break;
    case SCR_BENCH: draw_bench(); break;
    case SCR_SETTINGS: draw_settings(); break;
    case SCR_STATS: draw_stats(); break;
    case SCR_HELP: draw_help(); break;
    case SCR_INPUT: draw_input(); break;
    case SCR_PICK: draw_pick(); break;
    }
}

static void dispatch(int k) {
    if (k == 3) { /* Ctrl-C */
        g_quit = 1;
        return;
    }
    if (k == K_RESIZE) {
        screen_resize();
        return;
    }
    if (K_IS_MOUSE(k)) {
        int hk = hit_key(K_MOUSE_X(k), K_MOUSE_Y(k));
        if (hk == K_NONE) return;
        k = hk;
    }
    int prev_screen = g_screen;
    unsigned prev_serial = g_msg_serial;
    switch (g_screen) {
    case SCR_MENU: key_menu(k); break;
    case SCR_GAME: key_game(k); break;
    case SCR_DEMO: key_demo(k); break;
    case SCR_ASSIST: key_assist(k); break;
    case SCR_BENCH: key_bench(k); break;
    case SCR_SETTINGS: key_settings(k); break;
    case SCR_STATS:
    case SCR_HELP:
        if (k == K_ESC || k == K_ENTER || k == 'q') g_screen = SCR_MENU;
        break;
    case SCR_INPUT: key_input(k); break;
    case SCR_PICK: key_pick(k); break;
    }
    /* 换了页面且这次按键没有产生新提示：清掉上一页的提示 */
    if (g_screen != prev_screen && g_msg_serial == prev_serial) g_msg[0] = 0;
}

int app_main(void) {
    settings_load();
    stats_load();
    if (term_open(g_set.mouse) != 0) {
        fprintf(stderr, "无法进入终端原始模式。可以使用 nerdle --batch play 的行模式。\n");
        return 1;
    }
    apply_color();
    int keys[64];
    while (!g_quit) {
        demo_tick();
        draw();
        screen_flush();
        int animating = (g_screen == SCR_GAME && revealing()) || (g_screen == SCR_DEMO && (D.autoplay || term_now_ms() - D.reveal_start < 900)) ||
                        (g_msg[0] && term_now_ms() < g_msg_until);
        term_wait_input(animating ? 30 : 500);
        int n = term_read_keys(keys, 64);
        for (int i = 0; i < n && !g_quit; i++) dispatch(keys[i]);
    }
    term_close();
    game_free_solver();
    demo_reset();
    nb_solver_free(A.s);
    return 0;
}
