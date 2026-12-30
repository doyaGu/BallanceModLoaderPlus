#pragma once
#include <BML/Behavior.hpp>

namespace BML::BehaviorDetail {
// Reuse the C recipes for the descriptor. A C++ result extractor is attached
// separately, so erasure always leaves an ordinary, independently usable value.
template <class Fn> Behavior Describe(Fn make) {
    struct Recipe final : Behavior {
        explicit Recipe(Fn &build) {
            BML_BehaviorRequest request{};
            handle.table = Api();
            handle.status = handle.table ? build(handle.table, &request) : BML_ERROR_UNAVAILABLE;
            handle.id = request.Description;
        }
    };

    return Recipe(make);
}

template <class Fn> TypedBehavior<void> Action(Fn make) {
    return {Describe(make), [](const Outputs &) { return Result<void>::Success(); }};
}
} // namespace BML::BehaviorDetail
