#include <string>

#include <gtest/gtest.h>

#include "Engine/Text.h"

namespace BML::CKText {
namespace {

constexpr unsigned Western = 1252;
constexpr unsigned Chinese = 936;

TEST(BehaviorText, KeepsAsciiUnchanged) {
    std::string storage;
    std::string native;
    EXPECT_TRUE(EncodeNativeText("Level_01.NMO", native, Chinese));
    EXPECT_EQ(native, "Level_01.NMO");
    EXPECT_EQ(Utf8Text("Level_01.NMO", storage, Chinese), "Level_01.NMO");
}

TEST(BehaviorText, RoundTripsInTheSelectedRuntime) {
    const std::string level = "\xe5\x85\xb3\xe5\x8d\xa1";
    std::string native;
    ASSERT_TRUE(EncodeNativeText(level, native, Chinese));
#if BML_RUNTIME_SDL
    EXPECT_EQ(native, level);
#else
    EXPECT_EQ(native, "\xb9\xd8\xbf\xa8");
#endif
    std::string storage;
    EXPECT_EQ(Utf8Text(native, storage, Chinese), level);

    const std::string cafe = "caf\xc3\xa9";
    ASSERT_TRUE(EncodeNativeText(cafe, native, Western));
#if BML_RUNTIME_SDL
    EXPECT_EQ(native, cafe);
#else
    EXPECT_EQ(native, "caf\xe9");
#endif
    EXPECT_EQ(Utf8Text(native, storage, Western), cafe);
}

TEST(BehaviorText, RejectsMalformedUtf8InsteadOfDecodingItAsAcp) {
    std::string storage = "stale conversion";
#if BML_RUNTIME_SDL
    EXPECT_TRUE(Utf8Text("caf\xe9", storage, Western).empty());
    EXPECT_TRUE(storage.empty());
    EXPECT_TRUE(Utf8Text("\xb9\xd8\xbf\xa8", storage, Chinese).empty());
#else
    EXPECT_EQ(Utf8Text("caf\xe9", storage, Western), "caf\xc3\xa9");
    EXPECT_EQ(Utf8Text("\xb9\xd8\xbf\xa8", storage, Chinese), "\xe5\x85\xb3\xe5\x8d\xa1");
#endif
    std::string encoded;
    EXPECT_FALSE(EncodeNativeText("\xc0\x80", encoded));
    EXPECT_FALSE(EncodeNativeText("\xed\xa0\x80", encoded));
    EXPECT_FALSE(EncodeNativeText("\xf4\x90\x80\x80", encoded));
}

TEST(BehaviorText, RejectsInputTheEngineCannotRepresent) {
    const std::string text = "\xe5\x85\xb3";
    std::string native = "previous result";
#if BML_RUNTIME_SDL
    EXPECT_TRUE(EncodeNativeText(text, native, Western));
    EXPECT_EQ(native, text);
#else
    EXPECT_FALSE(EncodeNativeText(text, native, Western));
    EXPECT_EQ(native, "previous result");
#endif
    EXPECT_FALSE(EncodeNativeText("\xc0\x80", native, Western));
}

TEST(BehaviorText, InterpretsOverlappingSequencesByRuntime) {
    std::string storage;
    const std::string bytes = "\xc3\xa9";
#if BML_RUNTIME_SDL
    EXPECT_EQ(Utf8Text(bytes, storage, Chinese), bytes);
#else
    EXPECT_EQ(Utf8Text(bytes, storage, Chinese), "\xe8\x8c\x85");
    std::string native;
    ASSERT_TRUE(EncodeNativeText("\xe8\x8c\x85", native, Chinese));
    EXPECT_EQ(native, bytes);
#endif
}

TEST(BehaviorText, RejectsEmbeddedNulAndExposesTryUtf8Status) {
    const std::string withNul("abc\0def", 7);
    std::string native = "keep";
    EXPECT_FALSE(EncodeNativeText(withNul, native, Chinese));
    EXPECT_EQ(native, "keep");

    std::string utf8 = "stale";
    EXPECT_FALSE(TryUtf8Text(withNul, utf8, Chinese));
    EXPECT_TRUE(utf8.empty());
    EXPECT_TRUE(Utf8Text(withNul, utf8, Chinese).empty());

    utf8 = "stale";
    EXPECT_TRUE(TryUtf8Text("", utf8, Chinese));
    EXPECT_TRUE(utf8.empty());

#if BML_RUNTIME_SDL
    utf8 = "stale";
    EXPECT_FALSE(TryUtf8Text("caf\xe9", utf8, Western));
    EXPECT_TRUE(utf8.empty());
#else
    constexpr unsigned Gb18030 = 54936;
    const std::string supplementary = "\xe5\x9c\xb0\xe5\x9b\xbe-\xf0\x9f\x98\x80";
    std::string gb18030Bytes;
    ASSERT_TRUE(EncodeNativeText(supplementary, gb18030Bytes, Gb18030));
    ASSERT_TRUE(TryUtf8Text(gb18030Bytes, utf8, Gb18030));
    EXPECT_EQ(utf8, supplementary);
#endif
}

TEST(BehaviorText, EncodeEnginePathValidatesAndExercisesFallbackBoundaries) {
    const auto emptyRes = EncodeEnginePath("");
    EXPECT_FALSE(emptyRes.Ok);
    EXPECT_EQ(emptyRes.Strategy, EnginePathStrategy::Failed);

    const std::string withNul("maps/\0a.nmo", 11);
    const auto nulRes = EncodeEnginePath(withNul);
    EXPECT_FALSE(nulRes.Ok);

    const auto badUtf8Res = EncodeEnginePath("maps/\xFF\xFE.nmo");
    EXPECT_FALSE(badUtf8Res.Ok);

    const std::string utf8Path = "C:/Maps/\xe6\xb5\x8b\xe8\xaf\x95/\xe5\x85\xb3\xe5\x8d\xa1.nmo";
#ifdef _WIN32
    const auto native = EncodeEnginePath("C:/Maps/caf\xc3\xa9.nmo", Western);
    ASSERT_TRUE(native.Ok);
    EXPECT_EQ(native.Strategy, EnginePathStrategy::ActiveCodePage);
    EXPECT_EQ(native.EncodedPath, "C:\\Maps\\caf\xe9.nmo");
    EXPECT_EQ(DecodeEnginePath(native.EncodedPath, Western), "C:\\Maps\\caf\xc3\xa9.nmo");
    const auto unicode = EncodeEnginePath(utf8Path, 65001);
    ASSERT_TRUE(unicode.Ok);
    EXPECT_EQ(unicode.Strategy, EnginePathStrategy::Utf8);
    EXPECT_EQ(unicode.EncodedPath,
              "C:\\Maps\\\xe6\xb5\x8b\xe8\xaf\x95\\\xe5\x85\xb3\xe5\x8d\xa1.nmo");
#else
    const auto native = EncodeEnginePath(utf8Path);
    ASSERT_TRUE(native.Ok);
    EXPECT_EQ(native.Strategy, EnginePathStrategy::Utf8);
    EXPECT_EQ(native.EncodedPath, utf8Path);
    EXPECT_EQ(DecodeEnginePath(native.EncodedPath), utf8Path);
#endif

    auto asciiOnlyAcp = [](std::string_view path, unsigned, std::string &encoded) -> bool {
        for (char ch : path) {
            if (static_cast<unsigned char>(ch) >= 0x80u)
                return false;
        }
        encoded.assign(path);
        return true;
    };

    // 1) Simulated retail Win32: ACP succeeds directly for ASCII
    {
        EnginePathTestHooks hooks{};
        hooks.SimulateRetailWin32 = true;
        hooks.TryEncodeAcp = asciiOnlyAcp;
        ScopedEnginePathTestHooks guard(hooks);

        const auto res = EncodeEnginePath("C:/Maps/Level01.nmo", Western);
        EXPECT_TRUE(res.Ok);
        EXPECT_EQ(res.Strategy, EnginePathStrategy::ActiveCodePage);
        EXPECT_EQ(res.EncodedPath, "C:/Maps/Level01.nmo");
    }

    // 2) Simulated retail Win32: ACP fails, path exists, 8.3 short path succeeds
    {
        EnginePathTestHooks hooks{};
        hooks.SimulateRetailWin32 = true;
        hooks.TryEncodeAcp = asciiOnlyAcp;
        hooks.PathExists = [](std::string_view) { return true; };
        hooks.ResolveShortPathUtf8 = [](std::string_view) { return std::string("C:/Maps/TEST~1/MAP~1.NMO"); };
        ScopedEnginePathTestHooks guard(hooks);

        const auto res = EncodeEnginePath(utf8Path, Western);
        EXPECT_TRUE(res.Ok);
        EXPECT_EQ(res.Strategy, EnginePathStrategy::ShortPath);
        EXPECT_EQ(res.EncodedPath, "C:/Maps/TEST~1/MAP~1.NMO");
    }

    // 3) Simulated retail Win32: ACP fails and path missing on disk
    {
        EnginePathTestHooks hooks{};
        hooks.SimulateRetailWin32 = true;
        hooks.TryEncodeAcp = asciiOnlyAcp;
        hooks.PathExists = [](std::string_view) { return false; };
        ScopedEnginePathTestHooks guard(hooks);

        const auto res = EncodeEnginePath(utf8Path, Western);
        EXPECT_FALSE(res.Ok);
        EXPECT_EQ(res.Strategy, EnginePathStrategy::Failed);
        EXPECT_NE(res.Diagnostic.find(utf8Path), std::string::npos);
        EXPECT_NE(res.Diagnostic.find("does not exist"), std::string::npos);
    }

    // 4) Simulated retail Win32: ACP fails and 8.3 short path disabled/unavailable
    {
        EnginePathTestHooks hooks{};
        hooks.SimulateRetailWin32 = true;
        hooks.TryEncodeAcp = asciiOnlyAcp;
        hooks.PathExists = [](std::string_view) { return true; };
        hooks.ResolveShortPathUtf8 = [](std::string_view) { return std::string(); };
        ScopedEnginePathTestHooks guard(hooks);

        const auto res = EncodeEnginePath(utf8Path, Western);
        EXPECT_FALSE(res.Ok);
        EXPECT_NE(res.Diagnostic.find(utf8Path), std::string::npos);
        EXPECT_NE(res.Diagnostic.find("no 8.3 short path"), std::string::npos);
    }

    // 5) Simulated retail Win32: 8.3 short path also fails exact ACP round-trip
    {
        EnginePathTestHooks hooks{};
        hooks.SimulateRetailWin32 = true;
        hooks.TryEncodeAcp = asciiOnlyAcp;
        hooks.PathExists = [](std::string_view) { return true; };
        hooks.ResolveShortPathUtf8 = [](std::string_view p) { return std::string(p); };
        ScopedEnginePathTestHooks guard(hooks);

        const auto res = EncodeEnginePath(utf8Path, Western);
        EXPECT_FALSE(res.Ok);
        EXPECT_NE(res.Diagnostic.find(utf8Path), std::string::npos);
        EXPECT_NE(res.Diagnostic.find("8.3 short path also failed"), std::string::npos);
    }
}

} // namespace
} // namespace BML::CKText
