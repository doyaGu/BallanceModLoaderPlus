#ifndef BML_HOOKS_VTABLE_PATCH_WIN32_PAGE_QUERY_H
#define BML_HOOKS_VTABLE_PATCH_WIN32_PAGE_QUERY_H

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <Windows.h>

#include <cstdint>
#include <limits>

namespace BML::Hooks {

struct Win32PageInfo {
    std::uintptr_t BaseAddress = 0;
    std::uintptr_t RegionEnd = 0; // Overflow-checked BaseAddress + RegionSize
    const void *AllocationBase = nullptr;
    DWORD State = 0;
    DWORD Protect = 0;
};

// Shared low-level Win32 page query used by VTablePatchWin32 and the Windows
// branch of VTablePatchSdl. Upper layers remain responsible for checking
// committed state, protection bits, whole-range coverage, and AllocationBase.
inline bool QueryWin32Page(const void *address, Win32PageInfo &out) {
    out = {};
    if (!address)
        return false;

    MEMORY_BASIC_INFORMATION info = {};
    if (::VirtualQuery(address, &info, sizeof(info)) == 0)
        return false;

    const std::uintptr_t begin = reinterpret_cast<std::uintptr_t>(info.BaseAddress);
    if (info.RegionSize > (std::numeric_limits<std::uintptr_t>::max)() - begin)
        return false;

    out.BaseAddress = begin;
    out.RegionEnd = begin + info.RegionSize;
    out.AllocationBase = info.AllocationBase;
    out.State = info.State;
    out.Protect = info.Protect;
    return true;
}

} // namespace BML::Hooks
#endif // defined(_WIN32)

#endif // BML_HOOKS_VTABLE_PATCH_WIN32_PAGE_QUERY_H
