#include <gtest/gtest.h>

#include "Api/InputApi.h"
#include "Hooks/InputAccess.h"
#include "Hooks/InputHook.h"
#include "Loader/ModCallFrame.h"
#include "Loader/ModLoader.h"
#include "Loader/ModContext.h"

#include <BML/Mod.hpp>

#include <array>
#include <atomic>
#include <cstdlib>
#include <cstring>
#include <new>
#include <vector>

namespace {

thread_local int g_TrackHeapAllocs = 0;
std::atomic<size_t> g_HeapAllocCount{0};

struct AllocScope {
    AllocScope() {
        g_HeapAllocCount.store(0, std::memory_order_relaxed);
        ++g_TrackHeapAllocs;
    }
    ~AllocScope() { --g_TrackHeapAllocs; }
};

struct FakeKeyboardState {
    uint64_t Revision = 1;
    bool Attached = true;
    bool Repetition = false;
    int BlockedKeyboardCount = 0;
    std::array<unsigned char, 256> KeyBytes{};
    std::array<CKBOOL, 256> Down{};
    std::array<CKBOOL, 256> Pressed{};
    std::array<CKBOOL, 256> Released{};
    std::array<CKBOOL, 256> Toggled{};
    std::vector<BML_InputKeyEvent> BufferEvents;

    void Reset() {
        Revision = 1;
        Attached = true;
        Repetition = false;
        BlockedKeyboardCount = 0;
        KeyBytes.fill(0);
        Down.fill(FALSE);
        Pressed.fill(FALSE);
        Released.fill(FALSE);
        Toggled.fill(FALSE);
        BufferEvents.clear();
    }
};

FakeKeyboardState g_KeyboardState;
BML::Api::InputApi g_InputApi;
BML::ModCallFrame g_Gate;
InputHook g_FakeInputHook(nullptr);

struct ProbeMod final : BML::Mod::Instance {
    void OnLoad(const BML::Context &) override {}
};

const BML_ModContextInterface g_ContextApi{
    BML_IFACE_HEADER(BML_ModContextInterface, BML_MOD_CONTEXT_INTERFACE_ID, 1, 0),
    BML::Detail::Cdecl<[](BML_ModContextHandle h, BML_ModHandle *out) -> int {
        if (h == 0 || !out)
            return BML_ERROR_INVALID_PARAMETER;
        *out = 77;
        return BML_OK;
    }>::Call,
    BML::Detail::Cdecl<[](BML_ModContextHandle h, BML_ModHandle mod, BML_ModVisitor visitor,
                          void *ud) -> int {
        if (h == 0 || !visitor)
            return BML_ERROR_INVALID_PARAMETER;
        const BML_ModDefinition def{sizeof(def), "test.input.steady", "Test", "1.0.0", "BML",
                                    "Test",      BML_VERSION,         nullptr, 0,
                                    sizeof(BML_ModDependency)};
        const BML_ModInfo info{sizeof(info), mod, BML_MOD_KIND_NATIVE, BML_MOD_STATE_LOADED, &def, ""};
        return visitor(ud, &info);
    }>::Call,
    BML::Detail::Cdecl<[](BML_ModContextHandle, const char *, BML_ModHandle *) -> int {
        return BML_ERROR_NOT_FOUND;
    }>::Call,
    BML::Detail::Cdecl<[](BML_ModContextHandle, BML_ModVisitor, void *) -> int {
        return BML_OK;
    }>::Call,
    BML::Detail::Cdecl<[](BML_ModContextHandle, uint32_t, const char *, size_t) -> int {
        return BML_OK;
    }>::Call,
    BML::Detail::Cdecl<[](BML_ModContextHandle, uint32_t, char *, size_t, size_t *) -> int {
        return BML_ERROR_NOT_FOUND;
    }>::Call,
    BML::Detail::Cdecl<[](BML_ModContextHandle, const char *, char *, size_t, size_t *) -> int {
        return BML_ERROR_NOT_FOUND;
    }>::Call,
    BML::Detail::Cdecl<[](BML_ModContextHandle, const char *, void *, size_t, size_t *) -> int {
        return BML_ERROR_NOT_FOUND;
    }>::Call,
    BML::Detail::Cdecl<[](BML_ModContextHandle, const char *, uint32_t *) -> int {
        return BML_ERROR_NOT_FOUND;
    }>::Call,
};

const BML_InputInterface g_HostInputApi{
    BML_IFACE_HEADER(BML_InputInterface, BML_INPUT_INTERFACE_ID, 1, 0),
    BML::Detail::Cdecl<[](BML_ModContextHandle, uint32_t flags,
                          BML_InputKeyboardState *out) -> int {
        return g_InputApi.ReadKeyboard(&g_FakeInputHook, g_Gate, flags, out);
    }>::Call,
    BML::Detail::Cdecl<[](BML_ModContextHandle, uint32_t, BML_InputMouseState *) -> int {
        return BML_ERROR_UNAVAILABLE;
    }>::Call,
    BML::Detail::Cdecl<[](BML_ModContextHandle, uint32_t, uint32_t,
                          BML_InputJoystickState *) -> int { return BML_ERROR_UNAVAILABLE; }>::Call,
    BML::Detail::Cdecl<[](BML_ModContextHandle, uint32_t, char *, size_t, size_t *) -> int {
        return BML_ERROR_NOT_FOUND;
    }>::Call,
    BML::Detail::Cdecl<[](BML_ModContextHandle, const char *, uint32_t *) -> int {
        return BML_ERROR_NOT_FOUND;
    }>::Call,
    BML::Detail::Cdecl<[](BML_ModContextHandle, uint32_t) -> int { return BML_OK; }>::Call,
    BML::Detail::Cdecl<[](BML_ModContextHandle, uint32_t, BML_InputBlockHandle *) -> int {
        return BML_ERROR_UNAVAILABLE;
    }>::Call,
    BML::Detail::Cdecl<[](BML_ModContextHandle, BML_InputBlockHandle) -> int {
        return BML_ERROR_UNAVAILABLE;
    }>::Call,
    BML::Detail::Cdecl<[](BML_ModContextHandle, uint32_t, uint32_t *out) -> int {
        if (!out)
            return BML_ERROR_INVALID_PARAMETER;
        *out = static_cast<uint32_t>(g_KeyboardState.BlockedKeyboardCount);
        return BML_OK;
    }>::Call,
    BML::Detail::Cdecl<[](BML_ModContextHandle, uint32_t) -> int { return BML_OK; }>::Call,
    BML::Detail::Cdecl<[](BML_ModContextHandle, BML_InputCursorState *) -> int {
        return BML_ERROR_UNAVAILABLE;
    }>::Call,
    BML::Detail::Cdecl<[](BML_ModContextHandle, uint32_t) -> int { return BML_OK; }>::Call,
    BML::Detail::Cdecl<[](BML_ModContextHandle, uint32_t) -> int { return BML_OK; }>::Call,
};

} // namespace

void *operator new(std::size_t size) {
    if (g_TrackHeapAllocs > 0)
        g_HeapAllocCount.fetch_add(1, std::memory_order_relaxed);
    if (void *p = std::malloc(size ? size : 1))
        return p;
    throw std::bad_alloc();
}

void operator delete(void *p) noexcept { std::free(p); }
void operator delete(void *p, std::size_t) noexcept { std::free(p); }

void *operator new[](std::size_t size) { return ::operator new(size); }
void operator delete[](void *p) noexcept { std::free(p); }
void operator delete[](void *p, std::size_t) noexcept { std::free(p); }

// Real InputHook & ModContext minimal definitions for standalone linking of src/Api/InputApi.cpp.
InputHook::InputHook(CKInputManager *) : m_Impl(nullptr) {}
InputHook::~InputHook() = default;
CKBOOL InputHook::IsKeyboardAttached() { return g_KeyboardState.Attached ? TRUE : FALSE; }
CKBOOL InputHook::IsKeyboardRepetitionEnabled() { return g_KeyboardState.Repetition ? TRUE : FALSE; }
int InputHook::oGetNumberOfKeyInBuffer() { return static_cast<int>(g_KeyboardState.BufferEvents.size()); }
int InputHook::oGetKeyFromBuffer(int i, CKDWORD &oKey, CKDWORD *oTimeStamp) {
    if (i < 0 || static_cast<size_t>(i) >= g_KeyboardState.BufferEvents.size())
        return 0;
    const auto &ev = g_KeyboardState.BufferEvents[static_cast<size_t>(i)];
    oKey = ev.Key;
    if (oTimeStamp)
        *oTimeStamp = ev.TimestampMs;
    return static_cast<int>(ev.State);
}
unsigned char *InputHook::oGetKeyboardState() { return g_KeyboardState.KeyBytes.data(); }
CKBOOL InputHook::oIsKeyDown(CKDWORD iKey, CKDWORD *) {
    return iKey < 256 ? g_KeyboardState.Down[iKey] : FALSE;
}
CKBOOL InputHook::oIsKeyUp(CKDWORD iKey) {
    return iKey < 256 ? (!g_KeyboardState.Down[iKey] ? TRUE : FALSE) : TRUE;
}
CKBOOL InputHook::oIsKeyToggled(CKDWORD iKey, CKDWORD *) {
    return iKey < 256 ? g_KeyboardState.Toggled[iKey] : FALSE;
}
CKBOOL InputHook::oIsKeyPressed(CKDWORD iKey) {
    return iKey < 256 ? g_KeyboardState.Pressed[iKey] : FALSE;
}
CKBOOL InputHook::oIsKeyReleased(CKDWORD iKey) {
    return iKey < 256 ? g_KeyboardState.Released[iKey] : FALSE;
}
void InputHook::GetKeyName(CKDWORD, CKSTRING oKeyName) { (void)oKeyName; }
CKDWORD InputHook::GetKeyFromName(CKSTRING) { return 0; }
void InputHook::EnableKeyboardRepetition(CKBOOL) {}
int InputHook::IsBlocked(CK_INPUT_DEVICE device) {
    return device == CK_INPUT_DEVICE_KEYBOARD ? g_KeyboardState.BlockedKeyboardCount : 0;
}
uint64_t InputHook::AcquireBlock(uint32_t, bool) { return 0; }
bool InputHook::PublishBlock(uint64_t) { return false; }
void InputHook::ReleaseBlock(uint64_t) {}
void InputHook::Pause(CKBOOL) {}
CKBOOL InputHook::GetCursorVisibility() { return TRUE; }
void InputHook::ShowCursor(CKBOOL) {}
VXCURSOR_POINTER InputHook::GetSystemCursor() { return VXCURSOR_NORMALSELECT; }
void InputHook::SetSystemCursor(VXCURSOR_POINTER) {}
CKBOOL InputHook::IsMouseAttached() { return FALSE; }
void InputHook::GetLastMousePosition(Vx2DVector &p) { p = Vx2DVector(0.0f, 0.0f); }
void InputHook::GetMousePosition(Vx2DVector &p, CKBOOL) { p = Vx2DVector(0.0f, 0.0f); }
void InputHook::GetMouseRelativePosition(VxVector &p) { p = VxVector(0.0f, 0.0f, 0.0f); }
CKBOOL InputHook::IsMouseButtonDown(CK_MOUSEBUTTON) { return FALSE; }
CKBOOL InputHook::IsMouseClicked(CK_MOUSEBUTTON) { return FALSE; }
CKBOOL InputHook::IsMouseToggled(CK_MOUSEBUTTON) { return FALSE; }
CKBOOL InputHook::IsJoystickAttached(int) { return FALSE; }
void InputHook::GetJoystickPosition(int, VxVector *p) {
    if (p)
        *p = VxVector(0.0f, 0.0f, 0.0f);
}
void InputHook::GetJoystickRotation(int, VxVector *p) {
    if (p)
        *p = VxVector(0.0f, 0.0f, 0.0f);
}
void InputHook::GetJoystickSliders(int, Vx2DVector *p) {
    if (p)
        *p = Vx2DVector(0.0f, 0.0f);
}
void InputHook::GetJoystickPointOfViewAngle(int, float *p) {
    if (p)
        *p = -1.0f;
}
CKDWORD InputHook::GetJoystickButtonsState(int) { return 0; }

uint64_t InputHookAccess::Revision(InputHook &) { return g_KeyboardState.Revision; }
void InputHookAccess::ReadRawMouse(InputHook &, BML_InputMouseState &) {}
void InputHookAccess::ReadRawJoystick(InputHook &, uint32_t, BML_InputJoystickState &) {}

ModContextLease::ModContextLease() = default;
ModContextLease::~ModContextLease() = default;
ModRecord *ModLoader::ResolveModContext(BML_ModContextHandle) const { return nullptr; }
NativeMod *ModLoader::FindNativeMod(const ModRecord *) const { return nullptr; }
bool ModLoader::CanDispatchOwner(const ModRecord *) const { return false; }
bool ModLoader::AcceptsOwnerWork(const ModRecord *) const { return false; }

int BML_CDECL BML_GetInterface(const char *id, uint16_t major, const void **out) {
    if (!id || !out)
        return BML_ERROR_INVALID_PARAMETER;
    *out = nullptr;
    if (major != 1)
        return BML_ERROR_VERSION_MISMATCH;
    if (std::strcmp(id, BML_MOD_CONTEXT_INTERFACE_ID) == 0)
        *out = &g_ContextApi;
    else if (std::strcmp(id, BML_INPUT_INTERFACE_ID) == 0)
        *out = &g_HostInputApi;
    else
        return BML_ERROR_NOT_FOUND;
    return BML_OK;
}

namespace {

TEST(InputApiSteadyStateTest, RealHostInputApiAndHoldBorrowZeroAllocAfterWarmup) {
    g_KeyboardState.Reset();
    void *slot = nullptr;
    ASSERT_EQ(BML::Mod::Detail::Export<ProbeMod>::CreateWithOwner(701, "test.input.steady", &slot),
              BML_OK);
    ASSERT_EQ(BML::Mod::Detail::Export<ProbeMod>::OnLoad(slot, 701), BML_OK);
    const uint64_t gen = static_cast<BML::Mod::Detail::ModSlot<ProbeMod> *>(slot)->Base.Generation;
    const auto ctx = BML::Mod::Detail::ContextAccess::Make(701, gen);
    auto input = ctx.Input();

    // Warm up filtered, raw, blocked caches, event vector capacity, and ModInvocationGate borrow vector.
    g_KeyboardState.KeyBytes[BML_KEY_A] = 0x80;
    g_KeyboardState.Down[BML_KEY_A] = TRUE;
    g_KeyboardState.Pressed[BML_KEY_A] = TRUE;
    g_KeyboardState.BufferEvents = {{BML_KEY_A, BML_INPUT_KEY_PRESSED, 10},
                                    {BML_KEY_B, BML_INPUT_KEY_PRESSED, 11},
                                    {BML_KEY_A, BML_INPUT_KEY_RELEASED, 12},
                                    {BML_KEY_B, BML_INPUT_KEY_RELEASED, 13}};
    {
        auto call = g_Gate.EnterCall();
        EXPECT_TRUE(input.IsKeyDown(BML::Key::A));
        EXPECT_TRUE(input.IsKeyDown(BML::Key::A, BML::Input::ReadFlags::Raw));
        g_KeyboardState.BlockedKeyboardCount = 1;
        EXPECT_FALSE(input.IsKeyDown(BML::Key::A));
        g_KeyboardState.BlockedKeyboardCount = 0;
    }

    // 1. Same-frame steady state across repeated scalar queries + blocked switch: zero heap allocs.
    {
        AllocScope scope;
        auto call = g_Gate.EnterCall();
        EXPECT_TRUE(input.IsKeyDown(BML::Key::A));
        EXPECT_FALSE(input.IsKeyUp(BML::Key::A));
        EXPECT_TRUE(input.IsKeyPressed(BML::Key::A));
        EXPECT_FALSE(input.IsKeyReleased(BML::Key::A));
        EXPECT_TRUE(input.IsKeyDown(BML::Key::A, BML::Input::ReadFlags::Raw));

        g_KeyboardState.BlockedKeyboardCount = 1;
        EXPECT_FALSE(input.IsKeyDown(BML::Key::A));
        EXPECT_TRUE(input.IsKeyUp(BML::Key::A));
        EXPECT_TRUE(input.IsKeyDown(BML::Key::A, BML::Input::ReadFlags::Raw));
        EXPECT_EQ(g_HeapAllocCount.load(std::memory_order_relaxed), 0u);
    }

    // 2. Multi-frame revision advances with mutable key states & events reuse m_Raw + HoldBorrow capacity.
    g_KeyboardState.BlockedKeyboardCount = 0;
    {
        AllocScope scope;
        for (int frame = 0; frame < 10; ++frame) {
            ++g_KeyboardState.Revision;
            const bool aDown = (frame % 2) == 0;
            g_KeyboardState.KeyBytes[BML_KEY_A] = aDown ? 0x80 : 0;
            g_KeyboardState.Down[BML_KEY_A] = aDown ? TRUE : FALSE;
            g_KeyboardState.Pressed[BML_KEY_A] = aDown ? TRUE : FALSE;
            g_KeyboardState.Released[BML_KEY_A] = aDown ? FALSE : TRUE;
            g_KeyboardState.BufferEvents.assign(
                {{BML_KEY_A,
                  aDown ? BML_INPUT_KEY_PRESSED : BML_INPUT_KEY_RELEASED,
                  static_cast<uint32_t>(20 + frame)}});

            auto call = g_Gate.EnterCall();
            EXPECT_EQ(input.IsKeyDown(BML::Key::A), aDown);
            EXPECT_EQ(input.IsKeyPressed(BML::Key::A), aDown);
            EXPECT_EQ(input.IsKeyReleased(BML::Key::A), !aDown);
            EXPECT_EQ(input.IsKeyDown(BML::Key::A, BML::Input::ReadFlags::Raw), aDown);
        }
        EXPECT_EQ(g_HeapAllocCount.load(std::memory_order_relaxed), 0u);
    }

    (void)BML::Mod::Detail::Export<ProbeMod>::OnUnload(slot, 701);
    BML::Mod::Detail::Export<ProbeMod>::Destroy(slot);
}

} // namespace
