#include <gtest/gtest.h>

#include <fstream>
#include <thread>
#include <vector>
#include <cstdio>
#include <algorithm>
#include <filesystem>

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <Windows.h>

#include "PathUtils.h"
#include "StringUtils.h"

// Test fixture for path operations
class PathUtilsTest : public ::testing::Test {
protected:
    std::string testDirA;
    std::wstring testDirW;
    std::string tempPathA;
    std::wstring tempPathW;
    
    void SetUp() override {
        // Get temp directory
        tempPathA = utils::GetTempPathA();
        tempPathW = utils::GetTempPathW();
        
        // Create unique test directories
        testDirA = tempPathA + "PathUtilsTestA_" + std::to_string(::testing::UnitTest::GetInstance()->random_seed());
        testDirW = tempPathW + L"PathUtilsTestW_" + std::to_wstring(::testing::UnitTest::GetInstance()->random_seed());
        
        // Create test directories
        utils::CreateDirectoryA(testDirA);
        utils::CreateDirectoryW(testDirW);
    }
    
    void TearDown() override {
        // Clean up test directories
        utils::DeleteDirectoryA(testDirA);
        utils::DeleteDirectoryW(testDirW);
    }
    
    // Helper to create a test file with content
    std::string CreateTestFileA(const std::string& filename, const std::string& content = "test content") {
        std::string filePath = utils::CombinePathA(testDirA, filename);
        std::ofstream file(filePath);
        file << content;
        file.close();
        return filePath;
    }
    
    std::wstring CreateTestFileW(const std::wstring& filename, const std::wstring& content = L"test content") {
        std::wstring filePath = utils::CombinePathW(testDirW, filename);
        std::wofstream file(filePath.c_str());
        file << content;
        file.close();
        return filePath;
    }
};

// Test file existence checks
TEST_F(PathUtilsTest, FileExists) {
    // ANSI version
    std::string filePathA = CreateTestFileA("testfile.txt");
    EXPECT_TRUE(utils::FileExistsA(filePathA));
    EXPECT_FALSE(utils::FileExistsA(filePathA + ".nonexistent"));
    EXPECT_FALSE(utils::FileExistsA(""));
    
    // Wide version
    std::wstring filePathW = CreateTestFileW(L"testfile.txt");
    EXPECT_TRUE(utils::FileExistsW(filePathW));
    EXPECT_FALSE(utils::FileExistsW(filePathW + L".nonexistent"));
    EXPECT_FALSE(utils::FileExistsW(L""));
    
    // UTF-8 version
    std::string utf8Path = utils::Utf16ToUtf8(filePathW);
    EXPECT_TRUE(utils::FileExistsUtf8(utf8Path));
    EXPECT_FALSE(utils::FileExistsUtf8(utf8Path + ".nonexistent"));
    EXPECT_FALSE(utils::FileExistsUtf8(""));
}

// Test directory existence checks
TEST_F(PathUtilsTest, DirectoryExists) {
    EXPECT_TRUE(utils::DirectoryExistsA(testDirA));
    EXPECT_FALSE(utils::DirectoryExistsA(testDirA + "_nonexistent"));
    EXPECT_FALSE(utils::DirectoryExistsA(""));
    
    EXPECT_TRUE(utils::DirectoryExistsW(testDirW));
    EXPECT_FALSE(utils::DirectoryExistsW(testDirW + L"_nonexistent"));
    EXPECT_FALSE(utils::DirectoryExistsW(L""));
    
    std::string utf8Dir = utils::Utf16ToUtf8(testDirW);
    EXPECT_TRUE(utils::DirectoryExistsUtf8(utf8Dir));
    EXPECT_FALSE(utils::DirectoryExistsUtf8(utf8Dir + "_nonexistent"));
    EXPECT_FALSE(utils::DirectoryExistsUtf8(""));
}

// Test path existence checks
TEST_F(PathUtilsTest, PathExists) {
    std::string filePathA = CreateTestFileA("pathtest.txt");
    EXPECT_TRUE(utils::PathExistsA(filePathA));
    EXPECT_TRUE(utils::PathExistsA(testDirA));
    EXPECT_FALSE(utils::PathExistsA(testDirA + "\\nonexistent"));
    EXPECT_FALSE(utils::PathExistsA(""));
    
    std::wstring filePathW = CreateTestFileW(L"pathtest.txt");
    EXPECT_TRUE(utils::PathExistsW(filePathW));
    EXPECT_TRUE(utils::PathExistsW(testDirW));
    EXPECT_FALSE(utils::PathExistsW(testDirW + L"\\nonexistent"));
    EXPECT_FALSE(utils::PathExistsW(L""));
    
    std::string utf8Path = utils::Utf16ToUtf8(filePathW);
    EXPECT_TRUE(utils::PathExistsUtf8(utf8Path));
    EXPECT_FALSE(utils::PathExistsUtf8(utf8Path + "_nonexistent"));
    EXPECT_FALSE(utils::PathExistsUtf8(""));
}

// Test directory creation
TEST_F(PathUtilsTest, CreateDirectory) {
    std::string newDirA = utils::CombinePathA(testDirA, "newdir");
    EXPECT_FALSE(utils::DirectoryExistsA(newDirA));
    EXPECT_TRUE(utils::CreateDirectoryA(newDirA));
    EXPECT_TRUE(utils::DirectoryExistsA(newDirA));
    // Test creating already existing directory
    EXPECT_TRUE(utils::CreateDirectoryA(newDirA));
    
    std::wstring newDirW = utils::CombinePathW(testDirW, L"newdir");
    EXPECT_FALSE(utils::DirectoryExistsW(newDirW));
    EXPECT_TRUE(utils::CreateDirectoryW(newDirW));
    EXPECT_TRUE(utils::DirectoryExistsW(newDirW));
    
    std::string newDirUtf8 = utils::CombinePathA(testDirA, "newdir_utf8");
    EXPECT_FALSE(utils::DirectoryExistsUtf8(newDirUtf8));
    EXPECT_TRUE(utils::CreateDirectoryUtf8(newDirUtf8));
    EXPECT_TRUE(utils::DirectoryExistsUtf8(newDirUtf8));
}

// Test file tree creation
TEST_F(PathUtilsTest, CreateFileTree) {
    // Create single-level directory first to isolate the issue
    std::string level1DirA = utils::CombinePathA(testDirA, "level1");
    EXPECT_TRUE(utils::CreateDirectoryA(level1DirA));
    EXPECT_TRUE(utils::DirectoryExistsA(level1DirA));

    // Then create nested directories with proper path format
    std::string nestedDirA = utils::CombinePathA(testDirA, "nested\\level2\\level3");
    EXPECT_TRUE(utils::CreateFileTreeA(nestedDirA));

    // Add explicit check for each directory level
    std::string level1A = utils::CombinePathA(testDirA, "nested");
    std::string level2A = utils::CombinePathA(level1A, "level2");
    std::string level3A = utils::CombinePathA(level2A, "level3");

    EXPECT_TRUE(utils::DirectoryExistsA(level1A));
    EXPECT_TRUE(utils::DirectoryExistsA(level2A));
    EXPECT_TRUE(utils::DirectoryExistsA(level3A));

    // Same for wide string version
    std::wstring nestedDirW = utils::CombinePathW(testDirW, L"nested\\level2\\level3");
    EXPECT_TRUE(utils::CreateFileTreeW(nestedDirW));

    std::wstring level1W = utils::CombinePathW(testDirW, L"nested");
    std::wstring level2W = utils::CombinePathW(level1W, L"level2");
    std::wstring level3W = utils::CombinePathW(level2W, L"level3");

    EXPECT_TRUE(utils::DirectoryExistsW(level1W));
    EXPECT_TRUE(utils::DirectoryExistsW(level2W));
    EXPECT_TRUE(utils::DirectoryExistsW(level3W));

    // UTF-8 version
    std::string nestedDirUtf8 = utils::CombinePathA(testDirA, "nested_utf8\\level2\\level3");
    EXPECT_TRUE(utils::CreateFileTreeUtf8(nestedDirUtf8));

    std::string level1Utf8 = utils::CombinePathA(testDirA, "nested_utf8");
    std::string level2Utf8 = utils::CombinePathA(level1Utf8, "level2");
    std::string level3Utf8 = utils::CombinePathA(level2Utf8, "level3");

    EXPECT_TRUE(utils::DirectoryExistsUtf8(level1Utf8));
    EXPECT_TRUE(utils::DirectoryExistsUtf8(level2Utf8));
    EXPECT_TRUE(utils::DirectoryExistsUtf8(level3Utf8));
}

// Test file deletion
TEST_F(PathUtilsTest, DeleteFile) {
    std::string filePathA = CreateTestFileA("deleteme.txt");
    EXPECT_TRUE(utils::FileExistsA(filePathA));
    EXPECT_TRUE(utils::DeleteFileA(filePathA));
    EXPECT_FALSE(utils::FileExistsA(filePathA));
    // Test deleting non-existent file
    EXPECT_FALSE(utils::DeleteFileA(filePathA));
    
    std::wstring filePathW = CreateTestFileW(L"deleteme.txt");
    EXPECT_TRUE(utils::FileExistsW(filePathW));
    EXPECT_TRUE(utils::DeleteFileW(filePathW));
    EXPECT_FALSE(utils::FileExistsW(filePathW));
    
    std::string filePathUtf8 = CreateTestFileA("deleteme_utf8.txt");
    EXPECT_TRUE(utils::FileExistsUtf8(filePathUtf8));
    EXPECT_TRUE(utils::DeleteFileUtf8(filePathUtf8));
    EXPECT_FALSE(utils::FileExistsUtf8(filePathUtf8));
}

// Test directory deletion
TEST_F(PathUtilsTest, DeleteDirectory) {
    // Create a directory with files
    std::string nestedDirA = utils::CombinePathA(testDirA, "todelete");
    utils::CreateDirectoryA(nestedDirA);
    CreateTestFileA("todelete\\file1.txt");
    CreateTestFileA("todelete\\file2.txt");
    
    std::string subDir = utils::CombinePathA(nestedDirA, "subdir");
    utils::CreateDirectoryA(subDir);
    CreateTestFileA("todelete\\subdir\\file3.txt");
    
    EXPECT_TRUE(utils::DirectoryExistsA(nestedDirA));
    EXPECT_TRUE(utils::DeleteDirectoryA(nestedDirA));
    EXPECT_FALSE(utils::DirectoryExistsA(nestedDirA));
    
    // Wide char version
    std::wstring nestedDirW = utils::CombinePathW(testDirW, L"todelete");
    utils::CreateDirectoryW(nestedDirW);
    CreateTestFileW(L"todelete\\file1.txt");
    
    EXPECT_TRUE(utils::DirectoryExistsW(nestedDirW));
    EXPECT_TRUE(utils::DeleteDirectoryW(nestedDirW));
    EXPECT_FALSE(utils::DirectoryExistsW(nestedDirW));
    
    // UTF-8 version
    std::string nestedDirUtf8 = utils::CombinePathA(testDirA, "todelete_utf8");
    utils::CreateDirectoryUtf8(nestedDirUtf8);
    
    EXPECT_TRUE(utils::DirectoryExistsUtf8(nestedDirUtf8));
    EXPECT_TRUE(utils::DeleteDirectoryUtf8(nestedDirUtf8));
    EXPECT_FALSE(utils::DirectoryExistsUtf8(nestedDirUtf8));
}

TEST_F(PathUtilsTest, DeleteDirectoryRemovesRootSymlinkWithoutDeletingTarget) {
    const std::wstring target = utils::CombinePathW(testDirW, L"target");
    const std::wstring nested = utils::CombinePathW(target, L"nested");
    const std::wstring keep = utils::CombinePathW(nested, L"keep.txt");
    const std::wstring link = utils::CombinePathW(testDirW, L"target_link");
    ASSERT_TRUE(utils::CreateFileTreeW(nested));
    ASSERT_TRUE(utils::WriteTextFileUtf8(utils::Utf16ToUtf8(keep), "keep"));
    utils::DeleteDirectoryW(link);

    std::error_code ec;
    std::filesystem::create_directory_symlink(target, link, ec);
    if (ec)
        GTEST_SKIP() << "directory symlink unavailable: " << ec.message();

    ASSERT_TRUE(utils::DirectoryExistsW(link));
    EXPECT_TRUE(utils::DeleteDirectoryW(link));
    EXPECT_FALSE(utils::PathExistsW(link));
    EXPECT_TRUE(utils::DirectoryExistsW(target));
    EXPECT_TRUE(utils::FileExistsW(keep));
}

// Test file copying
TEST_F(PathUtilsTest, CopyFile) {
    std::string srcFile = CreateTestFileA("source.txt", "copy test content");
    std::string destFile = utils::CombinePathA(testDirA, "destination.txt");
    
    EXPECT_TRUE(utils::FileExistsA(srcFile));
    EXPECT_FALSE(utils::FileExistsA(destFile));
    EXPECT_TRUE(utils::CopyFileA(srcFile, destFile));
    EXPECT_TRUE(utils::FileExistsA(destFile));
    
    // Test content
    EXPECT_EQ(utils::ReadTextFileA(srcFile), utils::ReadTextFileA(destFile));
    
    // Wide char version
    std::wstring srcFileW = CreateTestFileW(L"source_w.txt", L"copy test content");
    std::wstring destFileW = utils::CombinePathW(testDirW, L"destination_w.txt");
    
    EXPECT_TRUE(utils::CopyFileW(srcFileW, destFileW));
    EXPECT_TRUE(utils::FileExistsW(destFileW));
    
    // UTF-8 version
    std::string srcFileUtf8 = CreateTestFileA("source_utf8.txt", "copy test content utf8");
    std::string destFileUtf8 = utils::CombinePathA(testDirA, "destination_utf8.txt");
    
    EXPECT_TRUE(utils::CopyFileUtf8(srcFileUtf8, destFileUtf8));
    EXPECT_TRUE(utils::FileExistsUtf8(destFileUtf8));
}

// Test file moving
TEST_F(PathUtilsTest, MoveFile) {
    std::string srcFile = CreateTestFileA("moveSource.txt", "move test content");
    std::string destFile = utils::CombinePathA(testDirA, "moveDestination.txt");
    
    EXPECT_TRUE(utils::FileExistsA(srcFile));
    EXPECT_FALSE(utils::FileExistsA(destFile));
    EXPECT_TRUE(utils::MoveFileA(srcFile, destFile));
    EXPECT_FALSE(utils::FileExistsA(srcFile));
    EXPECT_TRUE(utils::FileExistsA(destFile));
    EXPECT_EQ("move test content", utils::ReadTextFileA(destFile));
    
    // Wide char version
    std::wstring srcFileW = CreateTestFileW(L"moveSource_w.txt", L"move test content");
    std::wstring destFileW = utils::CombinePathW(testDirW, L"moveDestination_w.txt");
    
    EXPECT_TRUE(utils::MoveFileW(srcFileW, destFileW));
    EXPECT_FALSE(utils::FileExistsW(srcFileW));
    EXPECT_TRUE(utils::FileExistsW(destFileW));
    
    // UTF-8 version
    std::string srcFileUtf8 = CreateTestFileA("moveSource_utf8.txt", "move test content utf8");
    std::string destFileUtf8 = utils::CombinePathA(testDirA, "moveDestination_utf8.txt");
    
    EXPECT_TRUE(utils::MoveFileUtf8(srcFileUtf8, destFileUtf8));
    EXPECT_FALSE(utils::FileExistsUtf8(srcFileUtf8));
    EXPECT_TRUE(utils::FileExistsUtf8(destFileUtf8));
}

// Test path manipulation functions
TEST_F(PathUtilsTest, PathManipulation) {
    // GetDrive
    EXPECT_EQ("C:", utils::GetDriveA("C:\\Windows\\System32"));
    EXPECT_EQ(L"D:", utils::GetDriveW(L"D:\\Games\\Steam"));
    EXPECT_EQ("", utils::GetDriveA("Windows\\System32"));
    
    // GetDirectory
    EXPECT_EQ("C:\\Windows", utils::GetDirectoryA("C:\\Windows\\System32"));
    EXPECT_EQ(L"D:\\Games", utils::GetDirectoryW(L"D:\\Games\\Steam"));
    EXPECT_EQ("", utils::GetDirectoryA("file.txt"));
    
    // GetFileName
    EXPECT_EQ("System32", utils::GetFileNameA("C:\\Windows\\System32"));
    EXPECT_EQ(L"Steam", utils::GetFileNameW(L"D:\\Games\\Steam"));
    EXPECT_EQ("file.txt", utils::GetFileNameA("file.txt"));
    
    // GetExtension
    EXPECT_EQ(".txt", utils::GetExtensionA("C:\\Windows\\file.txt"));
    EXPECT_EQ(L".exe", utils::GetExtensionW(L"D:\\Games\\game.exe"));
    EXPECT_EQ("", utils::GetExtensionA("file"));
    
    // RemoveExtension
    EXPECT_EQ("C:\\Windows\\file", utils::RemoveExtensionA("C:\\Windows\\file.txt"));
    EXPECT_EQ(L"D:\\Games\\game", utils::RemoveExtensionW(L"D:\\Games\\game.exe"));
    EXPECT_EQ("file", utils::RemoveExtensionA("file"));
    
    // CombinePath
    EXPECT_EQ("C:\\Windows\\System32", utils::CombinePathA("C:\\Windows", "System32"));
    EXPECT_EQ("C:\\Windows\\System32", utils::CombinePathA("C:\\Windows\\", "System32"));
    EXPECT_EQ("C:\\Windows\\System32", utils::CombinePathA("C:\\Windows", "\\System32"));
    EXPECT_EQ(L"D:\\Games\\Steam", utils::CombinePathW(L"D:\\Games", L"Steam"));
    
    // NormalizePath
    EXPECT_EQ("C:\\Windows\\System32", utils::NormalizePathA("C:/Windows/System32"));
    EXPECT_EQ("C:\\Windows\\System32", utils::NormalizePathA("C:\\Windows\\\\System32"));
    EXPECT_EQ(L"D:\\Games\\Steam", utils::NormalizePathW(L"D:/Games/Steam"));
}

TEST_F(PathUtilsTest, ParentDirectoryEdgeCases) {
    EXPECT_EQ(utils::GetParentDirectoryW(L"C:\\dir\\file.txt"), L"C:\\dir");
    EXPECT_EQ(utils::GetParentDirectoryW(L"C:\\dir\\"), L"C:");
    EXPECT_EQ(utils::GetParentDirectoryW(L"C:\\"), L"");
    EXPECT_EQ(utils::GetParentDirectoryW(L"file.txt"), L"");
    EXPECT_EQ(utils::GetParentDirectoryW(L"dir\\file.txt"), L"dir");
}

TEST_F(PathUtilsTest, ResolvesOnlyFinalPathsInsideRoot) {
    const std::wstring inside = CreateTestFileW(L"inside.txt");
    const std::wstring outside = utils::CombinePathW(
        tempPathW, L"PathUtilsOutside_" +
                       std::to_wstring(::testing::UnitTest::GetInstance()->random_seed()) +
                       L".txt");
    {
        std::wofstream file(outside.c_str());
        file << L"outside";
    }

    std::wstring resolved;
    EXPECT_TRUE(utils::TryGetFinalPathInsideRootW(inside, testDirW, resolved));
    EXPECT_FALSE(resolved.empty());
    EXPECT_FALSE(utils::TryGetFinalPathInsideRootW(outside, testDirW, resolved));
    EXPECT_TRUE(resolved.empty());
    EXPECT_FALSE(utils::TryGetFinalPathInsideRootW(L"", testDirW, resolved));
    EXPECT_TRUE(resolved.empty());

    utils::DeleteFileW(outside);
}

// Test path validation functions
TEST_F(PathUtilsTest, PathValidation) {
    // IsPathValid - note that Windows paths with drive letters contain colons,
    // which the implementation considers invalid
    EXPECT_FALSE(utils::IsPathValidA("C:\\Windows\\System32")); // Contains colon
    EXPECT_TRUE(utils::IsPathValidA("Windows\\System32"));      // No invalid chars
    EXPECT_FALSE(utils::IsPathValidA("Windows\\Sys*tem32"));    // Contains *

    EXPECT_FALSE(utils::IsPathValidW(L"D:\\Games\\Steam"));     // Contains colon
    EXPECT_TRUE(utils::IsPathValidW(L"Games\\Steam"));          // No invalid chars
    EXPECT_FALSE(utils::IsPathValidW(L"Games\\St?eam"));        // Contains ?
    
    // IsAbsolutePath
    EXPECT_TRUE(utils::IsAbsolutePathA("C:\\Windows\\System32"));
    EXPECT_FALSE(utils::IsAbsolutePathA("Windows\\System32"));
    EXPECT_TRUE(utils::IsAbsolutePathW(L"D:\\Games\\Steam"));
    EXPECT_FALSE(utils::IsAbsolutePathW(L"Games\\Steam"));
    
    // IsRelativePath
    EXPECT_FALSE(utils::IsRelativePathA("C:\\Windows\\System32"));
    EXPECT_TRUE(utils::IsRelativePathA("Windows\\System32"));
    EXPECT_FALSE(utils::IsRelativePathW(L"D:\\Games\\Steam"));
    EXPECT_TRUE(utils::IsRelativePathW(L"Games\\Steam"));
    
    // IsPathRooted
    EXPECT_TRUE(utils::IsPathRootedA("C:\\Windows\\System32"));
    EXPECT_TRUE(utils::IsPathRootedA("\\Windows\\System32"));
    EXPECT_FALSE(utils::IsPathRootedA("Windows\\System32"));
    EXPECT_TRUE(utils::IsPathRootedW(L"D:\\Games\\Steam"));
    EXPECT_TRUE(utils::IsPathRootedW(L"\\Games\\Steam"));
    EXPECT_FALSE(utils::IsPathRootedW(L"Games\\Steam"));
}

// Test path resolution functions
TEST_F(PathUtilsTest, PathResolution) {
    // ResolvePath
    EXPECT_EQ("C:\\Windows\\System32", utils::ResolvePathA("C:\\Windows\\System32"));
    EXPECT_EQ("C:\\Windows", utils::ResolvePathA("C:\\Windows\\System32\\.."));
    EXPECT_EQ("C:\\Windows\\System32", utils::ResolvePathA("C:\\Windows\\.\\System32"));
    EXPECT_EQ(L"D:\\Games", utils::ResolvePathW(L"D:\\Games\\Steam\\.."));
    
    // MakeRelativePath
    EXPECT_EQ("System32", utils::MakeRelativePathA("C:\\Windows\\System32", "C:\\Windows"));
    EXPECT_EQ("..", utils::MakeRelativePathA("C:\\Windows", "C:\\Windows\\System32"));
    EXPECT_EQ("..\\..\\Games", utils::MakeRelativePathA("C:\\Games", "C:\\Windows\\System32"));
    EXPECT_EQ(L"Steam", utils::MakeRelativePathW(L"D:\\Games\\Steam", L"D:\\Games"));
}

// Test file properties functions
TEST_F(PathUtilsTest, FileProperties) {
    std::string testContent = "This is test content for size checking";
    std::string filePath = CreateTestFileA("size_test.txt", testContent);
    
    // GetFileSize
    EXPECT_EQ(testContent.size(), static_cast<size_t>(utils::GetFileSizeA(filePath)));
    EXPECT_EQ(-1, utils::GetFileSizeA(filePath + ".nonexistent"));
    
    // Wide character file size test
    // Note: When writing wide strings to files with wofstream,
    // encoding conversion happens, so we can't directly calculate expected size
    std::wstring testContentW = L"This is test content for size checking";
    std::wstring filePathW = CreateTestFileW(L"size_test_w.txt", testContentW);

    // Just check that file exists and has reasonable size
    int64_t size = utils::GetFileSizeW(filePathW);
    EXPECT_GT(size, 0);
    // On Windows with default encoding, each character is typically 2 bytes,
    // but BOM and encoding conversion may affect the final size
    
    utils::FileTime fileTimeW = utils::GetFileTimeW(filePathW);
    EXPECT_NE(0, fileTimeW.creationTime);
}

// Test file I/O functions
TEST_F(PathUtilsTest, FileIO) {
    // Text file I/O
    std::string content = "Test content for file I/O\nLine 2\nLine 3";
    std::string filePath = utils::CombinePathA(testDirA, "io_test.txt");
    
    EXPECT_TRUE(utils::WriteTextFileA(filePath, content));
    EXPECT_TRUE(utils::FileExistsA(filePath));
    EXPECT_EQ(content, utils::ReadTextFileA(filePath));
    
    // Wide char version
    std::wstring contentW = L"Test content for file I/O\nLine 2\nLine 3";
    std::wstring filePathW = utils::CombinePathW(testDirW, L"io_test_w.txt");
    
    EXPECT_TRUE(utils::WriteTextFileW(filePathW, contentW));
    EXPECT_TRUE(utils::FileExistsW(filePathW));
    EXPECT_EQ(contentW, utils::ReadTextFileW(filePathW));
    
    // Binary file I/O
    std::vector<uint8_t> binaryData = {0x00, 0x01, 0x02, 0x03, 0xFF, 0xFE, 0xFC};
    std::string binaryPath = utils::CombinePathA(testDirA, "binary_test.bin");
    
    EXPECT_TRUE(utils::WriteBinaryFileA(binaryPath, binaryData));
    EXPECT_TRUE(utils::FileExistsA(binaryPath));
    
    std::vector<uint8_t> readData = utils::ReadBinaryFileA(binaryPath);
    ASSERT_EQ(binaryData.size(), readData.size());
    for (size_t i = 0; i < binaryData.size(); ++i) {
        EXPECT_EQ(binaryData[i], readData[i]);
    }
}

// Test temporary file functions
TEST_F(PathUtilsTest, TempFile) {
    std::string tempFileA = utils::CreateTempFileA("test");
    EXPECT_FALSE(tempFileA.empty());
    EXPECT_TRUE(utils::FileExistsA(tempFileA));
    
    std::wstring tempFileW = utils::CreateTempFileW(L"test");
    EXPECT_FALSE(tempFileW.empty());
    EXPECT_TRUE(utils::FileExistsW(tempFileW));
    
    // Clean up
    utils::DeleteFileA(tempFileA);
    utils::DeleteFileW(tempFileW);
}

// Test directory listing functions
TEST_F(PathUtilsTest, DirectoryListing) {
    // Create some test files
    CreateTestFileA("list_test1.txt");
    CreateTestFileA("list_test2.txt");
    CreateTestFileA("list_test3.dat");
    
    // Create subdirectories
    utils::CreateDirectoryA(utils::CombinePathA(testDirA, "subdir1"));
    utils::CreateDirectoryA(utils::CombinePathA(testDirA, "subdir2"));
    
    // Test ListFiles
    std::vector<std::string> txtFiles = utils::ListFilesA(testDirA, "*.txt");
    EXPECT_EQ(2, txtFiles.size());
    EXPECT_TRUE(std::find(txtFiles.begin(), txtFiles.end(), "list_test1.txt") != txtFiles.end());
    EXPECT_TRUE(std::find(txtFiles.begin(), txtFiles.end(), "list_test2.txt") != txtFiles.end());
    
    std::vector<std::string> allFiles = utils::ListFilesA(testDirA, "*");
    EXPECT_GE(allFiles.size(), 3);
    
    // Test ListDirectories
    std::vector<std::string> dirs = utils::ListDirectoriesA(testDirA, "*");
    EXPECT_EQ(2, dirs.size());
    EXPECT_TRUE(std::find(dirs.begin(), dirs.end(), "subdir1") != dirs.end());
    EXPECT_TRUE(std::find(dirs.begin(), dirs.end(), "subdir2") != dirs.end());
}

TEST_F(PathUtilsTest, RecursiveFileListing) {
    const std::wstring topFile = CreateTestFileW(L"top.txt");
    const std::wstring nestedDirectory = utils::CombinePathW(testDirW, L"nested\\deeper");
    ASSERT_TRUE(utils::CreateFileTreeW(nestedDirectory));
    const std::wstring nestedFile = utils::CombinePathW(nestedDirectory, L"nested.as");
    ASSERT_TRUE(utils::WriteTextFileW(nestedFile, L"test"));
    ASSERT_TRUE(utils::CreateDirectoryW(utils::CombinePathW(testDirW, L"empty")));

    std::vector<std::wstring> files;
    ASSERT_TRUE(utils::ListFilePathsRecursiveW(testDirW, files));
    EXPECT_EQ(2u, files.size());
    EXPECT_NE(files.end(), std::find(files.begin(), files.end(), topFile));
    EXPECT_NE(files.end(), std::find(files.begin(), files.end(), nestedFile));

    files.push_back(L"stale");
    EXPECT_FALSE(utils::ListFilePathsRecursiveW(utils::CombinePathW(testDirW, L"missing"), files));
    EXPECT_TRUE(files.empty());
}

TEST(PathEncodingTest, RejectsBestFitAndSupportsCjkCodePages) {
    std::string encoded;
    EXPECT_FALSE(utils::TryEncodePathForCodePage(L"C:\\Maps\\\u5730\u56FE.nmo", 1252, encoded));
    EXPECT_TRUE(encoded.empty());
    EXPECT_TRUE(utils::TryEncodePathForCodePage(L"C:\\Maps\\\u5730\u56FE.nmo", 936, encoded));
    EXPECT_FALSE(encoded.empty());

    EXPECT_FALSE(utils::TryEncodePathForCodePage(L"C:\\Maps\\\u5730\u56F3.nmo", 1252, encoded));
    EXPECT_TRUE(utils::TryEncodePathForCodePage(L"C:\\Maps\\\u5730\u56F3.nmo", 932, encoded));
}

TEST(PathEncodingTest, HandlesUtf8ActiveCodePageRules) {
    std::string encoded;
    EXPECT_TRUE(utils::TryEncodePathForCodePage(
        L"C:\\Maps\\\u5730\u56FE-\U0001F600.nmo", 65001, encoded));
    EXPECT_EQ(encoded, "C:\\Maps\\\xE5\x9C\xB0\xE5\x9B\xBE-\xF0\x9F\x98\x80.nmo");

    const wchar_t malformed[] = {L'C', L':', L'\\', 0xD800, L'.', L'n', L'm', L'o'};
    EXPECT_FALSE(utils::TryEncodePathForCodePage(
        std::wstring_view(malformed, sizeof(malformed) / sizeof(malformed[0])), 65001, encoded));
    EXPECT_TRUE(encoded.empty());
}

TEST_F(PathUtilsTest, AtomicWriteCreatesAndReplacesUnicodeFileWithoutTemporaryResidue) {
    const std::wstring path = utils::CombinePathW(testDirW, L"\u914D\u7F6E.cfg");
    std::uint32_t error = ERROR_INVALID_DATA;
    const char content[] = "one\0two";
    const std::string bytes(content, std::size(content) - 1);
    ASSERT_TRUE(utils::WriteFileBytesAtomicW(path, bytes, error));
    EXPECT_EQ(error, ERROR_SUCCESS);
    std::string read;
    ASSERT_TRUE(utils::ReadFileBytesW(path, read, error));
    EXPECT_EQ(read, bytes);
    ASSERT_TRUE(utils::WriteFileBytesAtomicW(path, "replacement", error));
    ASSERT_TRUE(utils::ReadFileBytesW(path, read, error));
    EXPECT_EQ(read, "replacement");
    EXPECT_EQ(utils::ListFilesW(testDirW).size(), 1u);
}

TEST_F(PathUtilsTest, Utf8TextPreservesMixedLineEndingsOnUnicodePaths) {
    const auto path = utils::CombinePathW(testDirW, L"\u5730\u56fe-\u03a9.txt");
    const auto utf8 = utils::Utf16ToUtf8(path);
    const std::string content = "one\ntwo\r\nthree\r";
    ASSERT_TRUE(utils::WriteTextFileUtf8(utf8, content));
    std::string bytes;
    ASSERT_TRUE(utils::ReadFileBytesW(path, bytes));
    EXPECT_EQ(bytes, content);
    EXPECT_EQ(utils::ReadTextFileUtf8(utf8), content);
}

// Reproduce a Mod watching Configs while holding the directory open for
// read sharing only. The directory handle outlives every save attempt.
class WatchedDirectoryTest : public PathUtilsTest {
protected:
    void SetUp() override {
        PathUtilsTest::SetUp();
        notification = ::FindFirstChangeNotificationW(testDirW.c_str(), FALSE, FILE_NOTIFY_CHANGE_LAST_WRITE);
        ASSERT_NE(notification, INVALID_HANDLE_VALUE);
        directory = ::CreateFileW(testDirW.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
                                  OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
        ASSERT_NE(directory, INVALID_HANDLE_VALUE);
    }

    void TearDown() override {
        if (directory != INVALID_HANDLE_VALUE)
            ::CloseHandle(directory);
        if (notification != INVALID_HANDLE_VALUE)
            ::FindCloseChangeNotification(notification);
        PathUtilsTest::TearDown();
    }

    void ExpectOnlyFile(const std::wstring &path, const std::string &expected) {
        std::string bytes;
        ASSERT_TRUE(utils::ReadFileBytesW(path, bytes));
        EXPECT_EQ(bytes, expected);
        EXPECT_EQ(utils::ListFilesW(testDirW).size(), 1u);
    }

private:
    HANDLE notification = INVALID_HANDLE_VALUE;
    HANDLE directory = INVALID_HANDLE_VALUE;
};

TEST_F(WatchedDirectoryTest, AtomicCreateAndReplacePublishTheCompleteFile) {
    const auto path = utils::CombinePathW(testDirW, L"\u914D\u7F6E.cfg");
    std::uint32_t error = ERROR_INVALID_DATA;
    ASSERT_TRUE(utils::WriteFileBytesAtomicW(path, "first", error, false)) << error;
    EXPECT_EQ(error, ERROR_SUCCESS);
    ExpectOnlyFile(path, "first");

    const std::string replacement("new\0value", 9);
    ASSERT_TRUE(utils::WriteFileBytesAtomicW(path, replacement, error)) << error;
    EXPECT_EQ(error, ERROR_SUCCESS);
    ExpectOnlyFile(path, replacement);
}

TEST_F(WatchedDirectoryTest, AtomicCreateCannotOverwriteAnExistingConfig) {
    const auto path = CreateTestFileW(L"BML.cfg", L"original");
    std::uint32_t error = ERROR_SUCCESS;
    EXPECT_FALSE(utils::WriteFileBytesAtomicW(path, "new", error, false));
    EXPECT_EQ(error, ERROR_ALREADY_EXISTS);
    ExpectOnlyFile(path, "original");
}

TEST_F(WatchedDirectoryTest, ReplacementRespectsOpenReadersAndCanRetryAfterClose) {
    const auto path = CreateTestFileW(L"DebugUtilities.cfg", L"original");
    std::uint32_t error = ERROR_SUCCESS;
    for (DWORD sharing : {FILE_SHARE_READ, FILE_SHARE_READ | FILE_SHARE_DELETE}) {
        SCOPED_TRACE(sharing);
        HANDLE reader = ::CreateFileW(path.c_str(), GENERIC_READ, sharing, nullptr,
                                      OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        ASSERT_NE(reader, INVALID_HANDLE_VALUE);
        EXPECT_FALSE(utils::WriteFileBytesAtomicW(path, "new", error));
        EXPECT_NE(error, ERROR_SUCCESS);
        ::CloseHandle(reader);
        ExpectOnlyFile(path, "original");
    }
    ASSERT_TRUE(utils::WriteFileBytesAtomicW(path, "new", error)) << error;
    ExpectOnlyFile(path, "new");
}

TEST_F(WatchedDirectoryTest, ReplacementPreservesReadOnlyConfig) {
    const auto path = CreateTestFileW(L"BML.cfg", L"original");
    ASSERT_TRUE(::SetFileAttributesW(path.c_str(), FILE_ATTRIBUTE_READONLY));
    std::uint32_t error = ERROR_SUCCESS;
    EXPECT_FALSE(utils::WriteFileBytesAtomicW(path, "new", error));
    EXPECT_EQ(error, ERROR_ACCESS_DENIED);
    EXPECT_TRUE(::SetFileAttributesW(path.c_str(), FILE_ATTRIBUTE_NORMAL));
    ExpectOnlyFile(path, "original");
}

TEST_F(PathUtilsTest, AtomicReplacementRetriesShortSharingConflict) {
    const auto path = utils::CombinePathW(testDirW, L"settings.cfg");
    std::uint32_t error;
    ASSERT_TRUE(utils::WriteFileBytesAtomicW(path, "old", error));
    HANDLE reader = ::CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                                  nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    ASSERT_NE(reader, INVALID_HANDLE_VALUE);
    std::thread release([reader] {
        ::Sleep(30);
        ::CloseHandle(reader);
    });
    const bool published = utils::WriteFileBytesAtomicW(path, "new", error);
    release.join();
    ASSERT_TRUE(published) << error;
    EXPECT_EQ(error, ERROR_SUCCESS);
    std::string bytes;
    ASSERT_TRUE(utils::ReadFileBytesW(path, bytes));
    EXPECT_EQ(bytes, "new");
}

TEST_F(PathUtilsTest, AtomicCreateDoesNotReplaceAnExistingFile) {
    const std::wstring path = utils::CombinePathW(testDirW, L"settings.cfg");
    std::uint32_t error;
    ASSERT_TRUE(utils::WriteFileBytesAtomicW(path, "original", error));
    EXPECT_FALSE(utils::WriteFileBytesAtomicW(path, "replacement", error, false));
    EXPECT_NE(error, ERROR_SUCCESS);
    std::string read;
    ASSERT_TRUE(utils::ReadFileBytesW(path, read));
    EXPECT_EQ(read, "original");
    EXPECT_EQ(utils::ListFilesW(testDirW).size(), 1u);
}

TEST_F(PathUtilsTest, FailedAtomicReplacementRemovesOnlyItsOwnedTemporaryFile) {
    const std::wstring path = utils::CombinePathW(testDirW, L"settings.cfg");
    std::uint32_t error;
    ASSERT_TRUE(utils::WriteFileBytesAtomicW(path, "original", error));
    const std::wstring otherTemporaryFile = path + L".tmp-other";
    ASSERT_TRUE(utils::WriteFileBytesAtomicW(otherTemporaryFile, "unrelated", error));
    HANDLE file = ::CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                                nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    ASSERT_NE(file, INVALID_HANDLE_VALUE);
    EXPECT_FALSE(utils::WriteFileBytesAtomicW(path, "replacement", error));
    EXPECT_NE(error, ERROR_SUCCESS);
    ::CloseHandle(file);
    std::string read;
    ASSERT_TRUE(utils::ReadFileBytesW(path, read));
    EXPECT_EQ(read, "original");
    ASSERT_TRUE(utils::ReadFileBytesW(otherTemporaryFile, read));
    EXPECT_EQ(read, "unrelated");
    EXPECT_EQ(utils::ListFilesW(testDirW).size(), 2u);
}

TEST_F(PathUtilsTest, AtomicWriteDoesNotReplaceReadOnlyFile) {
    const std::wstring path = utils::CombinePathW(testDirW, L"settings.cfg");
    std::uint32_t error;
    ASSERT_TRUE(utils::WriteFileBytesAtomicW(path, "original", error));
    ASSERT_TRUE(::SetFileAttributesW(path.c_str(), FILE_ATTRIBUTE_READONLY));
    EXPECT_FALSE(utils::WriteFileBytesAtomicW(path, "replacement", error));
    EXPECT_EQ(error, ERROR_ACCESS_DENIED);
    ::SetFileAttributesW(path.c_str(), FILE_ATTRIBUTE_NORMAL);
    std::string read;
    ASSERT_TRUE(utils::ReadFileBytesW(path, read));
    EXPECT_EQ(read, "original");
    EXPECT_EQ(utils::ListFilesW(testDirW).size(), 1u);
}

TEST_F(PathUtilsTest, FileReadReportsMissingAndSharingErrorsSeparately) {
    const std::wstring path = utils::CombinePathW(testDirW, L"settings.cfg");
    std::uint32_t error;
    std::string read = "previous";
    EXPECT_FALSE(utils::ReadFileBytesW(path, read, error));
    EXPECT_EQ(error, ERROR_FILE_NOT_FOUND);
    EXPECT_TRUE(read.empty());
    ASSERT_TRUE(utils::WriteFileBytesAtomicW(path, "original", error));
    HANDLE file = ::CreateFileW(path.c_str(), GENERIC_READ, 0, nullptr,
                                OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    ASSERT_NE(file, INVALID_HANDLE_VALUE);
    EXPECT_FALSE(utils::ReadFileBytesW(path, read, error));
    EXPECT_EQ(error, ERROR_SHARING_VIOLATION);
    ::CloseHandle(file);
    ASSERT_TRUE(utils::ReadFileBytesW(path, read, error));
    EXPECT_EQ(error, ERROR_SUCCESS);
    EXPECT_EQ(read, "original");
}

// Main function that runs all the tests
int main(int argc, char **argv) {
    ::testing::InitGoogleTest(&argc, argv);
    return RUN_ALL_TESTS();
}

TEST_F(PathUtilsTest, ListingDistinguishesEmptyMissingAndInvalidDirectories) {
    std::uint32_t error = ERROR_ACCESS_DENIED;
    EXPECT_TRUE(utils::ListEntriesW(testDirW, L"*.none", false, error).empty());
    EXPECT_EQ(error, ERROR_SUCCESS);
    EXPECT_TRUE(utils::ListEntriesW(testDirW, L"*", true, error).empty());
    EXPECT_EQ(error, ERROR_SUCCESS);
    EXPECT_TRUE(utils::ListEntriesW(testDirW + L"\\missing", L"*", false, error).empty());
    EXPECT_NE(error, ERROR_SUCCESS);
    EXPECT_TRUE(utils::ListEntriesW(CreateTestFileW(L"regular"), L"*", true, error).empty());
    EXPECT_EQ(error, ERROR_DIRECTORY);
    EXPECT_TRUE(utils::ListEntries("\xff", "*", false, true, error).empty());
    EXPECT_EQ(error, ERROR_NO_UNICODE_TRANSLATION);
}
