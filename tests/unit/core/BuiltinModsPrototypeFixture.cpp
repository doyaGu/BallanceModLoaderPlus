#include "CKAll.h"

namespace {
CKDLL_OBJECTDECLARATIONFUNCTION s_RegisterDeclarations = nullptr;
CKPluginInfo s_Info;
}

PLUGIN_EXPORT void BMLTestSetPrototypeDeclarations(CKDLL_OBJECTDECLARATIONFUNCTION registerDeclarations) {
    s_RegisterDeclarations = registerDeclarations;
}

PLUGIN_EXPORT int CKGetPluginInfoCount() {
    return 1;
}

PLUGIN_EXPORT CKPluginInfo *CKGetPluginInfo(int) {
    s_Info.m_Author = "BML+";
    s_Info.m_Description = "Headless built-in Mod behavior prototypes";
    s_Info.m_Extension = "";
    s_Info.m_Type = CKPLUGIN_BEHAVIOR_DLL;
    s_Info.m_Version = 1;
    s_Info.m_GUID = CKGUID(0xbe0ad318, 0x61ec41c0);
    s_Info.m_Summary = "BML+ headless behavior fixture";
    return &s_Info;
}

PLUGIN_EXPORT void RegisterBehaviorDeclarations(XObjectDeclarationArray *registry) {
    if (s_RegisterDeclarations)
        s_RegisterDeclarations(registry);
}
