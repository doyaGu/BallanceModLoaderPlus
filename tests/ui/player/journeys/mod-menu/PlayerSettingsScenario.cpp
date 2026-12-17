#include "player/UiTestFramework.h"

#include "imgui_test_engine/imgui_te_context.h"
#include "imgui_test_engine/imgui_te_engine.h"

namespace {

using namespace UiAutomation::Test;

bool HasRadioControl(ImGuiTestContext *ctx, const char *path) {
    while (ctx->ItemExists("**/PrevPage")) {
        ctx->ItemClick("**/PrevPage");
        ctx->Yield();
    }

    while (true) {
        if (ctx->ItemExists(path)) {
            const ImGuiTestItemInfo row = ctx->ItemInfo(path);
            return row.ID != 0 &&
                ctx->ItemInfo(ctx->GetID("##RadioNext", row.ID),
                              ImGuiTestOpFlags_NoError).ID != 0;
        }
        if (!ctx->ItemExists("**/NextPage"))
            return false;
        ctx->ItemClick("**/NextPage");
        ctx->Yield();
    }
}

bool CheckFitsChildWindow(ImGuiTestContext *ctx, const char *path) {
    const ImGuiTestItemInfo item = ctx->ItemInfo(path);
    if (item.ID == 0 || item.Window == nullptr)
        return false;
    if ((item.Window->Flags & ImGuiWindowFlags_ChildWindow) == 0)
        return false;
    return item.RectFull.Min.x >= item.Window->InnerRect.Min.x - 1.0f &&
           item.RectFull.Max.x <= item.Window->InnerRect.Max.x + 1.0f &&
           item.RectFull.Min.y >= item.Window->InnerRect.Min.y - 1.0f &&
           item.RectFull.Max.y <= item.Window->InnerRect.Max.y + 1.0f;
}

void RegisterPlayerSettingsScenario(ImGuiTestEngine *engine) {
    ImGuiTest *test = IM_REGISTER_TEST(engine, ScenarioCategory, "player_settings_host_menu");
    test->TestFunc = [](ImGuiTestContext *ctx) {
        IM_CHECK(ObserveModList(ctx));
        IM_CHECK(MenuPagesContain(ctx, {"Ballance Mod Loader", "Ballance Player", "New Ball Type"}));

        ctx->ItemClick("**/Ballance Player");
        IM_CHECK(WaitForItem(ctx, "**/Back"));
        IM_CHECK(MenuPagesContain(ctx, {"Startup", "Graphics", "Window", "Game", "Player Actions"}));

        // 1. Startup category: RadioButton + live toggle + save + restore
        IM_CHECK(OpenConfigCategory(ctx, "Startup", "**/Log Mode"));
        IM_CHECK(MenuPagesContain(ctx, {"Log Mode", "Verbose Logging", "Manual Setup Dialog"}));
        IM_CHECK(HasRadioControl(ctx, "**/Log Mode"));
        const bool verbose = ctx->ItemIsChecked("**/Verbose Logging");
        IM_CHECK(ToggleConfigBoolean(ctx, "**/Verbose Logging"));
        IM_CHECK(!ctx->ItemExists("**/Back"));
        ctx->ItemClick("**/Save");
        IM_CHECK(WaitForItem(ctx, "**/Back"));
        IM_CHECK(ToggleConfigBoolean(ctx, "**/Verbose Logging"));
        ctx->ItemClick("**/Save");
        IM_CHECK(WaitForItem(ctx, "**/Back"));
        IM_CHECK_EQ(ctx->ItemIsChecked("**/Verbose Logging"), verbose);
        ctx->ItemClick("**/Back");

        // 2. Window category: live toggle + save + restore
        IM_CHECK(OpenConfigCategory(ctx, "Window", "**/Render in Child Window"));
        IM_CHECK(MenuPagesContain(ctx, {"Render in Child Window", "Borderless Window",
                                        "Clip Cursor to Window", "Always Handle Input",
                                        "Window Position X", "Window Position Y"}));
        IM_CHECK(ToggleConfigBooleanOnAnyPage(ctx, "**/Always Handle Input"));
        ctx->ItemClick("**/Save");
        IM_CHECK(WaitForItem(ctx, "**/Back"));
        IM_CHECK(ToggleConfigBoolean(ctx, "**/Always Handle Input"));
        ctx->ItemClick("**/Save");
        IM_CHECK(WaitForItem(ctx, "**/Back"));
        ctx->ItemClick("**/Back");

        // 3. Game category: RadioButton check
        IM_CHECK(OpenConfigCategory(ctx, "Game", "**/Game Language"));
        IM_CHECK(MenuPagesContain(ctx, {"Game Language", "Skip Opening Animation",
                                        "Apply Script Hotfixes", "Unlock Framerate",
                                        "Unlock Widescreen", "Unlock High Resolution",
                                        "Debug Mode", "Rookie Mode"}));
        IM_CHECK(HasRadioControl(ctx, "**/Game Language"));
        ctx->ItemClick("**/Back");

        // 4. Graphics dedicated custom page: layout bounds + capture
        while (ctx->ItemExists("**/PrevPage")) {
            ctx->ItemClick("**/PrevPage");
            ctx->Yield();
        }
        IM_CHECK(WaitForItem(ctx, "**/Graphics"));
        ctx->ItemClick("**/Graphics");
        IM_CHECK(WaitForItem(ctx, "**/Render Driver"));
        IM_CHECK(WaitForItem(ctx, "**/Resolution"));
        IM_CHECK(WaitForItem(ctx, "**/Fullscreen"));
        IM_CHECK(CheckFitsChildWindow(ctx, "**/Render Driver"));
        IM_CHECK(CheckFitsChildWindow(ctx, "**/Resolution"));
        IM_CHECK(CheckFitsChildWindow(ctx, "**/Fullscreen"));
        IM_CHECK(CaptureSurface(ctx, SurfaceCapture::ModMenu));
        ctx->ItemClick("**/Back");

        // 5. Player Actions dedicated custom page
        IM_CHECK(WaitForItem(ctx, "**/Back"));
        while (!ctx->ItemExists("**/Player Actions") && ctx->ItemExists("**/NextPage")) {
            ctx->ItemClick("**/NextPage");
            ctx->Yield();
        }
        IM_CHECK(WaitForItem(ctx, "**/Player Actions"));
        ctx->ItemClick("**/Player Actions");
        IM_CHECK(WaitForItem(ctx, "**/Center Window"));
        IM_CHECK(WaitForItem(ctx, "**/Reset Player Defaults"));
        IM_CHECK(CheckFitsChildWindow(ctx, "**/Center Window"));
        IM_CHECK(CheckFitsChildWindow(ctx, "**/Reset Player Defaults"));
        ctx->ItemClick("**/Back");

        // Return to Mod List and leave cleanly
        IM_CHECK(WaitForItem(ctx, "**/Back"));
        ctx->ItemClick("**/Back");
        IM_CHECK(WaitForItem(ctx, "**/Ballance Player"));
        IM_CHECK(LeaveModListForOptions(ctx));
    };
}

BML_REGISTER_UI_SCENARIO(PlayerSettings, "player-settings", "player_settings_host_menu", &RegisterPlayerSettingsScenario)

} // namespace
