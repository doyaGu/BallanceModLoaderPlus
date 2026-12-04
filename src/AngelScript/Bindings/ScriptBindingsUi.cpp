#include "AngelScript/Bindings/ScriptBindingsUi.h"

#include <cstring>
#include <memory>
#include <new>
#include <optional>
#include <string>
#include <vector>

#include "AngelScript/Bindings/ScriptBindingContext.h"
#include "AngelScript/Bindings/ScriptBindingHelpers.h"
#include "AngelScript/ScriptCallbackEvents.h"
#include "AngelScript/ScriptFunctionSupport.h"
#include "AngelScript/ScriptMenuPageService.h"
#include "AngelScript/ScriptMod.h"
#include "AngelScript/ScriptRuntimeScope.h"
#include "AngelScript/ScriptStringInterop.h"
#include "Api/ModApi.h"
#include "BML/HUD.hpp"
#include "BML/Menu.hpp"
#include "BML/UI.h"
#include "Loader/ModContext.h"
#include "Logging/Logger.h"
#include "UI/BuiHost.h"
#include "UI/Overlay.h"
#include "UI/ScriptImGui.h"

namespace BML {
namespace {

using Bindings::GetField;
using Bindings::NativeContext;
using Bindings::PublishResult;
using Bindings::RegisterRefMethods;
using Bindings::RegisterValueMethods;
using Bindings::RegisterValueType;

struct BuiCallGuard {
    std::optional<BuiHost::ImGuiContextScope> ContextScope;
    Overlay::ScriptImGuiCallScope ScriptCall;
    bool Active = false;
};

void LogBuiOutsideFrameOnce(ModContext *context) noexcept {
    ScriptExtensionState *extState = context ? context->GetScriptExtensionState() : nullptr;
    if (extState && extState->LoggedBuiOutsideFrame)
        return;
    if (extState)
        extState->LoggedBuiOutsideFrame = true;
    if (context && context->GetLogger()) {
        context->GetLogger()->Warn(
            "BML::Bui drawing calls require an active UI draw callback (OnGUI or Mod Menu page Draw).");
    }
}

BuiHost::ButtonType ToButtonType(int type) noexcept {
    return type >= 0 && type < BuiHost::BUTTON_COUNT
               ? static_cast<BuiHost::ButtonType>(type)
               : BuiHost::BUTTON_COUNT;
}

int PureCalcPageCount(int totalCount, int pageSize) {
    return BuiHost::CalcPageCount(totalCount, pageSize);
}

bool PureCanPrevPage(int pageIndex) {
    return BuiHost::CanPrevPage(pageIndex);
}

bool PureCanNextPage(int pageIndex, int totalCount, int pageSize) {
    return BuiHost::CanNextPage(pageIndex, totalCount, pageSize);
}

int PureCKKeyToImGuiKey(CKKEYBOARD key) {
    return static_cast<int>(BuiHost::CKKeyToImGuiKey(key));
}

CKKEYBOARD PureImGuiKeyToCKKey(int key) {
    return BuiHost::ImGuiKeyToCKKey(static_cast<ImGuiKey>(key));
}

std::string PureKeyChordToString(int keyChord) {
    char buffer[128] = {};
    return BuiHost::KeyChordToString(static_cast<ImGuiKeyChord>(keyChord), buffer, sizeof(buffer))
               ? std::string(buffer)
               : std::string();
}

float PureGetButtonSizeCoordX(int type) {
    return BuiHost::GetButtonSizeInCoord(ToButtonType(type)).x;
}

float PureGetButtonSizeCoordY(int type) {
    return BuiHost::GetButtonSizeInCoord(ToButtonType(type)).y;
}

float PureGetButtonIndentCoord(int type) {
    return BuiHost::GetButtonIndentInCoord(ToButtonType(type));
}

class ScriptBuiView final : public ScriptView {
public:
    ScriptBuiView(const std::shared_ptr<ScriptRuntimeScope> &scope,
                  const std::shared_ptr<bool> &frameToken,
                  BML_UiFrame frame = BML_UI_FRAME_INVALID)
        : ScriptView(scope), m_FrameToken(frameToken), m_Frame(frame) {}

    bool IsValid() const {
        auto token = m_FrameToken.lock();
        if (!token || !*token)
            return false;
        ScriptRuntimeAccess access(Ticket);
        if (access.Code() != BML_OK || !BuiHost::GetImGuiContext())
            return false;
        const BML_UiFrame *explicitFrame = m_Frame.Token != 0 ? &m_Frame : nullptr;
        return Overlay::ValidateUiDrawBorrow(access.Context(), access.Handle(),
                                             &access.Owner().Registration(), explicitFrame,
                                             false) == BML_OK;
    }

    void SetCursorCoord(float x, float y) const {
        BuiCallGuard guard;
        if (!BeginRenderCall(guard))
            return;
        ImGui::SetCursorScreenPos(BuiHost::CoordToPixel(ImVec2(x, y)));
    }

    float CoordToPixelX(float x) const {
        BuiCallGuard guard;
        if (!BeginRenderCall(guard))
            return 0.0f;
        return BuiHost::CoordToPixel(ImVec2(x, 0.0f)).x;
    }

    float CoordToPixelY(float y) const {
        BuiCallGuard guard;
        if (!BeginRenderCall(guard))
            return 0.0f;
        return BuiHost::CoordToPixel(ImVec2(0.0f, y)).y;
    }

    float GetMenuPosX() const {
        BuiCallGuard guard;
        if (!BeginRenderCall(guard))
            return 0.0f;
        return BuiHost::GetMenuPos().x;
    }

    float GetMenuPosY() const {
        BuiCallGuard guard;
        if (!BeginRenderCall(guard))
            return 0.0f;
        return BuiHost::GetMenuPos().y;
    }

    float GetMenuSizeX() const {
        BuiCallGuard guard;
        if (!BeginRenderCall(guard))
            return 0.0f;
        return BuiHost::GetMenuSize().x;
    }

    float GetMenuSizeY() const {
        BuiCallGuard guard;
        if (!BeginRenderCall(guard))
            return 0.0f;
        return BuiHost::GetMenuSize().y;
    }

    bool MainButton(const std::string &label) const {
        BuiCallGuard guard;
        if (!BeginRenderCall(guard))
            return false;
        return BuiHost::MainButton(label.c_str());
    }

    bool OkButton(const std::string &label) const {
        BuiCallGuard guard;
        if (!BeginRenderCall(guard))
            return false;
        return BuiHost::OkButton(label.c_str());
    }

    bool BackButton(const std::string &label) const {
        BuiCallGuard guard;
        if (!BeginRenderCall(guard))
            return false;
        return BuiHost::BackButton(label.c_str());
    }

    bool OptionButton(const std::string &label) const {
        BuiCallGuard guard;
        if (!BeginRenderCall(guard))
            return false;
        return BuiHost::OptionButton(label.c_str());
    }

    bool LevelButton(const std::string &label) const {
        BuiCallGuard guard;
        if (!BeginRenderCall(guard))
            return false;
        return BuiHost::LevelButton(label.c_str());
    }

    bool LevelButtonSelected(const std::string &label, bool &selected) const {
        BuiCallGuard guard;
        if (!BeginRenderCall(guard))
            return false;
        return BuiHost::LevelButton(label.c_str(), &selected);
    }

    bool SmallButton(const std::string &label) const {
        BuiCallGuard guard;
        if (!BeginRenderCall(guard))
            return false;
        return BuiHost::SmallButton(label.c_str());
    }

    bool SmallButtonSelected(const std::string &label, bool &selected) const {
        BuiCallGuard guard;
        if (!BeginRenderCall(guard))
            return false;
        return BuiHost::SmallButton(label.c_str(), &selected);
    }

    bool LeftButton(const std::string &label) const {
        BuiCallGuard guard;
        if (!BeginRenderCall(guard))
            return false;
        return BuiHost::LeftButton(label.c_str());
    }

    bool RightButton(const std::string &label) const {
        BuiCallGuard guard;
        if (!BeginRenderCall(guard))
            return false;
        return BuiHost::RightButton(label.c_str());
    }

    bool PlusButton(const std::string &label) const {
        BuiCallGuard guard;
        if (!BeginRenderCall(guard))
            return false;
        return BuiHost::PlusButton(label.c_str());
    }

    bool MinusButton(const std::string &label) const {
        BuiCallGuard guard;
        if (!BeginRenderCall(guard))
            return false;
        return BuiHost::MinusButton(label.c_str());
    }

    bool KeyButton(const std::string &label, bool &toggled, int &keyChord) const {
        BuiCallGuard guard;
        if (!BeginRenderCall(guard))
            return false;
        ImGuiKeyChord nativeChord = static_cast<ImGuiKeyChord>(keyChord);
        const bool changed = BuiHost::KeyButton(label.c_str(), &toggled, &nativeChord);
        keyChord = static_cast<int>(nativeChord);
        return changed;
    }

    void Title(const std::string &text, float y, float scale) const {
        BuiCallGuard guard;
        if (!BeginRenderCall(guard))
            return;
        BuiHost::Title(text.c_str(), y, scale);
    }

    void WrappedText(const std::string &text, float width, float baseX, float scale) const {
        BuiCallGuard guard;
        if (!BeginRenderCall(guard))
            return;
        BuiHost::WrappedText(text.c_str(), width, baseX, scale);
    }

    bool NavLeft(float x, float y) const {
        BuiCallGuard guard;
        if (!BeginRenderCall(guard))
            return false;
        return BuiHost::NavLeft(x, y);
    }

    bool NavRight(float x, float y) const {
        BuiCallGuard guard;
        if (!BeginRenderCall(guard))
            return false;
        return BuiHost::NavRight(x, y);
    }

    bool NavBack(float x, float y) const {
        BuiCallGuard guard;
        if (!BeginRenderCall(guard))
            return false;
        return BuiHost::NavBack(x, y);
    }

    bool YesNoButton(const std::string &label, bool &value) const {
        BuiCallGuard guard;
        if (!BeginRenderCall(guard))
            return false;
        return BuiHost::YesNoButton(label.c_str(), &value);
    }

    bool RadioButtonText(const std::string &label, int &currentItem,
                         const std::string &itemsText) const {
        BuiCallGuard guard;
        if (!BeginRenderCall(guard))
            return false;
        std::vector<std::string> items;
        std::size_t start = 0;
        while (start <= itemsText.size()) {
            const std::size_t end = itemsText.find('\n', start);
            std::string item = end == std::string::npos
                                   ? itemsText.substr(start)
                                   : itemsText.substr(start, end - start);
            if (!item.empty() && item.back() == '\r')
                item.pop_back();
            if (!item.empty())
                items.push_back(std::move(item));
            if (end == std::string::npos)
                break;
            start = end + 1;
        }
        if (items.empty())
            return false;
        std::vector<const char *> itemPointers;
        itemPointers.reserve(items.size());
        for (const std::string &item : items)
            itemPointers.push_back(item.c_str());
        return BuiHost::RadioButton(label.c_str(), &currentItem, itemPointers.data(),
                                    static_cast<int>(itemPointers.size()));
    }

    bool InputTextButton(const std::string &label, std::string &text, int maxLength) const {
        BuiCallGuard guard;
        if (!BeginRenderCall(guard))
            return false;
        if (maxLength < 1)
            maxLength = 1;
        if (maxLength > 4096)
            maxLength = 4096;
        std::vector<char> buffer(static_cast<std::size_t>(maxLength) + 1, '\0');
        std::strncpy(buffer.data(), text.c_str(), buffer.size() - 1);
        const bool changed = BuiHost::InputTextButton(label.c_str(), buffer.data(), buffer.size());
        if (changed)
            text = buffer.data();
        return changed;
    }

    bool InputIntButton(const std::string &label, int &value, int step, int stepFast) const {
        BuiCallGuard guard;
        if (!BeginRenderCall(guard))
            return false;
        return BuiHost::InputIntButton(label.c_str(), &value, step, stepFast);
    }

    bool InputFloatButton(const std::string &label, float &value, float step,
                          float stepFast) const {
        BuiCallGuard guard;
        if (!BeginRenderCall(guard))
            return false;
        return BuiHost::InputFloatButton(label.c_str(), &value, step, stepFast);
    }

    bool ColorButton(const std::string &label, ImVec4 &color) const {
        BuiCallGuard guard;
        if (!BeginRenderCall(guard))
            return false;
        return BuiHost::ColorButton(label.c_str(), &color);
    }

    bool SearchBar(std::string &text, float x, float y, float width) const {
        BuiCallGuard guard;
        if (!BeginRenderCall(guard))
            return false;
        char buffer[512] = {};
        std::strncpy(buffer, text.c_str(), sizeof(buffer) - 1);
        const bool changed = BuiHost::SearchBar(buffer, sizeof(buffer), x, y, width);
        if (changed)
            text = buffer;
        return changed;
    }

    void PlayMenuClickSound() const {
        BuiCallGuard guard;
        if (!BeginRenderCall(guard))
            return;
        BuiHost::PlayMenuClickSound();
    }

    bool SetKeyChordFromIO(int &keyChord) const {
        BuiCallGuard guard;
        if (!BeginRenderCall(guard))
            return false;
        ImGuiKeyChord nativeChord = static_cast<ImGuiKeyChord>(keyChord);
        const bool changed = BuiHost::SetKeyChordFromIO(&nativeChord);
        keyChord = static_cast<int>(nativeChord);
        return changed;
    }

    float GetButtonSizeX(int type) const {
        BuiCallGuard guard;
        if (!BeginRenderCall(guard))
            return 0.0f;
        return BuiHost::GetButtonSize(ToButtonType(type)).x;
    }

    float GetButtonSizeY(int type) const {
        BuiCallGuard guard;
        if (!BeginRenderCall(guard))
            return 0.0f;
        return BuiHost::GetButtonSize(ToButtonType(type)).y;
    }

    float GetButtonIndent(int type) const {
        BuiCallGuard guard;
        if (!BeginRenderCall(guard))
            return 0.0f;
        return BuiHost::GetButtonIndent(ToButtonType(type));
    }

private:
    bool BeginRenderCall(BuiCallGuard &guard) const noexcept {
        auto token = m_FrameToken.lock();
        if (token && *token) {
            ScriptRuntimeAccess access(Ticket);
            if (access.Code() == BML_OK) {
                if (BuiHost::GetImGuiContext()) {
                    const BML_UiFrame *explicitFrame = m_Frame.Token != 0 ? &m_Frame : nullptr;
                    if (Overlay::ValidateUiDrawBorrow(access.Context(), access.Handle(),
                                                      &access.Owner().Registration(), explicitFrame,
                                                      true) == BML_OK) {
                        guard.ContextScope.emplace();
                        guard.ScriptCall.Begin(access.Owner().GetScriptImGuiState(),
                                               ImGui::GetCurrentContext());
                        guard.Active = true;
                        return true;
                    }
                }
                LogBuiOutsideFrameOnce(&access.Context());
                return false;
            }
        }
        ScriptRuntimeAccess access(Ticket);
        if (access.Code() == BML_OK) {
            LogBuiOutsideFrameOnce(&access.Context());
            return false;
        }
        ModContextLease lease;
        LogBuiOutsideFrameOnce(lease.get());
        return false;
    }

    std::weak_ptr<bool> m_FrameToken;
    BML_UiFrame m_Frame = BML_UI_FRAME_INVALID;
};

ScriptBuiView *UiFrameBui(const ScriptUiFrameView *frame) {
    ScriptBuiView *view = frame
                              ? new (std::nothrow) ScriptBuiView(
                                    frame->RuntimeScope().lock(), frame->LiveToken(),
                                    frame->FrameHandle())
                              : new (std::nothrow) ScriptBuiView(nullptr, nullptr);
    if (!view)
        ScriptStringInterop::RaiseActiveException("Out of memory creating BML::Bui::View.");
    return view;
}

ScriptBuiView *MenuPageFrameBui(const ScriptMenuPageFrame *frame) {
    ScriptBuiView *view = frame
                              ? new (std::nothrow) ScriptBuiView(
                                    frame->RuntimeScope().lock(), frame->LiveToken())
                              : new (std::nothrow) ScriptBuiView(nullptr, nullptr);
    if (!view)
        ScriptStringInterop::RaiseActiveException("Out of memory creating BML::Bui::View.");
    return view;
}

ScriptUiFrameView *CreateInvalidUiFrame() {
    auto *frame = new (std::nothrow) ScriptUiFrameView();
    if (!frame)
        ScriptStringInterop::RaiseActiveException("Out of memory creating BML::UiFrame.");
    return frame;
}

void ReleaseUiFrame(ScriptUiFrameView *frame) {
    delete frame;
}

ScriptMenuPageFrame *CreateInvalidMenuPageFrame() {
    auto *frame = new (std::nothrow) ScriptMenuPageFrame();
    if (!frame)
        ScriptStringInterop::RaiseActiveException("Out of memory creating BML::MenuPageFrame.");
    return frame;
}

void ReleaseMenuPageFrame(ScriptMenuPageFrame *frame) {
    delete frame;
}

std::string MenuPageDefGetTitle(const ScriptMenuPageDefinition *self) {
    return self ? self->Label : std::string();
}

void MenuPageDefSetTitle(ScriptMenuPageDefinition *self, const std::string &title) {
    if (self)
        self->Label = title;
}

bool MenuPageDefGetHidden(const ScriptMenuPageDefinition *self) {
    return self ? !self->ShowInDetails : false;
}

void MenuPageDefSetHidden(ScriptMenuPageDefinition *self, bool hidden) {
    if (self)
        self->ShowInDetails = !hidden;
}

struct BuiButtonEnumEntry {
    const char *Name;
    int Value;
    const char *DiagnosticName;
};

const BuiButtonEnumEntry kButtonTypes[] = {
    {"BUTTON_MAIN", BuiHost::BUTTON_MAIN, "BML::Bui::BUTTON_MAIN"},
    {"BUTTON_BACK", BuiHost::BUTTON_BACK, "BML::Bui::BUTTON_BACK"},
    {"BUTTON_OPTION", BuiHost::BUTTON_OPTION, "BML::Bui::BUTTON_OPTION"},
    {"BUTTON_LEVEL", BuiHost::BUTTON_LEVEL, "BML::Bui::BUTTON_LEVEL"},
    {"BUTTON_KEY", BuiHost::BUTTON_KEY, "BML::Bui::BUTTON_KEY"},
    {"BUTTON_SMALL", BuiHost::BUTTON_SMALL, "BML::Bui::BUTTON_SMALL"},
    {"BUTTON_LEFT", BuiHost::BUTTON_LEFT, "BML::Bui::BUTTON_LEFT"},
    {"BUTTON_RIGHT", BuiHost::BUTTON_RIGHT, "BML::Bui::BUTTON_RIGHT"},
    {"BUTTON_PLUS", BuiHost::BUTTON_PLUS, "BML::Bui::BUTTON_PLUS"},
    {"BUTTON_MINUS", BuiHost::BUTTON_MINUS, "BML::Bui::BUTTON_MINUS"},
};

} // namespace

class ScriptHudView final : public ScriptView {
public:
    using ScriptView::ScriptView;
    void ShowMessage(const std::string &message) const noexcept {
        ScriptRuntimeAccess access(Ticket);
        if (access.Code() == BML_OK && BML::Detail::IsText(message))
            NativeContext(access).HUD().ShowMessage(message);
    }
    int ClearMessages() const {
        ScriptRuntimeAccess access(Ticket);
        return access.Code() == BML_OK ? NativeContext(access).HUD().ClearMessages().Code()
                                       : access.Code();
    }
    int ConfiguredMode(int &out) const try {
        ScriptRuntimeAccess access(Ticket);
        if (access.Code() != BML_OK)
            return access.Code();
        auto mode = NativeContext(access).HUD().ConfiguredMode();
        if (!mode)
            return mode.Code();
        out = static_cast<int>(mode.Value());
        return BML_OK;
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
    int EffectiveMode(int &out) const try {
        ScriptRuntimeAccess access(Ticket);
        if (access.Code() != BML_OK)
            return access.Code();
        auto mode = NativeContext(access).HUD().EffectiveMode();
        if (!mode)
            return mode.Code();
        out = static_cast<int>(mode.Value());
        return BML_OK;
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
    int Mode(int &out) const { return ConfiguredMode(out); }
    int ReadState(BML_UIHUDState &out) const try {
        ScriptRuntimeAccess access(Ticket);
        if (access.Code() != BML_OK)
            return access.Code();
        auto state = NativeContext(access).HUD().ReadState();
        if (!state)
            return state.Code();
        out.StructSize = sizeof(out);
        out.ConfiguredMode = static_cast<int>(state.Value().ConfiguredMode);
        out.EffectiveMode = static_cast<int>(state.Value().EffectiveMode);
        return BML_OK;
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
    int SetMode(int mode) const {
        ScriptRuntimeAccess access(Ticket);
        return access.Code() == BML_OK
                   ? NativeContext(access).HUD().SetMode(static_cast<BML::HudFlags>(mode)).Code()
                   : access.Code();
    }
    int ShowTitle(bool visible) const {
        ScriptRuntimeAccess access(Ticket);
        return access.Code() == BML_OK ? NativeContext(access).HUD().ShowTitle(visible).Code()
                                       : access.Code();
    }
    int ShowFPS(bool visible) const {
        ScriptRuntimeAccess access(Ticket);
        return access.Code() == BML_OK ? NativeContext(access).HUD().ShowFPS(visible).Code()
                                       : access.Code();
    }
    int ShowSRTimer(bool visible) const {
        ScriptRuntimeAccess access(Ticket);
        return access.Code() == BML_OK ? NativeContext(access).HUD().ShowSRTimer(visible).Code()
                                       : access.Code();
    }
    int ClearTitleOverride() const {
        ScriptRuntimeAccess access(Ticket);
        return access.Code() == BML_OK ? NativeContext(access).HUD().ClearTitleOverride().Code()
                                       : access.Code();
    }
    int ClearFPSOverride() const {
        ScriptRuntimeAccess access(Ticket);
        return access.Code() == BML_OK ? NativeContext(access).HUD().ClearFPSOverride().Code()
                                       : access.Code();
    }
    int ClearSRTimerOverride() const {
        ScriptRuntimeAccess access(Ticket);
        return access.Code() == BML_OK ? NativeContext(access).HUD().ClearSRTimerOverride().Code()
                                       : access.Code();
    }
    int ClearOverrides() const {
        ScriptRuntimeAccess access(Ticket);
        return access.Code() == BML_OK ? NativeContext(access).HUD().ClearOverrides().Code()
                                       : access.Code();
    }
    int ReadInputCapture(HUD::InputCapture &out) const try {
        ScriptRuntimeAccess access(Ticket);
        return access.Code() == BML_OK
                   ? PublishResult(NativeContext(access).HUD().ReadInputCapture(), out)
                   : access.Code();
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
};

class ScriptMenuView final : public ScriptView {
public:
    using ScriptView::ScriptView;
    int RegisterPageWithHandle(const ScriptMenuPageDefinition &definition, asIScriptFunction *draw,
                               ScriptMenuPageRef *&out, asIScriptFunction *enter,
                               asIScriptFunction *leave) const try {
        out = nullptr;
        ScriptRuntimeAccess access(Ticket);
        if (const int admission = access.CheckMutatingAdmission(); admission != BML_OK)
            return admission;
        if (!Api::AcceptsModWork(access.Context(), access.Owner().Registration()))
            return BML_ERROR_FROZEN;
        if (!BML::Detail::IsText(definition.Description))
            return BML_ERROR_INVALID_PARAMETER;
        return access.Owner().MenuPagesForAuthoring().Register(definition, draw, enter, leave, out);
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
    int RegisterPageNoHandle(const ScriptMenuPageDefinition &definition, asIScriptFunction *draw,
                             asIScriptFunction *enter, asIScriptFunction *leave) const {
        ScriptMenuPageRef *out = nullptr;
        const int code = RegisterPageWithHandle(definition, draw, out, enter, leave);
        if (out)
            out->Release();
        return code;
    }
    int OpenModsMenu() const {
        ScriptRuntimeAccess access(Ticket);
        return access.Code() == BML_OK ? NativeContext(access).Menu().OpenModsMenu().Code()
                                       : access.Code();
    }
    int CloseModsMenu() const {
        ScriptRuntimeAccess access(Ticket);
        return access.Code() == BML_OK ? NativeContext(access).Menu().CloseModsMenu().Code()
                                       : access.Code();
    }
    int OpenMapMenu() const {
        ScriptRuntimeAccess access(Ticket);
        return access.Code() == BML_OK ? NativeContext(access).Menu().OpenMapMenu().Code()
                                       : access.Code();
    }
    int CloseMapMenu() const {
        ScriptRuntimeAccess access(Ticket);
        return access.Code() == BML_OK ? NativeContext(access).Menu().CloseMapMenu().Code()
                                       : access.Code();
    }
};

ScriptHudView *AttachScriptHudView(ScriptRuntimeScope &scope,
                                   const std::shared_ptr<ScriptRuntimeScope> &self) {
    return Bindings::AttachOwnedView(scope, self, &ScriptRuntimeScope::HUD);
}

ScriptMenuView *AttachScriptMenuView(ScriptRuntimeScope &scope,
                                     const std::shared_ptr<ScriptRuntimeScope> &self) {
    return Bindings::AttachOwnedView(scope, self, &ScriptRuntimeScope::Menu);
}

int RegisterScriptUiTypes(ScriptRegistrationContext &reg) try {
    asIScriptEngine *engine = reg.Engine();
    {
        ScopedScriptNamespace ns(engine, "BML");
        BML_AS_REQUIRE(reg, ns.Status(), "namespace BML");

        if (RegisterValueType<ScriptMenuPageDefinition>(reg, "MenuPageDefinition") < 0)
            return asERROR;
        if (RegisterValueType<BML_UIHUDState>(reg, "HUDState") < 0)
            return asERROR;
        if (RegisterValueType<HUD::InputCapture>(reg, "UIInputCapture") < 0)
            return asERROR;

        BML_AS_REQUIRE(reg, engine->RegisterObjectType("UiFrame", 0, asOBJ_REF | asOBJ_SCOPED),
                       "class UiFrame");
        BML_AS_REQUIRE(reg,
                       engine->RegisterObjectType("MenuPageFrame", 0, asOBJ_REF | asOBJ_SCOPED),
                       "class MenuPageFrame");
        BML_AS_REQUIRE(reg, engine->RegisterObjectType("MenuPageHandle", 0, asOBJ_REF),
                       "class MenuPageHandle");
        BML_AS_REQUIRE(reg, engine->RegisterObjectType("HUD", 0, asOBJ_REF), "class HUD");
        BML_AS_REQUIRE(reg, engine->RegisterObjectType("Menu", 0, asOBJ_REF), "class Menu");
    }
    {
        ScopedScriptNamespace ns(engine, "BML::Bui");
        BML_AS_REQUIRE(reg, ns.Status(), "namespace BML::Bui");

        BML_AS_REQUIRE(reg, engine->RegisterEnum("ButtonType"), "enum BML::Bui::ButtonType");
        for (const BuiButtonEnumEntry &entry : kButtonTypes) {
            if (!reg.CheckSurfaceText("UI enum value", "BML::Bui::ButtonType", entry.Name) ||
                !reg.CheckSurfaceText("UI enum diagnostic", "BML::Bui::ButtonType",
                                      entry.DiagnosticName)) {
                return asERROR;
            }
            BML_AS_REQUIRE(reg, engine->RegisterEnumValue("ButtonType", entry.Name, entry.Value),
                           entry.DiagnosticName);
        }
        BML_AS_REQUIRE(reg, engine->RegisterObjectType("View", 0, asOBJ_REF),
                       "class BML::Bui::View");
    }
    return asSUCCESS;
} catch (const std::bad_alloc &) {
    return reg.Fail("Out of memory registering BML AngelScript UI types.", asOUT_OF_MEMORY);
} catch (...) {
    return reg.Fail("Unexpected error registering BML AngelScript UI types.", asERROR);
}

int RegisterScriptUiFuncdefs(ScriptRegistrationContext &reg) try {
    asIScriptEngine *engine = reg.Engine();
    ScopedScriptNamespace ns(engine, "BML");
    BML_AS_REQUIRE(reg, ns.Status(), "namespace BML");

    BML_AS_REQUIRE(reg, engine->RegisterFuncdef("void MenuPageDraw(BML::MenuPageFrame &inout)"),
                   "funcdef MenuPageDraw");
    BML_AS_REQUIRE(reg, engine->RegisterFuncdef("void MenuPageEnter(BML::MenuPageEnterReason)"),
                   "funcdef MenuPageEnter");
    BML_AS_REQUIRE(reg, engine->RegisterFuncdef("void MenuPageLeave(BML::MenuPageLeaveReason)"),
                   "funcdef MenuPageLeave");
    return asSUCCESS;
} catch (const std::bad_alloc &) {
    return reg.Fail("Out of memory registering BML AngelScript UI funcdefs.", asOUT_OF_MEMORY);
} catch (...) {
    return reg.Fail("Unexpected error registering BML AngelScript UI funcdefs.", asERROR);
}

int RegisterScriptUiMembers(ScriptRegistrationContext &reg) try {
    asIScriptEngine *engine = reg.Engine();
    {
        ScopedScriptNamespace ns(engine, "BML");
        BML_AS_REQUIRE(reg, ns.Status(), "namespace BML");

        if (RegisterValueMethods<ScriptMenuPageDefinition>(reg, "MenuPageDefinition") < 0)
            return asERROR;
        if (RegisterValueMethods<BML_UIHUDState>(reg, "HUDState") < 0)
            return asERROR;
        if (RegisterValueMethods<HUD::InputCapture>(reg, "UIInputCapture") < 0)
            return asERROR;

        if (RegisterRefMethods<ScriptMenuPageRef>(reg, "MenuPageHandle") < 0)
            return asERROR;
        if (RegisterRefMethods<ScriptHudView>(reg, "HUD") < 0)
            return asERROR;
        if (RegisterRefMethods<ScriptMenuView>(reg, "Menu") < 0)
            return asERROR;

        BML_AS_REQUIRE(reg,
                       engine->RegisterObjectBehaviour("UiFrame", asBEHAVE_FACTORY, "UiFrame@ f()",
                                                       asFUNCTION(CreateInvalidUiFrame),
                                                       asCALL_CDECL),
                       "UiFrame@ factory");
        BML_AS_REQUIRE(reg,
                       engine->RegisterObjectBehaviour("UiFrame", asBEHAVE_RELEASE, "void f()",
                                                       asFUNCTION(ReleaseUiFrame),
                                                       asCALL_CDECL_OBJLAST),
                       "void UiFrame release");
        BML_AS_REQUIRE(reg,
                       engine->RegisterObjectBehaviour("MenuPageFrame", asBEHAVE_FACTORY,
                                                       "MenuPageFrame@ f()",
                                                       asFUNCTION(CreateInvalidMenuPageFrame),
                                                       asCALL_CDECL),
                       "MenuPageFrame@ factory");
        BML_AS_REQUIRE(reg,
                       engine->RegisterObjectBehaviour("MenuPageFrame", asBEHAVE_RELEASE,
                                                       "void f()",
                                                       asFUNCTION(ReleaseMenuPageFrame),
                                                       asCALL_CDECL_OBJLAST),
                       "void MenuPageFrame release");

        BML_AS_REQUIRE(
            reg,
            engine->RegisterObjectProperty("MenuPageDefinition", "bool ShowInDetails",
                                           asOFFSET(ScriptMenuPageDefinition, ShowInDetails)),
            "MenuPageDefinition::ShowInDetails");
        BML_AS_REQUIRE(
            reg,
            engine->RegisterObjectMethod("MenuPageDefinition", "string get_Id() const",
                                         BML_AS_STRING_FIELD_GETTER(ScriptMenuPageDefinition, Id),
                                         asCALL_GENERIC),
            "MenuPageDefinition::get_Id");
        BML_AS_REQUIRE(
            reg,
            engine->RegisterObjectMethod("MenuPageDefinition", "void set_Id(const string &in value)",
                                         BML_AS_STRING_FIELD_SETTER(ScriptMenuPageDefinition, Id),
                                         asCALL_GENERIC),
            "MenuPageDefinition::set_Id");
        BML_AS_REQUIRE(
            reg,
            engine->RegisterObjectMethod("MenuPageDefinition", "string get_Label() const",
                                         BML_AS_STRING_FIELD_GETTER(ScriptMenuPageDefinition, Label),
                                         asCALL_GENERIC),
            "MenuPageDefinition::get_Label");
        BML_AS_REQUIRE(
            reg,
            engine->RegisterObjectMethod("MenuPageDefinition",
                                         "void set_Label(const string &in value)",
                                         BML_AS_STRING_FIELD_SETTER(ScriptMenuPageDefinition, Label),
                                         asCALL_GENERIC),
            "MenuPageDefinition::set_Label");
        BML_AS_REQUIRE(
            reg,
            engine->RegisterObjectMethod(
                "MenuPageDefinition", "string get_Description() const",
                BML_AS_STRING_FIELD_GETTER(ScriptMenuPageDefinition, Description), asCALL_GENERIC),
            "MenuPageDefinition::get_Description");
        BML_AS_REQUIRE(
            reg,
            engine->RegisterObjectMethod(
                "MenuPageDefinition", "void set_Description(const string &in value)",
                BML_AS_STRING_FIELD_SETTER(ScriptMenuPageDefinition, Description), asCALL_GENERIC),
            "MenuPageDefinition::set_Description");
        BML_AS_REQUIRE(reg,
                       engine->RegisterObjectMethod(
                           "MenuPageDefinition", "string get_Title() const",
                           BML_AS_GENERIC_OBJECT_FIRST_FUNCTION(&MenuPageDefGetTitle),
                           asCALL_GENERIC),
                       "MenuPageDefinition::get_Title");
        BML_AS_REQUIRE(reg,
                       engine->RegisterObjectMethod(
                           "MenuPageDefinition", "void set_Title(const string &in value)",
                           BML_AS_GENERIC_OBJECT_FIRST_FUNCTION(&MenuPageDefSetTitle),
                           asCALL_GENERIC),
                       "MenuPageDefinition::set_Title");
        BML_AS_REQUIRE(reg,
                       engine->RegisterObjectMethod(
                           "MenuPageDefinition", "bool get_Hidden() const",
                           BML_AS_GENERIC_OBJECT_FIRST_FUNCTION(&MenuPageDefGetHidden),
                           asCALL_GENERIC),
                       "MenuPageDefinition::get_Hidden");
        BML_AS_REQUIRE(reg,
                       engine->RegisterObjectMethod(
                           "MenuPageDefinition", "void set_Hidden(bool value)",
                           BML_AS_GENERIC_OBJECT_FIRST_FUNCTION(&MenuPageDefSetHidden),
                           asCALL_GENERIC),
                       "MenuPageDefinition::set_Hidden");

        BML_AS_REQUIRE(reg,
                       engine->RegisterObjectMethod("UiFrame", "bool IsValid() const",
                                                    asMETHOD(ScriptUiFrameView, IsValid),
                                                    asCALL_THISCALL),
                       "UiFrame::IsValid");
        BML_AS_REQUIRE(reg,
                       engine->RegisterObjectMethod("UiFrame", "uint64 get_FrameSequence() const",
                                                    asMETHOD(ScriptUiFrameView, GetFrameSequence),
                                                    asCALL_THISCALL),
                       "UiFrame::FrameSequence");
        BML_AS_REQUIRE(reg,
                       engine->RegisterObjectMethod(
                           "UiFrame", "BML::Vec2 get_ViewportPos() const",
                           BML_AS_GENERIC_METHOD(&ScriptUiFrameView::GetViewportPos),
                           asCALL_GENERIC),
                       "UiFrame::ViewportPos");
        BML_AS_REQUIRE(reg,
                       engine->RegisterObjectMethod(
                           "UiFrame", "BML::Vec2 get_ViewportSize() const",
                           BML_AS_GENERIC_METHOD(&ScriptUiFrameView::GetViewportSize),
                           asCALL_GENERIC),
                       "UiFrame::ViewportSize");
        BML_AS_REQUIRE(reg,
                       engine->RegisterObjectMethod("UiFrame", "bool get_WantCaptureMouse() const",
                                                    asMETHOD(ScriptUiFrameView, GetWantCaptureMouse),
                                                    asCALL_THISCALL),
                       "UiFrame::WantCaptureMouse");
        BML_AS_REQUIRE(
            reg,
            engine->RegisterObjectMethod("UiFrame", "bool get_WantCaptureKeyboard() const",
                                         asMETHOD(ScriptUiFrameView, GetWantCaptureKeyboard),
                                         asCALL_THISCALL),
            "UiFrame::WantCaptureKeyboard");
        BML_AS_REQUIRE(reg,
                       engine->RegisterObjectMethod("UiFrame", "BML::Bui::View@ Bui() const",
                                                    BML_AS_GENERIC_OBJECT_FIRST_FUNCTION(&UiFrameBui),
                                                    asCALL_GENERIC),
                       "UiFrame::Bui");

        BML_AS_REQUIRE(reg,
                       engine->RegisterObjectMethod("MenuPageFrame", "bool IsValid() const",
                                                    asMETHOD(ScriptMenuPageFrame, IsValid),
                                                    asCALL_THISCALL),
                       "MenuPageFrame::IsValid");
        BML_AS_REQUIRE(reg,
                       engine->RegisterObjectMethod("MenuPageFrame", "bool Push(const string &in id)",
                                                    BML_AS_GENERIC_METHOD(&ScriptMenuPageFrame::Push),
                                                    asCALL_GENERIC),
                       "MenuPageFrame::Push");
        BML_AS_REQUIRE(
            reg,
            engine->RegisterObjectMethod("MenuPageFrame", "bool Replace(const string &in id)",
                                         BML_AS_GENERIC_METHOD(&ScriptMenuPageFrame::Replace),
                                         asCALL_GENERIC),
            "MenuPageFrame::Replace");
        BML_AS_REQUIRE(reg,
                       engine->RegisterObjectMethod("MenuPageFrame", "void Back()",
                                                    asMETHOD(ScriptMenuPageFrame, Back),
                                                    asCALL_THISCALL),
                       "MenuPageFrame::Back");
        BML_AS_REQUIRE(reg,
                       engine->RegisterObjectMethod("MenuPageFrame", "void Close()",
                                                    asMETHOD(ScriptMenuPageFrame, Close),
                                                    asCALL_THISCALL),
                       "MenuPageFrame::Close");
        BML_AS_REQUIRE(
            reg,
            engine->RegisterObjectMethod("MenuPageFrame", "BML::Bui::View@ Bui() const",
                                         BML_AS_GENERIC_OBJECT_FIRST_FUNCTION(&MenuPageFrameBui),
                                         asCALL_GENERIC),
            "MenuPageFrame::Bui");

        BML_AS_REQUIRE(reg,
                       engine->RegisterObjectMethod("MenuPageHandle", "bool IsValid() const",
                                                    asMETHOD(ScriptMenuPageRef, IsValid),
                                                    asCALL_THISCALL),
                       "MenuPageHandle::IsValid");
        BML_AS_REQUIRE(reg,
                       engine->RegisterObjectMethod("MenuPageHandle", "string get_Id() const",
                                                    BML_AS_GENERIC_METHOD(&ScriptMenuPageRef::GetId),
                                                    asCALL_GENERIC),
                       "MenuPageHandle::Id");
        BML_AS_REQUIRE(reg,
                       engine->RegisterObjectMethod("MenuPageHandle", "int Cancel()",
                                                    asMETHOD(ScriptMenuPageRef, Unregister),
                                                    asCALL_THISCALL),
                       "MenuPageHandle::Cancel");

        BML_AS_REQUIRE(
            reg,
            engine->RegisterObjectMethod(
                "HUDState", "int get_ConfiguredMode() const",
                ScriptStringInterop::GenericObjectFirstFunctionPtr<
                    &GetField<BML_UIHUDState, int, &BML_UIHUDState::ConfiguredMode>>(),
                asCALL_GENERIC),
            "HUDState::ConfiguredMode");
        BML_AS_REQUIRE(
            reg,
            engine->RegisterObjectMethod(
                "HUDState", "int get_EffectiveMode() const",
                ScriptStringInterop::GenericObjectFirstFunctionPtr<
                    &GetField<BML_UIHUDState, int, &BML_UIHUDState::EffectiveMode>>(),
                asCALL_GENERIC),
            "HUDState::EffectiveMode");
        BML_AS_REQUIRE(
            reg,
            engine->RegisterObjectMethod(
                "HUDState", "int get_Mode() const",
                ScriptStringInterop::GenericObjectFirstFunctionPtr<
                    &GetField<BML_UIHUDState, int, &BML_UIHUDState::ConfiguredMode>>(),
                asCALL_GENERIC),
            "HUDState::Mode");

        BML_AS_REQUIRE(
            reg,
            engine->RegisterObjectMethod(
                "UIInputCapture", "bool get_WantCaptureMouse() const",
                ScriptStringInterop::GenericObjectFirstFunctionPtr<
                    &GetField<HUD::InputCapture, bool, &HUD::InputCapture::WantCaptureMouse>>(),
                asCALL_GENERIC),
            "UIInputCapture::WantCaptureMouse");
        BML_AS_REQUIRE(
            reg,
            engine->RegisterObjectMethod(
                "UIInputCapture", "bool get_WantCaptureKeyboard() const",
                ScriptStringInterop::GenericObjectFirstFunctionPtr<
                    &GetField<HUD::InputCapture, bool, &HUD::InputCapture::WantCaptureKeyboard>>(),
                asCALL_GENERIC),
            "UIInputCapture::WantCaptureKeyboard");

        BML_AS_REQUIRE(reg,
                       engine->RegisterObjectMethod("HUD", "bool IsValid() const",
                                                    BML_AS_GENERIC_METHOD(&ScriptHudView::IsValid),
                                                    asCALL_GENERIC),
                       "HUD::IsValid");
        BML_AS_REQUIRE(
            reg,
            engine->RegisterObjectMethod("HUD", "void ShowMessage(const string &in message) const",
                                         BML_AS_GENERIC_METHOD(&ScriptHudView::ShowMessage),
                                         asCALL_GENERIC),
            "HUD::ShowMessage");
        BML_AS_REQUIRE(reg,
                       engine->RegisterObjectMethod(
                           "HUD", "int ClearMessages() const",
                           BML_AS_GENERIC_METHOD(&ScriptHudView::ClearMessages), asCALL_GENERIC),
                       "HUD::ClearMessages");
        BML_AS_REQUIRE(reg,
                       engine->RegisterObjectMethod(
                           "HUD", "int ReadState(HUDState &out state) const",
                           BML_AS_GENERIC_METHOD(&ScriptHudView::ReadState), asCALL_GENERIC),
                       "HUD::ReadState");
        BML_AS_REQUIRE(reg,
                       engine->RegisterObjectMethod(
                           "HUD", "int ConfiguredMode(int &out mode) const",
                           BML_AS_GENERIC_METHOD(&ScriptHudView::ConfiguredMode), asCALL_GENERIC),
                       "HUD::ConfiguredMode");
        BML_AS_REQUIRE(reg,
                       engine->RegisterObjectMethod(
                           "HUD", "int EffectiveMode(int &out mode) const",
                           BML_AS_GENERIC_METHOD(&ScriptHudView::EffectiveMode), asCALL_GENERIC),
                       "HUD::EffectiveMode");
        BML_AS_REQUIRE(reg,
                       engine->RegisterObjectMethod("HUD", "int Mode(int &out mode) const",
                                                    BML_AS_GENERIC_METHOD(&ScriptHudView::Mode),
                                                    asCALL_GENERIC),
                       "HUD::Mode");
        BML_AS_REQUIRE(reg,
                       engine->RegisterObjectMethod("HUD", "int SetMode(int mode) const",
                                                    BML_AS_GENERIC_METHOD(&ScriptHudView::SetMode),
                                                    asCALL_GENERIC),
                       "HUD::SetMode");
        BML_AS_REQUIRE(reg,
                       engine->RegisterObjectMethod("HUD", "int ShowTitle(bool visible) const",
                                                    BML_AS_GENERIC_METHOD(&ScriptHudView::ShowTitle),
                                                    asCALL_GENERIC),
                       "HUD::ShowTitle");
        BML_AS_REQUIRE(reg,
                       engine->RegisterObjectMethod("HUD", "int ShowFPS(bool visible) const",
                                                    BML_AS_GENERIC_METHOD(&ScriptHudView::ShowFPS),
                                                    asCALL_GENERIC),
                       "HUD::ShowFPS");
        BML_AS_REQUIRE(
            reg,
            engine->RegisterObjectMethod("HUD", "int ShowSRTimer(bool visible) const",
                                         BML_AS_GENERIC_METHOD(&ScriptHudView::ShowSRTimer),
                                         asCALL_GENERIC),
            "HUD::ShowSRTimer");
        BML_AS_REQUIRE(
            reg,
            engine->RegisterObjectMethod("HUD", "int ClearTitleOverride() const",
                                         BML_AS_GENERIC_METHOD(&ScriptHudView::ClearTitleOverride),
                                         asCALL_GENERIC),
            "HUD::ClearTitleOverride");
        BML_AS_REQUIRE(
            reg,
            engine->RegisterObjectMethod("HUD", "int ClearFPSOverride() const",
                                         BML_AS_GENERIC_METHOD(&ScriptHudView::ClearFPSOverride),
                                         asCALL_GENERIC),
            "HUD::ClearFPSOverride");
        BML_AS_REQUIRE(
            reg,
            engine->RegisterObjectMethod("HUD", "int ClearSRTimerOverride() const",
                                         BML_AS_GENERIC_METHOD(&ScriptHudView::ClearSRTimerOverride),
                                         asCALL_GENERIC),
            "HUD::ClearSRTimerOverride");
        BML_AS_REQUIRE(reg,
                       engine->RegisterObjectMethod(
                           "HUD", "int ClearOverrides() const",
                           BML_AS_GENERIC_METHOD(&ScriptHudView::ClearOverrides), asCALL_GENERIC),
                       "HUD::ClearOverrides");
        BML_AS_REQUIRE(
            reg,
            engine->RegisterObjectMethod("HUD", "int ReadInputCapture(UIInputCapture &out capture) const",
                                         BML_AS_GENERIC_METHOD(&ScriptHudView::ReadInputCapture),
                                         asCALL_GENERIC),
            "HUD::ReadInputCapture");

        BML_AS_REQUIRE(reg,
                       engine->RegisterObjectMethod("Menu", "bool IsValid() const",
                                                    BML_AS_GENERIC_METHOD(&ScriptMenuView::IsValid),
                                                    asCALL_GENERIC),
                       "Menu::IsValid");
        BML_AS_REQUIRE(
            reg,
            engine->RegisterObjectMethod(
                "Menu",
                "int RegisterPage(const MenuPageDefinition &in definition, MenuPageDraw@+ draw, "
                "MenuPageEnter@+ enter = null, MenuPageLeave@+ leave = null) const",
                BML_AS_GENERIC_METHOD(&ScriptMenuView::RegisterPageNoHandle), asCALL_GENERIC),
            "Menu::RegisterPage");
        BML_AS_REQUIRE(
            reg,
            engine->RegisterObjectMethod(
                "Menu",
                "int RegisterPage(const MenuPageDefinition &in definition, MenuPageDraw@+ draw, "
                "MenuPageHandle@ &out page, MenuPageEnter@+ enter = null, MenuPageLeave@+ leave = "
                "null) const",
                BML_AS_GENERIC_METHOD(&ScriptMenuView::RegisterPageWithHandle), asCALL_GENERIC),
            "Menu::RegisterPage(handle)");
        BML_AS_REQUIRE(reg,
                       engine->RegisterObjectMethod(
                           "Menu", "int OpenModsMenu() const",
                           BML_AS_GENERIC_METHOD(&ScriptMenuView::OpenModsMenu), asCALL_GENERIC),
                       "Menu::OpenModsMenu");
        BML_AS_REQUIRE(reg,
                       engine->RegisterObjectMethod(
                           "Menu", "int CloseModsMenu() const",
                           BML_AS_GENERIC_METHOD(&ScriptMenuView::CloseModsMenu), asCALL_GENERIC),
                       "Menu::CloseModsMenu");
        BML_AS_REQUIRE(reg,
                       engine->RegisterObjectMethod(
                           "Menu", "int OpenMapMenu() const",
                           BML_AS_GENERIC_METHOD(&ScriptMenuView::OpenMapMenu), asCALL_GENERIC),
                       "Menu::OpenMapMenu");
        BML_AS_REQUIRE(reg,
                       engine->RegisterObjectMethod(
                           "Menu", "int CloseMapMenu() const",
                           BML_AS_GENERIC_METHOD(&ScriptMenuView::CloseMapMenu), asCALL_GENERIC),
                       "Menu::CloseMapMenu");
    }

    {
        ScopedScriptNamespace ns(engine, "BML::Bui");
        BML_AS_REQUIRE(reg, ns.Status(), "namespace BML::Bui");

        if (RegisterRefMethods<ScriptBuiView>(reg, "View") < 0)
            return asERROR;

#define BML_AS_BUI_METHOD(decl, fn, diag)                                                          \
    BML_AS_REQUIRE(reg,                                                                            \
                   engine->RegisterObjectMethod("View", decl, BML_AS_GENERIC_METHOD(fn),           \
                                                asCALL_GENERIC),                                   \
                   diag)

        BML_AS_BUI_METHOD("bool IsValid() const", &ScriptBuiView::IsValid, "BML::Bui::View::IsValid");
        BML_AS_BUI_METHOD("void SetCursorCoord(float x, float y) const",
                          &ScriptBuiView::SetCursorCoord, "BML::Bui::View::SetCursorCoord");
        BML_AS_BUI_METHOD("float CoordToPixelX(float x) const", &ScriptBuiView::CoordToPixelX,
                          "BML::Bui::View::CoordToPixelX");
        BML_AS_BUI_METHOD("float CoordToPixelY(float y) const", &ScriptBuiView::CoordToPixelY,
                          "BML::Bui::View::CoordToPixelY");
        BML_AS_BUI_METHOD("float GetMenuPosX() const", &ScriptBuiView::GetMenuPosX,
                          "BML::Bui::View::GetMenuPosX");
        BML_AS_BUI_METHOD("float GetMenuPosY() const", &ScriptBuiView::GetMenuPosY,
                          "BML::Bui::View::GetMenuPosY");
        BML_AS_BUI_METHOD("float GetMenuSizeX() const", &ScriptBuiView::GetMenuSizeX,
                          "BML::Bui::View::GetMenuSizeX");
        BML_AS_BUI_METHOD("float GetMenuSizeY() const", &ScriptBuiView::GetMenuSizeY,
                          "BML::Bui::View::GetMenuSizeY");
        BML_AS_BUI_METHOD("bool MainButton(const string &in label) const",
                          &ScriptBuiView::MainButton, "BML::Bui::View::MainButton");
        BML_AS_BUI_METHOD("bool OkButton(const string &in label) const", &ScriptBuiView::OkButton,
                          "BML::Bui::View::OkButton");
        BML_AS_BUI_METHOD("bool BackButton(const string &in label) const",
                          &ScriptBuiView::BackButton, "BML::Bui::View::BackButton");
        BML_AS_BUI_METHOD("bool OptionButton(const string &in label) const",
                          &ScriptBuiView::OptionButton, "BML::Bui::View::OptionButton");
        BML_AS_BUI_METHOD("bool LevelButton(const string &in label) const",
                          &ScriptBuiView::LevelButton, "BML::Bui::View::LevelButton");
        BML_AS_BUI_METHOD("bool LevelButton(const string &in label, bool &inout selected) const",
                          &ScriptBuiView::LevelButtonSelected,
                          "BML::Bui::View::LevelButton(selected)");
        BML_AS_BUI_METHOD("bool SmallButton(const string &in label) const",
                          &ScriptBuiView::SmallButton, "BML::Bui::View::SmallButton");
        BML_AS_BUI_METHOD("bool SmallButton(const string &in label, bool &inout selected) const",
                          &ScriptBuiView::SmallButtonSelected,
                          "BML::Bui::View::SmallButton(selected)");
        BML_AS_BUI_METHOD("bool LeftButton(const string &in label) const",
                          &ScriptBuiView::LeftButton, "BML::Bui::View::LeftButton");
        BML_AS_BUI_METHOD("bool RightButton(const string &in label) const",
                          &ScriptBuiView::RightButton, "BML::Bui::View::RightButton");
        BML_AS_BUI_METHOD("bool PlusButton(const string &in label) const",
                          &ScriptBuiView::PlusButton, "BML::Bui::View::PlusButton");
        BML_AS_BUI_METHOD("bool MinusButton(const string &in label) const",
                          &ScriptBuiView::MinusButton, "BML::Bui::View::MinusButton");
        BML_AS_BUI_METHOD(
            "bool KeyButton(const string &in label, bool &inout toggled, int &inout keyChord) const",
            &ScriptBuiView::KeyButton, "BML::Bui::View::KeyButton");
        BML_AS_BUI_METHOD(
            "void Title(const string &in text, float y = 0.13f, float scale = 1.5f) const",
            &ScriptBuiView::Title, "BML::Bui::View::Title");
        BML_AS_BUI_METHOD(
            "void WrappedText(const string &in text, float width, float baseX = 0.0f, float scale = 1.0f) const",
            &ScriptBuiView::WrappedText, "BML::Bui::View::WrappedText");
        BML_AS_BUI_METHOD("bool NavLeft(float x = 0.36f, float y = 0.124f) const",
                          &ScriptBuiView::NavLeft, "BML::Bui::View::NavLeft");
        BML_AS_BUI_METHOD("bool NavRight(float x = 0.6038f, float y = 0.124f) const",
                          &ScriptBuiView::NavRight, "BML::Bui::View::NavRight");
        BML_AS_BUI_METHOD("bool NavBack(float x = 0.4031f, float y = 0.85f) const",
                          &ScriptBuiView::NavBack, "BML::Bui::View::NavBack");
        BML_AS_BUI_METHOD("bool YesNoButton(const string &in label, bool &inout value) const",
                          &ScriptBuiView::YesNoButton, "BML::Bui::View::YesNoButton");
        BML_AS_BUI_METHOD(
            "bool RadioButtonText(const string &in label, int &inout currentItem, const string &in items) const",
            &ScriptBuiView::RadioButtonText, "BML::Bui::View::RadioButtonText");
        BML_AS_BUI_METHOD(
            "bool InputTextButton(const string &in label, string &inout value, int maxLength = 256) const",
            &ScriptBuiView::InputTextButton, "BML::Bui::View::InputTextButton");
        BML_AS_BUI_METHOD(
            "bool InputIntButton(const string &in label, int &inout value, int step = 1, int stepFast = 100) const",
            &ScriptBuiView::InputIntButton, "BML::Bui::View::InputIntButton");
        BML_AS_BUI_METHOD(
            "bool InputFloatButton(const string &in label, float &inout value, float step = 0.0f, float stepFast = 0.0f) const",
            &ScriptBuiView::InputFloatButton, "BML::Bui::View::InputFloatButton");
        BML_AS_BUI_METHOD("bool ColorButton(const string &in label, ImVec4 &inout color) const",
                          &ScriptBuiView::ColorButton, "BML::Bui::View::ColorButton");
        BML_AS_BUI_METHOD(
            "bool SearchBar(string &inout text, float x = 0.4f, float y = 0.18f, float width = 0.2f) const",
            &ScriptBuiView::SearchBar, "BML::Bui::View::SearchBar");
        BML_AS_BUI_METHOD("void PlayMenuClickSound() const", &ScriptBuiView::PlayMenuClickSound,
                          "BML::Bui::View::PlayMenuClickSound");
        BML_AS_BUI_METHOD("bool SetKeyChordFromIO(int &inout keyChord) const",
                          &ScriptBuiView::SetKeyChordFromIO, "BML::Bui::View::SetKeyChordFromIO");
        BML_AS_BUI_METHOD("float GetButtonSizeX(ButtonType type) const",
                          &ScriptBuiView::GetButtonSizeX, "BML::Bui::View::GetButtonSizeX");
        BML_AS_BUI_METHOD("float GetButtonSizeY(ButtonType type) const",
                          &ScriptBuiView::GetButtonSizeY, "BML::Bui::View::GetButtonSizeY");
        BML_AS_BUI_METHOD("float GetButtonIndent(ButtonType type) const",
                          &ScriptBuiView::GetButtonIndent, "BML::Bui::View::GetButtonIndent");
#undef BML_AS_BUI_METHOD

        // Pure stateless helpers remain context/frame-free in BML::Bui.
        BML_AS_REQUIRE(reg,
                       engine->RegisterGlobalFunction(
                           "int CalcPageCount(int totalCount, int pageSize)",
                           asFUNCTION(PureCalcPageCount), asCALL_CDECL),
                       "BML::Bui::CalcPageCount");
        BML_AS_REQUIRE(reg,
                       engine->RegisterGlobalFunction("bool CanPrevPage(int pageIndex)",
                                                      asFUNCTION(PureCanPrevPage), asCALL_CDECL),
                       "BML::Bui::CanPrevPage");
        BML_AS_REQUIRE(reg,
                       engine->RegisterGlobalFunction(
                           "bool CanNextPage(int pageIndex, int totalCount, int pageSize)",
                           asFUNCTION(PureCanNextPage), asCALL_CDECL),
                       "BML::Bui::CanNextPage");
        BML_AS_REQUIRE(reg,
                       engine->RegisterGlobalFunction("int CKKeyToImGuiKey(CKKEYBOARD key)",
                                                      asFUNCTION(PureCKKeyToImGuiKey),
                                                      asCALL_CDECL),
                       "BML::Bui::CKKeyToImGuiKey");
        BML_AS_REQUIRE(reg,
                       engine->RegisterGlobalFunction("CKKEYBOARD ImGuiKeyToCKKey(int key)",
                                                      asFUNCTION(PureImGuiKeyToCKKey),
                                                      asCALL_CDECL),
                       "BML::Bui::ImGuiKeyToCKKey");
        BML_AS_REQUIRE(reg,
                       engine->RegisterGlobalFunction("string KeyChordToString(int keyChord)",
                                                      BML_AS_GENERIC_FUNCTION(&PureKeyChordToString),
                                                      asCALL_GENERIC),
                       "BML::Bui::KeyChordToString");
        BML_AS_REQUIRE(reg,
                       engine->RegisterGlobalFunction("float GetButtonSizeCoordX(ButtonType type)",
                                                      asFUNCTION(PureGetButtonSizeCoordX),
                                                      asCALL_CDECL),
                       "BML::Bui::GetButtonSizeCoordX");
        BML_AS_REQUIRE(reg,
                       engine->RegisterGlobalFunction("float GetButtonSizeCoordY(ButtonType type)",
                                                      asFUNCTION(PureGetButtonSizeCoordY),
                                                      asCALL_CDECL),
                       "BML::Bui::GetButtonSizeCoordY");
        BML_AS_REQUIRE(reg,
                       engine->RegisterGlobalFunction("float GetButtonIndentCoord(ButtonType type)",
                                                      asFUNCTION(PureGetButtonIndentCoord),
                                                      asCALL_CDECL),
                       "BML::Bui::GetButtonIndentCoord");
    }

    return asSUCCESS;
} catch (const std::bad_alloc &) {
    return reg.Fail("Out of memory registering BML AngelScript UI members.", asOUT_OF_MEMORY);
} catch (...) {
    return reg.Fail("Unexpected error registering BML AngelScript UI members.", asERROR);
}

} // namespace BML
