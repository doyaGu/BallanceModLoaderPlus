#include <gtest/gtest.h>

#include <BML/File.hpp>

#include "PathUtils.h"
#include "Platform/FileError.h"
#include "StringUtils.h"

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

#ifndef _WIN32
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace {

namespace fs = std::filesystem;

class ScopedTempDir {
public:
    explicit ScopedTempDir(const char *name)
        : m_Path(fs::temp_directory_path() / name) {
        std::error_code ec;
        fs::remove_all(m_Path, ec);
        EXPECT_TRUE(fs::create_directories(m_Path, ec)) << ec.message();
    }

    ~ScopedTempDir() {
        std::error_code ec;
        fs::remove_all(m_Path, ec);
    }

    const fs::path &Path() const { return m_Path; }
    std::string Utf8() const {
        auto u8 = m_Path.u8string();
        return std::string(reinterpret_cast<const char *>(u8.data()), u8.size());
    }

private:
    fs::path m_Path;
};

TEST(FileApiTest, PathHelpersCombineNormalizeAndInspect) {
    const std::string combined = BML::Path::Combine("alpha/beta", "gamma.txt");
    EXPECT_FALSE(combined.empty());
    EXPECT_EQ(BML::Path::FileName(combined), "gamma.txt");
    EXPECT_EQ(BML::Path::Extension(combined), ".txt");
    EXPECT_EQ(BML::Path::RemoveExtension(combined),
              BML::Path::Combine("alpha/beta", "gamma"));

    const std::string normalized = BML::Path::Normalize("alpha/beta/../gamma.txt");
    EXPECT_EQ(BML::Path::FileName(normalized), "gamma.txt");
    EXPECT_TRUE(BML::Path::IsValid("alpha/beta/gamma.txt"));
    EXPECT_TRUE(BML::Path::IsRelative("alpha/beta/gamma.txt"));
    EXPECT_FALSE(BML::Path::IsAbsolute("alpha/beta/gamma.txt"));

    const std::string withNul("a\0b", 3);
    EXPECT_FALSE(BML::Path::IsValid(withNul));
    EXPECT_FALSE(BML::Path::Exists(withNul));
    EXPECT_TRUE(BML::Path::Combine(withNul, "c").empty());
    EXPECT_TRUE(BML::Path::FileName(withNul).empty());
}

TEST(FileApiTest, ReadWriteTextAndBytesWithUtf8AndEdgeCases) {
    ScopedTempDir root("bml-file-api-test");
    const std::string subDir = BML::Path::Combine(root.Utf8(), "nested/中文");
    ASSERT_TRUE(BML::File::CreateDirectories(subDir));
    EXPECT_TRUE(BML::File::IsDirectory(subDir));
    EXPECT_TRUE(BML::File::Exists(subDir));
    EXPECT_FALSE(BML::File::IsFile(subDir));

    const std::string textPath = BML::Path::Combine(subDir, "note.txt");
    const std::string textContent = "hello 世界\nline2\r\nline3";
    ASSERT_TRUE(BML::File::WriteText(textPath, textContent));
    EXPECT_TRUE(BML::File::IsFile(textPath));
    auto textSize = BML::File::Size(textPath);
    ASSERT_TRUE(textSize);
    EXPECT_EQ(textSize.Value(), static_cast<int64_t>(textContent.size()));

    auto readText = BML::File::ReadText(textPath);
    ASSERT_TRUE(readText);
    EXPECT_EQ(readText.Value(), textContent);

    const std::string withNul("bad\0text", 8);
    auto invalidWrite = BML::File::WriteText(textPath, withNul);
    EXPECT_FALSE(invalidWrite);
    EXPECT_EQ(invalidWrite.Code(), BML_ERROR_INVALID_PARAMETER);

    const std::string binPath = BML::Path::Combine(subDir, "blob.bin");
    const std::vector<uint8_t> payload = {0x00, 0x11, 0x22, 0x7F, 0xFF};
    ASSERT_TRUE(BML::File::WriteBytes(binPath, payload));
    auto readBin = BML::File::ReadBytes(binPath);
    ASSERT_TRUE(readBin);
    EXPECT_EQ(readBin.Value(), payload);

    const std::string emptyPath = BML::Path::Combine(subDir, "empty.bin");
    ASSERT_TRUE(BML::File::WriteBytes(emptyPath, {}));
    auto emptySize = BML::File::Size(emptyPath);
    ASSERT_TRUE(emptySize);
    EXPECT_EQ(emptySize.Value(), 0);
    {
        uint8_t *rawEmpty = reinterpret_cast<uint8_t *>(0x1);
        size_t rawEmptySize = 42u;
        EXPECT_EQ(BML_ReadBinaryFileUtf8(emptyPath.c_str(), &rawEmpty, &rawEmptySize), 0);
        EXPECT_EQ(rawEmpty, nullptr);
        EXPECT_EQ(rawEmptySize, 0u);
    }
    auto readEmpty = BML::File::ReadBytes(emptyPath);
    ASSERT_TRUE(readEmpty);
    EXPECT_TRUE(readEmpty.Value().empty());

    const std::string missingPath = BML::Path::Combine(subDir, "missing.bin");
    auto missingRead = BML::File::ReadBytes(missingPath);
    EXPECT_FALSE(missingRead);
    EXPECT_EQ(missingRead.Code(), BML_ERROR_NOT_FOUND);
    auto missingSize = BML::File::Size(missingPath);
    EXPECT_FALSE(missingSize);
    EXPECT_EQ(missingSize.Code(), BML_ERROR_NOT_FOUND);
}

TEST(FileApiTest, CopyMoveListAndDeleteOperations) {
    ScopedTempDir root("bml-file-api-ops-test");
    const std::string dirA = BML::Path::Combine(root.Utf8(), "dirA");
    const std::string dirB = BML::Path::Combine(root.Utf8(), "dirB");
    ASSERT_TRUE(BML::File::CreateDirectories(dirA));
    ASSERT_TRUE(BML::File::CreateDirectories(dirB));

    const std::string src = BML::Path::Combine(dirA, "one.txt");
    const std::string copied = BML::Path::Combine(dirA, "two.txt");
    const std::string moved = BML::Path::Combine(dirB, "three.txt");
    ASSERT_TRUE(BML::File::WriteText(src, "payload"));
    ASSERT_TRUE(BML::File::Copy(src, copied));
    ASSERT_TRUE(BML::File::Move(copied, moved));
    EXPECT_FALSE(BML::File::Exists(copied));
    EXPECT_TRUE(BML::File::IsFile(moved));

    auto filesA = BML::File::ListFiles(dirA);
    ASSERT_TRUE(filesA);
    EXPECT_EQ(filesA.Value(), (std::vector<std::string>{"one.txt"}));

    auto dirs = BML::File::ListDirectories(root.Utf8());
    ASSERT_TRUE(dirs);
    std::vector<std::string> sortedDirs = dirs.Value();
    std::sort(sortedDirs.begin(), sortedDirs.end());
    EXPECT_EQ(sortedDirs, (std::vector<std::string>{"dirA", "dirB"}));

    auto missingList = BML::File::ListFiles(BML::Path::Combine(root.Utf8(), "nope"));
    EXPECT_FALSE(missingList);
    EXPECT_EQ(missingList.Code(), BML_ERROR_NOT_FOUND);

    ASSERT_TRUE(BML::File::Remove(src));
    EXPECT_FALSE(BML::File::Exists(src));
    ASSERT_TRUE(BML::File::DeleteDirectory(dirA));
    EXPECT_FALSE(BML::File::Exists(dirA));
}

TEST(FileApiTest, ListOperationsDistinguishEmptyAndUnmatchedFromErrors) {
    ScopedTempDir root("bml-file-api-list-test");
    const std::string emptyDir = BML::Path::Combine(root.Utf8(), "empty");
    const std::string subDir = BML::Path::Combine(root.Utf8(), "sub");
    const std::string nestedDir = BML::Path::Combine(subDir, "child");
    ASSERT_TRUE(BML::File::CreateDirectories(emptyDir));
    ASSERT_TRUE(BML::File::CreateDirectories(nestedDir));

    const std::string txtFile = BML::Path::Combine(subDir, "中文.txt");
    const std::string tagFile = BML::Path::Combine(subDir, "[tag]note.txt");
    const std::string otherFile = BML::Path::Combine(subDir, "data.bin");
    ASSERT_TRUE(BML::File::WriteText(txtFile, "a"));
    ASSERT_TRUE(BML::File::WriteText(tagFile, "b"));
    ASSERT_TRUE(BML::File::WriteText(otherFile, "c"));

    auto emptyFiles = BML::File::ListFiles(emptyDir);
    ASSERT_TRUE(emptyFiles);
    EXPECT_TRUE(emptyFiles.Value().empty());

    auto emptyDirs = BML::File::ListDirectories(emptyDir);
    ASSERT_TRUE(emptyDirs);
    EXPECT_TRUE(emptyDirs.Value().empty());

    auto unmatchedFiles = BML::File::ListFiles(subDir, "*.nomatch");
    ASSERT_TRUE(unmatchedFiles);
    EXPECT_TRUE(unmatchedFiles.Value().empty());

    auto unmatchedDirs = BML::File::ListDirectories(subDir, "nomatch*");
    ASSERT_TRUE(unmatchedDirs);
    EXPECT_TRUE(unmatchedDirs.Value().empty());

    auto txtFiles = BML::File::ListFiles(subDir, "*.txt");
    ASSERT_TRUE(txtFiles);
    EXPECT_EQ(txtFiles.Value(), (std::vector<std::string>{"[tag]note.txt", "中文.txt"}));

    auto twoCharTxt = BML::File::ListFiles(subDir, "??.txt");
    ASSERT_TRUE(twoCharTxt);
    EXPECT_EQ(twoCharTxt.Value(), (std::vector<std::string>{"中文.txt"}));

    auto bracketFiles = BML::File::ListFiles(subDir, "[tag]*.txt");
    ASSERT_TRUE(bracketFiles);
    EXPECT_EQ(bracketFiles.Value(), (std::vector<std::string>{"[tag]note.txt"}));

    const std::string missingDir = BML::Path::Combine(root.Utf8(), "missing");
    for (const auto &badDir : {missingDir, txtFile}) {
        auto filesRes = BML::File::ListFiles(badDir);
        EXPECT_FALSE(filesRes);
        EXPECT_EQ(filesRes.Code(), BML_ERROR_NOT_FOUND);

        auto dirsRes = BML::File::ListDirectories(badDir);
        EXPECT_FALSE(dirsRes);
        EXPECT_EQ(dirsRes.Code(), BML_ERROR_NOT_FOUND);
    }

    const std::string withNul("bad\0path", 8);
    const std::string invalidUtf8("\xFF\xFE");
    for (const auto &badDir : {std::string(), withNul, invalidUtf8}) {
        auto filesRes = BML::File::ListFiles(badDir);
        EXPECT_FALSE(filesRes);
        EXPECT_EQ(filesRes.Code(), BML_ERROR_INVALID_PARAMETER);

        auto dirsRes = BML::File::ListDirectories(badDir);
        EXPECT_FALSE(dirsRes);
        EXPECT_EQ(dirsRes.Code(), BML_ERROR_INVALID_PARAMETER);
    }

    for (const auto &badPattern :
         {withNul, invalidUtf8, std::string("sub/*"), std::string("../*"), std::string("a\\b")}) {
        auto filesRes = BML::File::ListFiles(subDir, badPattern);
        EXPECT_FALSE(filesRes);
        EXPECT_EQ(filesRes.Code(), BML_ERROR_INVALID_PARAMETER);

        auto dirsRes = BML::File::ListDirectories(subDir, badPattern);
        EXPECT_FALSE(dirsRes);
        EXPECT_EQ(dirsRes.Code(), BML_ERROR_INVALID_PARAMETER);
    }

    char **items = reinterpret_cast<char **>(0x1);
    size_t count = 99;
    EXPECT_EQ(BML_ListFilesUtf8Ex(nullptr, "*", &items, &count), BML_ERROR_INVALID_PARAMETER);
    EXPECT_EQ(items, nullptr);
    EXPECT_EQ(count, 0u);

    items = reinterpret_cast<char **>(0x1);
    count = 99;
    EXPECT_EQ(BML_ListDirectoriesUtf8Ex("", "*", &items, &count), BML_ERROR_INVALID_PARAMETER);
    EXPECT_EQ(items, nullptr);
    EXPECT_EQ(count, 0u);

    EXPECT_EQ(BML_ListFilesUtf8Ex(subDir.c_str(), "*", nullptr, &count), BML_ERROR_INVALID_PARAMETER);
    EXPECT_EQ(BML_ListDirectoriesUtf8Ex(subDir.c_str(), "*", &items, nullptr),
              BML_ERROR_INVALID_PARAMETER);

    items = reinterpret_cast<char **>(0x1);
    count = 99;
    EXPECT_EQ(BML_ListFilesUtf8Ex(emptyDir.c_str(), nullptr, &items, &count), BML_OK);
    EXPECT_EQ(items, nullptr);
    EXPECT_EQ(count, 0u);
}

#ifndef _WIN32
TEST(FileApiTest, ListOperationsPropagatePermissionAndStatErrors) {
    if (::geteuid() == 0)
        GTEST_SKIP() << "Root user bypasses directory mode 0000/0444 checks";

    struct ScopedDirPermissions {
        std::string Path;
        mode_t Mode = 0700;

        ~ScopedDirPermissions() {
            if (!Path.empty())
                ::chmod(Path.c_str(), Mode);
        }
    };

    ScopedTempDir root("bml-file-api-perm-test");

    {
        const std::string blockedDir = BML::Path::Combine(root.Utf8(), "blocked");
        ASSERT_TRUE(BML::File::CreateDirectories(blockedDir));
        ASSERT_TRUE(BML::File::WriteText(BML::Path::Combine(blockedDir, "hidden.txt"), "x"));

        ScopedDirPermissions permGuard{blockedDir, 0700};
        ASSERT_EQ(::chmod(blockedDir.c_str(), 0000), 0);
        ASSERT_TRUE(BML::File::IsDirectory(blockedDir));

        auto filesRes = BML::File::ListFiles(blockedDir);
        EXPECT_FALSE(filesRes);
        EXPECT_EQ(filesRes.Code(), BML_ERROR_ACCESS_DENIED);

        auto dirsRes = BML::File::ListDirectories(blockedDir);
        EXPECT_FALSE(dirsRes);
        EXPECT_EQ(dirsRes.Code(), BML_ERROR_ACCESS_DENIED);

        char **items = reinterpret_cast<char **>(0x1);
        size_t count = 7;
        EXPECT_EQ(BML_ListFilesUtf8Ex(blockedDir.c_str(), "*", &items, &count),
                  BML_ERROR_ACCESS_DENIED);
        EXPECT_EQ(items, nullptr);
        EXPECT_EQ(count, 0u);

        items = reinterpret_cast<char **>(0x1);
        count = 7;
        EXPECT_EQ(BML_ListDirectoriesUtf8Ex(blockedDir.c_str(), "*", &items, &count),
                  BML_ERROR_ACCESS_DENIED);
        EXPECT_EQ(items, nullptr);
        EXPECT_EQ(count, 0u);

        std::vector<std::wstring> wideOut{L"stale"};
        std::uint32_t fileError = BML::Platform::FileError::Success;
        EXPECT_FALSE(utils::ListFilesW(utils::Utf8ToUtf16(blockedDir), wideOut, fileError));
        EXPECT_TRUE(wideOut.empty());
        EXPECT_EQ(fileError, BML::Platform::FileError::AccessDenied);

        wideOut = {L"stale"};
        fileError = BML::Platform::FileError::Success;
        EXPECT_FALSE(utils::ListDirectoriesW(utils::Utf8ToUtf16(blockedDir), wideOut, fileError));
        EXPECT_TRUE(wideOut.empty());
        EXPECT_EQ(fileError, BML::Platform::FileError::AccessDenied);
    }

    {
        const std::string noSearchDir = BML::Path::Combine(root.Utf8(), "no-exec");
        ASSERT_TRUE(BML::File::CreateDirectories(noSearchDir));
        ASSERT_TRUE(BML::File::WriteText(BML::Path::Combine(noSearchDir, "inside.txt"), "y"));

        ScopedDirPermissions permGuard{noSearchDir, 0700};
        ASSERT_EQ(::chmod(noSearchDir.c_str(), 0444), 0);

        auto filesRes = BML::File::ListFiles(noSearchDir);
        EXPECT_FALSE(filesRes);
        EXPECT_EQ(filesRes.Code(), BML_ERROR_ACCESS_DENIED);

        auto dirsRes = BML::File::ListDirectories(noSearchDir);
        EXPECT_FALSE(dirsRes);
        EXPECT_EQ(dirsRes.Code(), BML_ERROR_ACCESS_DENIED);
    }

    {
        const std::string parentDir = BML::Path::Combine(root.Utf8(), "parent");
        const std::string blockedSub = BML::Path::Combine(parentDir, "blocked_sub");
        ASSERT_TRUE(BML::File::CreateDirectories(blockedSub));
        ASSERT_TRUE(BML::File::WriteText(BML::Path::Combine(parentDir, "visible.txt"), "ok"));

        ScopedDirPermissions subGuard{blockedSub, 0700};
        ASSERT_EQ(::chmod(blockedSub.c_str(), 0000), 0);

        auto filesRes = BML::File::ListFiles(parentDir);
        ASSERT_TRUE(filesRes);
        EXPECT_EQ(filesRes.Value(), (std::vector<std::string>{"visible.txt"}));

        auto dirsRes = BML::File::ListDirectories(parentDir);
        ASSERT_TRUE(dirsRes);
        EXPECT_EQ(dirsRes.Value(), (std::vector<std::string>{"blocked_sub"}));
    }

    {
        const std::string symlinkDir = BML::Path::Combine(root.Utf8(), "symlinks");
        ASSERT_TRUE(BML::File::CreateDirectories(symlinkDir));
        ASSERT_TRUE(BML::File::WriteText(BML::Path::Combine(symlinkDir, "good.txt"), "ok"));
        std::error_code ec;
        fs::create_symlink(fs::path(symlinkDir) / "nonexistent",
                           fs::path(symlinkDir) / "broken_link", ec);
        ASSERT_FALSE(ec) << ec.message();

        auto filesRes = BML::File::ListFiles(symlinkDir);
        ASSERT_TRUE(filesRes);
        EXPECT_EQ(filesRes.Value(), (std::vector<std::string>{"good.txt"}));

        auto dirsRes = BML::File::ListDirectories(symlinkDir);
        ASSERT_TRUE(dirsRes);
        EXPECT_TRUE(dirsRes.Value().empty());
    }
}
#endif

} // namespace
