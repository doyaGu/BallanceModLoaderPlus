#ifndef BML_MOD_MENU_PLAYER_HOST_BRIDGE_H
#define BML_MOD_MENU_PLAYER_HOST_BRIDGE_H

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "Host/BallancePlayerHostApi.h"
#include "ModMenu/ModMenuPages.h"
#include "ModMenu/ModMenuSession.h"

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

class PlayerHostBridge final {
public:
    static constexpr const char *HostOwnerId = "@host.player";
    static constexpr const char *GraphicsPageId = "graphics";
    static constexpr const char *ActionsPageId = "actions";

    static constexpr std::uint64_t HostRegistration = 1;
    static constexpr std::uint64_t GraphicsPageGeneration = 1;
    static constexpr std::uint64_t ActionsPageGeneration = 2;

    PlayerHostBridge() = default;

    // Resolves BP_GetHostInterface from the current host executable (Player.exe).
    // Safe to call repeatedly; once connected it remains attached.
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

    [[nodiscard]] ModMenuOwner GetOwner() const;
    [[nodiscard]] std::string GetDisplayName() const;

    bool QueryRevisions(std::uint64_t &schemaRevision,
                        std::uint64_t &valueRevision,
                        std::uint64_t &pageRevision) const;

    [[nodiscard]] ModMenuDocument BuildDocument() const;
    [[nodiscard]] ModMenuPageCatalog GetPages() const;
    [[nodiscard]] std::optional<ModMenuPageInfo> FindPage(std::string_view id) const;
    [[nodiscard]] bool HasPage(const ModMenuPageKey &key) const;

    bool ApplyEdits(const ModMenuEditBatch &batch,
                    std::uint64_t &outValueRevision,
                    std::string &outError) const;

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
    [[nodiscard]] BP_RestartState QueryRestartState() const;

    [[nodiscard]] std::string GetConfigPath() const;

private:
    bool ResolveChoiceLabel(bp_uint32_t settingIndex, bp_int32_t intValue, std::string &outLabel) const;
    bool ResolveChoiceValue(bp_uint32_t settingIndex, std::string_view label, bp_int32_t &outValue) const;
    void ReloadModesForSelectedDriver(int preferredWidth, int preferredHeight, int preferredBpp);

    const BP_HostInterface *m_Host = nullptr;
    const BP_ConfigInterface *m_Config = nullptr;
    const BP_DisplayInterface *m_Display = nullptr;
    bool m_ProbedProcess = false;
    PlayerDisplayDraft m_DisplayDraft;
};

#endif // BML_MOD_MENU_PLAYER_HOST_BRIDGE_H
