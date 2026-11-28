#include "plat/keys.h"

typedef struct ScancodeName {
    PlatScancode code;
    const char  *name;
} ScancodeName;

static const ScancodeName g_names[] = {
#define PLAT_SCANCODE_NAME(name, usage) { PLAT_SCANCODE_##name, #name },
    PLAT_SCANCODE_LIST(PLAT_SCANCODE_NAME)
#undef PLAT_SCANCODE_NAME
};

const char *plat_scancode_name(PlatScancode sc)
{
    /* Names are only needed for diagnostics and key-binding UIs, so a
     * linear search over ~110 entries is fine. */
    size_t i;
    for (i = 0; i < CORE_ARRAY_COUNT(g_names); i++) {
        if (g_names[i].code == sc) {
            return g_names[i].name;
        }
    }
    return "UNKNOWN";
}
