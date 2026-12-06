#include <gtest/gtest.h>

#include <algorithm>
#include <filesystem>
#include <utility>

#include "AngelScript/ScriptLibraryRegistry.h"
#include "AngelScript/ScriptSourceSnapshotBuilder.h"
#include "Utils/PathUtils.h"
#include "Utils/StringUtils.h"

namespace BML {
namespace Test {
namespace {

class ScriptSourceSnapshotBuilderTest : public ::testing::Test {
protected:
    void SetUp() override {
        Root = utils::CombinePathW(utils::GetTempPathW(), L"BMLScriptSourceSnapshotBuilderTest");
        utils::DeleteDirectoryW(Root);
        utils::CreateFileTreeW(Root);
        ModsRoot = utils::CombinePathW(Root, L"Mods");
        LibRoot = utils::CombinePathW(Root, L"ScriptLibs");
        utils::CreateFileTreeW(ModsRoot);
        utils::CreateFileTreeW(LibRoot);
    }

    void TearDown() override {
        utils::DeleteDirectoryW(Root);
    }

    void Write(const std::wstring &path, const std::string &content) {
        ASSERT_TRUE(utils::CreateFileTreeW(utils::GetDirectoryW(path)));
        ASSERT_TRUE(utils::WriteTextFileUtf8(utils::Utf16ToUtf8(path), content));
    }

    bool TryBuildDirectoryMod(const std::wstring &modName,
                              ScriptSourceSnapshot &snapshot,
                              ScriptDiagnostic &diagnostic,
                              ScriptLibrarySourceCache *sourceCache = nullptr) {
        const std::wstring modRoot = utils::CombinePathW(ModsRoot, modName);
        ScriptModLoadCandidate candidate = MakeDirectoryScriptModCandidate(
            modRoot,
            ScriptModEntrySourceKind::Directory,
            modRoot);
        ScriptModEntry entry = MakeScriptModEntry(candidate, candidate.EntryPaths.empty() ? std::wstring() : candidate.EntryPaths.front());

        ScriptLibraryRegistry registry(utils::Utf16ToUtf8(LibRoot));
        std::string registryDiagnostic;
        EXPECT_TRUE(registry.Scan(registryDiagnostic)) << registryDiagnostic;
        ScriptSourceSnapshotBuilder builder(std::move(registry));
        builder.SetLibrarySourceCache(sourceCache);
        return builder.Build(entry, snapshot, diagnostic);
    }

    ScriptSourceSnapshot BuildDirectoryMod(const std::wstring &modName) {
        ScriptSourceSnapshot snapshot;
        ScriptDiagnostic diagnostic;
        EXPECT_TRUE(TryBuildDirectoryMod(modName, snapshot, diagnostic)) << diagnostic.Message;
        return snapshot;
    }

    std::wstring Root;
    std::wstring ModsRoot;
    std::wstring LibRoot;
};

bool HasSection(const ScriptSourceSnapshot &snapshot, const std::string &name) {
    return std::any_of(snapshot.Sections.begin(), snapshot.Sections.end(), [&](const ScriptSourceSection &section) {
        return section.Name == name;
    });
}

const ScriptSourceSection *FindSection(const ScriptSourceSnapshot &snapshot, const std::string &name) {
    auto it = std::find_if(snapshot.Sections.begin(), snapshot.Sections.end(), [&](const ScriptSourceSection &section) {
        return section.Name == name;
    });
    return it == snapshot.Sections.end() ? nullptr : &*it;
}

const ScriptSourceDependency *FindDependency(const ScriptSourceSnapshot &snapshot, const std::string &name) {
    auto it = std::find_if(snapshot.Dependencies.begin(), snapshot.Dependencies.end(), [&](const ScriptSourceDependency &dependency) {
        return dependency.VirtualSection == name;
    });
    return it == snapshot.Dependencies.end() ? nullptr : &*it;
}

const ScriptSourceIncludeEdge *FindIncludeEdge(const ScriptSourceSnapshot &snapshot,
                                               const std::string &from,
                                               const std::string &to) {
    auto it = std::find_if(snapshot.IncludeEdges.begin(), snapshot.IncludeEdges.end(), [&](const ScriptSourceIncludeEdge &edge) {
        return edge.FromSection == from && edge.ToSection == to;
    });
    return it == snapshot.IncludeEdges.end() ? nullptr : &*it;
}

std::string DumpIncludeEdges(const ScriptSourceSnapshot &snapshot) {
    std::string dump;
    for (const ScriptSourceIncludeEdge &edge : snapshot.IncludeEdges) {
        if (!dump.empty())
            dump += "\n";
        dump += edge.FromSection + " -> " + edge.ToSection + " include=" + edge.Include;
    }
    return dump;
}

} // namespace

TEST_F(ScriptSourceSnapshotBuilderTest, DirectoryModKeepsEntryFirstAndOrdersLocalHelpers) {
    const std::wstring modRoot = utils::CombinePathW(ModsRoot, L"Hello");
    Write(utils::CombinePathW(modRoot, L"Hello.mod.as"), "#include \"runtime.as\"\nclass Hello {}\n");
    Write(utils::CombinePathW(modRoot, L"z.as"), "void ZHelper() {}\n");
    Write(utils::CombinePathW(modRoot, L"runtime.as"), "void RuntimeHelper() {}\n");
    Write(utils::CombinePathW(modRoot, L"a.as"), "void AHelper() {}\n");

    ScriptSourceSnapshot snapshot = BuildDirectoryMod(L"Hello");

    ASSERT_GE(snapshot.Sections.size(), 4u);
    EXPECT_EQ("Hello.mod.as", snapshot.EntrySectionName);
    EXPECT_EQ("Hello.mod.as", snapshot.Sections.front().Name);
    EXPECT_EQ("a.as", snapshot.Sections[1].Name);
    EXPECT_EQ("runtime.as", snapshot.Sections[2].Name);
    EXPECT_EQ("z.as", snapshot.Sections[3].Name);
    EXPECT_TRUE(HasSection(snapshot, "runtime.as"));
    const ScriptSourceDependency *entryDependency = FindDependency(snapshot, "Hello.mod.as");
    ASSERT_NE(nullptr, entryDependency);
    EXPECT_EQ(64u, entryDependency->ContentHash.size());
}

TEST_F(ScriptSourceSnapshotBuilderTest, RejectsEntrySymlinkEscapingModRoot) {
    const std::wstring modRoot = utils::CombinePathW(ModsRoot, L"Escaper");
    const std::wstring outsideRoot = utils::CombinePathW(Root, L"Outside");
    const std::wstring outsideEntry = utils::CombinePathW(outsideRoot, L"Escaper.mod.as");
    const std::wstring linkedEntry = utils::CombinePathW(modRoot, L"Escaper.mod.as");
    ASSERT_TRUE(utils::CreateFileTreeW(modRoot));
    Write(outsideEntry, "class Escaper {}\n");
    utils::DeleteFileW(linkedEntry);
    utils::DeleteDirectoryW(linkedEntry);

    std::error_code ec;
    std::filesystem::create_symlink(outsideEntry, linkedEntry, ec);
    if (ec)
        GTEST_SKIP() << "file symlink unavailable: " << ec.message();

    ScriptModLoadCandidate candidate;
    candidate.SourceKind = ScriptModEntrySourceKind::Directory;
    candidate.SourcePath = modRoot;
    candidate.RootDirectory = modRoot;
    candidate.ResourceRootDirectory = modRoot;
    candidate.EntryPaths.push_back(linkedEntry);
    ScriptModEntry entry = MakeScriptModEntry(candidate, linkedEntry);

    ScriptLibraryRegistry registry(utils::Utf16ToUtf8(LibRoot));
    std::string registryDiagnostic;
    ASSERT_TRUE(registry.Scan(registryDiagnostic)) << registryDiagnostic;
    ScriptSourceSnapshotBuilder builder(std::move(registry));
    ScriptSourceSnapshot snapshot;
    ScriptDiagnostic diagnostic;
    EXPECT_FALSE(builder.Build(entry, snapshot, diagnostic));
    EXPECT_NE(std::string::npos, diagnostic.Message.find("escapes the source snapshot root"));
    EXPECT_EQ(utils::Utf16ToUtf8(linkedEntry), diagnostic.EntryPath);
}

TEST_F(ScriptSourceSnapshotBuilderTest, KeepsLogicalSectionsForInternalSymlinkAlias) {
    const std::wstring modRoot = utils::CombinePathW(ModsRoot, L"Alias");
    const std::wstring entryPath = utils::CombinePathW(modRoot, L"Alias.mod.as");
    const std::wstring targetPath = utils::CombinePathW(modRoot, L"target.as");
    const std::wstring aliasPath = utils::CombinePathW(modRoot, L"alias.as");
    Write(entryPath, "#include \"target.as\"\n#include \"alias.as\"\nclass Alias {}\n");
    Write(targetPath, "void Shared() {}\n");
    utils::DeleteFileW(aliasPath);
    utils::DeleteDirectoryW(aliasPath);

    std::error_code ec;
    std::filesystem::create_symlink(targetPath, aliasPath, ec);
    if (ec)
        GTEST_SKIP() << "file symlink unavailable: " << ec.message();

    ScriptSourceSnapshot snapshot = BuildDirectoryMod(L"Alias");
    EXPECT_TRUE(HasSection(snapshot, "target.as"));
    EXPECT_TRUE(HasSection(snapshot, "alias.as"));
    EXPECT_NE(nullptr, FindIncludeEdge(snapshot, "Alias.mod.as", "target.as"));
    EXPECT_NE(nullptr, FindIncludeEdge(snapshot, "Alias.mod.as", "alias.as"));
}

TEST_F(ScriptSourceSnapshotBuilderTest, LibraryIncludeInjectsOnlyDiscoveredClosure) {
    const std::wstring modRoot = utils::CombinePathW(ModsRoot, L"User");
    Write(utils::CombinePathW(modRoot, L"User.mod.as"),
          "#include \"/bml/libs/com.example.score@1.2.0/client.as\"\nclass User {}\n");

    const std::wstring packageRoot = utils::CombinePathW(LibRoot, L"com.example.score\\1.2.0");
    Write(utils::CombinePathW(packageRoot, L"client.as"), "#include \"api.as\"\nnamespace ScoreApi { int Add(int x) { return x; } }\n");
    Write(utils::CombinePathW(packageRoot, L"api.as"), "namespace ScoreApi { const int Version = 12; }\n");
    Write(utils::CombinePathW(packageRoot, L"unused.as"), "void Unused() {}\n");

    ScriptSourceSnapshot snapshot = BuildDirectoryMod(L"User");

    EXPECT_TRUE(HasSection(snapshot, "/bml/libs/com.example.score@1.2.0/client.as"));
    EXPECT_TRUE(HasSection(snapshot, "/bml/libs/com.example.score@1.2.0/api.as"));
    EXPECT_FALSE(HasSection(snapshot, "/bml/libs/com.example.score@1.2.0/unused.as"));
    ASSERT_EQ(1u, snapshot.Libraries.size());
    EXPECT_EQ("com.example.score", snapshot.Libraries.front().Id);
    EXPECT_EQ("1.2.0", snapshot.Libraries.front().Version);
    const ScriptSourceDependency *apiDependency =
        FindDependency(snapshot, "/bml/libs/com.example.score@1.2.0/api.as");
    ASSERT_NE(nullptr, apiDependency);
    EXPECT_TRUE(apiDependency->LibraryOwned);
    EXPECT_EQ(64u, apiDependency->ContentHash.size());

    const ScriptSourceIncludeEdge *clientEdge =
        FindIncludeEdge(snapshot, "User.mod.as", "/bml/libs/com.example.score@1.2.0/client.as");
    ASSERT_NE(nullptr, clientEdge) << DumpIncludeEdges(snapshot);
    EXPECT_EQ("/bml/libs/com.example.score@1.2.0/client.as", clientEdge->Include);
    EXPECT_EQ(1u, clientEdge->Line);
    EXPECT_TRUE(clientEdge->LibraryOwned);
    EXPECT_EQ("com.example.score", clientEdge->LibraryId);
    EXPECT_EQ("1.2.0", clientEdge->LibraryVersion);

    const ScriptSourceIncludeEdge *apiEdge =
        FindIncludeEdge(snapshot,
                        "/bml/libs/com.example.score@1.2.0/client.as",
                        "/bml/libs/com.example.score@1.2.0/api.as");
    ASSERT_NE(nullptr, apiEdge);
    EXPECT_EQ("api.as", apiEdge->Include);
    EXPECT_EQ(1u, apiEdge->Line);
    EXPECT_TRUE(apiEdge->LibraryOwned);
    EXPECT_EQ("com.example.score", apiEdge->LibraryId);
    EXPECT_EQ("1.2.0", apiEdge->LibraryVersion);
}

TEST_F(ScriptSourceSnapshotBuilderTest, BuildsLibraryIncludeSnapshotWithRealResolver) {
    const std::wstring packageRoot = utils::CombinePathW(LibRoot, L"com.example.score\\1.2.0");
    Write(utils::CombinePathW(packageRoot, L"api.as"),
          "#include \"detail.as\"\nnamespace ScoreApi { const int Version = 12; }\n");
    Write(utils::CombinePathW(packageRoot, L"detail.as"),
          "namespace ScoreApi { void Detail() {} }\n");

    ScriptLibraryRegistry registry(utils::Utf16ToUtf8(LibRoot));
    std::string registryDiagnostic;
    ASSERT_TRUE(registry.Scan(registryDiagnostic)) << registryDiagnostic;

    ScriptLibraryInclude include;
    std::string parseDiagnostic;
    ASSERT_TRUE(ScriptLibraryRegistry::TryParseVirtualInclude(
        "/bml/libs/com.example.score@1.2.0/api.as",
        include,
        parseDiagnostic)) << parseDiagnostic;

    ScriptSourceSnapshotBuilder builder(std::move(registry));
    ScriptSourceSnapshot snapshot;
    ScriptDiagnostic diagnostic;
    ASSERT_TRUE(builder.BuildLibraryIncludeSnapshot(include, snapshot, diagnostic)) << diagnostic.Message;

    EXPECT_EQ("__bml_lib_check__.as", snapshot.EntrySectionName);
    ASSERT_GE(snapshot.Sections.size(), 3u);
    EXPECT_EQ("__bml_lib_check__.as", snapshot.Sections.front().Name);
    EXPECT_TRUE(HasSection(snapshot, "/bml/libs/com.example.score@1.2.0/api.as"));
    EXPECT_TRUE(HasSection(snapshot, "/bml/libs/com.example.score@1.2.0/detail.as"));
    ASSERT_EQ(1u, snapshot.Libraries.size());
    EXPECT_EQ("com.example.score", snapshot.Libraries.front().Id);
}

TEST_F(ScriptSourceSnapshotBuilderTest, SharedLibrarySourceCacheKeepsStableBytesAcrossBuilds) {
    const std::string include = "#include \"/bml/libs/com.example.score@1.2.0/api.as\"\nclass User {}\n";
    const std::wstring firstModRoot = utils::CombinePathW(ModsRoot, L"UserA");
    const std::wstring secondModRoot = utils::CombinePathW(ModsRoot, L"UserB");
    Write(utils::CombinePathW(firstModRoot, L"UserA.mod.as"), include);
    Write(utils::CombinePathW(secondModRoot, L"UserB.mod.as"), include);

    const std::wstring packageRoot = utils::CombinePathW(LibRoot, L"com.example.score\\1.2.0");
    const std::wstring apiPath = utils::CombinePathW(packageRoot, L"api.as");
    Write(apiPath, "namespace ScoreApi { const int Version = 1; }\n");

    ScriptLibraryRegistry registry(utils::Utf16ToUtf8(LibRoot));
    std::string registryDiagnostic;
    ASSERT_TRUE(registry.Scan(registryDiagnostic)) << registryDiagnostic;
    ScriptLibrarySourceCache sourceCache;
    ScriptDiagnostic diagnostic;
    ASSERT_TRUE(sourceCache.CapturePackage(registry, "com.example.score", "1.2.0", diagnostic)) << diagnostic.Message;
    ASSERT_EQ(1u, sourceCache.GetFileCount());
    std::string capturedHash;
    ASSERT_TRUE(sourceCache.GetFileContentHash(apiPath, capturedHash));
    EXPECT_EQ(64u, capturedHash.size());

    Write(apiPath, "namespace ScoreApi { const int Version = 2; }\n");
    std::string hashAfterDiskRewrite;
    ASSERT_TRUE(sourceCache.GetFileContentHash(apiPath, hashAfterDiskRewrite));
    EXPECT_EQ(capturedHash, hashAfterDiskRewrite);

    ScriptSourceSnapshot firstSnapshot;
    diagnostic = ScriptDiagnostic();
    ASSERT_TRUE(TryBuildDirectoryMod(L"UserA", firstSnapshot, diagnostic, &sourceCache)) << diagnostic.Message;
    ASSERT_EQ(1u, sourceCache.GetFileCount());

    ScriptSourceSnapshot secondSnapshot;
    diagnostic = ScriptDiagnostic();
    ASSERT_TRUE(TryBuildDirectoryMod(L"UserB", secondSnapshot, diagnostic, &sourceCache)) << diagnostic.Message;
    ASSERT_EQ(1u, sourceCache.GetFileCount());

    const ScriptSourceSection *firstApi =
        FindSection(firstSnapshot, "/bml/libs/com.example.score@1.2.0/api.as");
    const ScriptSourceSection *secondApi =
        FindSection(secondSnapshot, "/bml/libs/com.example.score@1.2.0/api.as");
    ASSERT_NE(nullptr, firstApi);
    ASSERT_NE(nullptr, secondApi);
    EXPECT_NE(std::string::npos, firstApi->Code.find("Version = 1"));
    EXPECT_NE(std::string::npos, secondApi->Code.find("Version = 1"));
    EXPECT_EQ(std::string::npos, secondApi->Code.find("Version = 2"));

    const ScriptSourceDependency *firstDependency =
        FindDependency(firstSnapshot, "/bml/libs/com.example.score@1.2.0/api.as");
    const ScriptSourceDependency *secondDependency =
        FindDependency(secondSnapshot, "/bml/libs/com.example.score@1.2.0/api.as");
    ASSERT_NE(nullptr, firstDependency);
    ASSERT_NE(nullptr, secondDependency);
    EXPECT_EQ(64u, firstDependency->ContentHash.size());
    EXPECT_EQ(firstDependency->ContentHash, secondDependency->ContentHash);
    EXPECT_EQ(capturedHash, firstDependency->ContentHash);
}

TEST_F(ScriptSourceSnapshotBuilderTest, SharedLibrarySourceCacheRejectsFilesAddedAfterPackageCapture) {
    const std::wstring packageRoot = utils::CombinePathW(LibRoot, L"com.example.score\\1.2.0");
    const std::wstring apiPath = utils::CombinePathW(packageRoot, L"api.as");
    const std::wstring detailPath = utils::CombinePathW(packageRoot, L"detail.as");
    Write(apiPath, "namespace ScoreApi { const int Version = 1; }\n");

    ScriptLibraryRegistry registry(utils::Utf16ToUtf8(LibRoot));
    std::string registryDiagnostic;
    ASSERT_TRUE(registry.Scan(registryDiagnostic)) << registryDiagnostic;

    ScriptLibrarySourceCache sourceCache;
    ScriptDiagnostic diagnostic;
    ASSERT_TRUE(sourceCache.CapturePackage(registry, "com.example.score", "1.2.0", diagnostic)) << diagnostic.Message;
    ASSERT_EQ(1u, sourceCache.GetFileCount());

    Write(detailPath, "namespace ScoreApi { const int Detail = 2; }\n");

    std::string code;
    EXPECT_FALSE(sourceCache.ReadFileUtf8(
        detailPath,
        "/bml/libs/com.example.score@1.2.0/detail.as",
        code,
        diagnostic));
    EXPECT_TRUE(code.empty());
    EXPECT_NE(std::string::npos, diagnostic.Message.find("batch snapshot"));
    EXPECT_EQ("/bml/libs/com.example.score@1.2.0/detail.as", diagnostic.EntryPath);
}

TEST_F(ScriptSourceSnapshotBuilderTest, SharedLibrarySourceCacheRejectsUncapturedReads) {
    const std::wstring packageRoot = utils::CombinePathW(LibRoot, L"com.example.score\\1.2.0");
    const std::wstring apiPath = utils::CombinePathW(packageRoot, L"api.as");
    Write(apiPath, "namespace ScoreApi { const int Version = 1; }\n");

    ScriptLibrarySourceCache sourceCache;
    ScriptDiagnostic diagnostic;
    std::string code;
    EXPECT_FALSE(sourceCache.ReadFileUtf8(
        apiPath,
        "/bml/libs/com.example.score@1.2.0/api.as",
        code,
        diagnostic));
    EXPECT_TRUE(code.empty());
    EXPECT_NE(std::string::npos, diagnostic.Message.find("batch snapshot"));
    EXPECT_EQ("/bml/libs/com.example.score@1.2.0/api.as", diagnostic.EntryPath);
}

TEST_F(ScriptSourceSnapshotBuilderTest, SharedLibrarySourceCacheRejectsSymlinkEscapingPackageRoot) {
    const std::wstring packageRoot = utils::CombinePathW(LibRoot, L"com.example.score\\1.2.0");
    const std::wstring outsideRoot = utils::CombinePathW(Root, L"Outside");
    const std::wstring outsideSource = utils::CombinePathW(outsideRoot, L"api.as");
    const std::wstring linkedSource = utils::CombinePathW(packageRoot, L"api.as");
    ASSERT_TRUE(utils::CreateFileTreeW(packageRoot));
    Write(outsideSource, "namespace ScoreApi {}\n");
    utils::DeleteFileW(linkedSource);
    utils::DeleteDirectoryW(linkedSource);

    std::error_code ec;
    std::filesystem::create_symlink(outsideSource, linkedSource, ec);
    if (ec)
        GTEST_SKIP() << "file symlink unavailable: " << ec.message();

    ScriptLibraryRegistry registry(utils::Utf16ToUtf8(LibRoot));
    std::string registryDiagnostic;
    ASSERT_TRUE(registry.Scan(registryDiagnostic)) << registryDiagnostic;

    ScriptLibrarySourceCache sourceCache;
    ScriptDiagnostic diagnostic;
    EXPECT_FALSE(sourceCache.CapturePackage(registry, "com.example.score", "1.2.0", diagnostic));
    EXPECT_NE(std::string::npos, diagnostic.Message.find("escapes package root"));
    EXPECT_EQ(utils::NormalizePathUtf8(utils::Utf16ToUtf8(linkedSource)),
              utils::NormalizePathUtf8(diagnostic.EntryPath));
}

TEST_F(ScriptSourceSnapshotBuilderTest, ScriptLibraryScenarioCanBeConsumedThroughVersionedVirtualInclude) {
    const std::wstring modRoot = utils::CombinePathW(ModsRoot, L"ScoreUser");
    Write(utils::CombinePathW(modRoot, L"ScoreUser.mod.as"),
          "#include \"/bml/libs/example.score.helpers@1.2.0/api.as\"\n"
          "[bml.mod id=\"example.score.user\" name=\"Score User\" version=\"1.0.0\"]\n"
          "class ScoreUser {\n"
          "  void OnLoad(const BML::Context &in ctx) {\n"
          "    ScoreHelpers::ScoreAccumulator scores;\n"
          "    scores.Add(2);\n"
          "    scores.Add(40);\n"
          "    int value = scores.Total();\n"
          "  }\n"
          "}\n");

    const std::wstring packageRoot = utils::CombinePathW(LibRoot, L"example.score.helpers\\1.2.0");
    Write(utils::CombinePathW(packageRoot, L"api.as"),
          "#include \"detail/score_accumulator.as\"\n"
          "namespace ScoreHelpers {\n"
          "int ClampScore(int value) {\n"
          "  return value < 0 ? 0 : value;\n"
          "}\n"
          "}\n");
    Write(utils::CombinePathW(packageRoot, L"detail\\score_accumulator.as"),
          "namespace ScoreHelpers {\n"
          "class ScoreAccumulator {\n"
          "  private int total;\n"
          "  void Add(int value) {\n"
          "    total += ClampScore(value);\n"
          "  }\n"
          "  int Total() const {\n"
          "    return total;\n"
          "  }\n"
          "}\n"
          "}\n");

    ScriptSourceSnapshot snapshot = BuildDirectoryMod(L"ScoreUser");

    const char *apiSection = "/bml/libs/example.score.helpers@1.2.0/api.as";
    const char *detailSection = "/bml/libs/example.score.helpers@1.2.0/detail/score_accumulator.as";
    const ScriptSourceSection *entry = FindSection(snapshot, "ScoreUser.mod.as");
    const ScriptSourceSection *api = FindSection(snapshot, apiSection);
    const ScriptSourceSection *detail = FindSection(snapshot, detailSection);
    ASSERT_NE(nullptr, entry);
    ASSERT_NE(nullptr, api);
    ASSERT_NE(nullptr, detail);
    EXPECT_NE(std::string::npos, entry->Code.find("#include \"/bml/libs/example.score.helpers@1.2.0/api.as\""));
    EXPECT_NE(std::string::npos, entry->Code.find("ScoreHelpers::ScoreAccumulator scores;"));
    EXPECT_NE(std::string::npos, api->Code.find("#include \"detail/score_accumulator.as\""));
    EXPECT_NE(std::string::npos, detail->Code.find("class ScoreAccumulator"));
    EXPECT_EQ(std::string::npos, api->Code.find("[bml."));
    EXPECT_EQ(std::string::npos, detail->Code.find("[bml."));

    ASSERT_EQ(1u, snapshot.Libraries.size());
    EXPECT_EQ("example.score.helpers", snapshot.Libraries.front().Id);
    EXPECT_EQ("1.2.0", snapshot.Libraries.front().Version);

    const ScriptSourceDependency *dependency = FindDependency(snapshot, detailSection);
    ASSERT_NE(nullptr, dependency);
    EXPECT_TRUE(dependency->LibraryOwned);
    EXPECT_EQ("example.score.helpers", dependency->LibraryId);
    EXPECT_EQ("1.2.0", dependency->LibraryVersion);
    EXPECT_EQ(64u, dependency->ContentHash.size());
}

TEST_F(ScriptSourceSnapshotBuilderTest, IgnoresLibraryIncludesInUnreachableLocalSections) {
    const std::wstring modRoot = utils::CombinePathW(ModsRoot, L"User");
    Write(utils::CombinePathW(modRoot, L"User.mod.as"), "class User {}\n");
    Write(utils::CombinePathW(modRoot, L"unused.as"),
          "#include \"/bml/libs/com.example.missing@1.0.0/api.as\"\n");

    ScriptSourceSnapshot snapshot = BuildDirectoryMod(L"User");

    EXPECT_TRUE(HasSection(snapshot, "unused.as"));
    EXPECT_TRUE(snapshot.Libraries.empty());
}

TEST_F(ScriptSourceSnapshotBuilderTest, DiscoversLibraryIncludesThroughReachableLocalHelpers) {
    const std::wstring modRoot = utils::CombinePathW(ModsRoot, L"User");
    Write(utils::CombinePathW(modRoot, L"User.mod.as"), "#include \"scripts/helper.as\"\nclass User {}\n");
    Write(utils::CombinePathW(modRoot, L"scripts\\helper.as"),
          "#include \"/bml/libs/com.example.score@1.2.0/api.as\"\n");

    const std::wstring packageRoot = utils::CombinePathW(LibRoot, L"com.example.score\\1.2.0");
    Write(utils::CombinePathW(packageRoot, L"api.as"), "namespace ScoreApi { const int Version = 12; }\n");

    ScriptSourceSnapshot snapshot = BuildDirectoryMod(L"User");

    EXPECT_TRUE(HasSection(snapshot, "/bml/libs/com.example.score@1.2.0/api.as"));
    ASSERT_EQ(1u, snapshot.Libraries.size());
    EXPECT_EQ("com.example.score", snapshot.Libraries.front().Id);

    const ScriptSourceIncludeEdge *localEdge =
        FindIncludeEdge(snapshot, "User.mod.as", "scripts/helper.as");
    ASSERT_NE(nullptr, localEdge);
    EXPECT_EQ("scripts/helper.as", localEdge->Include);
    EXPECT_EQ(1u, localEdge->Line);
    EXPECT_FALSE(localEdge->LibraryOwned);

    const ScriptSourceIncludeEdge *libraryEdge =
        FindIncludeEdge(snapshot, "scripts/helper.as", "/bml/libs/com.example.score@1.2.0/api.as");
    ASSERT_NE(nullptr, libraryEdge) << DumpIncludeEdges(snapshot);
    EXPECT_EQ("/bml/libs/com.example.score@1.2.0/api.as", libraryEdge->Include);
    EXPECT_EQ(1u, libraryEdge->Line);
    EXPECT_TRUE(libraryEdge->LibraryOwned);
    EXPECT_EQ("com.example.score", libraryEdge->LibraryId);
    EXPECT_EQ("1.2.0", libraryEdge->LibraryVersion);
}

TEST_F(ScriptSourceSnapshotBuilderTest, LocalIncludeEdgesUseActualSnapshotSectionName) {
    const std::wstring modRoot = utils::CombinePathW(ModsRoot, L"User");
    Write(utils::CombinePathW(modRoot, L"User.mod.as"), "#include \"Scripts/Helper.as\"\nclass User {}\n");
    Write(utils::CombinePathW(modRoot, L"scripts\\helper.as"), "void Helper() {}\n");

#ifndef _WIN32
    ScriptSourceSnapshot rejected;
    ScriptDiagnostic diagnostic;
    EXPECT_FALSE(TryBuildDirectoryMod(L"User", rejected, diagnostic));
    EXPECT_NE(diagnostic.Message.find("include not found"), std::string::npos);
    // POSIX source sections are case sensitive, even on a case-insensitive
    // development volume. Exact spelling remains portable to Linux.
    Write(utils::CombinePathW(modRoot, L"User.mod.as"), "#include \"scripts/helper.as\"\nclass User {}\n");
#endif
    ScriptSourceSnapshot snapshot = BuildDirectoryMod(L"User");

    const ScriptSourceIncludeEdge *edge =
        FindIncludeEdge(snapshot, "User.mod.as", "scripts/helper.as");
    ASSERT_NE(nullptr, edge) << DumpIncludeEdges(snapshot);
#ifdef _WIN32
    EXPECT_EQ("Scripts/Helper.as", edge->Include);
#else
    EXPECT_EQ("scripts/helper.as", edge->Include);
#endif
    EXPECT_FALSE(edge->LibraryOwned);
}

TEST_F(ScriptSourceSnapshotBuilderTest, LibraryBmlMetadataIsRejectedButCommentsAndStringsAreIgnored) {
    const std::wstring modRoot = utils::CombinePathW(ModsRoot, L"User");
    Write(utils::CombinePathW(modRoot, L"User.mod.as"),
          "#include \"/bml/libs/com.example.bad@1.0.0/api.as\"\nclass User {}\n");

    const std::wstring packageRoot = utils::CombinePathW(LibRoot, L"com.example.bad\\1.0.0");
    Write(utils::CombinePathW(packageRoot, L"api.as"),
          "// [bml.mod(id: \"comment\")]\n"
          "string text = \"[bml.export]\";\n"
          "[bml.export(name: \"Bad\")]\n"
          "void Bad() {}\n");

    ScriptSourceSnapshot snapshot;
    ScriptDiagnostic diagnostic;
    EXPECT_FALSE(TryBuildDirectoryMod(L"User", snapshot, diagnostic));

    EXPECT_EQ(ScriptDiagnosticPhase::Metadata, diagnostic.Phase);
    EXPECT_NE(std::string::npos, diagnostic.Message.find("BML metadata"));
}

TEST_F(ScriptSourceSnapshotBuilderTest, IncludeScannerIgnoresCommentsAndStrings) {
    const std::string code =
        "// #include \"/bml/libs/nope@1.0.0/api.as\"\n"
        "string text = \"#include \\\"/bml/libs/nope@1.0.0/api.as\\\"\";\n"
        "#include \"/bml/libs/yes.lib@1.0.0/api.as\"\n";

    const std::vector<ScriptIncludeDirective> includes =
        ScriptSourceSnapshotBuilder::ScanIncludeDirectives(code);

    ASSERT_EQ(1u, includes.size());
    EXPECT_TRUE(includes.front().Quoted);
    EXPECT_EQ("/bml/libs/yes.lib@1.0.0/api.as", includes.front().Include);
}

TEST_F(ScriptSourceSnapshotBuilderTest, RejectsMacroGeneratedIncludeInReachableModSource) {
    const std::wstring modRoot = utils::CombinePathW(ModsRoot, L"User");
    Write(utils::CombinePathW(modRoot, L"User.mod.as"),
          "#include SCORE_HELPER\nclass User {}\n");

    ScriptSourceSnapshot snapshot;
    ScriptDiagnostic diagnostic;
    EXPECT_FALSE(TryBuildDirectoryMod(L"User", snapshot, diagnostic));
    EXPECT_EQ(ScriptDiagnosticPhase::Entry, diagnostic.Phase);
    EXPECT_NE(std::string::npos, diagnostic.Message.find("direct quoted #include"));
}

TEST_F(ScriptSourceSnapshotBuilderTest, RejectsAbsoluteNonLibraryIncludeInReachableModSource) {
    const std::wstring modRoot = utils::CombinePathW(ModsRoot, L"User");
    Write(utils::CombinePathW(modRoot, L"User.mod.as"),
          "#include \"/not-a-bml-library/helper.as\"\nclass User {}\n");

    ScriptSourceSnapshot snapshot;
    ScriptDiagnostic diagnostic;
    EXPECT_FALSE(TryBuildDirectoryMod(L"User", snapshot, diagnostic));
    EXPECT_EQ(ScriptDiagnosticPhase::Entry, diagnostic.Phase);
    EXPECT_NE(std::string::npos, diagnostic.Message.find("non-library absolute paths"));
}

TEST_F(ScriptSourceSnapshotBuilderTest, RejectsEscapingIncludeInReachableModSource) {
    const std::wstring modRoot = utils::CombinePathW(ModsRoot, L"User");
    Write(utils::CombinePathW(modRoot, L"User.mod.as"),
          "#include \"../outside.as\"\nclass User {}\n");

    ScriptSourceSnapshot snapshot;
    ScriptDiagnostic diagnostic;
    EXPECT_FALSE(TryBuildDirectoryMod(L"User", snapshot, diagnostic));
    EXPECT_EQ(ScriptDiagnosticPhase::Entry, diagnostic.Phase);
    EXPECT_NE(std::string::npos, diagnostic.Message.find("escapes the script package"));
}

TEST_F(ScriptSourceSnapshotBuilderTest, RejectsMissingLocalIncludeInReachableModSource) {
    const std::wstring modRoot = utils::CombinePathW(ModsRoot, L"User");
    Write(utils::CombinePathW(modRoot, L"User.mod.as"),
          "#include \"missing/helper.as\"\nclass User {}\n");

    ScriptSourceSnapshot snapshot;
    ScriptDiagnostic diagnostic;
    EXPECT_FALSE(TryBuildDirectoryMod(L"User", snapshot, diagnostic));
    EXPECT_EQ(ScriptDiagnosticPhase::Entry, diagnostic.Phase);
    EXPECT_NE(std::string::npos, diagnostic.Message.find("include not found"));
    EXPECT_EQ("User.mod.as", diagnostic.EntryPath);
}

TEST_F(ScriptSourceSnapshotBuilderTest, RejectsMacroGeneratedIncludeInsideLibrary) {
    const std::wstring modRoot = utils::CombinePathW(ModsRoot, L"User");
    Write(utils::CombinePathW(modRoot, L"User.mod.as"),
          "#include \"/bml/libs/com.example.score@1.2.0/api.as\"\nclass User {}\n");

    const std::wstring packageRoot = utils::CombinePathW(LibRoot, L"com.example.score\\1.2.0");
    Write(utils::CombinePathW(packageRoot, L"api.as"),
          "#include SCORE_HELPER\n"
          "namespace ScoreApi { const int Version = 12; }\n");

    ScriptSourceSnapshot snapshot;
    ScriptDiagnostic diagnostic;
    EXPECT_FALSE(TryBuildDirectoryMod(L"User", snapshot, diagnostic));
    EXPECT_NE(std::string::npos, diagnostic.Message.find("direct quoted #include"));
}

TEST_F(ScriptSourceSnapshotBuilderTest, RejectsAbsoluteNonLibraryIncludeInsideLibrary) {
    const std::wstring modRoot = utils::CombinePathW(ModsRoot, L"User");
    Write(utils::CombinePathW(modRoot, L"User.mod.as"),
          "#include \"/bml/libs/com.example.score@1.2.0/api.as\"\nclass User {}\n");

    const std::wstring packageRoot = utils::CombinePathW(LibRoot, L"com.example.score\\1.2.0");
    Write(utils::CombinePathW(packageRoot, L"api.as"),
          "#include \"/not-a-bml-library/helper.as\"\n"
          "namespace ScoreApi { const int Version = 12; }\n");

    ScriptSourceSnapshot snapshot;
    ScriptDiagnostic diagnostic;
    EXPECT_FALSE(TryBuildDirectoryMod(L"User", snapshot, diagnostic));
    EXPECT_NE(std::string::npos, diagnostic.Message.find("non-library absolute paths"));
}

} // namespace Test
} // namespace BML
