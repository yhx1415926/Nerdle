/* Stream decoding regressions: no terminal, dictionary, or solver required. */
#include "../term.c"
#include <assert.h>

#ifndef _WIN32
static void append(const char *bytes, size_t n) {
    assert(g_input_len + n <= sizeof g_input);
    memcpy(g_input + g_input_len, bytes, n);
    g_input_len += n;
}

int main(void) {
    int keys[64], n, count = 0;
    char burst[1000];
    for (int i = 0; i < (int)sizeof burst; i++) burst[i] = (char)('0' + i % 10);
    append(burst, sizeof burst);
    while ((n = decode_input(keys, 64, 100))) {
        for (int i = 0; i < n; i++) assert(keys[i] == burst[count++]);
    }
    assert(count == (int)sizeof burst && !g_input_len);

    /* Every byte may arrive in a separate read, including UTF-8 operators. */
    const char *streams[] = {"\x1b[A", "\x1b[3;5~", "\x1b[6;2~", "\x1bOP", "×", "÷", "−", "\x1b[200~", "\x1b[201~"};
    const int expected[] = {K_UP, K_DEL, K_PGDN, K_F1, '*', '/', '-', K_PASTE_BEGIN, K_PASTE_END};
    for (int s = 0; s < 9; s++) {
        size_t len = strlen(streams[s]);
        for (size_t i = 0; i < len; i++) {
            append(streams[s] + i, 1);
            n = decode_input(keys, 64, 1000 + (double)i);
            if (i + 1 == len) assert(n == 1 && keys[0] == expected[s]);
            else assert(n == 0);
        }
        assert(!g_input_len);
    }
    append("\x1b", 1);
    assert(decode_input(keys, 64, 2000) == 0);
    assert(decode_input(keys, 64, 2000 + INPUT_TIMEOUT_MS) == 1 && keys[0] == K_ESC);
    append("\x1b[", 2);
    assert(decode_input(keys, 64, 3000) == 0);
    assert(decode_input(keys, 64, 3000 + INPUT_TIMEOUT_MS) == 0 && !g_input_len);
    append("\xC3" "1", 2); /* Invalid UTF-8 cannot swallow the next ASCII key. */
    assert(decode_input(keys, 64, 4000) == 1 && keys[0] == '1');

    int key;
    const char *mouse = "\x1b[<0;4096;4096M";
    assert(parse_csi((const unsigned char *)mouse, (int)strlen(mouse), &key) == (int)strlen(mouse));
    assert(K_IS_MOUSE(key) && K_MOUSE_X(key) == 4095 && K_MOUSE_Y(key) == 4095);
    const char *overflow = "\x1b[<0;99999999999999999999;2M";
    assert(parse_csi((const unsigned char *)overflow, (int)strlen(overflow), &key) > 0 && key == K_NONE);
    const char *huge = "\x1b[9999999999999999999999~";
    assert(parse_csi((const unsigned char *)huge, (int)strlen(huge), &key) > 0 && key == K_NONE);
    puts("PASS: buffered bursts, fragmented escape/UTF-8, modified keys, paste markers, timeouts, bounded mouse coordinates");
    return 0;
}
#else
int main(void) { puts("POSIX stream decoder tests skipped on Windows"); return 0; }
#endif
