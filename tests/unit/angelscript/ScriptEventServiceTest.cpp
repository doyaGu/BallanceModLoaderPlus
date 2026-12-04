#include <gtest/gtest.h>

#include <memory>
#include <utility>
#include <vector>

#include "AngelScript/ScriptEventService.h"
#include "AngelScript/ScriptModContextView.h"
#include "BML/Defines.h"

namespace BML {
namespace Test {

namespace {

struct DestructionTracker {
    explicit DestructionTracker(std::function<void()> onDestroy = {})
        : OnDestroy(std::move(onDestroy)) {}
    ~DestructionTracker() {
        ++DestroyedCount;
        if (OnDestroy)
            OnDestroy();
    }

    std::function<void()> OnDestroy;
    inline static int DestroyedCount = 0;
};

} // namespace

TEST(ScriptEventServiceTest, SpecificAndWildcardGameEventsRouteInOrderWithoutDoubleDelivery) {
    ScriptModContextView contextView;
    ScriptEventService service;
    ASSERT_TRUE(service.Bind(nullptr, nullptr, nullptr, &contextView));

    std::vector<std::string> log;
    ScriptEventHandle *specificHandle = nullptr;
    ScriptEventHandle *wildcardHandle = nullptr;
    ScriptEventHandle *otherHandle = nullptr;

    ASSERT_EQ(BML_OK, service.AddTestGameEventListener(
                          ScriptGameEventStartLevel, false,
                          [&]() { log.push_back("specific"); }, specificHandle));
    ASSERT_EQ(BML_OK, service.AddTestGameEventListener(
                          ScriptGameEventCount, true,
                          [&]() { log.push_back("wildcard"); }, wildcardHandle));
    ASSERT_EQ(BML_OK, service.AddTestGameEventListener(
                          ScriptGameEventExitGame, false,
                          [&]() { log.push_back("exit"); }, otherHandle));

    EXPECT_EQ(3u, service.GetListenerCount());
    EXPECT_TRUE(specificHandle->IsValid());
    EXPECT_TRUE(wildcardHandle->IsValid());
    EXPECT_TRUE(otherHandle->IsValid());

    EXPECT_TRUE(service.DispatchGameEvent(ScriptGameEventStartLevel));
    ASSERT_EQ(2u, log.size());
    EXPECT_EQ("specific", log[0]);
    EXPECT_EQ("wildcard", log[1]);

    log.clear();
    EXPECT_TRUE(service.DispatchGameEvent(ScriptGameEventExitGame));
    ASSERT_EQ(2u, log.size());
    EXPECT_EQ("wildcard", log[0]);
    EXPECT_EQ("exit", log[1]);

    specificHandle->Release();
    wildcardHandle->Release();
    otherHandle->Release();
}

TEST(ScriptEventServiceTest, SnapshotSkipsNewlyAddedAndCanceledListenersAndDefersNestedSelfCancel) {
    ScriptModContextView contextView;
    ScriptEventService service;
    ASSERT_TRUE(service.Bind(nullptr, nullptr, nullptr, &contextView));

    std::vector<std::string> log;
    ScriptEventHandle *firstHandle = nullptr;
    ScriptEventHandle *secondHandle = nullptr;
    ScriptEventHandle *addedHandle = nullptr;
    bool nestedDispatched = false;

    ASSERT_EQ(BML_OK, service.AddTestGameEventListener(
                          ScriptGameEventStartLevel, false,
                          [&]() {
                              log.push_back("first");
                              if (!nestedDispatched) {
                                  nestedDispatched = true;
                                  EXPECT_EQ(BML_OK, firstHandle->Cancel());
                                  EXPECT_EQ(BML_OK, secondHandle->Cancel());
                                  EXPECT_EQ(BML_OK, service.AddTestGameEventListener(
                                                        ScriptGameEventStartLevel, false,
                                                        [&]() { log.push_back("added"); },
                                                        addedHandle));
                                  EXPECT_TRUE(service.DispatchGameEvent(ScriptGameEventStartLevel));
                              }
                          },
                          firstHandle));
    ASSERT_EQ(BML_OK, service.AddTestGameEventListener(
                          ScriptGameEventStartLevel, false,
                          [&]() { log.push_back("second"); }, secondHandle));

    EXPECT_TRUE(service.DispatchGameEvent(ScriptGameEventStartLevel));
    ASSERT_EQ(2u, log.size());
    EXPECT_EQ("first", log[0]);
    EXPECT_EQ("added", log[1]);
    EXPECT_FALSE(firstHandle->IsValid());
    EXPECT_FALSE(secondHandle->IsValid());
    EXPECT_TRUE(addedHandle != nullptr && addedHandle->IsValid());
    EXPECT_EQ(1u, service.GetListenerCount());

    // Subsequent dispatch sees only the dynamically added listener, and retired handles reject re-cancel.
    log.clear();
    EXPECT_TRUE(service.DispatchGameEvent(ScriptGameEventStartLevel));
    ASSERT_EQ(1u, log.size());
    EXPECT_EQ("added", log[0]);
    EXPECT_EQ(BML_ERROR_INVALID_HANDLE, firstHandle->Cancel());

    firstHandle->Release();
    secondHandle->Release();
    addedHandle->Release();
}

TEST(ScriptEventServiceTest, ReleaseSafelyDestroysListenerWhoseDestructorCancelsSibling) {
    ScriptModContextView contextView;
    ScriptEventService service;
    ASSERT_TRUE(service.Bind(nullptr, nullptr, nullptr, &contextView));

    DestructionTracker::DestroyedCount = 0;
    ScriptEventHandle *handleA = nullptr;
    ScriptEventHandle *handleB = nullptr;

    auto trackerB = std::make_shared<DestructionTracker>();
    ASSERT_EQ(BML_OK, service.AddTestGameEventListener(
                          ScriptGameEventStartLevel, false,
                          [&]() {}, handleA));
    ASSERT_EQ(BML_OK, service.AddTestGameEventListener(
                          ScriptGameEventStartLevel, false,
                          [trackerB]() {}, handleB));

    // Rebind A so its capture owns a tracker that cancels B on destruction during Release().
    handleA->Cancel();
    handleA->Release();
    handleA = nullptr;

    auto trackerA = std::make_shared<DestructionTracker>([&]() {
        if (handleB) {
            (void)handleB->Cancel();
            EXPECT_FALSE(handleB->IsValid());
        }
    });
    ASSERT_EQ(BML_OK, service.AddTestGameEventListener(
                          ScriptGameEventStartLevel, false,
                          [trackerA]() {}, handleA));

    trackerA.reset();
    trackerB.reset();
    EXPECT_EQ(0, DestructionTracker::DestroyedCount);
    EXPECT_EQ(2u, service.GetListenerCount());

    EXPECT_TRUE(service.Release());
    EXPECT_EQ(2, DestructionTracker::DestroyedCount);
    EXPECT_EQ(0u, service.GetListenerCount());
    EXPECT_FALSE(handleA->IsValid());
    EXPECT_FALSE(handleB->IsValid());

    handleA->Release();
    handleB->Release();
}

TEST(ScriptEventServiceTest, FreezeAndReleaseRejectNewSubscriptions) {
    ScriptModContextView contextView;
    ScriptEventService service;
    ASSERT_TRUE(service.Bind(nullptr, nullptr, nullptr, &contextView));

    int calls = 0;
    ScriptEventHandle *handle = nullptr;
    ASSERT_EQ(BML_OK, service.AddTestGameEventListener(
                          ScriptGameEventStartLevel, false,
                          [&]() { ++calls; }, handle));
    EXPECT_TRUE(service.DispatchGameEvent(ScriptGameEventStartLevel));
    EXPECT_EQ(1, calls);

    service.Freeze();
    EXPECT_FALSE(handle->IsValid());
    EXPECT_EQ(0u, service.GetListenerCount());

    ScriptEventHandle *rejected = nullptr;
    EXPECT_EQ(BML_ERROR_FROZEN, service.AddTestGameEventListener(
                                    ScriptGameEventStartLevel, false,
                                    [&]() { ++calls; }, rejected));
    EXPECT_EQ(nullptr, rejected);
    EXPECT_TRUE(service.DispatchGameEvent(ScriptGameEventStartLevel));
    EXPECT_EQ(1, calls);

    EXPECT_TRUE(service.Release());
    EXPECT_EQ(BML_ERROR_INVALID_HANDLE, service.AddTestGameEventListener(
                                            ScriptGameEventStartLevel, false,
                                            [&]() { ++calls; }, rejected));
    EXPECT_EQ(nullptr, rejected);

    handle->Release();
}

TEST(ScriptEventServiceTest, GUIListenersDispatchCancelAndRelease) {
    ScriptModContextView contextView;
    ScriptEventService service;
    ASSERT_TRUE(service.Bind(nullptr, nullptr, nullptr, &contextView));

    std::vector<std::string> log;
    ScriptEventHandle *firstHandle = nullptr;
    ScriptEventHandle *secondHandle = nullptr;

    ASSERT_EQ(BML_OK,
              service.AddTestGUIListener([&]() { log.push_back("first"); }, firstHandle));
    ASSERT_EQ(BML_OK,
              service.AddTestGUIListener([&]() { log.push_back("second"); }, secondHandle));
    EXPECT_EQ(2u, service.GetListenerCount());

    BML_GUIEvent event{};
    event.StructSize = sizeof(event);
    event.Frame = {42u};
    event.FrameSequence = 7u;

    EXPECT_TRUE(service.DispatchGUI(event));
    ASSERT_EQ(2u, log.size());
    EXPECT_EQ("first", log[0]);
    EXPECT_EQ("second", log[1]);

    EXPECT_EQ(BML_OK, firstHandle->Cancel());
    EXPECT_FALSE(firstHandle->IsValid());
    EXPECT_TRUE(secondHandle->IsValid());

    log.clear();
    EXPECT_TRUE(service.DispatchGUI(event));
    ASSERT_EQ(1u, log.size());
    EXPECT_EQ("second", log[0]);

    EXPECT_TRUE(service.Release());
    EXPECT_EQ(0u, service.GetListenerCount());
    EXPECT_FALSE(secondHandle->IsValid());

    firstHandle->Release();
    secondHandle->Release();
}

} // namespace Test
} // namespace BML
