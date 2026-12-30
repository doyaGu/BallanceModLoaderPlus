#ifndef BML_MODSMENUENTRY_H
#define BML_MODSMENUENTRY_H

#include <array>

#include "BML/Behavior.hpp"

#include "CKAll.h"

class CKBehavior;
class CKContext;
class ModContext;
class ILogger;

// Owns the "Mods" entry in Ballance's Options menu. The Behavior Patch and
// the visible menu row are one feature: the row is published only after
// the Patch is active, and is removed before the Patch is retired.
class ModsMenuEntry {
public:
    void Load(CKBehavior *script, ModContext &bml,
              ILogger &logger);
    void OnProcess();
    void Unload();

private:
    struct PendingLoad {
        BML_ObjectRef Script{};
        ModContext *Bml = nullptr;
        ILogger *Log = nullptr;
    };

    void BeginLoad(CKBehavior *script, ModContext &bml,
                   ILogger &logger);
    void ResumePendingLoad();
    void Publish();
    void Restore();
    void Fail(const char *message);
    void Retire(bool deferCleanup);
    void HideButton();
    void Clear(bool destroyButton);

    CKContext *m_Context = nullptr;
    ModContext *m_BML = nullptr;
    ILogger *m_Logger = nullptr;
    BML::Patch m_Patch;
    BML_ObjectRef m_Script{};
    std::array<CK_ID, 6> m_Items{};
    std::array<float, 6> m_OriginalY{};
    CK_ID m_ShowHide = 0;
    int m_ModsRow = -1;
    int m_BackRow = -1;
    bool m_Published = false;
    bool m_Retiring = false;
    PendingLoad m_PendingLoad;
};

#endif // BML_MODSMENUENTRY_H
