/* 全量开局库的 Metal（Apple GPU）加速器：对一个答案集合，求题库中每个猜测的 E4 Σ_{非胜利桶} h·v(h)。
 *
 * 与 core/src/fast.c 的定义逐位相同（2^-23 定标整数）：
 *   - 反馈码：绿 = 逐位相等；紫 = 从左到右，该符号在答案非绿位置的剩余个数 > 0；
 *   - 交换律：与猜测同类的答案计入胜利桶；整桶同属一个等价类时按 1 步（G 换成 h·1）；
 *   - 胜利桶不计。
 *
 * 做法：
 *   - 一个 SIMD 组（32 线程）负责一个猜测；每个线程一次算 4 个答案（SWAR：32 位字里每字节一个答案）。
 *   - 猜测预先在 CPU 上编成"程序"：位置按符号分组（同符号内从左到右），每组首、尾做标记。这样紫色只需
 *     每个符号一个"剩余个数"寄存器，不必按符号动态下标（GPU 上动态下标的寄存器数组会溢出到内存）。
 *   - 计数：threadgroup 内存里的开放寻址哈希表（键 = 码+1 占高 16 位，个数占低 16 位）。表的大小有上限，
 *     以保证每个 GPU 核上能同时驻留足够多的 SIMD 组；个别猜测的不同反馈码太多、表放不下时，
 *     这个猜测的结果记为 NB_ACCEL_REDO，由 CPU 补算。
 *   - 交换律修正：集合内有同类答案的排在前面（两人组成对、≥3 人组连续），只为它们把反馈码写到暂存区；
 *     计数后再比较组内的码，整桶都是同一组成员（个数 = 组内同码个数）的按 1 步计；先查桶的个数排除不可能的。
 * 只在 macOS 上编译；其它平台没有加速器，全量开局库照常用 CPU。 */
#if defined(__APPLE__)
#import <Foundation/Foundation.h>
#import <Metal/Metal.h>

#include "accel.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static NSString *const kShader = @
"#include <metal_stdlib>\n"
"using namespace metal;\n"
"constant uint LEN [[function_constant(0)]];\n"
"struct Params { uint n, ngrp4, tsize, tmask, limit, win, nsgtotal, nguess, comm, npair, g0, g1, stride, L; };\n"
"constant uint P3[5] = {1, 3, 9, 27, 81};\n"
/* 每字节：为 0 时得 1，否则 0（精确，不受相邻字节借位影响） */
"static inline uint zbytes(uint x) { return (~(((x & 0x7F7F7F7Fu) + 0x7F7F7F7Fu) | x | 0x7F7F7F7Fu)) >> 7; }\n"
"static inline uint nzbytes(uint x) { return ((((x & 0x7F7F7F7Fu) + 0x7F7F7F7Fu) | x) & 0x80808080u) >> 7; }\n"
/* 插入一个码；表里已有 limit 个不同的码后再来新码就放弃，返回 false（只计个数，表总有空位，不会死循环） */
"static inline bool tinsert(threadgroup atomic_uint *T, threadgroup atomic_uint *cnt, uint mask, uint limit, uint code) {\n"
"  uint key = (code + 1u) << 16, h = ((code * 2654435761u) >> 16) & mask;\n"
"  for (;;) {\n"
"    uint v = atomic_load_explicit(&T[h], memory_order_relaxed);\n"
"    if ((v >> 16) == code + 1u) { atomic_fetch_add_explicit(&T[h], 1u, memory_order_relaxed); return true; }\n"
"    if (v == 0u) {\n"
"      uint e = 0u;\n"
"      if (atomic_compare_exchange_weak_explicit(&T[h], &e, key | 1u, memory_order_relaxed, memory_order_relaxed))\n"
"        return atomic_fetch_add_explicit(cnt, 1u, memory_order_relaxed) < limit;\n"
"      if ((e >> 16) == code + 1u) { atomic_fetch_add_explicit(&T[h], 1u, memory_order_relaxed); return true; }\n"
"      continue;\n"
"    }\n"
"    h = (h + 1u) & mask;\n"
"  }\n"
"}\n"
"static inline uint tcount(threadgroup atomic_uint *T, uint mask, uint code) {\n"
"  uint h = ((code * 2654435761u) >> 16) & mask;\n"
"  for (;;) {\n"
"    uint v = atomic_load_explicit(&T[h], memory_order_relaxed);\n"
"    if ((v >> 16) == code + 1u) return v & 0xFFFFu;\n"
"    if (v == 0u) return 0u;\n"
"    h = (h + 1u) & mask;\n"
"  }\n"
"}\n"
"kernel void e4sum(device const uint4 *prog [[buffer(0)]], device const uint *gcls [[buffer(1)]],\n"
"  device const uint *A [[buffer(2)]], device const uint *acls [[buffer(3)]], device const uint *gbound [[buffer(4)]],\n"
"  device const ulong *G [[buffer(5)]], device const long *F [[buffer(6)]], device long *out [[buffer(7)]],\n"
"  constant Params &P [[buffer(8)]], device ushort *scratch [[buffer(9)]],\n"
"  threadgroup atomic_uint *tbl [[threadgroup(0)]], uint sg [[simdgroup_index_in_threadgroup]],\n"
"  uint lane [[thread_index_in_simdgroup]], uint tgid [[threadgroup_position_in_grid]], uint nsg [[simdgroups_per_threadgroup]]) {\n"
/* 一个 SIMD 组同时算 S = 32/L 个猜测，每个猜测 L 个线程（小集合时 L 小，好让更多猜测同时在算、掩盖访存延迟） */
"  const uint L = P.L, S = 32u / L, sub = lane / L, sl = lane % L;\n"
"  uint gsg = tgid * nsg + sg;\n"
"  threadgroup atomic_uint *T = tbl + (sg * S + sub) * (P.tsize + 1u);\n"
"  threadgroup atomic_uint *cnt = T + P.tsize;\n"
"  device ushort *codes = scratch + ((ulong)gsg * S + sub) * P.stride;\n"
"  for (uint i = sl; i <= P.tsize; i += L) atomic_store_explicit(&T[i], 0u, memory_order_relaxed);\n"
"  simdgroup_barrier(mem_flags::mem_threadgroup);\n"
"  for (uint base = gsg * S; base < P.nguess; base += P.nsgtotal * S) {\n"
"    uint gi = base + sub;\n"
"    bool act = gi < P.nguess;\n"
"    uint4 pv = act ? prog[gi] : uint4(0u);\n"
"    uint gc = (P.comm && act) ? gcls[gi] : 0xFFFFFFFFu;\n"
"    uint pos[10], symb[10], w[10]; bool hi[10], fst[10], lst[10];\n"
"    for (uint j = 0; j < LEN; j++) {\n"
"      uint e = ((j < 4 ? pv.x : j < 8 ? pv.y : pv.z) >> (8 * (j & 3))) & 0xFFu;\n"
"      pos[j] = e >> 4; symb[j] = (e & 15u) * 0x01010101u; hi[j] = pos[j] >= 5u;\n"
"      w[j] = P3[hi[j] ? pos[j] - 5u : pos[j]];\n"
"      fst[j] = ((pv.w >> j) & 1u) != 0u; lst[j] = ((pv.w >> (10u + j)) & 1u) != 0u;\n"
"    }\n"
"    bool ok = true;\n"
"    for (uint k = sl; act && k < P.ngrp4 && ok; k += L) {\n"
"      device const uint *a = A + (ulong)k * 32u;\n"
"      uint g[10], tot[10];\n"
"      for (uint j = 0; j < LEN; j++) g[j] = zbytes(a[pos[j]] ^ symb[j]);\n"
"      for (uint j = LEN; j-- > 0;) tot[j] = (lst[j] || j == LEN - 1u) ? g[j] : tot[j + 1] + g[j];\n"
"      uint av = 0, lo = 0, hh = 0;\n"
"      for (uint j = 0; j < LEN; j++) {\n"
"        if (fst[j]) av = a[16u + (symb[j] & 15u)] - tot[j];\n"
"        uint y = nzbytes(av) & ~g[j] & 0x01010101u;\n"
"        av -= y;\n"
"        uint t = (g[j] + g[j] + y) * w[j];\n"
"        if (hi[j]) hh += t; else lo += t;\n"
"      }\n"
"      uint m = min(4u, P.n - 4u * k);\n"
"      for (uint b = 0; b < m && ok; b++) {\n"
"        uint idx = 4u * k + b;\n"
"        uint code = acls[idx] == gc ? P.win : ((lo >> (8u * b)) & 255u) + 243u * ((hh >> (8u * b)) & 255u);\n"
"        if (idx < P.g1) codes[idx] = (ushort)code;\n"
"        ok = tinsert(T, cnt, P.tmask, P.limit, code);\n"
"      }\n"
"    }\n"
"    simdgroup_barrier(mem_flags::mem_threadgroup | mem_flags::mem_device);\n"
/* 溢出：有线程的新码被拒 ⇔ 不同码的个数超过 limit */
"    bool ovf = atomic_load_explicit(cnt, memory_order_relaxed) > P.limit;\n"
"    long corr = 0;\n"
"    if (act && P.g1 && !ovf) {\n"
"      /* 两人组：第 p 组在 p 与 npair+p */\n"
"      for (uint p = sl; p < P.npair; p += L) {\n"
"        uint c1 = codes[p], c2 = codes[P.npair + p];\n"
"        if (c1 == c2 && c1 != P.win && tcount(T, P.tmask, c1) == 2u) corr += F[2];\n"
"      }\n"
"      /* ≥3 人组：每个成员一个线程。桶的个数 h 须在 [2, 组大小] 内才可能整桶同组（多数码的 h = 1 或很大，\n"
"       * 查一次表就排除）；否则才扫描组内：组内第一个出现该码的成员数 μ，μ = h 时修正。 */\n"
"      for (uint i = P.g0 + sl; i < P.g1; i += L) {\n"
"        uint c = codes[i]; if (c == P.win) continue;\n"
"        uint be = gbound[i - P.g0], a = be >> 16, e = be & 0xFFFFu;\n"
"        uint h = tcount(T, P.tmask, c);\n"
"        if (h < 2u || h > e - a) continue;\n"
"        bool first = true; for (uint j = a; j < i && first; j++) first = codes[j] != c;\n"
"        if (!first) continue;\n"
"        uint mu = 1; for (uint j = i + 1; j < e; j++) mu += codes[j] == c ? 1u : 0u;\n"
"        if (mu == h) corr += F[mu];\n"
"      }\n"
"    }\n"
"    simdgroup_barrier(mem_flags::mem_threadgroup);\n"
"    ulong s = (ulong)corr;\n"
"    for (uint i = sl; i < P.tsize; i += L) {\n"
"      uint v = atomic_load_explicit(&T[i], memory_order_relaxed);\n"
"      if (v != 0u) { if ((v >> 16) - 1u != P.win) s += G[v & 0xFFFFu]; atomic_store_explicit(&T[i], 0u, memory_order_relaxed); }\n"
"    }\n"
"    if (sl == 0) atomic_store_explicit(cnt, 0u, memory_order_relaxed);\n"
"    uint slo = (uint)s, shi = (uint)(s >> 32);\n"
"    for (ushort o = (ushort)(L / 2u); o > 0; o >>= 1) {\n"
"      uint l2 = simd_shuffle_down(slo, o), h2 = simd_shuffle_down(shi, o);\n"
"      uint nl = slo + l2; shi = shi + h2 + (nl < slo ? 1u : 0u); slo = nl;\n"
"    }\n"
"    if (sl == 0 && act) out[gi] = ovf ? (long)0x8000000000000000ul : (long)(((ulong)shi << 32) | slo);\n"
"    simdgroup_barrier(mem_flags::mem_threadgroup | mem_flags::mem_device);\n"
"  }\n"
"}\n";

#define MAX_TG_BYTES 32768u
#define NTG 640u
#define MAX_SG 8u
#define MAX_N 16383u /* 码个数存在 16 位里；再大的集合交给 CPU */

typedef struct {
    id<MTLDevice> dev;
    id<MTLCommandQueue> q;
    id<MTLComputePipelineState> ps;
    id<MTLBuffer> prog, gcls, out;
    id<MTLBuffer> ans, acls, gbound, G, F, scratch;
    size_t cap; /* 答案缓冲容量（4 的倍数） */
    size_t scratch_bytes;
    uint32_t tcap; /* 哈希表项数上限（2 的幂）；0 表示按集合大小自动选 */
    const nb_dict *d;
    uint32_t N;
    int len;
    char name[128];
} mctx;

static int cmp_u64(const void *a, const void *b) {
    uint64_t x = *(const uint64_t *)a, y = *(const uint64_t *)b;
    return x < y ? -1 : x > y;
}

static void ensure_cap(mctx *m, size_t n) {
    if (n <= m->cap) return;
    m->cap = (n + n / 2 + 64 + 3) & ~(size_t)3;
    m->ans = [m->dev newBufferWithLength:m->cap / 4 * 128 options:MTLResourceStorageModeShared];
    m->acls = [m->dev newBufferWithLength:m->cap * 4 options:MTLResourceStorageModeShared];
    m->gbound = [m->dev newBufferWithLength:m->cap * 4 options:MTLResourceStorageModeShared];
    m->G = [m->dev newBufferWithLength:(m->cap + 2) * 8 options:MTLResourceStorageModeShared];
    m->F = [m->dev newBufferWithLength:(m->cap + 2) * 8 options:MTLResourceStorageModeShared];
}

/* 答案的存放顺序：两人组（第 p 组在 p 与 npair+p）、≥3 人组（各自连续，位于 [g0, g1)）、其余。
 * gb[i − g0] = (组起点 << 16) | 组终点。 */
static void arrange(const mctx *m, const uint32_t *ids, uint32_t n, int comm, uint32_t *order, uint32_t *gb,
                    uint32_t *npair_out, uint32_t *g0_out, uint32_t *g1_out) {
    uint32_t npair = 0, k = 0;
    *npair_out = *g0_out = *g1_out = 0;
    if (!comm || n < 2) {
        for (uint32_t i = 0; i < n; i++) order[i] = i;
        return;
    }
    uint64_t *key = (uint64_t *)malloc((size_t)n * sizeof(uint64_t));
    uint32_t *second = (uint32_t *)malloc((size_t)n * sizeof(uint32_t));
    for (uint32_t i = 0; i < n; i++) key[i] = ((uint64_t)nb_dict_class(m->d, ids[i]) << 32) | i;
    qsort(key, n, sizeof(uint64_t), cmp_u64);
    uint32_t g0 = 0, g1 = 0;
    for (int pass = 0; pass < 3; pass++) {
        for (uint32_t i = 0; i < n;) {
            uint32_t j = i + 1;
            while (j < n && key[j] >> 32 == key[i] >> 32) j++;
            uint32_t sz = j - i;
            if (pass == 0 && sz == 2) {
                order[npair] = (uint32_t)key[i];
                second[npair++] = (uint32_t)key[i + 1];
            } else if (pass == 1 && sz >= 3) {
                for (uint32_t q = i; q < j; q++) {
                    gb[k + (q - i) - g0] = (k << 16) | (k + sz);
                    order[k + (q - i)] = (uint32_t)key[q];
                }
                k += sz;
            } else if (pass == 2 && sz == 1) {
                order[k++] = (uint32_t)key[i];
            }
            i = j;
        }
        if (pass == 0) {
            for (uint32_t p = 0; p < npair; p++) order[npair + p] = second[p];
            k = g0 = 2 * npair;
        }
        if (pass == 1) g1 = k;
    }
    free(second);
    free(key);
    *npair_out = npair;
    *g0_out = g0;
    *g1_out = g1;
}

static int metal_sums(void *ctx, const uint32_t *ids, uint32_t n, const int64_t *Gt, int comm, int64_t *out) {
    @autoreleasepool {
        mctx *m = (mctx *)ctx;
        if (n == 0 || n > MAX_N) return -1;
        /* 表项数：容得下 n 个不同的码（limit = tsize − 33 ≥ n，装载率 ≤ 2/3），但不超过上限 tcap */
        /* 上限：小表让每个 GPU 核驻留更多 SIMD 组。实测（M5，10 格）n ≤ 1500 时 512 项几乎不溢出，更大的集合用 1024 */
        uint32_t tcap = m->tcap ? m->tcap : n <= 1500 ? 512 : 1024;
        uint32_t tsize = 64;
        while ((tsize < n + n / 2 || tsize - 33 < n) && tsize < tcap) tsize *= 2;
        ensure_cap(m, n);
        uint32_t *order = (uint32_t *)malloc((size_t)n * sizeof(uint32_t));
        uint32_t npair, g0, g1;
        arrange(m, ids, n, comm, order, (uint32_t *)m->gbound.contents, &npair, &g0, &g1);
        /* 4 个答案一块：A[0..15] 各位置的符号、A[16..31] 各符号的个数，每字节一个答案；空位填不存在的符号 */
        uint32_t ng4 = (n + 3) / 4;
        uint8_t *ap = (uint8_t *)m->ans.contents;
        uint32_t *lp = (uint32_t *)m->acls.contents;
        for (uint32_t k = 0; k < ng4; k++) {
            uint8_t *blk = ap + 128 * (size_t)k;
            memset(blk, 0xEE, 64);
            memset(blk + 64, 0, 64);
            for (int b = 0; b < 4; b++) {
                uint32_t i = 4 * k + (uint32_t)b;
                if (i >= n) {
                    lp[i] = 0xFFFFFFFFu;
                    continue;
                }
                uint32_t id = ids[order[i]];
                const uint8_t *a = nb_dict_syms(m->d, id);
                for (int p = 0; p < m->len; p++) {
                    blk[4 * p + b] = a[p];
                    blk[64 + 4 * a[p] + b]++;
                }
                lp[i] = nb_dict_class(m->d, id);
            }
        }
        int64_t *Gp = (int64_t *)m->G.contents, *Fp = (int64_t *)m->F.contents;
        for (uint32_t h = 0; h <= n + 1; h++) {
            Gp[h] = Gt[h];
            Fp[h] = (int64_t)h * NB_EXHAUSTIVE_ONE - Gt[h];
        }
        free(order);
        /* 每个猜测的线程数 L：大约两轮算完全部答案（每线程每轮 4 个），4 ≤ L ≤ 32 */
        uint32_t L = 4;
        while (L < 32 && L * 8 < n) L *= 2;
        uint32_t S = 32 / L;
        /* 暂存区：每个（SIMD 组, 子组）存有同类答案的 g1 个码 */
        uint32_t stride = g1 ? g1 : 1;
        size_t need = (size_t)NTG * MAX_SG * S * stride * 2;
        if (need > m->scratch_bytes) {
            m->scratch_bytes = need + need / 2;
            m->scratch = [m->dev newBufferWithLength:m->scratch_bytes options:MTLResourceStorageModePrivate];
        }
        uint32_t per = S * (tsize + 1);
        uint32_t sgPerTg = MAX_TG_BYTES / (per * 4);
        if (sgPerTg > MAX_SG) sgPerTg = MAX_SG;
        if (sgPerTg < 1) sgPerTg = 1;
        struct {
            uint32_t n, ngrp4, tsize, tmask, limit, win, nsgtotal, nguess, comm, npair, g0, g1, stride, L;
        } P = {n,     ng4,           tsize, tsize - 1, tsize - 33, (uint32_t)nb_fb_win(m->len), NTG * sgPerTg,
               m->N,  (uint32_t)comm, npair, g0,       g1,         stride,                       L};
        id<MTLCommandBuffer> cb = [m->q commandBuffer];
        id<MTLComputeCommandEncoder> enc = [cb computeCommandEncoder];
        [enc setComputePipelineState:m->ps];
        [enc setBuffer:m->prog offset:0 atIndex:0];
        [enc setBuffer:m->gcls offset:0 atIndex:1];
        [enc setBuffer:m->ans offset:0 atIndex:2];
        [enc setBuffer:m->acls offset:0 atIndex:3];
        [enc setBuffer:m->gbound offset:0 atIndex:4];
        [enc setBuffer:m->G offset:0 atIndex:5];
        [enc setBuffer:m->F offset:0 atIndex:6];
        [enc setBuffer:m->out offset:0 atIndex:7];
        [enc setBytes:&P length:sizeof P atIndex:8];
        [enc setBuffer:m->scratch offset:0 atIndex:9];
        [enc setThreadgroupMemoryLength:(per * 4 * sgPerTg + 15) & ~15u atIndex:0];
        [enc dispatchThreadgroups:MTLSizeMake(NTG, 1, 1) threadsPerThreadgroup:MTLSizeMake(32 * sgPerTg, 1, 1)];
        [enc endEncoding];
        [cb commit];
        [cb waitUntilCompleted];
        if (cb.status != MTLCommandBufferStatusCompleted) return -1;
        memcpy(out, m->out.contents, (size_t)m->N * sizeof(int64_t));
        return 0;
    }
}

static void metal_free(void *ctx) {
    mctx *m = (mctx *)ctx;
    if (!m) return;
    @autoreleasepool {
        m->dev = nil;
        m->q = nil;
        m->ps = nil;
        m->prog = m->gcls = m->out = m->ans = m->acls = m->gbound = m->G = m->F = m->scratch = nil;
    }
    free(m);
}

nb_accel *accel_metal_new(const nb_dict *d, char *err, size_t errlen) {
    @autoreleasepool {
        int len = nb_dict_len(d);
        if (len > 10) {
            snprintf(err, errlen, "GPU 内核只支持不超过 10 格");
            return NULL;
        }
        id<MTLDevice> dev = MTLCreateSystemDefaultDevice();
        if (!dev) {
            snprintf(err, errlen, "没有可用的 Metal 设备");
            return NULL;
        }
        NSError *e = nil;
        id<MTLLibrary> lib = [dev newLibraryWithSource:kShader options:nil error:&e];
        MTLFunctionConstantValues *cv = [MTLFunctionConstantValues new];
        uint32_t ulen = (uint32_t)len;
        [cv setConstantValue:&ulen type:MTLDataTypeUInt atIndex:0];
        id<MTLFunction> fn = lib ? [lib newFunctionWithName:@"e4sum" constantValues:cv error:&e] : nil;
        id<MTLComputePipelineState> ps = fn ? [dev newComputePipelineStateWithFunction:fn error:&e] : nil;
        if (!ps) {
            snprintf(err, errlen, "Metal 着色器编译失败：%s", e ? e.localizedDescription.UTF8String : "?");
            return NULL;
        }
        mctx *m = (mctx *)calloc(1, sizeof(mctx));
        m->dev = dev;
        m->ps = ps;
        m->q = [dev newCommandQueue];
        m->d = d;
        m->N = nb_dict_size(d);
        m->len = len;
        m->tcap = 0;
        const char *tc = getenv("NERDLE_GPU_TCAP"); /* 调试：哈希表项数上限 */
        if (tc && atoi(tc) >= 64) {
            m->tcap = 64;
            while (m->tcap * 2 <= (uint32_t)atoi(tc) && m->tcap < 8192) m->tcap *= 2;
        }
        snprintf(m->name, sizeof m->name, "%s", dev.name.UTF8String);
        /* 猜测"程序"：按符号分组的位置，每项一字节 (pos<<4)|sym；w = 组首标记 | 组尾标记<<10 */
        m->prog = [dev newBufferWithLength:(size_t)m->N * 16 options:MTLResourceStorageModeShared];
        m->gcls = [dev newBufferWithLength:(size_t)m->N * 4 options:MTLResourceStorageModeShared];
        m->out = [dev newBufferWithLength:(size_t)m->N * 8 options:MTLResourceStorageModeShared];
        uint32_t *pp = (uint32_t *)m->prog.contents, *gc = (uint32_t *)m->gcls.contents;
        for (uint32_t i = 0; i < m->N; i++) {
            const uint8_t *g = nb_dict_syms(d, i);
            uint8_t ent[12] = {0};
            uint32_t f = 0, l = 0, k = 0;
            for (int s = 0; s < 16; s++) {
                int last = -1;
                for (int p = 0; p < len; p++)
                    if (g[p] == s) {
                        if (last < 0) f |= 1u << k;
                        last = (int)k;
                        ent[k++] = (uint8_t)(p << 4 | s);
                    }
                if (last >= 0) l |= 1u << last;
            }
            memcpy(pp + 4 * (size_t)i, ent, 12);
            pp[4 * (size_t)i + 3] = f | l << 10;
            gc[i] = nb_dict_class(d, i);
        }
        nb_accel *a = (nb_accel *)calloc(1, sizeof(nb_accel));
        a->ctx = m;
        a->min_n = 3; /* 小集合一个 SIMD 组同时算多个猜测，n = 8 也比 CPU 单线程快十几倍 */
        const char *mn = getenv("NERDLE_GPU_MIN_N"); /* 测试用：让 GPU 也算小桶 */
        if (mn && atoi(mn) >= 3) a->min_n = (uint32_t)atoi(mn);
        a->max_n = MAX_N;
        a->sums = metal_sums;
        a->free = metal_free;
        a->name = m->name;
        return a;
    }
}
#endif
