#include "UI/ImGuiStateRecovery.h"

#include "imgui.h"
#include "imgui_internal.h"

namespace {

ImGuiErrorRecoveryState MakeRecoveryState(const Overlay::ImGuiStateSnapshot &snapshot) {
    ImGuiErrorRecoveryState state;
    state.SizeOfWindowStack = snapshot.WindowStackSize;
    state.SizeOfIDStack = snapshot.IdStackSize;
    state.SizeOfTreeStack = snapshot.TreeStackSize;
    state.SizeOfColorStack = snapshot.ColorStackSize;
    state.SizeOfStyleVarStack = snapshot.StyleVarStackSize;
    state.SizeOfFontStack = snapshot.FontStackSize;
    state.SizeOfFocusScopeStack = snapshot.FocusScopeStackSize;
    state.SizeOfGroupStack = snapshot.GroupStackSize;
    state.SizeOfItemFlagsStack = snapshot.ItemFlagsStackSize;
    state.SizeOfBeginPopupStack = snapshot.PopupStackSize;
    state.SizeOfDisabledStack = snapshot.DisabledStackSize;
    return state;
}

bool NeedsRecovery(const ImGuiErrorRecoveryState &state) {
    ImGuiContext *context = ImGui::GetCurrentContext();
    if (!context)
        return false;

    ImGuiContext &imgui = *context;
    if (!imgui.CurrentWindow)
        return imgui.CurrentWindowStack.Size > state.SizeOfWindowStack;

    return imgui.CurrentWindowStack.Size > state.SizeOfWindowStack ||
           imgui.CurrentWindow->IDStack.Size > state.SizeOfIDStack ||
           imgui.CurrentWindow->DC.TreeDepth > state.SizeOfTreeStack ||
           imgui.ColorStack.Size > state.SizeOfColorStack ||
           imgui.StyleVarStack.Size > state.SizeOfStyleVarStack ||
           imgui.FontStack.Size > state.SizeOfFontStack ||
           imgui.FocusScopeStack.Size > state.SizeOfFocusScopeStack ||
           imgui.GroupStack.Size > state.SizeOfGroupStack ||
           imgui.ItemFlagsStack.Size > state.SizeOfItemFlagsStack ||
           imgui.BeginPopupStack.Size > state.SizeOfBeginPopupStack ||
           imgui.DisabledStackSize > state.SizeOfDisabledStack;
}

bool MatchesSnapshot(const ImGuiContext &imgui, const ImGuiErrorRecoveryState &state,
                     int expectedFrameCount) {
    if (!imgui.WithinFrameScope || imgui.FrameCount != expectedFrameCount)
        return false;
    if (imgui.CurrentWindowStack.Size != state.SizeOfWindowStack)
        return false;
    if (imgui.ColorStack.Size != state.SizeOfColorStack ||
        imgui.StyleVarStack.Size != state.SizeOfStyleVarStack ||
        imgui.FontStack.Size != state.SizeOfFontStack ||
        imgui.FocusScopeStack.Size != state.SizeOfFocusScopeStack ||
        imgui.GroupStack.Size != state.SizeOfGroupStack ||
        imgui.ItemFlagsStack.Size != state.SizeOfItemFlagsStack ||
        imgui.BeginPopupStack.Size != state.SizeOfBeginPopupStack ||
        imgui.DisabledStackSize != state.SizeOfDisabledStack) {
        return false;
    }
    if (!imgui.CurrentWindow)
        return state.SizeOfWindowStack == 0;
    return imgui.CurrentWindow->IDStack.Size == state.SizeOfIDStack &&
           imgui.CurrentWindow->DC.TreeDepth == state.SizeOfTreeStack;
}

bool HasUnderflow(const ImGuiContext &imgui, const ImGuiErrorRecoveryState &state) {
    if (imgui.CurrentWindowStack.Size < state.SizeOfWindowStack ||
        imgui.ColorStack.Size < state.SizeOfColorStack ||
        imgui.StyleVarStack.Size < state.SizeOfStyleVarStack ||
        imgui.FontStack.Size < state.SizeOfFontStack ||
        imgui.FocusScopeStack.Size < state.SizeOfFocusScopeStack ||
        imgui.GroupStack.Size < state.SizeOfGroupStack ||
        imgui.ItemFlagsStack.Size < state.SizeOfItemFlagsStack ||
        imgui.BeginPopupStack.Size < state.SizeOfBeginPopupStack ||
        imgui.DisabledStackSize < state.SizeOfDisabledStack) {
        return true;
    }
    if (imgui.CurrentWindow &&
        (imgui.CurrentWindow->IDStack.Size < state.SizeOfIDStack ||
         imgui.CurrentWindow->DC.TreeDepth < state.SizeOfTreeStack)) {
        return true;
    }
    return false;
}

} // namespace

Overlay::ImGuiStateSnapshot Overlay::CaptureImGuiState() {
    ImGuiStateSnapshot snapshot;
    ImGuiContext *context = ImGui::GetCurrentContext();
    if (!context || !context->WithinFrameScope)
        return snapshot;

    ImGuiErrorRecoveryState state;
    ImGui::ErrorRecoveryStoreState(&state);
    snapshot.Context = context;
    snapshot.FrameCount = context->FrameCount;
    snapshot.WindowStackSize = state.SizeOfWindowStack;
    snapshot.IdStackSize = state.SizeOfIDStack;
    snapshot.TreeStackSize = state.SizeOfTreeStack;
    snapshot.ColorStackSize = state.SizeOfColorStack;
    snapshot.StyleVarStackSize = state.SizeOfStyleVarStack;
    snapshot.FontStackSize = state.SizeOfFontStack;
    snapshot.FocusScopeStackSize = state.SizeOfFocusScopeStack;
    snapshot.GroupStackSize = state.SizeOfGroupStack;
    snapshot.ItemFlagsStackSize = state.SizeOfItemFlagsStack;
    snapshot.PopupStackSize = state.SizeOfBeginPopupStack;
    snapshot.DisabledStackSize = state.SizeOfDisabledStack;
    snapshot.Active = true;
    return snapshot;
}

Overlay::ImGuiRecoveryStatus Overlay::RecoverAndVerifyImGuiState(
    const ImGuiStateSnapshot &snapshot) {
    if (!snapshot.Active || !snapshot.Context)
        return ImGuiRecoveryStatus::Clean;

    if (ImGui::GetCurrentContext() != snapshot.Context)
        ImGui::SetCurrentContext(snapshot.Context);

    ImGuiContext &imgui = *snapshot.Context;
    if (!imgui.WithinFrameScope || imgui.FrameCount != snapshot.FrameCount)
        return ImGuiRecoveryStatus::Corrupted;

    const ImGuiErrorRecoveryState state = MakeRecoveryState(snapshot);
    if (HasUnderflow(imgui, state))
        return ImGuiRecoveryStatus::Corrupted;

    const bool needsRecovery = NeedsRecovery(state);
    if (needsRecovery) {
        ImGuiIO &io = ImGui::GetIO();
        const bool enableAssert = io.ConfigErrorRecoveryEnableAssert;
        const bool enableDebugLog = io.ConfigErrorRecoveryEnableDebugLog;
        const bool enableTooltip = io.ConfigErrorRecoveryEnableTooltip;
        io.ConfigErrorRecoveryEnableAssert = false;
        io.ConfigErrorRecoveryEnableDebugLog = false;
        io.ConfigErrorRecoveryEnableTooltip = false;
        ImGui::ErrorRecoveryTryToRecoverState(&state);
        io.ConfigErrorRecoveryEnableAssert = enableAssert;
        io.ConfigErrorRecoveryEnableDebugLog = enableDebugLog;
        io.ConfigErrorRecoveryEnableTooltip = enableTooltip;
    }

    if (!MatchesSnapshot(imgui, state, snapshot.FrameCount))
        return ImGuiRecoveryStatus::Corrupted;

    return needsRecovery ? ImGuiRecoveryStatus::Recovered : ImGuiRecoveryStatus::Clean;
}

bool Overlay::RecoverImGuiState(const ImGuiStateSnapshot &snapshot) {
    return RecoverAndVerifyImGuiState(snapshot) != ImGuiRecoveryStatus::Clean;
}
