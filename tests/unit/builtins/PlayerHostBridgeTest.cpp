#define BALLANCE_PLAYER_HOST_EXPORTS
#include "Mods/BallancePlayerBridge.h"
#include "ModMenu/ModMenuSession.h"
#include "ModMenu/ModMenuSettings.h"

#include <cstring>
#include <memory>
#include <string>
#include <variant>
#include <vector>

#include <gtest/gtest.h>

namespace {
    struct MockHostState {
        std::uint64_t schemaRev = 1;
        std::uint64_t valueRev = 1;
        std::uint64_t displayRev = 1;

        bool verbose = false;
        bool borderless = false;
        int windowX = 100;
        int windowY = 200;
        int language = 1;
        bool skipOpening = false;
        bool unlockFramerate = false;
        bool unlockWidescreen = false;
        bool cliOverriddenBorderless = true;

        bp_uint32_t fieldMask = 0;
        int liveWidth = 0;
        bool pending = false;
        int activeDriver = 0;
        int persistentDriver = 0;
        int width = 1024;
        int height = 768;
        int bpp = 32;
        bool fullscreen = false;
        bool restartScheduled = false;
        bp_uint32_t lastRestartFlags = 0;
        bp_uint64_t lastExpectedValueRev = 999;
        bp_int32_t lastDisplayApplyStatus = BP_OK;
        std::string lastDisplayApplyMessage;
    };

    MockHostState *g_State = nullptr;

    bp_int32_t BP_CDECL MockGetHostInfo(BP_HostInfo *outInfo) {
        if (!outInfo || outInfo->StructSize < BP_HOST_INFO_1_0_SIZE)
            return BP_ERROR_INVALID_ARGUMENT;
        outInfo->HostName = "BallancePlayer";
        outInfo->VersionString = "1.0.0.0";
        outInfo->Author = "doyaGu";
        outInfo->Description = "Test player host";
        outInfo->VersionMajor = 1;
        outInfo->VersionMinor = 0;
        outInfo->VersionPatch = 0;
        outInfo->VersionTweak = 0;
        outInfo->Capabilities = BP_HOST_CAP_CONFIG | BP_HOST_CAP_DISPLAY | BP_HOST_CAP_RESTART;
        outInfo->MainThreadId = 1;
        outInfo->MainWindowHandle = nullptr;
        outInfo->RenderWindowHandle = nullptr;
        return BP_OK;
    }

    bp_int32_t BP_CDECL MockGetPath(BP_PathKind kind, char *buffer, size_t capacity, size_t *outLen) {
        if (kind != BP_PATH_CONFIG)
            return BP_ERROR_NOT_FOUND;
        const std::string path = "C:\\Ballance\\Bin\\Player.ini";
        if (!buffer) {
            if (capacity > 0 || !outLen)
                return BP_ERROR_INVALID_ARGUMENT;
            *outLen = path.size();
            return BP_OK;
        }
        if (outLen)
            *outLen = path.size();
        if (capacity <= path.size())
            return BP_ERROR_BUFFER_TOO_SMALL;
        std::memcpy(buffer, path.c_str(), path.size() + 1);
        return BP_OK;
    }

    bp_int32_t BP_CDECL MockGetRestartState(BP_RestartState *outState) {
        if (!outState || outState->StructSize < BP_RESTART_STATE_1_0_SIZE)
            return BP_ERROR_INVALID_ARGUMENT;
        bp_uint32_t pending = 0;
        if (g_State->language != 1) ++pending;
        if (g_State->skipOpening) ++pending;
        if (g_State->persistentDriver != g_State->activeDriver) ++pending;
        outState->RestartSupported = 1;
        outState->RestartRequired = pending > 0 ? 1 : 0;
        outState->RestartScheduled = g_State->restartScheduled ? 1 : 0;
        outState->PendingSettingCount = pending;
        return BP_OK;
    }

    bp_int32_t BP_CDECL MockRequestRestart(const BP_RestartRequest *request) {
        if (!request || request->StructSize < BP_RESTART_REQUEST_1_0_SIZE)
            return BP_ERROR_INVALID_ARGUMENT;
        if (g_State->restartScheduled)
            return BP_ERROR_BUSY;
        g_State->restartScheduled = true;
        g_State->lastRestartFlags = request->Flags;
        return BP_OK;
    }

    bp_int32_t BP_CDECL MockGetRevisions(BP_ConfigRevisions *out) {
        out->SchemaRevision = g_State->schemaRev;
        out->ValueRevision = g_State->valueRev;
        return BP_OK;
    }

    bp_int32_t BP_CDECL MockGetCategoryCount(bp_uint32_t *outCount) {
        *outCount = 4;
        return BP_OK;
    }

    bp_int32_t BP_CDECL MockGetCategoryInfo(bp_uint32_t idx, BP_CategoryInfo *out) {
        static const char *ids[] = {"Startup", "Graphics", "Window", "Game"};
        if (idx >= 4)
            return BP_ERROR_NOT_FOUND;
        out->CategoryIndex = idx;
        out->Id = ids[idx];
        out->Label = ids[idx];
        out->Description = ids[idx];
        out->SettingCount = 1;
        return BP_OK;
    }

    bp_int32_t BP_CDECL MockGetSettingCount(bp_uint32_t *outCount) {
        *outCount = 8;
        return BP_OK;
    }

    bp_int32_t BP_CDECL MockGetSettingSchema(bp_uint32_t idx, BP_SettingSchema *out) {
        std::memset(out, 0, sizeof(*out));
        out->StructSize = sizeof(*out);
        out->SettingIndex = idx;
        switch (idx) {
        case 0:
            out->CategoryIndex = 0; out->Section = "Startup"; out->Key = "Verbose"; out->Label = "Verbose";
            out->Description = "Verbose log"; out->Type = BP_VALUE_BOOL; out->Flags = BP_SETTING_LIVE_APPLY;
            return BP_OK;
        case 1:
            out->CategoryIndex = 2; out->Section = "Window"; out->Key = "Borderless"; out->Label = "Borderless";
            out->Description = "Borderless window"; out->Type = BP_VALUE_BOOL; out->Flags = BP_SETTING_LIVE_APPLY;
            return BP_OK;
        case 2:
            out->CategoryIndex = 2; out->Section = "Window"; out->Key = "X"; out->Label = "Window X";
            out->Description = "Pos X"; out->Type = BP_VALUE_INT; out->Semantic = BP_SEMANTIC_WINDOW_COORD;
            return BP_OK;
        case 3:
            out->CategoryIndex = 2; out->Section = "Window"; out->Key = "Y"; out->Label = "Window Y";
            out->Description = "Pos Y"; out->Type = BP_VALUE_INT; out->Semantic = BP_SEMANTIC_WINDOW_COORD;
            return BP_OK;
        case 4:
            out->CategoryIndex = 3; out->Section = "Game"; out->Key = "Language"; out->Label = "Language";
            out->Description = "Game lang"; out->Type = BP_VALUE_INT; out->Semantic = BP_SEMANTIC_CHOICE;
            out->Flags = BP_SETTING_REQUIRES_RESTART; out->ChoiceCount = 2;
            return BP_OK;
        case 5:
            out->CategoryIndex = 3; out->Section = "Game"; out->Key = "SkipOpening"; out->Label = "Skip Opening";
            out->Description = "Skip intro"; out->Type = BP_VALUE_BOOL; out->Flags = BP_SETTING_REQUIRES_RESTART;
            return BP_OK;
        case 6:
            out->CategoryIndex = 3; out->Section = "Game"; out->Key = "UnlockFramerate"; out->Label = "Unlock Framerate";
            out->Description = "Unlock cap"; out->Type = BP_VALUE_BOOL; out->Flags = BP_SETTING_REQUIRES_RESTART;
            return BP_OK;
        case 7:
            out->CategoryIndex = 3; out->Section = "Game"; out->Key = "UnlockWidescreen"; out->Label = "Unlock Widescreen";
            out->Description = "Unlock 4:3"; out->Type = BP_VALUE_BOOL; out->Flags = BP_SETTING_REQUIRES_RESTART;
            return BP_OK;
        default:
            return BP_ERROR_NOT_FOUND;
        }
    }

    bp_int32_t BP_CDECL MockFindSetting(const char *section, const char *key, bp_uint32_t *outIdx) {
        if (!std::strcmp(section, "Graphics")) {
            const char *keys[] = {"Width", "Height", "BitsPerPixel", "FullScreen"};
            for (bp_uint32_t i = 0; i < 4; ++i) {
                if (!std::strcmp(key, keys[i])) {
                    *outIdx = 8 + i;
                    return BP_OK;
                }
            }
        }
        for (bp_uint32_t i = 0; i < 8; ++i) {
            BP_SettingSchema s{};
            s.StructSize = sizeof(s);
            MockGetSettingSchema(i, &s);
            if (std::strcmp(s.Section, section) == 0 && std::strcmp(s.Key, key) == 0) {
                *outIdx = i;
                return BP_OK;
            }
        }
        return BP_ERROR_NOT_FOUND;
    }

    bp_int32_t BP_CDECL MockGetChoiceInfo(bp_uint32_t settingIdx, bp_uint32_t choiceIdx, BP_SettingChoice *out) {
        if (settingIdx != 4)
            return BP_ERROR_NOT_FOUND;
        if (choiceIdx == 0) { out->Value = 0; out->Key = "de"; out->Label = "German"; return BP_OK; }
        if (choiceIdx == 1) { out->Value = 1; out->Key = "en"; out->Label = "English"; return BP_OK; }
        return BP_ERROR_NOT_FOUND;
    }

    bp_int32_t BP_CDECL MockGetSettingState(bp_uint32_t idx, BP_SettingState *out) {
        std::memset(out, 0, sizeof(*out));
        out->StructSize = sizeof(*out);
        switch (idx) {
        case 8: case 9: case 10:
            out->PersistentValue.Type = BP_VALUE_INT;
            out->PersistentValue.Data.IntValue = idx == 8 ? g_State->width : idx == 9 ? g_State->height : g_State->bpp;
            return BP_OK;
        case 11:
            out->PersistentValue.Type = BP_VALUE_BOOL;
            out->PersistentValue.Data.BoolValue = g_State->fullscreen;
            return BP_OK;
        case 0:
            out->RuntimeValue.Type = out->PersistentValue.Type = out->StartupValue.Type = BP_VALUE_BOOL;
            out->RuntimeValue.Data.BoolValue = out->PersistentValue.Data.BoolValue = g_State->verbose ? 1 : 0;
            return BP_OK;
        case 1:
            out->RuntimeValue.Type = out->PersistentValue.Type = out->StartupValue.Type = BP_VALUE_BOOL;
            out->PersistentValue.Data.BoolValue = g_State->borderless ? 1 : 0;
            out->RuntimeValue.Data.BoolValue = g_State->cliOverriddenBorderless ? 1 : out->PersistentValue.Data.BoolValue;
            if (g_State->cliOverriddenBorderless)
                out->StateFlags |= BP_SETTING_STATE_CLI_OVERRIDDEN;
            return BP_OK;
        case 2:
            out->RuntimeValue.Type = out->PersistentValue.Type = out->StartupValue.Type = BP_VALUE_INT;
            out->RuntimeValue.Data.IntValue = out->PersistentValue.Data.IntValue = g_State->windowX;
            return BP_OK;
        case 3:
            out->RuntimeValue.Type = out->PersistentValue.Type = out->StartupValue.Type = BP_VALUE_INT;
            out->RuntimeValue.Data.IntValue = out->PersistentValue.Data.IntValue = g_State->windowY;
            return BP_OK;
        case 4:
            out->RuntimeValue.Type = out->PersistentValue.Type = out->StartupValue.Type = BP_VALUE_INT;
            out->StartupValue.Data.IntValue = 1;
            out->RuntimeValue.Data.IntValue = 1;
            out->PersistentValue.Data.IntValue = g_State->language;
            if (g_State->language != 1)
                out->StateFlags |= BP_SETTING_STATE_RESTART_PENDING;
            return BP_OK;
        case 5:
            out->RuntimeValue.Type = out->PersistentValue.Type = out->StartupValue.Type = BP_VALUE_BOOL;
            out->PersistentValue.Data.BoolValue = g_State->skipOpening ? 1 : 0;
            if (g_State->skipOpening)
                out->StateFlags |= BP_SETTING_STATE_RESTART_PENDING;
            return BP_OK;
        case 6:
            out->RuntimeValue.Type = out->PersistentValue.Type = out->StartupValue.Type = BP_VALUE_BOOL;
            out->PersistentValue.Data.BoolValue = g_State->unlockFramerate ? 1 : 0;
            return BP_OK;
        case 7:
            out->RuntimeValue.Type = out->PersistentValue.Type = out->StartupValue.Type = BP_VALUE_BOOL;
            out->PersistentValue.Data.BoolValue = g_State->unlockWidescreen ? 1 : 0;
            return BP_OK;
        default:
            return BP_ERROR_NOT_FOUND;
        }
    }

    bp_int32_t BP_CDECL MockApplyEdits(const BP_ConfigApplyRequest *req, BP_ConfigApplyResult *res) {
        g_State->lastExpectedValueRev = req->ExpectedValueRevision;
        if (req->ExpectedSchemaRevision != 0 && req->ExpectedSchemaRevision != g_State->schemaRev)
            return BP_ERROR_CONFLICT;
        for (size_t i = 0; i < req->EditCount; ++i) {
            const BP_ConfigEdit &e = req->Edits[i];
            if (std::strcmp(e.Section, "Game") == 0 && std::strcmp(e.Key, "Language") == 0) {
                if (e.HasBaseValue && e.BaseValue.Data.IntValue != g_State->language)
                    return BP_ERROR_CONFLICT;
                g_State->language = e.NewValue.Data.IntValue;
            } else if (std::strcmp(e.Section, "Window") == 0 && std::strcmp(e.Key, "Borderless") == 0) {
                if (e.HasBaseValue && (e.BaseValue.Data.BoolValue != 0) != g_State->borderless)
                    return BP_ERROR_CONFLICT;
                g_State->borderless = (e.NewValue.Data.BoolValue != 0);
                g_State->cliOverriddenBorderless = false;
            } else if (std::strcmp(e.Section, "Window") == 0 && std::strcmp(e.Key, "X") == 0) {
                g_State->windowX = (e.NewValue.Data.IntValue == BP_WINDOW_COORD_AUTO) ? 448 : e.NewValue.Data.IntValue;
            } else if (std::strcmp(e.Section, "Window") == 0 && std::strcmp(e.Key, "Y") == 0) {
                g_State->windowY = (e.NewValue.Data.IntValue == BP_WINDOW_COORD_AUTO) ? 156 : e.NewValue.Data.IntValue;
            }
        }
        ++g_State->valueRev;
        if (res) {
            res->NewValueRevision = g_State->valueRev;
            res->SavedToDisk = 1;
            res->RestartRequired = (g_State->language != 1) ? 1 : 0;
        }
        return BP_OK;
    }

    bp_int32_t BP_CDECL MockSave(void) { return BP_OK; }

    bp_int32_t BP_CDECL MockResetDefaults(const char *section, bp_uint32_t flags, BP_ConfigApplyResult *res) {
        (void) section;
        (void) flags;
        g_State->borderless = false;
        g_State->language = 1;
        g_State->skipOpening = false;
        ++g_State->valueRev;
        if (res) {
            res->NewValueRevision = g_State->valueRev;
            res->SavedToDisk = 1;
        }
        return BP_OK;
    }

    bp_int32_t BP_CDECL MockGetDisplayRevision(bp_uint64_t *outRev) {
        *outRev = g_State->displayRev;
        return BP_OK;
    }

    bp_int32_t BP_CDECL MockGetDisplayState(BP_DisplayState *out) {
        std::memset(out, 0, sizeof(*out));
        out->StructSize = sizeof(*out);
        out->Revision = g_State->displayRev;
        out->Driver = g_State->activeDriver;
        out->PersistentDriver = g_State->persistentDriver;
        out->Width = g_State->liveWidth ? g_State->liveWidth : g_State->width;
        out->TransitionPending = g_State->pending;
        out->Height = g_State->height;
        out->Bpp = g_State->bpp;
        out->RefreshRate = 60;
        out->FullScreen = g_State->fullscreen ? 1 : 0;
        out->RenderFullScreen = g_State->fullscreen ? 1 : 0;
        out->LastApplyStatus = g_State->lastDisplayApplyStatus;
        std::strncpy(out->LastApplyMessage, g_State->lastDisplayApplyMessage.c_str(),
                     sizeof(out->LastApplyMessage) - 1);
        out->LastApplyMessageLength = g_State->lastDisplayApplyMessage.size();
        return BP_OK;
    }

    bp_int32_t BP_CDECL MockGetDriverCount(bp_uint32_t *outCount) {
        *outCount = 2;
        return BP_OK;
    }

    bp_int32_t BP_CDECL MockGetDriverInfo(bp_int32_t idx, BP_DriverInfo *out) {
        if (idx < 0 || idx >= 2)
            return BP_ERROR_NOT_FOUND;
        std::memset(out, 0, sizeof(*out));
        out->StructSize = sizeof(*out);
        out->DriverIndex = idx;
        const char *name = idx == 0 ? "Primary D3D" : "Secondary GPU";
        std::strncpy(out->Name, name, sizeof(out->Name) - 1);
        out->NameLength = std::strlen(name);
        return BP_OK;
    }

    bp_int32_t BP_CDECL MockGetDisplayModeCount(bp_int32_t driverIdx, BP_DisplayModeFilter, bp_uint32_t *outCount) {
        *outCount = (driverIdx == 0) ? 2u : 1u;
        return BP_OK;
    }

    bp_int32_t BP_CDECL MockGetDisplayModeInfo(bp_int32_t driverIdx, bp_uint32_t modeIdx,
                                               BP_DisplayModeFilter, BP_DisplayModeInfo *out) {
        std::memset(out, 0, sizeof(*out));
        out->StructSize = sizeof(*out);
        if (driverIdx == 0 && modeIdx == 0) {
            out->NativeModeIndex = 0; out->Width = 1024; out->Height = 768; out->Bpp = 32; out->RefreshRate = 60;
            return BP_OK;
        }
        if (driverIdx == 0 && modeIdx == 1) {
            out->NativeModeIndex = 1; out->Width = 1920; out->Height = 1080; out->Bpp = 32; out->RefreshRate = 144;
            out->Flags = BP_DISPLAY_MODE_WIDESCREEN | BP_DISPLAY_MODE_HIGH_RES;
            return BP_OK;
        }
        if (driverIdx == 1 && modeIdx == 0) {
            out->NativeModeIndex = 0; out->Width = 1280; out->Height = 720; out->Bpp = 32; out->RefreshRate = 60;
            out->Flags = BP_DISPLAY_MODE_WIDESCREEN;
            return BP_OK;
        }
        return BP_ERROR_NOT_FOUND;
    }

    bp_int32_t BP_CDECL MockApplyDisplay(const BP_DisplayApplyRequest *req, BP_DisplayApplyResult *res) {
        if (req->ExpectedRevision != g_State->displayRev)
            return BP_ERROR_CONFLICT;
        g_State->fieldMask = req->FieldMask;
        if (req->FieldMask & BP_DISPLAY_FIELD_DRIVER)
            g_State->persistentDriver = req->Driver;
        if (req->FieldMask & BP_DISPLAY_FIELD_MODE) {
            g_State->width = req->Width;
            g_State->height = req->Height;
            g_State->bpp = req->Bpp;
        }
        if (req->FieldMask & BP_DISPLAY_FIELD_FULLSCREEN)
            g_State->fullscreen = (req->FullScreen != 0);
        ++g_State->displayRev;
        ++g_State->valueRev;
        if (res) {
            res->NewDisplayRevision = g_State->displayRev;
            res->NewConfigRevision = g_State->valueRev;
            res->Deferred = 1;
            res->SavedToDisk = 1;
            res->RestartRequired = (g_State->persistentDriver != g_State->activeDriver) ? 1 : 0;
        }
        return BP_OK;
    }

    const BP_HostInterface kMockHost = {
        BP_IFACE_HEADER(BP_HostInterface, BP_HOST_INTERFACE_ID, 1, 0),
        MockGetHostInfo, MockGetPath, MockGetRestartState, MockRequestRestart,
    };

    const BP_ConfigInterface kMockConfig = {
        BP_IFACE_HEADER(BP_ConfigInterface, BP_CONFIG_INTERFACE_ID, 1, 0),
        MockGetRevisions, MockGetCategoryCount, MockGetCategoryInfo,
        MockGetSettingCount, MockGetSettingSchema, MockFindSetting,
        MockGetChoiceInfo, MockGetSettingState, MockApplyEdits,
        MockSave, MockResetDefaults,
    };

    const BP_DisplayInterface kMockDisplay = {
        BP_IFACE_HEADER(BP_DisplayInterface, BP_DISPLAY_INTERFACE_ID, 1, 0),
        MockGetDisplayRevision, MockGetDisplayState,
        MockGetDriverCount, MockGetDriverInfo,
        MockGetDisplayModeCount, MockGetDisplayModeInfo,
        MockApplyDisplay,
    };
} // namespace

// Resolve through the executable with names independent of the private header.
extern "C" __declspec(dllexport) bp_int32_t BP_CDECL BP_GetHostInterface(
    const char *id, bp_uint16_t major, const void **out) {
    if (major != 1)
        return BP_ERROR_VERSION_MISMATCH;
    if (!std::strcmp(id, "player.host"))
        *out = &kMockHost;
    else if (!std::strcmp(id, "player.config"))
        *out = &kMockConfig;
    else if (!std::strcmp(id, "player.display"))
        *out = &kMockDisplay;
    else
        return BP_ERROR_NOT_FOUND;
    return BP_OK;
}

TEST(PlayerHostBridgeTest, DiscoversReleasedPlayerInterfaces) {
    BallancePlayerBridge bridge;
    ASSERT_TRUE(bridge.ConnectProcessHost());
    EXPECT_TRUE(bridge.HasDisplay());
}

TEST(PlayerHostBridgeTest, GracefulDegradationWithoutHost) {
    BallancePlayerBridge bridge;
    EXPECT_FALSE(bridge.IsAvailable());
    EXPECT_FALSE(bridge.HasDisplay());
    ModMenuSettingsSnapshot snapshot;
    EXPECT_FALSE(bridge.BuildSettings({"BallancePlayer", 1, 0}, snapshot));
}

TEST(PlayerHostBridgeTest, BuildsSettingsSnapshotEnrichesNotesAndAppliesChoiceEdits) {
    MockHostState state;
    g_State = &state;

    auto bridge = std::make_shared<BallancePlayerBridge>();
    bridge->AttachInterfaces(&kMockHost, &kMockConfig, &kMockDisplay);
    ASSERT_TRUE(bridge->IsAvailable());
    ASSERT_TRUE(bridge->HasDisplay());
    EXPECT_EQ(bridge->GetDisplayName(), "Ballance Player");
    EXPECT_NE(bridge->BuildDescription().find("Player.ini"), std::string::npos);

    ModMenuSettings registry;
    ASSERT_TRUE(registry.Register("BallancePlayer", bridge));
    const auto lookup = registry.Find("BallancePlayer");
    ASSERT_TRUE(lookup);

    const ModMenuOwner owner{"BallancePlayer", 2, 0};
    ModMenuSettingsSnapshot snapshot;
    ASSERT_TRUE(lookup.provider->BuildSettings(owner, snapshot));

    // Graphics category is omitted when Display is available (served via Graphics ModMenuPage).
    ASSERT_EQ(snapshot.categories.size(), 3u);
    EXPECT_EQ(snapshot.categories[0].key.id, "Startup");
    EXPECT_EQ(snapshot.categories[1].key.id, "Window");
    EXPECT_EQ(snapshot.categories[2].key.id, "Game");

    EXPECT_NE(snapshot.categories[1].settings[0].description.find("CLI overridden"), std::string::npos);

    const auto &gameCat = snapshot.categories[2];
    EXPECT_EQ(gameCat.settings[0].editor, BML_CONFIG_EDITOR_CHOICE);
    EXPECT_EQ(std::get<std::string>(gameCat.settings[0].value), "English");
    EXPECT_NE(gameCat.settings[2].description.find("BML's Graphics"), std::string::npos);
    EXPECT_NE(gameCat.settings[3].description.find("WidescreenFix"), std::string::npos);

    // Build a ModMenuDocument the same way ModMenuModel does and drive ModMenuSession!
    ModMenuDocument doc;
    doc.owner = owner;
    doc.name = bridge->GetDisplayName();
    doc.schemaRevision = snapshot.schemaRevision;
    doc.valueRevision = snapshot.valueRevision;
    for (ModMenuCategoryDocument &cat : snapshot.categories)
        doc.detailsActions.emplace_back(std::move(cat));

    ModMenuSession session;
    ASSERT_TRUE(session.SelectMod(owner));
    ASSERT_TRUE(session.Reconcile(doc));
    ASSERT_EQ(session.Edit({owner, "Game", "Language"}, std::string("German")),
              ModMenuEditResult::Changed);

    // Simulate external WM_MOVE bumping valueRev before saving Language
    state.windowX = 500;
    ++state.valueRev;

    auto prepared = session.PrepareEdits();
    ASSERT_TRUE(prepared.has_value());
    const ModMenuSettingsApplyResult applyRes = lookup.provider->ApplyEdits(prepared->GetBatch());
    ASSERT_TRUE(applyRes.ok) << applyRes.error;
    EXPECT_EQ(state.lastExpectedValueRev, 0u); // Must use per-edit BaseValue CAS, not global valueRev
    EXPECT_EQ(state.language, 0);
    EXPECT_TRUE(bridge->IsRestartRequired());

    ModMenuSettingsSnapshot postSnapshot;
    ASSERT_TRUE(lookup.provider->BuildSettings(owner, postSnapshot));
    EXPECT_NE(postSnapshot.diagnostic.find("Restart Ballance Player"), std::string::npos);
}

TEST(PlayerHostBridgeTest, CustomWindowAndSavedModeSurviveFullscreenOnlyEdit) {
    MockHostState state;
    g_State = &state;
    state.width = 1377;
    state.liveWidth = 1024;
    BallancePlayerBridge bridge;
    bridge.AttachInterfaces(&kMockHost, &kMockConfig, &kMockDisplay);
    bridge.EnterGraphicsPage();
    const auto &draft = bridge.GetDisplayDraft();
    ASSERT_EQ(draft.modes.at(draft.selectedModePos).width, 1377);
    bridge.SetGraphicsFullscreen(true);
    ASSERT_TRUE(bridge.ApplyGraphicsDraft());
    EXPECT_EQ(state.fieldMask, BP_DISPLAY_FIELD_FULLSCREEN);
    EXPECT_EQ(state.width, 1377);
    EXPECT_TRUE(state.fullscreen);
}

TEST(PlayerHostBridgeTest, DirtyGraphicsDraftCannotOverwriteANewerRevision) {
    MockHostState state;
    g_State = &state;
    BallancePlayerBridge bridge;
    bridge.AttachInterfaces(&kMockHost, &kMockConfig, &kMockDisplay);
    bridge.EnterGraphicsPage();
    bridge.SelectGraphicsMode(1);
    ++state.displayRev;
    state.pending = true;
    bridge.SynchronizeGraphicsDraft();
    EXPECT_FALSE(bridge.ApplyGraphicsDraft());
    state.pending = false;
    ++state.displayRev;
    bridge.SynchronizeGraphicsDraft();
    EXPECT_FALSE(bridge.ApplyGraphicsDraft());
    EXPECT_TRUE(bridge.GetDisplayDraft().dirty);
    EXPECT_FALSE(bridge.GetDisplayDraft().errorMessage.empty());
    EXPECT_EQ(state.width, 1024);
    bridge.RevertGraphicsDraft();
    bridge.SelectGraphicsMode(1);
    ASSERT_TRUE(bridge.ApplyGraphicsDraft());
    EXPECT_EQ(state.fieldMask, BP_DISPLAY_FIELD_MODE);
    EXPECT_EQ(state.width, 1920);
}

TEST(PlayerHostBridgeTest, GraphicsDraftWorkflowAndActions) {
    MockHostState state;
    g_State = &state;

    BallancePlayerBridge bridge;
    bridge.AttachInterfaces(&kMockHost, &kMockConfig, &kMockDisplay);
    bridge.EnterGraphicsPage();

    ASSERT_EQ(bridge.GetDisplayDraft().drivers.size(), 2u);
    ASSERT_EQ(bridge.GetDisplayDraft().modes.size(), 2u);
    EXPECT_EQ(bridge.GetDisplayDraft().selectedModePos, 0);

    // Switch driver -> reloads mode list for driver 1
    bridge.SelectGraphicsDriver(1);
    ASSERT_EQ(bridge.GetDisplayDraft().modes.size(), 2u);
    EXPECT_FALSE(bridge.ApplyGraphicsDraft());
    EXPECT_EQ(state.fieldMask, 0u);
    bridge.SelectGraphicsMode(0);
    EXPECT_EQ(bridge.GetDisplayDraft().modes[0].width, 1280);
    EXPECT_TRUE(bridge.GetDisplayDraft().dirty);

    ASSERT_TRUE(bridge.ApplyGraphicsDraft());
    EXPECT_FALSE(bridge.GetDisplayDraft().dirty);
    EXPECT_EQ(state.persistentDriver, 1);
    EXPECT_EQ(state.width, 1280);
    EXPECT_TRUE(bridge.GetDisplayDraft().restartRequired);

    std::string msg;
    ASSERT_TRUE(bridge.CenterWindow(msg));
    EXPECT_EQ(state.windowX, 448);
    EXPECT_EQ(state.windowY, 156);

    ASSERT_TRUE(bridge.RequestRestart(msg));
    EXPECT_TRUE(state.restartScheduled);
    EXPECT_EQ(state.lastRestartFlags, BP_RESTART_DROP_RUNTIME_CLI_ARGS);
}

TEST(PlayerHostBridgeTest, OutOfSetPersistedChoiceCanBeRepairedAndDeferredApplyKeepsStatus) {
    MockHostState state;
    g_State = &state;
    state.language = 99; // Unrecognized persisted choice value in Player.ini

    auto bridge = std::make_shared<BallancePlayerBridge>();
    bridge->AttachInterfaces(&kMockHost, &kMockConfig, &kMockDisplay);
    ModMenuSettings registry;
    ASSERT_TRUE(registry.Register("BallancePlayer", bridge));
    const auto lookup = registry.Find("BallancePlayer");
    ASSERT_TRUE(lookup);

    const ModMenuOwner owner{"BallancePlayer", 2, 0};
    ModMenuSettingsSnapshot snapshot;
    ASSERT_TRUE(lookup.provider->BuildSettings(owner, snapshot));
    std::string baselineLabel;
    for (const auto &cat : snapshot.categories) {
        for (const auto &setting : cat.settings) {
            if (setting.key.property == "Language")
                baselineLabel = std::get<std::string>(setting.value);
        }
    }
    ASSERT_EQ(baselineLabel, "99");

    ModMenuDocument doc;
    doc.owner = owner;
    doc.name = bridge->GetDisplayName();
    doc.schemaRevision = snapshot.schemaRevision;
    doc.valueRevision = snapshot.valueRevision;
    for (ModMenuCategoryDocument &cat : snapshot.categories)
        doc.detailsActions.emplace_back(std::move(cat));

    ModMenuSession session;
    ASSERT_TRUE(session.SelectMod(owner));
    ASSERT_TRUE(session.Reconcile(doc));
    ASSERT_EQ(session.Edit({owner, "Game", "Language"}, std::string("German")),
              ModMenuEditResult::Changed);
    auto prepared = session.PrepareEdits();
    ASSERT_TRUE(prepared.has_value());
    const auto repaired = lookup.provider->ApplyEdits(prepared->GetBatch());
    EXPECT_TRUE(repaired.ok) << repaired.error;
    EXPECT_EQ(state.language, 0);

    // Deferred display completion bumping displayRev on the next frame must preserve statusMessage.
    bridge->EnterGraphicsPage();
    bridge->SetGraphicsFullscreen(true);
    ASSERT_TRUE(bridge->ApplyGraphicsDraft());
    ASSERT_FALSE(bridge->GetDisplayDraft().statusMessage.empty());
    state.pending = false;
    ++state.displayRev;
    bridge->SynchronizeGraphicsDraft();
    EXPECT_FALSE(bridge->GetDisplayDraft().statusMessage.empty());
}
