#ifndef BML_GAMEPLAYTWEAKS_H
#define BML_GAMEPLAYTWEAKS_H

#include "BML/Behavior.hpp"

class CKBehavior;
class ModContext;
class IConfig;
class ILogger;
class IProperty;

class GameplayTweaks {
public:
    void InitConfig(IConfig &config);
    bool OnModifyConfig(const char *category, const char *key, IProperty *property);

    void OnLoad(ModContext &bml, ILogger &logger);
    void OnLoadScript(CKBehavior *script);
    void OnProcess();
    void OnUnload();
    void OnExitGame();

private:
    void ApplyLanternAlphaTest(bool enabled);
    ModContext *m_BML = nullptr;
    ILogger *m_Logger = nullptr;

    IProperty *m_LanternAlphaTest = nullptr;
    IProperty *m_FixLifeBall = nullptr;
    IProperty *m_Overclock = nullptr;

    BML_ObjectRef m_Level{}, m_Ingame{}, m_Energy{};
    BML::Patch m_Lantern, m_OverclockPatch;
    BML::PortRef m_LanternInput;
    struct LifeBall {
        BML_ObjectRef script;
        BML::Patch patch;
    };
    std::vector<LifeBall> m_LifeBalls;
    bool m_Pending = false;
    bool m_ReplaceLantern = false;
    bool m_ReplaceOverclock = false;
};

#endif // BML_GAMEPLAYTWEAKS_H
