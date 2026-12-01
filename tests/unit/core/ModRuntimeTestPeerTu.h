#ifndef BML_TESTS_MOD_RUNTIME_TEST_PEER_TU_H
#define BML_TESTS_MOD_RUNTIME_TEST_PEER_TU_H

#include "BML/Mod.hpp"

#include <string>

namespace BML::Tests {

const void *PeerTuSlotMapAddress() noexcept;
std::string PeerTuReadOwnerId(const BML::Context &ctx);
BML::Result<BML::EventHandle> PeerTuSubscribePauseLevel(const BML::Context &ctx, int *counter);
bool PeerTuIsHandleValid(const BML::EventHandle &handle) noexcept;
int PeerTuCancelHandle(BML::EventHandle &handle) noexcept;

} // namespace BML::Tests

#endif // BML_TESTS_MOD_RUNTIME_TEST_PEER_TU_H
