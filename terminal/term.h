/* 终端层：原始模式、按键与鼠标、双缓冲屏幕、UTF-8 文本宽度。不依赖 ncurses。 */
#ifndef NERDLE_TERM_H
#define NERDLE_TERM_H

#include <stdint.h>

#define C_DEFAULT 0xFF000000u
#define A_BOLD 1
#define A_DIM 2
#define A_REV 4
#define A_UNDER 8

enum { COLOR_AUTO = 0, COLOR_TRUE, COLOR_256, COLOR_16, COLOR_NONE };

enum {
    K_NONE = -1,
    K_TAB = 9,
    K_ENTER = 13,
    K_ESC = 27,
    K_BS = 127,
    K_UP = 1000,
    K_DOWN,
    K_LEFT,
    K_RIGHT,
    K_PGUP,
    K_PGDN,
    K_HOME,
    K_END,
    K_DEL,
    K_F1,
    K_RESIZE,
    K_PASTE_BEGIN,
    K_PASTE_END,
    K_CLEAR = 21 /* Ctrl-U */
};

/* 鼠标左键按下编码为 K_MOUSE | (y << 12) | x */
#define K_MOUSE 0x1000000
#define K_IS_MOUSE(k) (((k) & K_MOUSE) != 0)
#define K_MOUSE_X(k) ((k) & 0xFFF)
#define K_MOUSE_Y(k) (((k) >> 12) & 0xFFF)

extern int SW, SH;
extern int g_color_mode;
extern int g_ascii;
extern volatile int g_quit;

int term_is_tty(void);
int term_open(int mouse);
void term_close(void);
void term_wait_input(int ms);
int term_read_keys(int *keys, int max);
int term_detect_color(void);
double term_now_ms(void);

void screen_resize(void);
void screen_clear(uint32_t bg);
void screen_flush(void);
void screen_force_redraw(void);

uint32_t utf8_next(const char **ps);
int cp_width(uint32_t c);
int text_width(const char *s);

void put_cell(int x, int y, const char *bytes, int len, int w, uint32_t fg, uint32_t bg, int attr);
int put_text(int x, int y, int maxw, const char *s, uint32_t fg, uint32_t bg, int attr);
int put_fmt(int x, int y, int maxw, uint32_t fg, uint32_t bg, int attr, const char *fmt, ...);
void fill_rect(int x, int y, int w, int h, uint32_t bg);
void put_center(int y, const char *s, uint32_t fg, uint32_t bg, int attr);
void hline(int x, int y, int w, uint32_t fg);
void draw_box(int x, int y, int w, int h, uint32_t fg, const char *title);

#endif
