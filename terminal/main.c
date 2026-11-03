/* Nerdle 终端版入口。 */
#define _CRT_SECURE_NO_WARNINGS

#include "common.h"
#include "term.h"

#include <stdio.h>
#include <string.h>

int app_main(void);
int batch_main(int argc, char **argv);
int batch_usage(void);

int main(int argc, char **argv) {
    data_init(argc > 0 ? argv[0] : NULL);
    settings_load();
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--batch")) {
            int r = batch_main(argc - i - 1, argv + i + 1);
            data_free();
            return r;
        }
        if (!strcmp(argv[i], "--help") || !strcmp(argv[i], "-h")) return batch_usage();
        if (!strcmp(argv[i], "--version")) {
            printf("nerdle %s\n", nb_version());
            return 0;
        }
        if (!strcmp(argv[i], "--ascii")) g_set.ascii = 1;
        else if (!strcmp(argv[i], "--no-mouse")) g_set.mouse = 0;
        else if (!strcmp(argv[i], "--color") && i + 1 < argc) {
            const char *v = argv[++i];
            g_set.color_mode = !strcmp(v, "truecolor") ? COLOR_TRUE : !strcmp(v, "256") ? COLOR_256
                             : !strcmp(v, "16") ? COLOR_16 : !strcmp(v, "none") ? COLOR_NONE : COLOR_AUTO;
        }
    }
    if (!term_is_tty()) {
        fprintf(stderr, "标准输入/输出不是终端。交互界面需要终端；也可以使用批处理命令：\n\n");
        batch_usage();
        return 1;
    }
    int r = app_main();
    data_free();
    return r;
}
