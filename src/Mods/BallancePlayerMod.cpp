#include "Mods/BallancePlayerMod.h"

#include <string>
#include <vector>

#include "BML/Bui.h"
#include "Loader/ModContext.h"

namespace {
    void CenterNextButton(Bui::ButtonType type) {
        const float buttonWidth = Bui::GetButtonSize(type).x;
        const float avail = ImGui::GetContentRegionAvail().x;
        if (avail > buttonWidth)
            ImGui::SetCursorPosX(ImGui::GetCursorPosX() + (avail - buttonWidth) * 0.5f);
    }
} // namespace

bool BallancePlayerMod::IsHostAvailable() {
    return BallancePlayerBridge::IsProcessHostAvailable();
}

BallancePlayerMod::BallancePlayerMod(ModContext *context)
    : IMod(context),
      m_RuntimeContext(context),
      m_Bridge(std::make_shared<BallancePlayerBridge>()),
      m_GraphicsPage(*m_Bridge),
      m_ActionsPage(*m_Bridge) {
    (void) m_Bridge->ConnectProcessHost();
    RefreshHostMetadata();
}

const char *BallancePlayerMod::GetDescription() {
    if (m_Bridge && m_Bridge->IsAvailable())
        m_Description = m_Bridge->BuildDescription();
    return m_Description.c_str();
}

void BallancePlayerMod::RefreshHostMetadata() {
    if (!m_Bridge || !m_Bridge->IsAvailable())
        return;

    const std::string name = m_Bridge->GetDisplayName();
    if (!name.empty())
        m_Name = name;
    const std::string author = m_Bridge->GetAuthor();
    if (!author.empty())
        m_Author = author;
    const std::string version = m_Bridge->GetVersionString();
    if (!version.empty())
        m_Version = version;
    m_Description = m_Bridge->BuildDescription();
}

void BallancePlayerMod::OnLoad() {
    if (!m_Bridge->ConnectProcessHost())
        return;

    RefreshHostMetadata();

    if (m_RuntimeContext)
        (void) m_RuntimeContext->GetModMenuSettings().Register(GetID(), m_Bridge);

    if (m_Bridge->HasDisplay()) {
        const int status = m_GraphicsPage.Register(GetID());
        if (status != BML_OK && GetLogger())
            GetLogger()->Warn("Failed to register Ballance Player Graphics page (%d).", status);
    }

    const int status = m_ActionsPage.Register(GetID());
    if (status != BML_OK && GetLogger())
        GetLogger()->Warn("Failed to register Ballance Player Actions page (%d).", status);
}

void BallancePlayerMod::OnUnload() {
    (void) m_ActionsPage.Unregister();
    (void) m_GraphicsPage.Unregister();
    if (m_RuntimeContext)
        (void) m_RuntimeContext->GetModMenuSettings().Unregister(GetID());
    if (m_Bridge)
        m_Bridge->Detach();
}

BallancePlayerMod::GraphicsPage::GraphicsPage(BallancePlayerBridge &bridge)
    : Page("graphics",
           "Graphics",
           "Configure render driver, resolution, color depth, and fullscreen mode."),
      m_Bridge(bridge) {}

void BallancePlayerMod::GraphicsPage::OnEnter(BML::ModMenu::PageEnterReason) {
    m_Bridge.EnterGraphicsPage();
}

BML::ModMenu::PageAction BallancePlayerMod::GraphicsPage::OnFrame() {
    m_Bridge.SynchronizeGraphicsDraft();
    const PlayerDisplayDraft &draft = m_Bridge.GetDisplayDraft();

    Bui::Title("Player Graphics", 0.13f, 1.5f,
               draft.dirty ? IM_COL32(255, 255, 128, 255) : IM_COL32_WHITE);

    const float textWidth = ImGui::GetContentRegionAvail().x;

    // Driver selector
    if (!draft.drivers.empty()) {
        std::vector<const char *> driverLabels;
        driverLabels.reserve(draft.drivers.size());
        for (const auto &d : draft.drivers)
            driverLabels.push_back(d.label.c_str());

        int selectedDriver = draft.selectedDriverPos;
        CenterNextButton(Bui::BUTTON_OPTION);
        if (Bui::RadioButton("Render Driver", &selectedDriver,
                             driverLabels.data(), static_cast<int>(driverLabels.size()))) {
            m_Bridge.SelectGraphicsDriver(selectedDriver);
        }
    } else {
        Bui::WrappedText("No render drivers reported by Player.", textWidth);
    }

    ImGui::Spacing();

    // Resolution & BPP selector (filtered for selected driver)
    if (!draft.modes.empty()) {
        std::vector<const char *> modeLabels;
        modeLabels.reserve(draft.modes.size());
        for (const auto &m : draft.modes)
            modeLabels.push_back(m.label.c_str());

        int selectedMode = draft.selectedModePos;
        CenterNextButton(Bui::BUTTON_OPTION);
        if (Bui::RadioButton("Resolution", &selectedMode,
                             modeLabels.data(), static_cast<int>(modeLabels.size()))) {
            m_Bridge.SelectGraphicsMode(selectedMode);
        }
    } else {
        Bui::WrappedText("No display modes available for this driver.", textWidth);
    }

    ImGui::Spacing();

    // Fullscreen toggle
    bool fullscreen = draft.fullscreen;
    CenterNextButton(Bui::BUTTON_OPTION);
    if (Bui::YesNoButton("Fullscreen", &fullscreen))
        m_Bridge.SetGraphicsFullscreen(fullscreen);

    ImGui::Spacing();
    ImGui::Spacing();

    // Apply & Revert buttons
    const float smallWidth = Bui::GetButtonSize(Bui::BUTTON_SMALL).x;
    const float gap = ImGui::GetStyle().ItemSpacing.x * 2.0f;
    const float totalButtons = smallWidth * 2.0f + gap;
    const float avail = ImGui::GetContentRegionAvail().x;
    if (avail > totalButtons)
        ImGui::SetCursorPosX(ImGui::GetCursorPosX() + (avail - totalButtons) * 0.5f);

    ImGui::BeginDisabled(!draft.dirty);
    if (Bui::SmallButton("Apply"))
        (void) m_Bridge.ApplyGraphicsDraft();
    ImGui::EndDisabled();

    ImGui::SameLine(0.0f, gap);
    ImGui::BeginDisabled(!draft.dirty);
    if (Bui::SmallButton("Revert"))
        m_Bridge.RevertGraphicsDraft();
    ImGui::EndDisabled();

    ImGui::Spacing();
    if (!draft.errorMessage.empty()) {
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.0f, 0.45f, 0.35f, 1.0f));
        Bui::WrappedText(draft.errorMessage.c_str(), textWidth);
        ImGui::PopStyleColor();
    } else if (!draft.statusMessage.empty()) {
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.0f, 1.0f, 0.72f, 1.0f));
        Bui::WrappedText(draft.statusMessage.c_str(), textWidth);
        ImGui::PopStyleColor();
    } else if (draft.restartRequired) {
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.0f, 0.85f, 0.45f, 1.0f));
        Bui::WrappedText("Restart Ballance Player to apply pending driver or color depth changes.", textWidth);
        ImGui::PopStyleColor();
    }

    return BML::ModMenu::PageAction::None();
}

void BallancePlayerMod::GraphicsPage::OnLeave(BML::ModMenu::PageLeaveReason) {
    m_Bridge.RevertGraphicsDraft();
}

BallancePlayerMod::ActionsPage::ActionsPage(BallancePlayerBridge &bridge)
    : Page("actions",
           "Player Actions",
           "Center window, reset Player.ini defaults, or restart Ballance Player."),
      m_Bridge(bridge) {}

void BallancePlayerMod::ActionsPage::OnEnter(BML::ModMenu::PageEnterReason) {
    m_ActionMessage.clear();
    m_ActionError = false;
    m_ConfirmReset = false;
    m_ConfirmRestart = false;
}

BML::ModMenu::PageAction BallancePlayerMod::ActionsPage::OnFrame() {
    Bui::Title("Player Actions");

    const float textWidth = ImGui::GetContentRegionAvail().x;
    const BP_RestartState restartState = m_Bridge.QueryRestartState();

    // Center Window
    CenterNextButton(Bui::BUTTON_MAIN);
    if (Bui::MainButton("Center Window")) {
        m_ConfirmReset = false;
        m_ConfirmRestart = false;
        m_ActionError = !m_Bridge.CenterWindow(m_ActionMessage);
    }

    ImGui::Spacing();

    // Reset Defaults (2-step confirmation)
    CenterNextButton(Bui::BUTTON_MAIN);
    if (!m_ConfirmReset) {
        if (Bui::MainButton("Reset Player Defaults")) {
            m_ConfirmReset = true;
            m_ConfirmRestart = false;
            m_ActionError = false;
            m_ActionMessage = "Click again to confirm resetting Player.ini to defaults.";
        }
    } else {
        if (Bui::MainButton("Confirm Reset Defaults")) {
            m_ConfirmReset = false;
            m_ActionError = !m_Bridge.ResetAllDefaults(m_ActionMessage);
        }
    }

    ImGui::Spacing();

    // Restart Player (if supported)
    if (restartState.RestartSupported != 0) {
        CenterNextButton(Bui::BUTTON_MAIN);
        ImGui::BeginDisabled(restartState.RestartScheduled != 0);
        if (!m_ConfirmRestart) {
            const char *label = restartState.RestartRequired != 0
                ? "Restart Player (Pending Changes)"
                : "Restart Player";
            if (Bui::MainButton(label)) {
                m_ConfirmRestart = true;
                m_ConfirmReset = false;
                m_ActionError = false;
                m_ActionMessage = "Click again to close and relaunch Ballance Player.";
            }
        } else {
            if (Bui::MainButton("Confirm Restart Player")) {
                m_ConfirmRestart = false;
                m_ActionError = !m_Bridge.RequestRestart(m_ActionMessage);
            }
        }
        ImGui::EndDisabled();
    }

    ImGui::Spacing();
    if (restartState.RestartRequired != 0 && m_ActionMessage.empty()) {
        std::string info = std::to_string(restartState.PendingSettingCount) +
                           " Player setting change(s) require a restart to take effect.";
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.0f, 0.85f, 0.45f, 1.0f));
        Bui::WrappedText(info.c_str(), textWidth);
        ImGui::PopStyleColor();
    } else if (!m_ActionMessage.empty()) {
        ImGui::PushStyleColor(ImGuiCol_Text,
                              m_ActionError ? ImVec4(1.0f, 0.45f, 0.35f, 1.0f)
                                            : ImVec4(1.0f, 1.0f, 0.72f, 1.0f));
        Bui::WrappedText(m_ActionMessage.c_str(), textWidth);
        ImGui::PopStyleColor();
    }

    return BML::ModMenu::PageAction::None();
}

void BallancePlayerMod::ActionsPage::OnLeave(BML::ModMenu::PageLeaveReason) {
    m_ConfirmReset = false;
    m_ConfirmRestart = false;
}
