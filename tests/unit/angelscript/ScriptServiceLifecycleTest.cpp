#include <gtest/gtest.h>

#ifdef BML_TEST_TIMER_ENGINE
#include <angelscript.h>
#endif

#include <string>
#include <thread>
#include <vector>

#include "AngelScript/Bindings/ScriptBindingHelpers.h"
#include "AngelScript/ScriptCommandService.h"
#include "AngelScript/ScriptDataShareService.h"
#include "AngelScript/ScriptTimerService.h"
#include "BML/DataShare.h"
#include "Console/Shell/ShellTypes.h"
#include "DataShare/DataShare.h"
#include "BML/Timer.h"

namespace BML {
namespace Test {

TEST(ScriptRegistrationTest, RepeatedMemberNamesIdentifyTheFailingOwner) {
    ScriptRegistrationContext reg{nullptr, nullptr, "facade"};
    const char *decl = "bool get_IsValid() const";
    EXPECT_NO_THROW(reg.Check(0, decl, "InputHook"));
    for (const char *owner : {"InputHook", "Config", "Logger"}) {
        try {
            reg.Check(-13, decl, owner);
            FAIL() << "registration error ignored";
        } catch (const std::runtime_error &error) {
            EXPECT_EQ(std::string(owner) + " [bool get_IsValid() const] (-13)", error.what());
        }
    }
    EXPECT_EQ("ModContext (-1)", RegistrationFailure(-1, "ModContext"));
}

class ScriptServiceLifecycleTest : public ::testing::Test {
protected:
    void SetUp() override {
        Timer::CancelAll();
        Timer::ProcessAll(0, 0.0f);
        DataShareStore::ResetRegistryForTests();
    }

    void TearDown() override {
        Timer::CancelAll();
        Timer::ProcessAll(0, 0.0f);
        DataShareStore::ResetRegistryForTests();
    }
};

TEST_F(ScriptServiceLifecycleTest, TimerReleaseInvalidatesOldRef) {
    int oldCalls = 0;
    int newCalls = 0;

    ScriptTimerService service;
    ScriptTimerRef *ref = service.AddTestTimerForRelease("script-service-old-timer", [&oldCalls]() {
        ++oldCalls;
    });
    ASSERT_NE(nullptr, ref);
    ASSERT_TRUE(ref->IsValid());
    EXPECT_EQ(1u, service.GetActiveCount());

    service.Release();

    ScriptTimerService newService;
    ScriptTimerRef *newRef = newService.AddTestTimerForRelease("script-service-new-timer", [&newCalls]() {
        ++newCalls;
    });
    ASSERT_NE(nullptr, newRef);

    Timer::ProcessAll(1000, 0.0f);

    EXPECT_FALSE(ref->IsValid());
    EXPECT_EQ(0, oldCalls);
    EXPECT_EQ(1, newCalls);
    EXPECT_EQ(0u, service.GetActiveCount());
    ref->Release();
    newRef->Release();
}

TEST_F(ScriptServiceLifecycleTest, TimerReleaseSuppressesOldCallbacksAndRunsNewCallbacksOnce) {
    constexpr int kTimerCount = 8;
    int oldCalls = 0;
    int newCalls = 0;
    std::vector<ScriptTimerRef *> oldRefs;
    std::vector<ScriptTimerRef *> newRefs;

    ScriptTimerService service;
    for (int i = 0; i < kTimerCount; ++i) {
        ScriptTimerRef *ref = service.AddTestTimerForRelease("script-service-old-timer-" + std::to_string(i),
                                                             [&oldCalls]() {
                                                                 ++oldCalls;
                                                             });
        ASSERT_NE(nullptr, ref);
        ASSERT_TRUE(ref->IsValid());
        oldRefs.push_back(ref);
    }
    EXPECT_EQ(static_cast<size_t>(kTimerCount), service.GetActiveCount());

    service.Release();

    ScriptTimerService newService;
    for (int i = 0; i < kTimerCount; ++i) {
        ScriptTimerRef *ref = newService.AddTestTimerForRelease("script-service-new-timer-" + std::to_string(i),
                                                                [&newCalls]() {
                                                                    ++newCalls;
                                                                });
        ASSERT_NE(nullptr, ref);
        ASSERT_TRUE(ref->IsValid());
        newRefs.push_back(ref);
    }

    Timer::ProcessAll(1000, 0.0f);

    EXPECT_EQ(0, oldCalls);
    EXPECT_EQ(kTimerCount, newCalls);
    EXPECT_EQ(0u, service.GetActiveCount());
    for (ScriptTimerRef *ref : oldRefs) {
        EXPECT_FALSE(ref->IsValid());
        ref->Release();
    }
    for (ScriptTimerRef *ref : newRefs)
        ref->Release();
}

TEST_F(ScriptServiceLifecycleTest, FiniteTimerRetiresOnLastIterationEvenWhenCallbackReturnsTrue) {
    ScriptTimerService service;
    int calls = 0;
    auto *ref = service.AddTestLoop(2, [&](Timer &) { ++calls; return true; });
    ASSERT_NE(nullptr, ref);
    Timer::ProcessAll(1, 0);
    EXPECT_TRUE(ref->IsValid());
    EXPECT_EQ(1u, service.GetActiveCount());
    Timer::ProcessAll(2, 0);
    EXPECT_FALSE(ref->IsValid());
    EXPECT_EQ(0u, service.GetActiveCount());
    Timer::ProcessAll(3, 0);
    EXPECT_EQ(2, calls);
    ref->Release();
}

TEST_F(ScriptServiceLifecycleTest, InfiniteLoopCanCancelItselfAndThrowingCallbacksRetire) {
    ScriptTimerService service;
    int calls = 0;
    ScriptTimerRef *ref = service.AddTestLoop(0, [&](Timer &) {
        if (++calls == 2)
            ref->Cancel();
        return true;
    });
    auto *failed = service.AddTestLoop(0, [](Timer &) -> bool { throw std::bad_alloc(); });
    ASSERT_NE(nullptr, ref);
    ASSERT_NE(nullptr, failed);
    Timer::ProcessAll(1, 0);
    EXPECT_FALSE(failed->IsValid());
    EXPECT_EQ(1u, service.GetActiveCount());
    Timer::ProcessAll(2, 0);
    Timer::ProcessAll(3, 0);
    EXPECT_EQ(2, calls);
    EXPECT_FALSE(ref->IsValid());
    EXPECT_EQ(0u, service.GetActiveCount());
    failed->Release();
    ref->Release();
}

TEST_F(ScriptServiceLifecycleTest, FailedTimerInsertCancelsNativeCallbackAndAllowsRetry) {
    ScriptTimerService service;
    int calls = 0;
    auto callback = [&](Timer &) { ++calls; return false; };
    EXPECT_EQ(nullptr, service.AddTestLoop(0, callback, nullptr, true));
    EXPECT_EQ(0u, service.GetActiveCount());
    Timer::ProcessAll(1, 0);
    EXPECT_EQ(nullptr, Timer::FindByName("test-loop"));
    EXPECT_EQ(0, calls);
    auto *retry = service.AddTestLoop(0, callback);
    ASSERT_NE(nullptr, retry);
    Timer::ProcessAll(2, 0);
    EXPECT_EQ(1, calls);
    EXPECT_EQ(0u, service.GetActiveCount());
    retry->Release();
}

#ifdef BML_TEST_TIMER_ENGINE
TEST_F(ScriptServiceLifecycleTest, ScriptObjectReleasedOnRollbackAndNaturalCompletion) {
    auto shutdown = [](asIScriptEngine *engine) { engine->ShutDownAndRelease(); };
    std::unique_ptr<asIScriptEngine, decltype(shutdown)> engine(asCreateScriptEngine(), shutdown);
    ASSERT_TRUE(engine);
    auto *module = engine->GetModule("timer", asGM_ALWAYS_CREATE);
    ASSERT_NE(nullptr, module);
    ASSERT_GE(module->AddScriptSection("timer.as", R"(
        int destroyed = 0;
        class Loop {
            bool Tick() { return true; }
            ~Loop() { ++destroyed; }
        }
    )"), 0);
    ASSERT_GE(module->Build(), 0);
    auto *type = module->GetTypeInfoByName("Loop");
    ASSERT_NE(nullptr, type);
    auto *method = type->GetMethodByDecl("bool Tick()");
    ASSERT_NE(nullptr, method);
    auto *destroyed = static_cast<int *>(module->GetAddressOfGlobalVar(0));
    ASSERT_NE(nullptr, destroyed);
    ScriptTimerService service;
    for (bool fail : {true, false}) {
        auto *object = static_cast<asIScriptObject *>(engine->CreateScriptObject(type));
        ASSERT_NE(nullptr, object);
        auto *ref = service.AddTestLoop(1, [&](Timer &) {
            auto *ctx = engine->CreateContext();
            if (!ctx)
                return false;
            const bool ok = ctx->Prepare(method) >= 0 && ctx->SetObject(object) >= 0 &&
                            ctx->Execute() == asEXECUTION_FINISHED && ctx->GetReturnByte();
            EXPECT_TRUE(ok);
            ctx->Release();
            return ok;
        }, object, fail);
        object->Release();
        EXPECT_EQ(1, *destroyed);
        EXPECT_EQ(fail, ref == nullptr);
        Timer::ProcessAll(1, 0);
        EXPECT_EQ(fail ? 1 : 2, *destroyed);
        if (ref)
            ref->Release();
    }
}
#endif

TEST_F(ScriptServiceLifecycleTest, FailedHostRegistrationLeavesCommandNameReusable) {
    ScriptCommandService service;
    EXPECT_EQ(nullptr, service.AddTestCommandForRelease("retry", "", {}, [] { return false; }));
    EXPECT_EQ(0u, service.GetActiveCount());
    EXPECT_THROW(service.AddTestCommandForRelease("retry", "", {}, []() -> bool {
        throw std::bad_alloc();
    }), std::bad_alloc);
    EXPECT_EQ(0u, service.GetActiveCount());
    auto *ref = service.AddTestCommandForRelease("retry");
    ASSERT_NE(nullptr, ref);
    EXPECT_TRUE(ref->IsValid());
    ref->Release();
}

TEST_F(ScriptServiceLifecycleTest, CommandReleaseInvalidatesOldRef) {
    ScriptCommandService service;
    ScriptCommandRef *ref = service.AddTestCommandForRelease("script-service-old-command", "ssoc");
    ASSERT_NE(nullptr, ref);
    ASSERT_TRUE(ref->IsValid());
    EXPECT_EQ("script-service-old-command", ref->GetName());
    EXPECT_EQ(1u, service.GetActiveCount());

    service.Release();

    EXPECT_FALSE(ref->IsValid());
    EXPECT_EQ(0u, service.GetActiveCount());
    ref->Release();
}

TEST_F(ScriptServiceLifecycleTest, CommandReleaseSuppressesOldCallbackAndRunsNewCallbackOnce) {
    int oldCalls = 0;
    int newCalls = 0;
    const std::vector<std::string> args = {"arg"};

    ScriptCommandService service;
    ScriptCommandRef *ref = service.AddTestCommandForRelease("script-service-command", "",
                                                             [&oldCalls](const std::vector<std::string> &received) {
                                                                 EXPECT_EQ(1u, received.size());
                                                                 ++oldCalls;
                                                             });
    ASSERT_NE(nullptr, ref);
    EXPECT_TRUE(service.InvokeTestCommandForRelease("script-service-command", args));
    EXPECT_EQ(1, oldCalls);

    service.Release();

    EXPECT_FALSE(service.InvokeTestCommandForRelease("script-service-command", args));
    EXPECT_EQ(1, oldCalls);
    EXPECT_FALSE(ref->IsValid());

    ScriptCommandService newService;
    ScriptCommandRef *newRef = newService.AddTestCommandForRelease("script-service-command", "",
                                                                   [&newCalls](const std::vector<std::string> &received) {
                                                                       EXPECT_EQ(1u, received.size());
                                                                       ++newCalls;
                                                                   });
    ASSERT_NE(nullptr, newRef);
    EXPECT_TRUE(newService.InvokeTestCommandForRelease("script-service-command", args));
    EXPECT_EQ(1, oldCalls);
    EXPECT_EQ(1, newCalls);

    ref->Release();
    newRef->Release();
}

TEST_F(ScriptServiceLifecycleTest, CommandCompletionRejectsInvalidAndExcessCandidates) {
    std::vector<std::string> items;
    ScriptCommandCompletion completion(&items);
    completion.Add("");
    completion.Add(std::string("bad\0value", 9));
    completion.Add(std::string(Shell::Limits::MaxCompletionBytes + 1, 'x'));
    completion.Add(std::string("\xe5", 1));
    for (std::size_t index = 0; index < Shell::Limits::MaxCompletionCandidates + 10; ++index)
        completion.Add("candidate" + std::to_string(index));

    EXPECT_EQ(static_cast<int>(Shell::Limits::MaxCompletionCandidates), completion.GetCount());
    EXPECT_EQ("candidate0", completion.At(0));
    EXPECT_TRUE(completion.At(completion.GetCount()).empty());
}

TEST_F(ScriptServiceLifecycleTest, DataShareReleaseInvalidatesOldRefAndSuppressesPendingRequest) {
    ScriptDataShareService service;
    ScriptDataShareRequestRef *ref = service.AddTestRequestForRelease("script-service-old-datashare",
                                                                      ScriptDataShareRequestType::String);
    ASSERT_NE(nullptr, ref);
    ASSERT_TRUE(ref->IsValid());
    EXPECT_EQ(1u, service.GetActiveCount());

    service.Release();

    EXPECT_FALSE(ref->IsValid());
    EXPECT_EQ(0u, service.GetActiveCount());

    BML_DataShare *share = BML_GetDataShare(nullptr);
    ASSERT_NE(nullptr, share);
    const char value[] = "late";
    EXPECT_EQ(1, BML_DataShare_Set(share, "script-service-old-datashare", value, sizeof(value)));
    BML_DataShare_Release(share);

    EXPECT_FALSE(ref->IsValid());
    ref->Release();
}

TEST_F(ScriptServiceLifecycleTest, DataShareReleaseSuppressesOldCallbackAndRunsNewCallbackOnce) {
    int oldCalls = 0;
    int newCalls = 0;
    const char value[] = "late";

    ScriptDataShareService service;
    ScriptDataShareRequestRef *ref = service.AddTestRequestForRelease(
        "script-service-reload-datashare",
        ScriptDataShareRequestType::String,
        [&oldCalls](const ScriptDataShareEventView &) {
            ++oldCalls;
        });
    ASSERT_NE(nullptr, ref);
    ASSERT_TRUE(ref->IsValid());

    service.Release();

    ScriptDataShareService newService;
    ScriptDataShareRequestRef *newRef = newService.AddTestRequestForRelease(
        "script-service-reload-datashare",
        ScriptDataShareRequestType::String,
        [&newCalls](const ScriptDataShareEventView &event) {
            EXPECT_TRUE(event.Exists());
            EXPECT_EQ(std::string("late"), event.GetString());
            ++newCalls;
        });
    ASSERT_NE(nullptr, newRef);
    ASSERT_TRUE(newRef->IsValid());

    BML_DataShare *share = BML_GetDataShare(nullptr);
    ASSERT_NE(nullptr, share);
    EXPECT_EQ(1, BML_DataShare_Set(share, "script-service-reload-datashare", value, sizeof(value)));
    BML_DataShare_Release(share);

    EXPECT_EQ(0, oldCalls);
    EXPECT_EQ(0, newCalls);
    ASSERT_TRUE(newRef->IsValid());
    newService.ProcessQueuedCallbacks();
    EXPECT_EQ(1, newCalls);
    EXPECT_FALSE(ref->IsValid());
    EXPECT_FALSE(newRef->IsValid());

    ref->Release();
    newRef->Release();
}

TEST_F(ScriptServiceLifecycleTest, DataShareCallbackQueuesUntilServiceDrain) {
    int calls = 0;
    const char value[] = "queued";

    ScriptDataShareService service;
    ScriptDataShareRequestRef *ref = service.AddTestRequestForRelease(
        "script-service-queued-datashare",
        ScriptDataShareRequestType::String,
        [&calls](const ScriptDataShareEventView &event) {
            EXPECT_TRUE(event.Exists());
            EXPECT_EQ(std::string("queued"), event.GetString());
            ++calls;
        });
    ASSERT_NE(nullptr, ref);

    BML_DataShare *share = BML_GetDataShare(nullptr);
    ASSERT_NE(nullptr, share);
    EXPECT_EQ(1, BML_DataShare_Set(share, "script-service-queued-datashare", value, sizeof(value)));
    BML_DataShare_Release(share);

    EXPECT_EQ(0, calls);
    EXPECT_TRUE(ref->IsValid());

    service.ProcessQueuedCallbacks();

    EXPECT_EQ(1, calls);
    EXPECT_FALSE(ref->IsValid());
    ref->Release();
}

TEST_F(ScriptServiceLifecycleTest, DataShareQueuedCallbackCountClearsAfterDrain) {
    int calls = 0;
    const char value[] = "queued";

    ScriptDataShareService service;
    ScriptDataShareRequestRef *ref = service.AddTestRequestForRelease(
        "script-service-counted-datashare",
        ScriptDataShareRequestType::String,
        [&calls](const ScriptDataShareEventView &) {
            ++calls;
        });
    ASSERT_NE(nullptr, ref);
    EXPECT_EQ(0u, service.GetQueuedCallbackCount());

    BML_DataShare *share = BML_GetDataShare(nullptr);
    ASSERT_NE(nullptr, share);
    EXPECT_EQ(1, BML_DataShare_Set(share, "script-service-counted-datashare", value, sizeof(value)));
    BML_DataShare_Release(share);

    EXPECT_EQ(0, calls);
    EXPECT_EQ(1u, service.GetQueuedCallbackCount());

    service.ProcessQueuedCallbacks();

    EXPECT_EQ(1, calls);
    EXPECT_EQ(0u, service.GetQueuedCallbackCount());
    EXPECT_FALSE(ref->IsValid());
    ref->Release();
}

TEST_F(ScriptServiceLifecycleTest, DataShareReleaseDropsQueuedCallback) {
    int calls = 0;
    const char value[] = "dropped";

    ScriptDataShareService service;
    ScriptDataShareRequestRef *ref = service.AddTestRequestForRelease(
        "script-service-drop-queued-datashare",
        ScriptDataShareRequestType::String,
        [&calls](const ScriptDataShareEventView &) {
            ++calls;
        });
    ASSERT_NE(nullptr, ref);

    BML_DataShare *share = BML_GetDataShare(nullptr);
    ASSERT_NE(nullptr, share);
    EXPECT_EQ(1, BML_DataShare_Set(share, "script-service-drop-queued-datashare", value, sizeof(value)));
    BML_DataShare_Release(share);

    service.Release();
    service.ProcessQueuedCallbacks();

    EXPECT_EQ(0, calls);
    EXPECT_FALSE(ref->IsValid());
    ref->Release();
}

TEST_F(ScriptServiceLifecycleTest, DataShareCancelDropsQueuedCallback) {
    int calls = 0;
    const char value[] = "cancelled";

    ScriptDataShareService service;
    ScriptDataShareRequestRef *ref = service.AddTestRequestForRelease(
        "script-service-cancel-queued-datashare",
        ScriptDataShareRequestType::String,
        [&calls](const ScriptDataShareEventView &) {
            ++calls;
        });
    ASSERT_NE(nullptr, ref);

    BML_DataShare *share = BML_GetDataShare(nullptr);
    ASSERT_NE(nullptr, share);
    EXPECT_EQ(1, BML_DataShare_Set(share, "script-service-cancel-queued-datashare", value, sizeof(value)));
    BML_DataShare_Release(share);

    EXPECT_EQ(1u, service.GetQueuedCallbackCount());
    EXPECT_TRUE(ref->IsValid());
    EXPECT_TRUE(ref->Cancel());
    EXPECT_FALSE(ref->IsValid());
    EXPECT_EQ(1u, service.GetQueuedCallbackCount());

    service.ProcessQueuedCallbacks();

    EXPECT_EQ(0, calls);
    EXPECT_EQ(0u, service.GetQueuedCallbackCount());
    EXPECT_FALSE(ref->IsValid());
    ref->Release();
}

TEST_F(ScriptServiceLifecycleTest, DataShareWorkerThreadTriggerRunsOnServiceDrainThread) {
    int calls = 0;
    std::thread::id triggerThread;
    std::thread::id callbackThread;
    const std::thread::id drainThread = std::this_thread::get_id();
    const char value[] = "worker";

    ScriptDataShareService service;
    ScriptDataShareRequestRef *ref = service.AddTestRequestForRelease(
        "script-service-worker-datashare",
        ScriptDataShareRequestType::String,
        [&](const ScriptDataShareEventView &event) {
            EXPECT_TRUE(event.Exists());
            EXPECT_EQ(std::string("worker"), event.GetString());
            callbackThread = std::this_thread::get_id();
            ++calls;
        });
    ASSERT_NE(nullptr, ref);

    std::thread worker([&]() {
        triggerThread = std::this_thread::get_id();
        BML_DataShare *share = BML_GetDataShare(nullptr);
        ASSERT_NE(nullptr, share);
        EXPECT_EQ(1, BML_DataShare_Set(share, "script-service-worker-datashare", value, sizeof(value)));
        BML_DataShare_Release(share);
    });
    worker.join();

    EXPECT_EQ(0, calls);

    service.ProcessQueuedCallbacks();

    EXPECT_EQ(1, calls);
    EXPECT_EQ(drainThread, callbackThread);
    EXPECT_NE(triggerThread, callbackThread);
    EXPECT_FALSE(ref->IsValid());
    ref->Release();
}

} // namespace Test
} // namespace BML
