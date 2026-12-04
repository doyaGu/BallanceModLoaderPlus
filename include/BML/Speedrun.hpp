#ifndef BML_SPEEDRUN_HPP
#define BML_SPEEDRUN_HPP

#include "BML/Context.hpp"
#include "BML/Speedrun.h"
#include "BML/Types.hpp"

#include <cstddef>

namespace BML::Speedrun {

namespace Detail {

inline const BML_SpeedrunInterfaceV2 *Api() noexcept {
    return BML::Detail::Bind<BML_SpeedrunInterfaceV2>(
        BML_SPEEDRUN_INTERFACE_ID, BML_SPEEDRUN_INTERFACE_MAJOR, BML_SPEEDRUN_INTERFACE_2_0_SIZE,
        +[](const BML_SpeedrunInterfaceV2 *table) {
            return BML_IFACE_HAS(table, BML_SpeedrunInterfaceV2, ReadTimerState) &&
                   BML_IFACE_HAS(table, BML_SpeedrunInterfaceV2, SetTimerVisible) &&
                   BML_IFACE_HAS(table, BML_SpeedrunInterfaceV2, ClearTimerVisibleOverride) &&
                   BML_IFACE_HAS(table, BML_SpeedrunInterfaceV2, StartTimer) &&
                   BML_IFACE_HAS(table, BML_SpeedrunInterfaceV2, PauseTimer) &&
                   BML_IFACE_HAS(table, BML_SpeedrunInterfaceV2, ResetTimer);
        });
}

} // namespace Detail

// Game-thread loader speedrun HUD timer view. Elapsed values are in milliseconds.
class BML_DETAIL_MODULE_LOCAL View final {
public:
    explicit View(const BML::Context &context) noexcept
        : m_Context(context), m_Api(Detail::Api()) {}

    [[nodiscard]] bool IsValid() const noexcept { return m_Api && m_Context.IsValid(); }

    [[nodiscard]] Result<float> Elapsed() const noexcept {
        if (!m_Api || !BML_IFACE_HAS(m_Api, BML_SpeedrunInterfaceV2, ReadTimerState))
            return Result<float>::Failure(BML_ERROR_UNAVAILABLE);
        BML_SpeedrunTimerState state{};
        const int code = m_Api->ReadTimerState(&state);
        return code == BML_OK ? Result<float>::Success(state.ElapsedTime)
                              : Result<float>::Failure(code);
    }

    // Owner-scoped temporary visibility override for the SR timer HUD element.
    [[nodiscard]] Result<void> SetVisible(bool visible) const noexcept {
        return BML::Detail::ToResult(
            (m_Api && BML_IFACE_HAS(m_Api, BML_SpeedrunInterfaceV2, SetTimerVisible))
                ? m_Api->SetTimerVisible(m_Context.Handle(), visible ? 1u : 0u)
                : BML_ERROR_UNAVAILABLE);
    }

    [[nodiscard]] Result<void> ClearVisibleOverride() const noexcept {
        return BML::Detail::ToResult(
            (m_Api && BML_IFACE_HAS(m_Api, BML_SpeedrunInterfaceV2, ClearTimerVisibleOverride))
                ? m_Api->ClearTimerVisibleOverride(m_Context.Handle())
                : BML_ERROR_UNAVAILABLE);
    }

    [[nodiscard]] Result<void> Start() const noexcept {
        return BML::Detail::ToResult(
            (m_Api && BML_IFACE_HAS(m_Api, BML_SpeedrunInterfaceV2, StartTimer))
                ? m_Api->StartTimer()
                : BML_ERROR_UNAVAILABLE);
    }

    [[nodiscard]] Result<void> Pause() const noexcept {
        return BML::Detail::ToResult(
            (m_Api && BML_IFACE_HAS(m_Api, BML_SpeedrunInterfaceV2, PauseTimer))
                ? m_Api->PauseTimer()
                : BML_ERROR_UNAVAILABLE);
    }

    [[nodiscard]] Result<void> Reset() const noexcept {
        return BML::Detail::ToResult(
            (m_Api && BML_IFACE_HAS(m_Api, BML_SpeedrunInterfaceV2, ResetTimer))
                ? m_Api->ResetTimer()
                : BML_ERROR_UNAVAILABLE);
    }

private:
    BML::Context m_Context;
    const BML_SpeedrunInterfaceV2 *m_Api = nullptr;
};

} // namespace BML::Speedrun

inline BML::Speedrun::View BML::Mod::Context::Speedrun() const noexcept {
    return BML::Speedrun::View(*this);
}

#endif // BML_SPEEDRUN_HPP
