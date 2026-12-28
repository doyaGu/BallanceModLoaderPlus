#include "AngelScript/ScriptAvailabilityLogLimiter.h"
#include "AngelScript/ScriptModRuntime.h"
#include "AngelScript/ScriptPreflight.h"
#include "AngelScript/ScriptDevToolsService.h"

#include <gtest/gtest.h>

#include <cstdint>
#include <utility>

namespace BML {
namespace {

TEST(ScriptReloadCommandTest, DistinguishesLiteralIdsFromAllAndOptions) {
    ScriptDevAction action;
    ASSERT_TRUE(ScriptDevAction::ParseReload({"script", "reload"}, action));
    EXPECT_EQ(action.Kind, ScriptDevActionKind::ReloadAll);
    ASSERT_TRUE(ScriptDevAction::ParseReload({"script", "reload", "all"}, action));
    EXPECT_EQ(action.Kind, ScriptDevActionKind::ReloadAll);
    for (const char *id : {"all", "-x", "--dry-run"}) {
        ASSERT_TRUE(ScriptDevAction::ParseReload({"script", "reload", "--id", id}, action));
        EXPECT_EQ(action.Kind, ScriptDevActionKind::Reload);
        EXPECT_EQ(action.ModId, id);
        EXPECT_FALSE(action.ReloadOptions.DryRun);
    }
    ASSERT_TRUE(ScriptDevAction::ParseReload({"script", "reload", "foo", "--dry-run", "--check-state"}, action));
    EXPECT_EQ(action.ModId, "foo");
    EXPECT_TRUE(action.ReloadOptions.CheckStateHooks);
    EXPECT_FALSE(ScriptDevAction::ParseReload({"script", "reload", "--id"}, action));
    EXPECT_FALSE(ScriptDevAction::ParseReload({"script", "reload", "--id", ""}, action));
    EXPECT_FALSE(ScriptDevAction::ParseReload({"script", "reload", "foo", "--check-state"}, action));
}

TEST(CKAngelScriptAdapterTest, SupportsOnlyVerifiedHostVersions) {
    EXPECT_FALSE(CKAngelScriptAdapter::IsCompatibleApiVersion(7));
    EXPECT_TRUE(CKAngelScriptAdapter::IsCompatibleApiVersion(8));
    EXPECT_TRUE(CKAngelScriptAdapter::IsCompatibleApiVersion(9));
    EXPECT_FALSE(CKAngelScriptAdapter::IsCompatibleApiVersion(10));
}

TEST(CKAngelScriptAdapterTest, RequiresMatchingAngelScriptRuntime) {
    EXPECT_TRUE(CKAngelScriptAdapter::IsCompatibleAngelScriptVersion("2.39.0"));
    EXPECT_TRUE(CKAngelScriptAdapter::IsCompatibleAngelScriptVersion("2.39.0 DEBUG"));
    EXPECT_FALSE(CKAngelScriptAdapter::IsCompatibleAngelScriptVersion(nullptr));
    EXPECT_FALSE(CKAngelScriptAdapter::IsCompatibleAngelScriptVersion(""));
    EXPECT_FALSE(CKAngelScriptAdapter::IsCompatibleAngelScriptVersion("2.38.0"));
    EXPECT_FALSE(CKAngelScriptAdapter::IsCompatibleAngelScriptVersion("2.39.01"));
    EXPECT_FALSE(CKAngelScriptAdapter::IsCompatibleAngelScriptVersion("2.40.0"));
}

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

TEST(ScriptPreflight, RequiresAPairAndBalancesScopesEvenWhenAbandoned) {
    static int depth;
    depth = 0;
    auto api = ReleaseProbe::MakeApi();
    auto *host = reinterpret_cast<CKAngelScript *>(1);
    CKAngelScriptResult result{};
    api.BeginGarbageCollectionSuppression = [](CKAngelScript *, CKAngelScriptResult *) {
        ++depth;
        return CKAS_OK;
    };
    ScriptPreflightScope unsupported;
    EXPECT_EQ(CKAS_UNSUPPORTED, unsupported.Begin(api, host, result));
    EXPECT_EQ(0, depth);
    api.EndGarbageCollectionSuppression = [](CKAngelScript *, CKAngelScriptResult *) {
        --depth;
        return CKAS_OK;
    };
    {
        ScriptPreflightScope outer;
        EXPECT_EQ(CKAS_OK, outer.Begin(api, host, result));
        EXPECT_EQ(CKAS_INVALIDSTATE, outer.Begin(api, host, result));
        EXPECT_EQ(1, depth);
        ScriptPreflightScope discard;
        EXPECT_EQ(CKAS_OK, discard.Begin(api, host, result));
        EXPECT_EQ(2, depth);
    }
    EXPECT_EQ(0, depth);
    api.BeginGarbageCollectionSuppression = [](CKAngelScript *, CKAngelScriptResult *) {
        return CKAS_INUSE;
    };
    {
        ScriptPreflightScope busy;
        EXPECT_EQ(CKAS_INUSE, busy.Begin(api, host, result));
    }
    EXPECT_EQ(0, depth);
}

TEST(ScriptPreflight, MovedCandidateSuppressesGcOnDiscardAndRetriesWithoutLosingOwnership) {
    static int depth;
    static bool busy;
    depth = 0;
    busy = true;
    auto api = ReleaseProbe::MakeApi();
    api.BeginGarbageCollectionSuppression = [](CKAngelScript *, CKAngelScriptResult *) {
        if (busy)
            return CKAS_INUSE;
        ++depth;
        return CKAS_OK;
    };
    api.EndGarbageCollectionSuppression = [](CKAngelScript *, CKAngelScriptResult *) {
        --depth;
        return CKAS_OK;
    };
    api.ReleaseObject = [](CKAngelScript *, CKAngelScriptObject *, CKAngelScriptResult *) {
        EXPECT_EQ(1, depth);
        return CKAS_OK;
    };
    api.UnloadModule = [](CKAngelScript *, const char *, CKAngelScriptResult *) {
        EXPECT_EQ(1, depth);
        ++ReleaseProbe::ModuleCalls;
        return CKAS_OK;
    };
    ScriptModRuntime candidate("candidate");
    candidate.TestInstallRuntime(api, true);
    ScriptModRuntime discarded(std::move(candidate));
    EXPECT_FALSE(discarded.Release(nullptr));
    EXPECT_TRUE(discarded.HasObject());
    EXPECT_TRUE(discarded.IsModuleLoaded());
    EXPECT_EQ(0, ReleaseProbe::ModuleCalls);
    busy = false;
    EXPECT_TRUE(discarded.Release(nullptr));
    EXPECT_EQ(0, depth);
    EXPECT_EQ(1, ReleaseProbe::ModuleCalls);
}

TEST(ScriptPreflight, RestoresPreviousEngineSettingOnAllBuildExits) {
    struct Engine {
        asPWORD Setting = 1;
        bool Reject = false;
        asPWORD GetEngineProperty(asEEngineProp) { return Setting; }
        int SetEngineProperty(asEEngineProp name, asPWORD value) {
            EXPECT_EQ(asEP_INIT_GLOBAL_VARS_AFTER_BUILD, name);
            if (Reject)
                return -1;
            Setting = value;
            return 0;
        }
    } engine;
    for (unsigned previous : {0u, 1u}) {
        engine.Setting = previous;
        EXPECT_EQ(CKAS_COMPILEERROR, CompileWithoutGlobals(engine, [&] {
            EXPECT_EQ(0u, engine.Setting);
            return CKAS_COMPILEERROR;
        }));
        EXPECT_EQ(previous, engine.Setting);
        EXPECT_THROW(CompileWithoutGlobals(engine, []() -> CKAS_STATUS { throw 1; }), int);
        EXPECT_EQ(previous, engine.Setting);
    }
    engine.Reject = true;
    EXPECT_EQ(CKAS_INVALIDSTATE, CompileWithoutGlobals(engine, [] { ADD_FAILURE(); return CKAS_OK; }));
}

} // namespace
} // namespace BML
