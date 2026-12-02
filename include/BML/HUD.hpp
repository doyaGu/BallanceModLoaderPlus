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
    BML::HudFlags Mode = BML::HudFlags::None;
};

namespace Detail {

inline const BML_UIInterface *Api() noexcept {
    constexpr size_t kMinSize =
        offsetof(BML_UIInterface, ShowFPS) + sizeof(((BML_UIInterface *)0)->ShowFPS);
    return BML::Detail::Bind<BML_UIInterface>(
        BML_UI_INTERFACE_ID, BML_UI_INTERFACE_MAJOR, kMinSize,
        +[](const BML_UIInterface *table) {
            return BML_IFACE_HAS(table, BML_UIInterface, ReadHUDState) &&
                   BML_IFACE_HAS(table, BML_UIInterface, AddMessage) &&
                   BML_IFACE_HAS(table, BML_UIInterface, ClearMessages) &&
                   BML_IFACE_HAS(table, BML_UIInterface, OpenModsMenu) &&
                   BML_IFACE_HAS(table, BML_UIInterface, CloseModsMenu) &&
                   BML_IFACE_HAS(table, BML_UIInterface, OpenMapMenu) &&
                   BML_IFACE_HAS(table, BML_UIInterface, CloseMapMenu) &&
                   BML_IFACE_HAS(table, BML_UIInterface, SetHUDMode) &&
                   BML_IFACE_HAS(table, BML_UIInterface, ShowTitle) &&
                   BML_IFACE_HAS(table, BML_UIInterface, ShowFPS);
        });
}

} // namespace Detail

// Game-thread loader HUD and overlay view.
class BML_DETAIL_MODULE_LOCAL View final {
public:
    explicit View(const BML::Context &context) noexcept
        : m_Context(context), m_Api(Detail::Api()) {}

    [[nodiscard]] bool IsValid() const noexcept { return m_Api && m_Context.IsValid(); }

    // Best-effort game-thread ingame message list output. Discards embedded NUL
    // or off-thread failures without returning a status.
    void ShowMessage(std::string_view message) const noexcept {
        try {
            if (!m_Api || !BML_IFACE_HAS(m_Api, BML_UIInterface, AddMessage) ||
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
            (m_Api && BML_IFACE_HAS(m_Api, BML_UIInterface, ClearMessages))
                ? m_Api->ClearMessages()
                : BML_ERROR_UNAVAILABLE);
    }

    [[nodiscard]] Result<State> ReadState() const noexcept {
        if (!m_Api || !BML_IFACE_HAS(m_Api, BML_UIInterface, ReadHUDState))
            return Result<State>::Failure(BML_ERROR_UNAVAILABLE);
        BML_UIHUDState state{};
        const int code = m_Api->ReadHUDState(&state);
        return code == BML_OK
                   ? Result<State>::Success(State{static_cast<BML::HudFlags>(state.Mode)})
                   : Result<State>::Failure(code);
    }

    [[nodiscard]] Result<BML::HudFlags> Mode() const noexcept {
        auto state = ReadState();
        return state ? Result<BML::HudFlags>::Success(state.Value().Mode)
                     : Result<BML::HudFlags>::Failure(state.Code());
    }

    // Persistent HUD visibility bitmask (writes ShowTitle/ShowFPS/ShowSR config).
    [[nodiscard]] Result<void> SetMode(BML::HudFlags flags) const noexcept {
        return BML::Detail::ToResult(
            (m_Api && BML_IFACE_HAS(m_Api, BML_UIInterface, SetHUDMode))
                ? m_Api->SetHUDMode(static_cast<int>(flags))
                : BML_ERROR_UNAVAILABLE);
    }

    // Temporary visibility overrides that do not modify persistent configuration.
    [[nodiscard]] Result<void> ShowTitle(bool visible) const noexcept {
        return BML::Detail::ToResult(
            (m_Api && BML_IFACE_HAS(m_Api, BML_UIInterface, ShowTitle))
                ? m_Api->ShowTitle(visible ? 1 : 0)
                : BML_ERROR_UNAVAILABLE);
    }

    [[nodiscard]] Result<void> ShowFPS(bool visible) const noexcept {
        return BML::Detail::ToResult(
            (m_Api && BML_IFACE_HAS(m_Api, BML_UIInterface, ShowFPS))
                ? m_Api->ShowFPS(visible ? 1 : 0)
                : BML_ERROR_UNAVAILABLE);
    }

    [[nodiscard]] Result<void> OpenModsMenu() const noexcept {
        return BML::Detail::ToResult(
            (m_Api && BML_IFACE_HAS(m_Api, BML_UIInterface, OpenModsMenu))
                ? m_Api->OpenModsMenu()
                : BML_ERROR_UNAVAILABLE);
    }

    [[nodiscard]] Result<void> CloseModsMenu() const noexcept {
        return BML::Detail::ToResult(
            (m_Api && BML_IFACE_HAS(m_Api, BML_UIInterface, CloseModsMenu))
                ? m_Api->CloseModsMenu()
                : BML_ERROR_UNAVAILABLE);
    }

    [[nodiscard]] Result<void> OpenMapMenu() const noexcept {
        return BML::Detail::ToResult(
            (m_Api && BML_IFACE_HAS(m_Api, BML_UIInterface, OpenMapMenu))
                ? m_Api->OpenMapMenu()
                : BML_ERROR_UNAVAILABLE);
    }

    [[nodiscard]] Result<void> CloseMapMenu() const noexcept {
        return BML::Detail::ToResult(
            (m_Api && BML_IFACE_HAS(m_Api, BML_UIInterface, CloseMapMenu))
                ? m_Api->CloseMapMenu()
                : BML_ERROR_UNAVAILABLE);
    }

    [[nodiscard]] Result<void> SkipNextRender() const noexcept {
        return BML::Detail::ToResult(
            (m_Api && BML_IFACE_HAS(m_Api, BML_UIInterface, SkipNextRender))
                ? m_Api->SkipNextRender(m_Context.Handle())
                : BML_ERROR_UNAVAILABLE);
    }

    [[nodiscard]] Result<void> SetWidescreenAdjustment(bool enabled) const noexcept {
        return BML::Detail::ToResult(
            (m_Api && BML_IFACE_HAS(m_Api, BML_UIInterface, SetWidescreenAdjustment))
                ? m_Api->SetWidescreenAdjustment(m_Context.Handle(), enabled ? 1u : 0u)
                : BML_ERROR_UNAVAILABLE);
    }

private:
    BML::Context m_Context;
    const BML_UIInterface *m_Api = nullptr;
};

} // namespace BML::HUD

inline BML::HUD::View BML::Mod::Context::HUD() const noexcept {
    return BML::HUD::View(*this);
}

#endif // BML_HUD_HPP
