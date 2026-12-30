#ifndef BML_SCRIPTIMCCOMPLETION_H
#define BML_SCRIPTIMCCOMPLETION_H

#include <optional>

#include "Imc/ImcRuntime.h"

namespace BML {

// An empty result means submission or execution is still pending. BUSY is
// also a valid terminal error, both on submission and from the provider.
inline std::optional<int> PollScriptImcRequest(ImcRuntime &runtime,
                                               std::optional<int> submission,
                                               BML_ImcFuture future,
                                               BML_ImcMessage &message) {
    if (!submission || *submission != BML_OK)
        return submission;
    BML_ImcFutureState state = BML_IMC_FUTURE_PENDING;
    int status = runtime.FutureGetState(future, &state);
    if (status != BML_OK)
        return status;
    switch (state) {
    case BML_IMC_FUTURE_PENDING:
        return std::nullopt;
    case BML_IMC_FUTURE_READY:
        return runtime.FutureGetResult(future, &message);
    case BML_IMC_FUTURE_FAILED: {
        int error = BML_ERROR_FAIL;
        status = runtime.FutureGetError(future, &error);
        return status == BML_OK ? error : status;
    }
    case BML_IMC_FUTURE_CANCELLED:
        return BML_ERROR_CANCELLED;
    case BML_IMC_FUTURE_TIMED_OUT:
        return BML_ERROR_TIMEOUT;
    default:
        return BML_ERROR_FAIL;
    }
}

} // namespace BML

#endif
