/*
 * buf_ring ztest 迁移草稿: 压力/模糊测试(固定种子确定性版)
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * 从 rb_proto/{test_stress,test_stream_stress}.c 直译:
 * - 去掉 time(NULL)/printf 失败计数, 改用 zassert;
 * - 种子固定 3 个(与原版 "seed N ok" 输出对齐), 每种子一个 ZTEST;
 * - aligned_alloc -> k_aligned_alloc(64, size)(测试线程 heap);
 * - ops 规模保持原版(100000/50000), qemu/native 可跑, 板卡视情况调小。
 */
#include <zephyr/ztest.h>
#include <zephyr/kernel.h>
#include <zephyr/sys/buf_ring.h>

static uint32_t seed = 12345;

static uint32_t rnd(void)
{
	seed = seed * 1664525u + 1013904223u;
	return seed;
}

/* ================= 块模式 stress ================= */

struct fctx {
	uint64_t wbytes;	/* 累计写入数据字节 */
	uint64_t rbytes;	/* 累计读出数据字节 */
	uint64_t size;		/* 期望逻辑 size(含对齐 pad) */
};

static uint32_t rand_len(uint32_t tail)
{
	return 4u + (rnd() % (tail - 4u + 1u));
}

static void blk_run_config(uint32_t ping, uint32_t pong, uint32_t tail,
			   uint32_t align, uint64_t ops, uint32_t wprob)
{
	uint8_t *buf = k_aligned_alloc(64, ping + pong + tail);
	struct buf_ring rb;
	struct fctx c;
	uint64_t op;
	uint8_t *d = NULL;
	uint32_t i, len;
	uint16_t hdr;

	zassert_not_null(buf);
	buf_ring_init(&rb, buf, ping, pong, tail, align);
	memset(&c, 0, sizeof(c));

	for (op = 0; op < ops; op++) {
		if (rnd() % 100u < wprob) {
			/* 写: 随机帧长, 失败即放弃(不 commit) */
			len = rand_len(tail);
			if (buf_ring_alloc(&rb, len, &d) == len) {
				hdr = (uint16_t)len;
				memcpy(d, &hdr, sizeof(hdr));
				for (i = 2; i < len; i++) {
					d[i] = (uint8_t)(c.wbytes + i);
				}
				zassert_true(d >= buf &&
					     d + len <= buf + ping + pong + tail);
				c.wbytes += len;
				c.size += buf_ring_round_up(len, align);
				buf_ring_commit(&rb, len);
			}
		} else {
			/* 读: 按帧头长度消费 */
			uint32_t avail = buf_ring_read(&rb, &d);

			if (avail >= 2u) {
				memcpy(&hdr, d, sizeof(hdr));
				len = hdr;
				zassert_true(len >= 2u);
				zassert_true(len <= avail);
				zassert_true(len <= tail);
				for (i = 2; i < len; i++) {
					zassert_equal(d[i],
						      (uint8_t)(c.rbytes + i));
				}
				c.rbytes += len;
				c.size -= buf_ring_round_up(len, align);
				buf_ring_release(&rb, len);
			}
		}
		if ((op % 1000u) == 0u) {
			zassert_equal(buf_ring_size_get(&rb), c.size,
				      "size drift op=%llu", op);
		}
	}

	/* 排空 */
	while (buf_ring_size_get(&rb) > 0u) {
		uint32_t avail = buf_ring_read(&rb, &d);

		zassert_true(avail >= 2u, "drain avail=%u", avail);
		memcpy(&hdr, d, sizeof(hdr));
		len = hdr;
		zassert_true(len >= 2u && len <= avail, "drain len=%u", len);
		for (i = 2; i < len; i++) {
			zassert_equal(d[i], (uint8_t)(c.rbytes + i));
		}
		c.rbytes += len;
		c.size -= buf_ring_round_up(len, align);
		buf_ring_release(&rb, len);
	}
	zassert_equal(buf_ring_size_get(&rb), 0u);
	zassert_equal(c.size, 0u);
	zassert_equal(buf_ring_total_written(&rb), buf_ring_total_read(&rb));
	k_free(buf);
}

/* 随机合法配置 fuzz: ping/pong 2 的幂, pong<=ping, align<tail<pong */
static void blk_run_random_cfgs(uint32_t count)
{
	uint32_t n;

	for (n = 0; n < count; n++) {
		uint32_t pong = 8u << (rnd() % 9u);   /* 8..2048 */
		uint32_t ping = pong << (rnd() % 4u);  /* pong..8x pong */
		uint32_t align, tail;

		if (rnd() % 3u == 0u) {
			align = 0u;
		} else {
			align = 2u << (rnd() % 4u);        /* 2,4,8,16,32 */
			if (align * 2u >= pong) {
				align = 2u;
			}
		}
		if (align == 0u) {
			tail = 4u + (rnd() % (pong - 4u));
		} else {
			tail = align + 1u + (rnd() % (pong - align - 1u));
			if (tail < 4u) {
				tail = 4u;
			}
		}
		blk_run_config(ping, pong, tail, align, 50000u,
			       20u + (rnd() % 3u) * 30u);
	}
}

static void blk_seed_run(uint32_t si)
{
	static const struct {
		uint32_t ping, pong, tail, align;
	} cfgs[] = {
		{ 16,   8,   6,   4 },
		{ 64,  32,  13,   0 },
		{ 256, 16,   9,   4 },
		{ 1024, 256, 173,  8 },
		{ 32,  32,   7,   2 },
		{ 64,  64,   5,   4 },
	};
	static const uint32_t wprobs[] = { 20u, 50u, 80u };
	uint32_t ci, wi;

	seed = si * 2654435761u;
	for (ci = 0; ci < ARRAY_SIZE(cfgs); ci++) {
		for (wi = 0; wi < ARRAY_SIZE(wprobs); wi++) {
			blk_run_config(cfgs[ci].ping, cfgs[ci].pong,
				       cfgs[ci].tail, cfgs[ci].align,
				       100000u, wprobs[wi]);
		}
	}
	seed = si * 40503u * 7u;
	blk_run_random_cfgs(10);
}

ZTEST(buf_ring_stress_blk, test_seed1)
{
	blk_seed_run(1);
}

ZTEST(buf_ring_stress_blk, test_seed2)
{
	blk_seed_run(2);
}

ZTEST(buf_ring_stress_blk, test_seed3)
{
	blk_seed_run(3);
}

ZTEST_SUITE(buf_ring_stress_blk, NULL, NULL, NULL, NULL, NULL);

/* ================= 字节流模式 stress ================= */

struct sctx {
	uint64_t wseq;	/* 已写字节序 */
	uint64_t rseq;	/* 已读字节序 */
	uint64_t size;	/* 期望逻辑 size */
};

static void str_run_config(uint32_t ping, uint32_t pong, uint64_t ops,
			   uint32_t wprob)
{
	uint8_t *buf = k_aligned_alloc(64, ping + pong);
	struct buf_ring rb;
	struct sctx c;
	uint64_t op;
	uint8_t *d1 = NULL, *d2 = NULL;
	uint32_t s1, s2, i, len, n;

	zassert_not_null(buf);
	buf_ring_init(&rb, buf, ping, pong, 0, 0);
	memset(&c, 0, sizeof(c));

	for (op = 0; op < ops; op++) {
		if (rnd() % 100u < wprob) {
			/* 写: 随机长度(可跨绕回分裂两段) */
			len = 1u + (rnd() % 100u);
			n = buf_ring_put_claim(&rb, len, &d1, &s1, &d2, &s2);
			if (n > 0u) {
				for (i = 0; i < s1; i++) {
					d1[i] = (uint8_t)(c.wseq + i);
				}
				if (n == 2u) {
					for (i = 0; i < s2; i++) {
						d2[i] = (uint8_t)(c.wseq + s1 + i);
					}
				}
				c.wseq += s1 + s2;
				c.size += s1 + s2;
				buf_ring_put_finish(&rb, s1 + s2);
			}
		} else {
			/* 读: 随机部分消费 */
			uint32_t avail, want;

			avail = buf_ring_read(&rb, &d1);
			if (avail > 0u) {
				want = 1u + (rnd() % avail);
				for (i = 0; i < want; i++) {
					zassert_equal(d1[i],
						      (uint8_t)(c.rseq + i));
				}
				c.rseq += want;
				c.size -= want;
				buf_ring_get_finish(&rb, want);
			}
		}
		if ((op % 1000u) == 0u) {
			zassert_equal(buf_ring_size_get(&rb), c.size,
				      "size drift op=%llu", op);
		}
	}

	/* 排空 */
	while (buf_ring_size_get(&rb) > 0u) {
		uint32_t avail = buf_ring_read(&rb, &d1);

		zassert_true(avail > 0u, "drain avail=0");
		for (i = 0; i < avail; i++) {
			zassert_equal(d1[i], (uint8_t)(c.rseq + i));
		}
		c.rseq += avail;
		c.size -= avail;
		buf_ring_get_finish(&rb, avail);
	}
	zassert_equal(buf_ring_size_get(&rb), 0u);
	zassert_equal(c.size, 0u);
	zassert_equal(buf_ring_total_written(&rb), buf_ring_total_read(&rb));
	k_free(buf);
}

static void str_run_random_cfgs(uint32_t count)
{
	uint32_t n;

	for (n = 0; n < count; n++) {
		uint32_t pong = 8u << (rnd() % 9u);   /* 8..2048 */
		uint32_t ping = pong << (rnd() % 4u);  /* pong..8x pong */

		str_run_config(ping, pong, 50000u, 20u + (rnd() % 3u) * 30u);
	}
}

static void str_seed_run(uint32_t si)
{
	static const struct {
		uint32_t ping, pong;
	} cfgs[] = {
		{ 16, 8 }, { 64, 32 }, { 256, 16 }, { 1024, 256 },
		{ 32, 32 }, { 64, 64 }, { 128, 8 }, { 16, 16 },
		{ 512, 64 }, { 4096, 512 }, { 8, 8 }, { 32, 16 },
	};
	static const uint32_t wprobs[] = { 20u, 50u, 80u };
	uint32_t ci, wi;

	seed = si * 40503u;
	for (ci = 0; ci < ARRAY_SIZE(cfgs); ci++) {
		for (wi = 0; wi < ARRAY_SIZE(wprobs); wi++) {
			str_run_config(cfgs[ci].ping, cfgs[ci].pong,
				       100000u, wprobs[wi]);
		}
	}
	seed = si * 40503u * 11u;
	str_run_random_cfgs(10);
}

ZTEST(buf_ring_stress_stream, test_seed1)
{
	str_seed_run(1);
}

ZTEST(buf_ring_stress_stream, test_seed2)
{
	str_seed_run(2);
}

ZTEST(buf_ring_stress_stream, test_seed3)
{
	str_seed_run(3);
}

ZTEST_SUITE(buf_ring_stress_stream, NULL, NULL, NULL, NULL, NULL);
