/* Small, targeted cancellation check. Does not enumerate 8/10-cell dictionaries. */
#include "nerdle.h"
#include <assert.h>
#include <stdio.h>
static int immediately(void *ctx) { (void)ctx;return 1; }
static int after_one(void *ctx) { int *calls=ctx;return ++*calls>=3; }
int main(void) {
    nb_dict *d=nb_dict_build(5,0,1);assert(d);
    uint32_t answers[20];for(int i=0;i<20;i++)answers[i]=(uint32_t)i%nb_dict_size(d);
    nb_solver_opts o;nb_solver_opts_default(&o,5);o.threads=1;
    nb_bench_result r;
    assert(nb_bench_interruptible(d,NB_STRAT_RANDOM,&o,answers,20,&r,NULL,NULL,NULL,immediately)==NB_E_CANCELLED);
    int calls=0;assert(nb_bench_interruptible(d,NB_STRAT_RANDOM,&o,answers,20,&r,NULL,NULL,&calls,after_one)==NB_E_CANCELLED);
    assert(calls==3);
    assert(nb_bench(d,NB_STRAT_RANDOM,&o,answers,2,&r,NULL,NULL,NULL)==NB_OK&&r.games==2);
    nb_dict_free(d);puts("PASS: immediate cancellation, in-run cancellation, legacy two-game call");
}
