#include "ModMenu/PlayerHostPages.h"

#include <string>
#include <vector>

#include "BML/Bui.h"
#include "ModMenu/PlayerHostBridge.h"

namespace {
    void CenterNextButton(Bui::ButtonType type) {
        const float buttonWidth = Bui::GetButtonSize(type).x;
        const float avail = ImGui::GetContentRegionAvail().x;
        if (avail > buttonWidth)
            ImGui::SetCursorPosX(ImGui::GetCursorPosX() + (avail - buttonWidth) * 0.5f);
    }
} // namespace

int PlayerHostPages::Enter(PlayerHostBridge &bridge, const ModMenuPageKey &key,
                           BML_ModMenuPageEnterReason reason) {
    (void) reason;
    if (!bridge.HasPage(key))
        return BML_ERROR_NOT_FOUND;

    if (key.id == PlayerHostBridge::GraphicsPageId) {
        bridge.EnterGraphicsPage();
        return BML_OK;
    }
    if (key.id == PlayerHostBridge::ActionsPageId) {
        m_ActionMessage.clear();
        m_ActionError = false;
        m_ConfirmReset = false;
        m_ConfirmRestart = false;
        return BML_OK;
    }
    return BML_ERROR_NOT_FOUND;
}

int PlayerHostPages::Draw(PlayerHostBridge &bridge, const ModMenuPageKey &key,
                          ModMenuPageNavigation &navigation) {
    if (!bridge.HasPage(key))
        return BML_ERROR_NOT_FOUND;

    if (key.id == PlayerHostBridge::GraphicsPageId)
        return DrawGraphics(bridge, navigation);
    if (key.id == PlayerHostBridge::ActionsPageId)
        return DrawActions(bridge, navigation);
    return BML_ERROR_NOT_FOUND;
}

int PlayerHostPages::Leave(PlayerHostBridge &bridge, const ModMenuPageKey &key,
                           BML_ModMenuPageLeaveReason reason) {
    (void) reason;
    if (key.id == PlayerHostBridge::GraphicsPageId)
        bridge.RevertGraphicsDraft();
    m_ConfirmReset = false;
    m_ConfirmRestart = false;
    return BML_OK;
}

int PlayerHostPages::DrawGraphics(PlayerHostBridge &bridge,
                                  ModMenuPageNavigation &navigation) {
    (void) navigation;
    bridge.SynchronizeGraphicsDraft();
    const PlayerDisplayDraft &draft = bridge.GetDisplayDraft();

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
            bridge.SelectGraphicsDriver(selectedDriver);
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
            bridge.SelectGraphicsMode(selectedMode);
        }
    } else {
        Bui::WrappedText("No display modes available for this driver.", textWidth);
    }

    ImGui::Spacing();

    // Fullscreen toggle
    bool fullscreen = draft.fullscreen;
    CenterNextButton(Bui::BUTTON_OPTION);
    if (Bui::YesNoButton("Fullscreen", &fullscreen))
        bridge.SetGraphicsFullscreen(fullscreen);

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
        (void) bridge.ApplyGraphicsDraft();
    ImGui::EndDisabled();

    ImGui::SameLine(0.0f, gap);
    ImGui::BeginDisabled(!draft.dirty);
    if (Bui::SmallButton("Revert"))
        bridge.RevertGraphicsDraft();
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

    return BML_OK;
}

int PlayerHostPages::DrawActions(PlayerHostBridge &bridge,
                                 ModMenuPageNavigation &navigation) {
    (void) navigation;
    Bui::Title("Player Actions");

    const float textWidth = ImGui::GetContentRegionAvail().x;
    const BP_RestartState restartState = bridge.QueryRestartState();

    // Center Window
    CenterNextButton(Bui::BUTTON_MAIN);
    if (Bui::MainButton("Center Window")) {
        m_ConfirmReset = false;
        m_ConfirmRestart = false;
        m_ActionError = !bridge.CenterWindow(m_ActionMessage);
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
            m_ActionError = !bridge.ResetAllDefaults(m_ActionMessage);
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
                m_ActionError = !bridge.RequestRestart(m_ActionMessage);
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

    return BML_OK;
}
