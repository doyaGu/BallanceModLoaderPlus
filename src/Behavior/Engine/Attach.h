#pragma once
#include "CKAll.h"
#include <algorithm>
#include <vector>

namespace BML::GraphDetail {

// ATTACH can change priorities and even the relationship that CK just created.
// Preserve the old relative order for ties, using the final callback priorities.
inline CKERROR AddChild(CKBehavior *graph, CKBehavior *node) {
    if (!graph || !node || graph == node || graph->GetType() == CKBEHAVIORTYPE_BASE)
        return CKERR_INVALIDPARAMETER;
    auto *parent = node->GetParent();
    if (parent && parent != graph)
        return CKERR_INVALIDPARAMETER;
    std::vector<CKBehavior *> order;
    order.reserve(graph->GetSubBehaviorCount() + 1);
    for (int i = 0; i < graph->GetSubBehaviorCount(); ++i) {
        auto *current = graph->GetSubBehavior(i);
        if (!current || current == node)
            return CKERR_INVALIDPARAMETER;
        order.push_back(current);
    }
    order.push_back(node);

    // Retail CK lacks MoveSubBehavior and ignores SetParent(nullptr).
    struct Retail : CKBehavior {
        static auto *Data(CKBehavior *g) { return g->*(&Retail::m_GraphData); }

        static void Parent(CKBehavior *n, CKBehavior *p) {
            n->*(&Retail::m_BehParent) = p ? p->GetID() : 0;
        }
    };
    auto arrange = [&] {
        int count = graph->GetSubBehaviorCount();
        if (count != int(order.size()))
            return false;
        for (auto *item : order) {
            int i = 0;
            while (i < count && graph->GetSubBehavior(i) != item)
                ++i;
            if (i == count)
                return false;
        }
        std::stable_sort(order.begin(), order.end(), [](CKBehavior *a, CKBehavior *b) {
            return a->GetPriority() > b->GetPriority();
        });
        for (int i = 0; i < count; ++i) {
            Retail::Data(graph)->m_SubBehaviors[i] = order[i];
        }
        return true;
    };
    auto *owner = node->GetOwner();
    auto flags = node->GetFlags();
    auto compatible = graph->GetCompatibleClassID();
    CKERROR result = graph->AddSubBehavior(node);
    if (result != CK_OK)
        return result;
    if (node->GetParent() == graph && arrange())
        return CK_OK;

    for (int i = 0; i < graph->GetSubBehaviorCount(); ++i) {
        if (graph->GetSubBehavior(i) == node) {
            graph->RemoveSubBehavior(i);
            break;
        }
    }
    Retail::Parent(node, parent);
    node->SetOwner(owner, TRUE);
    node->SetFlags(flags);
    order.erase(std::find(order.begin(), order.end(), node));
    if (arrange())
        graph->SetCompatibleClassID(compatible);
    return CKERR_INVALIDOBJECT;
}
} // namespace BML::GraphDetail
