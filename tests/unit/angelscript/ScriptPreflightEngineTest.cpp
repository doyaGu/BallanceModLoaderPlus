#include "AngelScript/ScriptPreflight.h"
#include <gtest/gtest.h>
#include <memory>
#include <string>

namespace {
int calls;
int Count() { return ++calls; }

TEST(ScriptPreflightEngine, InspectionDoesNotRunInitializersOrEntryConstructor) {
    ASSERT_STREQ("2.39.0", ANGELSCRIPT_VERSION_STRING);
    const std::string version = asGetLibraryVersion();
    ASSERT_TRUE(version == "2.39.0" || version == "2.39.0 DEBUG") << version;
    calls = 0;
    auto close = [](asIScriptEngine *engine) { engine->ShutDownAndRelease(); };
    std::unique_ptr<asIScriptEngine, decltype(close)> engine(asCreateScriptEngine(), close);
    ASSERT_TRUE(engine);
    ASSERT_GE(engine->RegisterGlobalFunction("int Count()", asFUNCTION(Count), asCALL_CDECL), 0);
    for (bool commit : {false, true}) {
        auto *module = engine->GetModule("candidate", asGM_ALWAYS_CREATE);
        ASSERT_NE(nullptr, module);
        ASSERT_GE(module->AddScriptSection("candidate.as", R"(
            int init = Count();
            namespace Demo {
                class Entry {
                    Entry() { Count(); }
                    void RestoreState(int n) {}
                }
                class NoDefault {
                    NoDefault(int n) {}
                }
            }
        )"), 0);
        ASSERT_EQ(CKAS_OK, BML::CompileWithoutGlobals(*engine, [&] {
            return module->Build() >= 0 ? CKAS_OK : CKAS_COMPILEERROR;
        }));
        ASSERT_EQ(0, calls);
        EXPECT_EQ(nullptr, BML::FindCandidateType(module, "", "Entry"));
        auto *type = BML::FindCandidateType(module, "Demo", "Entry");
        ASSERT_NE(nullptr, type);
        EXPECT_TRUE(BML::HasPublicDefaultFactory(type));
        ASSERT_NE(nullptr, type->GetMethodByDecl("void RestoreState(int)"));
        auto *invalid = BML::FindCandidateType(module, "Demo", "NoDefault");
        ASSERT_NE(nullptr, invalid);
        EXPECT_FALSE(BML::HasPublicDefaultFactory(invalid));
        ASSERT_EQ(0, calls);
        if (commit) {
            ASSERT_GE(module->ResetGlobalVars(), 0);
            EXPECT_EQ(1, calls);
            auto *object = engine->CreateScriptObject(type);
            ASSERT_NE(nullptr, object);
            EXPECT_EQ(2, calls);
            engine->ReleaseScriptObject(object, type);
        }
        ASSERT_GE(engine->DiscardModule("candidate"), 0);
    }
}
} // namespace
