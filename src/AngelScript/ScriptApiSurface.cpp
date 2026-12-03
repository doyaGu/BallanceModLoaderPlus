#include "ScriptApiSurface.h"

#include "BML/ModMenu.h"
#include "BML/Types.hpp"
#include "Config/Config.h"
#include "Hooks/InputHook.h"
#include "ScriptCallbackEvents.h"
#include "ScriptDataShareService.h"
#include "ScriptModContextView.h"
#include "ScriptStateBag.h"
#include "Timer/TimerScheduler.h"

namespace BML {

namespace {

static const ScriptCallbackDescriptor kCallbacks[] = {
    {ScriptCallbackOnLoad, "OnLoad", "void OnLoad(const BML::Context &in)", "OnLoad failed",
     ScriptCallbackPayloadKind::None},
    {ScriptCallbackOnUnload, "OnUnload", "void OnUnload(const BML::Context &in)", "OnUnload failed",
     ScriptCallbackPayloadKind::None},
    {ScriptCallbackOnProcess, "OnProcess", "void OnProcess(const BML::Context &in)", "OnProcess failed",
     ScriptCallbackPayloadKind::None},
    {ScriptCallbackOnRender, "OnRender", "void OnRender(const BML::Context &in, const BML::RenderEvent &in)",
     "OnRender failed", ScriptCallbackPayloadKind::EventObject},
};

static const ScriptIntegerConstantDescriptor kErrorConstants[] = {
    {"const int ERROR_OK", BML_OK},
    {"const int ERROR_FAIL", BML_ERROR_FAIL},
    {"const int ERROR_FROZEN", BML_ERROR_FROZEN},
    {"const int ERROR_NOT_FOUND", BML_ERROR_NOT_FOUND},
    {"const int ERROR_NOT_IMPLEMENTED", BML_ERROR_NOT_IMPLEMENTED},
    {"const int ERROR_OUT_OF_MEMORY", BML_ERROR_OUT_OF_MEMORY},
    {"const int ERROR_INVALID_PARAMETER", BML_ERROR_INVALID_PARAMETER},
    {"const int ERROR_ACCESS_DENIED", BML_ERROR_ACCESS_DENIED},
    {"const int ERROR_TIMEOUT", BML_ERROR_TIMEOUT},
    {"const int ERROR_BUSY", BML_ERROR_BUSY},
    {"const int ERROR_ALREADY_EXISTS", BML_ERROR_ALREADY_EXISTS},
    {"const int ERROR_INVALID_HANDLE", BML_ERROR_INVALID_HANDLE},
    {"const int ERROR_WOULD_BLOCK", BML_ERROR_WOULD_BLOCK},
    {"const int ERROR_CANCELLED", BML_ERROR_CANCELLED},
    {"const int ERROR_WRONG_THREAD", BML_ERROR_WRONG_THREAD},
    {"const int ERROR_MALFORMED_MESSAGE", BML_ERROR_MALFORMED_MESSAGE},
    {"const int ERROR_TYPE_MISMATCH", BML_ERROR_TYPE_MISMATCH},
    {"const int ERROR_VERSION_MISMATCH", BML_ERROR_VERSION_MISMATCH},
    {"const int ERROR_IMC_ENDPOINT_NOT_FOUND", BML_ERROR_IMC_ENDPOINT_NOT_FOUND},
    {"const int ERROR_IMC_HANDLE_STALE", BML_ERROR_IMC_HANDLE_STALE},
    {"const int ERROR_IMC_UNSUPPORTED", BML_ERROR_IMC_UNSUPPORTED},
    {"const int ERROR_IMC_API_MISMATCH", BML_ERROR_IMC_API_MISMATCH},
    {"const int ERROR_IMC_PROVIDER_UNLOADED", BML_ERROR_IMC_PROVIDER_UNLOADED},
    {"const int ERROR_UNAVAILABLE", BML_ERROR_UNAVAILABLE},
    {"const int ERROR_OBJECT_INVALID", BML_ERROR_OBJECT_INVALID},
    {"const int ERROR_BUFFER_TOO_SMALL", BML_ERROR_BUFFER_TOO_SMALL},
    {"const int ERROR_IMC_SCHEMA_MISMATCH", BML_ERROR_IMC_SCHEMA_MISMATCH},
    {"const int ERROR_IMC_TARGET_EXECUTION_FAILED", BML_ERROR_IMC_TARGET_EXECUTION_FAILED},
};

static const ScriptEnumValueDescriptor kGameEventValues[] = {
    {"GAME_EVENT_PRE_START_MENU", ScriptGameEventPreStartMenu, "GameEvent::GAME_EVENT_PRE_START_MENU"},
    {"GAME_EVENT_POST_START_MENU", ScriptGameEventPostStartMenu, "GameEvent::GAME_EVENT_POST_START_MENU"},
    {"GAME_EVENT_EXIT_GAME", ScriptGameEventExitGame, "GameEvent::GAME_EVENT_EXIT_GAME"},
    {"GAME_EVENT_PRE_LOAD_LEVEL", ScriptGameEventPreLoadLevel, "GameEvent::GAME_EVENT_PRE_LOAD_LEVEL"},
    {"GAME_EVENT_POST_LOAD_LEVEL", ScriptGameEventPostLoadLevel, "GameEvent::GAME_EVENT_POST_LOAD_LEVEL"},
    {"GAME_EVENT_START_LEVEL", ScriptGameEventStartLevel, "GameEvent::GAME_EVENT_START_LEVEL"},
    {"GAME_EVENT_PRE_RESET_LEVEL", ScriptGameEventPreResetLevel, "GameEvent::GAME_EVENT_PRE_RESET_LEVEL"},
    {"GAME_EVENT_POST_RESET_LEVEL", ScriptGameEventPostResetLevel, "GameEvent::GAME_EVENT_POST_RESET_LEVEL"},
    {"GAME_EVENT_PAUSE_LEVEL", ScriptGameEventPauseLevel, "GameEvent::GAME_EVENT_PAUSE_LEVEL"},
    {"GAME_EVENT_UNPAUSE_LEVEL", ScriptGameEventUnpauseLevel, "GameEvent::GAME_EVENT_UNPAUSE_LEVEL"},
    {"GAME_EVENT_PRE_EXIT_LEVEL", ScriptGameEventPreExitLevel, "GameEvent::GAME_EVENT_PRE_EXIT_LEVEL"},
    {"GAME_EVENT_POST_EXIT_LEVEL", ScriptGameEventPostExitLevel, "GameEvent::GAME_EVENT_POST_EXIT_LEVEL"},
    {"GAME_EVENT_PRE_NEXT_LEVEL", ScriptGameEventPreNextLevel, "GameEvent::GAME_EVENT_PRE_NEXT_LEVEL"},
    {"GAME_EVENT_POST_NEXT_LEVEL", ScriptGameEventPostNextLevel, "GameEvent::GAME_EVENT_POST_NEXT_LEVEL"},
    {"GAME_EVENT_DEAD", ScriptGameEventDead, "GameEvent::GAME_EVENT_DEAD"},
    {"GAME_EVENT_PRE_END_LEVEL", ScriptGameEventPreEndLevel, "GameEvent::GAME_EVENT_PRE_END_LEVEL"},
    {"GAME_EVENT_POST_END_LEVEL", ScriptGameEventPostEndLevel, "GameEvent::GAME_EVENT_POST_END_LEVEL"},
    {"GAME_EVENT_COUNTER_ACTIVE", ScriptGameEventCounterActive, "GameEvent::GAME_EVENT_COUNTER_ACTIVE"},
    {"GAME_EVENT_COUNTER_INACTIVE", ScriptGameEventCounterInactive, "GameEvent::GAME_EVENT_COUNTER_INACTIVE"},
    {"GAME_EVENT_BALL_NAV_ACTIVE", ScriptGameEventBallNavActive, "GameEvent::GAME_EVENT_BALL_NAV_ACTIVE"},
    {"GAME_EVENT_BALL_NAV_INACTIVE", ScriptGameEventBallNavInactive, "GameEvent::GAME_EVENT_BALL_NAV_INACTIVE"},
    {"GAME_EVENT_CAM_NAV_ACTIVE", ScriptGameEventCamNavActive, "GameEvent::GAME_EVENT_CAM_NAV_ACTIVE"},
    {"GAME_EVENT_CAM_NAV_INACTIVE", ScriptGameEventCamNavInactive, "GameEvent::GAME_EVENT_CAM_NAV_INACTIVE"},
    {"GAME_EVENT_BALL_OFF", ScriptGameEventBallOff, "GameEvent::GAME_EVENT_BALL_OFF"},
    {"GAME_EVENT_PRE_CHECKPOINT_REACHED", ScriptGameEventPreCheckpointReached, "GameEvent::GAME_EVENT_PRE_CHECKPOINT_REACHED"},
    {"GAME_EVENT_POST_CHECKPOINT_REACHED", ScriptGameEventPostCheckpointReached, "GameEvent::GAME_EVENT_POST_CHECKPOINT_REACHED"},
    {"GAME_EVENT_LEVEL_FINISH", ScriptGameEventLevelFinish, "GameEvent::GAME_EVENT_LEVEL_FINISH"},
    {"GAME_EVENT_GAME_OVER", ScriptGameEventGameOver, "GameEvent::GAME_EVENT_GAME_OVER"},
    {"GAME_EVENT_EXTRA_POINT", ScriptGameEventExtraPoint, "GameEvent::GAME_EVENT_EXTRA_POINT"},
    {"GAME_EVENT_PRE_SUB_LIFE", ScriptGameEventPreSubLife, "GameEvent::GAME_EVENT_PRE_SUB_LIFE"},
    {"GAME_EVENT_POST_SUB_LIFE", ScriptGameEventPostSubLife, "GameEvent::GAME_EVENT_POST_SUB_LIFE"},
    {"GAME_EVENT_PRE_LIFE_UP", ScriptGameEventPreLifeUp, "GameEvent::GAME_EVENT_PRE_LIFE_UP"},
    {"GAME_EVENT_POST_LIFE_UP", ScriptGameEventPostLifeUp, "GameEvent::GAME_EVENT_POST_LIFE_UP"},
};

static const ScriptEnumValueDescriptor kDirectoryTypeValues[] = {
    {"DIR_WORKING", 0, "DirectoryType::DIR_WORKING"},
    {"DIR_TEMP", 1, "DirectoryType::DIR_TEMP"},
    {"DIR_GAME", 2, "DirectoryType::DIR_GAME"},
    {"DIR_LOADER", 3, "DirectoryType::DIR_LOADER"},
    {"DIR_CONFIG", 4, "DirectoryType::DIR_CONFIG"},
    {"DIR_MOD_ROOT", BML_MOD_DIRECTORY_ROOT, "DirectoryType::DIR_MOD_ROOT"},
};

static const ScriptEnumValueDescriptor kModKindValues[] = {
    {"MOD_KIND_UNKNOWN", 0, "ModKind::MOD_KIND_UNKNOWN"},
    {"MOD_KIND_NATIVE", 1, "ModKind::MOD_KIND_NATIVE"},
    {"MOD_KIND_SCRIPT", 2, "ModKind::MOD_KIND_SCRIPT"},
};

static const ScriptEnumValueDescriptor kModStateValues[] = {
    {"MOD_STATE_NOT_FOUND", 0, "ModState::MOD_STATE_NOT_FOUND"},
    {"MOD_STATE_REGISTERED", 1, "ModState::MOD_STATE_REGISTERED"},
    {"MOD_STATE_LOADED", 2, "ModState::MOD_STATE_LOADED"},
    {"MOD_STATE_FAILED", 3, "ModState::MOD_STATE_FAILED"},
};

static const ScriptEnumValueDescriptor kReloadPhaseValues[] = {
    {"RELOAD_NONE", static_cast<int>(ScriptModReloadPhase::None), "ReloadPhase::RELOAD_NONE"},
    {"RELOAD_UNLOAD", static_cast<int>(ScriptModReloadPhase::Unload), "ReloadPhase::RELOAD_UNLOAD"},
    {"RELOAD_LOAD", static_cast<int>(ScriptModReloadPhase::Load), "ReloadPhase::RELOAD_LOAD"},
    {"RELOAD_ROLLBACK", static_cast<int>(ScriptModReloadPhase::Rollback), "ReloadPhase::RELOAD_ROLLBACK"},
    {"RELOAD_RECOVERY", static_cast<int>(ScriptModReloadPhase::Recovery), "ReloadPhase::RELOAD_RECOVERY"},
    {"RELOAD_CLEANUP", static_cast<int>(ScriptModReloadPhase::Cleanup), "ReloadPhase::RELOAD_CLEANUP"},
    {"RELOAD_SAVE_STATE", static_cast<int>(ScriptModReloadPhase::SaveState), "ReloadPhase::RELOAD_SAVE_STATE"},
    {"RELOAD_MIGRATE_STATE", static_cast<int>(ScriptModReloadPhase::MigrateState), "ReloadPhase::RELOAD_MIGRATE_STATE"},
    {"RELOAD_RESTORE_STATE", static_cast<int>(ScriptModReloadPhase::RestoreState), "ReloadPhase::RELOAD_RESTORE_STATE"},
};

static const ScriptEnumValueDescriptor kMenuPageEnterReasonValues[] = {
    {"MENU_PAGE_ENTER_PUSH", BML_MOD_MENU_PAGE_ENTER_PUSH, "MenuPageEnterReason::MENU_PAGE_ENTER_PUSH"},
    {"MENU_PAGE_ENTER_REPLACE", BML_MOD_MENU_PAGE_ENTER_REPLACE, "MenuPageEnterReason::MENU_PAGE_ENTER_REPLACE"},
    {"MENU_PAGE_ENTER_BACK", BML_MOD_MENU_PAGE_ENTER_BACK, "MenuPageEnterReason::MENU_PAGE_ENTER_BACK"},
};

static const ScriptEnumValueDescriptor kMenuPageLeaveReasonValues[] = {
    {"MENU_PAGE_LEAVE_BACK", BML_MOD_MENU_PAGE_LEAVE_BACK, "MenuPageLeaveReason::MENU_PAGE_LEAVE_BACK"},
    {"MENU_PAGE_LEAVE_CLOSE", BML_MOD_MENU_PAGE_LEAVE_CLOSE, "MenuPageLeaveReason::MENU_PAGE_LEAVE_CLOSE"},
    {"MENU_PAGE_LEAVE_PUSH", BML_MOD_MENU_PAGE_LEAVE_PUSH, "MenuPageLeaveReason::MENU_PAGE_LEAVE_PUSH"},
    {"MENU_PAGE_LEAVE_REPLACE", BML_MOD_MENU_PAGE_LEAVE_REPLACE, "MenuPageLeaveReason::MENU_PAGE_LEAVE_REPLACE"},
};

static const ScriptEnumValueDescriptor kHudFlagsValues[] = {
    {"HUD_NONE", 0, "HudFlags::HUD_NONE"},
    {"HUD_TITLE", 1, "HudFlags::HUD_TITLE"},
    {"HUD_FPS", 2, "HudFlags::HUD_FPS"},
    {"HUD_SPEEDRUN", 4, "HudFlags::HUD_SPEEDRUN"},
    {"HUD_ALL", 7, "HudFlags::HUD_ALL"},
};

static const ScriptEnumValueDescriptor kInputDeviceValues[] = {
    {"INPUT_DEVICE_KEYBOARD", CK_INPUT_DEVICE_KEYBOARD, "InputDevice::INPUT_DEVICE_KEYBOARD"},
    {"INPUT_DEVICE_MOUSE", CK_INPUT_DEVICE_MOUSE, "InputDevice::INPUT_DEVICE_MOUSE"},
    {"INPUT_DEVICE_JOYSTICK", CK_INPUT_DEVICE_JOYSTICK, "InputDevice::INPUT_DEVICE_JOYSTICK"},
    {"INPUT_DEVICE_COUNT", CK_INPUT_DEVICE_COUNT, "InputDevice::INPUT_DEVICE_COUNT"},
};

static const ScriptEnumValueDescriptor kInputBlockMaskValues[] = {
    {"INPUT_BLOCK_KEYBOARD", InputHook::INPUT_BLOCK_KEYBOARD, "InputBlockMask::INPUT_BLOCK_KEYBOARD"},
    {"INPUT_BLOCK_MOUSE", InputHook::INPUT_BLOCK_MOUSE, "InputBlockMask::INPUT_BLOCK_MOUSE"},
    {"INPUT_BLOCK_JOYSTICK", InputHook::INPUT_BLOCK_JOYSTICK, "InputBlockMask::INPUT_BLOCK_JOYSTICK"},
    {"INPUT_BLOCK_ALL", InputHook::INPUT_BLOCK_ALL, "InputBlockMask::INPUT_BLOCK_ALL"},
};

static const ScriptEnumValueDescriptor kInputKeyEventValues[] = {
    {"INPUT_KEY_NONE", NO_KEY, "InputKeyEvent::INPUT_KEY_NONE"},
    {"INPUT_KEY_PRESSED", KEY_PRESSED, "InputKeyEvent::INPUT_KEY_PRESSED"},
    {"INPUT_KEY_RELEASED", KEY_RELEASED, "InputKeyEvent::INPUT_KEY_RELEASED"},
};

static const ScriptEnumValueDescriptor kInputButtonStateValues[] = {
    {"INPUT_BUTTON_IDLE", KS_IDLE, "InputButtonState::INPUT_BUTTON_IDLE"},
    {"INPUT_BUTTON_PRESSED", KS_PRESSED, "InputButtonState::INPUT_BUTTON_PRESSED"},
    {"INPUT_BUTTON_RELEASED", KS_RELEASED, "InputButtonState::INPUT_BUTTON_RELEASED"},
};

static const ScriptEnumValueDescriptor kCursorPointerValues[] = {
    {"CURSOR_NORMALSELECT", VXCURSOR_NORMALSELECT, "CursorPointer::CURSOR_NORMALSELECT"},
    {"CURSOR_BUSY", VXCURSOR_BUSY, "CursorPointer::CURSOR_BUSY"},
    {"CURSOR_MOVE", VXCURSOR_MOVE, "CursorPointer::CURSOR_MOVE"},
    {"CURSOR_LINKSELECT", VXCURSOR_LINKSELECT, "CursorPointer::CURSOR_LINKSELECT"},
};

static const ScriptEnumValueDescriptor kCommandEventPhaseValues[] = {
    {"COMMAND_EVENT_PRE", ScriptCommandEventPre, "CommandEventPhase::COMMAND_EVENT_PRE"},
    {"COMMAND_EVENT_POST", ScriptCommandEventPost, "CommandEventPhase::COMMAND_EVENT_POST"},
    {"COMMAND_EVENT_EXECUTE", ScriptCommandEventExecute, "CommandEventPhase::COMMAND_EVENT_EXECUTE"},
    {"COMMAND_EVENT_COMPLETE", ScriptCommandEventComplete, "CommandEventPhase::COMMAND_EVENT_COMPLETE"},
};

static const ScriptEnumValueDescriptor kConfigPropertyTypeValues[] = {
    {"CONFIG_PROPERTY_STRING", static_cast<int>(PropertyType::STRING),
     "ConfigPropertyType::CONFIG_PROPERTY_STRING"},
    {"CONFIG_PROPERTY_BOOLEAN", static_cast<int>(PropertyType::BOOLEAN),
     "ConfigPropertyType::CONFIG_PROPERTY_BOOLEAN"},
    {"CONFIG_PROPERTY_INTEGER", static_cast<int>(PropertyType::INTEGER),
     "ConfigPropertyType::CONFIG_PROPERTY_INTEGER"},
    {"CONFIG_PROPERTY_KEY", static_cast<int>(PropertyType::KEY),
     "ConfigPropertyType::CONFIG_PROPERTY_KEY"},
    {"CONFIG_PROPERTY_FLOAT", static_cast<int>(PropertyType::FLOAT),
     "ConfigPropertyType::CONFIG_PROPERTY_FLOAT"},
    {"CONFIG_PROPERTY_NONE", static_cast<int>(PropertyType::NONE),
     "ConfigPropertyType::CONFIG_PROPERTY_NONE"},
};

static const ScriptEnumValueDescriptor kConfigPropertyEditorValues[] = {
    {"CONFIG_EDITOR_DEFAULT", BML_CONFIG_EDITOR_DEFAULT,
     "ConfigPropertyEditor::CONFIG_EDITOR_DEFAULT"},
    {"CONFIG_EDITOR_COLOR", BML_CONFIG_EDITOR_COLOR,
     "ConfigPropertyEditor::CONFIG_EDITOR_COLOR"},
    {"CONFIG_EDITOR_CHOICE", BML_CONFIG_EDITOR_CHOICE,
     "ConfigPropertyEditor::CONFIG_EDITOR_CHOICE"},
};

static const ScriptEnumValueDescriptor kTimerStateValues[] = {
    {"TIMER_IDLE", TimerScheduler::IDLE, "TimerState::TIMER_IDLE"},
    {"TIMER_RUNNING", TimerScheduler::RUNNING, "TimerState::TIMER_RUNNING"},
    {"TIMER_PAUSED", TimerScheduler::PAUSED, "TimerState::TIMER_PAUSED"},
    {"TIMER_COMPLETED", TimerScheduler::COMPLETED, "TimerState::TIMER_COMPLETED"},
    {"TIMER_CANCELLED", TimerScheduler::CANCELLED, "TimerState::TIMER_CANCELLED"},
};

static const ScriptEnumValueDescriptor kTimerTypeValues[] = {
    {"TIMER_ONCE", TimerScheduler::ONCE, "TimerType::TIMER_ONCE"},
    {"TIMER_LOOP", TimerScheduler::LOOP, "TimerType::TIMER_LOOP"},
    {"TIMER_REPEAT", TimerScheduler::REPEAT, "TimerType::TIMER_REPEAT"},
    {"TIMER_INTERVAL", TimerScheduler::INTERVAL, "TimerType::TIMER_INTERVAL"},
    {"TIMER_DEBOUNCE", TimerScheduler::DEBOUNCE, "TimerType::TIMER_DEBOUNCE"},
    {"TIMER_THROTTLE", TimerScheduler::THROTTLE, "TimerType::TIMER_THROTTLE"},
};

static const ScriptEnumValueDescriptor kTimerTimeBaseValues[] = {
    {"TIMER_TIMEBASE_TICK", TimerScheduler::TICK, "TimerTimeBase::TIMER_TIMEBASE_TICK"},
    {"TIMER_TIMEBASE_TIME", TimerScheduler::TIME, "TimerTimeBase::TIMER_TIMEBASE_TIME"},
    {"TIMER_TIMEBASE_REALTIME", TimerScheduler::REALTIME, "TimerTimeBase::TIMER_TIMEBASE_REALTIME"},
};

static const ScriptEnumValueDescriptor kDataShareEventKindValues[] = {
    {"Set", static_cast<int>(ScriptDataShareEventKind::Set),
     "DataShareEventKind::Set"},
    {"Remove", static_cast<int>(ScriptDataShareEventKind::Remove),
     "DataShareEventKind::Remove"},
};

static const ScriptEnumValueDescriptor kDataShareOutcomeValues[] = {
    {"AlreadyCompleted", static_cast<int>(ScriptDataShareOutcome::AlreadyCompleted),
     "DataShareOutcome::AlreadyCompleted"},
    {"Queued", static_cast<int>(ScriptDataShareOutcome::Queued),
     "DataShareOutcome::Queued"},
};

static const ScriptEnumValueDescriptor kCommandStatusValues[] = {
    {"Success", static_cast<int>(BML::CommandStatus::Success), "CommandStatus::Success"},
    {"Failure", static_cast<int>(BML::CommandStatus::Failure), "CommandStatus::Failure"},
    {"Syntax", static_cast<int>(BML::CommandStatus::Syntax), "CommandStatus::Syntax"},
    {"Disabled", static_cast<int>(BML::CommandStatus::Disabled), "CommandStatus::Disabled"},
    {"CheatRefused", static_cast<int>(BML::CommandStatus::CheatRefused), "CommandStatus::CheatRefused"},
    {"Unknown", static_cast<int>(BML::CommandStatus::Unknown), "CommandStatus::Unknown"},
};

static const ScriptEnumValueDescriptor kShowOptionValues[] = {
    {"Hide", static_cast<int>(BML::ShowOption::Hide), "ShowOption::Hide"},
    {"Show", static_cast<int>(BML::ShowOption::Show), "ShowOption::Show"},
    {"HierarchicalHide", static_cast<int>(BML::ShowOption::HierarchicalHide),
     "ShowOption::HierarchicalHide"},
};

#define BML_AS_KEY_ENTRY(name) \
    { #name, static_cast<int>(BML::Key::name), "Key::" #name }

static const ScriptEnumValueDescriptor kKeyValues[] = {
    BML_AS_KEY_ENTRY(None),
    BML_AS_KEY_ENTRY(Escape),
    BML_AS_KEY_ENTRY(Num1),
    BML_AS_KEY_ENTRY(Num2),
    BML_AS_KEY_ENTRY(Num3),
    BML_AS_KEY_ENTRY(Num4),
    BML_AS_KEY_ENTRY(Num5),
    BML_AS_KEY_ENTRY(Num6),
    BML_AS_KEY_ENTRY(Num7),
    BML_AS_KEY_ENTRY(Num8),
    BML_AS_KEY_ENTRY(Num9),
    BML_AS_KEY_ENTRY(Num0),
    BML_AS_KEY_ENTRY(Minus),
    BML_AS_KEY_ENTRY(Equals),
    BML_AS_KEY_ENTRY(Back),
    BML_AS_KEY_ENTRY(Tab),
    BML_AS_KEY_ENTRY(Q),
    BML_AS_KEY_ENTRY(W),
    BML_AS_KEY_ENTRY(E),
    BML_AS_KEY_ENTRY(R),
    BML_AS_KEY_ENTRY(T),
    BML_AS_KEY_ENTRY(Y),
    BML_AS_KEY_ENTRY(U),
    BML_AS_KEY_ENTRY(I),
    BML_AS_KEY_ENTRY(O),
    BML_AS_KEY_ENTRY(P),
    BML_AS_KEY_ENTRY(LBracket),
    BML_AS_KEY_ENTRY(RBracket),
    BML_AS_KEY_ENTRY(Return),
    BML_AS_KEY_ENTRY(LControl),
    BML_AS_KEY_ENTRY(A),
    BML_AS_KEY_ENTRY(S),
    BML_AS_KEY_ENTRY(D),
    BML_AS_KEY_ENTRY(F),
    BML_AS_KEY_ENTRY(G),
    BML_AS_KEY_ENTRY(H),
    BML_AS_KEY_ENTRY(J),
    BML_AS_KEY_ENTRY(K),
    BML_AS_KEY_ENTRY(L),
    BML_AS_KEY_ENTRY(Semicolon),
    BML_AS_KEY_ENTRY(Apostrophe),
    BML_AS_KEY_ENTRY(Grave),
    BML_AS_KEY_ENTRY(LShift),
    BML_AS_KEY_ENTRY(Backslash),
    BML_AS_KEY_ENTRY(Z),
    BML_AS_KEY_ENTRY(X),
    BML_AS_KEY_ENTRY(C),
    BML_AS_KEY_ENTRY(V),
    BML_AS_KEY_ENTRY(B),
    BML_AS_KEY_ENTRY(N),
    BML_AS_KEY_ENTRY(M),
    BML_AS_KEY_ENTRY(Comma),
    BML_AS_KEY_ENTRY(Period),
    BML_AS_KEY_ENTRY(Slash),
    BML_AS_KEY_ENTRY(RShift),
    BML_AS_KEY_ENTRY(Multiply),
    BML_AS_KEY_ENTRY(LMenu),
    BML_AS_KEY_ENTRY(Space),
    BML_AS_KEY_ENTRY(Capital),
    BML_AS_KEY_ENTRY(F1),
    BML_AS_KEY_ENTRY(F2),
    BML_AS_KEY_ENTRY(F3),
    BML_AS_KEY_ENTRY(F4),
    BML_AS_KEY_ENTRY(F5),
    BML_AS_KEY_ENTRY(F6),
    BML_AS_KEY_ENTRY(F7),
    BML_AS_KEY_ENTRY(F8),
    BML_AS_KEY_ENTRY(F9),
    BML_AS_KEY_ENTRY(F10),
    BML_AS_KEY_ENTRY(NumLock),
    BML_AS_KEY_ENTRY(Scroll),
    BML_AS_KEY_ENTRY(Numpad7),
    BML_AS_KEY_ENTRY(Numpad8),
    BML_AS_KEY_ENTRY(Numpad9),
    BML_AS_KEY_ENTRY(Subtract),
    BML_AS_KEY_ENTRY(Numpad4),
    BML_AS_KEY_ENTRY(Numpad5),
    BML_AS_KEY_ENTRY(Numpad6),
    BML_AS_KEY_ENTRY(Add),
    BML_AS_KEY_ENTRY(Numpad1),
    BML_AS_KEY_ENTRY(Numpad2),
    BML_AS_KEY_ENTRY(Numpad3),
    BML_AS_KEY_ENTRY(Numpad0),
    BML_AS_KEY_ENTRY(Decimal),
    BML_AS_KEY_ENTRY(F11),
    BML_AS_KEY_ENTRY(F12),
    BML_AS_KEY_ENTRY(F13),
    BML_AS_KEY_ENTRY(F14),
    BML_AS_KEY_ENTRY(F15),
    BML_AS_KEY_ENTRY(Kana),
    BML_AS_KEY_ENTRY(Convert),
    BML_AS_KEY_ENTRY(NoConvert),
    BML_AS_KEY_ENTRY(Yen),
    BML_AS_KEY_ENTRY(NumpadEquals),
    BML_AS_KEY_ENTRY(Circumflex),
    BML_AS_KEY_ENTRY(At),
    BML_AS_KEY_ENTRY(Colon),
    BML_AS_KEY_ENTRY(Underline),
    BML_AS_KEY_ENTRY(Kanji),
    BML_AS_KEY_ENTRY(Stop),
    BML_AS_KEY_ENTRY(Ax),
    BML_AS_KEY_ENTRY(Unlabeled),
    BML_AS_KEY_ENTRY(NumpadEnter),
    BML_AS_KEY_ENTRY(RControl),
    BML_AS_KEY_ENTRY(NumpadComma),
    BML_AS_KEY_ENTRY(Divide),
    BML_AS_KEY_ENTRY(SysRq),
    BML_AS_KEY_ENTRY(RMenu),
    BML_AS_KEY_ENTRY(Home),
    BML_AS_KEY_ENTRY(Up),
    BML_AS_KEY_ENTRY(Prior),
    BML_AS_KEY_ENTRY(Left),
    BML_AS_KEY_ENTRY(Right),
    BML_AS_KEY_ENTRY(End),
    BML_AS_KEY_ENTRY(Down),
    BML_AS_KEY_ENTRY(Next),
    BML_AS_KEY_ENTRY(Insert),
    BML_AS_KEY_ENTRY(Delete),
    BML_AS_KEY_ENTRY(LWin),
    BML_AS_KEY_ENTRY(RWin),
    BML_AS_KEY_ENTRY(Apps),
};

#undef BML_AS_KEY_ENTRY

static const ScriptEnumValueDescriptor kStateValueTypeValues[] = {
    {"STATE_VALUE_EMPTY", static_cast<int>(ScriptStateValueType::Empty), "StateValueType::STATE_VALUE_EMPTY"},
    {"STATE_VALUE_BOOL", static_cast<int>(ScriptStateValueType::Bool), "StateValueType::STATE_VALUE_BOOL"},
    {"STATE_VALUE_INT", static_cast<int>(ScriptStateValueType::Int), "StateValueType::STATE_VALUE_INT"},
    {"STATE_VALUE_FLOAT", static_cast<int>(ScriptStateValueType::Float), "StateValueType::STATE_VALUE_FLOAT"},
    {"STATE_VALUE_STRING", static_cast<int>(ScriptStateValueType::String), "StateValueType::STATE_VALUE_STRING"},
};

static const ScriptEnumDescriptor kEnums[] = {
    {"GameEvent", "enum GameEvent", kGameEventValues, sizeof(kGameEventValues) / sizeof(kGameEventValues[0])},
    {"DirectoryType", "enum DirectoryType", kDirectoryTypeValues, sizeof(kDirectoryTypeValues) / sizeof(kDirectoryTypeValues[0])},
    {"ModKind", "enum ModKind", kModKindValues, sizeof(kModKindValues) / sizeof(kModKindValues[0])},
    {"ModState", "enum ModState", kModStateValues, sizeof(kModStateValues) / sizeof(kModStateValues[0])},
    {"ReloadPhase", "enum ReloadPhase", kReloadPhaseValues, sizeof(kReloadPhaseValues) / sizeof(kReloadPhaseValues[0])},
    {"MenuPageEnterReason", "enum MenuPageEnterReason", kMenuPageEnterReasonValues, sizeof(kMenuPageEnterReasonValues) / sizeof(kMenuPageEnterReasonValues[0])},
    {"MenuPageLeaveReason", "enum MenuPageLeaveReason", kMenuPageLeaveReasonValues, sizeof(kMenuPageLeaveReasonValues) / sizeof(kMenuPageLeaveReasonValues[0])},
    {"HudFlags", "enum HudFlags", kHudFlagsValues, sizeof(kHudFlagsValues) / sizeof(kHudFlagsValues[0])},
    {"InputDevice", "enum InputDevice", kInputDeviceValues, sizeof(kInputDeviceValues) / sizeof(kInputDeviceValues[0])},
    {"InputBlockMask", "enum InputBlockMask", kInputBlockMaskValues, sizeof(kInputBlockMaskValues) / sizeof(kInputBlockMaskValues[0])},
    {"InputKeyEvent", "enum InputKeyEvent", kInputKeyEventValues, sizeof(kInputKeyEventValues) / sizeof(kInputKeyEventValues[0])},
    {"InputButtonState", "enum InputButtonState", kInputButtonStateValues, sizeof(kInputButtonStateValues) / sizeof(kInputButtonStateValues[0])},
    {"CursorPointer", "enum CursorPointer", kCursorPointerValues, sizeof(kCursorPointerValues) / sizeof(kCursorPointerValues[0])},
    {"CommandEventPhase", "enum CommandEventPhase", kCommandEventPhaseValues, sizeof(kCommandEventPhaseValues) / sizeof(kCommandEventPhaseValues[0])},
    {"ConfigPropertyType", "enum ConfigPropertyType", kConfigPropertyTypeValues, sizeof(kConfigPropertyTypeValues) / sizeof(kConfigPropertyTypeValues[0])},
    {"ConfigPropertyEditor", "enum ConfigPropertyEditor", kConfigPropertyEditorValues, sizeof(kConfigPropertyEditorValues) / sizeof(kConfigPropertyEditorValues[0])},
    {"TimerState", "enum TimerState", kTimerStateValues, sizeof(kTimerStateValues) / sizeof(kTimerStateValues[0])},
    {"TimerType", "enum TimerType", kTimerTypeValues, sizeof(kTimerTypeValues) / sizeof(kTimerTypeValues[0])},
    {"TimerTimeBase", "enum TimerTimeBase", kTimerTimeBaseValues, sizeof(kTimerTimeBaseValues) / sizeof(kTimerTimeBaseValues[0])},
    {"DataShareEventKind", "enum DataShareEventKind", kDataShareEventKindValues, sizeof(kDataShareEventKindValues) / sizeof(kDataShareEventKindValues[0])},
    {"DataShareOutcome", "enum DataShareOutcome", kDataShareOutcomeValues, sizeof(kDataShareOutcomeValues) / sizeof(kDataShareOutcomeValues[0])},
    {"CommandStatus", "enum CommandStatus", kCommandStatusValues, sizeof(kCommandStatusValues) / sizeof(kCommandStatusValues[0])},
    {"ShowOption", "enum ShowOption", kShowOptionValues, sizeof(kShowOptionValues) / sizeof(kShowOptionValues[0])},
    {"Key", "enum Key", kKeyValues, sizeof(kKeyValues) / sizeof(kKeyValues[0])},
    {"StateValueType", "enum StateValueType", kStateValueTypeValues, sizeof(kStateValueTypeValues) / sizeof(kStateValueTypeValues[0])},
};

static const ScriptEventMemberDescriptor kRenderEventMembers[] = {
    {"int get_Flags() const", "RenderEvent::int get_Flags() const"},
};

static const ScriptEventMemberDescriptor kCheatEventMembers[] = {
    {"bool get_Enabled() const", "CheatEvent::bool get_Enabled() const"},
};

static const ScriptEventMemberDescriptor kLoadObjectEventMembers[] = {
    {"string get_Filename() const", "LoadObjectEvent::string get_Filename() const"},
    {"bool get_IsMap() const", "LoadObjectEvent::bool get_IsMap() const"},
    {"string get_MasterName() const", "LoadObjectEvent::string get_MasterName() const"},
    {"int get_FilterClass() const", "LoadObjectEvent::int get_FilterClass() const"},
    {"bool get_AddToScene() const", "LoadObjectEvent::bool get_AddToScene() const"},
    {"bool get_ReuseMeshes() const", "LoadObjectEvent::bool get_ReuseMeshes() const"},
    {"bool get_ReuseMaterials() const", "LoadObjectEvent::bool get_ReuseMaterials() const"},
    {"bool get_Dynamic() const", "LoadObjectEvent::bool get_Dynamic() const"},
    {"int get_ObjectCount() const", "LoadObjectEvent::int get_ObjectCount() const"},
    {"int GetObjectId(int index) const", "LoadObjectEvent::int GetObjectId(int index) const"},
    {"CKObject@ BorrowObject(int index) const", "LoadObjectEvent::CKObject@ BorrowObject(int index) const"},
    {"CKObject@ BorrowMasterObject() const", "LoadObjectEvent::CKObject@ BorrowMasterObject() const"},
};

static const ScriptEventMemberDescriptor kLoadScriptEventMembers[] = {
    {"string get_Filename() const", "LoadScriptEvent::string get_Filename() const"},
    {"int get_ScriptId() const", "LoadScriptEvent::int get_ScriptId() const"},
    {"CKBehavior@ BorrowScript() const", "LoadScriptEvent::CKBehavior@ BorrowScript() const"},
};

static const ScriptEventMemberDescriptor kCommandEventMembers[] = {
    {"CommandEventPhase get_Phase() const", "CommandEvent::CommandEventPhase get_Phase() const"},
    {"bool get_IsPre() const", "CommandEvent::bool get_IsPre() const"},
    {"bool get_IsPost() const", "CommandEvent::bool get_IsPost() const"},
    {"bool get_IsExecute() const", "CommandEvent::bool get_IsExecute() const"},
    {"bool get_IsComplete() const", "CommandEvent::bool get_IsComplete() const"},
    {"string get_Name() const", "CommandEvent::string get_Name() const"},
    {"int get_ArgumentCount() const", "CommandEvent::int get_ArgumentCount() const"},
    {"int ReadArgument(uint index, string &out argument) const", "CommandEvent::int ReadArgument(uint index, string &out argument) const"},
    {"bool get_Cheat() const", "CommandEvent::bool get_Cheat() const"},
    {"string get_InvokedAs() const", "CommandEvent::string get_InvokedAs() const"},
};

static const ScriptEventMemberDescriptor kConfigEventMembers[] = {
    {"string get_ModId() const", "ConfigEvent::string get_ModId() const"},
    {"string get_Category() const", "ConfigEvent::string get_Category() const"},
    {"string get_Key() const", "ConfigEvent::string get_Key() const"},
    {"ConfigPropertyType get_Type() const", "ConfigEvent::ConfigPropertyType get_Type() const"},
    {"bool get_HasProperty() const", "ConfigEvent::bool get_HasProperty() const"},
    {"ConfigProperty@ BorrowProperty() const", "ConfigEvent::ConfigProperty@ BorrowProperty() const"},
};

static const ScriptEventMemberDescriptor kTimerEventMembers[] = {
    {"bool get_IsValid() const", "bool TimerEvent::get_IsValid() const"},
    {"int get_Id() const", "int TimerEvent::get_Id() const"},
    {"string get_Name() const", "string TimerEvent::get_Name() const"},
    {"int get_State() const", "int TimerEvent::get_State() const"},
    {"int get_Type() const", "int TimerEvent::get_Type() const"},
    {"int get_TimeBase() const", "int TimerEvent::get_TimeBase() const"},
    {"int get_CompletedIterations() const", "int TimerEvent::get_CompletedIterations() const"},
    {"int get_RemainingIterations() const", "int TimerEvent::get_RemainingIterations() const"},
    {"float get_Progress() const", "float TimerEvent::get_Progress() const"},
};

static const ScriptEventMemberDescriptor kDataShareEventMembers[] = {
    {"bool get_HasBytes() const", "DataShareEvent::bool get_HasBytes() const"},
    {"uint get_Size() const", "DataShareEvent::uint get_Size() const"},
    {"string get_Key() const", "DataShareEvent::string get_Key() const"},
    {"int ReadBytes(array<uint8> &out) const", "DataShareEvent::int ReadBytes(array<uint8> &out) const"},
    {"int ReadString(string &out) const", "DataShareEvent::int ReadString(string &out) const"},
    {"int ReadBool(bool &out) const", "DataShareEvent::int ReadBool(bool &out) const"},
    {"int ReadInt(int &out) const", "DataShareEvent::int ReadInt(int &out) const"},
    {"int ReadInt64(int64 &out) const", "DataShareEvent::int ReadInt64(int64 &out) const"},
    {"int ReadUInt(uint &out) const", "DataShareEvent::int ReadUInt(uint &out) const"},
    {"int ReadUInt64(uint64 &out) const", "DataShareEvent::int ReadUInt64(uint64 &out) const"},
    {"int ReadFloat(float &out) const", "DataShareEvent::int ReadFloat(float &out) const"},
    {"int ReadDouble(double &out) const", "DataShareEvent::int ReadDouble(double &out) const"},
};

static const ScriptEventMemberDescriptor kPhysicalizeEventMembers[] = {
    {"int get_TargetId() const", "PhysicalizeEvent::int get_TargetId() const"},
    {"string get_TargetName() const", "PhysicalizeEvent::string get_TargetName() const"},
    {"CK3dEntity@ BorrowTarget() const", "PhysicalizeEvent::CK3dEntity@ BorrowTarget() const"},
    {"bool get_Fixed() const", "PhysicalizeEvent::bool get_Fixed() const"},
    {"float get_Friction() const", "PhysicalizeEvent::float get_Friction() const"},
    {"float get_Elasticity() const", "PhysicalizeEvent::float get_Elasticity() const"},
    {"float get_Mass() const", "PhysicalizeEvent::float get_Mass() const"},
    {"string get_CollisionGroup() const", "PhysicalizeEvent::string get_CollisionGroup() const"},
    {"bool get_StartFrozen() const", "PhysicalizeEvent::bool get_StartFrozen() const"},
    {"bool get_EnableCollision() const", "PhysicalizeEvent::bool get_EnableCollision() const"},
    {"bool get_CalcMassCenter() const", "PhysicalizeEvent::bool get_CalcMassCenter() const"},
    {"float get_LinearDamp() const", "PhysicalizeEvent::float get_LinearDamp() const"},
    {"float get_RotDamp() const", "PhysicalizeEvent::float get_RotDamp() const"},
    {"string get_CollisionSurface() const", "PhysicalizeEvent::string get_CollisionSurface() const"},
    {"BML::Vec3 get_MassCenter() const", "PhysicalizeEvent::BML::Vec3 get_MassCenter() const"},
    {"int get_ConvexCount() const", "PhysicalizeEvent::int get_ConvexCount() const"},
    {"CKMesh@ BorrowConvexMesh(int index) const", "PhysicalizeEvent::CKMesh@ BorrowConvexMesh(int index) const"},
    {"int get_SphereCount() const", "PhysicalizeEvent::int get_SphereCount() const"},
    {"BML::Vec3 GetSphereCenter(int index) const", "PhysicalizeEvent::BML::Vec3 GetSphereCenter(int index) const"},
    {"float GetSphereRadius(int index) const", "PhysicalizeEvent::float GetSphereRadius(int index) const"},
    {"int get_ConcaveCount() const", "PhysicalizeEvent::int get_ConcaveCount() const"},
    {"CKMesh@ BorrowConcaveMesh(int index) const", "PhysicalizeEvent::CKMesh@ BorrowConcaveMesh(int index) const"},
    {"bool get_HasCollisionGroup() const", "PhysicalizeEvent::bool get_HasCollisionGroup() const"},
    {"bool get_HasCollisionSurface() const", "PhysicalizeEvent::bool get_HasCollisionSurface() const"},
};

static const ScriptEventMemberDescriptor kObjectEventMembers[] = {
    {"int get_TargetId() const", "ObjectEvent::int get_TargetId() const"},
    {"string get_TargetName() const", "ObjectEvent::string get_TargetName() const"},
    {"CK3dEntity@ BorrowTarget() const", "ObjectEvent::CK3dEntity@ BorrowTarget() const"},
};

static const ScriptEventTypeDescriptor kEventTypes[] = {
    {"RenderEvent", "class RenderEvent", kRenderEventMembers, sizeof(kRenderEventMembers) / sizeof(kRenderEventMembers[0])},
    {"CheatEvent", "class CheatEvent", kCheatEventMembers, sizeof(kCheatEventMembers) / sizeof(kCheatEventMembers[0])},
    {"LoadObjectEvent", "class LoadObjectEvent", kLoadObjectEventMembers, sizeof(kLoadObjectEventMembers) / sizeof(kLoadObjectEventMembers[0])},
    {"LoadScriptEvent", "class LoadScriptEvent", kLoadScriptEventMembers, sizeof(kLoadScriptEventMembers) / sizeof(kLoadScriptEventMembers[0])},
    {"CommandEvent", "class CommandEvent", kCommandEventMembers, sizeof(kCommandEventMembers) / sizeof(kCommandEventMembers[0])},
    {"ConfigEvent", "class ConfigEvent", kConfigEventMembers, sizeof(kConfigEventMembers) / sizeof(kConfigEventMembers[0])},
    {"TimerEvent", "class TimerEvent", kTimerEventMembers, sizeof(kTimerEventMembers) / sizeof(kTimerEventMembers[0])},
    {"DataShareEvent", "class DataShareEvent", kDataShareEventMembers, sizeof(kDataShareEventMembers) / sizeof(kDataShareEventMembers[0])},
    {"PhysicalizeEvent", "class PhysicalizeEvent", kPhysicalizeEventMembers, sizeof(kPhysicalizeEventMembers) / sizeof(kPhysicalizeEventMembers[0])},
    {"ObjectEvent", "class ObjectEvent", kObjectEventMembers, sizeof(kObjectEventMembers) / sizeof(kObjectEventMembers[0])},
};

} // namespace

ScriptDescriptorSpan<ScriptCallbackDescriptor> ScriptApiSurface::Callbacks() {
    return {kCallbacks, sizeof(kCallbacks) / sizeof(kCallbacks[0])};
}

ScriptDescriptorSpan<ScriptTypedefDescriptor> ScriptApiSurface::Typedefs() {
    return {nullptr, 0};
}

ScriptDescriptorSpan<ScriptIntegerConstantDescriptor> ScriptApiSurface::GameEventConstants() {
    return {nullptr, 0};
}

ScriptDescriptorSpan<ScriptIntegerConstantDescriptor> ScriptApiSurface::ErrorConstants() {
    return {kErrorConstants, sizeof(kErrorConstants) / sizeof(kErrorConstants[0])};
}

ScriptDescriptorSpan<ScriptEnumDescriptor> ScriptApiSurface::Enums() {
    return {kEnums, sizeof(kEnums) / sizeof(kEnums[0])};
}

ScriptDescriptorSpan<ScriptEventTypeDescriptor> ScriptApiSurface::EventTypes() {
    return {kEventTypes, sizeof(kEventTypes) / sizeof(kEventTypes[0])};
}

} // namespace BML
