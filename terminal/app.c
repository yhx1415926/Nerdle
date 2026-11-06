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

#define COL_PURPLE_TEXT 0xBDB0C8u
#define COL_MUTED 0x536067u
#define COL_BG 0x262B30u
#define COL_PANEL 0x30373Du
#define COL_BORDER 0x617079u
#define COL_GREEN 0x607F71u
#define COL_PURPLE 0x806A87u
#define COL_ABSENT 0x3B4147u
#define COL_EMPTY 0x2C3339u
#define COL_PENDING 0x414C53u
#define COL_KEY 0x3B464Du
#define COL_TEXT 0xE5E2DBu
#define COL_DIM 0xABB3B8u
#define COL_TITLE 0xB7C6BBu
#define COL_ACCENT 0xB3CBB9u
#define COL_WARN 0xD3BC97u
#define COL_BAR 0x8F9EA9u
#define COL_SEL 0x40534Cu

enum { T_EMPTY, T_PENDING, T_ABSENT, T_PURPLE, T_GREEN };

enum { SCR_MENU, SCR_GAME, SCR_DEMO, SCR_ASSIST, SCR_BENCH, SCR_SETTINGS, SCR_STATS, SCR_HELP, SCR_INPUT, SCR_PICK, SCR_CUSTOM };

#define K_ITEM 0x2000000 /* 鼠标点中菜单项 */

static uint32_t canvas_bg(void) { return g_color_mode == COLOR_NONE ? C_DEFAULT : COL_BG; }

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

/* 所有页面共用终端列宽、留白和内容区域。不要用 printf 的字符串宽度排中文。 */
typedef struct { int x, y, w, h; } ui_rect;
static int ui_min(int a, int b) { return a < b ? a : b; }
static int ui_max(int a, int b) { return a > b ? a : b; }
static uint32_t ui_bg(uint32_t c) {
    if (g_color_mode == COLOR_NONE) return C_DEFAULT;
    /* 基础 16 色中保留反馈语义，不把低饱和的绿、紫都量化成灰。 */
    if (g_color_mode == COLOR_16 && c == COL_GREEN) return 0x00AA00u;
    if (g_color_mode == COLOR_16 && c == COL_PURPLE) return 0xAA00AAu;
    return c;
}
static int ui_header_h(void) { return SH >= 30 ? 3 : 1; }
static int ui_footer_h(void) { return SH >= 30 ? 3 : 1; }
static int ui_top(void) { return ui_header_h() + 1; }
static int ui_bottom(void) { return SH - ui_footer_h() - 1; }
static int ui_available_h(void) { return ui_max(1, ui_bottom() - ui_top()); }
static ui_rect ui_center(int max_w, int h) {
    int w = ui_min(max_w, SW - (SW < 60 ? 4 : 8));
    h = ui_min(h, ui_available_h());
    return (ui_rect){(SW - w) / 2, ui_top() + (ui_available_h() - h) / 2, w, h};
}
static void ui_text(int x, int y, int w, const char *s, uint32_t fg, uint32_t bg, int attr) {
    if (w > 0) put_text(x, y, w, s, fg, ui_bg(bg), attr);
}
/* align: 0 左，1 中，2 右；按可见列宽对齐，UTF-8 的字节数不参与布局。 */
static void ui_align(int x, int y, int w, const char *s, int align, uint32_t fg, uint32_t bg, int attr) {
    int free_w = ui_max(0, w - text_width(s));
    int pad = align == 2 ? free_w : align == 1 ? free_w / 2 : 0;
    ui_text(x + pad, y, w - pad, s, fg, bg, attr);
}
static void ui_value(int x, int y, int w, uint32_t fg, const char *fmt, ...) {
    char s[128]; va_list ap; va_start(ap, fmt); vsnprintf(s, sizeof s, fmt, ap); va_end(ap);
    ui_align(x, y, w, s, 2, fg, C_DEFAULT, 0);
}
/* 返回总行数；skip 用于长帮助页滚动，h 限制本次实际绘制的行数。 */
static int ui_wrap(int x, int y, int w, int h, const char *s, uint32_t fg, uint32_t bg, int attr, int skip) {
    if (w <= 0) return 0;
    char line[1024]; int bytes = 0, cols = 0, row = 0;
    while (*s) {
        const char *start = s; uint32_t cp = utf8_next(&s);
        int cw = cp_width(cp), n = (int)(s - start);
        if (cp == '\n' || cols + cw > w || bytes + n >= (int)sizeof line - 1) {
            line[bytes] = 0;
            if (row >= skip && row < skip + h) ui_text(x, y + row - skip, w, line, fg, bg, attr);
            row++; bytes = cols = 0;
            if (cp == '\n') continue;
        }
        if (cp < 32 || cw == 0) continue;
        if (cols == 0 && cp == ' ') continue;
        memcpy(line + bytes, start, (size_t)n); bytes += n; cols += cw;
    }
    if (bytes) {
        line[bytes] = 0;
        if (row >= skip && row < skip + h) ui_text(x, y + row - skip, w, line, fg, bg, attr);
        row++;
    }
    return row;
}
static void ui_outline(int x, int y, int w, int h, uint32_t fg, uint32_t bg) {
    const char *tl = g_ascii ? "+" : "╭", *tr = g_ascii ? "+" : "╮";
    const char *bl = g_ascii ? "+" : "╰", *br = g_ascii ? "+" : "╯";
    const char *hz = g_ascii ? "-" : "─", *vt = g_ascii ? "|" : "│";
    if (w < 2 || h < 2) return;
    for (int i = 0; i < w; i++) {
        ui_text(x + i, y, 1, i == 0 ? tl : i == w - 1 ? tr : hz, fg, bg, 0);
        ui_text(x + i, y + h - 1, 1, i == 0 ? bl : i == w - 1 ? br : hz, fg, bg, 0);
    }
    for (int j = 1; j < h - 1; j++) {
        ui_text(x, y + j, 1, vt, fg, bg, 0);
        ui_text(x + w - 1, y + j, 1, vt, fg, bg, 0);
    }
}
static void ui_panel(ui_rect r, uint32_t bg, uint32_t border) {
    fill_rect(r.x, r.y, r.w, r.h, ui_bg(bg));
    ui_outline(r.x, r.y, r.w, r.h, border, bg);
}
static void ui_list_metrics(int n, int intro, int *height, int *pitch) {
    int available = ui_available_h();
    if (n * 4 - 1 + intro <= available) { *height = 3; *pitch = 4; }
    else if (n * 3 + intro <= available) { *height = 3; *pitch = 3; }
    else { *height = 1; *pitch = n * 2 - 1 + intro <= available ? 2 : 1; }
}
static void ui_card(int x, int y, int w, int h, int selected) {
    fill_rect(x, y, w, h, ui_bg(selected ? COL_SEL : COL_PANEL));
    if (h == 1 && selected) ui_text(x + 1, y, 1, ">", COL_ACCENT, COL_SEL, A_BOLD);
}
static void ui_button(int x, int y, int w, int h, const char *label, int primary, int key);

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
static int g_tile_cols = 5, g_tile_gap = 0;

static uint32_t tile_bg(int st) {
    switch (st) {
    case T_GREEN: return ui_bg(COL_GREEN);
    case T_PURPLE: return ui_bg(COL_PURPLE);
    case T_ABSENT: return COL_ABSENT;
    case T_PENDING: return COL_PENDING;
    default: return COL_PANEL;
    }
}

static int tile_w(void) { return g_big ? g_tile_cols : 3; }
static int tile_pitch_y(void) { return g_big ? 3 + g_tile_gap : 2; }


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
        put_text(x + (g_big ? (tile_w() - 3) / 2 : 0), y + (g_big ? 1 : 0), 3, b, C_DEFAULT, C_DEFAULT, attr);
        return;
    }
    uint32_t bg = highlight && st == T_EMPTY ? COL_SEL : tile_bg(st);
    uint32_t fg = highlight ? COL_ACCENT : st == T_ABSENT ? COL_DIM : COL_TEXT;
    int w = tile_w(), h = g_big ? 3 : 1;
    fill_rect(x, y, w, h, bg);
    if (highlight && sym < 0) ch = "_";
    ui_align(x, y + h / 2, w, ch, 1, fg, bg, A_BOLD | (highlight && sym >= 0 ? A_UNDER : 0));

}

static int fb_state(nb_fb fb, int len, int i) {
    uint8_t col[NB_MAX_LEN];
    nb_fb_decode(fb, len, col);
    return col[i] == NB_GREEN ? T_GREEN : col[i] == NB_PURPLE ? T_PURPLE : T_ABSENT;
}

static int board_width(int len) { return len * tile_w() + (len - 1); }
static int board_height(int rows) { return (rows - 1) * tile_pitch_y() + (g_big ? 3 : 1); }

static const int KB_ROW1[] = {1, 2, 3, 4, 5, 6, 7, 8, 9, 0};
static const int KB_ROW2[] = {NB_SYM_PLUS, NB_SYM_MINUS, NB_SYM_TIMES, NB_SYM_DIVIDE, NB_SYM_EQUALS};

static int sym_key(int sym) { return nb_char_from_sym(sym); }

static int g_key_tall = 0, g_key_cols = 3;
static int keyboard_width(void) { return 10 * g_key_cols + 9; }
static int keyboard_height(void) { return g_key_tall ? 7 : 3; }
static void ui_button(int x, int y, int w, int h, const char *label, int primary, int key) {
    uint32_t bg = primary ? COL_SEL : COL_KEY;
    fill_rect(x, y, w, h, ui_bg(bg));
    ui_align(x + 1, y + h / 2, w - 2, label, 1, primary ? COL_ACCENT : COL_TEXT, bg,
             A_BOLD | (g_color_mode == COLOR_NONE && primary ? A_REV : 0));
    add_hit(x, y, w, h, key);
}
static void draw_key(int x, int y, int w, int sym, int kc) {
    int h = g_key_tall ? 3 : 1;
    uint32_t bg = kc ? tile_bg(kc == 3 ? T_GREEN : kc == 2 ? T_PURPLE : T_ABSENT) : COL_KEY;
    fill_rect(x, y, w, h, ui_bg(bg));
    const char *label = nb_sym_display(sym);
    char mono[16];
    if (g_color_mode == COLOR_NONE) {
        snprintf(mono, sizeof mono, kc == 3 ? "[%s]" : kc == 2 ? "(%s)" : kc == 1 ? " %s " : " %s ", label);
        label = mono;
    }
    ui_align(x, y + h / 2, w, label, 1, kc == 1 ? COL_DIM : COL_TEXT, bg, kc == 1 ? A_DIM : A_BOLD);
    add_hit(x, y, w, h, sym_key(sym));
}
static int draw_keyboard(int x, int y, const uint8_t *key_color, int with_actions) {
    int kw = g_key_cols, h = g_key_tall ? 3 : 1;
    for (int i = 0; i < 10; i++) {
        int sym = KB_ROW1[i];
        draw_key(x + i * (kw + 1), y, kw, sym, key_color ? key_color[sym] : 0);
    }
    int aw = g_key_tall ? 8 : 6, ops_w = 5 * kw + 4;
    int row_w = ops_w + (with_actions ? 2 + aw * 2 + 1 : 0);
    int rx = x + (keyboard_width() - row_w) / 2;
    int ry = y + h + 1;
    for (int i = 0; i < 5; i++) {
        int sym = KB_ROW2[i];
        draw_key(rx + i * (kw + 1), ry, kw, sym, key_color ? key_color[sym] : 0);
    }
    if (with_actions) {
        int ax = rx + ops_w + 2;
        ui_button(ax, ry, aw, h, "退格", 0, K_BS);
        ui_button(ax + aw + 1, ry, aw, h, "提交", 1, K_ENTER);
    }
    return keyboard_height();
}
/* 按可用空间选棋盘尺寸，所有页面都必须经过同一个边界检查。 */
static void choose_tiles(int len, int max_h, int max_w) {
    g_tile_cols = 5; g_tile_gap = 0;
    g_big = g_set.tiles != 2 && max_h >= 18 && max_w >= len * 6 - 1;
    if (g_big && max_w >= len * 8 - 1 && max_h >= 23) g_tile_cols = 7;
    if (g_big && max_h >= 23) g_tile_gap = 1;
}
static void draw_header(const char *title, const char *sub) {
    int h = ui_header_h(), yy = h / 2;
    fill_rect(0, 0, SW, h, ui_bg(COL_PANEL));
    ui_rect r = ui_center(152, 1);
    if (SW >= 64) ui_text(r.x, yy, 6, "NERDLE", COL_TITLE, COL_PANEL, A_BOLD);
    ui_align(2, yy, SW - 4, title, 1, COL_TEXT, COL_PANEL, A_BOLD);
    if (sub && *sub && SW >= 112) ui_align(r.x, yy, r.w, sub, 2, COL_DIM, COL_PANEL, 0);
}
static void draw_footer(const char *keys) {
    int h = ui_footer_h(), y = SH - h;
    ui_rect r = ui_center(152, 1);
    if (h == 3) hline(r.x, y, r.w, COL_BORDER);
    ui_align(r.x, y + (h == 3 ? 1 : 0), r.w, keys, 1, COL_DIM, C_DEFAULT, 0);
    if (g_screen != SCR_GAME && g_screen != SCR_INPUT && g_msg[0] && term_now_ms() < g_msg_until)
        ui_align(r.x, y - 1, r.w, g_msg, 1, g_msg_col, C_DEFAULT, 0);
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

/* 表头和数据共享同一组列边界，数字右对齐，等式按终端列宽左对齐。 */
static int draw_suggestions(int x, int y, int w, int h, const nb_dict *dict,
        const nb_suggestion *items, int n, uint32_t chosen) {
    if (h < 3 || w < 24 || n <= 0) return 0;
    int full = w >= 48, middle = w >= 34;
    int eqw = full ? ui_max(12, w / 3) : middle ? 12 : w - 14;
    int metrics = full ? 3 : middle ? 2 : 1;
    int nw = (w - eqw - metrics * 2) / metrics;
    int header_h = h >= n + 4 ? 3 : 1;
    fill_rect(x, y, w, header_h, ui_bg(COL_PANEL));
    ui_text(x + 2, y + header_h / 2, eqw - 2, "推荐等式", COL_DIM, COL_PANEL, 0);
    for (int c = 0; c < metrics; c++) {
        const char *title = full ? (c == 0 ? "信息量" : c == 1 ? "猜中率" : "期望步数")
                                : middle && c == 0 ? "信息量" : "期望步数";
        ui_align(x + eqw + 2 + c * (nw + 2), y + header_h / 2, nw, title, 2, COL_DIM, COL_PANEL, 0);
    }
    int first_y = y + header_h + 1, remain = h - header_h - 1;
    int pitch = remain >= n * 2 - 1 ? 2 : 1;
    int used = header_h;
    for (int i = 0; i < n && first_y + i * pitch < y + h; i++) {
        int yy = first_y + i * pitch, selected = items[i].guess == chosen;
        uint32_t fg = selected ? COL_ACCENT : COL_TEXT;
        char eq[64]; display_idx(dict, items[i].guess, eq, sizeof eq);
        ui_text(x, yy, 1, selected ? ">" : " ", fg, C_DEFAULT, A_BOLD);
        ui_text(x + 2, yy, eqw - 2, eq, fg, C_DEFAULT, selected ? A_BOLD : 0);
        for (int c = 0; c < metrics; c++) {
            char value[64];
            if ((full || middle) && c == 0) snprintf(value, sizeof value, "%.2f", items[i].stats.entropy);
            else if (full && c == 1) snprintf(value, sizeof value, "%.1f%%", 100 * items[i].stats.p_win);
            else snprintf(value, sizeof value, "%.3f", items[i].stats.expected_guesses);
            ui_align(x + eqw + 2 + c * (nw + 2), yy, nw, value, 2, fg, C_DEFAULT, selected ? A_BOLD : 0);
        }
        used = yy - y + 1;
    }
    return used;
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
    g_msg[0] = 0;
    g_in.back = back;
    g_in.done = done;
    g_screen = SCR_INPUT;
}

static void draw_input(void) {
    draw_header(g_in.title, "");
    ui_rect r = ui_center(80, 14);
    ui_panel(r, COL_PANEL, COL_BORDER);
    ui_text(r.x + 3, r.y + 1, r.w - 6, g_in.title, COL_TEXT, COL_PANEL, A_BOLD);
    ui_wrap(r.x + 3, r.y + 3, r.w - 6, 2, g_in.prompt, COL_DIM, COL_PANEL, 0, 0);
    ui_rect field = {r.x + 3, r.y + 6, r.w - 6, 3};
    ui_panel(field, COL_EMPTY, COL_ACCENT);
    const char *visible = g_in.text;
    while (*visible && text_width(visible) > field.w - 6) visible++;
    int used = put_text(field.x + 2, field.y + 1, field.w - 5, visible, COL_TEXT, ui_bg(COL_EMPTY), A_BOLD);
    ui_text(field.x + 2 + used, field.y + 1, 1, "_", COL_ACCENT, COL_EMPTY, A_BOLD);
    const char *note = g_msg[0] && term_now_ms() < g_msg_until ? g_msg : "输入后按 Enter 继续";
    ui_wrap(r.x + 3, r.y + 10, r.w - 6, 3, note, note == g_msg ? g_msg_col : COL_DIM, COL_PANEL, 0, 0);
    draw_footer(SW < 70 ? "Enter 确认  Esc 返回  Ctrl-U 清空" : "Enter 确认   Esc 返回   Backspace 删除   Ctrl-U 清空");
}

static void key_input(int k) {
    size_t n = strlen(g_in.text);
    if (k == K_ESC) g_screen = g_in.back;
    else if (k == K_ENTER) g_in.done(g_in.text);
    else if (k == K_CLEAR) { g_in.text[0] = 0; g_msg[0] = 0; }
    else if (k == K_BS) {
        if (n) g_in.text[n - 1] = 0;
        g_msg[0] = 0;
    } else if (k >= 32 && k < 127 && n + 1 < sizeof g_in.text) {
        g_in.text[n] = (char)k;
        g_in.text[n + 1] = 0;
        g_msg[0] = 0;
    }
}

/* ================================================================ 游戏 */

static struct {
    int len, active, difficulty;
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
    G.difficulty = NB_DIFF_ANY;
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
    G.difficulty = diff;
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

static struct {
    int len;
    uint32_t answer;
    uint8_t syms[NB_MAX_LEN];
    char code[16], equation[64];
} C;

static void custom_done(const char *text) {
    uint8_t syms[NB_MAX_LEN];
    int len = nb_parse_syms(text, syms, NB_MAX_LEN);
    if (len < NB_MIN_LEN || len > NB_MAX_LEN) {
        msg(COL_WARN, "请输入 5–10 个字符的等式，只含数字与 + - * / =");
        return;
    }
    int e = nb_check(syms, len, 0, NULL, NULL);
    if (e != NB_OK) {
        msg(COL_WARN, "%s", nb_strerror(e));
        return;
    }
    int64_t k = nb_dict_find(data_dict(len), syms);
    if (k < 0) {
        msg(COL_WARN, "这道题不符合本地规则");
        return;
    }
    C.len = len;
    C.answer = (uint32_t)k;
    memcpy(C.syms, syms, (size_t)len);
    nb_share_encode(syms, len, C.code);
    display_eq(syms, len, C.equation, sizeof C.equation);
    g_screen = SCR_CUSTOM;
}

static void open_custom(void) {
    open_input("自定义出题", "输入 5–10 字符等式，如 12+35-7=40", SCR_MENU, custom_done);
}

static void draw_custom(void) {
    draw_header("自定义出题", "");
    int compact = ui_available_h() < 22;
    ui_rect r = ui_center(78, compact ? 20 : 22);
    ui_panel(r, COL_PANEL, COL_BORDER);
    ui_text(r.x + 3, r.y + 2, r.w - 6, "等式校验通过", COL_ACCENT, COL_PANEL, A_BOLD);
    if (!compact) {
        ui_rect eq = {r.x + 3, r.y + 4, r.w - 6, 3};
        ui_panel(eq, COL_EMPTY, COL_MUTED);
        ui_align(eq.x + 2, eq.y + 1, eq.w - 4, C.equation, 1, COL_TEXT, COL_EMPTY, A_BOLD);
    } else ui_text(r.x + 3, r.y + 4, r.w - 6, C.equation, COL_TEXT, COL_PANEL, A_BOLD);
    static const char *dn[] = {"", "简单", "普通", "困难"};
    char meta[96]; snprintf(meta, sizeof meta, "%d 格  /  结构难度：%s", C.len, dn[nb_difficulty(C.syms, C.len)]);
    int offset = compact ? 0 : 2;
    ui_text(r.x + 3, r.y + 6 + offset, r.w - 6, meta, COL_DIM, COL_PANEL, 0);
    ui_rect code = {r.x + 3, r.y + 8 + offset, r.w - 6, 3};
    ui_panel(code, COL_EMPTY, COL_BORDER);
    ui_text(code.x + 2, code.y + 1, 6, "题码", COL_DIM, COL_EMPTY, 0);
    ui_align(code.x + 8, code.y + 1, code.w - 10, C.code, 1, COL_ACCENT, COL_EMPTY, A_BOLD);
    ui_wrap(r.x + 3, r.y + 12 + offset, r.w - 6, 3,
        "朋友从「输入分享码」进入，即可玩同一道题。", COL_DIM, COL_PANEL, 0, 0);
    int bw = (r.w - 10) / 3, y = r.y + 15 + offset;
    ui_button(r.x + 3, y, bw, 3, bw >= 14 ? "Enter 开始" : "开始", 1, K_ENTER);
    ui_button(r.x + 5 + bw, y, bw, 3, bw >= 14 ? "C 复制题码" : "题码", 0, 'c');
    ui_button(r.x + 7 + bw * 2, y, bw, 3, bw >= 14 ? "N 修改" : "修改", 0, 'n');
    draw_footer(SW < 70 ? "Enter 开始  C 题码  N 修改  Esc 返回" : "Enter 开始这题   C 复制分享码   N 修改等式   Esc 菜单");
}

static void key_custom(int k) {
    if (k == K_ESC) g_screen = SCR_MENU;
    else if (k == 'n' || k == 'N') {
        open_custom();
        nb_format_syms(C.syms, C.len, g_in.text);
    }
    else if (k == 'c' || k == 'C') {
        osc52_copy(C.code);
        msg(COL_ACCENT, "分享码已发送到终端剪贴板（需支持 OSC 52）");
    } else if (k == K_ENTER) {
        char label[96];
        snprintf(label, sizeof label, "%d 格 · 自定义题", C.len);
        start_game(C.len, C.answer, label);
    }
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
    data_solver_opts(G.len, g_set.strategy, G.g.cfg.commutative, &o);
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
    draw_header("猜等式", "本地游戏");
    int len = G.len, rows = G.g.cfg.max_rows, available = ui_available_h();
    g_key_tall = available >= 30;
    int side = SW >= 124 && available >= 30;
    int left_limit = ui_min(79, SW - 8 - (side ? 35 : 0));
    g_key_cols = g_key_tall && left_limit >= 79 ? 7 : left_limit >= 59 ? 5 : 3;
    int meta_h = available >= 28 ? 3 : 2, status_h = available >= 30 ? 2 : 1;
    int extra = meta_h + 1 + status_h + 1 + keyboard_height();
    choose_tiles(len, available - extra, left_limit);
    int bw = board_width(len), kw = keyboard_width(), left_w = ui_max(bw, kw);
    int bh = board_height(rows), h = bh + extra;
    ui_rect r = ui_center(left_w + (side ? 35 : 0), h);
    int bx = r.x + (left_w - bw) / 2, by = r.y + meta_h;
    ui_text(r.x, r.y, left_w, G.label, COL_TEXT, C_DEFAULT, A_BOLD);
    ui_text(r.x, r.y + 1, left_w, side ? "输入一个成立的等式，按 Enter 提交。" : "绿：位置对  紫：换位置  灰：排除", COL_DIM, C_DEFAULT, 0);
    double elapsed = term_now_ms() - G.reveal_start;
    for (int row = 0; row < rows; row++) {
        int y = by + row * tile_pitch_y();
        if (bx >= 3) ui_value(bx - 3, y + (g_big ? 1 : 0), 2, row == G.g.rows ? COL_ACCENT : COL_DIM, "%d", row + 1);
        for (int i = 0; i < len; i++) {
            int sym = -1, st = T_EMPTY;
            if (row < G.g.rows) {
                sym = G.g.guess[row][i]; st = fb_state(G.g.fb[row], len, i);
                if (row == G.reveal_row && elapsed < 90.0 * i) st = T_PENDING;
            } else if (row == G.g.rows && G.g.state == NB_PLAYING && i < G.in_len) { sym = G.in[i]; st = T_PENDING; }
            draw_tile(bx + i * (tile_w() + 1), y, sym, st,
                row == G.g.rows && i == G.in_len && G.g.state == NB_PLAYING);
        }
    }
    int sy = by + bh + 1, ky = sy + status_h + 1;
    int done = G.g.state != NB_PLAYING && !revealing();
    char status[256]; uint32_t status_col = COL_DIM;
    if (done) {
        char answer[64]; display_eq(G.g.answer, len, answer, sizeof answer);
        const char *result = G.g.state == NB_WON ? (G.g.won_commutative ? "等价猜中！" : "猜中了！") : "本局结束";
        snprintf(status, sizeof status, "%s %d/%d  答案 %s", result, G.g.rows, rows, answer);
        status_col = G.g.state == NB_WON ? COL_ACCENT : COL_WARN;
    } else snprintf(status, sizeof status, "第 %d/%d 次  ·  已输入 %d/%d", ui_min(G.g.rows + 1, rows), rows, G.in_len, len);
    if (g_msg[0] && term_now_ms() < g_msg_until) {
        if (!done) { snprintf(status, sizeof status, "%s", g_msg); status_col = g_msg_col; }
        else if (status_h == 2) ui_text(r.x, sy + 1, left_w, g_msg, g_msg_col, C_DEFAULT, 0);
    }
    ui_wrap(r.x, sy, left_w, done ? 1 : status_h, status, status_col, C_DEFAULT, done ? A_BOLD : 0, 0);
    if (!done) draw_keyboard(r.x + (left_w - kw) / 2, ky, G.g.key_color, 1);
    else {
        int bw_button = ui_min(18, (left_w - 4) / 3), total = 3 * bw_button + 4;
        int x = r.x + (left_w - total) / 2, hh = g_key_tall ? 3 : 1;
        int y = ky + (keyboard_height() - hh) / 2;
        ui_button(x, y, bw_button, hh, bw_button >= 14 ? "N 再来一题" : "N 新题", 1, 'n');
        ui_button(x + bw_button + 2, y, bw_button, hh, "R 回放", 0, 'r');
        ui_button(x + (bw_button + 2) * 2, y, bw_button, hh, "C 成绩", 0, 'c');
    }
    if (side) {
        ui_rect p = {r.x + left_w + 5, by, 30, ui_min(26, r.h - meta_h)};
        ui_panel(p, COL_PANEL, COL_BORDER);
        int x = p.x + 3, y = p.y + 2;
        ui_text(x, y, 24, "如何阅读反馈", COL_TEXT, COL_PANEL, A_BOLD);
        const char *names[] = {"绿", "紫", "灰"};
        const char *notes[] = {"字符与位置都正确", "字符正确，需要换位置", "不存在，或次数已用完"};
        const uint32_t colors[] = {COL_ACCENT, COL_PURPLE_TEXT, COL_DIM};
        for (int i = 0; i < 3; i++) {
            ui_text(x, y + 3 + i * 3, 2, names[i], colors[i], COL_PANEL, A_BOLD);
            ui_wrap(x + 4, y + 3 + i * 3, 20, 2, notes[i], COL_DIM, COL_PANEL, 0, 0);
        }
        ui_wrap(x, y + 13, 24, 2, G.g.cfg.commutative ? "接受加法、乘法的交换律等价答案。" : "答案需要逐个字符一致。", COL_DIM, COL_PANEL, 0, 0);
        ui_text(x, y + 16, 24, "键盘 * / 对应乘除", COL_DIM, COL_PANEL, 0);
        if (done && p.h >= 24) {
            char code[16]; nb_share_encode(G.g.answer, len, code);
            ui_text(x, y + 19, 24, code, COL_ACCENT, COL_PANEL, A_BOLD);
        }
    }
    if (SW < 78) draw_footer(done ? "N 新题  R 回放  C 成绩  Esc 菜单" : "Enter 提交  BS 删除  Tab 提示  Esc 菜单");
    else draw_footer(done ? "N 再来一题   R 回放   C 复制成绩   P 题码   Esc 菜单"
                          : "Enter 提交   Backspace 删除   Tab 提示   P 题码   Esc 菜单");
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
    screen_clear(canvas_bg());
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
    if (k == 'p' || k == 'P') {
        char code[16];
        nb_share_encode(G.g.answer, G.len, code);
        osc52_copy(code);
        msg(COL_ACCENT, "题码 %s 已发送到终端剪贴板", code);
        return;
    }
    if (G.g.state != NB_PLAYING) {
        if (k == 'n' || k == 'N') start_random(G.len, G.difficulty);
        else if (k == 'r' || k == 'R') demo_open_with(G.len, G.answer);
        else if (k == 'c' || k == 'C') {
            char t[2048];
            share_text(t, sizeof t);
            osc52_copy(t);
            msg(COL_ACCENT, "成绩已复制（终端需支持 OSC 52）");
        }
        return;
    }
    if (k == K_CLEAR) { G.in_len = 0; g_msg[0] = 0; }
    else if (k == K_BS) {
        if (G.in_len) G.in_len--;
        g_msg[0] = 0;
    } else if (k == K_ENTER) game_submit();
    else if (k == K_TAB || k == '?') game_hint();
    else if (k >= 0 && k < 128) {
        int sym = nb_sym_from_char((char)k);
        if (sym >= 0 && G.in_len < G.len) {
            G.in[G.in_len++] = (uint8_t)sym;
            g_msg[0] = 0;
        }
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
    int panel; /* 窄窗口：0 棋盘，1 分析 */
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
    D.panel = 0;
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
    D.st[r] = nb_solver_eval(D.s, g);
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
    uint32_t cols = (uint32_t)((w + 1) / 2) < n ? (uint32_t)((w + 1) / 2) : n;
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
            put_cell(x + (int)i * 2, y + h - 1 - j, b, (int)strlen(b), 1, col, C_DEFAULT, 0);
        }
    }
}

static void draw_demo_analysis(int x, int y, int w, int h) {
    int view = D.view ? D.view - 1 : D.rows - 1;
    if (D.rows == 0) {
        const uint32_t *c; uint32_t n = nb_solver_candidates(D.s, &c);
        ui_text(x, y, w, "从第一步开始", COL_TEXT, C_DEFAULT, A_BOLD);
        char text[128]; snprintf(text, sizeof text, "当前有 %u 个候选等式，不确定性 %.2f bit。", n, log2((double)n));
        ui_wrap(x, y + 3, w, 3, text, COL_DIM, C_DEFAULT, 0, 0);
        ui_wrap(x, y + 7, w, 4, "每一步根据可能出现的颜色反馈，把候选分成不同的组。信息量越大，平均排除的候选越多。", COL_DIM, C_DEFAULT, 0, 0);
        if (h >= 16) {
            int bw = ui_min(18, (w - 2) / 2);
            ui_button(x, y + 13, bw, 3, "空格 走一步", 1, ' ');
            ui_button(x + bw + 2, y + 13, bw, 3, "A 自动播放", 0, 'a');
        }
        return;
    }
    if (view < 0 || view >= D.rows) return;
    char eq[64], text[160]; display_idx(D.d, D.guess[view], eq, sizeof eq);
    snprintf(text, sizeof text, "第 %d 步  %s", view + 1, eq);
    ui_text(x, y, w, text, COL_TEXT, C_DEFAULT, A_BOLD);
    snprintf(text, sizeof text, "候选 %u → %u", D.before[view], D.after[view]);
    ui_text(x, y + 2, w, text, COL_DIM, C_DEFAULT, 0);
    if (w >= 48) ui_value(x, y + 2, w, COL_DIM, "%.0f ms", D.ms[view]);
    double gained = log2((double)D.before[view]) - log2((double)ui_max(1, (int)D.after[view]));
    int field = (w - 4) / 2;
    ui_text(x, y + 4, field, "期望信息", COL_DIM, C_DEFAULT, 0);
    ui_value(x, y + 5, field, COL_ACCENT, "%.2f bit", D.st[view].entropy);
    ui_text(x + field + 4, y + 4, field, "实际信息", COL_DIM, C_DEFAULT, 0);
    ui_value(x + field + 4, y + 5, field, COL_ACCENT, "%.2f bit", gained);
    snprintf(text, sizeof text, "猜中率 %.1f%%  /  最大反馈组 %u", 100 * D.st[view].p_win, D.st[view].max_bucket);
    ui_text(x, y + 7, w, text, COL_DIM, C_DEFAULT, 0);
    int yy = y + 9;
    if (h >= 27 && view == D.rows - 1 && D.nsizes) {
        ui_text(x, yy, w, "反馈分布 · 候选规模从大到小", COL_DIM, C_DEFAULT, 0); yy += 2;
        int chart_h = h >= 34 ? 4 : 3;
        draw_bars(x, yy, w, chart_h, D.sizes, D.nsizes, D.hit_size); yy += chart_h + 2;
    }
    if (D.nsug[view] > 0) draw_suggestions(x, yy, w, y + h - yy, D.d, D.sug[view], D.nsug[view], D.guess[view]);
    else if (yy < y + h) ui_text(x, yy, w, "当前策略直接从候选中随机选题。", COL_DIM, C_DEFAULT, 0);
}

static void draw_demo(void) {
    draw_header("机器解题演示", "");
    int available = ui_available_h(), wide = SW >= 116 && available >= 24;
    int left_limit = wide ? ui_min(79, SW - 80) : SW - 8;
    choose_tiles(D.len, wide ? available - 6 : available - 7, left_limit);
    int bw = board_width(D.len), bh = board_height(6), left_w = bw + 3;
    int total_w = wide ? left_w + 5 + 64 : ui_min(112, SW - 8);
    int h = wide ? ui_min(available, ui_max(bh + 6, 36)) : ui_min(available, bh + 7);
    if (!wide && D.panel) h = available;
    ui_rect r = ui_center(total_w, h);
    char text[160], answer[64]; display_idx(D.d, D.answer, answer, sizeof answer);
    snprintf(text, sizeof text, "%d 格  /  %s", D.len, nb_strategy_title(D.strategy));
    ui_text(r.x, r.y, r.w, text, COL_TEXT, C_DEFAULT, A_BOLD);
    snprintf(text, sizeof text, "答案 %s%s", answer, D.done ? "  ·  已完成" : "");
    ui_text(r.x, r.y + 1, r.w, text, D.done ? COL_ACCENT : COL_DIM, C_DEFAULT, 0);
    if (!wide && D.panel) {
        draw_demo_analysis(r.x, r.y + 3, r.w, r.h - 3);
    } else {
        int bx = wide ? r.x + 3 : r.x + (r.w - bw) / 2;
        int by = r.y + 4, selected = D.view ? D.view - 1 : D.rows - 1;
        int first = ui_max(0, D.rows - 6);
        if (selected >= 0 && selected < first) first = selected;
        double elapsed = term_now_ms() - D.reveal_start;
        for (int row = 0; row < 6; row++) {
            int source = first + row, yy = by + row * tile_pitch_y();
            if (bx >= 3) ui_value(bx - 3, yy + (g_big ? 1 : 0), 2, source == selected ? COL_ACCENT : COL_DIM, "%d", source + 1);
            for (int i = 0; i < D.len; i++) {
                int sym = -1, st = T_EMPTY;
                if (source < D.rows) {
                    sym = nb_dict_syms(D.d, D.guess[source])[i]; st = fb_state(D.fb[source], D.len, i);
                    if (source == D.rows - 1 && elapsed < 70.0 * i) st = T_PENDING;
                }
                draw_tile(bx + i * (tile_w() + 1), yy, sym, st, 0);
            }
        }
        if (by + bh + 1 < r.y + r.h) {
            snprintf(text, sizeof text, "已走 %d 步%s", D.rows, D.done ? "，本题已解出。" : "，空格继续。");
            ui_text(bx, by + bh + 1, bw, text, D.done ? COL_ACCENT : COL_DIM, C_DEFAULT, 0);
        }
        if (wide) draw_demo_analysis(r.x + left_w + 5, r.y + 3, 64, r.h - 3);
        else if (D.rows && by + bh + 2 < ui_bottom()) {
            snprintf(text, sizeof text, "候选 %u → %u  ·  Tab 查看分析", D.before[D.rows - 1], D.after[D.rows - 1]);
            ui_text(r.x, by + bh + 2, r.w, text, COL_DIM, C_DEFAULT, 0);
        }
    }
    draw_footer(SW < 78 ? "空格 下一步  A 播放  Tab 切页  Esc 返回"
        : D.done ? "N 换题  S 策略  ↑↓ 查看各步  Tab 分析/棋盘  E 导出  Esc 菜单"
                 : "空格 下一步  A 播放/暂停  S 策略  ↑↓ 查看各步  Tab 分析/棋盘  Esc 菜单");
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
    } else if (k == K_TAB) D.panel = !D.panel;
    else if (k == ' ' || k == K_ENTER) demo_step();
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
    int len, rows, stage, cursor, in_len, commutative, solved;
    const nb_dict *d;
    nb_solver *s;
    uint8_t guess[NB_MAX_ROWS][NB_MAX_LEN], col[NB_MAX_ROWS][NB_MAX_LEN];
    uint8_t in[NB_MAX_LEN], cur[NB_MAX_LEN];
    nb_suggestion sug[8];
    int nsug, panel;
    uint32_t ncand;
    uint32_t pick;
} A;

static void assist_refresh(int fill_input) {
    nb_solver_free(A.s);
    nb_solver_opts o;
    data_solver_opts(A.len, g_set.strategy, A.commutative, &o);
    A.s = nb_solver_new(A.d, (nb_strategy)g_set.strategy, &o);
    for (int r = 0; r < A.rows; r++) nb_solver_apply_syms(A.s, A.guess[r], nb_fb_encode(A.col[r], A.len));
    const uint32_t *c;
    A.ncand = nb_solver_candidates(A.s, &c);
    A.nsug = 0;
    A.pick = UINT32_MAX;
    if (A.ncand && !A.solved) {
        A.pick = nb_solver_choose(A.s);
        A.nsug = g_set.strategy == NB_STRAT_RANDOM ? 0 : nb_solver_suggest(A.s, A.sug, 6);
        if (fill_input && A.pick != UINT32_MAX) {
            memcpy(A.in, nb_dict_syms(A.d, A.pick), (size_t)A.len);
            A.in_len = A.len;
        }
    }
}

static void assist_rebuild(void) { assist_refresh(1); }

static void assist_start(int len) {
    nb_solver_free(A.s);
    memset(&A, 0, sizeof A);
    A.len = len;
    A.commutative = g_set.commutative;
    A.d = data_dict(len);
    g_screen = SCR_ASSIST;
    assist_rebuild();
}

static void draw_assist(void) {
    draw_header("辅助模式", "");
    int available = ui_available_h(), wide = SW >= 116 && available >= 24;
    choose_tiles(A.len, available - 7, wide ? ui_min(79, SW - 80) : SW - 8);
    int bw = board_width(A.len), bh = board_height(6), left_w = bw + 3;
    int h = ui_min(available, ui_max(bh + 7, wide ? 29 : 0));
    if (!wide && A.panel) h = available;
    ui_rect r = ui_center(wide ? left_w + 69 : ui_min(112, SW - 8), h);
    char text[160];
    snprintf(text, sizeof text, "%d 格  /  %s", A.len, nb_strategy_title(g_set.strategy));
    ui_text(r.x, r.y, r.w, text, COL_TEXT, C_DEFAULT, A_BOLD);
    ui_text(r.x, r.y + 1, r.w, A.solved ? "已解出。按 N 开始新题，或按 U 修改上一行。" : A.stage == 0 ? "第 1 步：输入猜测，再按 Enter 标记颜色。" : "第 2 步：标记这次猜测得到的颜色反馈。", A.solved ? COL_ACCENT : COL_DIM, C_DEFAULT, 0);
    if (wide || !A.panel) {
        int bx = wide ? r.x + 3 : r.x + (r.w - bw) / 2, by = r.y + 4;
        int first = ui_max(0, A.rows - (A.rows < NB_MAX_ROWS ? 5 : 6));
        for (int row = 0; row < 6; row++) {
            int source = first + row, yy = by + row * tile_pitch_y();
            if (bx >= 3) ui_value(bx - 3, yy + (g_big ? 1 : 0), 2, source == A.rows ? COL_ACCENT : COL_DIM, "%d", source + 1);
            for (int i = 0; i < A.len; i++) {
                int sym = -1, st = T_EMPTY, hl = 0;
                if (source < A.rows) {
                    sym = A.guess[source][i]; st = A.col[source][i] == NB_GREEN ? T_GREEN : A.col[source][i] == NB_PURPLE ? T_PURPLE : T_ABSENT;
                } else if (source == A.rows && A.rows < NB_MAX_ROWS && !A.solved) {
                    if (i < A.in_len) { sym = A.in[i]; st = T_PENDING; }
                    if (A.stage == 1) {
                        st = A.cur[i] == NB_GREEN ? T_GREEN : A.cur[i] == NB_PURPLE ? T_PURPLE : T_ABSENT;
                        hl = i == A.cursor;
                        add_hit(bx + i * (tile_w() + 1), yy, tile_w(), g_big ? 3 : 1, K_ITEM | i);
                    } else hl = i == A.in_len;
                }
                draw_tile(bx + i * (tile_w() + 1), yy, sym, st, hl);
            }
        }
        int yy = by + bh + 1;
        if (A.stage == 1 && yy + (g_big ? 3 : 1) <= ui_bottom()) {
            int button_w = ui_min(12, (bw - 4) / 3), hh = yy + 3 <= ui_bottom() ? 3 : 1;
            int xx = bx + (bw - button_w * 3 - 4) / 2;
            ui_button(xx, yy, button_w, hh, "G 绿", 0, 'g');
            ui_button(xx + button_w + 2, yy, button_w, hh, "P 紫", 0, 'p');
            ui_button(xx + (button_w + 2) * 2, yy, button_w, hh, "B 灰", 0, 'b');
        } else if (yy < ui_bottom()) {
            snprintf(text, sizeof text, "剩余 %u 个候选%s", A.ncand, wide ? "" : "  ·  V 查看建议");
            ui_text(bx, yy, wide ? bw : r.w, text, COL_DIM, C_DEFAULT, 0);
        }
    }
    if (wide || A.panel) {
        int x = wide ? r.x + left_w + 5 : r.x, y = r.y + 3, w = wide ? 64 : r.w;
        ui_text(x, y, w, "候选与建议", COL_TEXT, C_DEFAULT, A_BOLD);
        snprintf(text, sizeof text, "剩余 %u 个候选  /  %.2f bit", A.ncand, A.ncand ? log2((double)A.ncand) : 0.0);
        ui_text(x, y + 2, w, text, COL_DIM, C_DEFAULT, 0);
        if (!A.ncand) ui_wrap(x, y + 5, w, 4, "没有符合反馈的等式。请按 U 撤销上一行，检查颜色后重新输入。", COL_WARN, C_DEFAULT, 0, 0);
        else if (A.solved) ui_wrap(x, y + 5, w, 4, "这道题已完成。可以撤销并核对反馈，也可以开始一段新的辅助记录。", COL_ACCENT, C_DEFAULT, 0, 0);
        else {
            if (A.pick != UINT32_MAX) {
                char eq[64]; display_idx(A.d, A.pick, eq, sizeof eq);
                snprintf(text, sizeof text, "当前推荐  %s", eq);
                ui_text(x, y + 4, w, text, COL_ACCENT, C_DEFAULT, A_BOLD);
            }
            if (A.nsug) draw_suggestions(x, y + 6, w, r.y + r.h - y - 6, A.d, A.sug, A.nsug, A.pick);
        }
    }
    if (A.solved) draw_footer("N 新题   U 修改上一行   V 切页   Esc 菜单");
    else if (A.stage == 1) draw_footer(SW < 78 ? "G/P/B 标色  Enter 确认  Esc 返回"
        : "G/P/B 标色   空格/点击 切换   ←→ 移动   V 切页   Enter 确认   Esc 返回输入");
    else draw_footer(SW < 78 ? "Enter 标色  U 撤销  V 建议  Esc 返回"
        : "Enter 标色   Tab 推荐   Backspace 删除   U 撤销   N 新题   V 切页   Esc 菜单");
}

static void key_assist(int k) {
    if (k == 'v' || k == 'V') { A.panel = !A.panel; return; }
    if (k == 'n' || k == 'N') { assist_start(A.len); return; }
    if ((k == 'u' || k == 'U') && A.rows > 0) {
        A.rows--;
        memcpy(A.in, A.guess[A.rows], (size_t)A.len);
        memcpy(A.cur, A.col[A.rows], (size_t)A.len);
        A.in_len = A.len; A.solved = 0; A.stage = 1; A.cursor = 0;
        assist_refresh(0);
        return;
    }
    if (A.solved) { if (k == K_ESC) g_screen = SCR_MENU; return; }
    if (A.stage == 0) {
        if (k == K_ESC) g_screen = SCR_MENU;
        else if (k == K_CLEAR) { A.in_len = 0; g_msg[0] = 0; }
        else if (k == K_BS) {
            if (A.in_len) A.in_len--;
        } else if (k == K_TAB && A.pick != UINT32_MAX) {
            memcpy(A.in, nb_dict_syms(A.d, A.pick), (size_t)A.len);
            A.in_len = A.len;
        } else if (k == K_ENTER) {
            if (A.in_len != A.len) msg(COL_WARN, "还差 %d 个字符", A.len - A.in_len);
            else if (A.rows >= NB_MAX_ROWS) msg(COL_WARN, "行数已满");
            else if (nb_check(A.in, A.len, nb_dict_rules(A.d), NULL, NULL) != NB_OK) {
                msg(COL_WARN, "%s", nb_strerror(nb_check(A.in, A.len, nb_dict_rules(A.d), NULL, NULL)));
            } else {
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
    else if (k & K_ITEM) {
        int i = k & 0xFF;
        if (i < A.len) {
            A.cursor = i;
            A.cur[i] = (uint8_t)((A.cur[i] + 1) % 3);
        }
    } else if (k == K_ENTER) {
        uint32_t remaining = nb_solver_apply_syms(A.s, A.in, nb_fb_encode(A.cur, A.len));
        if (!remaining) {
            assist_refresh(0);
            msg(COL_WARN, "反馈与已有记录矛盾，未提交。请检查颜色或按 Esc 修改等式。");
            return;
        }
        memcpy(A.guess[A.rows], A.in, (size_t)A.len);
        memcpy(A.col[A.rows], A.cur, (size_t)A.len);
        A.rows++;
        A.stage = 0;
        A.in_len = 0;
        int allg = 1;
        for (int i = 0; i < A.len; i++) allg &= A.cur[i] == NB_GREEN;
        A.solved = allg;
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

static const int SAMPLES[] = {25, 50, 100, 200};
static int g_bench_cancelled;
static int bench_cancel(void *ctx) {
    (void)ctx;
    int keys[32], n = term_read_keys(keys, 32);
    for (int i = 0; i < n; i++) {
        if (keys[i] == K_ESC || keys[i] == 3) g_bench_cancelled = 1;
        else if (keys[i] == K_RESIZE) screen_resize();
    }
    return g_quit || g_bench_cancelled;
}

static int g_bench_scroll = 0;
static void draw_bench(void);
static void bench_progress(void *ctx, uint32_t done, uint32_t total) {
    (void)ctx;
    B.prog_done = done;
    B.prog_total = total;
    static double last = 0;
    double now = term_now_ms();
    if (now - last < 80 && done < total) return;
    last = now;
    screen_clear(canvas_bg());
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
    g_bench_cancelled = 0;
    B.running = 1;
    for (int st = 0; st < NB_STRAT_COUNT && !g_quit; st++) {
        if ((st == NB_STRAT_VALUE && !data_has_value(B.len)) || (st == NB_STRAT_POLICY && !data_has_policy(B.len))) continue;
        if (st == NB_STRAT_LOOKAHEAD && B.len >= 9 && want > 2000) continue; /* 太慢，留给批处理 */
        B.current = st;
        nb_solver_opts o;
        data_solver_opts(B.len, st, g_set.commutative, &o);
        if (st == NB_STRAT_LOOKAHEAD) o.lookahead_k = 4;
        if (nb_bench_interruptible(d, (nb_strategy)st, &o, ans, want, &B.res[st], NULL, bench_progress, NULL, bench_cancel) == NB_E_CANCELLED) break;
        B.have[st] = 1;
    }
    B.running = 0;
    B.current = -1;
    B.done = 1;
    if (g_bench_cancelled) msg(COL_DIM, "已停止比较，已完成的结果保留。");
    free(ans);
}

static void draw_bench(void) {
    draw_header("基准测试", "");
    int narrow = SW < 80, distribution = SW >= 104;
    int pitch = narrow ? 3 : 2;
    ui_rect r = ui_center(116, ui_min(ui_available_h(), 7 + NB_STRAT_COUNT * pitch));
    int visible = ui_max(1, (r.h - 7) / pitch);
    if (B.running && B.current >= 0 && (B.current < g_bench_scroll || B.current >= g_bench_scroll + visible))
        g_bench_scroll = ui_max(0, B.current - visible + 1);
    g_bench_scroll = ui_min(ui_max(0, g_bench_scroll), ui_max(0, NB_STRAT_COUNT - visible));
    const nb_dict *d = data_dict(B.len); uint32_t want = (uint32_t)SAMPLES[B.sample_idx];
    char text[160], sample[40];
    if (want) snprintf(sample, sizeof sample, "%u 道", ui_min((int)want, (int)nb_dict_size(d)));
    else snprintf(sample, sizeof sample, "全部 %u 道", nb_dict_size(d));
    snprintf(text, sizeof text, "%d 格  /  %s  /  交换律%s", B.len, sample, g_set.commutative ? "开启" : "关闭");
    ui_text(r.x, r.y, r.w, text, COL_TEXT, C_DEFAULT, A_BOLD);
    snprintf(text, sizeof text, "题库 %u 个等式  ·  开局库%s", nb_dict_size(d), data_has_book(B.len) ? "已加载" : "未加载");
    ui_text(r.x, r.y + 2, r.w, text, COL_DIM, C_DEFAULT, 0);
    int hy = r.y + 4;
    fill_rect(r.x, hy, r.w, 1, ui_bg(COL_PANEL));
    ui_text(r.x + 1, hy, 22, "策略", COL_DIM, COL_PANEL, 0);
    if (!narrow) {
        ui_align(r.x + 24, hy, 10, "平均步数", 2, COL_DIM, COL_PANEL, 0);
        ui_align(r.x + 36, hy, 6, "最坏", 2, COL_DIM, COL_PANEL, 0);
        ui_align(r.x + 44, hy, 7, "失败", 2, COL_DIM, COL_PANEL, 0);
        if (distribution) {
            ui_align(r.x + 54, hy, 18, "分布 1–6 步", 1, COL_DIM, COL_PANEL, 0);
            ui_align(r.x + 76, hy, 12, "毫秒/局", 2, COL_DIM, COL_PANEL, 0);
        } else ui_align(r.x + 54, hy, 12, "毫秒/局", 2, COL_DIM, COL_PANEL, 0);
    }
    for (int k = 0; k < visible && k + g_bench_scroll < NB_STRAT_COUNT; k++) {
        int st = k + g_bench_scroll, yy = r.y + 6 + k * pitch;
        uint32_t fg = B.current == st ? COL_WARN : B.have[st] ? COL_TEXT : COL_DIM;
        ui_text(r.x + 1, yy, narrow ? r.w - 2 : 22, nb_strategy_title(st), fg, C_DEFAULT, B.current == st ? A_BOLD : 0);
        if (B.current == st) {
            int bar_x = narrow ? r.x + 1 : r.x + 24, bar_y = narrow ? yy + 1 : yy;
            int bar_w = narrow ? r.w - 18 : ui_min(30, r.w - 42);
            double fraction = B.prog_total ? (double)B.prog_done / B.prog_total : 0;
            fill_rect(bar_x, bar_y, bar_w, 1, ui_bg(COL_EMPTY));
            fill_rect(bar_x, bar_y, (int)(fraction * bar_w), 1, ui_bg(COL_GREEN));
            ui_value(bar_x + bar_w + 2, bar_y, 12, COL_WARN, "%.0f%%", fraction * 100);
            continue;
        }
        if (!B.have[st]) {
            int x = narrow ? r.x + 1 : r.x + 24;
            const char *note = st == NB_STRAT_VALUE || st == NB_STRAT_POLICY ? "未安装模型" : "等待测试";
            ui_text(x, narrow ? yy + 1 : yy, r.w - (x - r.x), note, COL_DIM, C_DEFAULT, 0);
            continue;
        }
        nb_bench_result *result = &B.res[st];
        if (narrow) {
            snprintf(text, sizeof text, "均值 %.3f  最坏 %d  失败 %u", result->avg, result->worst, result->fails);
            ui_text(r.x + 1, yy + 1, r.w - 2, text, COL_DIM, C_DEFAULT, 0);
        } else {
            ui_value(r.x + 24, yy, 10, fg, "%.4f", result->avg);
            ui_value(r.x + 36, yy, 6, fg, "%d", result->worst);
            ui_value(r.x + 44, yy, 7, fg, "%u", result->fails);
            int tx = r.x + (distribution ? 76 : 54);
            ui_value(tx, yy, 12, COL_DIM, "%.2f", result->ms_per_game);
            if (distribution) {
                uint32_t max_count = 1;
                for (int j = 1; j <= 6; j++) if (result->hist[j] > max_count) max_count = result->hist[j];
                static const char *bars[] = {"·", "▁", "▂", "▃", "▄", "▅", "▆", "▇", "█"};
                for (int j = 1; j <= 6; j++) {
                    int level = (int)(8.0 * result->hist[j] / max_count + 0.5);
                    ui_text(r.x + 55 + (j - 1) * 3, yy, 2, g_ascii ? (level ? "#" : ".") : bars[level], COL_BAR, C_DEFAULT, 0);
                }
            }
        }
    }
    draw_footer(SW < 80 ? "↑↓ 滚动 L/M 选项 Enter 开始 Esc 返回"
        : B.running ? "运行中 · Esc 停止（当前一步后生效）" : "Enter 开始   L 长度   M 数量   ↑↓ 滚动   Esc 菜单");
}

static void key_bench(int k) {
    if (B.running) return;
    if (k == K_ESC) g_screen = SCR_MENU;
    else if (k == K_UP) g_bench_scroll--;
    else if (k == K_DOWN) g_bench_scroll++;
    else if (k == K_PGUP) g_bench_scroll -= 5;
    else if (k == K_PGDN) g_bench_scroll += 5;
    else if (k == K_HOME) g_bench_scroll = 0;
    else if (k == K_END) g_bench_scroll = NB_STRAT_COUNT;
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
    draw_header("设置", "自动保存");
    const char *names[] = {"提示 / 演示策略", "交换律等价判胜", "颜色", "方块大小", "鼠标", "边框字符"};
    const char *values[] = {nb_strategy_title(g_set.strategy), g_set.commutative ? "开启" : "关闭",
        COLOR_NAMES[g_set.color_mode], TILE_NAMES[g_set.tiles], g_set.mouse ? "开启" : "关闭", g_set.ascii ? "ASCII" : "Unicode"};
    const char *notes[] = {"选择游戏提示和机器演示使用的策略。", "开启后，加法项或乘法因子交换顺序也可以判胜。",
        "自动模式会匹配终端能力；也可手动选择色彩级别。", "窗口空间不足时，会自动使用紧凑棋盘。",
        "鼠标设置在下次启动时生效。键盘操作始终可用。", "边框可选择圆角线条或 ASCII 字符。"};
    int ch, pitch; ui_list_metrics(6, 6, &ch, &pitch);
    int h = 3 + 5 * pitch + ch + 3;
    ui_rect r = ui_center(94, h);
    ui_text(r.x + 2, r.y, r.w - 4, "按 ← → 调整当前项目", COL_TEXT, C_DEFAULT, A_BOLD);
    const char *short_names[] = {"提示策略", "交换律", "颜色", "方块大小", "鼠标", "边框"};
    int label_w = r.w < 60 ? 12 : 28;
    for (int i = 0; i < 6; i++) {
        int selected = i == g_set_sel, yy = r.y + 3 + i * pitch, ty = yy + ch / 2;
        uint32_t bg = selected ? COL_SEL : COL_PANEL;
        ui_card(r.x, yy, r.w, ch, selected);
        ui_text(r.x + 5, ty, label_w - 3, r.w < 60 ? short_names[i] : names[i], COL_TEXT, bg, 0);
        int vx = r.x + label_w + 5, vw = r.w - label_w - 8;
        ui_text(vx, ty, 1, "<", selected ? COL_ACCENT : COL_DIM, bg, 0);
        ui_align(vx + 1, ty, vw - 2, values[i], 1, selected ? COL_ACCENT : COL_TEXT, bg,
            selected ? A_BOLD | (g_color_mode == COLOR_NONE ? A_REV : 0) : 0);
        ui_text(vx + vw - 1, ty, 1, ">", selected ? COL_ACCENT : COL_DIM, bg, 0);
        add_hit(r.x, yy, r.w, ch, K_ITEM | i);
    }
    ui_wrap(r.x + 2, r.y + h - 2, r.w - 4, 2, notes[g_set_sel], COL_DIM, C_DEFAULT, 0, 0);
    draw_footer(SW < 70 ? "↑↓ 选择  ←→ 修改  Enter 切换  Esc 返回" : "↑↓ / Tab 选择   ←→ / Enter 修改   Esc 返回");
}

static void key_settings(int k) {
    int d = 0;
    if (k == K_ESC) {
        g_screen = SCR_MENU;
        return;
    }
    if (k == K_UP) g_set_sel = (g_set_sel + 5) % 6;
    else if (k == K_DOWN || k == K_TAB) g_set_sel = (g_set_sel + 1) % 6;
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
    int wide = SW >= 80, hist_h = 13, intro = wide ? 7 : 5;
    ui_rect r = ui_center(94, intro + hist_h);
    int win = g_stats.played ? (int)(100.0 * g_stats.won / g_stats.played + 0.5) : 0;
    if (wide) {
        const char *labels[] = {"已玩局数", "胜率", "当前连胜", "最长连胜"};
        char values[4][32];
        snprintf(values[0], 32, "%d", g_stats.played); snprintf(values[1], 32, "%d%%", win);
        snprintf(values[2], 32, "%d", g_stats.streak); snprintf(values[3], 32, "%d", g_stats.best_streak);
        int cw = (r.w - 6) / 4, x = r.x + (r.w - cw * 4 - 6) / 2;
        for (int i = 0; i < 4; i++) {
            ui_rect card = {x + i * (cw + 2), r.y, cw, 5};
            ui_panel(card, COL_PANEL, COL_BORDER);
            ui_align(card.x + 1, card.y + 1, cw - 2, labels[i], 1, COL_DIM, COL_PANEL, 0);
            ui_align(card.x + 1, card.y + 3, cw - 2, values[i], 1, COL_ACCENT, COL_PANEL, A_BOLD);
        }
        char note[128]; snprintf(note, sizeof note, "猜测次数分布  /  累计使用提示 %d 次", g_stats.hints);
        ui_text(r.x, r.y + 6, r.w, note, COL_DIM, C_DEFAULT, 0);
    } else {
        char line[128]; snprintf(line, sizeof line, "已玩 %d 局   胜率 %d%%", g_stats.played, win);
        ui_text(r.x, r.y, r.w, line, COL_TEXT, C_DEFAULT, A_BOLD);
        snprintf(line, sizeof line, "连胜 %d  /  最长 %d", g_stats.streak, g_stats.best_streak);
        ui_text(r.x, r.y + 2, r.w, line, COL_DIM, C_DEFAULT, 0);
    }
    int mx = 1;
    for (int i = 0; i <= 6; i++) mx = ui_max(mx, g_stats.dist[i]);
    int track_w = r.w - 22;
    for (int i = 0; i < 7; i++) {
        int value = i == 6 ? g_stats.dist[0] : g_stats.dist[i + 1], yy = r.y + intro + i * 2;
        char label[32]; if (i == 6) snprintf(label, sizeof label, "未猜中"); else snprintf(label, sizeof label, "第 %d 次", i + 1);
        ui_text(r.x, yy, 8, label, COL_DIM, C_DEFAULT, 0);
        fill_rect(r.x + 10, yy, track_w, 1, ui_bg(COL_EMPTY));
        int filled = value ? ui_max(1, (int)((double)value / mx * track_w + 0.5)) : 0;
        if (g_color_mode == COLOR_NONE) for (int k = 0; k < filled; k++) ui_text(r.x + 10 + k, yy, 1, "#", COL_TEXT, C_DEFAULT, 0);
        else fill_rect(r.x + 10, yy, filled, 1, ui_bg(i == 6 ? COL_PURPLE : COL_GREEN));
        ui_value(r.x + r.w - 10, yy, 10, COL_TEXT, "%d", value);
    }
    draw_footer("Esc / Enter 返回");
}

static int g_help_scroll = 0;

static void draw_help(void) {
    draw_header("规则与帮助", "");
    static const char *text =
        "目标与输入\n"
        "猜出一个成立的等式，最多六次。默认 10 格，也可以选择经典 8 格，或导入 5–10 格的自定义题。每次猜测本身都必须是成立的等式。\n\n"
        "运算规则\n"
        "使用数字 0–9、+ − × ÷ 和一个等号。先乘除后加减；中间结果可以是分数或负数，等号右边必须是非负整数。数字不能有前导零，左边不能出现单独的 0。键盘 * 或 x 代表乘法，/ 代表除法。\n\n"
        "颜色反馈\n"
        "绿：字符和位置都正确。紫：含有这个字符，但需要换位置。灰：不存在，或该字符的次数已经用完。重复字符先标绿，再按答案中剩余的次数标紫。黑白模式用 [ ]、( ) 和文字样式区分。\n\n"
        "交换律\n"
        "设置中开启后，加法项或乘法因子交换顺序也可以判胜。例如答案 10+20=30，猜 20+10=30 也算猜中。\n\n"
        "出题与分享\n"
        "每日题在同一天生成同一道题；随机题按交换律等价类均匀抽取。难度按运算结构与重复字符估计。自定义题先检查等式，再生成 NB- 分享码；朋友从“输入分享码”进入即可游玩。\n\n"
        "求解器与分析\n"
        "求解器保留与已有反馈一致的候选等式，再比较各次猜测的信息量、猜中率和期望步数。演示页按空格走一步，A 播放或暂停，↑↓ 查看历史步骤。窄窗口按 Tab 切换棋盘与分析。\n\n"
        "辅助模式\n"
        "先输入猜测并按 Enter，再用 G / P / B 标记绿、紫、灰。可以点击格子切换颜色，或用方向键移动。U 撤销上一行，Tab 填入推荐，V 切换棋盘与建议。\n\n"
        "常用按键\n"
        "游戏中 Enter 提交、Backspace 删除、Ctrl-U 清空输入、Tab 提示、P 复制题码。支持粘贴 × ÷ −；支持括号粘贴的终端不会自动提交。Esc 回菜单，R 继续上局；结算后 N 再来一题、R 看回放、C 复制成绩。复制使用 OSC 52，需要终端支持。\n\n"
        "批处理\n"
        "nerdle --batch help 查看题库、建议、基准测试与回放导出命令。";
    ui_rect r = ui_center(104, ui_available_h());
    int lines = ui_wrap(0, 0, r.w - 4, 0, text, COL_TEXT, C_DEFAULT, 0, 0);
    g_help_scroll = ui_min(ui_max(0, g_help_scroll), ui_max(0, lines - r.h));
    ui_wrap(r.x + 2, r.y, r.w - 4, r.h, text, COL_TEXT, C_DEFAULT, 0, g_help_scroll);
    draw_footer(SW < 70 ? "↑↓ / PgUp PgDn 滚动  Esc 返回" : "↑↓ / PgUp / PgDn 滚动   Home / End 首尾   Esc / Enter 返回");
}

/* ================================================================ 菜单与选择 */

typedef struct {
    const char *label, *hint;
} item_t;

static const item_t MENU[] = {
    {"每日一题", "10 格 · 今天的同一道挑战"},
    {"随机一题", "10 格 · 从本地题库随机抽题"},
    {"按难度出题", "简单 / 普通 / 困难"},
    {"自定义出题", "输入等式 · 校验后生成分享码"},
    {"输入分享码", "用 NB- 开头的题码打开一道题"},
    {"经典 8 格", "更短的等式，同样的 6 次机会"},
    {"更多工具", "机器解题、辅助、设置与统计"},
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

enum { PICK_DIFF, PICK_DEMO, PICK_ASSIST_LEN, PICK_TOOLS };

static void open_pick(int kind) {
    P.kind = kind;
    P.sel = 0;
    if (kind == PICK_DIFF) {
        snprintf(P.title, sizeof P.title, "按难度出题");
        P.items[0] = "简单  /  运算结构较简单";
        P.items[1] = "普通  /  适中的运算与重复字符";
        P.items[2] = "困难  /  更复杂的混合运算";
        P.n = 3;
    } else if (kind == PICK_DEMO) {
        snprintf(P.title, sizeof P.title, "机器解题演示：选择题目");
        P.items[0] = "随机一道 10 格题";
        P.items[1] = "今天的每日题（10 格）";
        P.items[2] = "输入等式或分享码";
        P.items[3] = "随机一道经典 8 格题";
        P.n = 4;
    } else if (kind == PICK_TOOLS) {
        snprintf(P.title, sizeof P.title, "更多工具");
        P.items[0] = "机器解题演示";
        P.items[1] = "辅助模式";
        P.items[2] = "基准测试";
        P.items[3] = "设置";
        P.items[4] = "统计";
        P.items[5] = "规则与帮助";
        P.n = 6;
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
    screen_clear(canvas_bg());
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
    } else if (P.kind == PICK_TOOLS) {
        switch (i) {
        case 0: open_pick(PICK_DEMO); break;
        case 1: open_pick(PICK_ASSIST_LEN); break;
        case 2:
            loading("正在准备题库…");
            data_dict(B.len);
            g_screen = SCR_BENCH;
            break;
        case 3: g_screen = SCR_SETTINGS; break;
        case 4: g_screen = SCR_STATS; break;
        case 5: g_screen = SCR_HELP; break;
        }
    } else {
        static const int L[] = {8, 10, 7, 6, 5};
        loading("正在准备题库…");
        assist_start(L[i]);
    }
}

static void draw_pick(void) {
    draw_header(P.title, "");
    int ch, pitch, note = P.kind == PICK_DIFF ? 2 : 0;
    ui_list_metrics(P.n, note, &ch, &pitch);
    int h = (P.n - 1) * pitch + ch + note;
    ui_rect r = ui_center(P.kind == PICK_DIFF ? 58 : 40, h);
    int label_w = 0;
    for (int i = 0; i < P.n; i++) label_w = ui_max(label_w, text_width(P.items[i]));
    label_w = ui_min(label_w, r.w - 8);
    int group_x = r.x + (r.w - label_w - 4) / 2;
    for (int i = 0; i < P.n; i++) {
        int selected = i == P.sel, y = r.y + i * pitch;
        ui_card(r.x, y, r.w, ch, selected);
        uint32_t bg = selected ? COL_SEL : COL_PANEL;
        char number[8]; snprintf(number, sizeof number, "%d", i + 1);
        ui_align(group_x, y + ch / 2, 2, number, 2, selected ? COL_ACCENT : COL_DIM, bg, 0);
        ui_text(group_x + 4, y + ch / 2, label_w, P.items[i], selected ? COL_ACCENT : COL_TEXT, bg,
            A_BOLD | (selected && g_color_mode == COLOR_NONE ? A_REV : 0));
        add_hit(r.x, y, r.w, ch, K_ITEM | i);
    }
    if (note) ui_align(r.x, r.y + h - 1, r.w, "根据运算结构与重复字符估计难度。", 1, COL_DIM, C_DEFAULT, 0);
    draw_footer(SW < 70 ? "↑↓ 选择  Enter 确定  Esc 返回" : "↑↓ / Tab 选择   数字键 / Enter 确定   Esc 返回");
}

static void key_pick(int k) {
    if (k == K_ESC) g_screen = SCR_MENU;
    else if (k == K_UP) P.sel = (P.sel + P.n - 1) % P.n;
    else if (k == K_DOWN || k == K_TAB) P.sel = (P.sel + 1) % P.n;
    else if (k >= '1' && k < '1' + P.n) { P.sel = k - '1'; pick_activate(P.sel); }
    else if (k == K_ENTER) pick_activate(P.sel);
    else if (k & K_ITEM) {
        P.sel = k & 0xFF;
        pick_activate(P.sel);
    }
}

static int ui_menu_columns(void) {
    return SW >= 76 && ui_available_h() >= 27 ? 2 : 1;
}

static void draw_menu(void) {
    draw_header("本地出题与游戏", "");
    int columns = ui_menu_columns(), rows = (MENU_N + columns - 1) / columns;
    int ch, pitch, intro = columns == 2 ? 4 : 3;
    if (columns == 2) { ch = 5; pitch = 6; }
    else ui_list_metrics(rows, intro, &ch, &pitch);
    ui_rect r = ui_center(columns == 2 ? 68 : 56, intro + (rows - 1) * pitch + ch);
    ui_align(r.x, r.y, r.w, "N E R D L E", 1, COL_ACCENT, C_DEFAULT, A_BOLD);
    ui_align(r.x, r.y + 2, r.w, "一个等式，六次机会。", 1, COL_DIM, C_DEFAULT, 0);
    const char *hints[] = {"每天更新的 10 格挑战", "从本地题库随机选题", "简单 / 普通 / 困难", "输入等式，生成题码",
        "打开朋友的同一道题", "8 个字符，6 次机会", "解题、辅助、设置与统计", "结束本次游戏"};
    int gap = columns == 2 ? 4 : 0, cw = (r.w - gap) / columns;
    for (int i = 0; i < MENU_N; i++) {
        int selected = i == g_menu_sel, x = r.x + (i % columns) * (cw + gap), y = r.y + intro + (i / columns) * pitch;
        ui_card(x, y, cw, ch, selected);
        uint32_t bg = selected ? COL_SEL : COL_PANEL;
        char title[96]; snprintf(title, sizeof title, "%d  %s", i + 1, MENU[i].label);
        ui_align(x + 2, y + (ch == 5 ? 1 : ch / 2), cw - 4, title, 1,
            selected ? COL_ACCENT : COL_TEXT, bg, A_BOLD | (selected && g_color_mode == COLOR_NONE ? A_REV : 0));
        if (ch == 5) ui_align(x + 2, y + 3, cw - 4, hints[i], 1, COL_DIM, bg, 0);
        add_hit(x, y, cw, ch, K_ITEM | i);
    }
    draw_footer(SW < 70 ? "↑↓ 选择  Enter 开始  R 继续  Q 退出"
        : G.active ? "方向键 / Tab 选择   Enter 开始   R 继续上局   Q 退出" : "方向键 / Tab 选择   Enter 开始   Q 退出");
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
    case 3: open_custom(); break;
    case 4: open_input("输入分享码", "输入 NB- 开头的题码（后面共 10 位）", SCR_MENU, share_done); break;
    case 5: start_random(8, NB_DIFF_ANY); break;
    case 6: open_pick(PICK_TOOLS); break;
    default: g_quit = 1;
    }
}

static void key_menu(int k) {
    int columns = ui_menu_columns();
    if (k == K_UP) g_menu_sel = (g_menu_sel + MENU_N - columns) % MENU_N;
    else if (k == K_DOWN) g_menu_sel = (g_menu_sel + columns) % MENU_N;
    else if (k == K_LEFT) g_menu_sel = (g_menu_sel + MENU_N - 1) % MENU_N;
    else if (k == K_RIGHT || k == K_TAB) g_menu_sel = (g_menu_sel + 1) % MENU_N;
    else if (k == K_ENTER || k == ' ') menu_activate(g_menu_sel);
    else if ((k == 'r' || k == 'R') && G.active) g_screen = SCR_GAME;
    else if (k == 'q' || k == 'Q') g_quit = 1;
    else if (k == K_ESC) msg(COL_DIM, "按 Q 退出");
    else if (k & K_ITEM) { g_menu_sel = k & 0xFF; menu_activate(g_menu_sel); }
    else if (k >= '1' && k < '1' + MENU_N) { g_menu_sel = k - '1'; menu_activate(g_menu_sel); }
}

/* ================================================================ 主循环 */

static void draw(void) {
    screen_clear(canvas_bg());
    g_nhits = 0;
    if (SW < 44 || SH < 24) {
        put_center(SH / 2, "请放大终端至至少 44×24（Ctrl-C 退出）", COL_WARN, C_DEFAULT, A_BOLD);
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
    case SCR_CUSTOM: draw_custom(); break;
    }
}

static int g_pasting;
static void dispatch(int k) {
    if (k == K_PASTE_BEGIN) { g_pasting = 1; return; }
    if (k == K_PASTE_END) { g_pasting = 0; return; }
    if (g_pasting) {
        /* Pasting fills a draft only; newlines and shortcut letters cannot
         * submit a guess, leave the page, or trigger another action. */
        if (k < 32 || k >= 127) return;
        if (g_screen != SCR_INPUT &&
            !(g_screen == SCR_GAME && G.g.state == NB_PLAYING) &&
            !(g_screen == SCR_ASSIST && A.stage == 0 && !A.solved)) return;
        if (g_screen != SCR_INPUT && nb_sym_from_char((char)k) < 0) return;
    }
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
    if (SW < 44 || SH < 24) return;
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
        if (k == K_ESC || k == K_ENTER || k == 'q') g_screen = SCR_MENU;
        break;
    case SCR_HELP:
        if (k == K_ESC || k == K_ENTER || k == 'q') g_screen = SCR_MENU;
        else if (k == K_UP) g_help_scroll--;
        else if (k == K_DOWN) g_help_scroll++;
        else if (k == K_PGUP) g_help_scroll -= ui_available_h() - 2;
        else if (k == K_PGDN || k == ' ') g_help_scroll += ui_available_h() - 2;
        else if (k == K_HOME) g_help_scroll = 0;
        else if (k == K_END) g_help_scroll = 10000;
        break;
    case SCR_INPUT: key_input(k); break;
    case SCR_PICK: key_pick(k); break;
    case SCR_CUSTOM: key_custom(k); break;
    }
    /* 换了页面且这次按键没有产生新提示：清掉上一页的提示 */
    if (g_screen != prev_screen && g_msg_serial == prev_serial) g_msg[0] = 0;
}

int app_main(void) {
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
