#include "ModRuntimeTestPeerTu.h"

namespace BML::Tests {

const void *PeerTuSlotMapAddress() noexcept {
    return &BML::Mod::Detail::ModSlotMap::Instance();
}

std::string PeerTuReadOwnerId(const BML::Context &ctx) {
    return std::string(ctx.Mods().Id());
}

BML::Result<BML::EventHandle> PeerTuSubscribePauseLevel(const BML::Context &ctx, int *counter) {
    return ctx.Events().OnPauseLevel([counter] {
        if (counter)
            ++(*counter);
    });
}

bool PeerTuIsHandleValid(const BML::EventHandle &handle) noexcept {
    return handle.IsValid();
}

int PeerTuCancelHandle(BML::EventHandle &handle) noexcept {
    return handle.Cancel().Code();
}

} // namespace BML::Tests
