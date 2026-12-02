#include <gtest/gtest.h>

#include <BML/File.hpp>

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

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
    const std::string textContent = "hello 世界\nline2";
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

} // namespace
