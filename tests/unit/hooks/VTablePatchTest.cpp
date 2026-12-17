#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <Windows.h>

#include "Hooks/VTablePatch.h"

#include <gtest/gtest.h>

namespace {
    volatile LONG FunctionMarker = 0;

    __declspec(noinline) void OriginalFirst() { FunctionMarker = 1; }
    __declspec(noinline) void OriginalSecond() { FunctionMarker = 2; }
    __declspec(noinline) void ReplacementFirst() { FunctionMarker = 3; }
    __declspec(noinline) void ReplacementSecond() { FunctionMarker = 4; }
    __declspec(noinline) void ThirdPartyReplacement() { FunctionMarker = 5; }

    void *FunctionAddress(void (*function)()) {
        return reinterpret_cast<void *>(function);
    }

    class VTablePage {
    public:
        VTablePage() {
            SYSTEM_INFO systemInfo = {};
            ::GetSystemInfo(&systemInfo);
            m_Size = systemInfo.dwPageSize;
            m_Slots = static_cast<void **>(::VirtualAlloc(
                nullptr, m_Size, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
        }

        ~VTablePage() {
            if (m_Slots)
                ::VirtualFree(m_Slots, 0, MEM_RELEASE);
        }

        bool Protect(DWORD protection) {
            DWORD oldProtection = 0;
            return m_Slots && ::VirtualProtect(m_Slots, m_Size, protection, &oldProtection) != FALSE;
        }

        void **Slots() const { return m_Slots; }

    private:
        void **m_Slots = nullptr;
        std::size_t m_Size = 0;
    };

    struct FakeInstance {
        void **VTable;
    };
}

TEST(VTablePatchTest, InstallsAndRemovesWholePatch) {
    VTablePage page;
    ASSERT_NE(page.Slots(), nullptr);
    page.Slots()[0] = FunctionAddress(&OriginalFirst);
    page.Slots()[2] = FunctionAddress(&OriginalSecond);
    ASSERT_TRUE(page.Protect(PAGE_READONLY));
    FakeInstance instance = {page.Slots()};

    const VTablePatch::Request requests[] = {
        {0, FunctionAddress(&ReplacementFirst)},
        {2, FunctionAddress(&ReplacementSecond)},
    };
    VTablePatch patch;

    const VTablePatchResult installed = patch.Install(&instance, requests, 2);
    ASSERT_TRUE(installed);
    EXPECT_TRUE(patch.IsInstalled());
    EXPECT_EQ(page.Slots()[0], FunctionAddress(&ReplacementFirst));
    EXPECT_EQ(page.Slots()[2], FunctionAddress(&ReplacementSecond));
    EXPECT_EQ(patch.GetOriginal(0), FunctionAddress(&OriginalFirst));
    EXPECT_EQ(patch.GetOriginal(2), FunctionAddress(&OriginalSecond));

    const VTablePatchResult removed = patch.Remove();
    EXPECT_TRUE(removed);
    EXPECT_FALSE(patch.IsInstalled());
    EXPECT_EQ(page.Slots()[0], FunctionAddress(&OriginalFirst));
    EXPECT_EQ(page.Slots()[2], FunctionAddress(&OriginalSecond));
}

TEST(VTablePatchTest, RejectsWholeRequestBeforeChangingAnySlot) {
    VTablePage page;
    ASSERT_NE(page.Slots(), nullptr);
    page.Slots()[0] = FunctionAddress(&OriginalFirst);
    page.Slots()[1] = FunctionAddress(&OriginalSecond);
    ASSERT_TRUE(page.Protect(PAGE_READONLY));
    FakeInstance instance = {page.Slots()};

    const VTablePatch::Request requests[] = {
        {0, FunctionAddress(&ReplacementFirst)},
        {1, page.Slots()},
    };
    VTablePatch patch;

    const VTablePatchResult result = patch.Install(&instance, requests, 2);
    EXPECT_EQ(result.Code, VTablePatchError::NonExecutableReplacement);
    EXPECT_EQ(result.EntryIndex, 1u);
    EXPECT_FALSE(patch.IsInstalled());
    EXPECT_EQ(page.Slots()[0], FunctionAddress(&OriginalFirst));
    EXPECT_EQ(page.Slots()[1], FunctionAddress(&OriginalSecond));
}

TEST(VTablePatchTest, RejectsDuplicateSlots) {
    VTablePage page;
    ASSERT_NE(page.Slots(), nullptr);
    page.Slots()[0] = FunctionAddress(&OriginalFirst);
    ASSERT_TRUE(page.Protect(PAGE_READONLY));
    FakeInstance instance = {page.Slots()};

    const VTablePatch::Request requests[] = {
        {0, FunctionAddress(&ReplacementFirst)},
        {0, FunctionAddress(&ReplacementSecond)},
    };
    VTablePatch patch;

    const VTablePatchResult result = patch.Install(&instance, requests, 2);
    EXPECT_EQ(result.Code, VTablePatchError::DuplicateSlot);
    EXPECT_EQ(result.EntryIndex, 1u);
    EXPECT_EQ(page.Slots()[0], FunctionAddress(&OriginalFirst));
}

TEST(VTablePatchTest, DoesNotOverwriteANewerPatchDuringRemoval) {
    VTablePage page;
    ASSERT_NE(page.Slots(), nullptr);
    page.Slots()[0] = FunctionAddress(&OriginalFirst);
    page.Slots()[1] = FunctionAddress(&OriginalSecond);
    ASSERT_TRUE(page.Protect(PAGE_READONLY));
    FakeInstance instance = {page.Slots()};

    const VTablePatch::Request requests[] = {
        {0, FunctionAddress(&ReplacementFirst)},
        {1, FunctionAddress(&ReplacementSecond)},
    };
    VTablePatch patch;
    ASSERT_TRUE(patch.Install(&instance, requests, 2));

    ASSERT_TRUE(page.Protect(PAGE_READWRITE));
    page.Slots()[0] = FunctionAddress(&ThirdPartyReplacement);
    ASSERT_TRUE(page.Protect(PAGE_READONLY));

    const VTablePatchResult removed = patch.Remove();
    EXPECT_EQ(removed.Code, VTablePatchError::OwnershipLost);
    EXPECT_EQ(removed.EntryIndex, 0u);
    EXPECT_FALSE(patch.IsInstalled());
    EXPECT_EQ(page.Slots()[0], FunctionAddress(&ThirdPartyReplacement));
    EXPECT_EQ(page.Slots()[1], FunctionAddress(&OriginalSecond));
}

TEST(VTablePatchTest, RejectsAnInaccessibleVTable) {
    VTablePage page;
    ASSERT_NE(page.Slots(), nullptr);
    page.Slots()[0] = FunctionAddress(&OriginalFirst);
    FakeInstance instance = {page.Slots()};
    ASSERT_TRUE(page.Protect(PAGE_NOACCESS));

    const VTablePatch::Request request = {0, FunctionAddress(&ReplacementFirst)};
    VTablePatch patch;
    const VTablePatchResult result = patch.Install(&instance, &request, 1);

    EXPECT_EQ(result.Code, VTablePatchError::InvalidVTable);
    EXPECT_FALSE(patch.IsInstalled());
}

TEST(VTablePatchTest, DefersRemovalWhileTheVTableIsInaccessible) {
    VTablePage page;
    ASSERT_NE(page.Slots(), nullptr);
    page.Slots()[0] = FunctionAddress(&OriginalFirst);
    ASSERT_TRUE(page.Protect(PAGE_READONLY));
    FakeInstance instance = {page.Slots()};

    const VTablePatch::Request request = {0, FunctionAddress(&ReplacementFirst)};
    VTablePatch patch;
    ASSERT_TRUE(patch.Install(&instance, &request, 1));
    ASSERT_TRUE(page.Protect(PAGE_NOACCESS));

    const VTablePatchResult deferred = patch.Remove();
    EXPECT_EQ(deferred.Code, VTablePatchError::InvalidVTable);
    EXPECT_TRUE(patch.IsInstalled());

    ASSERT_TRUE(page.Protect(PAGE_READONLY));
    EXPECT_TRUE(patch.Remove());
    EXPECT_FALSE(patch.IsInstalled());
    EXPECT_EQ(page.Slots()[0], FunctionAddress(&OriginalFirst));
}

namespace {

int OriginalSlot0() { return 10; }
int OriginalSlot1() { return 20; }
int ReplacementSlot0() { return 110; }
int ReplacementSlot1() { return 120; }
int ThirdPartySlot1() { return 999; }

class TwoPageVTableFixture {
public:
    TwoPageVTableFixture() {
        SYSTEM_INFO info{};
        ::GetSystemInfo(&info);
        m_PageSize = info.dwPageSize;
        m_Base = static_cast<std::uint8_t *>(
            ::VirtualAlloc(nullptr, m_PageSize * 2, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
        if (m_Base) {
            // Place slot 0 at the last pointer of page 0 and slot 1 at the first pointer of page 1.
            m_Slots = reinterpret_cast<void **>(m_Base + m_PageSize - sizeof(void *));
            m_Slots[0] = reinterpret_cast<void *>(&OriginalSlot0);
            m_Slots[1] = reinterpret_cast<void *>(&OriginalSlot1);
            m_Instance = m_Slots;
        }
    }

    ~TwoPageVTableFixture() {
        if (!m_Base)
            return;
        ::VirtualFree(m_Base, 0, MEM_RELEASE);
    }

    bool Valid() const { return m_Base != nullptr; }
    void *Instance() { return &m_Instance; }
    void **Slots() { return m_Slots; }
    void *Page0() { return m_Base; }
    void *Page1() { return m_Base + m_PageSize; }
    std::size_t PageSize() const { return m_PageSize; }

    bool SetPageWritable(void *page, bool writable) {
        DWORD oldProtect = 0;
        return ::VirtualProtect(page, m_PageSize, writable ? PAGE_READWRITE : PAGE_READONLY, &oldProtect) != FALSE;
    }

    bool IsPageWritable(void *page) const {
        MEMORY_BASIC_INFORMATION info{};
        if (::VirtualQuery(page, &info, sizeof(info)) == 0)
            return false;
        const DWORD p = info.Protect & 0xff;
        return p == PAGE_READWRITE || p == PAGE_EXECUTE_READWRITE ||
               p == PAGE_WRITECOPY || p == PAGE_EXECUTE_WRITECOPY;
    }

private:
    std::size_t m_PageSize = 0;
    std::uint8_t *m_Base = nullptr;
    void **m_Slots = nullptr;
    void **m_Instance = nullptr;
};

int CallSlot(void **slots, std::size_t index) {
    using Fn = int (*)();
    return reinterpret_cast<Fn>(slots[index])();
}

TEST(VTablePatchTest, CrossPageUniformReadOnlyInstallAndRemoveRestoresProtection) {
    TwoPageVTableFixture fixture;
    ASSERT_TRUE(fixture.Valid());
    ASSERT_TRUE(fixture.SetPageWritable(fixture.Page0(), false));
    ASSERT_TRUE(fixture.SetPageWritable(fixture.Page1(), false));

    VTablePatch patch;
    const VTablePatch::Request requests[] = {
        {0, reinterpret_cast<void *>(&ReplacementSlot0)},
        {1, reinterpret_cast<void *>(&ReplacementSlot1)},
    };
    const auto install = patch.Install(fixture.Instance(), requests, 2);
    ASSERT_TRUE(install) << VTablePatch::GetErrorName(install.Code);
    EXPECT_TRUE(patch.IsInstalled());
    EXPECT_EQ(110, CallSlot(fixture.Slots(), 0));
    EXPECT_EQ(120, CallSlot(fixture.Slots(), 1));
    EXPECT_EQ(reinterpret_cast<void *>(&OriginalSlot0), patch.GetOriginal(0));
    EXPECT_EQ(reinterpret_cast<void *>(&OriginalSlot1), patch.GetOriginal(1));
    EXPECT_FALSE(fixture.IsPageWritable(fixture.Page0()));
    EXPECT_FALSE(fixture.IsPageWritable(fixture.Page1()));

    const auto remove = patch.Remove();
    ASSERT_TRUE(remove) << VTablePatch::GetErrorName(remove.Code);
    EXPECT_FALSE(patch.IsInstalled());
    EXPECT_EQ(10, CallSlot(fixture.Slots(), 0));
    EXPECT_EQ(20, CallSlot(fixture.Slots(), 1));
    EXPECT_FALSE(fixture.IsPageWritable(fixture.Page0()));
    EXPECT_FALSE(fixture.IsPageWritable(fixture.Page1()));
}

TEST(VTablePatchTest, CrossPageMixedProtectionRejectedWithoutMutation) {
    TwoPageVTableFixture fixture;
    ASSERT_TRUE(fixture.Valid());
    ASSERT_TRUE(fixture.SetPageWritable(fixture.Page0(), false));
    ASSERT_TRUE(fixture.SetPageWritable(fixture.Page1(), true));

    VTablePatch patch;
    const VTablePatch::Request requests[] = {
        {0, reinterpret_cast<void *>(&ReplacementSlot0)},
        {1, reinterpret_cast<void *>(&ReplacementSlot1)},
    };
    const auto install = patch.Install(fixture.Instance(), requests, 2);
    EXPECT_EQ(VTablePatchError::UnsupportedProtectionLayout, install.Code);
    EXPECT_FALSE(patch.IsInstalled());
    EXPECT_EQ(10, CallSlot(fixture.Slots(), 0));
    EXPECT_EQ(20, CallSlot(fixture.Slots(), 1));
}

TEST(VTablePatchTest, ExternalProtectionChangeHandledPerRuntimePolicy) {
    TwoPageVTableFixture fixture;
    ASSERT_TRUE(fixture.Valid());
    ASSERT_TRUE(fixture.SetPageWritable(fixture.Page0(), false));
    ASSERT_TRUE(fixture.SetPageWritable(fixture.Page1(), false));

    VTablePatch patch;
    const VTablePatch::Request requests[] = {
        {0, reinterpret_cast<void *>(&ReplacementSlot0)},
        {1, reinterpret_cast<void *>(&ReplacementSlot1)},
    };
    ASSERT_TRUE(patch.Install(fixture.Instance(), requests, 2));

    // Change page 0 to RW while leaving page 1 RO.
    ASSERT_TRUE(fixture.SetPageWritable(fixture.Page0(), true));
    // Win32 checks uniform protection on Remove too: mixed layout fails safely without clearing.
    const auto mixedRemove = patch.Remove();
    EXPECT_EQ(VTablePatchError::UnsupportedProtectionLayout, mixedRemove.Code);
    EXPECT_TRUE(patch.IsInstalled());
    // Making both pages uniformly RW allows Win32 Remove to restore current RW protection.
    ASSERT_TRUE(fixture.SetPageWritable(fixture.Page1(), true));
    const auto remove = patch.Remove();
    ASSERT_TRUE(remove) << VTablePatch::GetErrorName(remove.Code);
    EXPECT_FALSE(patch.IsInstalled());
    EXPECT_TRUE(fixture.IsPageWritable(fixture.Page0()));
    EXPECT_TRUE(fixture.IsPageWritable(fixture.Page1()));
}

TEST(VTablePatchTest, MultiSlotThirdPartyOverwritePreservesRuntimeRecoverySemantics) {
    TwoPageVTableFixture fixture;
    ASSERT_TRUE(fixture.Valid());
    ASSERT_TRUE(fixture.SetPageWritable(fixture.Page0(), false));
    ASSERT_TRUE(fixture.SetPageWritable(fixture.Page1(), false));

    VTablePatch patch;
    const VTablePatch::Request requests[] = {
        {0, reinterpret_cast<void *>(&ReplacementSlot0)},
        {1, reinterpret_cast<void *>(&ReplacementSlot1)},
    };
    ASSERT_TRUE(patch.Install(fixture.Instance(), requests, 2));

    // A third party chains over slot 1 while leaving slot 0 pointing at our replacement.
    ASSERT_TRUE(fixture.SetPageWritable(fixture.Page1(), true));
    fixture.Slots()[1] = reinterpret_cast<void *>(&ThirdPartySlot1);
    ASSERT_TRUE(fixture.SetPageWritable(fixture.Page1(), false));

    const auto conflict = patch.Remove();
    EXPECT_EQ(VTablePatchError::OwnershipLost, conflict.Code);
    EXPECT_EQ(1u, conflict.EntryIndex);

    // Win32 restores owned slot 0, leaves third-party slot 1 untouched, and clears.
    EXPECT_FALSE(patch.IsInstalled());
    EXPECT_EQ(10, CallSlot(fixture.Slots(), 0));
    EXPECT_EQ(999, CallSlot(fixture.Slots(), 1));
}

#ifdef BML_TEST
TEST(VTablePatchTest, InstallRestoreProtectionFailureRollsBackAllSlots) {
    TwoPageVTableFixture fixture;
    ASSERT_TRUE(fixture.Valid());
    ASSERT_TRUE(fixture.SetPageWritable(fixture.Page0(), true));
    ASSERT_TRUE(fixture.SetPageWritable(fixture.Page1(), true));

    static int protectCalls = 0;
    protectCalls = 0;
    VTablePatchTestHooks hooks{};
    hooks.Protect = [](void *, std::size_t, int, bool &ok) -> bool {
        ++protectCalls;
        if (protectCalls == 1) {
            ok = true;
            return true;
        }
        // Fail restore-protection after slots were written.
        ok = false;
        return true;
    };
    ScopedVTablePatchTestHooks scoped(hooks);

    VTablePatch patch;
    const VTablePatch::Request requests[] = {
        {0, reinterpret_cast<void *>(&ReplacementSlot0)},
        {1, reinterpret_cast<void *>(&ReplacementSlot1)},
    };
    const auto install = patch.Install(fixture.Instance(), requests, 2);
    EXPECT_EQ(VTablePatchError::ProtectionRestoreFailed, install.Code);
    EXPECT_FALSE(patch.IsInstalled());
    EXPECT_EQ(10, CallSlot(fixture.Slots(), 0));
    EXPECT_EQ(20, CallSlot(fixture.Slots(), 1));
}

TEST(VTablePatchTest, InstallConcurrentSlotChangeReportsSlotChangedAndRestoreFailure) {
    TwoPageVTableFixture fixture;
    ASSERT_TRUE(fixture.Valid());
    ASSERT_TRUE(fixture.SetPageWritable(fixture.Page0(), true));
    ASSERT_TRUE(fixture.SetPageWritable(fixture.Page1(), true));

    static void **gSlots = nullptr;
    static bool gFailRestore = false;
    static int gCalls = 0;
    gSlots = fixture.Slots();

    VTablePatchTestHooks hooks{};
    hooks.Protect = [](void *, std::size_t, int, bool &ok) -> bool {
        ++gCalls;
        if (gCalls == 1) {
            gSlots[1] = reinterpret_cast<void *>(&ThirdPartySlot1);
            ok = true;
            return true;
        }
        ok = !gFailRestore;
        return true;
    };

    const VTablePatch::Request requests[] = {
        {0, reinterpret_cast<void *>(&ReplacementSlot0)},
        {1, reinterpret_cast<void *>(&ReplacementSlot1)},
    };

    // Case 1: Restore succeeds -> SlotChanged(1).
    {
        gCalls = 0;
        gFailRestore = false;
        ScopedVTablePatchTestHooks scoped(hooks);
        VTablePatch patch;
        const auto res = patch.Install(fixture.Instance(), requests, 2);
        EXPECT_EQ(VTablePatchError::SlotChanged, res.Code);
        EXPECT_EQ(1u, res.EntryIndex);
        EXPECT_FALSE(patch.IsInstalled());
        EXPECT_EQ(10, CallSlot(fixture.Slots(), 0));
        EXPECT_EQ(999, CallSlot(fixture.Slots(), 1));
    }

    // Reset slot 1 and test Case 2: Restore fails -> ProtectionRestoreFailed(1).
    fixture.Slots()[1] = reinterpret_cast<void *>(&OriginalSlot1);
    {
        gCalls = 0;
        gFailRestore = true;
        ScopedVTablePatchTestHooks scoped(hooks);
        VTablePatch patch;
        const auto res = patch.Install(fixture.Instance(), requests, 2);
        EXPECT_EQ(VTablePatchError::ProtectionRestoreFailed, res.Code);
        EXPECT_EQ(1u, res.EntryIndex);
        EXPECT_FALSE(patch.IsInstalled());
    }
}

TEST(VTablePatchTest, RemoveProtectionChangeAndRestoreFailurePreserveSemantics) {
    TwoPageVTableFixture fixture;
    ASSERT_TRUE(fixture.Valid());
    ASSERT_TRUE(fixture.SetPageWritable(fixture.Page0(), true));
    ASSERT_TRUE(fixture.SetPageWritable(fixture.Page1(), true));

    VTablePatch patch;
    const VTablePatch::Request requests[] = {
        {0, reinterpret_cast<void *>(&ReplacementSlot0)},
        {1, reinterpret_cast<void *>(&ReplacementSlot1)},
    };
    ASSERT_TRUE(patch.Install(fixture.Instance(), requests, 2));

    // Sub-case A: first Protect (writable) fails -> ProtectionChangeFailed, no slot mutation, stays installed.
    {
        VTablePatchTestHooks hooks{};
        hooks.Protect = [](void *, std::size_t, int, bool &ok) -> bool {
            ok = false;
            return true;
        };
        ScopedVTablePatchTestHooks scoped(hooks);
        const auto res = patch.Remove();
        EXPECT_EQ(VTablePatchError::ProtectionChangeFailed, res.Code);
        EXPECT_TRUE(patch.IsInstalled());
        EXPECT_EQ(110, CallSlot(fixture.Slots(), 0));
        EXPECT_EQ(120, CallSlot(fixture.Slots(), 1));
    }

    // Sub-case B: first Protect succeeds, second Protect (restore) fails.
    {
        static int removeProtectCalls = 0;
        removeProtectCalls = 0;
        VTablePatchTestHooks hooks{};
        hooks.Protect = [](void *, std::size_t, int, bool &ok) -> bool {
            ++removeProtectCalls;
            ok = (removeProtectCalls == 1);
            return true;
        };
        ScopedVTablePatchTestHooks scoped(hooks);
        const auto res = patch.Remove();
        EXPECT_EQ(VTablePatchError::ProtectionRestoreFailed, res.Code);
        EXPECT_EQ(10, CallSlot(fixture.Slots(), 0));
        EXPECT_EQ(20, CallSlot(fixture.Slots(), 1));
        // Win32 calls Clear() after restoring owned slots.
        EXPECT_FALSE(patch.IsInstalled());
    }

}

TEST(VTablePatchTest, SyntheticRegionsRejectUncommittedNoAccessAndDistinctAllocationBase) {
    TwoPageVTableFixture fixture;
    ASSERT_TRUE(fixture.Valid());
    ASSERT_TRUE(fixture.SetPageWritable(fixture.Page0(), true));
    ASSERT_TRUE(fixture.SetPageWritable(fixture.Page1(), true));

    static std::uintptr_t gPage0 = 0;
    static std::uintptr_t gPage1 = 0;
    static std::size_t gPageSize = 0;
    static int gMode = 0; // 0 = distinct AllocationBase, 1 = page1 uncommitted, 2 = page1 no-access
    gPage0 = reinterpret_cast<std::uintptr_t>(fixture.Page0());
    gPage1 = reinterpret_cast<std::uintptr_t>(fixture.Page1());
    gPageSize = fixture.PageSize();

    constexpr int kReadOnlyProt = PAGE_READONLY;
    constexpr int kNoAccessProt = PAGE_NOACCESS;

    VTablePatchTestHooks hooks{};
    hooks.Query = [](const void *address, VTablePatchTestRegion &region, bool &ok) -> bool {
        const auto addr = reinterpret_cast<std::uintptr_t>(address);
        if (addr >= gPage0 && addr < gPage0 + gPageSize) {
            region = {gPage0, gPage0 + gPageSize, reinterpret_cast<const void *>(0x1000),
                      kReadOnlyProt, true};
            ok = true;
            return true;
        }
        if (addr >= gPage1 && addr < gPage1 + gPageSize) {
            if (gMode == 0) {
                region = {gPage1, gPage1 + gPageSize, reinterpret_cast<const void *>(0x2000),
                          kReadOnlyProt, true};
            } else if (gMode == 1) {
                region = {gPage1, gPage1 + gPageSize, reinterpret_cast<const void *>(0x1000),
                          kReadOnlyProt, false};
            } else {
                region = {gPage1, gPage1 + gPageSize, reinterpret_cast<const void *>(0x1000),
                          kNoAccessProt, true};
            }
            ok = true;
            return true;
        }
        return false; // Fall through to real OS query for instance/code addresses.
    };

    const VTablePatch::Request requests[] = {
        {0, reinterpret_cast<void *>(&ReplacementSlot0)},
        {1, reinterpret_cast<void *>(&ReplacementSlot1)},
    };

    // Mode 0: identical protection across 2 pages, distinct AllocationBase -> rejected.
    {
        gMode = 0;
        ScopedVTablePatchTestHooks scoped(hooks);
        VTablePatch patch;
        const auto res = patch.Install(fixture.Instance(), requests, 2);
        EXPECT_EQ(VTablePatchError::UnsupportedProtectionLayout, res.Code);
        EXPECT_FALSE(patch.IsInstalled());
    }

    // Mode 1: page 1 uncommitted -> rejected.
    {
        gMode = 1;
        ScopedVTablePatchTestHooks scoped(hooks);
        VTablePatch patch;
        const auto res = patch.Install(fixture.Instance(), requests, 2);
        EXPECT_FALSE(res);
        EXPECT_FALSE(patch.IsInstalled());
    }

    // Mode 2: page 1 PAGE_NOACCESS / PROT_NONE -> rejected.
    {
        gMode = 2;
        ScopedVTablePatchTestHooks scoped(hooks);
        VTablePatch patch;
        const auto res = patch.Install(fixture.Instance(), requests, 2);
        EXPECT_FALSE(res);
        EXPECT_FALSE(patch.IsInstalled());
    }
}
#endif

} // namespace
