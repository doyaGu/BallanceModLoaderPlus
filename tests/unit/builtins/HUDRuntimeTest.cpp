#include <gtest/gtest.h>

#include "HUD/HUDRuntime.h"
#include "imgui_internal.h"

class HUDRuntimeTest : public ::testing::Test {
protected:
    void SetUp() override {
        ImGui::CreateContext();
        auto &io = ImGui::GetIO();
        io.IniFilename = nullptr;
        io.DisplaySize = ImVec2(800, 600);
        unsigned char *pixels;
        int width, height;
        io.Fonts->GetTexDataAsRGBA32(&pixels, &width, &height);

        auto sr = hud.m_Window.AddVStack("sr", AnchorPoint::BottomLeft);
        value = sr->AddChildNamed("value", "  00:00:00.000");
        hud.m_SRElement = sr;
        fps = hud.m_Window.AddText("fps", "FPS: 60", AnchorPoint::TopLeft);
        hud.m_FPSElement = fps;
        hud.m_FPSCounter = FpsCounter(1);
        hud.SetFPSUpdateFrequency(3);
    }

    void TearDown() override {
        ImGui::DestroyContext();
    }

    void Frame(float gameDeltaMs) {
        ImGui::NewFrame();
        hud.OnProcess(ImGui::GetIO().DeltaTime, gameDeltaMs);
        ImGui::Render();
    }

    HUD &Window() { return hud.m_Window; }
    HUDContainer &Timer() { return *HUDCast<HUDContainer>(hud.m_SRElement); }

    HUDRuntime hud;
    std::shared_ptr<HUDText> value;
    std::shared_ptr<HUDText> fps;
};

TEST_F(HUDRuntimeTest, SkipsHiddenRootsAndRendersImmediatelyWhenShown) {
    hud.ShowFPS(false);
    hud.ShowSRTimer(false);
    Frame(16);
    EXPECT_EQ(ImGui::FindWindowByName("HUD"), nullptr);
    EXPECT_EQ(ImGui::GetDrawData()->TotalIdxCount, 0);

    hud.ShowFPS(true);
    Frame(16);
    EXPECT_GT(ImGui::GetDrawData()->TotalIdxCount, 0);
    hud.ShowFPS(false);
    Frame(16);
    ASSERT_NE(ImGui::FindWindowByName("HUD"), nullptr);
    EXPECT_FALSE(ImGui::FindWindowByName("HUD")->Active);
}

TEST_F(HUDRuntimeTest, SkipsInactivePagesButKeepsUnpagedElements) {
    fps->SetPage("stats");
    Window().SetActivePage("game");
    hud.ShowSRTimer(false);
    Frame(16);
    EXPECT_EQ(ImGui::FindWindowByName("HUD"), nullptr);
    Window().SetActivePage("stats");
    Frame(16);
    EXPECT_GT(ImGui::GetDrawData()->TotalIdxCount, 0);
    Window().SetActivePage("game");
    hud.ShowSRTimer(true);
    Frame(16);
    EXPECT_GT(ImGui::GetDrawData()->TotalIdxCount, 0);
}

TEST_F(HUDRuntimeTest, HiddenTimerAdvancesChildAnimationAndFadeWithoutDrawing) {
    hud.ShowSRTimer(false);
    Timer().EnableFade(true).SetAlpha(1.0f).SetFadeTarget(0.5f).SetFadeSpeed(1.0f);
    value->AddAnimation(HUDAnimation(HUDAnimation::Alpha, 1.0f, 0.25f, 0.5f));
    ImGui::GetIO().DeltaTime = 0.25f;
    Frame(16);
    Frame(16);
    EXPECT_FALSE(value->HasActiveAnimations());
    EXPECT_FLOAT_EQ(value->GetLocalAlpha(), 0.25f);
    EXPECT_FLOAT_EQ(Timer().GetAlpha(), 0.5f);
    hud.ShowFPS(false);
    hud.ShowSRTimer(true);
    Frame(16);
    EXPECT_GT(ImGui::GetDrawData()->TotalIdxCount, 0);
}

TEST_F(HUDRuntimeTest, ShowsLatestHiddenFpsSampleBeforeNextSamplingInterval) {
    Frame(0);
    ASSERT_STREQ("FPS: 60", fps->GetText());
    hud.ShowFPS(false);
    ImGui::GetIO().DeltaTime = 1.0f / 32;
    Frame(0);
    Frame(0);
    ASSERT_STREQ("FPS: 60", fps->GetText());

    hud.ShowFPS(true);
    ImGui::GetIO().DeltaTime = 1.0f / 64;
    Frame(0);
    EXPECT_STREQ("FPS: 32", fps->GetText());
    Frame(0);
    Frame(0);
    EXPECT_STREQ("FPS: 64", fps->GetText());
}

TEST_F(HUDRuntimeTest, ShowsElapsedTimeOnFirstVisibleFrameWhilePaused) {
    hud.StartSRTimer();
    Frame(1000.0f);
    ASSERT_STREQ("  00:00:01.000", value->GetText());
    hud.ShowSRTimer(false);
    Frame(2000.0f);
    hud.PauseSRTimer();
    Frame(16.0f);

    hud.ShowSRTimer(true);
    Frame(16.0f);
    EXPECT_EQ(3000.0f, hud.GetSRTime());
    EXPECT_STREQ("  00:00:03.000", value->GetText());
    hud.StartSRTimer();
    Frame(16.0f);
    EXPECT_STREQ("  00:00:03.016", value->GetText());
}

TEST_F(HUDRuntimeTest, ResetWhileHiddenReplacesPreviousScore) {
    hud.StartSRTimer();
    Frame(1234.0f);
    hud.ShowSRTimer(false);
    hud.ResetSRTimer();
    Frame(16.0f);

    hud.ShowSRTimer(true);
    Frame(16.0f);
    EXPECT_EQ(0.0f, hud.GetSRTime());
    EXPECT_STREQ("  00:00:00.000", value->GetText());
}

TEST_F(HUDRuntimeTest, FirstShowAfterHiddenStartUsesUnroundedMilliseconds) {
    hud.ShowSRTimer(false);
    hud.StartSRTimer();
    Frame(1024.0f);
    Frame(0.99997f);
    hud.PauseSRTimer();

    hud.ShowSRTimer(true);
    Frame(16.0f);
    EXPECT_EQ(1025.0f, hud.GetSRTime());
    EXPECT_STREQ("  00:00:01.024", value->GetText());
}
