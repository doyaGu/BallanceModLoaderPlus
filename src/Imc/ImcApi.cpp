#include "Imc/ImcRuntime.h"
#include "Loader/ModContext.h"

#include <new>
#include <type_traits>

namespace {

using Runtime = BML::ImcRuntime;

// Borrow the runtime for the whole call, including any inline callbacks.
// Response writers operate on the buffer supplied to the handler.
template <auto Operation, class... Args>
int BML_CDECL Invoke(Args... args) noexcept {
    try {
        ModContextLease host;
        if constexpr (std::is_member_function_pointer_v<decltype(Operation)>)
            return host ? (host->GetImcRuntime().*Operation)(args...) : BML_ERROR_FROZEN;
        else
            return Operation(args...);
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
}

int BML_CDECL OpenImcClient(BML_ModContextHandle token, BML_ImcClient *out) {
    if (!out)
        return BML_ERROR_INVALID_PARAMETER;
    *out = nullptr;
    try {
        ModContextLease host;
        if (!host || !host->AreModsLoaded())
            return BML_ERROR_FROZEN;
        if (!host->IsMainThread())
            return BML_ERROR_WRONG_THREAD;
        const auto *owner = host->FindContextOwner(token);
        return owner ? host->GetImcRuntime().OpenClient(*owner, out) : BML_ERROR_INVALID_HANDLE;
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
}

} // namespace

const BML_Imc BML::ImcInterface = {
    BML_IFACE_HEADER(BML_Imc, BML_IMC_INTERFACE_ID, BML_IMC_INTERFACE_MAJOR, BML_IMC_INTERFACE_MINOR),
    OpenImcClient,
    Invoke<&Runtime::CloseClient>,
    Invoke<&Runtime::GetRpcId>,
    Invoke<&Runtime::GetTopicId>,
    Invoke<&Runtime::GetPayloadTypeId>,
    Invoke<&Runtime::IsRpcAvailable>,
    Invoke<&Runtime::RegisterRpc>,
    Invoke<&Runtime::UnregisterRpc>,
    Invoke<&Runtime::CallRpc>,
    Invoke<&Runtime::ResponseReserve>,
    Invoke<&Runtime::ResponseCommit>,
    Invoke<&Runtime::ResponseWrite>,
    Invoke<&Runtime::FutureGetState>,
    Invoke<&Runtime::FutureAwait>,
    Invoke<&Runtime::FutureCancel>,
    Invoke<&Runtime::FutureGetResult>,
    Invoke<&Runtime::FutureGetError>,
    Invoke<&Runtime::FutureOnComplete>,
    Invoke<&Runtime::FutureRelease>,
    Invoke<&Runtime::Subscribe>,
    Invoke<&Runtime::Unsubscribe>,
    Invoke<&Runtime::GetSubscriptionDroppedCount>,
    Invoke<&Runtime::Publish>,
    Invoke<&Runtime::GetTopicSubscriberCount>,
    Invoke<&Runtime::GetStats>,
};
