// Little helpers for patching MKKE.exe in memory.
#pragma once
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdint.h>

namespace patch {

// Swap the pointer at `address` (an import slot, a native table entry, a
// vtable entry...) for `replacement`. Returns what was there, null on failure.
inline void *ReplacePointer(uint32_t address, void *replacement)
{
    void **slot = reinterpret_cast<void **>(address);
    DWORD old_protect;
    if (!VirtualProtect(slot, sizeof(void *), PAGE_READWRITE, &old_protect))
        return nullptr;
    void *original = *slot;
    *slot = replacement;
    VirtualProtect(slot, sizeof(void *), old_protect, &old_protect);
    return original;
}

// Same for entry `index` of a COM object's vtable (so every object of that
// class). Returns null if it's already ours.
inline void *ReplaceVtableEntry(void *object, int index, void *replacement)
{
    void **vtable = *reinterpret_cast<void ***>(object);
    if (vtable[index] == replacement)
        return nullptr;
    return ReplacePointer(reinterpret_cast<uint32_t>(&vtable[index]), replacement);
}

// Point the `call` at `call_at` somewhere else, only if it calls `expected` now.
inline bool RedirectCall(uint32_t call_at, uint32_t expected, void *replacement)
{
    uint8_t *code = reinterpret_cast<uint8_t *>(call_at);
    if (code[0] != 0xE8 || call_at + 5 + *reinterpret_cast<int32_t *>(code + 1) != expected)
        return false;
    DWORD old_protect;
    if (!VirtualProtect(code, 5, PAGE_EXECUTE_READWRITE, &old_protect))
        return false;
    *reinterpret_cast<int32_t *>(code + 1) = static_cast<int32_t>(reinterpret_cast<uint32_t>(replacement) - (call_at + 5));
    VirtualProtect(code, 5, old_protect, &old_protect);
    FlushInstructionCache(GetCurrentProcess(), code, 5);
    return true;
}

}  // namespace patch
