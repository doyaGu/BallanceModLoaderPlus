#ifndef BML_HUD_HPP
#define BML_HUD_HPP

#include "BML/Context.hpp"
#include "BML/Detail/Format.hpp"
#include "BML/Types.hpp"
#include "BML/UI.h"

#include <new>
#include <string>
#include <string_view>
#include <utility>

namespace BML::HUD {

struct State {
    BML::HudFlags ConfiguredMode = BML::HudFlags::None;
    BML::HudFlags EffectiveMode = BML::HudFlags::None;
};

struct InputCapture {
    bool WantCaptureMouse = false;
    bool WantCaptureKeyboard = false;
};

namespace Detail {

inline const BML_UIInterfaceV2 *Api() noexcept {
    return BML::Detail::Bind<BML_UIInterfaceV2>(
        BML_UI_INTERFACE_ID, BML_UI_INTERFACE_MAJOR, BML_UI_INTERFACE_2_0_SIZE,
        +[](const BML_UIInterfaceV2 *table) {
            return BML_IFACE_HAS(table, BML_UIInterfaceV2, ReadHUDState) &&
                   BML_IFACE_HAS(table, BML_UIInterfaceV2, AddMessage) &&
                   BML_IFACE_HAS(table, BML_UIInterfaceV2, ClearMessages) &&
                   BML_IFACE_HAS(table, BML_UIInterfaceV2, SetHUDMode) &&
                   BML_IFACE_HAS(table, BML_UIInterfaceV2, SetHUDElementOverride) &&
                   BML_IFACE_HAS(table, BML_UIInterfaceV2, ClearHUDElementOverride) &&
                   BML_IFACE_HAS(table, BML_UIInterfaceV2, ClearAllHUDOverrides) &&
                   BML_IFACE_HAS(table, BML_UIInterfaceV2, ReadInputCapture);
        });
}

} // namespace Detail

// Game-thread loader HUD, message list, and published capture snapshot view.
class BML_DETAIL_MODULE_LOCAL View final {
public:
    explicit View(const BML::Context &context) noexcept
        : m_Context(context), m_Api(Detail::Api()) {}

    [[nodiscard]] bool IsValid() const noexcept { return m_Api && m_Context.IsValid(); }

    // Best-effort game-thread ingame message list output. Discards embedded NUL
    // or off-thread failures without returning a status.
    void ShowMessage(std::string_view message) const noexcept {
        try {
            if (!m_Api || !BML_IFACE_HAS(m_Api, BML_UIInterfaceV2, AddMessage) ||
                !BML::Detail::IsText(message))
                return;
            const std::string text(message);
            (void)m_Api->AddMessage(text.c_str());
        } catch (...) {
        }
    }

#if BML_HAS_STD_FORMAT
    template <class... Args>
        requires (sizeof...(Args) > 0)
    void ShowMessage(std::format_string<Args...> fmt, Args &&...args) const noexcept {
        BML::Detail::FormatTo([this](std::string_view text) noexcept { ShowMessage(text); }, fmt,
                              std::forward<Args>(args)...);
    }
#endif

    [[nodiscard]] Result<void> ClearMessages() const noexcept {
        return BML::Detail::ToResult(
            (m_Api && BML_IFACE_HAS(m_Api, BML_UIInterfaceV2, ClearMessages))
                ? m_Api->ClearMessages()
                : BML_ERROR_UNAVAILABLE);
    }

    [[nodiscard]] Result<State> ReadState() const noexcept {
        if (!m_Api || !BML_IFACE_HAS(m_Api, BML_UIInterfaceV2, ReadHUDState))
            return Result<State>::Failure(BML_ERROR_UNAVAILABLE);
        BML_UIHUDState state{};
        state.StructSize = sizeof(state);
        const int code = m_Api->ReadHUDState(&state);
        return code == BML_OK
                   ? Result<State>::Success(
                         State{static_cast<BML::HudFlags>(state.ConfiguredMode),
                               static_cast<BML::HudFlags>(state.EffectiveMode)})
                   : Result<State>::Failure(code);
    }

    [[nodiscard]] Result<BML::HudFlags> ConfiguredMode() const noexcept {
        auto state = ReadState();
        return state ? Result<BML::HudFlags>::Success(state.Value().ConfiguredMode)
                     : Result<BML::HudFlags>::Failure(state.Code());
    }

    [[nodiscard]] Result<BML::HudFlags> EffectiveMode() const noexcept {
        auto state = ReadState();
        return state ? Result<BML::HudFlags>::Success(state.Value().EffectiveMode)
                     : Result<BML::HudFlags>::Failure(state.Code());
    }

    [[nodiscard]] Result<BML::HudFlags> Mode() const noexcept { return ConfiguredMode(); }

    // Persistent HUD visibility bitmask (writes ShowTitle/ShowFPS/ShowSRTimer config only).
    [[nodiscard]] Result<void> SetMode(BML::HudFlags flags) const noexcept {
        return BML::Detail::ToResult(
            (m_Api && BML_IFACE_HAS(m_Api, BML_UIInterfaceV2, SetHUDMode))
                ? m_Api->SetHUDMode(m_Context.Handle(), static_cast<int>(flags))
                : BML_ERROR_UNAVAILABLE);
    }

    // Owner-scoped temporary visibility overrides (do not write config; restored on clear/unload).
    [[nodiscard]] Result<void> ShowTitle(bool visible) const noexcept {
        return SetElementOverride(BML_UI_HUD_TITLE, visible);
    }

    [[nodiscard]] Result<void> ShowFPS(bool visible) const noexcept {
        return SetElementOverride(BML_UI_HUD_FPS, visible);
    }

    [[nodiscard]] Result<void> ShowSRTimer(bool visible) const noexcept {
        return SetElementOverride(BML_UI_HUD_SR, visible);
    }

    [[nodiscard]] Result<void> ClearTitleOverride() const noexcept {
        return ClearElementOverride(BML_UI_HUD_TITLE);
    }

    [[nodiscard]] Result<void> ClearFPSOverride() const noexcept {
        return ClearElementOverride(BML_UI_HUD_FPS);
    }

    [[nodiscard]] Result<void> ClearSRTimerOverride() const noexcept {
        return ClearElementOverride(BML_UI_HUD_SR);
    }

    [[nodiscard]] Result<void> ClearOverrides() const noexcept {
        return BML::Detail::ToResult(
            (m_Api && BML_IFACE_HAS(m_Api, BML_UIInterfaceV2, ClearAllHUDOverrides))
                ? m_Api->ClearAllHUDOverrides(m_Context.Handle())
                : BML_ERROR_UNAVAILABLE);
    }

    [[nodiscard]] Result<InputCapture> ReadInputCapture() const noexcept {
        if (!m_Api || !BML_IFACE_HAS(m_Api, BML_UIInterfaceV2, ReadInputCapture))
            return Result<InputCapture>::Failure(BML_ERROR_UNAVAILABLE);
        BML_UIInputCapture capture{};
        capture.StructSize = sizeof(capture);
        const int code = m_Api->ReadInputCapture(&capture);
        return code == BML_OK
                   ? Result<InputCapture>::Success(
                         InputCapture{capture.WantCaptureMouse != 0,
                                      capture.WantCaptureKeyboard != 0})
                   : Result<InputCapture>::Failure(code);
    }

private:
    [[nodiscard]] Result<void> SetElementOverride(uint32_t element, bool visible) const noexcept {
        return BML::Detail::ToResult(
            (m_Api && BML_IFACE_HAS(m_Api, BML_UIInterfaceV2, SetHUDElementOverride))
                ? m_Api->SetHUDElementOverride(m_Context.Handle(), element, visible ? 1u : 0u)
                : BML_ERROR_UNAVAILABLE);
    }

    [[nodiscard]] Result<void> ClearElementOverride(uint32_t element) const noexcept {
        return BML::Detail::ToResult(
            (m_Api && BML_IFACE_HAS(m_Api, BML_UIInterfaceV2, ClearHUDElementOverride))
                ? m_Api->ClearHUDElementOverride(m_Context.Handle(), element)
                : BML_ERROR_UNAVAILABLE);
    }

    BML::Context m_Context;
    const BML_UIInterfaceV2 *m_Api = nullptr;
};

} // namespace BML::HUD

inline BML::HUD::View BML::Mod::Context::HUD() const noexcept {
    return BML::HUD::View(*this);
}

#endif // BML_HUD_HPP
