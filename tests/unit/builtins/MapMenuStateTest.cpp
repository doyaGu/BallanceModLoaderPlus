#include <string>

#include <gtest/gtest.h>

#include "CustomMaps/CustomMapLoad.h"
#include "CustomMaps/MapMenuState.h"

namespace {

TEST(MapMenuStateTest, FailedSelectionKeepsDirectoryAndMenuOpen) {
    bool called = false;
    std::string receivedPath;
    MapMenuState state([&](const std::string &path) {
        called = true;
        receivedPath = path;
        return false;
    });
    MapEntry directory(nullptr, MAP_ENTRY_DIR);
    state.SetCurrentMaps(&directory);

    const bool accepted = state.BeginLoad("missing.nmo");

    EXPECT_TRUE(called);
    EXPECT_EQ(receivedPath, "missing.nmo");
    EXPECT_FALSE(accepted);
    EXPECT_EQ(state.GetCurrentMaps(), &directory);
    EXPECT_FALSE(state.TakeMapLoaded());
}

TEST(MapMenuStateTest, AcceptedSelectionWaitsForLoadCompletion) {
    MapMenuState state([](const std::string &) { return true; });
    MapEntry directory(nullptr, MAP_ENTRY_DIR);
    state.SetCurrentMaps(&directory);

    const bool accepted = state.BeginLoad("example.nmo");

    EXPECT_TRUE(accepted);
    EXPECT_TRUE(state.IsLoading());
    EXPECT_EQ(state.GetCurrentMaps(), &directory);
    EXPECT_FALSE(state.TakeMapLoaded());
    EXPECT_FALSE(state.TakeCloseRequest());
}

TEST(MapMenuStateTest, SuccessfulCompletionResetsDirectoryAndRequestsClose) {
    MapMenuState state([](const std::string &) { return true; });
    MapEntry *root = state.GetCurrentMaps();
    MapEntry directory(nullptr, MAP_ENTRY_DIR);
    state.SetCurrentMaps(&directory);

    ASSERT_TRUE(state.BeginLoad("example.nmo"));
    EXPECT_TRUE(state.CompleteLoad(true));

    EXPECT_FALSE(state.IsLoading());
    EXPECT_EQ(state.GetCurrentMaps(), root);
    EXPECT_TRUE(state.TakeCloseRequest());
    EXPECT_FALSE(state.TakeCloseRequest());
    EXPECT_TRUE(state.TakeMapLoaded());
    EXPECT_FALSE(state.TakeMapLoaded());
}

TEST(MapMenuStateTest, FailedCompletionKeepsDirectoryAndMenuOpen) {
    MapMenuState state([](const std::string &) { return true; });
    MapEntry directory(nullptr, MAP_ENTRY_DIR);
    state.SetCurrentMaps(&directory);

    ASSERT_TRUE(state.BeginLoad("example.nmo"));
    EXPECT_TRUE(state.CompleteLoad(false));

    EXPECT_FALSE(state.IsLoading());
    EXPECT_EQ(state.GetCurrentMaps(), &directory);
    EXPECT_FALSE(state.TakeCloseRequest());
    EXPECT_FALSE(state.TakeMapLoaded());
}

TEST(MapMenuStateTest, PendingSelectionCannotStartAnotherLoad) {
    int calls = 0;
    MapMenuState state([&](const std::string &) {
        ++calls;
        return true;
    });

    ASSERT_TRUE(state.BeginLoad("first.nmo"));
    EXPECT_FALSE(state.BeginLoad("second.nmo"));
    EXPECT_EQ(calls, 1);
}

TEST(MapMenuStateTest, ResetAllowsReuseAfterAnInterruptedLoad) {
    int calls = 0;
    MapMenuState state([&](const std::string &) {
        ++calls;
        return true;
    });

    ASSERT_TRUE(state.BeginLoad("first.nmo"));
    state.ResetLoad();

    EXPECT_FALSE(state.IsLoading());
    EXPECT_TRUE(state.BeginLoad("second.nmo"));
    EXPECT_EQ(calls, 2);
}

TEST(MapMenuStateTest, SynchronousCompletionIsNotOverwrittenByRequestReturn) {
    MapMenuState *active = nullptr;
    MapMenuState state([&](const std::string &) {
        return active->CompleteLoad(true);
    });
    active = &state;

    EXPECT_TRUE(state.BeginLoad("example.nmo"));
    EXPECT_FALSE(state.IsLoading());
    EXPECT_TRUE(state.TakeCloseRequest());
    EXPECT_TRUE(state.TakeMapLoaded());
}

TEST(CustomMapLoadPathTest, DistinguishesFullSourcePathAndAttempt) {
    const std::string extension = ".nmo";
    const std::string first = CustomMapLoad::MakeTempFileNameUtf8(
        "C:\\Maps\\First\\same.nmo", extension, 1);
    const std::string second = CustomMapLoad::MakeTempFileNameUtf8(
        "C:\\Maps\\Second\\same.nmo", extension, 1);
    const std::string repeated = CustomMapLoad::MakeTempFileNameUtf8(
        "C:\\Maps\\First\\same.nmo", extension, 2);

    EXPECT_NE(first, second);
    EXPECT_NE(first, repeated);
    EXPECT_EQ(first.substr(first.size() - extension.size()), extension);
    EXPECT_EQ(first.size(), 16u + 1u + 16u + extension.size());
}

} // namespace
