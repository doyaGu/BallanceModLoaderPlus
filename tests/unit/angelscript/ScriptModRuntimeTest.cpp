#include "AngelScript/ScriptAvailabilityLogLimiter.h"
#include "AngelScript/ScriptModRuntime.h"

#include <gtest/gtest.h>

#include <cstdint>
#include <utility>

namespace BML {
namespace {

TEST(CKAngelScriptAdapterTest, NamesModuleFoundationFeatures) {
    EXPECT_STREQ("CKAS_FEATURE_MODULE_IMPORTS",
                 CKAngelScriptAdapter::FeatureName(CKAS_FEATURE_MODULE_IMPORTS));
    EXPECT_STREQ("CKAS_FEATURE_MODULE_BYTECODE",
                 CKAngelScriptAdapter::FeatureName(CKAS_FEATURE_MODULE_BYTECODE));
    EXPECT_STREQ("CKAS_FEATURE_MODULE_REPLACE_TRANSACTION",
                 CKAngelScriptAdapter::FeatureName(CKAS_FEATURE_MODULE_REPLACE_TRANSACTION));
    EXPECT_STREQ("CKAS_FEATURE_MODULE_GRAPH",
                 CKAngelScriptAdapter::FeatureName(CKAS_FEATURE_MODULE_GRAPH));
    EXPECT_STREQ("CKAS_FEATURE_MODULE_FINGERPRINT",
                 CKAngelScriptAdapter::FeatureName(CKAS_FEATURE_MODULE_FINGERPRINT));
}

TEST(ScriptAvailabilityLogLimiterTest, LogsMissingModuleOnceUntilReset) {
    ScriptAvailabilityLogLimiter limiter;
    const std::string diagnostic = "AngelScript.dll is not loaded; script mods are unavailable.";

    EXPECT_TRUE(limiter.ShouldLog(CKAngelScriptAdapter::State::MissingModule, diagnostic));
    EXPECT_FALSE(limiter.ShouldLog(CKAngelScriptAdapter::State::MissingModule, diagnostic));

    limiter.Reset();

    EXPECT_TRUE(limiter.ShouldLog(CKAngelScriptAdapter::State::MissingModule, diagnostic));
}

TEST(ScriptAvailabilityLogLimiterTest, LogsChangedUnavailableDiagnostic) {
    ScriptAvailabilityLogLimiter limiter;

    EXPECT_TRUE(limiter.ShouldLog(CKAngelScriptAdapter::State::MissingModule, "missing"));
    EXPECT_TRUE(limiter.ShouldLog(CKAngelScriptAdapter::State::MissingRuntime, "missing"));
    EXPECT_TRUE(limiter.ShouldLog(CKAngelScriptAdapter::State::MissingRuntime, "runtime unavailable"));
    EXPECT_FALSE(limiter.ShouldLog(CKAngelScriptAdapter::State::MissingRuntime, "runtime unavailable"));
}

TEST(ScriptModRuntimeTest, MoveConstructorRebindsCachedApiToDestinationAdapter) {
    ScriptModRuntime source("source");
    source.TestSetActiveCachedApi();

    const CKAngelScriptAdapter::Api *sourceApi = source.TestAdapterApi();
    ASSERT_EQ(sourceApi, source.TestCachedApi());

    ScriptModRuntime moved(std::move(source));

    EXPECT_EQ(moved.TestAdapterApi(), moved.TestCachedApi());
    EXPECT_NE(sourceApi, moved.TestCachedApi());
    EXPECT_EQ(nullptr, source.TestCachedApi());
    EXPECT_EQ(nullptr, source.TestAngelScript());
}

TEST(ScriptModRuntimeTest, MoveAssignmentRebindsCachedApiToDestinationAdapter) {
    ScriptModRuntime source("source");
    source.TestSetActiveCachedApi();

    const CKAngelScriptAdapter::Api *sourceApi = source.TestAdapterApi();
    ASSERT_EQ(sourceApi, source.TestCachedApi());

    ScriptModRuntime target("target");
    target = std::move(source);

    EXPECT_EQ(target.TestAdapterApi(), target.TestCachedApi());
    EXPECT_NE(sourceApi, target.TestCachedApi());
    EXPECT_EQ(nullptr, source.TestCachedApi());
    EXPECT_EQ(nullptr, source.TestAngelScript());
}

TEST(ScriptModRuntimeTest, ReleaseMethodKeepsHandleWhenAdapterRefreshFails) {
    ScriptModRuntime runtime("source");
    CKAngelScriptMethod *method = reinterpret_cast<CKAngelScriptMethod *>(static_cast<std::uintptr_t>(0x1234));
    CKAngelScriptMethod *original = method;
    ScriptDiagnostic diagnostic;

    EXPECT_FALSE(runtime.ReleaseMethod(nullptr, method, &diagnostic));

    EXPECT_EQ(original, method);
    EXPECT_FALSE(diagnostic.Message.empty());
}

struct ReleaseProbe {
    static inline int ObjectCalls, ModuleCalls;
    static inline CKAS_STATUS ObjectStatus, ModuleStatus;

    static CKAngelScriptAdapter::Api MakeApi() {
        ObjectCalls = ModuleCalls = 0;
        ObjectStatus = ModuleStatus = CKAS_OK;
        CKAngelScriptAdapter::Api api{};
        api.InitResult = [](CKAngelScriptResult *result) { *result = {}; };
        api.ReleaseObject = [](CKAngelScript *, CKAngelScriptObject *, CKAngelScriptResult *) {
            ++ObjectCalls;
            return ObjectStatus;
        };
        api.UnloadModule = [](CKAngelScript *, const char *, CKAngelScriptResult *) {
            ++ModuleCalls;
            return ModuleStatus;
        };
        return api;
    }
};

TEST(ScriptModRuntimeTest, BusyObjectPreventsUnloadAndKeepsBothHandlesForRetry) {
    ScriptModRuntime runtime("busy");
    runtime.TestInstallRuntime(ReleaseProbe::MakeApi());
    ReleaseProbe::ObjectStatus = CKAS_INUSE;
    ScriptDiagnostic diagnostic;
    EXPECT_FALSE(runtime.Release(nullptr, &diagnostic));
    EXPECT_TRUE(runtime.HasObject());
    EXPECT_TRUE(runtime.IsModuleLoaded());
    EXPECT_EQ(0, ReleaseProbe::ModuleCalls);
    EXPECT_NE(std::string::npos, diagnostic.Message.find("Object release failed"));
    ReleaseProbe::ObjectStatus = CKAS_OK;
    EXPECT_TRUE(runtime.Release(nullptr));
    EXPECT_FALSE(runtime.HasObject());
    EXPECT_FALSE(runtime.IsModuleLoaded());
    EXPECT_EQ(2, ReleaseProbe::ObjectCalls);
    EXPECT_EQ(1, ReleaseProbe::ModuleCalls);
}

TEST(ScriptModRuntimeTest, RetryOnlyUnloadsRemainingModuleAfterPartialRelease) {
    ScriptModRuntime runtime("retired");
    runtime.TestInstallRuntime(ReleaseProbe::MakeApi());
    ReleaseProbe::ModuleStatus = CKAS_INUSE;
    EXPECT_FALSE(runtime.Release(nullptr));
    EXPECT_FALSE(runtime.HasObject());
    EXPECT_TRUE(runtime.IsModuleLoaded());
    ScriptModRuntime retired(std::move(runtime));
    ReleaseProbe::ModuleStatus = CKAS_NOTFOUND;
    EXPECT_TRUE(retired.Release(nullptr));
    EXPECT_EQ(1, ReleaseProbe::ObjectCalls);
    EXPECT_EQ(2, ReleaseProbe::ModuleCalls);
}

TEST(ScriptModRuntimeTest, FailedReleaseCannotOverwriteLiveRuntime) {
    ScriptModRuntime live("live"), candidate("candidate");
    live.TestInstallRuntime(ReleaseProbe::MakeApi());
    candidate.TestInstallRuntime(ReleaseProbe::MakeApi());
    ReleaseProbe::ObjectStatus = CKAS_INVALIDSTATE;
    live = std::move(candidate);
    EXPECT_EQ("live", live.GetModuleName());
    EXPECT_EQ("candidate", candidate.GetModuleName());
    EXPECT_TRUE(live.HasObject());
    EXPECT_TRUE(candidate.HasObject());
    EXPECT_EQ(0, ReleaseProbe::ModuleCalls);
    ReleaseProbe::ObjectStatus = CKAS_OK;
}

} // namespace
} // namespace BML
