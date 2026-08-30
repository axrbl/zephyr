/*
 * Copyright (c) 2026
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/**
 * @file
 * @brief buf_ring: ping-pong two-power-two blocks + tail ring buffer
 * @ingroup buf_ring_apis
 *
 * @defgroup buf_ring_apis buf_ring APIs
 * @ingroup datastructure_apis
 *
 * @brief A division-free ring buffer that keeps block writes physically
 * contiguous.
 *
 * Physical layout (single contiguous memory region, big block first):
 *
 *     |---- ping: 2^n ----|---- pong: 2^m ----|---- tail: T ----|
 *
 * Cursors use one offset per block plus a ping-pong counter
 * (`struct buf_ring_cursor`). No division or modulo is used anywhere in
 * the fast paths; block ownership is selected by the LSB of the counter,
 * in-block addressing by the stored offset.
 *
 * Two usage models share this implementation:
 *
 * - **Block mode** (T > 0): the writer claims a contiguous area with
 *   @ref buf_ring_alloc and commits with @ref buf_ring_commit. A claim
 *   never splits across the end of the buffer: the tail area guarantees
 *   the last claim in a pong block stays physically contiguous, at the
 *   cost of a static, predictable tail waste. Optional alignment rounds
 *   every commit/release up to the configured alignment (padding is
 *   counted). Typical use: frames/packets, fixed-size element queues
 *   (drop-in for ring_q style usage).
 * - **Stream mode** (T = 0, align = 0): raw byte stream. A single
 *   put/get may span the wrap point and is split into up to two physical
 *   segments by @ref buf_ring_put_claim. No tail waste. Typical use:
 *   byte-oriented producers/consumers.
 *
 * Concurrency contract (same generation as ring_buf): single producer +
 * single consumer, each side touches only its own cursor, usable lock
 * free on single core; on SMP provide external synchronization/memory
 * ordering (e.g. a kernel semaphore signaling data availability).
 * Cross-core lock-free operation is NOT supported yet.
 *
 * The implementation is header-only by default (always-inline hot
 * paths); select CONFIG_BUF_RING_OUTOFLINE to build the core
 * out-of-line for code size sensitive multi-call-site users.
 *
 * @{
 */

#ifndef ZEPHYR_INCLUDE_SYS_BUF_RING_H_
#define ZEPHYR_INCLUDE_SYS_BUF_RING_H_

#include <zephyr/toolchain.h>
#include <zephyr/sys/util.h>
#include <zephyr/sys/__assert.h>
#include <zephyr/linker/sections.h>
#include <stdint.h>
#include <string.h>

#ifdef __cplusplus
extern "C" {
#endif

/** Always-inline hot paths (code size turning point measured: inlining
 * wins up to 3 call sites, out-of-line wins at >= 4).
 */
#ifndef BUF_RING_INLINE
#define BUF_RING_INLINE static ALWAYS_INLINE
#endif

/**
 * Cursor offset/field width. 32-bit is the recommended default (best
 * performance and code size, no round counter limit). With
 * CONFIG_BUF_RING_IDX32=n the storage fields (offsets, block sizes,
 * align, tail) shrink to 16 bit; the ping-pong counter stays 32 bit
 * (16 bit would wrap after ~32k rounds). 16-bit storage measurably
 * regresses performance and code size; prefer it only under extreme
 * RAM pressure.
 */
#ifdef CONFIG_BUF_RING_IDX32
typedef uint32_t buf_ring_off_t;
#else
typedef uint16_t buf_ring_off_t;
#endif

#define BUF_RING_PING 0
#define BUF_RING_PONG 1

/**
 * @brief buf_ring cursor: per-block offset + ping-pong counter.
 *
 * @c off is the offset within the selected block. On a block switch the
 * leaving block offset is frozen (reset to 0) and the overflow is
 * accumulated into the entering block; it resumes from that value when
 * the block is revisited next round (the "skip/mirror" area).
 *
 * @c pp bit0 selects the current block (0 = ping, 1 = pong); upper bits
 * count completed rounds (used for totals). It is always incremented,
 * never reset.
 */
struct buf_ring_cursor {
	buf_ring_off_t off[2];
	uint32_t pp;
};

/**
 * @cond INTERNAL_HIDDEN
 * Cache line size for cursor separation (CACHELINE_PAD only):
 * CONFIG_DCACHE_LINE_SIZE when a d-cache exists, otherwise 32 (MCU
 * common case). Must be a power of two >= 16 (build-time asserted).
 */
#if defined(CONFIG_DCACHE_LINE_SIZE)
#define BUF_RING_CACHELINE_SIZE CONFIG_DCACHE_LINE_SIZE
#else
#define BUF_RING_CACHELINE_SIZE 32
#endif

#ifdef CONFIG_BUF_RING_CACHELINE_PAD
#define BUF_RING_PAD_ACTIVE 1
#else
#define BUF_RING_PAD_ACTIVE 0
#endif
/** @endcond */

/**
 * @brief buf_ring instance.
 *
 * Layout: writer cursor at the head, read-only shared fields in the
 * middle, reader cursor at the tail. With
 * CONFIG_BUF_RING_CACHELINE_PAD the reader cursor is aligned to its own
 * cache line (compiler inserts the padding) to avoid false sharing.
 * The alignment attribute raises the whole struct alignment to
 * BUF_RING_CACHELINE_SIZE (needed for array element alignment).
 */
struct buf_ring {
	struct buf_ring_cursor in;   /**< Writer cursor (head). */
	uint8_t *mem[2];             /**< {ping base, pong base}, physically contiguous. */
	buf_ring_off_t pow2_size[2]; /**< {2^n, 2^m}. */
	buf_ring_off_t align;        /**< Alignment; 0 = stream mode. */
	buf_ring_off_t tail;         /**< Tail size T. */
#if BUF_RING_PAD_ACTIVE
	struct buf_ring_cursor out __aligned(BUF_RING_CACHELINE_SIZE); /**< Reader cursor (tail). */
#else
	struct buf_ring_cursor out;   /**< Reader cursor (tail). */
#endif
};

#if BUF_RING_PAD_ACTIVE
BUILD_ASSERT(BUF_RING_CACHELINE_SIZE >= sizeof(struct buf_ring_cursor),
	     "BUF_RING cache line size too small");
BUILD_ASSERT((BUF_RING_CACHELINE_SIZE & (BUF_RING_CACHELINE_SIZE - 1u)) == 0u,
	     "BUF_RING cache line size must be power of two");
BUILD_ASSERT(offsetof(struct buf_ring, out) % BUF_RING_CACHELINE_SIZE == 0u,
	     "buf_ring reader cursor not cacheline aligned");
#endif

#if !defined(CONFIG_BUF_RING_OUTOFLINE) || defined(BUF_RING_CORE)
/* inline 定义(BUF_RING_CORE: buf_ring.c 包含时也走此处) */

#define BUF_RING_ASSERT(cond) __ASSERT_NO_MSG(cond)

BUF_RING_INLINE uint32_t buf_ring_round_up(uint32_t v, uint32_t align)
{
	if (align <= 1u) {
		return v;
	}
	return (v + align - 1u) & ~(align - 1u);
}

/**
 * @brief Initialize a buf_ring.
 *
 * @param rb Instance.
 * @param buf Contiguous buffer of ping_size + pong_size + tail bytes,
 *            aligned to @p align when align > 1.
 * @param ping_size Power of two, the bigger block (must be >= pong_size).
 * @param pong_size Power of two.
 * @param tail Tail size T; 0 selects stream mode (align must then be 0).
 * @param align 0 or power of two < tail; commits/releases round up to it.
 *
 * @retval 0 on success.
 */
BUF_RING_INLINE int buf_ring_init(struct buf_ring *rb, uint8_t *buf,
				  uint32_t ping_size, uint32_t pong_size,
				  uint32_t tail, uint32_t align)
{
	BUF_RING_ASSERT(ping_size && pong_size);
	BUF_RING_ASSERT((ping_size & (ping_size - 1u)) == 0u);
	BUF_RING_ASSERT((pong_size & (pong_size - 1u)) == 0u);
	BUF_RING_ASSERT(pong_size <= ping_size); /* big block first */
#ifndef CONFIG_BUF_RING_IDX32
	/* 16-bit storage: guard truncation (pp stays 32 bit). */
	BUF_RING_ASSERT(ping_size <= UINT16_MAX);
	BUF_RING_ASSERT(pong_size <= UINT16_MAX);
	BUF_RING_ASSERT(tail <= UINT16_MAX);
	BUF_RING_ASSERT(align <= UINT16_MAX);
#endif
	if (align > 1u) {
		BUF_RING_ASSERT((align & (align - 1u)) == 0u);
		BUF_RING_ASSERT(align < tail);
		BUF_RING_ASSERT(((uintptr_t)buf & (align - 1u)) == 0u);
	}
	BUF_RING_ASSERT(tail < pong_size);
	if (tail == 0u) {
		BUF_RING_ASSERT(align == 0u); /* stream mode */
	}

	memset(rb, 0, sizeof(*rb));
	rb->mem[BUF_RING_PING] = buf;
	rb->mem[BUF_RING_PONG] = buf + ping_size;
	rb->pow2_size[BUF_RING_PING] = ping_size;
	rb->pow2_size[BUF_RING_PONG] = pong_size;
	rb->align = align;
	rb->tail = tail;
	return 0;
}

/**
 * @brief Logical cursor position (64-bit; totals only, not a hot path).
 */
BUF_RING_INLINE uint64_t buf_ring_cursor_pos(const struct buf_ring *rb,
					     const struct buf_ring_cursor *c)
{
	uint64_t tot = (uint64_t)(c->pp >> 1) *
		(rb->pow2_size[BUF_RING_PING] + rb->pow2_size[BUF_RING_PONG]);

	return tot + ((c->pp & 1u) ? rb->pow2_size[BUF_RING_PING] + c->off[BUF_RING_PONG]
				   : c->off[BUF_RING_PING]);
}

/**
 * @brief Bytes currently stored (in_pos - out_pos), 32-bit arithmetic,
 * no division. Hot path.
 *
 * Invariant: ppd = in.pp - out.pp <= 2.
 */
BUF_RING_INLINE uint32_t buf_ring_size_get(const struct buf_ring *rb)
{
	uint32_t ppd = rb->in.pp - rb->out.pp;
	uint32_t sel = rb->out.pp & 1u;

	if (likely(ppd == 0u)) {
		return rb->in.off[sel] - rb->out.off[sel];
	}
	if (likely(ppd == 1u)) {
		if (sel == BUF_RING_PING) {
			return rb->pow2_size[BUF_RING_PING] +
			       rb->in.off[BUF_RING_PONG] - rb->out.off[BUF_RING_PING];
		}
		return rb->pow2_size[BUF_RING_PONG] +
		       rb->in.off[BUF_RING_PING] - rb->out.off[BUF_RING_PONG];
	}
	return rb->pow2_size[BUF_RING_PING] + rb->pow2_size[BUF_RING_PONG] +
	       rb->in.off[sel] - rb->out.off[sel];
}

/** @brief Capacity = 2^n + 2^m + T. */
BUF_RING_INLINE uint32_t buf_ring_capacity_get(const struct buf_ring *rb)
{
	return rb->pow2_size[BUF_RING_PING] + rb->pow2_size[BUF_RING_PONG] + rb->tail;
}

/** @brief Free space = capacity - size. */
BUF_RING_INLINE uint32_t buf_ring_space_get(const struct buf_ring *rb)
{
	return buf_ring_capacity_get(rb) - buf_ring_size_get(rb);
}

/** @brief Total bytes ever committed (including alignment padding). */
BUF_RING_INLINE uint64_t buf_ring_total_written(const struct buf_ring *rb)
{
	return buf_ring_cursor_pos(rb, &rb->in);
}

/** @brief Total bytes ever released (including alignment padding). */
BUF_RING_INLINE uint64_t buf_ring_total_read(const struct buf_ring *rb)
{
	return buf_ring_cursor_pos(rb, &rb->out);
}

/**
 * @brief Block mode: claim contiguous write space.
 *
 * The claim never splits: it either fits (returned address is
 * physically contiguous, possibly spanning into the tail) or fails.
 *
 * @param rb Instance.
 * @param len Requested bytes; must be <= tail.
 * @param[out] data Claimed address.
 *
 * @retval len on success (alignment padding accounted internally).
 * @retval 0 no space (reader lagging); nothing was claimed.
 */
BUF_RING_INLINE uint32_t buf_ring_alloc(struct buf_ring *rb, uint32_t len,
					uint8_t **data)
{
	uint32_t sel = rb->in.pp & 1u;
	uint32_t ppd = rb->in.pp - rb->out.pp;
	uint32_t len_a = buf_ring_round_up(len, rb->align);
	uint32_t over;

	if (len > rb->tail) {
		return 0u;
	}
	BUF_RING_ASSERT(ppd <= 2u);
	if (buf_ring_space_get(rb) < len_a) {
		return 0u;
	}
	if (ppd == 2u) {
		if (rb->in.off[sel] + len_a > rb->out.off[sel]) {
			return 0u;
		}
	} else if (ppd == 1u && sel == BUF_RING_PING) {
		over = (rb->in.off[BUF_RING_PING] + len_a >
			rb->pow2_size[BUF_RING_PING]) ?
		       rb->in.off[BUF_RING_PING] + len_a -
		       rb->pow2_size[BUF_RING_PING] : 0u;
		if (over > rb->out.off[BUF_RING_PONG]) {
			return 0u;
		}
	}
	*data = rb->mem[sel] + rb->in.off[sel];
	return len;
}

/**
 * @brief Block mode: commit a claimed write.
 *
 * Alignment rounds len up (padding is counted). Crossing a block
 * boundary (>= size, inclusive) switches to the next block and
 * accumulates the overflow there; the leaving block offset freezes.
 *
 * @param rb Instance.
 * @param len Bytes written (<= what buf_ring_alloc returned).
 */
BUF_RING_INLINE void buf_ring_commit(struct buf_ring *rb, uint32_t len)
{
	uint32_t sel = rb->in.pp & 1u;
	uint32_t size = rb->pow2_size[sel];
	uint32_t len_a = buf_ring_round_up(len, rb->align);

	if (rb->in.off[sel] + len_a >= size) {
		rb->in.off[sel ^ 1u] += rb->in.off[sel] + len_a - size;
		rb->in.off[sel] = 0u;
		rb->in.pp++;
	} else {
		rb->in.off[sel] += len_a;
	}
}

/**
 * @brief Shared read (block and stream mode): get reader address and
 * the physically contiguous readable length from it.
 *
 * Block mode: reader contract is to parse frames in sequence; a frame
 * sequence that fills a block segment never leaves garbage for the
 * next read. The returned upper bound may include the tail area.
 *
 * Stream mode (T = 0): the returned length is exact.
 *
 * @param rb Instance.
 * @param[out] data Reader address (valid while not released).
 *
 * @retval readable length from *data (0 = empty).
 */
BUF_RING_INLINE uint32_t buf_ring_read(struct buf_ring *rb, uint8_t **data)
{
	uint32_t sel = rb->out.pp & 1u;
	uint32_t ppd = rb->in.pp - rb->out.pp;
	uint32_t avail;

	BUF_RING_ASSERT(ppd <= 2u);
	*data = rb->mem[sel] + rb->out.off[sel];

	if (likely(ppd == 0u)) {
		avail = rb->in.off[sel] - rb->out.off[sel];
	} else if (sel == BUF_RING_PING) {
		if (likely(ppd == 1u)) {
			avail = (rb->pow2_size[BUF_RING_PING] -
				 rb->out.off[BUF_RING_PING]) +
				rb->in.off[BUF_RING_PONG];
		} else {
			avail = rb->pow2_size[BUF_RING_PING] +
				rb->pow2_size[BUF_RING_PONG] + rb->tail -
				rb->out.off[BUF_RING_PING];
		}
	} else {
		avail = rb->pow2_size[BUF_RING_PONG] + rb->tail -
			rb->out.off[BUF_RING_PONG];
	}
	return avail;
}

/**
 * @brief Release consumed bytes (exact symmetry of buf_ring_commit).
 */
BUF_RING_INLINE void buf_ring_release(struct buf_ring *rb, uint32_t len)
{
	uint32_t sel = rb->out.pp & 1u;
	uint32_t size = rb->pow2_size[sel];
	uint32_t len_a = buf_ring_round_up(len, rb->align);

	if (rb->out.off[sel] + len_a >= size) {
		rb->out.off[sel ^ 1u] += rb->out.off[sel] + len_a - size;
		rb->out.off[sel] = 0u;
		rb->out.pp++;
	} else {
		rb->out.off[sel] += len_a;
	}
}

/**
 * @brief Stream mode: claim write space, up to two physical segments
 * when the request spans the wrap point.
 *
 * @param rb Instance (T = 0, align = 0).
 * @param len Requested bytes.
 * @param[out] d1 First segment address.
 * @param[out] s1 First segment length.
 * @param[out] d2 Second segment address (valid when 2 is returned).
 * @param[out] s2 Second segment length.
 *
 * @retval 0 no space; 1 one segment (s1); 2 two segments (s1 + s2).
 */
BUF_RING_INLINE uint32_t buf_ring_put_claim(struct buf_ring *rb, uint32_t len,
					    uint8_t **d1, uint32_t *s1,
					    uint8_t **d2, uint32_t *s2)
{
	uint32_t sel = rb->in.pp & 1u;
	uint32_t space = buf_ring_space_get(rb);
	uint32_t avail, seg;

	if (space == 0u || len == 0u) {
		return 0u;
	}
	avail = len < space ? len : space;
	seg = (sel == BUF_RING_PING) ?
	      rb->pow2_size[BUF_RING_PING] + rb->pow2_size[BUF_RING_PONG] -
	      rb->in.off[BUF_RING_PING] :
	      rb->pow2_size[BUF_RING_PONG] - rb->in.off[BUF_RING_PONG];

	*d1 = rb->mem[sel] + rb->in.off[sel];
	*s1 = avail < seg ? avail : seg;
	if (avail > seg) {
		*d2 = rb->mem[BUF_RING_PING];
		*s2 = avail - seg;
		return 2u;
	}
	*s2 = 0u;
	return 1u;
}

/**
 * @brief Stream mode: commit a claimed write (n may span both block
 * boundaries; crossing overwrite-wraps, no skip area, no alignment).
 */
BUF_RING_INLINE void buf_ring_put_finish(struct buf_ring *rb, uint32_t n)
{
	uint32_t sel = rb->in.pp & 1u;

	while (rb->in.off[sel] + n >= rb->pow2_size[sel]) {
		n -= rb->pow2_size[sel] - rb->in.off[sel];
		rb->in.off[sel] = 0u;
		rb->in.pp++;
		sel ^= 1u;
	}
	rb->in.off[sel] += n;
}

/**
 * @brief Stream mode: release consumed bytes (n may be less than the
 * buf_ring_read length; partial consumption supported).
 */
BUF_RING_INLINE void buf_ring_get_finish(struct buf_ring *rb, uint32_t n)
{
	uint32_t sel = rb->out.pp & 1u;

	while (rb->out.off[sel] + n >= rb->pow2_size[sel]) {
		n -= rb->pow2_size[sel] - rb->out.off[sel];
		rb->out.off[sel] = 0u;
		rb->out.pp++;
		sel ^= 1u;
	}
	rb->out.off[sel] += n;
}

/**
 * @brief Check if the ring is empty (drop-in for ring_buf_is_empty).
 *
 * @param rb Instance.
 *
 * @retval true when no data is stored.
 */
BUF_RING_INLINE bool buf_ring_is_empty(const struct buf_ring *rb)
{
	return buf_ring_size_get(rb) == 0u;
}

/**
 * @brief Discard all stored data, resetting both cursors
 * (drop-in for ring_buf_reset).
 *
 * This also resets the 64-bit total counters, matching ring_buf_reset
 * semantics (fresh start).
 *
 * @param rb Instance.
 */
BUF_RING_INLINE void buf_ring_reset(struct buf_ring *rb)
{
	rb->in.off[BUF_RING_PING] = 0u;
	rb->in.off[BUF_RING_PONG] = 0u;
	rb->in.pp = 0u;
	rb->out.off[BUF_RING_PING] = 0u;
	rb->out.off[BUF_RING_PONG] = 0u;
	rb->out.pp = 0u;
}

/**
 * @brief Drop up to @p n oldest bytes (drop-in for ring_buf_consume).
 *
 * Consumes at most the stored size; never advances the reader past the
 * writer. Stream mode only: in block mode this breaks the alignment of
 * subsequent releases (block mode users should consume whole committed
 * blocks via buf_ring_release).
 *
 * @param rb Instance.
 * @param n Bytes to discard.
 *
 * @retval bytes actually discarded.
 */
BUF_RING_INLINE uint32_t buf_ring_consume(struct buf_ring *rb, uint32_t n)
{
	uint32_t size = buf_ring_size_get(rb);

	if (n > size) {
		n = size;
	}
	buf_ring_get_finish(rb, n);
	return n;
}

/**
 * @brief Initialize a buf_ring in stream mode, splitting an arbitrary
 * buffer size into two power-of-two blocks (largest power of two +
 * largest power-of-two remainder).
 *
 * A non power-of-two size leaves a small split waste; this is the
 * price for division-free operation and never-splitting block writes.
 *
 * @param rb Instance.
 * @param buf Contiguous buffer of @p size bytes.
 * @param size Buffer size; must be >= 2.
 *
 * @retval 0 on success.
 */
BUF_RING_INLINE int buf_ring_split_init(struct buf_ring *rb, uint8_t *buf,
					uint32_t size)
{
	uint32_t ping = 1u << (31u - (uint32_t)__builtin_clz(size));
	uint32_t rest = size - ping;
	uint32_t pong = rest ? 1u << (31u - (uint32_t)__builtin_clz(rest))
			     : ping >> 1;

	BUF_RING_ASSERT(size >= 2u);
	return buf_ring_init(rb, buf, ping, pong, 0, 0);
}

/**
 * @brief Copy data into the ring (drop-in for ring_buf_put semantics).
 *
 * Writes as much of @p size as fits, wrap-aware. Primarily intended for
 * stream mode; block mode is supported too (each claim must fit the
 * tail).
 *
 * @param rb Instance.
 * @param data Source data.
 * @param size Bytes to write.
 *
 * @retval bytes actually written.
 */
BUF_RING_INLINE uint32_t buf_ring_put(struct buf_ring *rb,
				      const uint8_t *data, uint32_t size)
{
	uint32_t total = 0;

	while (total < size) {
		uint8_t *d1, *d2;
		uint32_t s1, s2, n;

		n = buf_ring_put_claim(rb, size - total, &d1, &s1, &d2, &s2);
		if (n == 0u) {
			break;
		}
		memcpy(d1, data + total, s1);
		if (n == 2u) {
			memcpy(d2, data + total + s1, s2);
		}
		buf_ring_put_finish(rb, s1 + s2);
		total += s1 + s2;
	}
	return total;
}

/**
 * @brief Copy data out of the ring (drop-in for ring_buf_get
 * semantics).
 *
 * Reads up to @p size bytes, wrap-aware, advancing the reader.
 *
 * @param rb Instance.
 * @param data Destination buffer.
 * @param size Bytes to read.
 *
 * @retval bytes actually read.
 */
BUF_RING_INLINE uint32_t buf_ring_get(struct buf_ring *rb,
				      uint8_t *data, uint32_t size)
{
	uint32_t total = 0;

	while (total < size) {
		uint8_t *src;
		uint32_t avail = buf_ring_read(rb, &src);
		uint32_t n;

		if (avail == 0u) {
			break;
		}
		n = avail < (size - total) ? avail : (size - total);
		memcpy(data + total, src, n);
		buf_ring_get_finish(rb, n);
		total += n;
	}
	return total;
}

/**
 * @brief Copy data out of the ring without consuming it (drop-in for
 * ring_buf_peek semantics).
 *
 * The reader cursor is snapshotted and restored, so the data remains
 * readable.
 *
 * @param rb Instance.
 * @param data Destination buffer.
 * @param size Bytes to peek.
 *
 * @retval bytes actually read.
 */
BUF_RING_INLINE uint32_t buf_ring_peek(struct buf_ring *rb,
				       uint8_t *data, uint32_t size)
{
	struct buf_ring_cursor save = rb->out;
	uint32_t total = buf_ring_get(rb, data, size);

	rb->out = save;
	return total;
}

#else /* CONFIG_BUF_RING_OUTOFLINE: declarations only, definitions in buf_ring.c */

extern uint32_t buf_ring_round_up(uint32_t v, uint32_t align);
extern int buf_ring_init(struct buf_ring *rb, uint8_t *buf,
			 uint32_t ping_size, uint32_t pong_size,
			 uint32_t tail, uint32_t align);
extern int buf_ring_split_init(struct buf_ring *rb, uint8_t *buf,
			       uint32_t size);
extern uint64_t buf_ring_cursor_pos(const struct buf_ring *rb,
				    const struct buf_ring_cursor *c);
extern uint32_t buf_ring_size_get(const struct buf_ring *rb);
extern uint32_t buf_ring_capacity_get(const struct buf_ring *rb);
extern uint32_t buf_ring_space_get(const struct buf_ring *rb);
extern uint64_t buf_ring_total_written(const struct buf_ring *rb);
extern uint64_t buf_ring_total_read(const struct buf_ring *rb);
extern uint32_t buf_ring_alloc(struct buf_ring *rb, uint32_t len, uint8_t **data);
extern void buf_ring_commit(struct buf_ring *rb, uint32_t len);
extern uint32_t buf_ring_read(struct buf_ring *rb, uint8_t **data);
extern void buf_ring_release(struct buf_ring *rb, uint32_t len);
extern uint32_t buf_ring_put_claim(struct buf_ring *rb, uint32_t len,
				   uint8_t **d1, uint32_t *s1,
				   uint8_t **d2, uint32_t *s2);
extern void buf_ring_put_finish(struct buf_ring *rb, uint32_t n);
extern void buf_ring_get_finish(struct buf_ring *rb, uint32_t n);
extern uint32_t buf_ring_put(struct buf_ring *rb, const uint8_t *data,
			     uint32_t size);
extern uint32_t buf_ring_get(struct buf_ring *rb, uint8_t *data,
			     uint32_t size);
extern uint32_t buf_ring_peek(struct buf_ring *rb, uint8_t *data,
			      uint32_t size);
extern bool buf_ring_is_empty(const struct buf_ring *rb);
extern void buf_ring_reset(struct buf_ring *rb);
extern uint32_t buf_ring_consume(struct buf_ring *rb, uint32_t n);

#endif /* !CONFIG_BUF_RING_OUTOFLINE || BUF_RING_CORE */

/**
 * @cond INTERNAL_HIDDEN
 */
#define BUF_RING_IS_POW2(v) (((v) & ((v) - 1u)) == 0u)

/*
 * Compile-time power-of-two split of an arbitrary byte size (stream
 * mode): ping = largest power of two, pong = largest power-of-two
 * remainder. Constant-expression safe (clz of a zero remainder is
 * guarded by a ternary). A size that is not the sum of two powers of
 * two leaves a small split waste.
 */
#define BUF_RING_SPLIT_PING(size) (1u << (31u - (uint32_t)__builtin_clz(size)))
#define BUF_RING_SPLIT_PONG(size)					\
	((size) == BUF_RING_SPLIT_PING(size) ?				\
	 (BUF_RING_SPLIT_PING(size) >> 1) :				\
	 (1u << (31u - (uint32_t)__builtin_clz((size) - BUF_RING_SPLIT_PING(size)))))

/**
 * @brief Block mode: statically define a buf_ring + buffer with
 * compile-time constraint checks (recommended usage).
 *
 * @param name Variable name.
 * @param ping_size Power of two, >= pong_size.
 * @param pong_size Power of two.
 * @param tail_size Tail T: > 0 and < pong_size.
 * @param align_v 0 or power of two < tail_size.
 */
#define BUF_RING_BLOCK_DEFINE(name, ping_size, pong_size, tail_size, align_v) \
	BUILD_ASSERT(BUF_RING_IS_POW2(ping_size),				\
		     "ping_size must be power of 2");				\
	BUILD_ASSERT(BUF_RING_IS_POW2(pong_size),				\
		     "pong_size must be power of 2");				\
	BUILD_ASSERT((pong_size) <= (ping_size),				\
		     "pong_size must be <= ping_size");				\
	BUILD_ASSERT((tail_size) > 0u, "block mode needs tail > 0");		\
	BUILD_ASSERT((tail_size) < (pong_size),					\
		     "tail must be < pong_size");				\
	BUILD_ASSERT((align_v) == 0u || BUF_RING_IS_POW2(align_v),		\
		     "align must be 0 or power of 2");				\
	BUILD_ASSERT((align_v) == 0u || (align_v) < (tail_size),			\
		     "align must be < tail");					\
	static uint8_t __noinit name##_buf[(ping_size) + (pong_size) + (tail_size)] \
		__aligned((align_v) ? (align_v) : 1u);				\
	static struct buf_ring name = {					\
		.in = { { 0u, 0u }, 0u },					\
		.mem = { name##_buf, name##_buf + (ping_size) },			\
		.pow2_size = { (ping_size), (pong_size) },			\
		.align = (align_v),						\
		.tail = (tail_size),						\
		.out = { { 0u, 0u }, 0u },					\
	}

/**
 * @brief Stream mode: statically define a buf_ring + buffer
 * (T = 0, align = 0) with compile-time constraint checks.
 */
#define BUF_RING_STREAM_DEFINE(name, ping_size, pong_size)			\
	BUILD_ASSERT(BUF_RING_IS_POW2(ping_size),				\
		     "ping_size must be power of 2");				\
	BUILD_ASSERT(BUF_RING_IS_POW2(pong_size),				\
		     "pong_size must be power of 2");				\
	BUILD_ASSERT((pong_size) <= (ping_size),				\
		     "pong_size must be <= ping_size");				\
	static uint8_t __noinit name##_buf[(ping_size) + (pong_size)]		\
		__aligned(1u);							\
	static struct buf_ring name = {					\
		.in = { { 0u, 0u }, 0u },					\
		.mem = { name##_buf, name##_buf + (ping_size) },			\
		.pow2_size = { (ping_size), (pong_size) },			\
		.align = 0u,							\
		.tail = 0u,							\
		.out = { { 0u, 0u }, 0u },					\
	}

/**
 * @brief Stream mode: statically define a buf_ring + buffer, splitting
 * an arbitrary byte size into two power-of-two blocks (largest power
 * of two + largest power-of-two remainder).
 *
 * @param name Variable name.
 * @param size Total buffer size; must be >= 2.
 */
#define BUF_RING_STREAM_SPLIT_DEFINE(name, size)				\
	BUF_RING_STREAM_DEFINE(name, BUF_RING_SPLIT_PING(size),		\
			       BUF_RING_SPLIT_PONG(size))

/**
 * @brief Stream mode: static initializer for an embedded buf_ring over
 * a caller-provided buffer (T = 0, align = 0).
 *
 * @param buf Buffer of ping_size + pong_size bytes.
 * @param ping_size Power of two, >= pong_size.
 * @param pong_size Power of two.
 */
#define BUF_RING_STREAM_INIT(buf, ping_size, pong_size)			\
	{									\
		.in = { { 0u, 0u }, 0u },					\
		.mem = { (buf), (buf) + (ping_size) },				\
		.pow2_size = { (ping_size), (pong_size) },			\
		.align = 0u,							\
		.tail = 0u,							\
		.out = { { 0u, 0u }, 0u },					\
	}
/** @endcond */

#ifdef __cplusplus
}
#endif

/**
 * @}
 */

#endif /* ZEPHYR_INCLUDE_SYS_BUF_RING_H_ */
