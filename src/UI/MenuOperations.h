#ifndef BML_UI_MENUOPERATIONS_H
#define BML_UI_MENUOPERATIONS_H

#include "BML/Defines.h"

namespace BML::UI::MenuOperations {

// Open may schedule a route for the next frame. Report whether the menu
// accepted the request, without checking that the page is visible yet.
template<class Menu>
int OpenMap(Menu &menu, bool loading, bool ready) {
    if (loading)
        return BML_ERROR_BUSY;
    if (!ready)
        return BML_ERROR_UNAVAILABLE;
    return menu.Open("Custom Maps") ? BML_OK : BML_ERROR_FAIL;
}

template<class Menu>
int Close(Menu &menu, bool loading = false) {
    if (loading)
        return BML_ERROR_BUSY;
    return !menu.IsOpen() || menu.Close() ? BML_OK : BML_ERROR_FAIL;
}

} // namespace BML::UI::MenuOperations

#endif
