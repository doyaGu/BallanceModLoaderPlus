#pragma once

#include <BML/Context.h>
#include <BML/Detail/Api.hpp>

class IMod;

namespace BML {
class BehaviorService;
class Context {
    BML_ModContextHandle token = 0;

    static auto Api() noexcept {
        return Detail::Bind<BML_BehaviorContextInterface>(BML_BEHAVIOR_CONTEXT_ID,
                                                           BML_BEHAVIOR_CONTEXT_MAJOR);
    }

public:
    Context() = default;
    explicit Context(IMod *mod) noexcept {
        if (const auto *api = Api(); api && mod)
            api->Acquire(reinterpret_cast<uintptr_t>(mod), &token);
    }
    explicit Context(BML_ModContextHandle owner) noexcept : token(owner) {}
    BML_ModContextHandle Handle() const noexcept { return token; }
    BehaviorService Behavior() const noexcept;
    Result<BML_ObjectRef> Reference(uint32_t id) const {
        BML_ObjectRef ref{};
        const auto *api = Api();
        int rc = api ? api->Reference(token, id, &ref) : BML_ERROR_NOT_FOUND;
        return rc ? Result<BML_ObjectRef>::Failure(rc) : Result<BML_ObjectRef>::Success(ref);
    }
    Result<uint32_t> Resolve(BML_ObjectRef ref) const {
        uint32_t id{};
        const auto *api = Api();
        int rc = api ? api->Resolve(token, ref, &id) : BML_ERROR_NOT_FOUND;
        return rc ? Result<uint32_t>::Failure(rc) : Result<uint32_t>::Success(id);
    }
};

} // namespace BML
