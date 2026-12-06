#include <gtest/gtest.h>

#include <filesystem>
#include <string>

#include "PathUtils.h"
#include "StringUtils.h"

namespace {

namespace fs = std::filesystem;

std::string PathToUtf8(const fs::path &path) {
    const auto u8 = path.u8string();
    return std::string(reinterpret_cast<const char *>(u8.data()), u8.size());
}

TEST(PathUtilsUtf8Test, GetDriveAndDirectoryMatchesWideSplit) {
    const std::string samples[] = {
        "C:/Games/Ballance/file.txt",
        "/usr/local/share/file.txt",
        "relative/dir/file.txt",
        "barefile.txt",
    };
    for (const std::string &sample : samples) {
        const auto utf8Pair = utils::GetDriveAndDirectoryUtf8(sample);
        const auto widePair = utils::GetDriveAndDirectoryW(utils::Utf8ToUtf16(sample));
        EXPECT_EQ(utf8Pair.first, utils::Utf16ToUtf8(widePair.first)) << sample;
        EXPECT_EQ(utils::NormalizePathUtf8(utf8Pair.second),
                  utils::NormalizePathUtf8(utils::Utf16ToUtf8(widePair.second))) << sample;
    }
}

TEST(PathUtilsUtf8Test, ReadWriteTextAndCreateFileTreeHandleUnicodeAndShortRelativePaths) {
    const fs::path root =
        fs::temp_directory_path() / fs::u8path(u8"bml-pathutils-utf8-\u4e2d\u6587");
    std::error_code ec;
    fs::remove_all(root, ec);

    const std::string nestedUtf8 =
        PathToUtf8(root / fs::u8path(u8"\u5b50\u76ee\u5f55") / "leaf");
    ASSERT_TRUE(utils::CreateFileTreeUtf8(nestedUtf8));
    EXPECT_TRUE(utils::DirectoryExistsUtf8(nestedUtf8));

    const std::string fileUtf8 =
        utils::CombinePathUtf8(nestedUtf8, "\xE6\x96\x87\xE6\xA1\xA3.txt");
    const std::string expected = "line1 \xE4\xB8\x96\xE7\x95\x8C\nline2";
    ASSERT_TRUE(utils::WriteTextFileUtf8(fileUtf8, expected));
    EXPECT_EQ(utils::ReadTextFileUtf8(fileUtf8), expected);

    // Short 1-character relative directory creation must not be rejected by length checks.
    const fs::path prevCwd = fs::current_path(ec);
    ASSERT_FALSE(ec);
    fs::current_path(root, ec);
    ASSERT_FALSE(ec);
    EXPECT_TRUE(utils::CreateFileTreeUtf8("a"));
    EXPECT_TRUE(utils::DirectoryExistsUtf8("a"));
    fs::current_path(prevCwd, ec);

    fs::remove_all(root, ec);
}

TEST(PathUtilsUtf8Test, TryEncodePathForCodePageValidatesUtf8) {
    std::string encoded;
    EXPECT_TRUE(utils::TryEncodePathForCodePage(
        L"Maps/\u5730\u56fe-\U0001F600.nmo", 65001, encoded));
    EXPECT_EQ(encoded, "Maps/\xE5\x9C\xB0\xE5\x9B\xBE-\xF0\x9F\x98\x80.nmo");
}

} // namespace
