#pragma once

#include <BML/BMLAll.h>
#include <BML/Behavior.hpp>
#include "../Common/CheckedObject.h"

MOD_EXPORT IMod *BMLEntry(IBML *bml);
MOD_EXPORT void BMLExit(IMod *mod);

class BallSticky : public IMod {
public:
    explicit BallSticky(IBML *bml) : IMod(bml) {}

    const char *GetID() override { return "BallSticky"; }
    const char *GetVersion() override { return BML_VERSION; }
    const char *GetName() override { return "Ball Sticky"; }
    const char *GetAuthor() override { return "Gamepiaynmo"; }
    const char *GetDescription() override { return "Add a new ball type that can climb walls."; }
    DECLARE_BML_VERSION;

    void OnLoad() override;
    void OnUnload() override;
    void OnLoadScript(const char *filename, CKBehavior *script) override;
    void OnProcess() override;

private:
    void ReleaseEntities();
    BML::Context m_Context;
    BML::Patch m_BallNavEdit;
    BML::Port m_StickyForcePort[2];
    BML_ObjectRef m_BallRef[2]{};
    CheckedObject<CKDataArray> m_CurLevel;
    float m_StickyImpulse = 0;
    bool m_HasLastSticky = false;
    bool m_LastSticky = false;
};
