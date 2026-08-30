/*
 * buf_ring ztest 迁移草稿: 单元(白盒) + 集成(块/字节流) + 宏声明
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * 从 rb_proto/{test_unit,test_int,test_stream,test_macro}.c 直译;
 * CHECK -> zassert_true, 值比较 -> zassert_equal; 多 suite 注册,
 * twister 跑全部。头文件在 zephyr 树内为 <zephyr/sys/buf_ring.h>,
 * 草稿阶段用相对 include 验证等价性。
 *
 * 待办: stress 两套(test_stress/test_stream_stress)固定种子版,
 * 见 stress.c。
 */
#include <zephyr/ztest.h>
#include <zephyr/sys/buf_ring.h>

static void set_cursor(struct buf_ring_cursor *c, uint32_t pp,
		       uint32_t o0, uint32_t o1)
{
	c->pp = pp;
	c->off[BUF_RING_PING] = o0;
	c->off[BUF_RING_PONG] = o1;
}

/* ================= 单元测试(buf_ring_unit) ================= */

ZTEST(buf_ring_unit, test_commit_inblock)
{
	struct buf_ring rb;
	uint8_t __aligned(8) buf[16 + 8 + 6];

	buf_ring_init(&rb, buf, 16, 8, 6, 4);
	set_cursor(&rb.in, 0, 4, 0);
	buf_ring_commit(&rb, 4);
	zassert_equal(rb.in.off[BUF_RING_PING], 8u);
	zassert_equal(rb.in.pp, 0u);
}

ZTEST(buf_ring_unit, test_commit_cross_zero)
{
	struct buf_ring rb;
	uint8_t __aligned(8) buf[16 + 8 + 6];

	/* 恰好填满: off 12 + 4 == 16 -> 越界含等于, 溢出 0, 切块 */
	buf_ring_init(&rb, buf, 16, 8, 6, 4);
	set_cursor(&rb.in, 0, 12, 0);
	buf_ring_commit(&rb, 4);
	zassert_equal(rb.in.pp, 1u);
	zassert_equal(rb.in.off[BUF_RING_PING], 0u);
	zassert_equal(rb.in.off[BUF_RING_PONG], 0u);
}

ZTEST(buf_ring_unit, test_commit_cross_overflow)
{
	struct buf_ring rb;
	uint8_t __aligned(8) buf[16 + 8 + 6];

	/* 跨 ping 尾: off 13 + 4 = 17, 溢出 1 进 pong 头 */
	buf_ring_init(&rb, buf, 16, 8, 6, 4);
	set_cursor(&rb.in, 0, 13, 0);
	buf_ring_commit(&rb, 4);
	zassert_equal(rb.in.pp, 1u);
	zassert_equal(rb.in.off[BUF_RING_PING], 0u);
	zassert_equal(rb.in.off[BUF_RING_PONG], 1u);
}

ZTEST(buf_ring_unit, test_commit_tail_overflow)
{
	struct buf_ring rb;
	uint8_t __aligned(8) buf[16 + 8 + 6];

	/* pong 尾笔: off 5 + 4 = 9 >= 8, 溢出 1 进 ping(mirror) */
	buf_ring_init(&rb, buf, 16, 8, 6, 4);
	set_cursor(&rb.in, 1, 0, 5);
	buf_ring_commit(&rb, 4);
	zassert_equal(rb.in.pp, 2u);
	zassert_equal(rb.in.off[BUF_RING_PONG], 0u);
	zassert_equal(rb.in.off[BUF_RING_PING], 1u);
}

ZTEST(buf_ring_unit, test_commit_align_pad)
{
	struct buf_ring rb;
	uint8_t __aligned(8) buf[16 + 8 + 6];

	/* 对齐 pad 计入: len 5 -> round_up(5,4) = 8 */
	buf_ring_init(&rb, buf, 16, 8, 6, 4);
	set_cursor(&rb.in, 0, 4, 0);
	buf_ring_commit(&rb, 5);
	zassert_equal(rb.in.off[BUF_RING_PING], 12u);
}

ZTEST(buf_ring_unit, test_release_symmetry)
{
	struct buf_ring rb;
	uint8_t __aligned(8) buf[16 + 8 + 6];

	buf_ring_init(&rb, buf, 16, 8, 6, 4);
	set_cursor(&rb.in, 1, 0, 5);
	set_cursor(&rb.out, 1, 0, 5);
	buf_ring_release(&rb, 4);
	zassert_equal(rb.out.pp, 2u);
	zassert_equal(rb.out.off[BUF_RING_PONG], 0u);
	zassert_equal(rb.out.off[BUF_RING_PING], 1u);
}

ZTEST(buf_ring_unit, test_alloc_same_block)
{
	struct buf_ring rb;
	uint8_t __aligned(8) buf[16 + 8 + 6];
	uint8_t *d;

	buf_ring_init(&rb, buf, 16, 8, 6, 4);
	set_cursor(&rb.in, 0, 4, 0);
	set_cursor(&rb.out, 0, 0, 0);
	zassert_equal(buf_ring_alloc(&rb, 4, &d), 4u);
	zassert_equal_ptr(d, &buf[4]);
}

ZTEST(buf_ring_unit, test_alloc_diff1_in_pong)
{
	struct buf_ring rb;
	uint8_t __aligned(8) buf[16 + 8 + 6];
	uint8_t *d;

	/* 差 1 写端在 pong(读端在 ping): 剩余 + 尾恒够 */
	buf_ring_init(&rb, buf, 16, 8, 6, 4);
	set_cursor(&rb.in, 1, 0, 4);
	set_cursor(&rb.out, 0, 0, 0);
	zassert_equal(buf_ring_alloc(&rb, 6, &d), 6u);
	zassert_equal_ptr(d, &buf[20]);
}

ZTEST(buf_ring_unit, test_alloc_diff1_in_ping)
{
	struct buf_ring rb;
	uint8_t __aligned(8) buf[16 + 8 + 6];
	uint8_t *d;

	/* 差 1 写端在 ping(pp=2, 读端 pp=1 在 pong): 越 ping 尾的部分
	 * <= 读端已消费的 pong 头 */
	buf_ring_init(&rb, buf, 16, 8, 6, 4);
	set_cursor(&rb.in, 2, 14, 0);
	set_cursor(&rb.out, 1, 0, 1);
	zassert_equal(buf_ring_alloc(&rb, 4, &d), 0u); /* over 2 > 1 -> 拒绝 */
	set_cursor(&rb.in, 2, 13, 0);
	zassert_equal(buf_ring_alloc(&rb, 4, &d), 4u);
	zassert_equal_ptr(d, &buf[13]);
}

ZTEST(buf_ring_unit, test_alloc_diff2)
{
	struct buf_ring rb;
	uint8_t __aligned(8) buf[16 + 8 + 6];
	uint8_t *d;

	/* 差 2: 写端落后整环, 上界 = 读端同块位置 */
	buf_ring_init(&rb, buf, 16, 8, 6, 4);
	set_cursor(&rb.in, 2, 4, 0);
	set_cursor(&rb.out, 0, 10, 0);
	zassert_equal(buf_ring_alloc(&rb, 4, &d), 4u);
	set_cursor(&rb.out, 0, 6, 0);
	zassert_equal(buf_ring_alloc(&rb, 4, &d), 0u);
}

ZTEST(buf_ring_unit, test_alloc_no_space)
{
	struct buf_ring rb;
	uint8_t __aligned(8) buf[16 + 8 + 6];
	uint8_t *d;

	/* 容量 16+8+6=30 满: in pos 30 = 24 + off[PING]=6 */
	buf_ring_init(&rb, buf, 16, 8, 6, 4);
	set_cursor(&rb.in, 2, 6, 0);
	set_cursor(&rb.out, 0, 0, 0);
	zassert_equal(buf_ring_size_get(&rb), 30u);
	zassert_equal(buf_ring_alloc(&rb, 4, &d), 0u);
}

ZTEST(buf_ring_unit, test_alloc_too_long)
{
	struct buf_ring rb;
	uint8_t __aligned(8) buf[16 + 8 + 6];
	uint8_t *d;

	buf_ring_init(&rb, buf, 16, 8, 6, 4);
	zassert_equal(buf_ring_alloc(&rb, 7, &d), 0u); /* len > tail */
}

ZTEST(buf_ring_unit, test_read_same_block)
{
	struct buf_ring rb;
	uint8_t __aligned(8) buf[16 + 8 + 6];
	uint8_t *d;

	buf_ring_init(&rb, buf, 16, 8, 6, 4);
	set_cursor(&rb.in, 0, 10, 0);
	set_cursor(&rb.out, 0, 4, 0);
	zassert_equal(buf_ring_read(&rb, &d), 6u);
	zassert_equal_ptr(d, &buf[4]);
}

ZTEST(buf_ring_unit, test_read_diff1_ping)
{
	struct buf_ring rb;
	uint8_t __aligned(8) buf[16 + 8 + 6];
	uint8_t *d;

	/* 差 1 读端在 ping: 跨段物理连续到写端 pong 位置 */
	buf_ring_init(&rb, buf, 16, 8, 6, 4);
	set_cursor(&rb.in, 1, 0, 5);
	set_cursor(&rb.out, 0, 12, 0);
	zassert_equal(buf_ring_read(&rb, &d), 9u);
	zassert_equal_ptr(d, &buf[12]);
}

ZTEST(buf_ring_unit, test_read_diff1_pong)
{
	struct buf_ring rb;
	uint8_t __aligned(8) buf[16 + 8 + 6];
	uint8_t *d;

	/* 差 1 读端在 pong: 上界 2^m+T-off = 8+6-5 = 9(含尾区上界) */
	buf_ring_init(&rb, buf, 16, 8, 6, 4);
	set_cursor(&rb.in, 2, 2, 0);
	set_cursor(&rb.out, 1, 0, 5);
	zassert_equal(buf_ring_read(&rb, &d), 9u);
	zassert_equal_ptr(d, &buf[21]);
}

ZTEST(buf_ring_unit, test_read_diff2_ping)
{
	struct buf_ring rb;
	uint8_t __aligned(8) buf[16 + 8 + 6];
	uint8_t *d;

	/* 差 2 读端在 ping: 上界 16+8+6-12 = 18 */
	buf_ring_init(&rb, buf, 16, 8, 6, 4);
	set_cursor(&rb.in, 2, 2, 0);
	set_cursor(&rb.out, 0, 12, 0);
	zassert_equal(buf_ring_read(&rb, &d), 18u);
	zassert_equal_ptr(d, &buf[12]);
}

ZTEST(buf_ring_unit, test_read_diff2_pong)
{
	struct buf_ring rb;
	uint8_t __aligned(8) buf[16 + 8 + 6];
	uint8_t *d;

	buf_ring_init(&rb, buf, 16, 8, 6, 4);
	set_cursor(&rb.in, 3, 0, 4);
	set_cursor(&rb.out, 1, 0, 5);
	zassert_equal(buf_ring_read(&rb, &d), 9u);
	zassert_equal_ptr(d, &buf[21]);
}

ZTEST(buf_ring_unit, test_stats)
{
	struct buf_ring rb;
	uint8_t __aligned(8) buf[16 + 8 + 6];

	buf_ring_init(&rb, buf, 16, 8, 6, 4);
	set_cursor(&rb.in, 2, 1, 0);    /* 一轮 24 + 尾笔 1 = 25 */
	set_cursor(&rb.out, 1, 0, 5);   /* 半轮 16 + 5 = 21 */
	zassert_equal(buf_ring_total_written(&rb), 25u);
	zassert_equal(buf_ring_total_read(&rb), 21u);
	zassert_equal(buf_ring_size_get(&rb), 4u);
	zassert_equal(buf_ring_capacity_get(&rb), 30u);
	zassert_equal(buf_ring_space_get(&rb), 26u);
}

ZTEST_SUITE(buf_ring_unit, NULL, NULL, NULL, NULL, NULL);

/* ================= 集成: 块模式帧序列(buf_ring_int) ================= */

static void fill_frame(uint8_t *d, uint32_t len, uint32_t *seq)
{
	uint32_t i;

	d[0] = (uint8_t)len;
	for (i = 1; i < len; i++) {
		d[i] = (uint8_t)(*seq + i);
	}
	*seq += len;
}

static int write_frame(struct buf_ring *rb, uint32_t len, uint32_t *seq)
{
	uint8_t *d = NULL;

	if (buf_ring_alloc(rb, len, &d) < len) {
		return -1;
	}
	fill_frame(d, len, seq);
	buf_ring_commit(rb, len);
	return 0;
}

static int read_frame(struct buf_ring *rb, uint32_t *seq)
{
	uint8_t *d;
	uint32_t avail, len, i;

	avail = buf_ring_read(rb, &d);
	if (avail == 0u) {
		return -1;
	}
	len = d[0];
	zassert_true(len <= avail);
	for (i = 1; i < len; i++) {
		zassert_equal(d[i], (uint8_t)(*seq + i));
	}
	*seq += len;
	buf_ring_release(rb, len);
	return 0;
}

ZTEST(buf_ring_int, test_basic)
{
	uint8_t __aligned(8) buf[16 + 8 + 6];
	struct buf_ring rb;
	uint32_t wseq = 100, rseq = 100;

	buf_ring_init(&rb, buf, 16, 8, 6, 4);
	zassert_equal(buf_ring_capacity_get(&rb), 30u);

	zassert_equal(write_frame(&rb, 4, &wseq), 0);
	zassert_equal(buf_ring_size_get(&rb), 4u);
	zassert_equal(read_frame(&rb, &rseq), 0);
	zassert_equal(buf_ring_size_get(&rb), 0u);

	/* 再写 3 帧填满 ping(已占 4, 4+12=16): 第 3 帧越界(含等于)切块 */
	zassert_equal(write_frame(&rb, 4, &wseq), 0);
	zassert_equal(write_frame(&rb, 4, &wseq), 0);
	zassert_equal(write_frame(&rb, 4, &wseq), 0);
	zassert_equal(rb.in.pp, 1u);
	zassert_equal(rb.in.off[BUF_RING_PONG], 0u);

	/* 第 4 帧落在 pong: off 0 -> 4 */
	zassert_equal(write_frame(&rb, 4, &wseq), 0);
	zassert_equal(rb.in.off[BUF_RING_PONG], 4u);

	zassert_equal(read_frame(&rb, &rseq), 0);
	zassert_equal(read_frame(&rb, &rseq), 0);
	zassert_equal(read_frame(&rb, &rseq), 0);
	zassert_equal(read_frame(&rb, &rseq), 0);
	zassert_equal(buf_ring_size_get(&rb), 0u);
}

ZTEST(buf_ring_int, test_cross)
{
	uint8_t __aligned(8) buf[16 + 8 + 6];
	struct buf_ring rb;
	uint32_t wseq = 0, rseq = 0;
	uint8_t *d;

	buf_ring_init(&rb, buf, 16, 8, 6, 4);

	/* 帧 1-3: 3x4=12; 帧 4(4): off 12+4=16 越界含等于, 溢出 0 */
	zassert_equal(write_frame(&rb, 4, &wseq), 0);
	zassert_equal(write_frame(&rb, 4, &wseq), 0);
	zassert_equal(write_frame(&rb, 4, &wseq), 0);
	zassert_equal(write_frame(&rb, 4, &wseq), 0);
	zassert_equal(rb.in.pp, 1u);

	/* 帧 5(4) 在 pong: 地址 = mem[PONG]+0 */
	zassert_equal(buf_ring_alloc(&rb, 4, &d), 4u);
	zassert_equal_ptr(d, &buf[16]);
	fill_frame(d, 4, &wseq);
	buf_ring_commit(&rb, 4);

	/* 帧 6(4): pong off 4+4=8 越界含等于, 切回 ping, 溢出 0 */
	zassert_equal(buf_ring_alloc(&rb, 4, &d), 4u);
	zassert_equal_ptr(d, &buf[20]);
	fill_frame(d, 4, &wseq);
	buf_ring_commit(&rb, 4);
	zassert_equal(rb.in.pp, 2u);

	while (read_frame(&rb, &rseq) == 0) {
	}
	zassert_equal(buf_ring_size_get(&rb), 0u);
	zassert_equal(buf_ring_total_written(&rb), 24u);
}

ZTEST(buf_ring_int, test_tail_wrap)
{
	uint8_t __aligned(8) buf[16 + 8 + 6];
	struct buf_ring rb;
	uint32_t wseq = 0, rseq = 0;
	uint8_t *d;

	buf_ring_init(&rb, buf, 16, 8, 6, 4);

	/* ping 4 帧 + pong 1 帧(off 0..4); 尾笔: pong off 4, 帧长 5,
	 * len_a=8, 4+8=12 >= 8 -> 溢出 4(mirror) */
	zassert_equal(write_frame(&rb, 4, &wseq), 0);
	zassert_equal(write_frame(&rb, 4, &wseq), 0);
	zassert_equal(write_frame(&rb, 4, &wseq), 0);
	zassert_equal(write_frame(&rb, 4, &wseq), 0);
	zassert_equal(write_frame(&rb, 4, &wseq), 0);
	zassert_equal(buf_ring_alloc(&rb, 5, &d), 5u);
	zassert_equal_ptr(d, &buf[20]);
	d[0] = 5;
	for (uint32_t i = 1; i < 5; i++) {
		d[i] = (uint8_t)(wseq + i);
	}
	wseq += 5;
	buf_ring_commit(&rb, 5);
	zassert_equal(rb.in.pp, 2u);
	zassert_equal(rb.in.off[BUF_RING_PING], 4u); /* mirror skip */
	zassert_equal(rb.in.off[BUF_RING_PONG], 0u);

	/* 读端对称推进 */
	zassert_equal(read_frame(&rb, &rseq), 0);
	zassert_equal(read_frame(&rb, &rseq), 0);
	zassert_equal(read_frame(&rb, &rseq), 0);
	zassert_equal(read_frame(&rb, &rseq), 0);
	zassert_equal(read_frame(&rb, &rseq), 0);
	{
		uint32_t avail = buf_ring_read(&rb, &d);

		zassert_true(avail >= 5u);
		zassert_equal_ptr(d, &buf[20]);
		zassert_equal(d[0], 5u);
		buf_ring_release(&rb, 5);
	}
	zassert_equal(rb.out.pp, 2u);
	zassert_equal(rb.out.off[BUF_RING_PING], 4u);
	zassert_equal(buf_ring_size_get(&rb), 0u);
	/* 尾笔占 8(对齐 pad 计入): 25 字节数据 + 3 pad = 28 */
	zassert_equal(buf_ring_total_written(&rb), 28u);
	zassert_equal(buf_ring_total_read(&rb), 28u);
}

ZTEST(buf_ring_int, test_align)
{
	uint8_t __aligned(8) buf[16 + 8 + 6];
	struct buf_ring rb;
	uint32_t wseq = 0, rseq = 0;
	uint8_t *d;

	buf_ring_init(&rb, buf, 16, 8, 6, 4);

	zassert_equal(write_frame(&rb, 5, &wseq), 0);  /* 占 8 */
	zassert_equal(rb.in.off[BUF_RING_PING], 8u);
	zassert_equal(buf_ring_alloc(&rb, 5, &d), 5u);
	zassert_equal_ptr(d, &buf[8]);
	fill_frame(d, 5, &wseq);
	buf_ring_commit(&rb, 5);                           /* 占 8, off 16 -> 切块 */

	zassert_equal(read_frame(&rb, &rseq), 0);
	zassert_equal(read_frame(&rb, &rseq), 0);
	zassert_equal(buf_ring_size_get(&rb), 0u);
}

ZTEST(buf_ring_int, test_full_drain)
{
	uint8_t __aligned(8) buf[16 + 8 + 6];
	struct buf_ring rb;
	uint32_t wseq = 0, rseq = 0;

	buf_ring_init(&rb, buf, 16, 8, 6, 4);

	/* 帧长 4 整除 pong(8): 写完 L=24 后写 buf[0..3] 被帧 1 镜像阻塞 */
	zassert_equal(write_frame(&rb, 4, &wseq), 0);
	zassert_equal(write_frame(&rb, 4, &wseq), 0);
	zassert_equal(write_frame(&rb, 4, &wseq), 0);
	zassert_equal(write_frame(&rb, 4, &wseq), 0);
	zassert_equal(write_frame(&rb, 4, &wseq), 0);
	zassert_equal(write_frame(&rb, 4, &wseq), 0);
	zassert_equal(buf_ring_size_get(&rb), 24u);
	zassert_equal(write_frame(&rb, 4, &wseq), -1); /* mirror busy */

	/* 读 1 帧 -> buf[0..3] 空出 -> 写成功 */
	zassert_equal(read_frame(&rb, &rseq), 0);
	zassert_equal(write_frame(&rb, 4, &wseq), 0);
	/* 下一帧写 buf[4..7] 仍被帧 2 占 -> 失败 */
	zassert_equal(write_frame(&rb, 4, &wseq), -1);
	/* 再读 1 帧 -> 写成功 */
	zassert_equal(read_frame(&rb, &rseq), 0);
	zassert_equal(write_frame(&rb, 4, &wseq), 0);

	while (read_frame(&rb, &rseq) == 0) {
	}
	zassert_equal(buf_ring_size_get(&rb), 0u);
	zassert_equal(buf_ring_total_written(&rb), buf_ring_total_read(&rb));
}

ZTEST(buf_ring_int, test_sequence)
{
	uint8_t __aligned(8) buf[16 + 8 + 6];
	struct buf_ring rb;
	uint32_t wseq = 0, rseq = 0;
	uint32_t lens[] = {4, 5, 2, 6, 4, 3, 5, 4, 2, 4};
	uint32_t n = ARRAY_SIZE(lens);
	uint32_t wi = 0, ri = 0;

	buf_ring_init(&rb, buf, 16, 8, 6, 4);

	while (wi < n || ri < n) {
		if (wi < n && write_frame(&rb, lens[wi], &wseq) == 0) {
			wi++;
		} else if (ri < n && read_frame(&rb, &rseq) == 0) {
			ri++;
		} else if (wi < n) {
			zassert_true(false, "stuck: wi=%u ri=%u size=%u",
				      wi, ri, buf_ring_size_get(&rb));
			return;
		}
	}
	while (ri < n) {
		zassert_equal(read_frame(&rb, &rseq), 0);
		ri++;
	}
	zassert_equal(buf_ring_size_get(&rb), 0u);
	zassert_equal(buf_ring_total_written(&rb), buf_ring_total_read(&rb));
}

ZTEST_SUITE(buf_ring_int, NULL, NULL, NULL, NULL, NULL);

/* ================= 字节流模式(buf_ring_stream) ================= */

ZTEST(buf_ring_stream, test_claim_ping_single)
{
	uint8_t buf[16 + 8];
	struct buf_ring rb;
	uint8_t *d1, *d2;
	uint32_t s1, s2;

	buf_ring_init(&rb, buf, 16, 8, 0, 0);
	set_cursor(&rb.in, 0, 4, 0);
	set_cursor(&rb.out, 0, 0, 0);
	/* space=20, seg=20, avail=6 -> 1 段 */
	zassert_equal(buf_ring_put_claim(&rb, 6, &d1, &s1, &d2, &s2), 1u);
	zassert_equal(s1, 6u);
	zassert_equal_ptr(d1, &buf[4]);
}

ZTEST(buf_ring_stream, test_claim_ping_two_seg)
{
	uint8_t buf[16 + 8];
	struct buf_ring rb;
	uint8_t *d1, *d2;
	uint32_t s1, s2;

	/* 写端 ping off 14, 读端 ping off 4: space=14, seg=10, len 20
	 * -> avail 14 -> 2 段(绕回段 4) */
	buf_ring_init(&rb, buf, 16, 8, 0, 0);
	set_cursor(&rb.in, 0, 14, 0);
	set_cursor(&rb.out, 0, 4, 0);
	zassert_equal(buf_ring_put_claim(&rb, 20, &d1, &s1, &d2, &s2), 2u);
	zassert_equal(s1, 10u);
	zassert_equal_ptr(d1, &buf[14]);
	zassert_equal(s2, 4u);
	zassert_equal_ptr(d2, &buf[0]);
}

ZTEST(buf_ring_stream, test_claim_pong_two_seg)
{
	uint8_t buf[16 + 8];
	struct buf_ring rb;
	uint8_t *d1, *d2;
	uint32_t s1, s2;

	/* 写端 pong off 4(pos 20), 读端 ping off 8: size=12, space=12,
	 * seg=4, len 10 -> 2 段(绕回段 6, <= out.off0=8 不重叠) */
	buf_ring_init(&rb, buf, 16, 8, 0, 0);
	set_cursor(&rb.in, 1, 0, 4);
	set_cursor(&rb.out, 0, 8, 0);
	zassert_equal(buf_ring_put_claim(&rb, 10, &d1, &s1, &d2, &s2), 2u);
	zassert_equal(s1, 4u);
	zassert_equal_ptr(d1, &buf[20]);
	zassert_equal(s2, 6u);
	zassert_equal_ptr(d2, &buf[0]);
}

ZTEST(buf_ring_stream, test_claim_no_space)
{
	uint8_t buf[16 + 8];
	struct buf_ring rb;
	uint8_t *d1, *d2;
	uint32_t s1, s2;

	/* 满: in pos 24, out pos 0 -> space 0 */
	buf_ring_init(&rb, buf, 16, 8, 0, 0);
	set_cursor(&rb.in, 2, 0, 0);
	set_cursor(&rb.out, 0, 0, 0);
	zassert_equal(buf_ring_put_claim(&rb, 4, &d1, &s1, &d2, &s2), 0u);
}

ZTEST(buf_ring_stream, test_put_finish_inblock)
{
	uint8_t buf[16 + 8];
	struct buf_ring rb;

	buf_ring_init(&rb, buf, 16, 8, 0, 0);
	set_cursor(&rb.in, 0, 4, 0);
	buf_ring_put_finish(&rb, 6);
	zassert_equal(rb.in.off[BUF_RING_PING], 10u);
	zassert_equal(rb.in.pp, 0u);
}

ZTEST(buf_ring_stream, test_put_finish_cross)
{
	uint8_t buf[16 + 8];
	struct buf_ring rb;

	/* 写端 pong off 4 + 6 = 10 >= 8: 覆盖绕回 off0 = 2, 切块 pp=2 */
	buf_ring_init(&rb, buf, 16, 8, 0, 0);
	set_cursor(&rb.in, 1, 0, 4);
	buf_ring_put_finish(&rb, 6);
	zassert_equal(rb.in.pp, 2u);
	zassert_equal(rb.in.off[BUF_RING_PING], 2u);
	zassert_equal(rb.in.off[BUF_RING_PONG], 0u);
}

ZTEST(buf_ring_stream, test_put_finish_cross_zero)
{
	uint8_t buf[16 + 8];
	struct buf_ring rb;

	/* 恰好填满: 2 + 6 = 8 >= 8, 溢出 0 */
	buf_ring_init(&rb, buf, 16, 8, 0, 0);
	set_cursor(&rb.in, 1, 0, 2);
	buf_ring_put_finish(&rb, 6);
	zassert_equal(rb.in.pp, 2u);
	zassert_equal(rb.in.off[BUF_RING_PING], 0u);
	zassert_equal(rb.in.off[BUF_RING_PONG], 0u);
}

ZTEST(buf_ring_stream, test_get_finish_cross)
{
	uint8_t buf[16 + 8];
	struct buf_ring rb;

	buf_ring_init(&rb, buf, 16, 8, 0, 0);
	set_cursor(&rb.out, 1, 0, 5);
	buf_ring_get_finish(&rb, 7);
	/* 5+7=12 >= 8: off0 = 4(覆盖), pp=2 */
	zassert_equal(rb.out.pp, 2u);
	zassert_equal(rb.out.off[BUF_RING_PING], 4u);
	zassert_equal(rb.out.off[BUF_RING_PONG], 0u);
}

ZTEST(buf_ring_stream, test_stream_read_avail)
{
	uint8_t buf[16 + 8];
	struct buf_ring rb;
	uint8_t *d;

	/* ppd=0 */
	buf_ring_init(&rb, buf, 16, 8, 0, 0);
	set_cursor(&rb.in, 0, 10, 0);
	set_cursor(&rb.out, 0, 4, 0);
	zassert_equal(buf_ring_read(&rb, &d), 6u);
	/* ppd=1 读端 ping: 16-12 + 5 = 9 */
	set_cursor(&rb.in, 1, 0, 5);
	set_cursor(&rb.out, 0, 12, 0);
	zassert_equal(buf_ring_read(&rb, &d), 9u);
	/* ppd=1 读端 pong: 8-5 = 3(字节流 T=0, 上界精确) */
	set_cursor(&rb.in, 2, 2, 0);
	set_cursor(&rb.out, 1, 0, 5);
	zassert_equal(buf_ring_read(&rb, &d), 3u);
	/* ppd=2 读端 ping: 24-12 = 12 */
	set_cursor(&rb.in, 2, 2, 0);
	set_cursor(&rb.out, 0, 12, 0);
	zassert_equal(buf_ring_read(&rb, &d), 12u);
}

ZTEST(buf_ring_stream, test_stream_stats)
{
	uint8_t buf[16 + 8];
	struct buf_ring rb;

	buf_ring_init(&rb, buf, 16, 8, 0, 0);
	set_cursor(&rb.in, 2, 3, 0);    /* pos = 24+3 = 27 */
	set_cursor(&rb.out, 1, 0, 5);   /* pos = 16+5 = 21 */
	zassert_equal(buf_ring_total_written(&rb), 27u);
	zassert_equal(buf_ring_total_read(&rb), 21u);
	zassert_equal(buf_ring_size_get(&rb), 6u);
	zassert_equal(buf_ring_capacity_get(&rb), 24u);
}

/* ---- 字节流集成: 确定性序列 ---- */

static uint32_t wseq, rseq;

static uint32_t stream_put(struct buf_ring *rb, uint32_t len)
{
	uint8_t *d1, *d2;
	uint32_t s1 = 0, s2 = 0, i, n;

	n = buf_ring_put_claim(rb, len, &d1, &s1, &d2, &s2);
	if (n == 0u) {
		return 0u;
	}
	for (i = 0; i < s1; i++) {
		d1[i] = (uint8_t)(wseq + i);
	}
	if (n == 2u) {
		for (i = 0; i < s2; i++) {
			d2[i] = (uint8_t)(wseq + s1 + i);
		}
	}
	wseq += s1 + s2;
	buf_ring_put_finish(rb, s1 + s2);
	return s1 + s2;
}

static uint32_t stream_get(struct buf_ring *rb, uint32_t want)
{
	uint8_t *d;
	uint32_t avail, n, i;

	avail = buf_ring_read(rb, &d);
	if (avail == 0u) {
		return 0u;
	}
	n = want < avail ? want : avail;
	for (i = 0; i < n; i++) {
		zassert_equal(d[i], (uint8_t)(rseq + i));
	}
	rseq += n;
	buf_ring_get_finish(rb, n);
	return n;
}

ZTEST(buf_ring_stream, test_roundtrip)
{
	uint8_t buf[16 + 8];
	struct buf_ring rb;
	uint32_t done;

	wseq = rseq = 0;
	buf_ring_init(&rb, buf, 16, 8, 0, 0);

	/* 写满(30 截断 24) -> 满时写失败 -> 读 10 -> 写 6 -> 排空 */
	done = stream_put(&rb, 30);
	zassert_equal(done, 24u);
	zassert_equal(stream_put(&rb, 6), 0u); /* 满, 失败 */
	done = stream_get(&rb, 10);
	zassert_equal(done, 10u);
	done = stream_put(&rb, 6);
	zassert_equal(done, 6u);
	while (stream_get(&rb, 5) > 0u) {
	}
	zassert_equal(buf_ring_size_get(&rb), 0u);
	zassert_equal(wseq, rseq);
}

ZTEST(buf_ring_stream, test_cross_wrap)
{
	uint8_t buf[16 + 8];
	struct buf_ring rb;
	uint32_t done;

	/* 跨绕回读写: 写满 24 -> 读 24 -> 写 24 -> 读 24, 数据连续 */
	wseq = rseq = 0;
	buf_ring_init(&rb, buf, 16, 8, 0, 0);
	done = stream_put(&rb, 24);
	zassert_equal(done, 24u);
	done = stream_get(&rb, 24);
	zassert_equal(done, 24u);
	done = stream_put(&rb, 24);
	zassert_equal(done, 24u);
	done = stream_get(&rb, 24);
	zassert_equal(done, 24u);
	zassert_equal(buf_ring_size_get(&rb), 0u);
	zassert_equal(buf_ring_total_written(&rb), 48u);
}

ZTEST(buf_ring_stream, test_partial_consume)
{
	uint8_t buf[16 + 8];
	struct buf_ring rb;
	uint32_t done, i;

	/* 逐字节部分消费(release < get) */
	wseq = rseq = 0;
	buf_ring_init(&rb, buf, 16, 8, 0, 0);
	done = stream_put(&rb, 20);
	zassert_equal(done, 20u);
	for (i = 0; i < 20; i++) {
		done = stream_get(&rb, 1);
		zassert_equal(done, 1u);
	}
	zassert_equal(buf_ring_size_get(&rb), 0u);
	zassert_equal(buf_ring_total_written(&rb), buf_ring_total_read(&rb));
}

ZTEST(buf_ring_stream, test_copy_put_get_peek)
{
	uint8_t buf[16 + 8];
	uint8_t src[24], dst[24], peek[24];
	struct buf_ring rb;
	uint32_t done;

	/* 公共拷贝式 API(drop-in ring_buf_put/get/peek): 跨绕回写读 */
	for (uint32_t i = 0; i < sizeof(src); i++) {
		src[i] = (uint8_t)i;
	}
	buf_ring_init(&rb, buf, 16, 8, 0, 0);

	done = buf_ring_put(&rb, src, sizeof(src));
	zassert_equal(done, sizeof(src));
	zassert_equal(buf_ring_size_get(&rb), sizeof(src));

	/* peek 不消耗 */
	done = buf_ring_peek(&rb, peek, sizeof(peek));
	zassert_equal(done, sizeof(src));
	zassert_mem_equal(peek, src, sizeof(src));
	zassert_equal(buf_ring_size_get(&rb), sizeof(src));

	done = buf_ring_get(&rb, dst, sizeof(dst));
	zassert_equal(done, sizeof(src));
	zassert_mem_equal(dst, src, sizeof(src));
	zassert_true(buf_ring_is_empty(&rb));
}

ZTEST(buf_ring_stream, test_copy_put_full_partial)
{
	uint8_t buf[16 + 8];
	uint8_t src[32], dst[32];
	struct buf_ring rb;
	uint32_t done;

	/* 容量 24, 写 32 只写 24; 读 32 只读 24 */
	memset(src, 0x3c, sizeof(src));
	buf_ring_init(&rb, buf, 16, 8, 0, 0);
	done = buf_ring_put(&rb, src, sizeof(src));
	zassert_equal(done, 24u);
	done = buf_ring_get(&rb, dst, sizeof(dst));
	zassert_equal(done, 24u);
}

ZTEST(buf_ring_stream, test_reset_consume)
{
	uint8_t buf[16 + 8];
	uint8_t src[16];
	struct buf_ring rb;
	uint32_t done;

	memset(src, 0xa5, sizeof(src));
	buf_ring_init(&rb, buf, 16, 8, 0, 0);
	done = buf_ring_put(&rb, src, sizeof(src));
	zassert_equal(done, 16u);

	/* consume 丢弃最旧 4 字节, 不越过写端 */
	done = buf_ring_consume(&rb, 4);
	zassert_equal(done, 4u);
	zassert_equal(buf_ring_size_get(&rb), 12u);
	done = buf_ring_consume(&rb, 64);
	zassert_equal(done, 12u);
	zassert_true(buf_ring_is_empty(&rb));

	/* reset 清空并归零计数 */
	done = buf_ring_put(&rb, src, 8);
	zassert_equal(done, 8u);
	buf_ring_reset(&rb);
	zassert_true(buf_ring_is_empty(&rb));
	zassert_equal(buf_ring_total_written(&rb), 0u);
	zassert_equal(buf_ring_total_read(&rb), 0u);
	/* reset 后可继续使用 */
	done = buf_ring_put(&rb, src, 8);
	zassert_equal(done, 8u);
}

ZTEST_SUITE(buf_ring_stream, NULL, NULL, NULL, NULL, NULL);

/* ================= 宏声明(buf_ring_macro) ================= */

BUF_RING_BLOCK_DEFINE(g_blk, 16, 8, 6, 4);
BUF_RING_BLOCK_DEFINE(g_blk_noalign, 64, 32, 13, 0);
BUF_RING_STREAM_DEFINE(g_str, 16, 8);

ZTEST(buf_ring_macro, test_block)
{
	uint8_t *d;
	uint32_t i;

	zassert_equal(buf_ring_capacity_get(&g_blk), 30u);
	zassert_equal((uintptr_t)g_blk.mem[BUF_RING_PING] & 3u, 0u);

	zassert_equal(buf_ring_alloc(&g_blk, 4, &d), 4u);
	for (i = 0; i < 4; i++) {
		d[i] = (uint8_t)i;
	}
	buf_ring_commit(&g_blk, 4);
	zassert_equal(buf_ring_size_get(&g_blk), 4u);
	zassert_equal(buf_ring_read(&g_blk, &d), 4u);
	for (i = 0; i < 4; i++) {
		zassert_equal(d[i], (uint8_t)i);
	}
	buf_ring_release(&g_blk, 4);
	zassert_equal(buf_ring_size_get(&g_blk), 0u);
}

ZTEST(buf_ring_macro, test_block_noalign)
{
	uint8_t *d;
	uint32_t i;

	zassert_equal(buf_ring_capacity_get(&g_blk_noalign), 64u + 32u + 13u);
	zassert_equal(buf_ring_alloc(&g_blk_noalign, 13, &d), 13u);
	for (i = 0; i < 13; i++) {
		d[i] = (uint8_t)(0x80u + i);
	}
	buf_ring_commit(&g_blk_noalign, 13);
	zassert_equal(buf_ring_read(&g_blk_noalign, &d), 13u);
	for (i = 0; i < 13; i++) {
		zassert_equal(d[i], (uint8_t)(0x80u + i));
	}
	buf_ring_release(&g_blk_noalign, 13);
}

ZTEST(buf_ring_macro, test_stream)
{
	uint8_t *d1, *d2;
	uint32_t s1 = 0, s2 = 0, i, n;

	zassert_equal(buf_ring_capacity_get(&g_str), 24u);
	n = buf_ring_put_claim(&g_str, 20, &d1, &s1, &d2, &s2);
	zassert_equal(n, 1u);
	zassert_equal(s1, 20u);
	for (i = 0; i < 20; i++) {
		d1[i] = (uint8_t)(i * 3u);
	}
	buf_ring_put_finish(&g_str, 20);
	zassert_equal(buf_ring_size_get(&g_str), 20u);
	zassert_equal(buf_ring_read(&g_str, &d1), 20u);
	for (i = 0; i < 20; i++) {
		zassert_equal(d1[i], (uint8_t)(i * 3u));
	}
	buf_ring_get_finish(&g_str, 20);
	zassert_equal(buf_ring_size_get(&g_str), 0u);
}

ZTEST_SUITE(buf_ring_macro, NULL, NULL, NULL, NULL, NULL);
