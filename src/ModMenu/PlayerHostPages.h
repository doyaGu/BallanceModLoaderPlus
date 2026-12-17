#ifndef BML_MOD_MENU_PLAYER_HOST_PAGES_H
#define BML_MOD_MENU_PLAYER_HOST_PAGES_H

#include <string>

#include "BML/ModMenu.h"
#include "ModMenu/ModMenuPages.h"

class PlayerHostBridge;

class PlayerHostPages final {
public:
    int Enter(PlayerHostBridge &bridge, const ModMenuPageKey &key,
              BML_ModMenuPageEnterReason reason);
    int Draw(PlayerHostBridge &bridge, const ModMenuPageKey &key,
             ModMenuPageNavigation &navigation);
    int Leave(PlayerHostBridge &bridge, const ModMenuPageKey &key,
              BML_ModMenuPageLeaveReason reason);

private:
    int DrawGraphics(PlayerHostBridge &bridge, ModMenuPageNavigation &navigation);
    int DrawActions(PlayerHostBridge &bridge, ModMenuPageNavigation &navigation);

    std::string m_ActionMessage;
    bool m_ActionError = false;
    bool m_ConfirmReset = false;
    bool m_ConfirmRestart = false;
};

#endif // BML_MOD_MENU_PLAYER_HOST_PAGES_H
