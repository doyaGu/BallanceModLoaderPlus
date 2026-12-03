#include <gtest/gtest.h>

#include <atomic>
#include <future>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

#include "BML/DataShare.h"
#include "BML/DataShare.hpp"
#include "CustomMaps/CustomMapLoad.h"
#include "DataShare/DataShare.h"
#include "Loader/ModCallFrame.h"
#include "Loader/ModResourceRegistry.h"

namespace BML {
namespace Test {

namespace {

struct WatchEventSnapshot {
    std::string Key;
    uint64_t Version = 0;
    uint32_t Kind = 0;
    uint32_t Flags = 0;
    std::vector<uint8_t> Data;
};

struct WatchProbe {
    std::atomic<int> Callbacks{0};
    std::atomic<int> Releases{0};
    std::vector<WatchEventSnapshot> Events;
    ModCallFrame *Frame = nullptr;
    bool CallbackProtected = true;
    bool ReleaseProtected = true;
};

void BML_CDECL RecordWatchEvent(const BML_DataShareEvent *event, void *userdata) {
    auto *probe = static_cast<WatchProbe *>(userdata);
    ASSERT_NE(nullptr, probe);
    ASSERT_NE(nullptr, event);
    if (probe->Frame && !probe->Frame->IsCallActiveOnCurrentThread())
        probe->CallbackProtected = false;
    WatchEventSnapshot snap;
    snap.Key = event->Key ? event->Key : "";
    snap.Version = event->Version;
    snap.Kind = event->Kind;
    snap.Flags = event->Flags;
    if (event->Data && event->DataSize > 0) {
        const auto *bytes = static_cast<const uint8_t *>(event->Data);
        snap.Data.assign(bytes, bytes + event->DataSize);
    }
    probe->Events.push_back(std::move(snap));
    probe->Callbacks.fetch_add(1, std::memory_order_relaxed);
}

void BML_CDECL RecordWatchRelease(void *userdata) {
    auto *probe = static_cast<WatchProbe *>(userdata);
    ASSERT_NE(nullptr, probe);
    if (probe->Frame && !probe->Frame->IsCallActiveOnCurrentThread())
        probe->ReleaseProtected = false;
    probe->Releases.fetch_add(1, std::memory_order_relaxed);
}

void BML_CDECL ThrowingWatchCallback(const BML_DataShareEvent *event, void *userdata) {
    RecordWatchEvent(event, userdata);
    throw std::runtime_error("watch callback failed");
}

void BML_CDECL ThrowingWatchRelease(void *userdata) {
    RecordWatchRelease(userdata);
    throw std::runtime_error("watch release failed");
}

void BML_CDECL ForeignWatchCallback(const BML_DataShareEvent *, void *userdata) {
    auto *probe = static_cast<WatchProbe *>(userdata);
    if (probe)
        probe->Callbacks.fetch_add(1, std::memory_order_relaxed);
}

void BML_CDECL ForeignWatchRelease(void *userdata) {
    auto *probe = static_cast<WatchProbe *>(userdata);
    if (probe)
        probe->Releases.fetch_add(1, std::memory_order_relaxed);
}

struct SelfCancelProbe {
    BML_DataShare *Share = nullptr;
    BML_ModContextHandle Owner = 0;
    BML_DataShareWatch Watch = BML_DATASHARE_INVALID_WATCH;
    int Callbacks = 0;
    int Releases = 0;
    int CancelCode = BML_ERROR_FAIL;
    int DoubleCancelCode = BML_OK;
};

void BML_CDECL SelfCancelCallback(const BML_DataShareEvent *, void *userdata) {
    auto *probe = static_cast<SelfCancelProbe *>(userdata);
    ASSERT_NE(nullptr, probe);
    ++probe->Callbacks;
    probe->CancelCode = BML_DataShare_CancelWatch(probe->Share, probe->Owner, probe->Watch);
    probe->DoubleCancelCode = BML_DataShare_CancelWatch(probe->Share, probe->Owner, probe->Watch);
}

void BML_CDECL SelfCancelRelease(void *userdata) {
    auto *probe = static_cast<SelfCancelProbe *>(userdata);
    ASSERT_NE(nullptr, probe);
    ++probe->Releases;
}

class DataShareTest : public ::testing::Test {
protected:
    void SetUp() override {
        DataShareStore::ClearHostRuntime(nullptr);
        DataShareStore::SetAddressValidator(nullptr);
        DataShareStore::SetCallFrame(nullptr);
        DataShareStore::SetResourceRegistry(nullptr);
        DataShareStore::ResetRegistryForTests();

        DataShareStore::SetResourceRegistry(&m_Registry);
        DataShareStore::SetCallFrame(&m_CallFrame);
        ASSERT_EQ(BML_OK,
                  m_Registry.IssueOwner("test.owner.a",
                                        reinterpret_cast<ModRecord *>(0x1001), nullptr, 1,
                                        OwnerKind::Native, m_OwnerA));
        ASSERT_EQ(BML_OK,
                  m_Registry.IssueOwner("test.owner.b",
                                        reinterpret_cast<ModRecord *>(0x1002), nullptr, 1,
                                        OwnerKind::Native, m_OwnerB));
    }

    void TearDown() override {
        DataShareStore::ClearHostRuntime(&m_Registry);
        DataShareStore::SetAddressValidator(nullptr);
        DataShareStore::SetCallFrame(nullptr);
        DataShareStore::SetResourceRegistry(nullptr);
        DataShareStore::ResetRegistryForTests();
        m_Registry.ClearForShutdown();
    }

    ModCallFrame m_CallFrame;
    ModResourceRegistry m_Registry;
    BML_ModContextHandle m_OwnerA = 0;
    BML_ModContextHandle m_OwnerB = 0;
};

} // namespace

TEST_F(DataShareTest, OnceGameThreadFiresOnPumpAndReleasesOnce) {
    BML_DataShare *share = BML_GetDataShare("once-game-thread");
    ASSERT_NE(nullptr, share);

    WatchProbe probe;
    probe.Frame = &m_CallFrame;
    BML_DataShareWatchDesc desc{
        sizeof(desc),
        "pending-key",
        BML_DATASHARE_WATCH_ONCE,
        BML_DATASHARE_EXEC_GAME_THREAD,
        BML_DATASHARE_WATCH_FLAG_NONE,
        0,
        RecordWatchEvent,
        RecordWatchRelease,
        &probe,
    };
    BML_DataShareWatch watch = BML_DATASHARE_INVALID_WATCH;
    uint32_t outcome = BML_DATASHARE_WATCH_ALREADY_COMPLETED;
    ASSERT_EQ(BML_OK, BML_DataShare_Watch(share, m_OwnerA, &desc, &watch, &outcome));
    EXPECT_NE(BML_DATASHARE_INVALID_WATCH, watch);
    EXPECT_EQ(BML_DATASHARE_WATCH_ACTIVE, outcome);

    const char payload[] = "ready";
    EXPECT_EQ(1, BML_DataShare_Set(share, "pending-key", payload, sizeof(payload)));
    EXPECT_EQ(0, probe.Callbacks.load());
    EXPECT_EQ(0, probe.Releases.load());

    DataShareStore::PumpAll();
    EXPECT_EQ(1, probe.Callbacks.load());
    ASSERT_EQ(1u, probe.Events.size());
    EXPECT_EQ("pending-key", probe.Events[0].Key);
    EXPECT_EQ(BML_DATASHARE_EVENT_SET, probe.Events[0].Kind);
    EXPECT_EQ(BML_DATASHARE_EVENT_FINAL, probe.Events[0].Flags);
    EXPECT_EQ(1u, probe.Events[0].Version);
    EXPECT_TRUE(probe.CallbackProtected);
    EXPECT_EQ(0, probe.Releases.load());

    EXPECT_EQ(1u, m_Registry.PumpFinalReleases());
    EXPECT_EQ(1, probe.Releases.load());
    EXPECT_TRUE(probe.ReleaseProtected);

    // Further updates must not fire the completed ONCE watch again.
    EXPECT_EQ(1, BML_DataShare_Set(share, "pending-key", "second", 7));
    DataShareStore::PumpAll();
    EXPECT_EQ(1, probe.Callbacks.load());
    EXPECT_EQ(1, probe.Releases.load());
    EXPECT_EQ(BML_ERROR_INVALID_HANDLE, BML_DataShare_CancelWatch(share, m_OwnerA, watch));

    BML_DataShare_Release(share);
}

TEST_F(DataShareTest, OncePreseededGameThreadCanBeCancelledBeforePumpAndReleasesOnce) {
    BML_DataShare *share = BML_GetDataShare("once-preseeded-game");
    ASSERT_NE(nullptr, share);
    EXPECT_EQ(1, BML_DataShare_Set(share, "preseeded", "v1", 3));

    WatchProbe probe;
    BML_DataShareWatchDesc desc{
        sizeof(desc),
        "preseeded",
        BML_DATASHARE_WATCH_ONCE,
        BML_DATASHARE_EXEC_GAME_THREAD,
        BML_DATASHARE_WATCH_FLAG_NONE,
        0,
        RecordWatchEvent,
        RecordWatchRelease,
        &probe,
    };
    BML_DataShareWatch watch = BML_DATASHARE_INVALID_WATCH;
    uint32_t outcome = BML_DATASHARE_WATCH_ALREADY_COMPLETED;
    ASSERT_EQ(BML_OK, BML_DataShare_Watch(share, m_OwnerA, &desc, &watch, &outcome));
    EXPECT_NE(BML_DATASHARE_INVALID_WATCH, watch);
    EXPECT_EQ(BML_DATASHARE_WATCH_ACTIVE, outcome);
    EXPECT_EQ(0, probe.Callbacks.load());

    EXPECT_EQ(BML_OK, BML_DataShare_CancelWatch(share, m_OwnerA, watch));
    EXPECT_EQ(BML_ERROR_INVALID_HANDLE, BML_DataShare_CancelWatch(share, m_OwnerA, watch));

    DataShareStore::PumpAll();
    EXPECT_EQ(0, probe.Callbacks.load());
    EXPECT_EQ(1u, m_Registry.PumpFinalReleases());
    EXPECT_EQ(1, probe.Releases.load());

    BML_DataShare_Release(share);
}

TEST_F(DataShareTest, OnceCallerThreadPreseededCompletesInlineAndReleasesOnSafepoint) {
    BML_DataShare *share = BML_GetDataShare("once-caller-thread");
    ASSERT_NE(nullptr, share);
    EXPECT_EQ(1, BML_DataShare_Set(share, "ready-now", "hello", 6));

    WatchProbe probe;
    probe.Frame = &m_CallFrame;
    BML_DataShareWatchDesc desc{
        sizeof(desc),
        "ready-now",
        BML_DATASHARE_WATCH_ONCE,
        BML_DATASHARE_EXEC_CALLER_THREAD,
        BML_DATASHARE_WATCH_FLAG_NONE,
        0,
        RecordWatchEvent,
        RecordWatchRelease,
        &probe,
    };
    BML_DataShareWatch watch = 12345u;
    uint32_t outcome = BML_DATASHARE_WATCH_ACTIVE;
    ASSERT_EQ(BML_OK, BML_DataShare_Watch(share, m_OwnerA, &desc, &watch, &outcome));
    EXPECT_EQ(BML_DATASHARE_INVALID_WATCH, watch);
    EXPECT_EQ(BML_DATASHARE_WATCH_ALREADY_COMPLETED, outcome);
    EXPECT_EQ(1, probe.Callbacks.load());
    ASSERT_EQ(1u, probe.Events.size());
    EXPECT_EQ(BML_DATASHARE_EVENT_INITIAL | BML_DATASHARE_EVENT_FINAL, probe.Events[0].Flags);
    EXPECT_TRUE(probe.CallbackProtected);
    EXPECT_EQ(0, probe.Releases.load());

    EXPECT_EQ(1u, m_Registry.PumpFinalReleases());
    EXPECT_EQ(1, probe.Releases.load());

    // Absent key under CALLER_THREAD fires inline during Set() on writer thread.
    WatchProbe deferredProbe;
    BML_DataShareWatchDesc absentDesc{
        sizeof(absentDesc),
        "later-inline",
        BML_DATASHARE_WATCH_ONCE,
        BML_DATASHARE_EXEC_CALLER_THREAD,
        BML_DATASHARE_WATCH_FLAG_NONE,
        0,
        RecordWatchEvent,
        RecordWatchRelease,
        &deferredProbe,
    };
    BML_DataShareWatch deferredWatch = BML_DATASHARE_INVALID_WATCH;
    ASSERT_EQ(BML_OK, BML_DataShare_Watch(share, m_OwnerA, &absentDesc, &deferredWatch, &outcome));
    EXPECT_NE(BML_DATASHARE_INVALID_WATCH, deferredWatch);
    EXPECT_EQ(BML_DATASHARE_WATCH_ACTIVE, outcome);

    EXPECT_EQ(1, BML_DataShare_Set(share, "later-inline", "go", 3));
    EXPECT_EQ(1, deferredProbe.Callbacks.load());
    EXPECT_EQ(BML_DATASHARE_EVENT_FINAL, deferredProbe.Events[0].Flags);
    EXPECT_EQ(1u, m_Registry.PumpFinalReleases());
    EXPECT_EQ(1, deferredProbe.Releases.load());

    BML_DataShare_Release(share);
}

TEST_F(DataShareTest, WatchContinuousCoalescesZeroByteSetAndRemoveAndMonotonicVersion) {
    BML_DataShare *share = BML_GetDataShare("watch-coalesce");
    ASSERT_NE(nullptr, share);
    EXPECT_EQ(1, BML_DataShare_Set(share, "state", "init", 5));

    WatchProbe probe;
    BML_DataShareWatchDesc desc{
        sizeof(desc),
        "state",
        BML_DATASHARE_WATCH_CONTINUOUS,
        BML_DATASHARE_EXEC_GAME_THREAD,
        BML_DATASHARE_WATCH_FLAG_EMIT_INITIAL | BML_DATASHARE_WATCH_FLAG_COALESCE_LATEST,
        0,
        RecordWatchEvent,
        RecordWatchRelease,
        &probe,
    };
    BML_DataShareWatch watch = BML_DATASHARE_INVALID_WATCH;
    ASSERT_EQ(BML_OK, BML_DataShare_Watch(share, m_OwnerA, &desc, &watch, nullptr));
    ASSERT_NE(BML_DATASHARE_INVALID_WATCH, watch);

    // Burst writes before pump coalesce to latest Version (here 0-byte SET).
    EXPECT_EQ(1, BML_DataShare_Set(share, "state", "mid", 4));
    EXPECT_EQ(1, BML_DataShare_Set(share, "state", nullptr, 0));
    DataShareStore::PumpAll();

    ASSERT_EQ(1u, probe.Events.size());
    EXPECT_EQ(BML_DATASHARE_EVENT_SET, probe.Events[0].Kind);
    EXPECT_EQ(3u, probe.Events[0].Version);
    EXPECT_TRUE(probe.Events[0].Data.empty());
    EXPECT_EQ(0u, probe.Events[0].Flags);

    // Remove coalesces to REMOVE after another SET.
    EXPECT_EQ(1, BML_DataShare_Set(share, "state", "temp", 5));
    BML_DataShare_Remove(share, "state");
    DataShareStore::PumpAll();

    ASSERT_EQ(2u, probe.Events.size());
    EXPECT_EQ(BML_DATASHARE_EVENT_REMOVE, probe.Events[1].Kind);
    EXPECT_EQ(5u, probe.Events[1].Version);
    EXPECT_TRUE(probe.Events[1].Data.empty());

    EXPECT_EQ(BML_OK, BML_DataShare_CancelWatch(share, m_OwnerA, watch));
    EXPECT_EQ(1u, m_Registry.PumpFinalReleases());
    EXPECT_EQ(1, probe.Releases.load());

    BML_DataShare_Release(share);
}

TEST_F(DataShareTest, WatchValidationOwnerChecksAndFailureCleanliness) {
    BML_DataShare *share = BML_GetDataShare("watch-validation");
    ASSERT_NE(nullptr, share);

    DataShareStore::SetAddressValidator(
        [](BML_ModContextHandle, const void *cb, const void *rel) noexcept -> bool {
            return cb != reinterpret_cast<const void *>(&ForeignWatchCallback) &&
                   rel != reinterpret_cast<const void *>(&ForeignWatchRelease);
        });

    WatchProbe probe;
    BML_DataShareWatch watch = 77u;
    uint32_t outcome = BML_DATASHARE_WATCH_ALREADY_COMPLETED;

    // 1. Version mismatch on StructSize
    BML_DataShareWatchDesc badSize{
        sizeof(BML_DataShareWatchDesc) - 1,
        "k",
        BML_DATASHARE_WATCH_ONCE,
        BML_DATASHARE_EXEC_GAME_THREAD,
        BML_DATASHARE_WATCH_FLAG_NONE,
        0,
        RecordWatchEvent,
        RecordWatchRelease,
        &probe,
    };
    EXPECT_EQ(BML_ERROR_VERSION_MISMATCH,
              BML_DataShare_Watch(share, m_OwnerA, &badSize, &watch, &outcome));
    EXPECT_EQ(BML_DATASHARE_INVALID_WATCH, watch);
    EXPECT_EQ(BML_DATASHARE_WATCH_ACTIVE, outcome);

    // 2. Invalid key / reserved / flags
    BML_DataShareWatchDesc badKey = badSize;
    badKey.StructSize = sizeof(badKey);
    badKey.Key = "";
    EXPECT_EQ(BML_ERROR_INVALID_PARAMETER,
              BML_DataShare_Watch(share, m_OwnerA, &badKey, &watch, &outcome));

    BML_DataShareWatchDesc badOnceFlag = badKey;
    badOnceFlag.Key = "valid";
    badOnceFlag.Flags = BML_DATASHARE_WATCH_FLAG_EMIT_INITIAL;
    EXPECT_EQ(BML_ERROR_INVALID_PARAMETER,
              BML_DataShare_Watch(share, m_OwnerA, &badOnceFlag, &watch, &outcome));

    // 3. Invalid / zero ctx
    BML_DataShareWatchDesc validDesc = badOnceFlag;
    validDesc.Flags = BML_DATASHARE_WATCH_FLAG_NONE;
    EXPECT_EQ(BML_ERROR_INVALID_HANDLE,
              BML_DataShare_Watch(share, 0, &validDesc, &watch, &outcome));

    // 4. Foreign callback / release rejected with ACCESS_DENIED and zero Release call
    BML_DataShareWatchDesc foreignCb = validDesc;
    foreignCb.Callback = ForeignWatchCallback;
    EXPECT_EQ(BML_ERROR_ACCESS_DENIED,
              BML_DataShare_Watch(share, m_OwnerA, &foreignCb, &watch, &outcome));

    BML_DataShareWatchDesc foreignRel = validDesc;
    foreignRel.Release = ForeignWatchRelease;
    EXPECT_EQ(BML_ERROR_ACCESS_DENIED,
              BML_DataShare_Watch(share, m_OwnerA, &foreignRel, &watch, &outcome));

    EXPECT_EQ(0, probe.Callbacks.load());
    EXPECT_EQ(0, probe.Releases.load());
    EXPECT_EQ(0u, m_Registry.PumpFinalReleases());

    // 5. Cross-owner cancellation rejected with ACCESS_DENIED
    ASSERT_EQ(BML_OK, BML_DataShare_Watch(share, m_OwnerA, &validDesc, &watch, &outcome));
    EXPECT_EQ(BML_ERROR_ACCESS_DENIED, BML_DataShare_CancelWatch(share, m_OwnerB, watch));
    EXPECT_EQ(BML_OK, BML_DataShare_CancelWatch(share, m_OwnerA, watch));
    EXPECT_EQ(1u, m_Registry.PumpFinalReleases());
    EXPECT_EQ(1, probe.Releases.load());

    DataShareStore::SetAddressValidator(nullptr);
    BML_DataShare_Release(share);
}

TEST_F(DataShareTest, WatchSelfCancelInsideCallbackAndExceptionIsolation) {
    BML_DataShare *share = BML_GetDataShare("watch-self-cancel");
    ASSERT_NE(nullptr, share);

    SelfCancelProbe selfProbe;
    selfProbe.Share = share;
    selfProbe.Owner = m_OwnerA;
    BML_DataShareWatchDesc selfDesc{
        sizeof(selfDesc),
        "self-cancel",
        BML_DATASHARE_WATCH_CONTINUOUS,
        BML_DATASHARE_EXEC_GAME_THREAD,
        BML_DATASHARE_WATCH_FLAG_NONE,
        0,
        SelfCancelCallback,
        SelfCancelRelease,
        &selfProbe,
    };
    ASSERT_EQ(BML_OK,
              BML_DataShare_Watch(share, m_OwnerA, &selfDesc, &selfProbe.Watch, nullptr));

    EXPECT_EQ(1, BML_DataShare_Set(share, "self-cancel", "a", 2));
    DataShareStore::PumpAll();
    EXPECT_EQ(1, selfProbe.Callbacks);
    EXPECT_EQ(BML_OK, selfProbe.CancelCode);
    EXPECT_EQ(BML_ERROR_INVALID_HANDLE, selfProbe.DoubleCancelCode);
    EXPECT_EQ(1u, m_Registry.PumpFinalReleases());
    EXPECT_EQ(1, selfProbe.Releases);

    // Throwing callback and throwing release do not escape C API.
    WatchProbe throwProbe;
    BML_DataShareWatchDesc throwDesc{
        sizeof(throwDesc),
        "throwing-key",
        BML_DATASHARE_WATCH_ONCE,
        BML_DATASHARE_EXEC_GAME_THREAD,
        BML_DATASHARE_WATCH_FLAG_NONE,
        0,
        ThrowingWatchCallback,
        ThrowingWatchRelease,
        &throwProbe,
    };
    BML_DataShareWatch throwWatch = BML_DATASHARE_INVALID_WATCH;
    ASSERT_EQ(BML_OK, BML_DataShare_Watch(share, m_OwnerA, &throwDesc, &throwWatch, nullptr));
    EXPECT_EQ(1, BML_DataShare_Set(share, "throwing-key", "boom", 5));
    EXPECT_NO_THROW(DataShareStore::PumpAll());
    EXPECT_NO_THROW(EXPECT_EQ(1u, m_Registry.PumpFinalReleases()));
    EXPECT_EQ(1, throwProbe.Callbacks.load());
    EXPECT_EQ(1, throwProbe.Releases.load());

    BML_DataShare_Release(share);
}

TEST_F(DataShareTest, CallerThreadBlockedUnloadReturnsBusyThenRetriesOrAbandons) {
    BML_DataShare *share = BML_GetDataShare("caller-thread-unload");
    ASSERT_NE(nullptr, share);

    struct BarrierProbe {
        std::promise<void> EnteredPromise;
        std::shared_future<void> Entered = EnteredPromise.get_future().share();
        std::promise<void> ReleasePromise;
        std::shared_future<void> Release = ReleasePromise.get_future().share();
        std::atomic<int> Callbacks{0};
        std::atomic<int> Releases{0};
    };

    auto barrierCallback = [](const BML_DataShareEvent *, void *ud) {
        auto *bp = static_cast<BarrierProbe *>(ud);
        bp->Callbacks.fetch_add(1, std::memory_order_relaxed);
        bp->EnteredPromise.set_value();
        bp->Release.wait();
    };
    auto barrierRelease = [](void *ud) {
        auto *bp = static_cast<BarrierProbe *>(ud);
        bp->Releases.fetch_add(1, std::memory_order_relaxed);
    };

    // Part A: Blocking callback makes TryRetireOwner return BUSY; retry succeeds after exit.
    {
        BarrierProbe probe;
        BML_DataShareWatchDesc desc{
            sizeof(desc),
            "blocking-key",
            BML_DATASHARE_WATCH_CONTINUOUS,
            BML_DATASHARE_EXEC_CALLER_THREAD,
            BML_DATASHARE_WATCH_FLAG_NONE,
            0,
            barrierCallback,
            barrierRelease,
            &probe,
        };
        BML_DataShareWatch watch = BML_DATASHARE_INVALID_WATCH;
        ASSERT_EQ(BML_OK, BML_DataShare_Watch(share, m_OwnerA, &desc, &watch, nullptr));

        std::thread writer([&] { (void) BML_DataShare_Set(share, "blocking-key", "x", 2); });
        probe.Entered.wait();

        m_Registry.FreezeOwner(m_OwnerA);
        DataShareStore::RetireOwner(m_OwnerA);
        EXPECT_EQ(BML_ERROR_BUSY, m_Registry.TryRetireOwner(m_OwnerA));
        EXPECT_EQ(0, probe.Releases.load());

        probe.ReleasePromise.set_value();
        writer.join();

        EXPECT_EQ(BML_ERROR_BUSY, m_Registry.TryRetireOwner(m_OwnerA));
        EXPECT_EQ(1u, m_Registry.PumpFinalReleases());
        EXPECT_EQ(1, probe.Releases.load());
        EXPECT_EQ(BML_OK, m_Registry.TryRetireOwner(m_OwnerA));
    }

    // Part B: Un-drainable worker transitions cleanly via AbandonAll() without deadlocking.
    {
        auto *probe = new BarrierProbe();
        BML_DataShareWatchDesc desc{
            sizeof(desc),
            "abandon-key",
            BML_DATASHARE_WATCH_CONTINUOUS,
            BML_DATASHARE_EXEC_CALLER_THREAD,
            BML_DATASHARE_WATCH_FLAG_NONE,
            0,
            barrierCallback,
            barrierRelease,
            probe,
        };
        BML_DataShareWatch watch = BML_DATASHARE_INVALID_WATCH;
        ASSERT_EQ(BML_OK, BML_DataShare_Watch(share, m_OwnerB, &desc, &watch, nullptr));

        std::thread writer([&] { (void) BML_DataShare_Set(share, "abandon-key", "y", 2); });
        probe->Entered.wait();

        m_Registry.FreezeOwner(m_OwnerB);
        DataShareStore::RetireOwner(m_OwnerB);
        EXPECT_EQ(BML_ERROR_BUSY, m_Registry.TryRetireOwner(m_OwnerB));
        m_Registry.AbandonAll();

        probe->ReleasePromise.set_value();
        writer.join();
        delete probe;
    }

    BML_DataShare_Release(share);
}

TEST_F(DataShareTest, CustomMapLoadProtocolRoundTripsAttemptIdentityAndOutcome) {
    BML_DataShare *share = BML_GetDataShare("custom-map-load-protocol");
    ASSERT_NE(nullptr, share);

    ASSERT_TRUE(CustomMapLoad::WriteRequest(share, 42));
    CustomMapLoad::Request request;
    ASSERT_TRUE(CustomMapLoad::ReadRequest(share, request));
    EXPECT_EQ(request.Attempt, 42u);

    ASSERT_TRUE(CustomMapLoad::WriteResult(
        share, request.Attempt, CustomMapLoad::Outcome::Failed));
    CustomMapLoad::Result result;
    ASSERT_TRUE(CustomMapLoad::ReadResult(share, result));
    EXPECT_EQ(result.Attempt, request.Attempt);
    EXPECT_EQ(result.Value, CustomMapLoad::Outcome::Failed);

    BML_DataShare_Release(share);
}

TEST_F(DataShareTest, CopyExDistinguishesAbsentZeroByteAndNonEmptySingleCall) {
    BML_DataShare *share = BML_GetDataShare("copyex-atomic-presence");
    ASSERT_NE(nullptr, share);

    std::size_t fullSize = 99;
    EXPECT_EQ(BML_DataShare_CopyEx(share, "missing", nullptr, 0, &fullSize), 0);
    EXPECT_EQ(fullSize, 0u);

    ASSERT_EQ(BML_DataShare_Set(share, "zero", nullptr, 0), 1);
    fullSize = 99;
    EXPECT_EQ(BML_DataShare_CopyEx(share, "zero", nullptr, 0, &fullSize), 1);
    EXPECT_EQ(fullSize, 0u);

    const std::uint8_t payload[] = {1, 2, 3, 4, 5};
    ASSERT_EQ(BML_DataShare_Set(share, "bytes", payload, sizeof(payload)), 1);
    fullSize = 0;
    EXPECT_EQ(BML_DataShare_CopyEx(share, "bytes", nullptr, 0, &fullSize), -5);
    EXPECT_EQ(fullSize, 5u);

    BML_DataShare_Release(share);
}

TEST_F(DataShareTest, PumpPreAdmissionOnceCancelSkipsSubsequentQueuedOnceWatch) {
    BML_DataShare *share = BML_GetDataShare("pump-pre-admission-cancel");
    ASSERT_NE(nullptr, share);

    struct ChainCancelProbe {
        BML_DataShare *Share = nullptr;
        BML_ModContextHandle Owner = 0;
        BML_DataShareWatch TargetWatch = BML_DATASHARE_INVALID_WATCH;
        int FirstCallbacks = 0;
        int FirstReleases = 0;
        int SecondCallbacks = 0;
        int SecondReleases = 0;
        int CancelStatus = BML_ERROR_FAIL;
    } probe{share, m_OwnerA};

    BML_DataShareWatchDesc firstDesc{
        sizeof(firstDesc),
        "chain-key",
        BML_DATASHARE_WATCH_ONCE,
        BML_DATASHARE_EXEC_GAME_THREAD,
        BML_DATASHARE_WATCH_FLAG_NONE,
        0,
        [](const BML_DataShareEvent *, void *ud) {
            auto *p = static_cast<ChainCancelProbe *>(ud);
            ++p->FirstCallbacks;
            p->CancelStatus = BML_DataShare_CancelWatch(p->Share, p->Owner, p->TargetWatch);
        },
        [](void *ud) { ++static_cast<ChainCancelProbe *>(ud)->FirstReleases; },
        &probe,
    };
    BML_DataShareWatch firstWatch = BML_DATASHARE_INVALID_WATCH;
    ASSERT_EQ(BML_OK, BML_DataShare_Watch(share, m_OwnerA, &firstDesc, &firstWatch, nullptr));

    BML_DataShareWatchDesc secondDesc{
        sizeof(secondDesc),
        "chain-key",
        BML_DATASHARE_WATCH_ONCE,
        BML_DATASHARE_EXEC_GAME_THREAD,
        BML_DATASHARE_WATCH_FLAG_NONE,
        0,
        [](const BML_DataShareEvent *, void *ud) {
            ++static_cast<ChainCancelProbe *>(ud)->SecondCallbacks;
        },
        [](void *ud) { ++static_cast<ChainCancelProbe *>(ud)->SecondReleases; },
        &probe,
    };
    ASSERT_EQ(BML_OK,
              BML_DataShare_Watch(share, m_OwnerA, &secondDesc, &probe.TargetWatch, nullptr));

    ASSERT_EQ(1, BML_DataShare_Set(share, "chain-key", "go", 3));
    DataShareStore::PumpAll();

    EXPECT_EQ(1, probe.FirstCallbacks);
    EXPECT_EQ(BML_OK, probe.CancelStatus);
    EXPECT_EQ(0, probe.SecondCallbacks);
    EXPECT_EQ(2u, m_Registry.PumpFinalReleases());
    EXPECT_EQ(1, probe.FirstReleases);
    EXPECT_EQ(1, probe.SecondReleases);
    EXPECT_EQ(BML_OK, m_Registry.TryRetireOwner(m_OwnerA));

    BML_DataShare_Release(share);
}

TEST_F(DataShareTest, ContinuousEmitInitialCallerThreadOrdersInitialBeforeConcurrentSet) {
    BML_DataShare *share = BML_GetDataShare("initial-caller-order");
    ASSERT_NE(nullptr, share);

    for (uint32_t extraFlags : {0u, static_cast<uint32_t>(BML_DATASHARE_WATCH_FLAG_COALESCE_LATEST)}) {
        const std::string key = extraFlags ? "order-coalesced" : "order-fifo";
        ASSERT_EQ(1, BML_DataShare_Set(share, key.c_str(), "v1", 3));

        struct OrderProbe {
            std::promise<void> EnteredInitialPromise;
            std::shared_future<void> EnteredInitial = EnteredInitialPromise.get_future().share();
            std::promise<void> AllowReturnPromise;
            std::shared_future<void> AllowReturn = AllowReturnPromise.get_future().share();
            std::atomic<bool> Signaled{false};
            std::vector<uint64_t> Versions;
            std::vector<uint32_t> Flags;
        } probe;

        BML_DataShareWatchDesc desc{
            sizeof(desc),
            key.c_str(),
            BML_DATASHARE_WATCH_CONTINUOUS,
            BML_DATASHARE_EXEC_CALLER_THREAD,
            BML_DATASHARE_WATCH_FLAG_EMIT_INITIAL | extraFlags,
            0,
            [](const BML_DataShareEvent *ev, void *ud) {
                auto *p = static_cast<OrderProbe *>(ud);
                p->Versions.push_back(ev->Version);
                p->Flags.push_back(ev->Flags);
                if (!p->Signaled.exchange(true, std::memory_order_acq_rel)) {
                    p->EnteredInitialPromise.set_value();
                    p->AllowReturn.wait();
                }
            },
            nullptr,
            &probe,
        };

        BML_DataShareWatch watch = BML_DATASHARE_INVALID_WATCH;
        std::thread registrar([&] {
            EXPECT_EQ(BML_OK, BML_DataShare_Watch(share, m_OwnerA, &desc, &watch, nullptr));
        });

        probe.EnteredInitial.wait();
        EXPECT_EQ(1, BML_DataShare_Set(share, key.c_str(), "v2", 3));
        EXPECT_EQ(1, BML_DataShare_Set(share, key.c_str(), "v3", 3));
        probe.AllowReturnPromise.set_value();
        registrar.join();

        ASSERT_FALSE(probe.Versions.empty());
        EXPECT_NE(0u, probe.Flags[0] & BML_DATASHARE_EVENT_INITIAL);
        for (size_t i = 1; i < probe.Versions.size(); ++i)
            EXPECT_LT(probe.Versions[i - 1], probe.Versions[i]);
        if (extraFlags == 0u) {
            EXPECT_EQ(3u, probe.Versions.size());
        } else {
            EXPECT_EQ(2u, probe.Versions.size());
            EXPECT_EQ(3u, probe.Versions.back());
        }

        EXPECT_EQ(BML_OK, BML_DataShare_CancelWatch(share, m_OwnerA, watch));
        (void)m_Registry.PumpFinalReleases();
    }

    BML_DataShare_Release(share);
}

TEST_F(DataShareTest, CoalesceLatestFlagControlsQueueCoalescingVsFifo) {
    BML_DataShare *share = BML_GetDataShare("coalesce-flag-behavior");
    ASSERT_NE(nullptr, share);

    // Without COALESCE_LATEST: all 5 updates are delivered FIFO and all QueuedRefs release.
    WatchProbe fifoProbe;
    BML_DataShareWatchDesc fifoDesc{
        sizeof(fifoDesc),
        "fifo-key",
        BML_DATASHARE_WATCH_CONTINUOUS,
        BML_DATASHARE_EXEC_GAME_THREAD,
        BML_DATASHARE_WATCH_FLAG_NONE,
        0,
        RecordWatchEvent,
        RecordWatchRelease,
        &fifoProbe,
    };
    BML_DataShareWatch fifoWatch = BML_DATASHARE_INVALID_WATCH;
    ASSERT_EQ(BML_OK, BML_DataShare_Watch(share, m_OwnerA, &fifoDesc, &fifoWatch, nullptr));

    WatchProbe coalescedProbe;
    BML_DataShareWatchDesc coalescedDesc{
        sizeof(coalescedDesc),
        "coalesced-key",
        BML_DATASHARE_WATCH_CONTINUOUS,
        BML_DATASHARE_EXEC_GAME_THREAD,
        BML_DATASHARE_WATCH_FLAG_COALESCE_LATEST,
        0,
        RecordWatchEvent,
        RecordWatchRelease,
        &coalescedProbe,
    };
    BML_DataShareWatch coalescedWatch = BML_DATASHARE_INVALID_WATCH;
    ASSERT_EQ(BML_OK,
              BML_DataShare_Watch(share, m_OwnerB, &coalescedDesc, &coalescedWatch, nullptr));

    for (uint32_t i = 1; i <= 5; ++i) {
        ASSERT_EQ(1, BML_DataShare_Set(share, "fifo-key", &i, sizeof(i)));
        ASSERT_EQ(1, BML_DataShare_Set(share, "coalesced-key", &i, sizeof(i)));
    }
    DataShareStore::PumpAll();

    ASSERT_EQ(5u, fifoProbe.Events.size());
    for (size_t i = 0; i < 5; ++i)
        EXPECT_EQ(static_cast<uint64_t>(i + 1), fifoProbe.Events[i].Version);

    ASSERT_EQ(1u, coalescedProbe.Events.size());
    EXPECT_EQ(5u, coalescedProbe.Events[0].Version);

    // Verify cancelling a non-coalesced watch with multiple queued events frees every QueuedRef.
    uint32_t v = 6;
    ASSERT_EQ(1, BML_DataShare_Set(share, "fifo-key", &v, sizeof(v)));
    v = 7;
    ASSERT_EQ(1, BML_DataShare_Set(share, "fifo-key", &v, sizeof(v)));
    EXPECT_EQ(BML_OK, BML_DataShare_CancelWatch(share, m_OwnerA, fifoWatch));
    EXPECT_EQ(BML_OK, BML_DataShare_CancelWatch(share, m_OwnerB, coalescedWatch));
    EXPECT_EQ(2u, m_Registry.PumpFinalReleases());
    EXPECT_EQ(BML_OK, m_Registry.TryRetireOwner(m_OwnerA));
    EXPECT_EQ(BML_OK, m_Registry.TryRetireOwner(m_OwnerB));

    BML_DataShare_Release(share);
}

TEST_F(DataShareTest, SystemBmlOwnerRejectedByWatch) {
    BML_DataShare *share = BML_GetDataShare("system-bml-rejected");
    ASSERT_NE(nullptr, share);

    BML_ModContextHandle systemOwner = 0;
    ASSERT_EQ(BML_OK,
              m_Registry.IssueOwner("BML", nullptr, nullptr, 1, OwnerKind::SystemBml, systemOwner));

    WatchProbe probe;
    BML_DataShareWatchDesc desc{
        sizeof(desc),
        "sys-key",
        BML_DATASHARE_WATCH_ONCE,
        BML_DATASHARE_EXEC_GAME_THREAD,
        BML_DATASHARE_WATCH_FLAG_NONE,
        0,
        RecordWatchEvent,
        RecordWatchRelease,
        &probe,
    };
    BML_DataShareWatch watch = 12345;
    EXPECT_EQ(BML_ERROR_ACCESS_DENIED,
              BML_DataShare_Watch(share, systemOwner, &desc, &watch, nullptr));
    EXPECT_EQ(BML_DATASHARE_INVALID_WATCH, watch);
    EXPECT_EQ(0, probe.Callbacks.load());
    EXPECT_EQ(0, probe.Releases.load());
    EXPECT_EQ(BML_OK, m_Registry.TryRetireOwner(systemOwner));

    BML_DataShare_Release(share);
}

} // namespace Test
} // namespace BML
