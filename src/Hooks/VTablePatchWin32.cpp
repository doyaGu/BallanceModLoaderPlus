#include "Hooks/VTablePatch.h"
#include "Hooks/VTablePatchWin32PageQuery.h"

#include <algorithm>
#include <cassert>
#include <cstdint>
#include <limits>

namespace {
#ifdef BML_TEST
    thread_local const VTablePatchTestHooks *g_TestHooks = nullptr;
#endif

    bool QueryPage(const void *address, BML::Hooks::Win32PageInfo &page) {
#ifdef BML_TEST
        if (g_TestHooks && g_TestHooks->Query) {
            VTablePatchTestRegion injected{};
            bool ok = false;
            if (g_TestHooks->Query(address, injected, ok)) {
                if (!ok)
                    return false;
                page.BaseAddress = injected.Begin;
                page.RegionEnd = injected.End;
                page.AllocationBase = injected.AllocationBase;
                page.State = injected.Committed ? MEM_COMMIT : MEM_RESERVE;
                page.Protect = static_cast<DWORD>(injected.Protection);
                return true;
            }
        }
#endif
        return BML::Hooks::QueryWin32Page(address, page);
    }

    bool ChangeProtection(void *address, std::size_t size, DWORD protection, DWORD &oldProtection) {
#ifdef BML_TEST
        if (g_TestHooks && g_TestHooks->Protect) {
            bool ok = false;
            if (g_TestHooks->Protect(address, size, static_cast<int>(protection), ok)) {
                if (ok) {
                    BML::Hooks::Win32PageInfo page{};
                    oldProtection = QueryPage(address, page) ? page.Protect : PAGE_READONLY;
                }
                return ok;
            }
        }
#endif
        return ::VirtualProtect(address, size, protection, &oldProtection) != FALSE;
    }

    bool IsReadableProtection(DWORD protection) {
        if ((protection & (PAGE_GUARD | PAGE_NOACCESS)) != 0)
            return false;

        switch (protection & 0xff) {
        case PAGE_READONLY:
        case PAGE_READWRITE:
        case PAGE_WRITECOPY:
        case PAGE_EXECUTE_READ:
        case PAGE_EXECUTE_READWRITE:
        case PAGE_EXECUTE_WRITECOPY:
            return true;
        default:
            return false;
        }
    }

    bool IsExecutableProtection(DWORD protection) {
        if ((protection & (PAGE_GUARD | PAGE_NOACCESS)) != 0)
            return false;

        switch (protection & 0xff) {
        case PAGE_EXECUTE:
        case PAGE_EXECUTE_READ:
        case PAGE_EXECUTE_READWRITE:
        case PAGE_EXECUTE_WRITECOPY:
            return true;
        default:
            return false;
        }
    }

    bool IsReadableRange(const void *address, std::size_t size) {
        if (!address || size == 0)
            return false;

        const std::uintptr_t begin = reinterpret_cast<std::uintptr_t>(address);
        if (size > (std::numeric_limits<std::uintptr_t>::max)() - begin)
            return false;
        const std::uintptr_t end = begin + size;

        std::uintptr_t cursor = begin;
        while (cursor < end) {
            BML::Hooks::Win32PageInfo page = {};
            if (!QueryPage(reinterpret_cast<const void *>(cursor), page) ||
                page.State != MEM_COMMIT || !IsReadableProtection(page.Protect)) {
                return false;
            }

            if (page.RegionEnd <= cursor)
                return false;
            cursor = (std::min)(page.RegionEnd, end);
        }

        return true;
    }

    bool IsExecutableAddress(const void *address) {
        if (!address)
            return false;

        BML::Hooks::Win32PageInfo page = {};
        return QueryPage(address, page) &&
               page.State == MEM_COMMIT && IsExecutableProtection(page.Protect);
    }

    bool HasUniformProtection(const void *address, std::size_t size) {
        if (!address || size == 0)
            return false;

        const std::uintptr_t begin = reinterpret_cast<std::uintptr_t>(address);
        if (size > (std::numeric_limits<std::uintptr_t>::max)() - begin)
            return false;
        const std::uintptr_t end = begin + size;

        BML::Hooks::Win32PageInfo first = {};
        if (!QueryPage(address, first) || first.State != MEM_COMMIT ||
            !IsReadableProtection(first.Protect)) {
            return false;
        }

        const void *allocationBase = first.AllocationBase;
        const DWORD protection = first.Protect;
        std::uintptr_t cursor = begin;
        while (cursor < end) {
            BML::Hooks::Win32PageInfo page = {};
            if (!QueryPage(reinterpret_cast<const void *>(cursor), page) ||
                page.State != MEM_COMMIT || page.AllocationBase != allocationBase ||
                page.Protect != protection || !IsReadableProtection(page.Protect)) {
                return false;
            }

            if (page.RegionEnd <= cursor)
                return false;
            cursor = (std::min)(page.RegionEnd, end);
        }

        return true;
    }

    VTablePatchResult MakeResult(VTablePatchError code, std::size_t entryIndex = static_cast<std::size_t>(-1)) {
        VTablePatchResult result;
        result.Code = code;
        result.EntryIndex = entryIndex;
        return result;
    }
}

#ifdef BML_TEST
ScopedVTablePatchTestHooks::ScopedVTablePatchTestHooks(const VTablePatchTestHooks &hooks)
    : m_Previous(g_TestHooks), m_Current(hooks) {
    g_TestHooks = &m_Current;
}

ScopedVTablePatchTestHooks::~ScopedVTablePatchTestHooks() {
    g_TestHooks = m_Previous;
}
#endif

VTablePatch::~VTablePatch() {
    assert(!IsInstalled());
}

VTablePatchResult VTablePatch::Install(void *instance, const Request *requests, std::size_t count) {
    if (IsInstalled())
        return MakeResult(VTablePatchError::AlreadyInstalled);
    if (!requests || count == 0)
        return MakeResult(VTablePatchError::InvalidRequest);
    if (!IsReadableRange(instance, sizeof(void *)))
        return MakeResult(VTablePatchError::InvalidInstance);

    void **vtable = *static_cast<void ***>(instance);
    if (!IsReadableRange(vtable, sizeof(void *)))
        return MakeResult(VTablePatchError::InvalidVTable);

    std::size_t minimumSlot = (std::numeric_limits<std::size_t>::max)();
    std::size_t maximumSlot = 0;
    std::vector<Entry> entries;
    entries.reserve(count);

    for (std::size_t i = 0; i < count; ++i) {
        const Request &request = requests[i];
        if (request.Slot > (std::numeric_limits<std::size_t>::max)() / sizeof(void *))
            return MakeResult(VTablePatchError::InvalidSlot, i);
        if (!request.Replacement)
            return MakeResult(VTablePatchError::InvalidReplacement, i);
        if (!IsExecutableAddress(request.Replacement))
            return MakeResult(VTablePatchError::NonExecutableReplacement, i);

        for (std::size_t j = 0; j < i; ++j) {
            if (requests[j].Slot == request.Slot)
                return MakeResult(VTablePatchError::DuplicateSlot, i);
        }

        minimumSlot = (std::min)(minimumSlot, request.Slot);
        maximumSlot = (std::max)(maximumSlot, request.Slot);
    }

    if (maximumSlot == (std::numeric_limits<std::size_t>::max)())
        return MakeResult(VTablePatchError::InvalidSlot);
    const std::size_t regionSlots = maximumSlot - minimumSlot + 1;
    if (regionSlots > (std::numeric_limits<std::size_t>::max)() / sizeof(void *))
        return MakeResult(VTablePatchError::InvalidSlot);

    const std::uintptr_t vtableAddress = reinterpret_cast<std::uintptr_t>(vtable);
    const std::size_t regionOffset = minimumSlot * sizeof(void *);
    if (regionOffset > (std::numeric_limits<std::uintptr_t>::max)() - vtableAddress)
        return MakeResult(VTablePatchError::InvalidSlot);

    void *region = reinterpret_cast<void *>(vtableAddress + regionOffset);
    const std::size_t regionSize = regionSlots * sizeof(void *);
    if (!IsReadableRange(region, regionSize))
        return MakeResult(VTablePatchError::InvalidVTable);
    if (!HasUniformProtection(region, regionSize))
        return MakeResult(VTablePatchError::UnsupportedProtectionLayout);

    for (std::size_t i = 0; i < count; ++i) {
        void *original = vtable[requests[i].Slot];
        if (!original)
            return MakeResult(VTablePatchError::InvalidOriginal, i);
        if (!IsExecutableAddress(original))
            return MakeResult(VTablePatchError::NonExecutableOriginal, i);
        entries.push_back({requests[i].Slot, original, requests[i].Replacement});
    }

    DWORD originalProtection = 0;
    if (!ChangeProtection(region, regionSize, PAGE_EXECUTE_READWRITE, originalProtection))
        return MakeResult(VTablePatchError::ProtectionChangeFailed);

    for (std::size_t i = 0; i < entries.size(); ++i) {
        if (vtable[entries[i].Slot] != entries[i].Original) {
            DWORD ignored = 0;
            const bool restored = ChangeProtection(region, regionSize, originalProtection, ignored);
            return MakeResult(restored ? VTablePatchError::SlotChanged :
                                         VTablePatchError::ProtectionRestoreFailed,
                              i);
        }
    }

    for (const Entry &entry : entries)
        vtable[entry.Slot] = entry.Replacement;

    DWORD writableProtection = 0;
    if (!ChangeProtection(region, regionSize, originalProtection, writableProtection)) {
        for (const Entry &entry : entries)
            vtable[entry.Slot] = entry.Original;
        (void)ChangeProtection(region, regionSize, originalProtection, writableProtection);
        return MakeResult(VTablePatchError::ProtectionRestoreFailed);
    }

    m_VTable = vtable;
    m_Region = region;
    m_RegionSize = regionSize;
    m_Entries = std::move(entries);
    return {};
}

VTablePatchResult VTablePatch::Remove() {
    if (!IsInstalled())
        return {};
    if (!IsReadableRange(m_Region, m_RegionSize))
        return MakeResult(VTablePatchError::InvalidVTable);
    if (!HasUniformProtection(m_Region, m_RegionSize))
        return MakeResult(VTablePatchError::UnsupportedProtectionLayout);

    std::size_t firstConflict = static_cast<std::size_t>(-1);
    bool hasOwnedSlot = false;
    for (std::size_t i = 0; i < m_Entries.size(); ++i) {
        if (m_VTable[m_Entries[i].Slot] == m_Entries[i].Replacement) {
            hasOwnedSlot = true;
        } else if (firstConflict == static_cast<std::size_t>(-1)) {
            firstConflict = i;
        }
    }

    if (!hasOwnedSlot) {
        Clear();
        return MakeResult(VTablePatchError::OwnershipLost, firstConflict);
    }

    DWORD originalProtection = 0;
    if (!ChangeProtection(m_Region, m_RegionSize, PAGE_EXECUTE_READWRITE, originalProtection))
        return MakeResult(VTablePatchError::ProtectionChangeFailed);

    for (std::size_t i = 0; i < m_Entries.size(); ++i) {
        const Entry &entry = m_Entries[i];
        if (m_VTable[entry.Slot] == entry.Replacement) {
            m_VTable[entry.Slot] = entry.Original;
        } else if (firstConflict == static_cast<std::size_t>(-1)) {
            firstConflict = i;
        }
    }

    DWORD writableProtection = 0;
    const bool restored = ChangeProtection(m_Region, m_RegionSize, originalProtection, writableProtection);
    Clear();
    if (!restored)
        return MakeResult(VTablePatchError::ProtectionRestoreFailed);
    if (firstConflict != static_cast<std::size_t>(-1))
        return MakeResult(VTablePatchError::OwnershipLost, firstConflict);
    return {};
}

void *VTablePatch::GetOriginal(std::size_t slot) const {
    for (const Entry &entry : m_Entries) {
        if (entry.Slot == slot)
            return entry.Original;
    }
    return nullptr;
}

const char *VTablePatch::GetErrorName(VTablePatchError error) {
    switch (error) {
    case VTablePatchError::None: return "none";
    case VTablePatchError::AlreadyInstalled: return "already installed";
    case VTablePatchError::InvalidRequest: return "invalid request";
    case VTablePatchError::InvalidInstance: return "invalid instance";
    case VTablePatchError::InvalidVTable: return "invalid vtable";
    case VTablePatchError::InvalidSlot: return "invalid slot";
    case VTablePatchError::DuplicateSlot: return "duplicate slot";
    case VTablePatchError::InvalidOriginal: return "invalid original function";
    case VTablePatchError::InvalidReplacement: return "invalid replacement function";
    case VTablePatchError::NonExecutableOriginal: return "original function is not executable";
    case VTablePatchError::NonExecutableReplacement: return "replacement function is not executable";
    case VTablePatchError::UnsupportedProtectionLayout: return "unsupported protection layout";
    case VTablePatchError::ProtectionChangeFailed: return "failed to change memory protection";
    case VTablePatchError::SlotChanged: return "vtable slot changed during installation";
    case VTablePatchError::ProtectionRestoreFailed: return "failed to restore memory protection";
    case VTablePatchError::OwnershipLost: return "vtable slot ownership changed";
    }
    return "unknown";
}

void VTablePatch::Clear() {
    m_VTable = nullptr;
    m_Region = nullptr;
    m_RegionSize = 0;
    m_Entries.clear();
}
