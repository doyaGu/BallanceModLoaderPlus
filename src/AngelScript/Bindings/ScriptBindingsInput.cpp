#include "AngelScript/Bindings/ScriptBindingsInput.h"

#include <algorithm>
#include <cstdint>
#include <memory>
#include <new>
#include <string>

#include "AngelScript/Bindings/ScriptBindingContext.h"
#include "AngelScript/Bindings/ScriptBindingHelpers.h"
#include "AngelScript/ScriptFunctionSupport.h"
#include "AngelScript/ScriptMod.h"
#include "AngelScript/ScriptRuntimeScope.h"
#include "AngelScript/ScriptStringInterop.h"
#include "BML/Input.hpp"
#include "Loader/ModContext.h"

namespace BML {
namespace {

using Bindings::GetBoolField;
using Bindings::GetField;
using Bindings::NativeContext;
using Bindings::PublishResult;
using Bindings::RegisterRefMethods;
using Bindings::RegisterValueMethods;
using Bindings::RegisterValueType;

class KeyboardState {
public:
    std::shared_ptr<const Api::InputApi::Keyboard> Value;
    void AddRef() { ++m_References; }
    void Release() {
        if (!--m_References)
            delete this;
    }
    bool IsValid() const { return Value != nullptr; }
    bool Attached() const { return Value && Value->Attached; }
    bool RepetitionEnabled() const { return Value && Value->Repetition; }
    uint32_t KeyCount() const { return Value ? uint32_t(Value->Keys.size()) : 0; }
    uint32_t EventCount() const { return Value ? uint32_t(Value->Events.size()) : 0; }
    int ReadKey(uint32_t key, BML_InputKeyState &out) const try {
        if (!Value)
            return BML_ERROR_INVALID_HANDLE;
        if (key >= Value->Keys.size())
            return BML_ERROR_INVALID_PARAMETER;
        out = Value->Keys[key];
        return BML_OK;
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
    int ReadEvent(uint32_t index, BML_InputKeyEvent &out) const try {
        if (!Value)
            return BML_ERROR_INVALID_HANDLE;
        if (index >= Value->Events.size())
            return BML_ERROR_NOT_FOUND;
        out = Value->Events[index];
        return BML_OK;
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
    bool IsKeyDown(uint32_t key) const { return Value && key < 256 && Value->Keys[key].Down; }
    bool IsKeyUp(uint32_t key) const { return !Value || key >= 256 || Value->Keys[key].Up; }
    bool IsKeyPressed(uint32_t key) const {
        return Value && key < 256 && Value->Keys[key].Pressed;
    }
    bool IsKeyReleased(uint32_t key) const {
        return Value && key < 256 && Value->Keys[key].Released;
    }
    bool IsKeyToggled(uint32_t key) const {
        return Value && key < 256 && Value->Keys[key].Toggled;
    }

private:
    unsigned m_References = 1;
};

class InputBlock final {
public:
    explicit InputBlock(const std::shared_ptr<ScriptRuntimeScope> &scope)
        : Control(std::make_shared<ScriptControlTicket>(scope)) {}
    void AddRef() { ++m_References; }
    void Release() {
        if (!--m_References)
            delete this;
    }

    BML_InputBlockHandle Handle = 0;
    std::shared_ptr<ScriptControlTicket> Control;

    bool IsValid() const {
        return Control && !Control->Terminal && ScriptRuntimeAccess(*Control).Code() == BML_OK;
    }
    int ReleaseBlock() try {
        if (!Control)
            return BML_ERROR_INVALID_HANDLE;
        ScriptRuntimeAccess access(*Control, true);
        if (access.Code() != BML_OK)
            return access.Code();
        if (Control->Terminal)
            return BML_ERROR_INVALID_HANDLE;
        const int code = access.Context().GetInputApi().ReleaseBlock(
            access.Context(), access.Owner().Registration(), Handle);
        if (code == BML_OK) {
            Control->Terminal = true;
            auto &blocks = access.Scope()->Blocks;
            blocks.erase(std::remove_if(blocks.begin(), blocks.end(),
                                        [&](const auto &entry) { return entry.first == Handle; }),
                         blocks.end());
        }
        return code;
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }

private:
    unsigned m_References = 1;
};

} // namespace

class ScriptInputView final : public ScriptView {
public:
    using ScriptView::ScriptView;
    int ReadKeyboard(KeyboardState *&out, uint32_t flags) const try {
        out = nullptr;
        ScriptRuntimeAccess access(Ticket);
        if (access.Code() != BML_OK)
            return access.Code();
        auto value = std::make_unique<KeyboardState>();
        const int code =
            access.Context().GetInputApi().ShareKeyboard(access.Context(), flags, value->Value);
        if (code == BML_OK)
            out = value.release();
        return code;
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
    int ReadMouse(BML_InputMouseState &out, uint32_t flags) const try {
        ScriptRuntimeAccess access(Ticket);
        return access.Code() == BML_OK
                   ? PublishResult(
                         NativeContext(access).Input().Mouse(static_cast<Input::ReadFlags>(flags)),
                         out)
                   : access.Code();
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
    int ReadJoystick(uint32_t index, BML_InputJoystickState &out, uint32_t flags) const try {
        ScriptRuntimeAccess access(Ticket);
        return access.Code() == BML_OK
                   ? PublishResult(NativeContext(access).Input().Joystick(
                                       index, static_cast<Input::ReadFlags>(flags)),
                                   out)
                   : access.Code();
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
    int GetKeyName(uint32_t key, std::string &out) const try {
        ScriptRuntimeAccess access(Ticket);
        return access.Code() == BML_OK
                   ? PublishResult(NativeContext(access).Input().KeyName(static_cast<Key>(key)), out)
                   : access.Code();
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
    int GetKeyFromName(const std::string &name, uint32_t &out) const try {
        ScriptRuntimeAccess access(Ticket);
        if (access.Code() != BML_OK)
            return access.Code();
        auto result = NativeContext(access).Input().KeyFromName(name);
        if (!result)
            return result.Code();
        out = static_cast<uint32_t>(result.Value());
        return BML_OK;
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
    int EnableKeyboardRepetition(bool enabled) const try {
        ScriptRuntimeAccess access(Ticket);
        if (const int admission = access.CheckMutatingAdmission(); admission != BML_OK)
            return admission;
        if (access.Owner().IsStaging()) {
            if (!access.Context().GetInputManager())
                return BML_ERROR_UNAVAILABLE;
            access.Scope()->KeyboardRepetition = enabled;
            return BML_OK;
        }
        return NativeContext(access).Input().EnableKeyboardRepetition(enabled).Code();
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
    int AcquireBlock(uint32_t mask, InputBlock *&out) const try {
        out = nullptr;
        ScriptRuntimeAccess access(Ticket);
        if (const int admission = access.CheckMutatingAdmission(); admission != BML_OK)
            return admission;
        auto value = std::make_unique<InputBlock>(access.Scope());
        auto &blocks = access.Scope()->Blocks;
        blocks.reserve(blocks.size() + 1);
        const int code = access.Context().GetInputApi().AcquireBlock(
            access.Context(), access.Owner().Registration(), mask, &value->Handle,
            access.Owner().IsStaging());
        if (code == BML_OK) {
            blocks.emplace_back(value->Handle, value->Control);
            out = value.release();
        }
        return code;
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
    int BlockCount(uint32_t device, uint32_t &out) const try {
        ScriptRuntimeAccess access(Ticket);
        return access.Code() == BML_OK
                   ? PublishResult(
                         NativeContext(access).Input().BlockCount(static_cast<InputDevice>(device)),
                         out)
                   : access.Code();
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
    bool IsKeyDown(uint32_t key, uint32_t flags) const {
        ScriptRuntimeAccess access(Ticket);
        return access.Code() == BML_OK &&
               NativeContext(access).Input().IsKeyDown(static_cast<BML::Key>(key),
                                                       static_cast<Input::ReadFlags>(flags));
    }
    bool IsKeyUp(uint32_t key, uint32_t flags) const {
        ScriptRuntimeAccess access(Ticket);
        return access.Code() != BML_OK ||
               NativeContext(access).Input().IsKeyUp(static_cast<BML::Key>(key),
                                                     static_cast<Input::ReadFlags>(flags));
    }
    bool IsKeyPressed(uint32_t key, uint32_t flags) const {
        ScriptRuntimeAccess access(Ticket);
        return access.Code() == BML_OK &&
               NativeContext(access).Input().IsKeyPressed(static_cast<BML::Key>(key),
                                                          static_cast<Input::ReadFlags>(flags));
    }
    bool IsKeyReleased(uint32_t key, uint32_t flags) const {
        ScriptRuntimeAccess access(Ticket);
        return access.Code() == BML_OK &&
               NativeContext(access).Input().IsKeyReleased(static_cast<BML::Key>(key),
                                                           static_cast<Input::ReadFlags>(flags));
    }
    bool IsKeyToggled(uint32_t key, uint32_t flags) const {
        ScriptRuntimeAccess access(Ticket);
        return access.Code() == BML_OK &&
               NativeContext(access).Input().IsKeyToggled(static_cast<BML::Key>(key),
                                                          static_cast<Input::ReadFlags>(flags));
    }
    int SetPaused(bool enabled) const try {
        ScriptRuntimeAccess access(Ticket);
        return access.Code() == BML_OK ? NativeContext(access).Input().SetPaused(enabled).Code()
                                       : access.Code();
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
    int ReadCursor(BML_InputCursorState &out) const try {
        ScriptRuntimeAccess access(Ticket);
        return access.Code() == BML_OK ? PublishResult(NativeContext(access).Input().Cursor(), out)
                                       : access.Code();
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
    int ShowCursor(bool enabled) const try {
        ScriptRuntimeAccess access(Ticket);
        return access.Code() == BML_OK ? NativeContext(access).Input().ShowCursor(enabled).Code()
                                       : access.Code();
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
    int SetSystemCursor(uint32_t shape) const try {
        ScriptRuntimeAccess access(Ticket);
        return access.Code() == BML_OK
                   ? NativeContext(access).Input().SetSystemCursor(static_cast<CursorShape>(shape)).Code()
                   : access.Code();
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
};

ScriptInputView *AttachScriptInputView(ScriptRuntimeScope &scope,
                                       const std::shared_ptr<ScriptRuntimeScope> &self) {
    return Bindings::AttachOwnedView(scope, self, &ScriptRuntimeScope::Input);
}

int RegisterScriptInputTypes(ScriptRegistrationContext &reg) try {
    asIScriptEngine *engine = reg.Engine();
    ScopedScriptNamespace ns(engine, "BML");
    BML_AS_REQUIRE(reg, ns.Status(), "namespace BML");

    BML_AS_REQUIRE(reg, engine->RegisterEnum("InputReadFlags"), "enum InputReadFlags");
    BML_AS_REQUIRE(reg, engine->RegisterEnumValue("InputReadFlags", "INPUT_RAW", BML_INPUT_RAW),
                   "InputReadFlags::INPUT_RAW");

    if (RegisterValueType<BML_InputKeyState>(reg, "KeyState") < 0)
        return asERROR;
    if (RegisterValueType<BML_InputKeyEvent>(reg, "KeyEvent") < 0)
        return asERROR;
    if (RegisterValueType<BML_InputMouseState>(reg, "MouseState") < 0)
        return asERROR;
    if (RegisterValueType<BML_InputJoystickState>(reg, "JoystickState") < 0)
        return asERROR;
    if (RegisterValueType<BML_InputCursorState>(reg, "CursorState") < 0)
        return asERROR;

    BML_AS_REQUIRE(reg, engine->RegisterObjectType("Input", 0, asOBJ_REF), "class Input");
    BML_AS_REQUIRE(reg, engine->RegisterObjectType("InputBlockHandle", 0, asOBJ_REF),
                   "class InputBlockHandle");
    BML_AS_REQUIRE(reg, engine->RegisterObjectType("KeyboardState", 0, asOBJ_REF),
                   "class KeyboardState");
    return asSUCCESS;
} catch (const std::bad_alloc &) {
    return reg.Fail("Out of memory registering BML AngelScript input types.", asOUT_OF_MEMORY);
} catch (...) {
    return reg.Fail("Unexpected error registering BML AngelScript input types.", asERROR);
}

int RegisterScriptInputMembers(ScriptRegistrationContext &reg) try {
    asIScriptEngine *engine = reg.Engine();
    ScopedScriptNamespace ns(engine, "BML");
    BML_AS_REQUIRE(reg, ns.Status(), "namespace BML");

    if (RegisterValueMethods<BML_InputKeyState>(reg, "KeyState") < 0)
        return asERROR;
    if (RegisterValueMethods<BML_InputKeyEvent>(reg, "KeyEvent") < 0)
        return asERROR;
    if (RegisterValueMethods<BML_InputMouseState>(reg, "MouseState") < 0)
        return asERROR;
    if (RegisterValueMethods<BML_InputJoystickState>(reg, "JoystickState") < 0)
        return asERROR;
    if (RegisterValueMethods<BML_InputCursorState>(reg, "CursorState") < 0)
        return asERROR;

    if (RegisterRefMethods<ScriptInputView>(reg, "Input") < 0)
        return asERROR;
    if (RegisterRefMethods<InputBlock>(reg, "InputBlockHandle") < 0)
        return asERROR;
    if (RegisterRefMethods<KeyboardState>(reg, "KeyboardState") < 0)
        return asERROR;

    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod("Input", "bool IsValid() const",
                                                BML_AS_GENERIC_METHOD(&ScriptInputView::IsValid),
                                                asCALL_GENERIC),
                   "Input::IsValid");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod(
                       "Input", "int ReadKeyboard(KeyboardState@ &out state, uint flags = 0) const",
                       BML_AS_GENERIC_METHOD(&ScriptInputView::ReadKeyboard), asCALL_GENERIC),
                   "Input::ReadKeyboard");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod(
                       "Input", "int ReadMouse(MouseState &out state, uint flags = 0) const",
                       BML_AS_GENERIC_METHOD(&ScriptInputView::ReadMouse), asCALL_GENERIC),
                   "Input::ReadMouse");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod(
                       "Input",
                       "int ReadJoystick(uint index, JoystickState &out state, uint flags = 0) const",
                       BML_AS_GENERIC_METHOD(&ScriptInputView::ReadJoystick), asCALL_GENERIC),
                   "Input::ReadJoystick");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod(
                       "Input", "int KeyName(Key key, string &out name) const",
                       BML_AS_GENERIC_METHOD(&ScriptInputView::GetKeyName), asCALL_GENERIC),
                   "Input::KeyName");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod(
                       "Input", "int KeyFromName(const string &in name, Key &out key) const",
                       BML_AS_GENERIC_METHOD(&ScriptInputView::GetKeyFromName), asCALL_GENERIC),
                   "Input::KeyFromName");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod("Input", "bool IsKeyDown(Key key, uint flags = 0) const",
                                                BML_AS_GENERIC_METHOD(&ScriptInputView::IsKeyDown),
                                                asCALL_GENERIC),
                   "Input::IsKeyDown");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod("Input", "bool IsKeyUp(Key key, uint flags = 0) const",
                                                BML_AS_GENERIC_METHOD(&ScriptInputView::IsKeyUp),
                                                asCALL_GENERIC),
                   "Input::IsKeyUp");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod("Input", "bool IsKeyPressed(Key key, uint flags = 0) const",
                                                BML_AS_GENERIC_METHOD(&ScriptInputView::IsKeyPressed),
                                                asCALL_GENERIC),
                   "Input::IsKeyPressed");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod("Input", "bool IsKeyReleased(Key key, uint flags = 0) const",
                                                BML_AS_GENERIC_METHOD(&ScriptInputView::IsKeyReleased),
                                                asCALL_GENERIC),
                   "Input::IsKeyReleased");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod("Input", "bool IsKeyToggled(Key key, uint flags = 0) const",
                                                BML_AS_GENERIC_METHOD(&ScriptInputView::IsKeyToggled),
                                                asCALL_GENERIC),
                   "Input::IsKeyToggled");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod(
                       "Input", "int EnableKeyboardRepetition(bool enable = true) const",
                       BML_AS_GENERIC_METHOD(&ScriptInputView::EnableKeyboardRepetition),
                       asCALL_GENERIC),
                   "Input::EnableKeyboardRepetition");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod(
                       "Input", "int AcquireBlock(uint mask, InputBlockHandle@ &out block) const",
                       BML_AS_GENERIC_METHOD(&ScriptInputView::AcquireBlock), asCALL_GENERIC),
                   "Input::AcquireBlock");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod(
                       "Input", "int BlockCount(InputDevice device, uint &out count) const",
                       BML_AS_GENERIC_METHOD(&ScriptInputView::BlockCount), asCALL_GENERIC),
                   "Input::BlockCount");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod("Input", "int SetPaused(bool pause) const",
                                                BML_AS_GENERIC_METHOD(&ScriptInputView::SetPaused),
                                                asCALL_GENERIC),
                   "Input::SetPaused");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod("Input", "int ReadCursor(CursorState &out state) const",
                                                BML_AS_GENERIC_METHOD(&ScriptInputView::ReadCursor),
                                                asCALL_GENERIC),
                   "Input::ReadCursor");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod("Input", "int ShowCursor(bool visible) const",
                                                BML_AS_GENERIC_METHOD(&ScriptInputView::ShowCursor),
                                                asCALL_GENERIC),
                   "Input::ShowCursor");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod("Input", "int SetSystemCursor(CursorPointer shape) const",
                                                BML_AS_GENERIC_METHOD(&ScriptInputView::SetSystemCursor),
                                                asCALL_GENERIC),
                   "Input::SetSystemCursor");

    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod("InputBlockHandle", "bool IsValid() const",
                                                BML_AS_GENERIC_METHOD(&InputBlock::IsValid),
                                                asCALL_GENERIC),
                   "InputBlockHandle::IsValid");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod("InputBlockHandle", "int Release()",
                                                BML_AS_GENERIC_METHOD(&InputBlock::ReleaseBlock),
                                                asCALL_GENERIC),
                   "InputBlockHandle::Release");

    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod("KeyboardState", "bool IsValid() const",
                                                BML_AS_GENERIC_METHOD(&KeyboardState::IsValid),
                                                asCALL_GENERIC),
                   "KeyboardState::IsValid");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod("KeyboardState", "bool get_Attached() const",
                                                BML_AS_GENERIC_METHOD(&KeyboardState::Attached),
                                                asCALL_GENERIC),
                   "KeyboardState::Attached");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod("KeyboardState", "bool get_RepetitionEnabled() const",
                                                BML_AS_GENERIC_METHOD(&KeyboardState::RepetitionEnabled),
                                                asCALL_GENERIC),
                   "KeyboardState::RepetitionEnabled");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod("KeyboardState", "uint get_KeyCount() const",
                                                BML_AS_GENERIC_METHOD(&KeyboardState::KeyCount),
                                                asCALL_GENERIC),
                   "KeyboardState::KeyCount");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod("KeyboardState", "uint get_EventCount() const",
                                                BML_AS_GENERIC_METHOD(&KeyboardState::EventCount),
                                                asCALL_GENERIC),
                   "KeyboardState::EventCount");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod("KeyboardState", "int ReadKey(uint key, KeyState &out state) const",
                                                BML_AS_GENERIC_METHOD(&KeyboardState::ReadKey),
                                                asCALL_GENERIC),
                   "KeyboardState::ReadKey");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod("KeyboardState", "int ReadKey(Key key, KeyState &out state) const",
                                                BML_AS_GENERIC_METHOD(&KeyboardState::ReadKey),
                                                asCALL_GENERIC),
                   "KeyboardState::ReadKey(Key)");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod("KeyboardState", "int ReadEvent(uint index, KeyEvent &out event) const",
                                                BML_AS_GENERIC_METHOD(&KeyboardState::ReadEvent),
                                                asCALL_GENERIC),
                   "KeyboardState::ReadEvent");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod("KeyboardState", "bool IsKeyDown(uint key) const",
                                                BML_AS_GENERIC_METHOD(&KeyboardState::IsKeyDown),
                                                asCALL_GENERIC),
                   "KeyboardState::IsKeyDown");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod("KeyboardState", "bool IsKeyDown(Key key) const",
                                                BML_AS_GENERIC_METHOD(&KeyboardState::IsKeyDown),
                                                asCALL_GENERIC),
                   "KeyboardState::IsKeyDown(Key)");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod("KeyboardState", "bool IsKeyUp(uint key) const",
                                                BML_AS_GENERIC_METHOD(&KeyboardState::IsKeyUp),
                                                asCALL_GENERIC),
                   "KeyboardState::IsKeyUp");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod("KeyboardState", "bool IsKeyUp(Key key) const",
                                                BML_AS_GENERIC_METHOD(&KeyboardState::IsKeyUp),
                                                asCALL_GENERIC),
                   "KeyboardState::IsKeyUp(Key)");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod("KeyboardState", "bool IsKeyPressed(uint key) const",
                                                BML_AS_GENERIC_METHOD(&KeyboardState::IsKeyPressed),
                                                asCALL_GENERIC),
                   "KeyboardState::IsKeyPressed");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod("KeyboardState", "bool IsKeyPressed(Key key) const",
                                                BML_AS_GENERIC_METHOD(&KeyboardState::IsKeyPressed),
                                                asCALL_GENERIC),
                   "KeyboardState::IsKeyPressed(Key)");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod("KeyboardState", "bool IsKeyReleased(uint key) const",
                                                BML_AS_GENERIC_METHOD(&KeyboardState::IsKeyReleased),
                                                asCALL_GENERIC),
                   "KeyboardState::IsKeyReleased");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod("KeyboardState", "bool IsKeyReleased(Key key) const",
                                                BML_AS_GENERIC_METHOD(&KeyboardState::IsKeyReleased),
                                                asCALL_GENERIC),
                   "KeyboardState::IsKeyReleased(Key)");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod("KeyboardState", "bool IsKeyToggled(uint key) const",
                                                BML_AS_GENERIC_METHOD(&KeyboardState::IsKeyToggled),
                                                asCALL_GENERIC),
                   "KeyboardState::IsKeyToggled");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod("KeyboardState", "bool IsKeyToggled(Key key) const",
                                                BML_AS_GENERIC_METHOD(&KeyboardState::IsKeyToggled),
                                                asCALL_GENERIC),
                   "KeyboardState::IsKeyToggled(Key)");

    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod(
                       "KeyState", "uint get_Key() const",
                       ScriptStringInterop::GenericObjectFirstFunctionPtr<
                           &GetField<BML_InputKeyState, uint32_t, &BML_InputKeyState::Key>>(),
                       asCALL_GENERIC),
                   "KeyState::Key");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod(
                       "KeyState", "bool get_Down() const",
                       ScriptStringInterop::GenericObjectFirstFunctionPtr<
                           &GetBoolField<BML_InputKeyState, &BML_InputKeyState::Down>>(),
                       asCALL_GENERIC),
                   "KeyState::Down");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod(
                       "KeyState", "bool get_Up() const",
                       ScriptStringInterop::GenericObjectFirstFunctionPtr<
                           &GetBoolField<BML_InputKeyState, &BML_InputKeyState::Up>>(),
                       asCALL_GENERIC),
                   "KeyState::Up");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod(
                       "KeyState", "bool get_Toggled() const",
                       ScriptStringInterop::GenericObjectFirstFunctionPtr<
                           &GetBoolField<BML_InputKeyState, &BML_InputKeyState::Toggled>>(),
                       asCALL_GENERIC),
                   "KeyState::Toggled");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod(
                       "KeyState", "bool get_Pressed() const",
                       ScriptStringInterop::GenericObjectFirstFunctionPtr<
                           &GetBoolField<BML_InputKeyState, &BML_InputKeyState::Pressed>>(),
                       asCALL_GENERIC),
                   "KeyState::Pressed");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod(
                       "KeyState", "bool get_Released() const",
                       ScriptStringInterop::GenericObjectFirstFunctionPtr<
                           &GetBoolField<BML_InputKeyState, &BML_InputKeyState::Released>>(),
                       asCALL_GENERIC),
                   "KeyState::Released");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod(
                       "KeyState", "uint get_DownTimestampMs() const",
                       ScriptStringInterop::GenericObjectFirstFunctionPtr<
                           &GetField<BML_InputKeyState, uint32_t, &BML_InputKeyState::DownTimestampMs>>(),
                       asCALL_GENERIC),
                   "KeyState::DownTimestampMs");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod(
                       "KeyState", "uint get_ToggledTimestampMs() const",
                       ScriptStringInterop::GenericObjectFirstFunctionPtr<
                           &GetField<BML_InputKeyState, uint32_t, &BML_InputKeyState::ToggledTimestampMs>>(),
                       asCALL_GENERIC),
                   "KeyState::ToggledTimestampMs");

    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod(
                       "KeyEvent", "uint get_Key() const",
                       ScriptStringInterop::GenericObjectFirstFunctionPtr<
                           &GetField<BML_InputKeyEvent, uint32_t, &BML_InputKeyEvent::Key>>(),
                       asCALL_GENERIC),
                   "KeyEvent::Key");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod(
                       "KeyEvent", "InputKeyEvent get_State() const",
                       ScriptStringInterop::GenericObjectFirstFunctionPtr<
                           &GetField<BML_InputKeyEvent, uint32_t, &BML_InputKeyEvent::State>>(),
                       asCALL_GENERIC),
                   "KeyEvent::State");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod(
                       "KeyEvent", "uint get_TimestampMs() const",
                       ScriptStringInterop::GenericObjectFirstFunctionPtr<
                           &GetField<BML_InputKeyEvent, uint32_t, &BML_InputKeyEvent::TimestampMs>>(),
                       asCALL_GENERIC),
                   "KeyEvent::TimestampMs");

    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod(
                       "MouseState", "bool get_Attached() const",
                       ScriptStringInterop::GenericObjectFirstFunctionPtr<
                           &GetBoolField<BML_InputMouseState, &BML_InputMouseState::Attached>>(),
                       asCALL_GENERIC),
                   "MouseState::Attached");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod(
                       "MouseState", "Vec2 get_ScreenPosition() const",
                       ScriptStringInterop::GenericObjectFirstFunctionPtr<
                           &GetField<BML_InputMouseState, BML_Vec2, &BML_InputMouseState::ScreenPosition>>(),
                       asCALL_GENERIC),
                   "MouseState::ScreenPosition");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod(
                       "MouseState", "Vec2 get_WindowPosition() const",
                       ScriptStringInterop::GenericObjectFirstFunctionPtr<
                           &GetField<BML_InputMouseState, BML_Vec2, &BML_InputMouseState::WindowPosition>>(),
                       asCALL_GENERIC),
                   "MouseState::WindowPosition");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod(
                       "MouseState", "Vec2 get_LastPosition() const",
                       ScriptStringInterop::GenericObjectFirstFunctionPtr<
                           &GetField<BML_InputMouseState, BML_Vec2, &BML_InputMouseState::LastPosition>>(),
                       asCALL_GENERIC),
                   "MouseState::LastPosition");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod(
                       "MouseState", "Vec3 get_RelativePosition() const",
                       ScriptStringInterop::GenericObjectFirstFunctionPtr<
                           &GetField<BML_InputMouseState, BML_Vec3, &BML_InputMouseState::RelativePosition>>(),
                       asCALL_GENERIC),
                   "MouseState::RelativePosition");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod(
                       "MouseState", "uint get_DownMask() const",
                       ScriptStringInterop::GenericObjectFirstFunctionPtr<
                           &GetField<BML_InputMouseState, uint32_t, &BML_InputMouseState::DownMask>>(),
                       asCALL_GENERIC),
                   "MouseState::DownMask");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod(
                       "MouseState", "uint get_ClickedMask() const",
                       ScriptStringInterop::GenericObjectFirstFunctionPtr<
                           &GetField<BML_InputMouseState, uint32_t, &BML_InputMouseState::ClickedMask>>(),
                       asCALL_GENERIC),
                   "MouseState::ClickedMask");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod(
                       "MouseState", "uint get_ToggledMask() const",
                       ScriptStringInterop::GenericObjectFirstFunctionPtr<
                           &GetField<BML_InputMouseState, uint32_t, &BML_InputMouseState::ToggledMask>>(),
                       asCALL_GENERIC),
                   "MouseState::ToggledMask");

    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod(
                       "JoystickState", "bool get_Attached() const",
                       ScriptStringInterop::GenericObjectFirstFunctionPtr<
                           &GetBoolField<BML_InputJoystickState, &BML_InputJoystickState::Attached>>(),
                       asCALL_GENERIC),
                   "JoystickState::Attached");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod(
                       "JoystickState", "Vec3 get_Position() const",
                       ScriptStringInterop::GenericObjectFirstFunctionPtr<
                           &GetField<BML_InputJoystickState, BML_Vec3, &BML_InputJoystickState::Position>>(),
                       asCALL_GENERIC),
                   "JoystickState::Position");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod(
                       "JoystickState", "Vec3 get_Rotation() const",
                       ScriptStringInterop::GenericObjectFirstFunctionPtr<
                           &GetField<BML_InputJoystickState, BML_Vec3, &BML_InputJoystickState::Rotation>>(),
                       asCALL_GENERIC),
                   "JoystickState::Rotation");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod(
                       "JoystickState", "Vec2 get_Sliders() const",
                       ScriptStringInterop::GenericObjectFirstFunctionPtr<
                           &GetField<BML_InputJoystickState, BML_Vec2, &BML_InputJoystickState::Sliders>>(),
                       asCALL_GENERIC),
                   "JoystickState::Sliders");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod(
                       "JoystickState", "float get_PointOfViewAngle() const",
                       ScriptStringInterop::GenericObjectFirstFunctionPtr<
                           &GetField<BML_InputJoystickState, float, &BML_InputJoystickState::PointOfViewAngle>>(),
                       asCALL_GENERIC),
                   "JoystickState::PointOfViewAngle");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod(
                       "JoystickState", "uint get_Buttons() const",
                       ScriptStringInterop::GenericObjectFirstFunctionPtr<
                           &GetField<BML_InputJoystickState, uint32_t, &BML_InputJoystickState::Buttons>>(),
                       asCALL_GENERIC),
                   "JoystickState::Buttons");

    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod(
                       "CursorState", "bool get_Visible() const",
                       ScriptStringInterop::GenericObjectFirstFunctionPtr<
                           &GetBoolField<BML_InputCursorState, &BML_InputCursorState::Visible>>(),
                       asCALL_GENERIC),
                   "CursorState::Visible");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod(
                       "CursorState", "CursorPointer get_Shape() const",
                       ScriptStringInterop::GenericObjectFirstFunctionPtr<
                           &GetField<BML_InputCursorState, uint32_t, &BML_InputCursorState::Shape>>(),
                       asCALL_GENERIC),
                   "CursorState::Shape");
    return asSUCCESS;
} catch (const std::bad_alloc &) {
    return reg.Fail("Out of memory registering BML AngelScript input members.", asOUT_OF_MEMORY);
} catch (...) {
    return reg.Fail("Unexpected error registering BML AngelScript input members.", asERROR);
}

} // namespace BML
