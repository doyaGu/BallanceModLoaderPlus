#pragma once
#include <memory>
#include "CKAll.h"

namespace BML::GraphDetail {
// Private operations on an already open World change. No new Engine export.
int Adopt(uint64_t key, CKBehavior *parent, CKBehavior *node, std::shared_ptr<void> storage);
int DisconnectInput(uint64_t key, CKParameterIn *input);
int DisconnectStorage(uint64_t key, CKParameterOut *source, CKParameter *target);
void RequestClose(uint64_t who, uint64_t key) noexcept;
bool RetiringLocal(CKParameter *storage);
bool OwnsSubgraph(uint64_t key, CKBehavior *node);
bool InFlight(CKBehavior *root);
CKBehavior *Loading() noexcept;
bool Blocked(CKBehavior *root);
} // namespace BML::GraphDetail
