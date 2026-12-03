#include <gtest/gtest.h>

#include <string>
#include <thread>
#include <vector>

#include "AngelScript/ScriptCommandService.h"
#include "AngelScript/ScriptDataShareService.h"
#include "AngelScript/ScriptTimerService.h"
#include "BML/DataShare.h"
#include "Console/Shell/ShellTypes.h"
#include "DataShare/DataShare.h"
#include "Loader/ModResourceRegistry.h"
#include "Timer/TimerScheduler.h"

namespace BML {
namespace Test {

class ScriptServiceLifecycleTest : public ::testing::Test {
protected:
    void SetUp() override {
        TimerScheduler::CancelAll();
        TimerScheduler::ProcessAll(0, 0.0f);
        DataShareStore::ClearHostRuntime(nullptr);
        DataShareStore::SetAddressValidator(nullptr);
        DataShareStore::SetResourceRegistry(nullptr);
        DataShareStore::ResetRegistryForTests();

        DataShareStore::SetResourceRegistry(&m_Registry);
        ASSERT_EQ(BML_OK,
                  m_Registry.IssueOwner("test.script.a",
                                        reinterpret_cast<ModRecord *>(0x2001), nullptr, 1,
                                        OwnerKind::Script, m_OwnerA));
        ASSERT_EQ(BML_OK,
                  m_Registry.IssueOwner("test.script.b",
                                        reinterpret_cast<ModRecord *>(0x2002), nullptr, 1,
                                        OwnerKind::Script, m_OwnerB));
    }

    void TearDown() override {
        TimerScheduler::CancelAll();
        TimerScheduler::ProcessAll(0, 0.0f);
        DataShareStore::ClearHostRuntime(&m_Registry);
        DataShareStore::SetAddressValidator(nullptr);
        DataShareStore::SetResourceRegistry(nullptr);
        DataShareStore::ResetRegistryForTests();
        m_Registry.ClearForShutdown();
    }

    ModResourceRegistry m_Registry;
    BML_ModContextHandle m_OwnerA = 0;
    BML_ModContextHandle m_OwnerB = 0;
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

    TimerScheduler::ProcessAll(1000, 0.0f);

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

    TimerScheduler::ProcessAll(1000, 0.0f);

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
    EXPECT_EQ(BML_ERROR_INVALID_PARAMETER, completion.Add(""));
    EXPECT_EQ(0, completion.GetCount());
    EXPECT_EQ(BML_ERROR_INVALID_PARAMETER, completion.Add("candidate"));
    // A failed collection is discarded. A fresh request starts with a clean sink.
    ScriptCommandCompletion valid(&items);
    for (std::size_t index = 0; index < Shell::Limits::MaxCompletionCandidates; ++index)
        EXPECT_EQ(BML_OK, valid.Add("candidate" + std::to_string(index)));
    EXPECT_EQ(BML_ERROR_WOULD_BLOCK, valid.Add("overflow"));
    EXPECT_EQ(static_cast<int>(Shell::Limits::MaxCompletionCandidates), valid.GetCount());
    EXPECT_EQ("candidate0", valid.At(0));
    unsigned count = 0;
    EXPECT_EQ(BML_OK, valid.ReadCount(count));
    std::string candidate;
    EXPECT_EQ(BML_ERROR_NOT_FOUND, valid.ReadCandidate(count, candidate));
    valid.Frame->Active = false;
    EXPECT_EQ(BML_ERROR_INVALID_HANDLE, valid.ReadCandidate(0, candidate));
    EXPECT_EQ(BML_ERROR_INVALID_HANDLE, valid.Add("late"));

}

TEST_F(ScriptServiceLifecycleTest, TimerNotificationPreservesFullWidthCountersAndCopies) {
    const BML_TimerEvent wire{sizeof(wire), UINT64_C(0x100000001), "captured", BML_TIMER_RUNNING,
        BML_TIMER_REPEAT, BML_TIMER_TIMEBASE_TICK, UINT64_C(0x100000002), INT64_C(0x100000003), 0.25f};
    ScriptTimerEventView event(wire);
    ScriptTimerEventView copy;
    copy = event;
    ScriptTimerInfo info;
    EXPECT_EQ(BML_OK, copy.Read(info));
    EXPECT_EQ(wire.Handle, info.Handle);
    EXPECT_EQ(wire.CompletedIterations, info.CompletedIterations);
    EXPECT_EQ(wire.RemainingIterations, info.RemainingIterations);
    EXPECT_EQ("captured", info.Name);
    EXPECT_EQ(BML_ERROR_INVALID_HANDLE, ScriptTimerEventView().Read(info));
}

TEST_F(ScriptServiceLifecycleTest, CommandFrameCopiesRetireTogetherWithoutKeepingSinkAlive) {
    ScriptCommandInvocation invocation;
    invocation.Frame = std::make_shared<ScriptCommandFrame>();
    invocation.Frame->Name = "name"; invocation.Frame->Arguments = {"a"};
    auto copy = invocation;
    std::string text;
    EXPECT_EQ(BML_OK, copy.ReadArgument(0, text));
    EXPECT_EQ("a", text);
    EXPECT_EQ(BML_ERROR_NOT_FOUND, copy.ReadArgument(1, text));
    invocation.Frame->Active = false;
    EXPECT_EQ(BML_ERROR_INVALID_HANDLE, copy.ReadArgument(0, text));
    EXPECT_EQ(BML_ERROR_INVALID_HANDLE, copy.Write("late"));
    EXPECT_TRUE(copy.GetName().empty());
}

TEST_F(ScriptServiceLifecycleTest, DataShareReleaseInvalidatesOldRefAndSuppressesPendingRequest) {
    ScriptDataShareService service;
    ScriptDataShareHandle *ref = service.AddTestRequestForRelease(
        "script-service-old-datashare", {}, {}, nullptr, nullptr, m_OwnerA);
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

    DataShareStore::PumpAll();
    m_Registry.PumpFinalReleases();

    EXPECT_FALSE(ref->IsValid());
    ref->Release();
}

TEST_F(ScriptServiceLifecycleTest, DataShareReleaseSuppressesOldCallbackAndRunsNewCallbackOnce) {
    int oldCalls = 0;
    int newCalls = 0;
    const char value[] = "late";

    ScriptDataShareService service;
    ScriptDataShareHandle *ref = service.AddTestRequestForRelease(
        "script-service-reload-datashare",
        [&oldCalls](const ScriptDataShareEventView &) {
            ++oldCalls;
        },
        {}, nullptr, nullptr, m_OwnerA);
    ASSERT_NE(nullptr, ref);
    ASSERT_TRUE(ref->IsValid());

    service.Release();

    ScriptDataShareService newService;
    ScriptDataShareHandle *newRef = newService.AddTestRequestForRelease(
        "script-service-reload-datashare",
        [&newCalls](const ScriptDataShareEventView &event) {
            std::string text;
            EXPECT_TRUE(event.HasValue());
            EXPECT_TRUE(event.IsFinal());
            EXPECT_TRUE(event.HasBytes());
            EXPECT_EQ(BML_OK, event.ReadString(text));
            EXPECT_EQ(std::string("late"), text);
            ++newCalls;
        },
        {}, nullptr, nullptr, m_OwnerB);
    ASSERT_NE(nullptr, newRef);
    ASSERT_TRUE(newRef->IsValid());

    BML_DataShare *share = BML_GetDataShare(nullptr);
    ASSERT_NE(nullptr, share);
    EXPECT_EQ(1, BML_DataShare_Set(share, "script-service-reload-datashare", value, sizeof(value)));
    BML_DataShare_Release(share);

    DataShareStore::PumpAll();
    m_Registry.PumpFinalReleases();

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
    ScriptDataShareHandle *ref = service.AddTestRequestForRelease(
        "script-service-queued-datashare",
        [&calls](const ScriptDataShareEventView &event) {
            std::string text;
            EXPECT_TRUE(event.HasBytes());
            EXPECT_EQ(BML_OK, event.ReadString(text));
            EXPECT_EQ(std::string("queued"), text);
            ++calls;
        },
        {}, nullptr, nullptr, m_OwnerA);
    ASSERT_NE(nullptr, ref);

    BML_DataShare *share = BML_GetDataShare(nullptr);
    ASSERT_NE(nullptr, share);
    EXPECT_EQ(1, BML_DataShare_Set(share, "script-service-queued-datashare", value, sizeof(value)));
    BML_DataShare_Release(share);

    DataShareStore::PumpAll();
    m_Registry.PumpFinalReleases();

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
    ScriptDataShareHandle *ref = service.AddTestRequestForRelease(
        "script-service-counted-datashare",
        [&calls](const ScriptDataShareEventView &) {
            ++calls;
        },
        {}, nullptr, nullptr, m_OwnerA);
    ASSERT_NE(nullptr, ref);
    EXPECT_EQ(0u, service.GetQueuedCallbackCount());

    BML_DataShare *share = BML_GetDataShare(nullptr);
    ASSERT_NE(nullptr, share);
    EXPECT_EQ(1, BML_DataShare_Set(share, "script-service-counted-datashare", value, sizeof(value)));
    BML_DataShare_Release(share);

    DataShareStore::PumpAll();
    m_Registry.PumpFinalReleases();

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
    ScriptDataShareHandle *ref = service.AddTestRequestForRelease(
        "script-service-drop-queued-datashare",
        [&calls](const ScriptDataShareEventView &) {
            ++calls;
        },
        {}, nullptr, nullptr, m_OwnerA);
    ASSERT_NE(nullptr, ref);

    BML_DataShare *share = BML_GetDataShare(nullptr);
    ASSERT_NE(nullptr, share);
    EXPECT_EQ(1, BML_DataShare_Set(share, "script-service-drop-queued-datashare", value, sizeof(value)));
    BML_DataShare_Release(share);

    DataShareStore::PumpAll();
    m_Registry.PumpFinalReleases();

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
    ScriptDataShareHandle *ref = service.AddTestRequestForRelease(
        "script-service-cancel-queued-datashare",
        [&calls](const ScriptDataShareEventView &) {
            ++calls;
        },
        {}, nullptr, nullptr, m_OwnerA);
    ASSERT_NE(nullptr, ref);

    BML_DataShare *share = BML_GetDataShare(nullptr);
    ASSERT_NE(nullptr, share);
    EXPECT_EQ(1, BML_DataShare_Set(share, "script-service-cancel-queued-datashare", value, sizeof(value)));
    BML_DataShare_Release(share);

    DataShareStore::PumpAll();
    m_Registry.PumpFinalReleases();

    EXPECT_EQ(1u, service.GetQueuedCallbackCount());
    EXPECT_TRUE(ref->IsValid());
    EXPECT_EQ(BML_OK, ref->Cancel());
    EXPECT_FALSE(ref->IsValid());
    EXPECT_EQ(0u, service.GetQueuedCallbackCount());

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
    ScriptDataShareHandle *ref = service.AddTestRequestForRelease(
        "script-service-worker-datashare",
        [&](const ScriptDataShareEventView &event) {
            std::string text;
            EXPECT_TRUE(event.HasBytes());
            EXPECT_EQ(BML_OK, event.ReadString(text));
            EXPECT_EQ(std::string("worker"), text);
            callbackThread = std::this_thread::get_id();
            ++calls;
        },
        {}, nullptr, nullptr, m_OwnerA);
    ASSERT_NE(nullptr, ref);

    std::thread worker([&]() {
        triggerThread = std::this_thread::get_id();
        BML_DataShare *share = BML_GetDataShare(nullptr);
        ASSERT_NE(nullptr, share);
        EXPECT_EQ(1, BML_DataShare_Set(share, "script-service-worker-datashare", value, sizeof(value)));
        BML_DataShare_Release(share);
    });
    worker.join();

    DataShareStore::PumpAll();
    m_Registry.PumpFinalReleases();

    EXPECT_EQ(0, calls);

    service.ProcessQueuedCallbacks();

    EXPECT_EQ(1, calls);
    EXPECT_EQ(drainThread, callbackThread);
    EXPECT_NE(triggerThread, callbackThread);
    EXPECT_FALSE(ref->IsValid());
    ref->Release();
}

TEST_F(ScriptServiceLifecycleTest, DataShareRequestOncePreseededKeyQueuesInitialFinalEventAndDrains) {
    BML_DataShare *share = BML_GetDataShare(nullptr);
    ASSERT_NE(nullptr, share);
    const char value[] = "preseeded";
    EXPECT_EQ(1, BML_DataShare_Set(share, "script-service-preseeded-datashare", value, sizeof(value)));
    BML_DataShare_Release(share);

    int calls = 0;
    ScriptDataShareOutcome outcome = ScriptDataShareOutcome::AlreadyCompleted;
    int code = BML_ERROR_FAIL;
    ScriptDataShareService service;
    ScriptDataShareHandle *ref = service.AddTestRequestForRelease(
        "script-service-preseeded-datashare",
        [&calls](const ScriptDataShareEventView &event) {
            std::string text;
            EXPECT_TRUE(event.HasValue());
            EXPECT_TRUE(event.IsInitial());
            EXPECT_TRUE(event.IsFinal());
            EXPECT_GT(event.Version(), 0u);
            EXPECT_TRUE(event.HasBytes());
            EXPECT_EQ(BML_OK, event.ReadString(text));
            EXPECT_EQ(std::string("preseeded"), text);
            ++calls;
        },
        {}, &outcome, &code, m_OwnerA);
    ASSERT_NE(nullptr, ref);
    EXPECT_EQ(BML_OK, code);
    EXPECT_EQ(ScriptDataShareOutcome::Queued, outcome);

    DataShareStore::PumpAll();
    m_Registry.PumpFinalReleases();

    EXPECT_EQ(0, calls);
    EXPECT_EQ(1u, service.GetQueuedCallbackCount());

    service.ProcessQueuedCallbacks();

    EXPECT_EQ(1, calls);
    EXPECT_EQ(0u, service.GetQueuedCallbackCount());
    EXPECT_FALSE(ref->IsValid());
    ref->Release();
}

TEST_F(ScriptServiceLifecycleTest, DataShareCancelDuringCallbackAndDoubleCancelReturnInvalidHandle) {
    ScriptDataShareService service;
    ScriptDataShareHandle *ref = nullptr;
    int inCallbackCancelCode = BML_OK;
    int calls = 0;

    ref = service.AddTestRequestForRelease(
        "script-service-inflight-cancel-datashare",
        [&](const ScriptDataShareEventView &) {
            ++calls;
            inCallbackCancelCode = ref->Cancel();
        },
        {}, nullptr, nullptr, m_OwnerA);
    ASSERT_NE(nullptr, ref);

    BML_DataShare *share = BML_GetDataShare(nullptr);
    ASSERT_NE(nullptr, share);
    const char value[] = "inflight";
    EXPECT_EQ(1, BML_DataShare_Set(share, "script-service-inflight-cancel-datashare", value, sizeof(value)));
    BML_DataShare_Release(share);

    DataShareStore::PumpAll();
    m_Registry.PumpFinalReleases();
    service.ProcessQueuedCallbacks();
    EXPECT_EQ(1, calls);
    EXPECT_EQ(BML_ERROR_INVALID_HANDLE, inCallbackCancelCode);
    EXPECT_EQ(BML_ERROR_INVALID_HANDLE, ref->Cancel());
    ref->Release();

    ScriptDataShareHandle *queued = service.AddTestRequestForRelease(
        "script-service-double-cancel", {}, {}, nullptr, nullptr, m_OwnerA);
    ASSERT_NE(nullptr, queued);
    EXPECT_EQ(BML_OK, queued->Cancel());
    EXPECT_EQ(BML_ERROR_INVALID_HANDLE, queued->Cancel());
    m_Registry.PumpFinalReleases();
    queued->Release();
}

TEST_F(ScriptServiceLifecycleTest, DataShareZeroByteAndTypedReadContracts) {
    bool zeroCallbackSeen = false;
    bool boolCallbackSeen = false;

    ScriptDataShareService service;
    ScriptDataShareHandle *zeroRef = service.AddTestRequestForRelease(
        "script-service-zero-byte",
        [&](const ScriptDataShareEventView &event) {
            zeroCallbackSeen = true;
            EXPECT_TRUE(event.HasValue());
            EXPECT_FALSE(event.IsRemoved());
            EXPECT_FALSE(event.HasBytes());
            EXPECT_EQ(0u, event.Size());
            std::string str = "nonempty";
            EXPECT_EQ(BML_OK, event.ReadString(str));
            EXPECT_TRUE(str.empty());
            int32_t intValue = 7;
            EXPECT_EQ(BML_ERROR_TYPE_MISMATCH, event.ReadInt(intValue));
            EXPECT_EQ(7, intValue);
        },
        {}, nullptr, nullptr, m_OwnerA);
    ASSERT_NE(nullptr, zeroRef);

    BML_DataShare *share = BML_GetDataShare(nullptr);
    ASSERT_NE(nullptr, share);
    const char emptyByte = 0;
    EXPECT_EQ(1, BML_DataShare_Set(share, "script-service-zero-byte", &emptyByte, 0));

    DataShareStore::PumpAll();
    m_Registry.PumpFinalReleases();
    service.ProcessQueuedCallbacks();
    EXPECT_TRUE(zeroCallbackSeen);
    zeroRef->Release();

    ScriptDataShareHandle *badBoolRef = service.AddTestRequestForRelease(
        "script-service-invalid-bool-byte",
        [&](const ScriptDataShareEventView &event) {
            boolCallbackSeen = true;
            EXPECT_TRUE(event.HasBytes());
            EXPECT_EQ(1u, event.Size());
            bool flag = true;
            EXPECT_EQ(BML_ERROR_TYPE_MISMATCH, event.ReadBool(flag));
            std::string nulStr;
            const ScriptDataShareEventView nulView(nullptr, "a\0b", 3);
            EXPECT_EQ(BML_ERROR_TYPE_MISMATCH, nulView.ReadString(nulStr));
        },
        {}, nullptr, nullptr, m_OwnerA);
    ASSERT_NE(nullptr, badBoolRef);

    const uint8_t badBool = 2u;
    EXPECT_EQ(1, BML_DataShare_Set(share, "script-service-invalid-bool-byte", &badBool, sizeof(badBool)));
    BML_DataShare_Release(share);

    DataShareStore::PumpAll();
    m_Registry.PumpFinalReleases();
    service.ProcessQueuedCallbacks();
    EXPECT_TRUE(boolCallbackSeen);
    badBoolRef->Release();
}

TEST_F(ScriptServiceLifecycleTest, DataShareOwnerServicesAreIsolated) {
    int callsA = 0;
    int callsB = 0;

    ScriptDataShareService serviceA;
    ScriptDataShareService serviceB;

    ScriptDataShareHandle *refA = serviceA.AddTestRequestForRelease(
        "script-service-owner-shared-key",
        [&](const ScriptDataShareEventView &) { ++callsA; },
        {}, nullptr, nullptr, m_OwnerA);
    ScriptDataShareHandle *refB = serviceB.AddTestRequestForRelease(
        "script-service-owner-shared-key",
        [&](const ScriptDataShareEventView &event) {
            int32_t value = 0;
            EXPECT_EQ(BML_OK, event.ReadInt(value));
            EXPECT_EQ(42, value);
            ++callsB;
        },
        {}, nullptr, nullptr, m_OwnerB);
    ASSERT_NE(nullptr, refA);
    ASSERT_NE(nullptr, refB);

    serviceA.Release();
    EXPECT_FALSE(refA->IsValid());
    EXPECT_TRUE(refB->IsValid());

    BML_DataShare *share = BML_GetDataShare(nullptr);
    ASSERT_NE(nullptr, share);
    const int32_t payload = 42;
    EXPECT_EQ(1, BML_DataShare_Set(share, "script-service-owner-shared-key", &payload, sizeof(payload)));
    BML_DataShare_Release(share);

    DataShareStore::PumpAll();
    m_Registry.PumpFinalReleases();

    serviceA.ProcessQueuedCallbacks();
    serviceB.ProcessQueuedCallbacks();
    EXPECT_EQ(0, callsA);
    EXPECT_EQ(1, callsB);

    refA->Release();
    refB->Release();
}

TEST_F(ScriptServiceLifecycleTest, DataShareFreezeDropsQueuedAndBlocksNewCallbacks) {
    int calls = 0;
    const char value[] = "frozen";

    ScriptDataShareService service;
    ScriptDataShareHandle *ref = service.AddTestRequestForRelease(
        "script-service-freeze-datashare",
        [&](const ScriptDataShareEventView &) { ++calls; },
        {}, nullptr, nullptr, m_OwnerA);
    ASSERT_NE(nullptr, ref);

    BML_DataShare *share = BML_GetDataShare(nullptr);
    ASSERT_NE(nullptr, share);
    EXPECT_EQ(1, BML_DataShare_Set(share, "script-service-freeze-datashare", value, sizeof(value)));
    BML_DataShare_Release(share);

    DataShareStore::PumpAll();
    m_Registry.PumpFinalReleases();

    EXPECT_EQ(1u, service.GetQueuedCallbackCount());
    service.Freeze();
    EXPECT_EQ(0u, service.GetQueuedCallbackCount());
    EXPECT_FALSE(ref->IsValid());

    service.ProcessQueuedCallbacks();
    EXPECT_EQ(0, calls);
    ref->Release();
}

TEST_F(ScriptServiceLifecycleTest, DataShareWatchSupportsInitialCoalesceRemoveAndSelfCancel) {
    BML_DataShare *share = BML_GetDataShare(nullptr);
    ASSERT_NE(nullptr, share);
    EXPECT_EQ(1, BML_DataShare_Set(share, "script-service-watch", "v0", 3));

    struct TraceItem {
        ScriptDataShareEventKind Kind = ScriptDataShareEventKind::Set;
        uint64_t Version = 0;
        bool Initial = false;
        bool Final = false;
        std::string Text;
    };
    std::vector<TraceItem> trace;
    ScriptDataShareService service;
    ScriptDataShareHandle *watchRef = nullptr;
    int selfCancelCode = BML_ERROR_FAIL;

    watchRef = service.AddTestWatchForRelease(
        "script-service-watch",
        [&](const ScriptDataShareEventView &ev) {
            TraceItem item;
            item.Kind = ev.Kind();
            item.Version = ev.Version();
            item.Initial = ev.IsInitial();
            item.Final = ev.IsFinal();
            if (ev.HasValue())
                (void)ev.ReadString(item.Text);
            else {
                std::string dummy;
                EXPECT_EQ(BML_ERROR_NOT_FOUND, ev.ReadString(dummy));
            }
            trace.push_back(std::move(item));
            if (ev.IsRemoved())
                selfCancelCode = watchRef->Cancel();
        },
        true, {}, nullptr, m_OwnerA);
    ASSERT_NE(nullptr, watchRef);
    ASSERT_TRUE(watchRef->IsValid());

    DataShareStore::PumpAll();
    service.ProcessQueuedCallbacks();
    ASSERT_EQ(1u, trace.size());
    EXPECT_EQ(ScriptDataShareEventKind::Set, trace[0].Kind);
    EXPECT_TRUE(trace[0].Initial);
    EXPECT_FALSE(trace[0].Final);
    EXPECT_EQ("v0", trace[0].Text);
    EXPECT_TRUE(watchRef->IsValid());

    // Rapid updates coalesce before drain to latest Version.
    EXPECT_EQ(1, BML_DataShare_Set(share, "script-service-watch", "v1", 3));
    EXPECT_EQ(1, BML_DataShare_Set(share, "script-service-watch", "v2", 3));
    DataShareStore::PumpAll();
    service.ProcessQueuedCallbacks();
    ASSERT_EQ(2u, trace.size());
    EXPECT_EQ(ScriptDataShareEventKind::Set, trace[1].Kind);
    EXPECT_FALSE(trace[1].Initial);
    EXPECT_EQ("v2", trace[1].Text);
    EXPECT_GT(trace[1].Version, trace[0].Version);

    // Removal event allows self-cancel inside Watch callback.
    BML_DataShare_Remove(share, "script-service-watch");
    DataShareStore::PumpAll();
    service.ProcessQueuedCallbacks();
    m_Registry.PumpFinalReleases();

    ASSERT_EQ(3u, trace.size());
    EXPECT_EQ(ScriptDataShareEventKind::Remove, trace[2].Kind);
    EXPECT_EQ(BML_OK, selfCancelCode);
    EXPECT_FALSE(watchRef->IsValid());

    BML_DataShare_Set(share, "script-service-watch", "after-cancel", 13);
    DataShareStore::PumpAll();
    service.ProcessQueuedCallbacks();
    EXPECT_EQ(3u, trace.size());

    BML_DataShare_Release(share);
    watchRef->Release();
}

} // namespace Test
} // namespace BML
