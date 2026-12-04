/* 简单的 parallel-for：动态分块，POSIX 用 pthread，Windows 用 Win32 线程。 */
#include "nb_internal.h"

#ifdef _WIN32
#include <windows.h>
#else
#include <pthread.h>
#include <unistd.h>
#if defined(__linux__)
#include <sched.h>
#endif
#endif

typedef struct {
    nb_range_fn fn;
    void *ctx;
    uint32_t n, chunk;
#ifdef _WIN32
    volatile LONG next;
#else
    uint32_t next;
#endif
} job_t;

typedef struct {
    job_t *job;
    int tid;
} worker_t;

static uint32_t fetch_add(job_t *j, uint32_t v) {
#ifdef _WIN32
    return (uint32_t)InterlockedExchangeAdd(&j->next, (LONG)v);
#else
    return __atomic_fetch_add(&j->next, v, __ATOMIC_RELAXED);
#endif
}

static void run_worker(worker_t *w) {
    job_t *j = w->job;
    for (;;) {
        uint32_t b = fetch_add(j, j->chunk);
        if (b >= j->n) break;
        uint32_t e = b + j->chunk < j->n ? b + j->chunk : j->n;
        j->fn(j->ctx, b, e, w->tid);
    }
}

#ifdef _WIN32
static DWORD WINAPI thread_main(LPVOID p) {
    run_worker((worker_t *)p);
    return 0;
}
#else
static void *thread_main(void *p) {
    run_worker((worker_t *)p);
    return NULL;
}
#endif

uint32_t nb_atomic_add(volatile uint32_t *p, uint32_t v) {
#ifdef _WIN32
    return (uint32_t)InterlockedExchangeAdd((volatile LONG *)p, (LONG)v) + v;
#else
    return __atomic_add_fetch(p, v, __ATOMIC_RELAXED);
#endif
}

void nb_atomic_store_rel(volatile uint32_t *p, uint32_t v) {
#ifdef _WIN32
    InterlockedExchange((volatile LONG *)p, (LONG)v);
#else
    __atomic_store_n(p, v, __ATOMIC_RELEASE);
#endif
}

uint32_t nb_atomic_load_acq(volatile uint32_t *p) {
#ifdef _WIN32
    return (uint32_t)InterlockedCompareExchange((volatile LONG *)p, 0, 0);
#else
    return __atomic_load_n(p, __ATOMIC_ACQUIRE);
#endif
}

int nb_default_threads(void) {
    int n;
#ifdef _WIN32
    SYSTEM_INFO si;
    GetSystemInfo(&si);
    n = (int)si.dwNumberOfProcessors;
#else
    long v = sysconf(_SC_NPROCESSORS_ONLN);
    n = v > 0 ? (int)v : 1;
#if defined(__linux__) && defined(CPU_COUNT)
    /* Slurm、taskset、容器只分给本进程部分 CPU：按亲和掩码计数，而不是整机 CPU 数 */
    cpu_set_t set;
    if (sched_getaffinity(0, sizeof set, &set) == 0 && CPU_COUNT(&set) > 0) n = CPU_COUNT(&set);
#endif
#endif
    if (n < 1) n = 1;
    if (n > NB_MAX_THREADS) n = NB_MAX_THREADS;
    return n;
}

int nb_resolve_threads(int threads) {
    if (threads <= 0) return nb_default_threads();
    return threads > NB_MAX_THREADS ? NB_MAX_THREADS : threads;
}

void nb_parallel_for(int threads, uint32_t n, uint32_t chunk, nb_range_fn fn, void *ctx) {
    if (n == 0) return;
    if (chunk == 0) chunk = 1;
    int t = nb_resolve_threads(threads);
    uint32_t blocks = (n + chunk - 1) / chunk;
    if ((uint32_t)t > blocks) t = (int)blocks;
    if (t <= 1) {
        fn(ctx, 0, n, 0);
        return;
    }
    job_t job;
    job.fn = fn;
    job.ctx = ctx;
    job.n = n;
    job.chunk = chunk;
    job.next = 0;
    worker_t *w = (worker_t *)nb_xmalloc((size_t)t * sizeof(worker_t));
#ifdef _WIN32
    HANDLE *h = (HANDLE *)nb_xmalloc((size_t)t * sizeof(HANDLE));
#else
    pthread_t *h = (pthread_t *)nb_xmalloc((size_t)t * sizeof(pthread_t));
#endif
    int started = 0;
    for (int i = 1; i < t; i++) {
        w[i].job = &job;
        w[i].tid = i;
#ifdef _WIN32
        h[i] = CreateThread(NULL, 0, thread_main, &w[i], 0, NULL);
        if (!h[i]) break;
#else
        if (pthread_create(&h[i], NULL, thread_main, &w[i]) != 0) break;
#endif
        started = i;
    }
    w[0].job = &job;
    w[0].tid = 0;
    run_worker(&w[0]);
    for (int i = 1; i <= started; i++) {
#ifdef _WIN32
        WaitForSingleObject(h[i], INFINITE);
        CloseHandle(h[i]);
#else
        pthread_join(h[i], NULL);
#endif
    }
    free(h);
    free(w);
}
