#ifndef BML_MODS_BALLANCE_PLAYER_BRIDGE_H
#define BML_MODS_BALLANCE_PLAYER_BRIDGE_H

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "Host/BallancePlayerHostApi.h"
#include "ModMenu/ModMenuSettings.h"

struct PlayerDisplayDriverOption {
    int driverIndex = 0;
    std::string label;
    std::string description;
};

struct PlayerDisplayModeOption {
    int nativeModeIndex = -1;
    int width = 0;
    int height = 0;
    int bpp = 0;
    int refreshRate = 0;
    std::uint32_t flags = 0;
    std::string label;
};

struct PlayerDisplayDraft {
    BP_DisplayState baseline{}; // Saved values and the revision at the start of editing.
    std::uint64_t observedRevision = 0;
    std::vector<PlayerDisplayDriverOption> drivers;
    std::vector<PlayerDisplayModeOption> modes;
    int selectedDriverPos = 0;
    int selectedModePos = 0;
    bool fullscreen = false;
    bool dirty = false;
    bool restartRequired = false;
    bool transitionPending = false;
    std::string statusMessage;
    std::string errorMessage;
};

class BallancePlayerBridge final : public IModMenuSettingsProvider {
public:
    static bool IsProcessHostAvailable();

    BallancePlayerBridge() = default;

    // Resolves BP_GetHostInterface from the current host executable (Player.exe).
    bool ConnectProcessHost();

    // Explicit injection for unit tests.
    void AttachInterfaces(const BP_HostInterface *host,
                          const BP_ConfigInterface *config,
                          const BP_DisplayInterface *display);
    void Detach();

    [[nodiscard]] bool IsAvailable() const;
    [[nodiscard]] bool HasDisplay() const;
    [[nodiscard]] bool IsRestartSupported() const;
    [[nodiscard]] bool IsRestartRequired() const;

    [[nodiscard]] std::string GetDisplayName() const;
    [[nodiscard]] std::string GetAuthor() const;
    [[nodiscard]] std::string GetVersionString() const;
    [[nodiscard]] std::string BuildDescription() const;
    [[nodiscard]] std::string GetConfigPath() const;
    [[nodiscard]] BP_RestartState QueryRestartState() const;

    // IModMenuSettingsProvider
    bool QueryRevisions(std::uint64_t &schemaRevision,
                        std::uint64_t &valueRevision) const override;
    bool BuildSettings(const ModMenuOwner &owner,
                       ModMenuSettingsSnapshot &outSnapshot) const override;
    ModMenuSettingsApplyResult ApplyEdits(const ModMenuEditBatch &batch) override;

    // Coupled Graphics page controller
    void EnterGraphicsPage();
    void SynchronizeGraphicsDraft();
    void SelectGraphicsDriver(int driverPos);
    void SelectGraphicsMode(int modePos);
    void SetGraphicsFullscreen(bool fullscreen);
    bool ApplyGraphicsDraft();
    void RevertGraphicsDraft();
    [[nodiscard]] const PlayerDisplayDraft &GetDisplayDraft() const { return m_DisplayDraft; }

    // Player Actions page controller
    bool CenterWindow(std::string &outMessage);
    bool ResetAllDefaults(std::string &outMessage);
    bool RequestRestart(std::string &outMessage);

private:
    bool ResolveChoiceLabel(bp_uint32_t settingIndex, bp_int32_t intValue, std::string &outLabel) const;
    bool ResolveChoiceValue(bp_uint32_t settingIndex, std::string_view label, bp_int32_t &outValue) const;
    void ReloadModesForSelectedDriver(int preferredWidth, int preferredHeight, int preferredBpp);

    const BP_HostInterface *m_Host = nullptr;
    const BP_ConfigInterface *m_Config = nullptr;
    const BP_DisplayInterface *m_Display = nullptr;
    PlayerDisplayDraft m_DisplayDraft;
};

#endif // BML_MODS_BALLANCE_PLAYER_BRIDGE_H
