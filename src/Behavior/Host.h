#pragma once
#include "Loader/ModContext.h"
#include "Behavior/World.h"

namespace BML::Runtime {
using Detail::Guard;
enum class Access { Borrow, Callback, Inspect, Publish, Release };
inline bool Bound() { return BML_GetModContext() != nullptr; }
inline int CheckAccess(BML_ModContextHandle owner, Access) {
    auto *host = BML_GetModContext();
    if (!host)
        return BML_ERROR_FROZEN;
    if (!host->IsMainThread())
        return BML_ERROR_WRONG_THREAD;
    return host->HasBehaviorOwner(owner) ? BML_OK : BML_ERROR_INVALID_HANDLE;
}
template <class F> int Invoke(BML_ModContextHandle owner, Access access, F fn) {
    if (int rc = CheckAccess(owner, access))
        return rc;
    auto lock = BML_GetModContext()->GetModLoader().LockModInvocation();
    return Detail::Guard(fn);
}
} // namespace BML::Runtime
