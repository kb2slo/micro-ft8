// The sidekick's failed allocations, counted, and what it does about them (mem_watch.h).

#include <inttypes.h>
#include <stdbool.h>
#include <stdio.h>

#include "esp_attr.h"
#include "esp_heap_caps.h"
#include "esp_log.h"

#include "host_link.h"
#include "mem_relief.h"
#include "mem_watch.h"
#include "net_health.h"

static const char *TAG = "mem_watch";

// Written by the hook, on whichever task's allocation failed; read by the main loop and the config reply.
// Each is one 32-bit write, so a reader never sees half of one.
static volatile uint32_t s_fails;
static volatile uint32_t s_last_size;
static volatile uint32_t s_last_caps;

// ESP-IDF's hook for an allocation that failed (heap_caps_register_failed_alloc_callback()). It runs inside
// the allocator, on the task that asked, which may be the WiFi driver's: it only notes, and acts on nothing.
// In RAM, as the allocator is, so it can run while the flash cache is off. `function_name` is the heap's own
// function, not who asked.
static void IRAM_ATTR on_alloc_failed(size_t size, uint32_t caps, const char *function_name)
{
    (void)function_name;
    s_last_size = (uint32_t)size;
    s_last_caps = caps;
    s_fails = s_fails + 1;
}

void mem_watch_start(void)
{
    if (heap_caps_register_failed_alloc_callback(on_alloc_failed) != ESP_OK) {
        ESP_LOGE(TAG, "failed allocations are not counted");
    }
}

void mem_watch_tick(void)
{
    static mem_relief_t relief;
    bool began = false;
    const uint32_t fresh = mem_relief_sample(&relief, s_fails, &began);
    if (fresh == 0) {
        return;
    }
    // Read before the shed, which frees some: this is the heap the allocation failed in.
    const size_t dma_free = heap_caps_get_free_size(MALLOC_CAP_DMA);
    const size_t dma_largest = heap_caps_get_largest_free_block(MALLOC_CAP_DMA);
    const uint32_t shed = net_health_shed();
    if (began) {
        // A log line holds PORTA_EVENT_TEXT_MAX (64) and host_link_log() cuts it there.
        char line[128];
        snprintf(line, sizeof(line), "SK no mem %" PRIu32 " last %" PRIu32 " caps %" PRIx32 " dma %u/%u shed %" PRIu32,
                 fresh, s_last_size, s_last_caps, (unsigned)dma_free, (unsigned)dma_largest, shed);
        host_link_log(line);
    }
}

uint32_t mem_watch_fails(void)
{
    return s_fails;
}

uint32_t mem_watch_fail_size(void)
{
    return s_last_size;
}

uint32_t mem_watch_fail_caps(void)
{
    return s_last_caps;
}

void mem_watch_str(char *out, size_t cap)
{
    snprintf(out, cap, "afail=%" PRIu32 " asize=%" PRIu32 " acaps=%" PRIx32 " shed=%" PRIu32, s_fails, s_last_size,
             s_last_caps, net_health_shed_total());
}
