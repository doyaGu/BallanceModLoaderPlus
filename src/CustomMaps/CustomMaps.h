#ifndef BML_CUSTOMMAPS_H
#define BML_CUSTOMMAPS_H

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "BML/Behavior.hpp"
#include "CustomMaps/CustomMapLoad.h"
#include "CustomMaps/MapMenu.h"
#include "CustomMaps/MapStaging.h"

class CK2dEntity;
class CKBehavior;
class CKContext;
class CKDataArray;
class ModContext;
class Config;
class Logger;
class Property;
struct BML_DataShare;

namespace CustomMap {
class LevelLoader;
class MapCommand;
}

class CustomMaps {
public:
    CustomMaps();
    ~CustomMaps();

    CustomMaps(const CustomMaps &) = delete;
    CustomMaps &operator=(const CustomMaps &) = delete;

    void InitConfig(Config &config);
    void ApplyConfig();
    bool OnModifyConfig(const char *category, const char *key, Property *property);

    void OnLoad(ModContext &bml, Logger &logger, const std::string &gameDirectory,
                const std::string &loaderDirectory, const std::string &tempDirectory);
    bool OnUnload();
    void OnLoadObject(const char *filename);
    void OnLoadScript(CKBehavior *script);
    void OnTick();
    void OnUiDraw();
    void OnPostStartMenu();
    void OnStartLevel();
    void OnExitGame();

    std::optional<CustomMapLoad::ObjectLoadTicket> ClaimObjectLoad(
        const CKBehavior &node, std::string_view filename);
    void CompleteObjectLoad(std::uint64_t attempt, bool loaded) noexcept;

    bool Open();
    bool Close();
    bool LoadFromCommand(std::string_view relativePath, std::string &error);
    std::vector<std::string> ListMaps(std::string_view fragment, std::string &error) const;

private:
    enum class LoadOrigin {
        Menu,
        Command,
    };

    struct LoadAttempt;
    bool LoadMap(const std::string &path);
    bool BeginLoad(const std::string &path, LoadOrigin origin, std::string &error);
    bool IsRuntimeReady() const;
    void BindMenuEntry();
    bool PublishLoadName(const std::string &path);
    void PollLoadResult();
    void TryCompleteLoad();
    void CompleteLoadSuccess();
    void CompleteLoadFailure(const char *reason);
    BML::Behavior::Result<void> RollbackLoad();
    void ReactivateStartMenu();
    void InstallLevelLoader();
    void RefreshLevelLoader();
    bool ResetLevelLoader();
    void ClearLoadMetadata();
    void ReleaseDataShare();
    bool ResetScriptBindings();

    ModContext *m_BML = nullptr;
    CKContext *m_CKContext = nullptr;
    Logger *m_Logger = nullptr;
    BML_DataShare *m_DataShare = nullptr;
    std::string m_MapsDirectory;
    std::unique_ptr<LoadAttempt> m_LoadAttempt;
    std::uint64_t m_NextLoadAttempt = 1;

    MapMenu m_Menu;
    CustomMap::MapStaging m_Staging;
    BML::Behavior::Session m_Behavior;
    std::unique_ptr<CustomMap::MapCommand> m_Command;
    std::unique_ptr<CustomMap::LevelLoader> m_LevelLoader;

    Property *m_LevelNumber = nullptr;
    Property *m_ShowTooltip = nullptr;
    Property *m_MaxDepth = nullptr;

    CK2dEntity *m_LevelButton = nullptr;
    CKBehavior *m_ExitStart = nullptr;
    CKDataArray *m_CurrentLevel = nullptr;
};

#endif // BML_CUSTOMMAPS_H
