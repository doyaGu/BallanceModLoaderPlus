#ifndef BML_TIME_HPP
#define BML_TIME_HPP

#include "BML/Context.hpp"
#include "BML/Time.h"
#include "BML/Types.hpp"

#include <cstddef>

namespace BML::Time {

using Clock = BML_TimeClock;
using ClockSnapshot = BML_TimeClock;

namespace Detail {

inline const BML_TimeInterface *Api() noexcept {
    constexpr size_t kMinSize =
        offsetof(BML_TimeInterface, ReadClock) + sizeof(((BML_TimeInterface *)0)->ReadClock);
    return BML::Detail::Bind<BML_TimeInterface>(
        BML_TIME_INTERFACE_ID, BML_TIME_INTERFACE_MAJOR, kMinSize,
        +[](const BML_TimeInterface *table) {
            return BML_IFACE_HAS(table, BML_TimeInterface, ReadClock);
        });
}

} // namespace Detail

// Game-thread CKTimeManager clock view. Millisecond units; MainTickCount wraps at 2^32.
class BML_DETAIL_MODULE_LOCAL View final {
public:
    explicit View(const Mod::Context &context) noexcept
        : m_Context(context), m_Api(Detail::Api()) {}

    [[nodiscard]] bool IsValid() const noexcept { return m_Api && m_Context.IsValid(); }

    [[nodiscard]] Result<ClockSnapshot> Clock() const noexcept {
        if (!m_Api || !BML_IFACE_HAS(m_Api, BML_TimeInterface, ReadClock))
            return Result<ClockSnapshot>::Failure(BML_ERROR_UNAVAILABLE);
        ClockSnapshot value{};
        const int code = m_Api->ReadClock(&value);
        return code == BML_OK ? Result<ClockSnapshot>::Success(value)
                              : Result<ClockSnapshot>::Failure(code);
    }

private:
    Mod::Context m_Context;
    const BML_TimeInterface *m_Api = nullptr;
};

// Transitional free helper retained until Phase 4 cleanup.
[[nodiscard]] inline int ReadClock(Clock &out) {
    const BML_TimeInterface *time = Detail::Api();
    if (!BML_IFACE_HAS(time, BML_TimeInterface, ReadClock))
        return BML_ERROR_NOT_FOUND;
    return time->ReadClock(&out);
}

} // namespace BML::Time

inline BML::Time::View BML::Mod::Context::Time() const noexcept {
    return BML::Time::View(*this);
}

#endif // BML_TIME_HPP
