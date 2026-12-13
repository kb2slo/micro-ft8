#pragma once

// mem_watch.h -- the sidekick's failed allocations, counted, and what it does about them
// (docs/architecture/sidekick.md, Tasks and cores).
//
// The heap is sampled once a second (heap_low_check(), main.c), which shows it low but not failing. ESP-IDF
// calls a hook on every allocation that fails, whoever asked: lwIP, the web server, the WiFi driver, whose
// buffers come from the same heap. Counting those tells "low" from "out", with no threshold to choose. While
// they fail, the closed connections that still hold bytes are reset (mem_relief.h), since nothing else gives
// their memory back in under minutes.

#include <stddef.h>
#include <stdint.h>

// Once, first in app_main, so every later failure is counted.
void mem_watch_start(void);

// From the main loop, once a second: if allocations failed since the last call, resets the connections
// mem_relief_sheds() names (net_health_shed()), and when that starts an episode writes
// `SK no mem <n> last <bytes> caps <hex> dma <free>/<largest> shed <n>` into the event ring: the failures in
// that second, the last one's size and capabilities (MALLOC_CAP_*), the DMA-capable heap as it then was, and
// the connections reset.
void mem_watch_tick(void);

// Failed allocations since boot, and the last one's size in bytes and capabilities. Two tasks failing in the
// same instant can count as one.
uint32_t mem_watch_fails(void);
uint32_t mem_watch_fail_size(void);
uint32_t mem_watch_fail_caps(void);

// `afail=<n> asize=<bytes> acaps=<hex> shed=<n>`, for the alive line: the three above and the connections reset
// since boot.
void mem_watch_str(char *out, size_t cap);
