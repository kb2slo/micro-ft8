// What the sidekick lets go of when an allocation fails (mem_relief.h).

#include "mem_relief.h"

bool mem_relief_sheds(const mem_relief_conn_t *c)
{
    return c->closing && !c->owned && c->has_data && c->retries > 0;
}

uint32_t mem_relief_sample(mem_relief_t *m, uint32_t fails, bool *began)
{
    // Unsigned, so a count that wrapped since still gives the difference.
    const uint32_t fresh = fails - m->seen;
    *began = fresh > 0 && m->left == 0;
    if (fresh > 0) {
        m->left = MEM_RELIEF_QUIET_SAMPLES;
    } else if (m->left > 0) {
        m->left--;
    }
    m->seen = fails;
    return fresh;
}
