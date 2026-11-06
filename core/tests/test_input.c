/* Boundary-only checks: no dictionary enumeration or benchmark work. */
#include "nerdle.h"
#include <assert.h>
#include <limits.h>
#include <stdio.h>

int main(void) {
    nb_fb feedback = 42;
    assert(nb_fb_parse("ggggggggggg", 11, &feedback) == NB_E_LENGTH);
    assert(nb_fb_parse("ggggg", INT_MAX, &feedback) == NB_E_LENGTH);
    assert(nb_fb_parse("", -1, &feedback) == NB_E_LENGTH);
    assert(nb_fb_parse("", 0, &feedback) == NB_E_LENGTH);
    assert(nb_fb_parse(NULL, 5, &feedback) == NB_E_ARG);
    assert(nb_fb_parse("ggggg", 5, NULL) == NB_E_ARG);
    assert(nb_fb_parse("gggg", 5, &feedback) == NB_E_LENGTH);
    assert(nb_fb_parse("gggggg", 5, &feedback) == NB_E_LENGTH);
    assert(nb_fb_parse("gggg?", 5, &feedback) == NB_E_CHAR);
    assert(feedback == 42);
    assert(nb_fb_parse("G P b 2 .", 5, &feedback) == NB_OK);
    assert(feedback == 59);
    assert(nb_fb_parse("gggggggggg", 10, &feedback) == NB_OK);
    assert(feedback == nb_fb_win(10));
    puts("PASS: feedback length bounds, null arguments, transactional parse, valid aliases");
    return 0;
}
