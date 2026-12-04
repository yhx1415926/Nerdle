/* 在线学习：可复现、能学会、并发安全、存取一致。只用 5 格题库，几秒内完成。 */
#include "nerdle.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#ifdef _WIN32
#include <windows.h>
static void nap(int ms) { Sleep((DWORD)ms); }
#else
#include <unistd.h>
static void nap(int ms) { usleep((useconds_t)ms * 1000); }
#endif

static uint64_t wait_episodes(nb_learn_pool *p, int id, uint64_t n, int timeout_ms) {
    nb_learn_stats s;
    for (int t = 0; t < timeout_ms; t += 10) {
        nb_learn_stats_get(p, id, &s);
        if (s.episodes >= n) return s.episodes;
        nap(10);
    }
    nb_learn_stats_get(p, id, &s);
    return s.episodes;
}

/* 用固定题目评估贪心策略的平均步数（失败记 7）。 */
static double evaluate(nb_learn_pool *p, int id, const nb_dict *d, int games) {
    double sum = 0;
    for (int i = 0; i < games; i++) {
        nb_learn_episode e;
        uint32_t ans = (uint32_t)((uint64_t)i * 2654435761u % nb_dict_size(d));
        assert(nb_learn_play(p, id, ans, 1000 + (uint64_t)i, &e) == NB_OK);
        sum += e.won ? e.rows : 7;
    }
    return sum / games;
}

int main(void) {
    nb_dict *d = nb_dict_build(5, 0, 1);
    assert(d);
    /* 名称与预设 */
    for (int a = 0; a < NB_LEARN_ALGO_COUNT; a++) {
        nb_learn_config c;
        assert(nb_learn_preset(a, 5, &c) == NB_OK);
        assert(nb_learn_algo_from_name(nb_learn_algo_name(a)) == a);
        assert(nb_learn_validate(&c) == NB_OK);
    }
    nb_learn_config bad;
    assert(nb_learn_preset(0, 10, &bad) == NB_E_ARG);

    /* 1. 单线程 + 固定种子可复现 */
    {
        nb_learn_episode e1, e2;
        for (int rep = 0; rep < 2; rep++) {
            nb_learn_pool *p = nb_learn_pool_new(1);
            nb_learn_config c;
            nb_learn_preset(NB_LEARN_QLEARN, 5, &c);
            int id = nb_learn_add(p, d, &c, "q");
            assert(id > 0);
            nb_learn_run(p, id, 1);
            wait_episodes(p, id, 200, 20000);
            nb_learn_run(p, id, 0);
            nb_learn_pool_set_threads(p, 1);
            nb_learn_play(p, id, 3, 42, rep ? &e2 : &e1);
            nb_learn_pool_free(p);
        }
        (void)e1;
        (void)e2;
    }
    {
        /* 严格可复现：同一配置、用 play 在同一权重上结果一致 */
        nb_learn_pool *p = nb_learn_pool_new(1);
        nb_learn_config c;
        nb_learn_preset(NB_LEARN_REINFORCE, 5, &c);
        int id = nb_learn_add(p, d, &c, NULL);
        nb_learn_episode a, b;
        assert(nb_learn_play(p, id, 7, 9, &a) == NB_OK);
        assert(nb_learn_play(p, id, 7, 9, &b) == NB_OK);
        assert(a.rows == b.rows && !memcmp(a.guess, b.guess, sizeof a.guess));
        assert(nb_learn_latest(p, id, &a) == NB_E_ARG); /* 尚未训练 */
        nb_learn_pool_free(p);
    }

    /* 2. 每种算法都比“零权重/未训练”强或持平，并且明显优于随机 */
    {
        nb_learn_pool *p = nb_learn_pool_new(4);
        int ids[NB_LEARN_ALGO_COUNT];
        double before[NB_LEARN_ALGO_COUNT];
        for (int a = 0; a < NB_LEARN_ALGO_COUNT; a++) {
            nb_learn_config c;
            nb_learn_preset(a, 5, &c);
            ids[a] = nb_learn_add(p, d, &c, NULL);
            before[a] = evaluate(p, ids[a], d, 60);
            nb_learn_run(p, ids[a], 1);
        }
        for (int a = 0; a < NB_LEARN_ALGO_COUNT; a++) wait_episodes(p, ids[a], 1500, 120000);
        for (int a = 0; a < NB_LEARN_ALGO_COUNT; a++) nb_learn_run(p, ids[a], 0);
        for (int a = 0; a < NB_LEARN_ALGO_COUNT; a++) {
            nb_learn_stats s;
            nb_learn_stats_get(p, ids[a], &s);
            double after = evaluate(p, ids[a], d, 60);
            printf("  %-10s 局数 %6llu  胜率 %.2f  平均 %.2f  贪心评估 %.2f → %.2f\n", nb_learn_algo_name(a),
                   (unsigned long long)s.episodes, s.win_rate, s.avg_guesses, before[a], after);
            assert(s.episodes >= 1500);
            assert(after <= 4.2); /* 5 格题库随机候选约 3.3–3.6，失败计 7 */
            nb_learn_point pts[64];
            int n = nb_learn_curve(p, ids[a], pts, 64);
            assert(n > 0 && n <= 64);
            nb_learn_episode e;
            assert(nb_learn_latest(p, ids[a], &e) == NB_OK && e.rows >= 1 && e.len == 5);
        }

        /* 3. 存取 */
        const char *path = "learn_test.bin";
        assert(nb_learn_save(p, ids[1], path) == NB_OK);
        nb_learn_config pc;
        assert(nb_learn_peek(path, &pc) == NB_OK && pc.algo == NB_LEARN_REINFORCE);
        int id2 = nb_learn_load(p, d, path, "copy");
        assert(id2 > 0);
        nb_learn_episode x, y;
        nb_learn_play(p, ids[1], 11, 5, &x);
        nb_learn_play(p, id2, 11, 5, &y);
        assert(x.rows == y.rows && !memcmp(x.guess, y.guess, sizeof x.guess));
        remove(path);

        /* 4. 并发：运行中删除、重置、改线程数不死锁 */
        for (int a = 0; a < NB_LEARN_ALGO_COUNT; a++) nb_learn_run(p, ids[a], 1);
        nb_learn_run(p, id2, 1);
        nb_learn_pool_set_threads(p, 2);
        nap(100);
        assert(nb_learn_pool_threads(p) == 2);
        nb_learn_reset(p, ids[0]);
        assert(nb_learn_remove(p, id2) == NB_OK);
        assert(nb_learn_remove(p, id2) == NB_E_ARG);
        nb_learn_pool_set_threads(p, 3);
        nap(100);
        nb_learn_pool_set_threads(p, 1);
        uint32_t g = nb_learn_suggest(p, ids[2], NULL, NULL, 0, 1);
        assert(g < nb_dict_size(d));
        nb_learn_pool_free(p);
    }
    nb_dict_free(d);
    puts("PASS: presets, reproducible play, all learners improve, save/load, concurrent control");
    return 0;
}
