/*
 * Copyright (c) 2025 Måns Ansgariusson <mansgariusson@gmail.com>
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/**
 * @file
 * @brief Header-file for fixed size circular queue
 * @ingroup sys_ringq_apis
 */

#ifndef ZEPHYR_INCLUDE_SYS_RINGQ_H_
#define ZEPHYR_INCLUDE_SYS_RINGQ_H_

#include <zephyr/sys/buf_ring.h>
#include <string.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @defgroup sys_ringq_apis Ring queue
 * @ingroup datastructure_apis
 * @brief Fixed size circular queue
 * @{
 */

/**
 * @brief An opaque structure representing a ringq queue
 */
struct sys_ringq {
	/** @cond INTERNAL_HIDDEN */
	struct buf_ring br;
	uint32_t item_size;
	/** @endcond */
};

/** @cond INTERNAL_HIDDEN */

/*
 * Split a byte size into two power-of-two stream-mode blocks
 * (ping = largest power of two, pong = largest power-of-two
 * remainder). Constant-expression safe: the clz of a zero remainder
 * is guarded by a ternary so the unselected branch is not evaluated.
 * A size that is not the sum of two powers of two leaves a small
 * split waste (<= pong - 1 bytes).
 */
#define SYS_RINGQ_PING(size) (1u << (31u - (uint32_t)__builtin_clz(size)))
#define SYS_RINGQ_PONG(size)						\
	((size) == SYS_RINGQ_PING(size) ?				\
	 (SYS_RINGQ_PING(size) >> 1) :					\
	 (1u << (31u - (uint32_t)__builtin_clz((size) - SYS_RINGQ_PING(size)))))

#define SYS_RINGQ_INIT(buf, item_sz, item_capacity)				\
{										\
	.br = BUF_RING_STREAM_INIT((buf),					\
		SYS_RINGQ_PING((item_sz) * (item_capacity)),			\
		SYS_RINGQ_PONG((item_sz) * (item_capacity))),			\
	.item_size = (item_sz),							\
}

/** @endcond */

/**
 * @brief Define and initialize a ring queue.
 *
 * This macro establishes a sys_ringq queue of a fixed size.
 *
 * @param name Name of the ringq instance.
 * @param item_size Size of each ringq element (in bytes).
 * @param item_capacity capacity (in number of elements).
 *
 * @note The storage is backed by a buf_ring in stream mode, split into
 * two power-of-two blocks. If item_size * item_capacity is not the sum
 * of two powers of two, the effective capacity is reduced by up to one
 * element.
 */
#define SYS_RINGQ_DEFINE(name, item_size, item_capacity)					\
	static uint8_t __noinit CONCAT(_ringq_data_, name)[(item_size) * (item_capacity)];	\
	struct sys_ringq name = SYS_RINGQ_INIT(CONCAT(_ringq_data_, name), (item_size),		\
					       (item_capacity))

/**
 * @brief Initialize a ringq queue.
 *
 * This routine initializes a ringq queue.
 *
 * @param ringq Address of sys_ringq struct.
 * @param data ringq sys_ringq data area.
 * @param data_size Size of the ringq data area (in bytes).
 * @param item_size Size of each ringq element (in bytes).
 *
 * @note data_size should be a multiple of item_size. If not, it will be adjusted to the nearest
 * lower multiple of item_size.
 */
static inline void sys_ringq_init(struct sys_ringq *ringq, uint8_t *data, size_t data_size,
				size_t item_size)
{
	__ASSERT(data != NULL, "Data buffer should not be NULL");
	__ASSERT(item_size > 0, "item_size should be greater than 0");

	/* Adjust data size to be a multiple of item size */
	data_size = (data_size / item_size) * item_size;
	__ASSERT(data_size > 0, "data_size should be a multiple of item_size and greater than 0");
	__ASSERT(data_size >= 2, "data_size should be at least 2 bytes");

	ringq->item_size = item_size;
	buf_ring_split_init(&ringq->br, data, data_size);
}

/**
 * @brief Reset ringq queue state to its initial state.
 *
 * @param ringq Address of sys_ringq struct.
 */
static inline void sys_ringq_reset(struct sys_ringq *ringq)
{
	struct buf_ring *br = &ringq->br;

	buf_ring_init(br, br->mem[BUF_RING_PING],
		      br->pow2_size[BUF_RING_PING], br->pow2_size[BUF_RING_PONG],
		      0, 0);
}

/**
 * @brief Determine if a sys_ringq is empty.
 *
 * @param ringq Address of sys_ringq struct.
 *
 * @return true if the sys_ringq is empty, else false.
 */
static inline bool sys_ringq_empty(const struct sys_ringq *ringq)
{
	return buf_ring_size_get(&ringq->br) == 0u;
}

/**
 * @brief Determine if a sys_ringq is full.
 *
 * @param ringq Address of sys_ringq struct.
 *
 * @return true if the sys_ringq is full, else false.
 */
static inline bool sys_ringq_full(const struct sys_ringq *ringq)
{
	return buf_ring_space_get(&ringq->br) == 0u;
}

/**
 * @brief Determine free space in a ringq queue.
 *
 * @param ringq Address of ringq queue.
 *
 * @return ringq queue free space in number of elements.
 */
static inline size_t sys_ringq_space(const struct sys_ringq *ringq)
{
	return buf_ring_space_get(&ringq->br) / ringq->item_size;
}

/**
 * @brief Return ringq queue capacity.
 *
 * @param ringq Address of sys_ringq struct.
 *
 * @return sys_ringq capacity in number of elements.
 */
static inline size_t sys_ringq_capacity(const struct sys_ringq *ringq)
{
	return buf_ring_capacity_get(&ringq->br) / ringq->item_size;
}

/**
 * @brief Determine size of available data in a ringq queue.
 *
 * @param ringq Address of sys_ringq struct.
 *
 * @return sys_ringq size in number of elements.
 */
static inline size_t sys_ringq_size(const struct sys_ringq *ringq)
{
	return buf_ring_size_get(&ringq->br) / ringq->item_size;
}

/**
 * @brief Write (copy) data to a ringq queue.
 *
 * This routine writes data to a ringq queue @a queue.
 *
 * @param ringq Address of sys_ringq queue.
 * @param element Address of item.
 *
 * @retval 0 if successful, -ENOSPC if there is no space in the ringq.
 */
static inline int sys_ringq_put(struct sys_ringq *ringq, const void *element)
{
	uint8_t *d1, *d2;
	uint32_t s1, s2, n;

	n = buf_ring_put_claim(&ringq->br, ringq->item_size, &d1, &s1, &d2, &s2);
	if (n == 0u) {
		return -ENOSPC;
	}
	/* The item may straddle the wrap point (two segments). */
	memcpy(d1, element, s1);
	if (n == 2u) {
		memcpy(d2, (const uint8_t *)element + s1, s2);
	}
	buf_ring_put_finish(&ringq->br, s1 + s2);
	return 0;
}

/**
 * @brief Read data from a sys_ringq queue.
 *
 * This routine reads data from a ringq queue @a buf.
 *
 * @param ringq Address of the sys_ringq struct.
 * @param element Address of the output buffer.
 *
 * @retval 0 if successful, -ENODATA if the ringq is empty.
 */
static inline int sys_ringq_get(struct sys_ringq *ringq, void *element)
{
	struct buf_ring *br = &ringq->br;
	uint8_t *d;
	uint32_t avail = buf_ring_read(br, &d);
	uint32_t n;

	if (avail == 0u) {
		return -ENODATA;
	}
	/* The item may straddle the wrap point (second segment starts at
	 * the buffer base).
	 */
	n = MIN(avail, ringq->item_size);
	memcpy(element, d, n);
	if (n < ringq->item_size) {
		memcpy((uint8_t *)element + n, br->mem[BUF_RING_PING],
		       ringq->item_size - n);
	}
	buf_ring_get_finish(br, ringq->item_size);
	return 0;
}

/**
 * @brief Peek first element from a sys_ringq queue.
 *
 * @param ringq Address of sys_ringq struct.
 * @param data Address of the output buffer.
 *
 * @retval 0 if successful, -ENODATA if the ringq is empty.
 */
static inline int sys_ringq_peek(struct sys_ringq *ringq, void *data)
{
	struct buf_ring *br = &ringq->br;
	uint8_t *d;
	uint32_t avail = buf_ring_read(br, &d);
	uint32_t n;

	if (avail == 0u) {
		return -ENODATA;
	}
	n = MIN(avail, ringq->item_size);
	memcpy(data, d, n);
	if (n < ringq->item_size) {
		memcpy((uint8_t *)data + n, br->mem[BUF_RING_PING],
		       ringq->item_size - n);
	}
	return 0;
}

/**
 * @}
 */

#ifdef __cplusplus
}
#endif

#endif /* ZEPHYR_INCLUDE_SYS_RINGQ_H_ */
