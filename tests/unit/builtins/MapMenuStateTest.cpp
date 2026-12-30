#include <memory>
#include <stdexcept>
#include <string>

#include <gtest/gtest.h>

#include "CustomMaps/CustomMapLoad.h"
#include "CustomMaps/LevelWrites.h"
#include "CustomMaps/MapMenuState.h"
#include "UI/MenuOperations.h"

namespace {

struct MenuProbe {
    bool open = false;
    bool accept = false;
    int calls = 0;

    bool IsOpen() const { return open; }
    bool Open(const char *route) {
        EXPECT_STREQ("Custom Maps", route);
        ++calls;
        return accept;
    }
    bool Close() {
        ++calls;
        return accept;
    }
};

TEST(MenuOperationTest, LoadingTakesPrecedenceAndUnavailableMapDoesNotQueueRoute) {
    MenuProbe menu;
    EXPECT_EQ(BML_ERROR_BUSY, BML::UI::MenuOperations::OpenMap(menu, true, false));
    EXPECT_EQ(BML_ERROR_BUSY, BML::UI::MenuOperations::Close(menu, true));
    EXPECT_EQ(BML_ERROR_UNAVAILABLE, BML::UI::MenuOperations::OpenMap(menu, false, false));
    EXPECT_EQ(0, menu.calls);
}

TEST(MenuOperationTest, ReportsRejectedAndDeferredRequestsAndIdempotentClose) {
    MenuProbe menu;
    EXPECT_EQ(BML_OK, BML::UI::MenuOperations::Close(menu));
    EXPECT_EQ(0, menu.calls);
    EXPECT_EQ(BML_ERROR_FAIL, BML::UI::MenuOperations::OpenMap(menu, false, true));
    menu.accept = true;
    EXPECT_EQ(BML_OK, BML::UI::MenuOperations::OpenMap(menu, false, true));
    menu.open = true;
    menu.accept = false;
    EXPECT_EQ(BML_ERROR_FAIL, BML::UI::MenuOperations::Close(menu));
    menu.accept = true;
    EXPECT_EQ(BML_OK, BML::UI::MenuOperations::Close(menu));
    EXPECT_EQ(4, menu.calls);
}

TEST(MapMenuStateTest, FailedSelectionKeepsDirectoryAndMenuOpen) {
    bool called = false;
    std::wstring receivedPath;
    MapMenuState state([&](const std::wstring &path) {
        called = true;
        receivedPath = path;
        return false;
    });
    MapEntry directory(nullptr, MAP_ENTRY_DIR);
    state.SetCurrentMaps(&directory);

    const bool accepted = state.BeginLoad(L"missing.nmo");

    EXPECT_TRUE(called);
    EXPECT_EQ(receivedPath, L"missing.nmo");
    EXPECT_FALSE(accepted);
    EXPECT_EQ(state.GetCurrentMaps(), &directory);
    EXPECT_FALSE(state.TakeMapLoaded());
}

TEST(MapMenuStateTest, AcceptedSelectionWaitsForLoadCompletion) {
    MapMenuState state([](const std::wstring &) { return true; });
    MapEntry directory(nullptr, MAP_ENTRY_DIR);
    state.SetCurrentMaps(&directory);

    const bool accepted = state.BeginLoad(L"example.nmo");

    EXPECT_TRUE(accepted);
    EXPECT_TRUE(state.IsLoading());
    EXPECT_EQ(state.GetCurrentMaps(), &directory);
    EXPECT_FALSE(state.TakeMapLoaded());
    EXPECT_FALSE(state.TakeCloseRequest());
}

TEST(MapMenuStateTest, SuccessfulCompletionResetsDirectoryAndRequestsClose) {
    MapMenuState state([](const std::wstring &) { return true; });
    MapEntry *root = state.GetCurrentMaps();
    MapEntry directory(nullptr, MAP_ENTRY_DIR);
    state.SetCurrentMaps(&directory);

    ASSERT_TRUE(state.BeginLoad(L"example.nmo"));
    EXPECT_TRUE(state.CompleteLoad(true));

    EXPECT_FALSE(state.IsLoading());
    EXPECT_EQ(state.GetCurrentMaps(), root);
    EXPECT_TRUE(state.TakeCloseRequest());
    EXPECT_FALSE(state.TakeCloseRequest());
    EXPECT_TRUE(state.TakeMapLoaded());
    EXPECT_FALSE(state.TakeMapLoaded());
}

TEST(MapMenuStateTest, FailedCompletionKeepsDirectoryAndMenuOpen) {
    MapMenuState state([](const std::wstring &) { return true; });
    MapEntry directory(nullptr, MAP_ENTRY_DIR);
    state.SetCurrentMaps(&directory);

    ASSERT_TRUE(state.BeginLoad(L"example.nmo"));
    EXPECT_TRUE(state.CompleteLoad(false));

    EXPECT_FALSE(state.IsLoading());
    EXPECT_EQ(state.GetCurrentMaps(), &directory);
    EXPECT_FALSE(state.TakeCloseRequest());
    EXPECT_FALSE(state.TakeMapLoaded());
}

TEST(MapMenuStateTest, PendingSelectionCannotStartAnotherLoad) {
    int calls = 0;
    MapMenuState state([&](const std::wstring &) {
        ++calls;
        return true;
    });

    ASSERT_TRUE(state.BeginLoad(L"first.nmo"));
    EXPECT_FALSE(state.BeginLoad(L"second.nmo"));
    EXPECT_EQ(calls, 1);
}

TEST(MapMenuStateTest, ResetAllowsReuseAfterAnInterruptedLoad) {
    int calls = 0;
    MapMenuState state([&](const std::wstring &) {
        ++calls;
        return true;
    });

    ASSERT_TRUE(state.BeginLoad(L"first.nmo"));
    state.ResetLoad();

    EXPECT_FALSE(state.IsLoading());
    EXPECT_TRUE(state.BeginLoad(L"second.nmo"));
    EXPECT_EQ(calls, 2);
}

TEST(MapMenuStateTest, SynchronousCompletionIsNotOverwrittenByRequestReturn) {
    MapMenuState *active = nullptr;
    MapMenuState state([&](const std::wstring &) {
        return active->CompleteLoad(true);
    });
    active = &state;

    EXPECT_TRUE(state.BeginLoad(L"example.nmo"));
    EXPECT_FALSE(state.IsLoading());
    EXPECT_TRUE(state.TakeCloseRequest());
    EXPECT_TRUE(state.TakeMapLoaded());
}

TEST(CustomMapLoadTest, OnlyMatchingNodeAndStagedFileCanClaimOnce) {
    using Progress = CustomMapLoad::ObjectLoadProgress;
    Progress load("stage.nmo", "Maps/original.nmo");
    load.Complete(true);
    EXPECT_FALSE(load.Claim(false, "stage.nmo"));
    EXPECT_FALSE(load.Claim(true, "Maps/original.nmo"));
    EXPECT_EQ(Progress::State::Waiting, load.GetState());
    ASSERT_TRUE(load.Claim(true, "stage.nmo"));
    EXPECT_FALSE(load.Claim(true, "stage.nmo"));
    load.Complete(true);
    load.Complete(false);
    EXPECT_EQ(Progress::State::Loaded, load.GetState());
    EXPECT_FALSE(load.Claim(true, "stage.nmo"));
}

TEST(CustomMapLoadTest, LateCompletionCannotSettleRetryOfSamePath) {
    using Progress = CustomMapLoad::ObjectLoadProgress;
    auto current = std::make_shared<Progress>("stage.nmo", "Maps/original.nmo");
    auto late = current;
    ASSERT_TRUE(late->Claim(true, "stage.nmo"));
    current = std::make_shared<Progress>("stage.nmo", "Maps/original.nmo");
    ASSERT_TRUE(current->Claim(true, "stage.nmo"));
    late->Complete(true);
    EXPECT_EQ(Progress::State::Claimed, current->GetState());
    current->Complete(false);
    current->Complete(true);
    EXPECT_EQ(Progress::State::Failed, current->GetState());
}

TEST(CustomMapLoadPathTest, DistinguishesFullSourcePathAndAttempt) {
    const std::wstring extension = L".nmo";
    const std::wstring first = CustomMapLoad::MakeTempFileName(
        L"C:\\Maps\\First\\same.nmo", extension, 1);
    const std::wstring second = CustomMapLoad::MakeTempFileName(
        L"C:\\Maps\\Second\\same.nmo", extension, 1);
    const std::wstring repeated = CustomMapLoad::MakeTempFileName(
        L"C:\\Maps\\First\\same.nmo", extension, 2);

    EXPECT_NE(first, second);
    EXPECT_NE(first, repeated);
    EXPECT_EQ(first.substr(first.size() - extension.size()), extension);
    EXPECT_EQ(first.size(), 16u + 1u + 16u + extension.size());
}

} // namespace

TEST(LevelWritesTest, OnlyCompensatesCompletedWritesInReverseIncludingDispatchFailure) {
    using Writes = CustomMap::LevelWrites;
    using Result = BML::Result<void>;
    for (int rejected = 0; rejected <= Writes::Count; ++rejected) {
        Writes writes;
        int count = 0;
        auto result = writes.Stage([&](Writes::Field field) {
            EXPECT_EQ(field, count);
            if (field == rejected)
                return Result::Failure(BML_ERROR_FAIL);
            ++count;
            return Result::Success();
        });
        EXPECT_EQ(!!result, rejected == Writes::Count);
        EXPECT_EQ(count, rejected);
        auto restored = writes.Rollback([&](Writes::Field field) {
            EXPECT_EQ(field, --count);
            return field == Writes::Row ? Result::Failure(BML_ERROR_OBJECT_INVALID) : Result::Success();
        });
        EXPECT_EQ(restored.Code(), rejected > Writes::Row ? BML_ERROR_OBJECT_INVALID : BML_OK);
        EXPECT_EQ(count, 0);
    }
}

TEST(LevelWritesTest, RestoreExceptionStillCompensatesEarlierWrites) {
    using Writes = CustomMap::LevelWrites;
    using Result = BML::Result<void>;
    Writes writes;
    ASSERT_TRUE(writes.Stage([](Writes::Field) { return Result::Success(); }));
    int count = Writes::Count;
    EXPECT_FALSE(writes.Rollback([&](Writes::Field field) {
        EXPECT_EQ(field, --count);
        if (field == Writes::Custom)
            throw std::runtime_error("route invalidated");
        return Result::Success();
    }));
    EXPECT_EQ(count, 0);
}
