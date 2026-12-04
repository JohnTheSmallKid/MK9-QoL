#include "script.h"

namespace script {

// List of native modules: {u16 id, ..., +4 count, +8 table}.
static const uint32_t NATIVE_MODULES = 0x00DF5D88;
static const int NATIVE_MODULE_COUNT = 253;

uint32_t *NativeEntry(uint16_t module, int index)
{
    for (int i = 0; i < NATIVE_MODULE_COUNT; ++i) {
        uint32_t m = Read32(NATIVE_MODULES + 4 * i);
        if (!m || *reinterpret_cast<uint16_t *>(m) != module)
            continue;
        if (index < 1 || static_cast<uint32_t>(index) > Read32(m + 4))
            return nullptr;
        return reinterpret_cast<uint32_t *>(Read32(m + 8) + 4 * (index - 1));
    }
    return nullptr;
}

}  // namespace script
