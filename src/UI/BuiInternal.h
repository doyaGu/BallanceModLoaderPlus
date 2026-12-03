#ifndef BML_BUI_INTERNAL_H
#define BML_BUI_INTERNAL_H

#include <string>
#include <vector>

#include "UI/BuiHost.h"

namespace BuiHost {
    bool DrawButton(ButtonType type, const char *label, bool *selected, ImGuiButtonFlags flags);
    struct ColorPickerArea {
        ImVec2 minimum{};
        ImVec2 maximum{};
    };

    bool BlockKeyboardInput(const void *owner);
    void LockNavigationKeyUntilRelease(ImGuiKey key);
    void SyncImGuiNavigationKeyLocks(std::uint64_t hostTickSequence);
    void UnblockKeyboardAfterRelease(const void *owner);
    void TransitionToScriptAndUnblock(const char *scriptName, const void *owner);

    bool InputTextButton(const char *label, std::string *value,
                         ImGuiInputTextFlags flags = 0,
                         ImGuiInputTextCallback callback = nullptr,
                         void *userData = nullptr);
    bool ColorStringButton(const char *label, std::string *value);
    bool ColorStringButton(const char *label, std::string *value,
                           const ColorPickerArea &pickerArea);
    bool RadioButton(const char *label, int *currentItem,
                     const std::vector<std::string> &items,
                     const char *emptyItemLabel = nullptr);
}

#endif // BML_BUI_INTERNAL_H
