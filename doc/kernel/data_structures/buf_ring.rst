.. _buf_ring:

buf_ring: Ping-Pong Block/Stream Ring Buffer
############################################

A :dfn:`buf_ring` is a division-free ring buffer whose block writes never
split across the end of the buffer. It provides two usage models on a
single implementation:

* **Block mode** (tail size T > 0): the writer claims a contiguous area
  with :c:func:`buf_ring_alloc` and commits with :c:func:`buf_ring_commit`.
  A claim never splits, at the cost of a static, predictable tail waste.
  Optional alignment rounds every commit/release up to the configured
  alignment. Typical use: frames/packets and fixed-size element queues
  (a replacement for ``ring_q`` style usage).
* **Stream mode** (T = 0, align = 0): raw byte stream with no tail waste.
  A single put/get may span the wrap point and is split into up to two
  physical segments by :c:func:`buf_ring_put_claim`.

.. contents::
    :local:
    :depth: 2

Concepts
********

Physical layout (single contiguous memory region, big block first):

.. code-block:: none

    |---- ping: 2^n ----|---- pong: 2^m ----|---- tail: T ----|

Cursors use one offset per block plus a ping-pong counter. No division
or modulo is used anywhere in the fast paths; block ownership is
selected by the LSB of the counter, in-block addressing by the stored
offset. Crossing a block boundary accumulates the overflow into the
next block (the "mirror/skip" area), which is what guarantees that a
block-mode claim is always physically contiguous.

Concurrency contract: single producer + single consumer, each side
touches only its own cursor, usable lock free on single core; on SMP
provide external synchronization/memory ordering (e.g. a kernel
semaphore signaling data availability). Cross-core lock-free operation
is not supported yet.

Constraints: ``align < T < 2^m <= 2^n``, both blocks power of two, the
buffer base aligned to ``align``; stream mode requires ``T = 0`` and
``align = 0``.

Usage
*****

Static definition (compile-time constraint checked, recommended):

.. code-block:: c

    BUF_RING_BLOCK_DEFINE(rx_frames, 256, 128, 64, 4);
    BUF_RING_STREAM_DEFINE(rx_stream, 128, 128);

Or dynamically with :c:func:`buf_ring_init`.

Block mode:

.. code-block:: c

    uint8_t *data;

    if (buf_ring_alloc(&rx_frames, 32, &data) == 32) {
            /* fill data[0..32), then */
            buf_ring_commit(&rx_frames, 32);
    }

    uint32_t avail = buf_ring_read(&rx_frames, &data);
    /* consume data[0..avail) according to the frame protocol, then */
    buf_ring_release(&rx_frames, consumed);

Stream mode:

.. code-block:: c

    uint8_t *d1, *d2;
    uint32_t s1, s2;

    uint32_t n = buf_ring_put_claim(&rx_stream, len, &d1, &s1, &d2, &s2);
    /* fill d1[0..s1) (and d2[0..s2) when n == 2), then */
    buf_ring_put_finish(&rx_stream, s1 + s2);

    uint32_t avail = buf_ring_read(&rx_stream, &d1);
    /* consume d1[0..avail), then */
    buf_ring_get_finish(&rx_stream, consumed);

Code size tuning: hot paths are always-inline by default;
:kconfig:option:`CONFIG_BUF_RING_OUTOFLINE` builds the core out-of-line
(smaller at >= 4 call sites). :kconfig:option:`CONFIG_BUF_RING_CACHELINE_PAD`
separates put/get cursors by cache line (size from
:kconfig:option:`CONFIG_DCACHE_LINE_SIZE`, 32 when no d-cache).
:kconfig:option:`CONFIG_BUF_RING_IDX32` selects 32-bit storage fields
(recommended; 16-bit storage saves a few bytes of RAM but measurably
regresses performance and code size).

Comparison with ring_buf
************************

* Block writes never split (no two-segment claim handling, no skip
  entries); ``ring_buf`` claims split at the wrap point.
* Fixed-size element queues (``ring_q`` style) are a direct block-mode
  use case with alignment support.
* Stream mode matches ``ring_buf`` byte stream semantics; a put/get
  spanning the wrap point is split into up to two segments.
* buf_ring requires power-of-two block sizes: an arbitrary buffer size
  is split into the largest power of two plus the largest power-of-two
  remainder (the leftover tail is wasted in block mode only).

API Reference
*************

.. doxygengroup:: buf_ring_apis
