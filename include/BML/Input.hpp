#ifndef BML_INPUT_HPP
#define BML_INPUT_HPP

#include "BML/Context.hpp"
#include "BML/Input.h"
#include "BML/Types.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <new>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace BML::Input {

enum class ReadFlags : uint32_t {
    Filtered = 0u,
    Raw = BML_INPUT_RAW,
};

[[nodiscard]] constexpr ReadFlags operator|(ReadFlags lhs, ReadFlags rhs) noexcept {
    return static_cast<ReadFlags>(static_cast<uint32_t>(lhs) | static_cast<uint32_t>(rhs));
}

[[nodiscard]] constexpr ReadFlags operator&(ReadFlags lhs, ReadFlags rhs) noexcept {
    return static_cast<ReadFlags>(static_cast<uint32_t>(lhs) & static_cast<uint32_t>(rhs));
}

struct BML_DETAIL_MODULE_LOCAL KeyboardSnapshot {
    bool Attached = false;
    bool RepetitionEnabled = false;
    std::array<BML_InputKeyState, 256> Keys{};
    size_t KeyCount = 0;
    std::vector<BML_InputKeyEvent> Events;

    [[nodiscard]] bool IsKeyDown(BML::Key key) const noexcept {
        const auto index = static_cast<uint32_t>(key);
        return index < KeyCount && Keys[index].Down != 0;
    }

    [[nodiscard]] bool IsKeyUp(BML::Key key) const noexcept {
        const auto index = static_cast<uint32_t>(key);
        return index >= KeyCount || Keys[index].Up != 0;
    }

    [[nodiscard]] bool IsKeyPressed(BML::Key key) const noexcept {
        const auto index = static_cast<uint32_t>(key);
        return index < KeyCount && Keys[index].Pressed != 0;
    }

    [[nodiscard]] bool IsKeyReleased(BML::Key key) const noexcept {
        const auto index = static_cast<uint32_t>(key);
        return index < KeyCount && Keys[index].Released != 0;
    }

    [[nodiscard]] bool IsKeyToggled(BML::Key key) const noexcept {
        const auto index = static_cast<uint32_t>(key);
        return index < KeyCount && Keys[index].Toggled != 0;
    }
};

using MouseState = BML_InputMouseState;
using JoystickState = BML_InputJoystickState;
using CursorState = BML_InputCursorState;

class View;
class ScopedBlock;

class BML_DETAIL_MODULE_LOCAL BlockHandle final {
public:
    BlockHandle() noexcept = default;
    BlockHandle(const BlockHandle &) = delete;
    BlockHandle &operator=(const BlockHandle &) = delete;

    BlockHandle(BlockHandle &&other) noexcept
        : m_Context(other.m_Context),
          m_Api(other.m_Api),
          m_Handle(std::exchange(other.m_Handle, 0)) {}

    BlockHandle &operator=(BlockHandle &&other) noexcept {
        if (this != &other) {
            if (m_Handle != 0)
                (void)Release();
            m_Context = other.m_Context;
            m_Api = other.m_Api;
            m_Handle = std::exchange(other.m_Handle, 0);
        }
        return *this;
    }

    [[nodiscard]] bool IsValid() const noexcept { return m_Handle != 0 && m_Context.IsValid(); }
    [[nodiscard]] BML_InputBlockHandle NativeHandle() const noexcept { return m_Handle; }

    [[nodiscard]] Result<void> Release() noexcept {
        if (m_Handle == 0)
            return BML::Detail::ToResult(BML_OK);
        if (!m_Api)
            return BML::Detail::ToResult(BML_ERROR_UNAVAILABLE);
        const int code = m_Api->ReleaseBlock(m_Context.Handle(), m_Handle);
        if (code == BML_OK || code == BML_ERROR_INVALID_HANDLE) {
            m_Handle = 0;
            return BML::Detail::ToResult(BML_OK);
        }
        // Preserve handle on recoverable failures such as BML_ERROR_WRONG_THREAD.
        return BML::Detail::ToResult(code);
    }

private:
    friend class View;
    friend class ScopedBlock;

    BlockHandle(BML::Context ctx, const BML_InputInterface *api,
                BML_InputBlockHandle handle) noexcept
        : m_Context(ctx), m_Api(api), m_Handle(handle) {}

    BML::Context m_Context;
    const BML_InputInterface *m_Api = nullptr;
    BML_InputBlockHandle m_Handle = 0;
};

class BML_DETAIL_MODULE_LOCAL ScopedBlock final {
public:
    ScopedBlock() noexcept = default;
    ~ScopedBlock() noexcept { (void)m_Handle.Release(); }

    ScopedBlock(const ScopedBlock &) = delete;
    ScopedBlock &operator=(const ScopedBlock &) = delete;

    ScopedBlock(ScopedBlock &&) noexcept = default;

    ScopedBlock &operator=(ScopedBlock &&other) noexcept {
        if (this != &other) {
            (void)m_Handle.Release();
            m_Handle = std::move(other.m_Handle);
        }
        return *this;
    }

    [[nodiscard]] bool IsActive() const noexcept { return m_Handle.IsValid(); }
    [[nodiscard]] explicit operator bool() const noexcept { return IsActive(); }
    [[nodiscard]] Result<void> Release() noexcept { return m_Handle.Release(); }

private:
    friend class View;

    explicit ScopedBlock(BlockHandle handle) noexcept : m_Handle(std::move(handle)) {}

    BlockHandle m_Handle;
};

class BML_DETAIL_MODULE_LOCAL View {
public:
    explicit View(const BML::Context &context) noexcept
        : m_Context(context),
          m_Api(BML::Detail::Bind<BML_InputInterface>(
              BML_INPUT_INTERFACE_ID, 1, BML_INPUT_INTERFACE_1_0_SIZE,
              +[](const BML_InputInterface *table) {
                  return BML_IFACE_HAS(table, BML_InputInterface, ReadKeyboard) &&
                         BML_IFACE_HAS(table, BML_InputInterface, ReadMouse) &&
                         BML_IFACE_HAS(table, BML_InputInterface, ReadJoystick) &&
                         BML_IFACE_HAS(table, BML_InputInterface, GetKeyName) &&
                         BML_IFACE_HAS(table, BML_InputInterface, GetKeyFromName) &&
                         BML_IFACE_HAS(table, BML_InputInterface, EnableKeyboardRepetition) &&
                         BML_IFACE_HAS(table, BML_InputInterface, AcquireBlock) &&
                         BML_IFACE_HAS(table, BML_InputInterface, ReleaseBlock) &&
                         BML_IFACE_HAS(table, BML_InputInterface, ReadBlockCount) &&
                         BML_IFACE_HAS(table, BML_InputInterface, Pause) &&
                         BML_IFACE_HAS(table, BML_InputInterface, ReadCursor) &&
                         BML_IFACE_HAS(table, BML_InputInterface, ShowCursor) &&
                         BML_IFACE_HAS(table, BML_InputInterface, SetSystemCursor);
              })) {}

    // Lightweight scalar single-key queries project directly from the host state
    // without copying a KeyboardSnapshot or performing SDK heap allocations.
    [[nodiscard]] bool IsKeyDown(BML::Key key,
                                 ReadFlags flags = ReadFlags::Filtered) const noexcept {
        BML_InputKeyboardState state{};
        if (!ReadKeyboardRaw(flags, state))
            return false;
        const auto index = static_cast<uint32_t>(key);
        return state.Keys && index < state.KeyCount && state.Keys[index].Down != 0;
    }

    [[nodiscard]] bool IsKeyUp(BML::Key key,
                               ReadFlags flags = ReadFlags::Filtered) const noexcept {
        BML_InputKeyboardState state{};
        if (!ReadKeyboardRaw(flags, state))
            return false;
        const auto index = static_cast<uint32_t>(key);
        return !state.Keys || index >= state.KeyCount || state.Keys[index].Up != 0;
    }

    [[nodiscard]] bool IsKeyPressed(BML::Key key,
                                    ReadFlags flags = ReadFlags::Filtered) const noexcept {
        BML_InputKeyboardState state{};
        if (!ReadKeyboardRaw(flags, state))
            return false;
        const auto index = static_cast<uint32_t>(key);
        return state.Keys && index < state.KeyCount && state.Keys[index].Pressed != 0;
    }

    [[nodiscard]] bool IsKeyReleased(BML::Key key,
                                     ReadFlags flags = ReadFlags::Filtered) const noexcept {
        BML_InputKeyboardState state{};
        if (!ReadKeyboardRaw(flags, state))
            return false;
        const auto index = static_cast<uint32_t>(key);
        return state.Keys && index < state.KeyCount && state.Keys[index].Released != 0;
    }

    [[nodiscard]] bool IsKeyToggled(BML::Key key,
                                      ReadFlags flags = ReadFlags::Filtered) const noexcept {
        BML_InputKeyboardState state{};
        if (!ReadKeyboardRaw(flags, state))
            return false;
        const auto index = static_cast<uint32_t>(key);
        return state.Keys && index < state.KeyCount && state.Keys[index].Toggled != 0;
    }

    [[nodiscard]] Result<KeyboardSnapshot> Keyboard(
        ReadFlags flags = ReadFlags::Filtered) const try {
        BML_InputKeyboardState value{};
        value.StructSize = sizeof(value);
        const int code = m_Api ? m_Api->ReadKeyboard(m_Context.Handle(),
                                                     static_cast<uint32_t>(flags), &value)
                               : BML_ERROR_UNAVAILABLE;
        if (code != BML_OK)
            return Result<KeyboardSnapshot>::Failure(code);

        KeyboardSnapshot snapshot;
        snapshot.Attached = value.Attached != 0;
        snapshot.RepetitionEnabled = value.RepetitionEnabled != 0;
        snapshot.KeyCount = (std::min)(value.KeyCount, snapshot.Keys.size());
        if (value.Keys && snapshot.KeyCount > 0)
            std::copy_n(value.Keys, snapshot.KeyCount, snapshot.Keys.data());
        if (value.Events && value.EventCount > 0)
            snapshot.Events.assign(value.Events, value.Events + value.EventCount);
        return Result<KeyboardSnapshot>::Success(std::move(snapshot));
    } catch (const std::bad_alloc &) {
        return Result<KeyboardSnapshot>::Failure(BML_ERROR_OUT_OF_MEMORY);
    } catch (...) {
        return Result<KeyboardSnapshot>::Failure(BML_ERROR_FAIL);
    }

    [[nodiscard]] Result<MouseState> Mouse(
        ReadFlags flags = ReadFlags::Filtered) const noexcept {
        MouseState value{};
        value.StructSize = sizeof(value);
        const int code = m_Api ? m_Api->ReadMouse(m_Context.Handle(),
                                                  static_cast<uint32_t>(flags), &value)
                               : BML_ERROR_UNAVAILABLE;
        return code == BML_OK ? Result<MouseState>::Success(value)
                              : Result<MouseState>::Failure(code);
    }

    [[nodiscard]] Result<JoystickState> Joystick(
        uint32_t index = 0, ReadFlags flags = ReadFlags::Filtered) const noexcept {
        JoystickState value{};
        value.StructSize = sizeof(value);
        const int code =
            m_Api ? m_Api->ReadJoystick(m_Context.Handle(), index, static_cast<uint32_t>(flags),
                                        &value)
                  : BML_ERROR_UNAVAILABLE;
        return code == BML_OK ? Result<JoystickState>::Success(value)
                              : Result<JoystickState>::Failure(code);
    }

    [[nodiscard]] Result<std::string> KeyName(BML::Key key) const try {
        return BML::Detail::ReadBuffer<std::string>([&](char *p, size_t n, size_t *required) {
            return m_Api ? m_Api->GetKeyName(m_Context.Handle(), static_cast<uint32_t>(key), p, n,
                                             required)
                         : BML_ERROR_UNAVAILABLE;
        });
    } catch (const std::bad_alloc &) {
        return Result<std::string>::Failure(BML_ERROR_OUT_OF_MEMORY);
    } catch (...) {
        return Result<std::string>::Failure(BML_ERROR_FAIL);
    }

    [[nodiscard]] Result<BML::Key> KeyFromName(std::string_view name) const try {
        if (!BML::Detail::IsText(name))
            return Result<BML::Key>::Failure(BML_ERROR_INVALID_PARAMETER);
        const std::string text(name);
        uint32_t key = 0;
        const int code = m_Api ? m_Api->GetKeyFromName(m_Context.Handle(), text.c_str(), &key)
                               : BML_ERROR_UNAVAILABLE;
        return code == BML_OK ? Result<BML::Key>::Success(static_cast<BML::Key>(key))
                              : Result<BML::Key>::Failure(code);
    } catch (const std::bad_alloc &) {
        return Result<BML::Key>::Failure(BML_ERROR_OUT_OF_MEMORY);
    } catch (...) {
        return Result<BML::Key>::Failure(BML_ERROR_FAIL);
    }

    [[nodiscard]] Result<void> EnableKeyboardRepetition(bool enable = true) const noexcept {
        return BML::Detail::ToResult(
            m_Api ? m_Api->EnableKeyboardRepetition(m_Context.Handle(), enable ? 1u : 0u)
                  : BML_ERROR_UNAVAILABLE);
    }

    [[nodiscard]] Result<ScopedBlock> BlockScoped(BML::InputMask mask) const noexcept {
        auto handle = AcquireBlock(mask);
        if (!handle)
            return Result<ScopedBlock>::Failure(handle.Code(), handle.Error());
        return Result<ScopedBlock>::Success(ScopedBlock(std::move(handle.Value())));
    }

    [[nodiscard]] Result<BlockHandle> AcquireBlock(BML::InputMask mask) const noexcept {
        BML_InputBlockHandle block = 0;
        const int code = m_Api ? m_Api->AcquireBlock(m_Context.Handle(),
                                                     static_cast<uint32_t>(mask), &block)
                               : BML_ERROR_UNAVAILABLE;
        return code == BML_OK ? Result<BlockHandle>::Success(BlockHandle(m_Context, m_Api, block))
                              : Result<BlockHandle>::Failure(code);
    }

    [[nodiscard]] Result<uint32_t> BlockCount(BML::InputDevice device) const noexcept {
        uint32_t count = 0;
        const int code = m_Api ? m_Api->ReadBlockCount(m_Context.Handle(),
                                                       static_cast<uint32_t>(device), &count)
                               : BML_ERROR_UNAVAILABLE;
        return code == BML_OK ? Result<uint32_t>::Success(count)
                              : Result<uint32_t>::Failure(code);
    }

    // Operates global InputHook pause state (unrelated to Gameplay::View::IsPaused).
    // No IsPaused() getter exists on BML_InputInterface.
    [[nodiscard]] Result<void> SetPaused(bool pause) const noexcept {
        return BML::Detail::ToResult(m_Api ? m_Api->Pause(m_Context.Handle(), pause ? 1u : 0u)
                                           : BML_ERROR_UNAVAILABLE);
    }

    [[nodiscard]] Result<CursorState> Cursor() const noexcept {
        CursorState value{};
        value.StructSize = sizeof(value);
        const int code =
            m_Api ? m_Api->ReadCursor(m_Context.Handle(), &value) : BML_ERROR_UNAVAILABLE;
        return code == BML_OK ? Result<CursorState>::Success(value)
                              : Result<CursorState>::Failure(code);
    }

    [[nodiscard]] Result<void> ShowCursor(bool visible) const noexcept {
        return BML::Detail::ToResult(
            m_Api ? m_Api->ShowCursor(m_Context.Handle(), visible ? 1u : 0u)
                  : BML_ERROR_UNAVAILABLE);
    }

    [[nodiscard]] Result<void> SetSystemCursor(BML::CursorShape shape) const noexcept {
        return BML::Detail::ToResult(
            m_Api ? m_Api->SetSystemCursor(m_Context.Handle(), static_cast<uint32_t>(shape))
                  : BML_ERROR_UNAVAILABLE);
    }

private:
    bool ReadKeyboardRaw(ReadFlags flags, BML_InputKeyboardState &out) const noexcept {
        if (!m_Api)
            return false;
        out = {};
        out.StructSize = sizeof(out);
        return m_Api->ReadKeyboard(m_Context.Handle(), static_cast<uint32_t>(flags), &out) ==
               BML_OK;
    }

    BML::Context m_Context;
    const BML_InputInterface *m_Api;
};

} // namespace BML::Input

namespace BML {
using InputReadFlags = Input::ReadFlags;
} // namespace BML

inline BML::Input::View BML::Mod::Context::Input() const noexcept {
    return BML::Input::View(*this);
}

#endif // BML_INPUT_HPP
