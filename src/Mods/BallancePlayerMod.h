#ifndef BML_MODS_BALLANCE_PLAYER_MOD_H
#define BML_MODS_BALLANCE_PLAYER_MOD_H

#include <memory>
#include <string>

#include "BML/IMod.h"
#include "BML/ModMenu.hpp"
#include "BML/Version.h"
#include "Mods/BallancePlayerBridge.h"

class ModContext;

// Built-in Mod registered conditionally when the hosting Player executable
// exports BP_GetHostInterface. Integrates through the standard ModMenuSettings
// backend and public bml.mod-menu Page registration without creating a .cfg file.
class BallancePlayerMod final : public IMod {
public:
    static bool IsHostAvailable();

    explicit BallancePlayerMod(ModContext *context);

    const char *GetID() override { return "BallancePlayer"; }
    const char *GetVersion() override { return m_Version.c_str(); }
    const char *GetName() override { return m_Name.c_str(); }
    const char *GetAuthor() override { return m_Author.c_str(); }
    const char *GetDescription() override;
    DECLARE_BML_VERSION;

    void OnLoad() override;
    void OnUnload() override;

private:
    class GraphicsPage final : public BML::ModMenu::Page {
    public:
        explicit GraphicsPage(BallancePlayerBridge &bridge);

    protected:
        void OnEnter(BML::ModMenu::PageEnterReason reason) override;
        BML::ModMenu::PageAction OnFrame() override;
        void OnLeave(BML::ModMenu::PageLeaveReason reason) override;

    private:
        BallancePlayerBridge &m_Bridge;
    };

    class ActionsPage final : public BML::ModMenu::Page {
    public:
        explicit ActionsPage(BallancePlayerBridge &bridge);

    protected:
        void OnEnter(BML::ModMenu::PageEnterReason reason) override;
        BML::ModMenu::PageAction OnFrame() override;
        void OnLeave(BML::ModMenu::PageLeaveReason reason) override;

    private:
        BallancePlayerBridge &m_Bridge;
        std::string m_ActionMessage;
        bool m_ActionError = false;
        bool m_ConfirmReset = false;
        bool m_ConfirmRestart = false;
    };

    void RefreshHostMetadata();

    ModContext *m_RuntimeContext = nullptr;
    std::shared_ptr<BallancePlayerBridge> m_Bridge;
    GraphicsPage m_GraphicsPage;
    ActionsPage m_ActionsPage;
    std::string m_Name = "Ballance Player";
    std::string m_Author = "doyaGu";
    std::string m_Version = BML_VERSION;
    std::string m_Description;
};

#endif // BML_MODS_BALLANCE_PLAYER_MOD_H
