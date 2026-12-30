#pragma once

#include "CKAll.h"
#include <BML/Behavior.hpp>
#include <cstring>

// Called only for named system scripts at load time. Two live scripts with
// the same name must not silently steal each other's system registrations.
inline bool UniqueGameScript(CKContext *ck, CKBehavior *script) {
    const int count = ck->GetObjectsCountByClassID(CKCID_BEHAVIOR);
    const auto *ids = ck->GetObjectsListByClassID(CKCID_BEHAVIOR);
    for (int i = 0; i < count; ++i) {
        auto *other = CKBehavior::Cast(ck->GetObject(ids[i]));
        if (other && other != script && other->GetType() == CKBEHAVIORTYPE_SCRIPT &&
            other->GetName() && !std::strcmp(script->GetName(), other->GetName()))
            return false;
    }
    return true;
}

namespace BML::GameScript {
inline Guid Type(CKGUID guid) { return {guid.d1, guid.d2}; }

// A missing child leaves an invalid snapshot. The caller checks the leaf before
// editing, so a failed lookup can never change the parent graph instead.
inline GraphSnapshot Child(const GraphSnapshot &graph, std::string_view name) {
    auto node = graph.FindUnique(name);
    return node ? node->Inspect().ValueOr({}) : GraphSnapshot{};
}
} // namespace BML::GameScript
