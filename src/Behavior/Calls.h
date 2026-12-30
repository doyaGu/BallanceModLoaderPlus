#pragma once
#include <BML/Behavior.h>

namespace BML::BehaviorRuntime {
const BML_BehaviorInterface &Calls() noexcept;
// Main thread only. A close followed by a new snapshot needs synchronous graph access.
bool CanEditNow() noexcept;
// One frame at the main-thread scheduling point. Reentry is ignored.
void Advance() noexcept;
// Queue the affected executions without tearing down CK objects in a delete callback.
void Deleted(uint32_t slot) noexcept;
void Retire(BML_ModContextHandle context) noexcept;
} // namespace BML::BehaviorRuntime
