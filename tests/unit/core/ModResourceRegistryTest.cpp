#include "Api/HandleSequence.h"
#include "Loader/ModCallFrame.h"
#include "Loader/ModResourceRegistry.h"

#include <gtest/gtest.h>

#include <atomic>
#include <future>
#include <limits>
#include <memory>
#include <thread>
#include <vector>

TEST(ModCallFrameTest, NestedCallsAreReentrantAndDetectable) {
    BML::ModCallFrame frame;
    EXPECT_FALSE(frame.IsCallActiveOnCurrentThread());
    EXPECT_EQ(frame.ActiveCallCount(), 0u);
    {
        auto outer = frame.EnterCall();
        EXPECT_TRUE(outer.IsOutermost());
        EXPECT_TRUE(frame.IsCallActiveOnCurrentThread());
        EXPECT_EQ(frame.CallDepth(), 1u);
        EXPECT_EQ(frame.ActiveCallCount(), 1u);
        auto inner = frame.EnterCall();
        EXPECT_FALSE(inner.IsOutermost());
        EXPECT_TRUE(frame.IsCallActiveOnCurrentThread());
        EXPECT_EQ(frame.CallDepth(), 2u);
        EXPECT_EQ(frame.ActiveCallCount(), 1u);
    }
    EXPECT_FALSE(frame.IsCallActiveOnCurrentThread());
    EXPECT_EQ(frame.CallDepth(), 0u);
    EXPECT_EQ(frame.ActiveCallCount(), 0u);
}

TEST(ModCallFrameTest, InterleavedFrameInstancesPreserveOuterCallState) {
    BML::ModCallFrame first;
    BML::ModCallFrame second;

    auto firstCall = first.EnterCall();
    EXPECT_TRUE(first.IsCallActiveOnCurrentThread());
    {
        auto secondCall = second.EnterCall();
        EXPECT_TRUE(first.IsCallActiveOnCurrentThread());
        EXPECT_TRUE(second.IsCallActiveOnCurrentThread());
    }
    EXPECT_TRUE(first.IsCallActiveOnCurrentThread());
    EXPECT_FALSE(second.IsCallActiveOnCurrentThread());
}

TEST(ModCallFrameTest, BorrowSurvivesNestedReadsAndEndsWithOuterCall) {
    BML::ModCallFrame frame;
    std::weak_ptr<int> first;
    std::weak_ptr<int> second;
    {
        auto outer = frame.EnterCall();
        auto a = std::make_shared<int>(7);
        first = a;
        frame.HoldBorrow(a);
        frame.HoldBorrow(a);
        a.reset();
        {
            auto nested = frame.EnterCall();
            auto b = std::make_shared<int>(9);
            second = b;
            frame.HoldBorrow(b);
            b.reset();
        }
        EXPECT_EQ(frame.CallDepth(), 1u);
        EXPECT_EQ(*first.lock(), 7);
        EXPECT_EQ(*second.lock(), 9);
    }
    EXPECT_TRUE(first.expired());
    EXPECT_TRUE(second.expired());
    {
        auto next = frame.EnterCall();
        EXPECT_EQ(frame.CallDepth(), 1u);
    }
    EXPECT_EQ(frame.CallDepth(), 0u);
}

TEST(ModResourceRegistryTest, ExhaustedSequenceNeverReusesPublishedHandles) {
    std::atomic<uint64_t> next{std::numeric_limits<uint64_t>::max() - 1};
    EXPECT_EQ(BML::Api::NextHandle(next), UINT64_MAX - 1);
    EXPECT_EQ(BML::Api::NextHandle(next), UINT64_MAX);
    EXPECT_EQ(BML::Api::NextHandle(next), 0u);
    EXPECT_EQ(BML::Api::NextHandle(next), 0u);
}

TEST(ModResourceRegistryTest, ActivationHandlesAreFreshAndNeverAliasAfterRetire) {
    BML::ModResourceRegistry registry;
    int fakeModStorage = 0;
    auto *fakeMod = reinterpret_cast<ModRecord *>(&fakeModStorage);

    BML_ModContextHandle h1 = 0;
    ASSERT_EQ(registry.IssueOwner("mod.alpha", fakeMod, nullptr, 2, BML::OwnerKind::Native, h1),
              BML_OK);
    EXPECT_NE(h1, 0u);
    EXPECT_EQ(registry.FindActiveMod(h1), fakeMod);

    BML_ModContextHandle sysHandle = 0;
    ASSERT_EQ(registry.IssueOwner("BML", nullptr, nullptr, 1, BML::OwnerKind::SystemBml, sysHandle),
              BML_OK);
    EXPECT_NE(sysHandle, 0u);
    EXPECT_NE(sysHandle, h1);
    EXPECT_EQ(registry.FindActiveMod(sysHandle), nullptr);

    BML::ModResourceRegistry::OwnerLease sysLease;
    ASSERT_EQ(registry.TryAcquireOwnerLease(sysHandle, false, sysLease), BML_OK);
    EXPECT_EQ(sysLease.OwnerId(), "BML");
    EXPECT_EQ(sysLease.Kind(), BML::OwnerKind::SystemBml);
    EXPECT_EQ(registry.TryRetireOwner(sysHandle), BML_ERROR_BUSY);
    sysLease.Release();
    EXPECT_EQ(registry.TryRetireOwner(sysHandle), BML_OK);
    EXPECT_EQ(registry.TryAcquireOwnerLease(sysHandle, true, sysLease), BML_ERROR_INVALID_HANDLE);

    ASSERT_EQ(registry.TryRetireOwner(h1), BML_OK);
    EXPECT_EQ(registry.FindActiveMod(h1), nullptr);

    BML_ModContextHandle h2 = 0;
    ASSERT_EQ(registry.IssueOwner("mod.alpha", fakeMod, nullptr, 3, BML::OwnerKind::Native, h2),
              BML_OK);
    EXPECT_NE(h2, h1);
    EXPECT_EQ(registry.FindActiveMod(h1), nullptr);
    EXPECT_EQ(registry.FindActiveMod(h2), fakeMod);
}

TEST(ModResourceRegistryTest, SuccessiveRegistriesIssueDistinctOwnerHandles) {
    BML_ModContextHandle oldOwner = 0;
    {
        BML::ModResourceRegistry previous;
        ASSERT_EQ(previous.IssueOwner("BML", nullptr, nullptr, 1,
                                     BML::OwnerKind::SystemBml, oldOwner), BML_OK);
    }

    BML::ModResourceRegistry current;
    BML_ModContextHandle newOwner = 0;
    ASSERT_EQ(current.IssueOwner("BML", nullptr, nullptr, 1,
                                BML::OwnerKind::SystemBml, newOwner), BML_OK);
    EXPECT_NE(oldOwner, newOwner);
    BML::ModResourceRegistry::OwnerLease lease;
    EXPECT_EQ(current.TryAcquireOwnerLease(oldOwner, false, lease), BML_ERROR_INVALID_HANDLE);
    EXPECT_EQ(current.TryAcquireOwnerLease(newOwner, false, lease), BML_OK);
}

TEST(ModResourceRegistryTest, CancelledStagingRegistrationReleasesBeforePublication) {
    BML::ModResourceRegistry registry;
    int fakeModStorage = 0;
    auto *fakeMod = reinterpret_cast<ModRecord *>(&fakeModStorage);
    BML_ModContextHandle owner = 0;
    ASSERT_EQ(registry.IssueOwner("mod.staging", fakeMod, nullptr, 1, BML::OwnerKind::Script,
                                  owner, BML::OwnerAdmission::Staging), BML_OK);

    BML::ModResourceRegistry::RegistrationToken token = 0;
    int releases = 0;
    ASSERT_EQ(registry.Register(owner, [&] {
        ++releases;
        EXPECT_FALSE(registry.IsOwnerPublished(owner));
        EXPECT_TRUE(registry.HasActiveLeases(owner));
    }, token), BML_OK);

    EXPECT_EQ(registry.LogicalCancel(token, owner), BML_OK);
    EXPECT_EQ(registry.PumpFinalReleases(), 1u);
    EXPECT_EQ(releases, 1);
    EXPECT_EQ(registry.PumpFinalReleases(), 0u);
    EXPECT_EQ(registry.TryRetireOwner(owner), BML_OK);
}

TEST(ModResourceRegistryTest, ConcurrentCancelClosesAdmissionImmediatelyAndDefersFinalRelease) {
    BML::ModResourceRegistry registry;
    int fakeModStorage = 0;
    auto *fakeMod = reinterpret_cast<ModRecord *>(&fakeModStorage);

    BML_ModContextHandle owner = 0;
    ASSERT_EQ(registry.IssueOwner("mod.concurrent", fakeMod, nullptr, 2, BML::OwnerKind::Native, owner),
              BML_OK);

    int releaseCount = 0;
    bool leaseActiveDuringRelease = false;
    BML::ModResourceRegistry::RegistrationToken token = 0;
    ASSERT_EQ(registry.Register(
                  owner,
                  [&] {
                      ++releaseCount;
                      leaseActiveDuringRelease = registry.HasActiveLeases(owner);
                  },
                  token),
              BML_OK);

    BML::ModResourceRegistry::DispatchLease dispatch;
    ASSERT_TRUE(registry.TryEnterDispatch(token, dispatch));

    // Concurrent LogicalCancel closes admission immediately without waiting for active dispatch.
    std::promise<int> cancelPromise;
    std::thread cancelThread([&] {
        cancelPromise.set_value(registry.LogicalCancel(token, owner));
    });
    EXPECT_EQ(cancelPromise.get_future().get(), BML_OK);
    cancelThread.join();

    EXPECT_EQ(registry.LogicalCancel(token, owner), BML_ERROR_INVALID_HANDLE);
    BML::ModResourceRegistry::DispatchLease late;
    EXPECT_FALSE(registry.TryEnterDispatch(token, late));
    EXPECT_EQ(releaseCount, 0);
    EXPECT_EQ(registry.TryRetireOwner(owner), BML_ERROR_BUSY);

    dispatch.Release();
    EXPECT_EQ(releaseCount, 0); // Release still deferred until safe-point pump.
    EXPECT_EQ(registry.PendingReleaseCount(), 1u);

    EXPECT_EQ(registry.PumpFinalReleases(), 1u);
    EXPECT_EQ(releaseCount, 1);
    EXPECT_TRUE(leaseActiveDuringRelease);
    EXPECT_EQ(registry.TryRetireOwner(owner), BML_OK);
}

TEST(ModResourceRegistryTest, SelfCancelAndNestedDispatchKeepOuterStateUntilOutermostExits) {
    BML::ModResourceRegistry registry;
    int fakeModStorage = 0;
    auto *fakeMod = reinterpret_cast<ModRecord *>(&fakeModStorage);

    BML_ModContextHandle owner = 0;
    BML_ModContextHandle other = 0;
    ASSERT_EQ(registry.IssueOwner("mod.nested", fakeMod, nullptr, 2, BML::OwnerKind::Native, owner),
              BML_OK);
    ASSERT_EQ(registry.IssueOwner("mod.other", fakeMod, nullptr, 3, BML::OwnerKind::Native, other),
              BML_OK);

    int outerReleases = 0;
    int nestedReleases = 0;
    BML::ModResourceRegistry::RegistrationToken outerToken = 0;
    BML::ModResourceRegistry::RegistrationToken nestedToken = 0;
    ASSERT_EQ(registry.Register(
                  owner,
                  [&] {
                      ++outerReleases;
                      // Re-entrant registration cancellation inside finalRelease works outside lock.
                      if (nestedToken)
                          EXPECT_EQ(registry.LogicalCancel(nestedToken, owner), BML_OK);
                  },
                  outerToken),
              BML_OK);
    ASSERT_EQ(registry.Register(owner, [&] { ++nestedReleases; }, nestedToken), BML_OK);

    // Cross-owner cancel is rejected.
    EXPECT_EQ(registry.LogicalCancel(outerToken, other), BML_ERROR_ACCESS_DENIED);

    BML::ModResourceRegistry::DispatchLease d1;
    BML::ModResourceRegistry::DispatchLease d2;
    ASSERT_TRUE(registry.TryEnterDispatch(outerToken, d1));
    ASSERT_TRUE(registry.TryEnterDispatch(outerToken, d2));
    EXPECT_EQ(registry.LogicalCancel(outerToken, owner), BML_OK);

    d2.Release();
    EXPECT_EQ(registry.PumpFinalReleases(), 0u);
    EXPECT_EQ(outerReleases, 0);

    d1.Release();
    EXPECT_EQ(registry.PumpFinalReleases(), 2u);
    EXPECT_EQ(outerReleases, 1);
    EXPECT_EQ(nestedReleases, 1);
}

TEST(ModResourceRegistryTest, FrozenOwnerRejectsNewDispatchButAllowsFinalReleasePump) {
    BML::ModResourceRegistry registry;
    int fakeModStorage = 0;
    auto *fakeMod = reinterpret_cast<ModRecord *>(&fakeModStorage);

    BML_ModContextHandle owner = 0;
    ASSERT_EQ(registry.IssueOwner("mod.frozen", fakeMod, nullptr, 1, BML::OwnerKind::Native, owner),
              BML_OK);

    int releaseCount = 0;
    bool leaseActiveDuringRelease = false;
    BML::ModResourceRegistry::RegistrationToken token = 0;
    ASSERT_EQ(registry.Register(
                  owner,
                  [&] {
                      ++releaseCount;
                      leaseActiveDuringRelease = registry.HasActiveLeases(owner);
                  },
                  token),
              BML_OK);

    BML::ModResourceRegistry::DispatchLease active;
    ASSERT_TRUE(registry.TryEnterDispatch(token, active));

    registry.FreezeOwner(owner);

    BML::ModResourceRegistry::DispatchLease rejected;
    EXPECT_FALSE(registry.TryEnterDispatch(token, rejected));

    EXPECT_EQ(registry.RetireOwnerRegistrations(owner), BML_ERROR_BUSY);
    active.Release();
    EXPECT_EQ(registry.PendingReleaseCount(), 1u);
    EXPECT_EQ(registry.TryRetireOwner(owner), BML_ERROR_BUSY);

    EXPECT_EQ(registry.PumpFinalReleases(), 1u);
    EXPECT_EQ(releaseCount, 1);
    EXPECT_TRUE(leaseActiveDuringRelease);
    EXPECT_EQ(registry.TryRetireOwner(owner), BML_OK);
}
