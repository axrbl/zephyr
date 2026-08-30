/*
 * Copyright (c) 2026
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/**
 * @file
 * @brief buf_ring out-of-line core (CONFIG_BUF_RING_OUTOFLINE).
 *
 * Including the header with BUF_RING_INLINE emptied turns every hot
 * path into a regular external function defined here; user TUs build
 * with CONFIG_BUF_RING_OUTOFLINE and see declarations only. This
 * shrinks code size at >= 4 call sites (measured); the cost is a call
 * per operation on hot paths.
 */
#include <zephyr/toolchain.h>
#include <zephyr/sys/util.h>
#include <zephyr/sys/__assert.h>
#include <stdint.h>
#include <string.h>

	/* This file is the definition TU: take the definition branch of the
	 * header (even with CONFIG_BUF_RING_OUTOFLINE) and empty
	 * BUF_RING_INLINE to emit external symbols.
	 */
#define BUF_RING_CORE 1
#undef BUF_RING_INLINE
#define BUF_RING_INLINE
#include <zephyr/sys/buf_ring.h>
