#include <gtest/gtest.h>
#include <Windows.h>
#include <BML/BML.h>

namespace {
template <typename Char, typename List, typename Free>
void CheckListing(List list, Free release, const Char *directory, const Char *file,
                  const Char *match, const Char *missing) {
    size_t count = 42;
    ::SetLastError(ERROR_ACCESS_DENIED);
    auto **items = list(directory, missing, &count);
    const DWORD emptyError = ::GetLastError();
    EXPECT_EQ(nullptr, items);
    EXPECT_EQ(0u, count);
    EXPECT_EQ(ERROR_SUCCESS, emptyError);

    count = 42;
    items = list(file, nullptr, &count);
    const DWORD error = ::GetLastError();
    EXPECT_EQ(nullptr, items);
    EXPECT_EQ(0u, count);
    EXPECT_EQ(ERROR_DIRECTORY, error);

    count = 42;
    items = list(nullptr, nullptr, &count);
    const DWORD nullError = ::GetLastError();
    EXPECT_EQ(nullptr, items);
    EXPECT_EQ(0u, count);
    EXPECT_EQ(ERROR_INVALID_PARAMETER, nullError);

    items = list(directory, match, &count);
    const DWORD success = ::GetLastError();
    ASSERT_NE(nullptr, items);
    EXPECT_EQ(ERROR_SUCCESS, success);
    EXPECT_EQ(1u, count);
    if (count)
        EXPECT_STREQ(match, items[0]);
    release(items, count);
}
} // namespace

TEST(DirectoryListingApi, Files) {
    for (auto list : {BML_ListFilesA, BML_ListFilesUtf8})
        CheckListing(list, BML_FreeStringArray, ".", "CMakeLists.txt", "CMakeLists.txt", "*.missing");
    CheckListing(BML_ListFilesW, BML_FreeWStringArray, L".", L"CMakeLists.txt", L"CMakeLists.txt", L"*.missing");
}

TEST(DirectoryListingApi, Directories) {
    for (auto list : {BML_ListDirectoriesA, BML_ListDirectoriesUtf8})
        CheckListing(list, BML_FreeStringArray, ".", "CMakeLists.txt", "utils", "*.missing");
    CheckListing(BML_ListDirectoriesW, BML_FreeWStringArray, L".", L"CMakeLists.txt", L"utils", L"*.missing");
}

TEST(DirectoryListingApi, InvalidUtf8) {
    size_t count = 1;
    auto **items = BML_ListFilesUtf8(".", "\xff", &count);
    const DWORD error = ::GetLastError();
    EXPECT_EQ(nullptr, items);
    EXPECT_EQ(0u, count);
    EXPECT_EQ(ERROR_NO_UNICODE_TRANSLATION, error);
}
