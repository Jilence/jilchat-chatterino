# Animated emote pipeline

How animated images are decoded and played, and why. Written for the
performance pass after the `20261212-132307-quick` baseline.

## What the baseline showed

Under 100 % animated 7TV emotes (5 tabs, 100 msg/s, visible) the client used
~256 % CPU, ~656 MiB working set and ~621 threads. The raw samples show the
thread count jumping from ~47 to ~600 within one second of the load starting,
staying there for the whole load phase and dropping back to ~45 within a
second of it ending: the threads belong to work that runs continuously while
messages arrive, not to a leak.

Root causes:

1. **Per-decoder codec threads.** 7TV images are requested as AVIF. The
   kimageformats AVIF handler set `avifDecoder::maxThreads` to
   `QThread::idealThreadCount()` (16 on the benchmark machine). libavif opens
   one dav1d context for the color planes and one for alpha, each starting
   that many worker threads, and uses the same count for YUV→RGB conversion.
   Decoding ran in network callbacks on the global thread pool (16 threads),
   so up to 16 images were decoded at once: 16 × 2 × 16 ≈ 512 extra threads.
   For a 32×32 AV1 frame (a single tile) these threads have nothing to share;
   they cost creation, stacks, per-thread scratch buffers and context switches
   (12-15k/s in the baseline versus ~2k/s with static emotes).
2. **Decoding frames nobody sees.** Every animated image was decoded
   completely when first shown. The 498 animated emotes of the benchmark's 7TV
   set have 85 frames on average (up to 762). At 100 msg/s a message is on
   screen for well under a second, so most decoded frames were never shown.
3. **Eviction thrash.** Fully decoded, those 498 emotes need ~200 MiB at 1x.
   The decoded-frame budget is 128 MiB, so least recently used animations
   were evicted and decoded again (completely, with 32 threads) shortly after.

## Design

### Bounded decoding

* `cmake/AVIF.cmake` compiles a copy of the kimageformats AVIF handler with
  `maxThreads = 1` (the submodule stays untouched; configuring fails if the
  patched line changes upstream). Parallelism comes from decoding different
  images at the same time instead.
* All image decoding runs on one dedicated `ImageDecoder` thread pool with
  `clamp(idealThreadCount / 4, 2, 4)` threads. Network callbacks only hand the
  data over. Requests for images that were unloaded before their turn are
  dropped.
* Concurrent requests for the same image were already deduplicated by
  `Image::fromUrl` (one `Image` per URL/scale) and `Image::load()`.

### Streamed animations (`AnimationStream` in `src/messages/Image.cpp`)

* Static images are decoded completely, as before.
* For animated images only the first ~300 ms (at most 8 frames) are decoded
  up front, so the emote appears as soon as possible. The decoder is kept.
* When an animation is painted and less than 400 ms of decoded frames are
  left ahead of the playback position, the next batch (≤ 1 s, ≤ 24 frames) is
  decoded on the pool. Only painted animations ask for frames, so hidden tabs
  and messages scrolled out of view cause no decoding.
* Once every frame is decoded the decoder is closed and the animation loops
  from memory, exactly like a fully decoded one.
* All occurrences of an emote share one `Image`, one stream and one copy of
  every frame.
* Timing: frames keep their own durations. If the playback gets ahead of the
  decoder (the image wasn't shown for a while, or the pool is busy), the last
  decoded frame is held instead of skipping frames; playback resumes with the
  next frame.
* Open decoders (an AV1 decoder keeps reference frames and scratch buffers)
  are limited to the 32 most recently shown animations, and closed after 10 s
  without being painted. A closed decoder is reopened from the kept encoded
  data and skips the frames already decoded.

### Refreshing views

A loaded image used to force a relayout of every chat view (and bump the
layout generation, so every hidden view relaid all its messages when shown
again). Animated images are painted on top of the message buffers on every
paint, so when an animated image keeps the size it was laid out with, a
repaint is enough. Static images and size changes still relayout.

## Tests

`tests/src/Image.cpp`: frame timing of streamed animations, decoding ahead,
holding instead of skipping, reopening a released decoder, the decoder limit
and the decode pool size.
