/* 全量开局库的计算加速器（见 nerdle.h 的 nb_accel）。目前只有 macOS 的 Metal 实现。 */
#ifndef NERDLE_ACCEL_H
#define NERDLE_ACCEL_H

#include "nerdle.h"

#include <stddef.h>
#include <stdlib.h>

#if defined(NB_HAVE_METAL)
/* 失败返回 NULL，原因写入 err */
nb_accel *accel_metal_new(const nb_dict *d, char *err, size_t errlen);
#endif

static inline void accel_free(nb_accel *a) {
    if (!a) return;
    if (a->free) a->free(a->ctx);
    free(a);
}

#endif
