#pragma once
// A headless CK2 host. Use the production reference store, invocation lock,
// graph engine and public consumers without booting the game or its UI.
#include "CKAll.h"
#include "Api/ObjectRefs.h"
#include "Loader/ModInvocationGate.h"
#include "Behavior/Calls.h"
#include "Behavior/World.h"
#include "BML/ILogger.h"
#include <set>
#include <thread>

class ModContext {
    CKContext *ck;
    BML::ObjectRefs refs;
    BML::ModInvocationGate gate;
    std::thread::id thread = std::this_thread::get_id();
public:
    std::set<uint64_t> owners;
    explicit ModContext(CKContext *context) : ck(context), refs(context) {}
    bool IsMainThread() const { return thread == std::this_thread::get_id(); }
    bool HasBehaviorOwner(uint64_t token) const { return owners.count(token) != 0; }
    bool IsLoaderOwnerActive() const { return true; }
    uint64_t LoaderContextHandle() const { return UINT64_MAX; }
    CKContext *GetCKContext() const { return ck; }
    CKPathManager *GetPathManager() const { return ck->GetPathManager(); }
    ILogger *GetLogger() const { return nullptr; }
    ModContext &GetModLoader() { return *this; }
    auto LockModInvocation() { return gate.LockCall(); }
    BML::ObjectRefs &ObjectRefs() { return refs; }
    void ProcessVirtoolsFrame() {
        BML::GraphRuntime::Drain();
        BML::BehaviorRuntime::Advance();
    }
    void ResetVirtoolsWorld() {
        BML::GraphRuntime::Reset();
        refs.Reset();
    }
};
inline ModContext *currentHost;
inline ModContext *BML_GetModContext() { return currentHost; }
struct ModContextLease {
    explicit operator bool() const { return currentHost != nullptr; }
    ModContext *operator->() const { return currentHost; }
    ModContext &operator*() const { return *currentHost; }
};
