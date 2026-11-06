/* 终端层实现。平台部分仿照 ThreeBodyCalendar/Terminal/trisolaris.c：
 * POSIX 用 termios + poll，Windows 用控制台 API + VT 序列；屏幕按单元格双缓冲，只输出变化部分。 */
#if !defined(_WIN32) && !defined(_GNU_SOURCE)
#define _GNU_SOURCE
#endif
#define _CRT_SECURE_NO_WARNINGS

#include "term.h"

#include <errno.h>
#include <limits.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#ifdef _WIN32
#include <windows.h>
#else
#include <poll.h>
#include <sys/ioctl.h>
#include <termios.h>
#include <unistd.h>
#endif

typedef struct {
    char s[8];
    uint8_t len, w;
    uint32_t fg, bg;
    uint8_t attr;
} cell_t;

int SW = 80, SH = 24;
int g_color_mode = COLOR_TRUE;
int g_ascii = 0;
volatile int g_quit = 0;
static volatile int g_winch = 0;
static int g_tty_raw = 0, g_mouse = 0;
static cell_t *g_scr, *g_prev;
static int g_full = 1;
static uint32_t g_canvas_bg = C_DEFAULT;
#ifdef NERDLE_UI_TEST
static int g_clipped_writes;
#endif

static char *g_out;
static size_t g_out_len, g_out_cap;

static void ob_put(const char *s, size_t n) {
    if (g_out_len + n + 1 > g_out_cap) {
        g_out_cap = (g_out_len + n + 1) * 2;
        g_out = (char *)realloc(g_out, g_out_cap);
        if (!g_out) abort();
    }
    memcpy(g_out + g_out_len, s, n);
    g_out_len += n;
}
static void ob_puts(const char *s) { ob_put(s, strlen(s)); }
static void ob_printf(const char *fmt, ...) {
    char b[128];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(b, sizeof b, fmt, ap);
    va_end(ap);
    if (n > 0) ob_put(b, (size_t)(n < (int)sizeof b ? n : (int)sizeof b - 1));
}

double term_now_ms(void) {
#ifdef _WIN32
    LARGE_INTEGER f, c;
    QueryPerformanceFrequency(&f);
    QueryPerformanceCounter(&c);
    return (double)c.QuadPart * 1000.0 / (double)f.QuadPart;
#else
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec * 1000.0 + (double)ts.tv_nsec / 1e6;
#endif
}

#ifdef _WIN32

static HANDLE g_hin, g_hout;
static DWORD g_in_mode, g_out_mode;
static UINT g_out_cp, g_in_cp;
static int g_repeat_key, g_repeats;

static void term_write(const char *s, size_t n) {
    DWORD w;
    while (n > 0) {
        if (!WriteFile(g_hout, s, (DWORD)(n > 65536 ? 65536 : n), &w, NULL) || w == 0) return;
        s += w;
        n -= w;
    }
}

int term_is_tty(void) {
    DWORD m;
    return GetConsoleMode(GetStdHandle(STD_INPUT_HANDLE), &m) && GetConsoleMode(GetStdHandle(STD_OUTPUT_HANDLE), &m);
}

static BOOL WINAPI on_console_ctrl(DWORD type) {
    (void)type;
    g_quit = 1;
    return TRUE;
}

void term_close(void) {
    if (!g_tty_raw) return;
    const char *s = "\x1b[0m\x1b[?1000l\x1b[?1006l\x1b[?25h\x1b[?7h\x1b[?1049l";
    term_write(s, strlen(s));
    SetConsoleMode(g_hin, g_in_mode);
    SetConsoleMode(g_hout, g_out_mode);
    SetConsoleOutputCP(g_out_cp);
    SetConsoleCP(g_in_cp);
    g_tty_raw = 0;
}

int term_open(int mouse) {
    g_hin = GetStdHandle(STD_INPUT_HANDLE);
    g_hout = GetStdHandle(STD_OUTPUT_HANDLE);
    if (!GetConsoleMode(g_hin, &g_in_mode) || !GetConsoleMode(g_hout, &g_out_mode)) return -1;
    g_out_cp = GetConsoleOutputCP();
    g_in_cp = GetConsoleCP();
    if (!SetConsoleMode(g_hout, g_out_mode | ENABLE_PROCESSED_OUTPUT | 0x0004 /* VT */)) return -2;
    /* 关闭快速编辑以接收鼠标事件 */
    SetConsoleMode(g_hin, ENABLE_WINDOW_INPUT | ENABLE_EXTENDED_FLAGS | (mouse ? ENABLE_MOUSE_INPUT : 0));
    SetConsoleOutputCP(CP_UTF8);
    SetConsoleCP(CP_UTF8);
    SetConsoleCtrlHandler(on_console_ctrl, TRUE);
    g_tty_raw = 1;
    g_mouse = mouse;
    atexit(term_close);
    const char *s = "\x1b[?1049h\x1b[?25l\x1b[?7l\x1b[2J";
    term_write(s, strlen(s));
    screen_resize();
    return 0;
}

static void term_size(int *w, int *h) {
    CONSOLE_SCREEN_BUFFER_INFO info;
    if (GetConsoleScreenBufferInfo(GetStdHandle(STD_OUTPUT_HANDLE), &info)) {
        *w = info.srWindow.Right - info.srWindow.Left + 1;
        *h = info.srWindow.Bottom - info.srWindow.Top + 1;
    } else {
        *w = 80;
        *h = 24;
    }
}

void term_wait_input(int ms) {
    if (!g_repeats) WaitForSingleObject(g_hin, (DWORD)(ms > 0 ? ms : 0));
}

int term_read_keys(int *keys, int max) {
    int k = 0;
    DWORD pending = 0;
    if (g_winch && k < max) {
        g_winch = 0;
        keys[k++] = K_RESIZE;
    }
    while (g_repeats && k < max) { keys[k++] = g_repeat_key; g_repeats--; }
    while (k < max && GetNumberOfConsoleInputEvents(g_hin, &pending) && pending > 0) {
        INPUT_RECORD rec[1];
        DWORD got = 0;
        /* Consume one record at a time: one record may contain many repeats. */
        if (!ReadConsoleInputW(g_hin, rec, 1, &got)) break;
        for (DWORD i = 0; i < got && k < max; i++) {
            if (rec[i].EventType == WINDOW_BUFFER_SIZE_EVENT) {
                keys[k++] = K_RESIZE;
                continue;
            }
            if (rec[i].EventType == MOUSE_EVENT) {
                MOUSE_EVENT_RECORD *m = &rec[i].Event.MouseEvent;
                if (m->dwEventFlags == 0 && (m->dwButtonState & FROM_LEFT_1ST_BUTTON_PRESSED)) {
                    CONSOLE_SCREEN_BUFFER_INFO info;
                    int top = 0, left = 0;
                    if (GetConsoleScreenBufferInfo(g_hout, &info)) {
                        top = info.srWindow.Top;
                        left = info.srWindow.Left;
                    }
                    int x = m->dwMousePosition.X - left, y = m->dwMousePosition.Y - top;
                    if (x >= 0 && y >= 0) keys[k++] = K_MOUSE | (y << 12) | x;
                }
                continue;
            }
            if (rec[i].EventType != KEY_EVENT || !rec[i].Event.KeyEvent.bKeyDown) continue;
            KEY_EVENT_RECORD *e = &rec[i].Event.KeyEvent;
            int key = K_NONE;
            switch (e->wVirtualKeyCode) {
            case VK_UP: key = K_UP; break;
            case VK_DOWN: key = K_DOWN; break;
            case VK_LEFT: key = K_LEFT; break;
            case VK_RIGHT: key = K_RIGHT; break;
            case VK_PRIOR: key = K_PGUP; break;
            case VK_NEXT: key = K_PGDN; break;
            case VK_HOME: key = K_HOME; break;
            case VK_END: key = K_END; break;
            case VK_DELETE: key = K_DEL; break;
            case VK_F1: key = K_F1; break;
            case VK_BACK: key = K_BS; break;
            case VK_RETURN: key = K_ENTER; break;
            case VK_ESCAPE: key = K_ESC; break;
            default: {
                WCHAR ch = e->uChar.UnicodeChar;
                if (ch > 0 && ch < 128) key = ch;
                else if (ch == 0x00D7) key = '*';
                else if (ch == 0x00F7) key = '/';
                else if (ch == 0x2212) key = '-';
            }
            }
            if (key == K_NONE) continue;
            g_repeat_key = key;
            g_repeats = e->wRepeatCount ? e->wRepeatCount : 1;
            while (g_repeats && k < max) { keys[k++] = key; g_repeats--; }
        }
    }
    return k;
}

#else /* POSIX */

static struct termios g_orig_tio;
/* Keep unread keys and partial escape/UTF-8 sequences between frames. */
static unsigned char g_input[4096];
static size_t g_input_len;
static double g_input_since;
static int g_input_waiting;
#define INPUT_TIMEOUT_MS 60

static void term_write(const char *s, size_t n) {
    while (n > 0) {
        ssize_t w = write(STDOUT_FILENO, s, n);
        if (w < 0) {
            if (errno == EINTR || errno == EAGAIN) continue;
            return;
        }
        s += w;
        n -= (size_t)w;
    }
}

int term_is_tty(void) { return isatty(STDIN_FILENO) && isatty(STDOUT_FILENO); }

void term_close(void) {
    if (!g_tty_raw) return;
    const char *s = "\x1b[0m\x1b[?2004l\x1b[?1000l\x1b[?1006l\x1b[?25h\x1b[?7h\x1b[?1049l";
    term_write(s, strlen(s));
    tcsetattr(STDIN_FILENO, TCSAFLUSH, &g_orig_tio);
    g_tty_raw = 0;
}

static void on_signal(int sig) {
    if (sig == SIGWINCH) {
        g_winch = 1;
        return;
    }
    if (sig == SIGTERM || sig == SIGHUP || sig == SIGINT) {
        g_quit = 1;
        return;
    }
    term_close();
    signal(sig, SIG_DFL);
    raise(sig);
}

int term_open(int mouse) {
    if (tcgetattr(STDIN_FILENO, &g_orig_tio) < 0) return -1;
    struct termios t = g_orig_tio;
    t.c_lflag &= ~(tcflag_t)(ECHO | ICANON | ISIG | IEXTEN);
    t.c_iflag &= ~(tcflag_t)(IXON | ICRNL | BRKINT | INPCK | ISTRIP);
    t.c_cc[VMIN] = 0;
    t.c_cc[VTIME] = 0;
    if (tcsetattr(STDIN_FILENO, TCSAFLUSH, &t) < 0) return -1;
    struct sigaction sa;
    memset(&sa, 0, sizeof sa);
    sa.sa_handler = on_signal;
    sigaction(SIGWINCH, &sa, NULL);
    sigaction(SIGTERM, &sa, NULL);
    sigaction(SIGHUP, &sa, NULL);
    signal(SIGSEGV, on_signal);
    signal(SIGABRT, on_signal);
    g_tty_raw = 1;
    g_mouse = mouse;
    g_input_len = 0;
    g_input_waiting = 0;
    atexit(term_close);
    const char *s = "\x1b[?1049h\x1b[?25l\x1b[?7l\x1b[?2004h\x1b[2J";
    term_write(s, strlen(s));
    if (mouse) {
        const char *m = "\x1b[?1000h\x1b[?1006h";
        term_write(m, strlen(m));
    }
    screen_resize();
    return 0;
}

static void term_size(int *w, int *h) {
    struct winsize ws;
    if (ioctl(STDOUT_FILENO, TIOCGWINSZ, &ws) == 0 && ws.ws_col > 0 && ws.ws_row > 0) {
        *w = ws.ws_col;
        *h = ws.ws_row;
    } else {
        *w = 80;
        *h = 24;
    }
}

void term_wait_input(int ms) {
    if (g_input_len) {
        if (!g_input_waiting) return;
        int remaining = INPUT_TIMEOUT_MS - (int)(term_now_ms() - g_input_since);
        if (remaining <= 0) return;
        if (ms > remaining) ms = remaining;
    }
    struct pollfd pfd = {STDIN_FILENO, POLLIN, 0};
    poll(&pfd, 1, ms > 0 ? ms : 0);
}

/* 解析 CSI 序列；返回消耗的字节数（从 ESC 起），未完整返回 0 */
static int parse_csi(const unsigned char *b, int n, int *key) {
    /* b[0] = ESC, b[1] = '[' 或 'O' */
    if (n < 3) return 0;
    if (b[1] == 'O') {
        unsigned char c = b[2];
        *key = c == 'A' ? K_UP : c == 'B' ? K_DOWN : c == 'C' ? K_RIGHT : c == 'D' ? K_LEFT : c == 'H' ? K_HOME
             : c == 'F' ? K_END : c == 'P' ? K_F1 : K_NONE;
        return 3;
    }
    if (b[2] == '<') { /* SGR 鼠标：ESC [ < btn ; x ; y M/m */
        int i = 3, v[3] = {0, 0, 0}, f = 0;
        while (i < n && f < 3) {
            if (b[i] >= '0' && b[i] <= '9') {
                if (v[f] < 10000) v[f] = v[f] * 10 + (b[i] - '0');
            }
            else if (b[i] == ';') f++;
            else break;
            i++;
        }
        if (i >= n) return 0;
        unsigned char fin = b[i];
        *key = K_NONE;
        if (f == 2 && fin == 'M' && (v[0] & 3) == 0 && !(v[0] & 32) && !(v[0] & 64) &&
            v[1] > 0 && v[1] <= 4096 && v[2] > 0 && v[2] <= 4096)
            *key = K_MOUSE | ((v[2] - 1) << 12) | (v[1] - 1);
        return i + 1;
    }
    int i = 2, num = 0, first = 1;
    while (i < n && ((b[i] >= '0' && b[i] <= '9') || b[i] == ';')) {
        if (b[i] == ';') first = 0;
        else if (first && num < 10000) num = num * 10 + (b[i] - '0');
        i++;
    }
    if (i >= n) return 0;
    unsigned char c = b[i];
    *key = K_NONE;
    if (c == 'A') *key = K_UP;
    else if (c == 'B') *key = K_DOWN;
    else if (c == 'C') *key = K_RIGHT;
    else if (c == 'D') *key = K_LEFT;
    else if (c == 'H') *key = K_HOME;
    else if (c == 'F') *key = K_END;
    else if (c == '~') {
        *key = num == 5 ? K_PGUP : num == 6 ? K_PGDN : (num == 1 || num == 7) ? K_HOME : (num == 4 || num == 8) ? K_END
             : num == 3 ? K_DEL : num == 11 ? K_F1 : num == 200 ? K_PASTE_BEGIN : num == 201 ? K_PASTE_END : K_NONE;
    }
    return i + 1;
}

/* Decode only as many events as the caller can accept; retain the rest. */
static int decode_input(int *keys, int max, double now) {
    if (max <= 0) return 0;
    int k = 0;
    size_t i = 0;
    int was_waiting = g_input_waiting;
    g_input_waiting = 0;
    while (i < g_input_len && k < max) {
        unsigned char c = g_input[i];
        size_t left = g_input_len - i, used = 1;
        int key = K_NONE, incomplete = 0;
        if (c == 0x1b) {
            if (left == 1) incomplete = 1;
            else if (g_input[i + 1] == '[' || g_input[i + 1] == 'O') {
                int parsed = parse_csi(g_input + i, (int)left, &key);
                if (parsed) used = (size_t)parsed;
                else incomplete = 1;
            } else key = K_ESC;
        } else if (c >= 0xC2 && c <= 0xF4) {
            size_t width = c < 0xE0 ? 2 : c < 0xF0 ? 3 : 4;
            size_t valid = 1;
            while (valid < left && valid < width && (g_input[i + valid] & 0xC0) == 0x80) valid++;
            if (valid == left && left < width) incomplete = 1;
            else if (valid == width) {
                used = width;
                if (c == 0xC3 && g_input[i + 1] == 0x97) key = '*';
                else if (c == 0xC3 && g_input[i + 1] == 0xB7) key = '/';
                else if (c == 0xE2 && g_input[i + 1] == 0x88 && g_input[i + 2] == 0x92) key = '-';
            }
        } else if (c == '\r' || c == '\n') key = K_ENTER;
        else if (c == 8 || c == 127) key = K_BS;
        else if (c < 128) key = c;
        if (incomplete) {
            if (!was_waiting || i > 0) g_input_since = now;
            if (now - g_input_since < INPUT_TIMEOUT_MS) {
                g_input_waiting = 1;
                break;
            }
            /* A lone Escape is a key. Discard timed-out incomplete sequences. */
            key = c == 0x1b && left == 1 ? K_ESC : K_NONE;
            used = left;
        }
        i += used;
        was_waiting = 0;
        if (key != K_NONE) keys[k++] = key;
    }
    if (i) { memmove(g_input, g_input + i, g_input_len - i); g_input_len -= i; }
    return k;
}

int term_read_keys(int *keys, int max) {
    if (max <= 0) return 0;
    int k = 0;
    if (g_winch) { g_winch = 0; keys[k++] = K_RESIZE; }
    if (g_input_len < sizeof g_input) {
        ssize_t n = read(STDIN_FILENO, g_input + g_input_len, sizeof g_input - g_input_len);
        if (n > 0) g_input_len += (size_t)n;
    }
    return k + decode_input(keys + k, max - k, term_now_ms());
}

#endif

int term_detect_color(void) {
    const char *ct = getenv("COLORTERM");
    const char *tm = getenv("TERM");
    if (getenv("NO_COLOR")) return COLOR_NONE;
    if (ct && (strstr(ct, "truecolor") || strstr(ct, "24bit"))) return COLOR_TRUE;
#ifdef _WIN32
    if (getenv("WT_SESSION")) return COLOR_TRUE;
    return COLOR_256;
#else
    if (tm && strcmp(tm, "linux") == 0) return COLOR_16;
    if (tm && strstr(tm, "256")) return COLOR_256;
    if (getenv("TERM_PROGRAM")) return COLOR_TRUE; /* iTerm2、Apple Terminal（14+）、VS Code 等 */
    return COLOR_256;
#endif
}

/* ---------------------------------------------------------------- 屏幕 */

static void ob_flush(void) {
    term_write(g_out, g_out_len);
    g_out_len = 0;
}

void screen_resize(void) {
    term_size(&SW, &SH);
    if (SW < 20) SW = 20;
    if (SH < 8) SH = 8;
    g_scr = (cell_t *)realloc(g_scr, sizeof(cell_t) * (size_t)(SW * SH));
    g_prev = (cell_t *)realloc(g_prev, sizeof(cell_t) * (size_t)(SW * SH));
    if (!g_scr || !g_prev) abort();
    g_full = 1;
}

void screen_force_redraw(void) { g_full = 1; }

void screen_clear(uint32_t bg) {
    g_canvas_bg = bg;
    for (int i = 0; i < SW * SH; i++) {
        cell_t *c = &g_scr[i];
        memset(c, 0, sizeof *c);
        c->s[0] = ' ';
        c->len = 1;
        c->w = 1;
        c->fg = C_DEFAULT;
        c->bg = bg;
    }
}

static int cell_eq(const cell_t *a, const cell_t *b) {
    return a->len == b->len && a->w == b->w && a->fg == b->fg && a->bg == b->bg && a->attr == b->attr &&
           memcmp(a->s, b->s, a->len) == 0;
}

static const uint32_t ansi16[16] = {0x000000, 0xAA0000, 0x00AA00, 0xAA5500, 0x0000AA, 0xAA00AA, 0x00AAAA, 0xAAAAAA,
                                    0x555555, 0xFF5555, 0x55FF55, 0xFFFF55, 0x5555FF, 0xFF55FF, 0x55FFFF, 0xFFFFFF};
static int rgb_to_16(uint32_t c) {
    int r = (int)(c >> 16) & 255, g = (int)(c >> 8) & 255, b = (int)c & 255, best = 7;
    long bd = LONG_MAX;
    for (int i = 0; i < 16; i++) {
        int dr = r - (int)((ansi16[i] >> 16) & 255), dg = g - (int)((ansi16[i] >> 8) & 255),
            db = b - (int)(ansi16[i] & 255);
        long d = (long)dr * dr * 3 + (long)dg * dg * 4 + (long)db * db * 2;
        if (d < bd) {
            bd = d;
            best = i;
        }
    }
    return best;
}
static int rgb_to_256(uint32_t c) {
    /* xterm 色立方的刻度不是线性的 0,51,102...，而是 0,95,135,175,215,255。
     * 同时比较灰阶，避免低饱和度主题被错误量化成鲜艳的蓝绿或紫色。 */
    static const int level[] = {0, 95, 135, 175, 215, 255};
    int rgb[] = {(int)(c >> 16) & 255, (int)(c >> 8) & 255, (int)c & 255};
    int idx[3] = {0, 0, 0};
    for (int channel = 0; channel < 3; channel++)
        for (int i = 1; i < 6; i++)
            if (abs(rgb[channel] - level[i]) < abs(rgb[channel] - level[idx[channel]])) idx[channel] = i;
    int dr = rgb[0] - level[idx[0]], dg = rgb[1] - level[idx[1]], db = rgb[2] - level[idx[2]];
    int cube_distance = dr * dr * 3 + dg * dg * 4 + db * db * 2;
    int average = (rgb[0] * 3 + rgb[1] * 4 + rgb[2] * 2) / 9;
    int gray_index = (average - 8 + 5) / 10;
    if (gray_index < 0) gray_index = 0;
    if (gray_index > 23) gray_index = 23;
    int gray = 8 + gray_index * 10;
    dr = rgb[0] - gray; dg = rgb[1] - gray; db = rgb[2] - gray;
    int gray_distance = dr * dr * 3 + dg * dg * 4 + db * db * 2;
    return gray_distance <= cube_distance ? 232 + gray_index : 16 + 36 * idx[0] + 6 * idx[1] + idx[2];
}

static void emit_sgr(uint32_t fg, uint32_t bg, int attr) {
    ob_puts("\x1b[0");
    if (attr & A_BOLD) ob_puts(";1");
    if (attr & A_DIM) ob_puts(";2");
    if (attr & A_UNDER) ob_puts(";4");
    if (attr & A_REV) ob_puts(";7");
    if (g_color_mode != COLOR_NONE) {
        if (fg != C_DEFAULT) {
            if (g_color_mode == COLOR_TRUE) ob_printf(";38;2;%u;%u;%u", (fg >> 16) & 255, (fg >> 8) & 255, fg & 255);
            else if (g_color_mode == COLOR_256) ob_printf(";38;5;%d", rgb_to_256(fg));
            else {
                int i = rgb_to_16(fg);
                ob_printf(";%d", i < 8 ? 30 + i : 90 + i - 8);
            }
        }
        if (bg != C_DEFAULT) {
            if (g_color_mode == COLOR_TRUE) ob_printf(";48;2;%u;%u;%u", (bg >> 16) & 255, (bg >> 8) & 255, bg & 255);
            else if (g_color_mode == COLOR_256) ob_printf(";48;5;%d", rgb_to_256(bg));
            else {
                int i = rgb_to_16(bg);
                ob_printf(";%d", i < 8 ? 40 + i : 100 + i - 8);
            }
        }
    }
    ob_puts("m");
}

void screen_flush(void) {
    int full = g_full;
    if (full) ob_puts("\x1b[0m\x1b[2J");
    uint32_t cfg = 1, cbg = 1;
    int cattr = -1, cx = -1, cy = -1;
    for (int y = 0; y < SH; y++)
        for (int x = 0; x < SW; x++) {
            cell_t *c = &g_scr[y * SW + x];
            if (c->w == 0) continue;
            int same = !full && cell_eq(c, &g_prev[y * SW + x]);
            if (same && c->w == 2 && x + 1 < SW) same = cell_eq(&g_scr[y * SW + x + 1], &g_prev[y * SW + x + 1]);
            if (same) continue;
            if (cy != y || cx != x) ob_printf("\x1b[%d;%dH", y + 1, x + 1);
            if (c->fg != cfg || c->bg != cbg || c->attr != cattr) {
                emit_sgr(c->fg, c->bg, c->attr);
                cfg = c->fg;
                cbg = c->bg;
                cattr = c->attr;
            }
            ob_put(c->s, c->len);
            cx = x + c->w;
            cy = y;
        }
    ob_puts("\x1b[0m");
    ob_flush();
    memcpy(g_prev, g_scr, sizeof(cell_t) * (size_t)(SW * SH));
    g_full = 0;
}

/* ---------------------------------------------------------------- 文本 */

uint32_t utf8_next(const char **ps) {
    const unsigned char *s = (const unsigned char *)*ps;
    uint32_t c = s[0];
    int n = 1;
    if (c >= 0xF0 && s[1] && s[2] && s[3]) {
        c = ((c & 7u) << 18) | ((s[1] & 63u) << 12) | ((s[2] & 63u) << 6) | (s[3] & 63u);
        n = 4;
    } else if (c >= 0xE0 && s[1] && s[2]) {
        c = ((c & 15u) << 12) | ((s[1] & 63u) << 6) | (s[2] & 63u);
        n = 3;
    } else if (c >= 0xC0 && s[1]) {
        c = ((c & 31u) << 6) | (s[1] & 63u);
        n = 2;
    }
    *ps += n;
    return c;
}

int cp_width(uint32_t c) {
    if (c < 0x1100) return 1;
    if ((c <= 0x115F) || (c >= 0x2E80 && c <= 0x303E) || (c >= 0x3041 && c <= 0x33FF) ||
        (c >= 0x3400 && c <= 0x4DBF) || (c >= 0x4E00 && c <= 0x9FFF) || (c >= 0xA000 && c <= 0xA4CF) ||
        (c >= 0xAC00 && c <= 0xD7A3) || (c >= 0xF900 && c <= 0xFAFF) || (c >= 0xFE30 && c <= 0xFE4F) ||
        (c >= 0xFF00 && c <= 0xFF60) || (c >= 0xFFE0 && c <= 0xFFE6) || (c >= 0x1F300 && c <= 0x1FAFF) ||
        (c >= 0x20000 && c <= 0x3FFFD))
        return 2;
    return 1;
}

int text_width(const char *s) {
    int w = 0;
    while (*s) w += cp_width(utf8_next(&s));
    return w;
}

void put_cell(int x, int y, const char *bytes, int len, int w, uint32_t fg, uint32_t bg, int attr) {
    /* 未指定的背景继承画布，避免边框露出终端原本的背景色。 */
    if (bg == C_DEFAULT) bg = g_canvas_bg;
    if (x < 0 || y < 0 || y >= SH || x >= SW) {
#ifdef NERDLE_UI_TEST
        if (g_clipped_writes < 3) fprintf(stderr, "clipped (%d,%d), viewport %dx%d\n", x, y, SW, SH);
        g_clipped_writes++;
#endif
        return;
    }
    if (w == 2 && x + 1 >= SW) {
        bytes = " ";
        len = 1;
        w = 1;
    }
    cell_t *c = &g_scr[y * SW + x];
    if (c->w == 0 && x > 0) {
        cell_t *p = c - 1;
        p->s[0] = ' ';
        p->len = 1;
        p->w = 1;
    }
    if (c->w == 2 && x + 1 < SW) {
        cell_t *n = c + 1;
        n->s[0] = ' ';
        n->len = 1;
        n->w = 1;
        n->fg = c->fg;
        n->bg = c->bg;
        n->attr = c->attr;
    }
    if (len > 7) len = 7;
    memcpy(c->s, bytes, (size_t)len);
    c->len = (uint8_t)len;
    c->w = (uint8_t)w;
    c->fg = fg;
    c->bg = bg;
    c->attr = (uint8_t)attr;
    if (w == 2) {
        cell_t *n = c + 1;
        if (n->w == 2 && x + 2 < SW) {
            cell_t *nn = n + 1;
            nn->s[0] = ' ';
            nn->len = 1;
            nn->w = 1;
        }
        n->len = 0;
        n->w = 0;
        n->fg = fg;
        n->bg = bg;
        n->attr = (uint8_t)attr;
    }
}

int put_text(int x, int y, int maxw, const char *s, uint32_t fg, uint32_t bg, int attr) {
    if (maxw <= 0) maxw = SW - x;
    int used = 0;
    while (*s) {
        const char *st = s;
        uint32_t cp = utf8_next(&s);
        int w = cp_width(cp);
        if (used + w > maxw) break;
        put_cell(x + used, y, st, (int)(s - st), w, fg, bg, attr);
        used += w;
    }
    return used;
}

int put_fmt(int x, int y, int maxw, uint32_t fg, uint32_t bg, int attr, const char *fmt, ...) {
    char b[1024];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(b, sizeof b, fmt, ap);
    va_end(ap);
    return put_text(x, y, maxw, b, fg, bg, attr);
}

void fill_rect(int x, int y, int w, int h, uint32_t bg) {
    for (int j = 0; j < h; j++)
        for (int i = 0; i < w; i++) put_cell(x + i, y + j, " ", 1, 1, C_DEFAULT, bg, 0);
}

void put_center(int y, const char *s, uint32_t fg, uint32_t bg, int attr) {
    int w = text_width(s);
    put_text((SW - w) / 2 > 0 ? (SW - w) / 2 : 0, y, 0, s, fg, bg, attr);
}

void hline(int x, int y, int w, uint32_t fg) {
    const char *ch = g_ascii ? "-" : "─";
    for (int i = 0; i < w; i++) put_cell(x + i, y, ch, (int)strlen(ch), 1, fg, C_DEFAULT, 0);
}

void draw_box(int x, int y, int w, int h, uint32_t fg, const char *title) {
    const char *tl = g_ascii ? "+" : "╭", *tr = g_ascii ? "+" : "╮", *bl = g_ascii ? "+" : "╰",
               *br = g_ascii ? "+" : "╯", *hz = g_ascii ? "-" : "─", *vt = g_ascii ? "|" : "│";
    if (w < 2 || h < 2) return;
    put_cell(x, y, tl, (int)strlen(tl), 1, fg, C_DEFAULT, 0);
    put_cell(x + w - 1, y, tr, (int)strlen(tr), 1, fg, C_DEFAULT, 0);
    put_cell(x, y + h - 1, bl, (int)strlen(bl), 1, fg, C_DEFAULT, 0);
    put_cell(x + w - 1, y + h - 1, br, (int)strlen(br), 1, fg, C_DEFAULT, 0);
    for (int i = 1; i < w - 1; i++) {
        put_cell(x + i, y, hz, (int)strlen(hz), 1, fg, C_DEFAULT, 0);
        put_cell(x + i, y + h - 1, hz, (int)strlen(hz), 1, fg, C_DEFAULT, 0);
    }
    for (int j = 1; j < h - 1; j++) {
        put_cell(x, y + j, vt, (int)strlen(vt), 1, fg, C_DEFAULT, 0);
        put_cell(x + w - 1, y + j, vt, (int)strlen(vt), 1, fg, C_DEFAULT, 0);
    }
    if (title && *title) {
        put_text(x + 2, y, w - 4, " ", fg, C_DEFAULT, 0);
        int tw = put_text(x + 3, y, w - 6, title, fg, C_DEFAULT, A_BOLD);
        put_text(x + 3 + tw, y, 1, " ", fg, C_DEFAULT, 0);
    }
}
