#ifndef BML_TYPES_HPP
#define BML_TYPES_HPP

#include "BML/Input.h"
#include "BML/Mod.h"

#include <cstddef>
#include <cstdint>
#include <type_traits>
#include <utility>

namespace BML {

enum class Directory : uint32_t {
    Working = BML_DIR_WORKING,
    Temp = BML_DIR_TEMP,
    Game = BML_DIR_GAME,
    Loader = BML_DIR_LOADER,
    Config = BML_DIR_CONFIG,
    ModRoot = BML_MOD_DIRECTORY_ROOT,
};

enum class ModKind : uint32_t {
    Unknown = BML_MOD_KIND_UNKNOWN,
    Native = BML_MOD_KIND_NATIVE,
    Script = BML_MOD_KIND_SCRIPT,
};

enum class ModState : uint32_t {
    NotFound = BML_MOD_STATE_NOT_FOUND,
    Registered = BML_MOD_STATE_REGISTERED,
    Loaded = BML_MOD_STATE_LOADED,
    Failed = BML_MOD_STATE_FAILED,
};

enum class GameEvent : uint32_t {
    PreStartMenu = BML_GAME_EVENT_PRE_START_MENU,
    PostStartMenu = BML_GAME_EVENT_POST_START_MENU,
    ExitGame = BML_GAME_EVENT_EXIT_GAME,
    PreLoadLevel = BML_GAME_EVENT_PRE_LOAD_LEVEL,
    PostLoadLevel = BML_GAME_EVENT_POST_LOAD_LEVEL,
    StartLevel = BML_GAME_EVENT_START_LEVEL,
    PreResetLevel = BML_GAME_EVENT_PRE_RESET_LEVEL,
    PostResetLevel = BML_GAME_EVENT_POST_RESET_LEVEL,
    PauseLevel = BML_GAME_EVENT_PAUSE_LEVEL,
    UnpauseLevel = BML_GAME_EVENT_UNPAUSE_LEVEL,
    PreExitLevel = BML_GAME_EVENT_PRE_EXIT_LEVEL,
    PostExitLevel = BML_GAME_EVENT_POST_EXIT_LEVEL,
    PreNextLevel = BML_GAME_EVENT_PRE_NEXT_LEVEL,
    PostNextLevel = BML_GAME_EVENT_POST_NEXT_LEVEL,
    Dead = BML_GAME_EVENT_DEAD,
    PreEndLevel = BML_GAME_EVENT_PRE_END_LEVEL,
    PostEndLevel = BML_GAME_EVENT_POST_END_LEVEL,
    CounterActive = BML_GAME_EVENT_COUNTER_ACTIVE,
    CounterInactive = BML_GAME_EVENT_COUNTER_INACTIVE,
    BallNavActive = BML_GAME_EVENT_BALL_NAV_ACTIVE,
    BallNavInactive = BML_GAME_EVENT_BALL_NAV_INACTIVE,
    CamNavActive = BML_GAME_EVENT_CAM_NAV_ACTIVE,
    CamNavInactive = BML_GAME_EVENT_CAM_NAV_INACTIVE,
    BallOff = BML_GAME_EVENT_BALL_OFF,
    PreCheckpointReached = BML_GAME_EVENT_PRE_CHECKPOINT_REACHED,
    PostCheckpointReached = BML_GAME_EVENT_POST_CHECKPOINT_REACHED,
    LevelFinish = BML_GAME_EVENT_LEVEL_FINISH,
    GameOver = BML_GAME_EVENT_GAME_OVER,
    ExtraPoint = BML_GAME_EVENT_EXTRA_POINT,
    PreSubLife = BML_GAME_EVENT_PRE_SUB_LIFE,
    PostSubLife = BML_GAME_EVENT_POST_SUB_LIFE,
    PreLifeUp = BML_GAME_EVENT_PRE_LIFE_UP,
    PostLifeUp = BML_GAME_EVENT_POST_LIFE_UP,
};

inline constexpr size_t GameEventCount = 33u;

enum class CommandEventPhase : uint32_t {
    Pre = BML_COMMAND_EVENT_PRE,
    Post = BML_COMMAND_EVENT_POST,
    Execute = BML_COMMAND_EVENT_EXECUTE,
    Complete = BML_COMMAND_EVENT_COMPLETE,
};

// Matches BML_CommandStatus values in BML/Command.h.
enum class CommandStatus : int {
    Success = 0,
    Failure = 1,
    Syntax = 2,
    Disabled = 125,
    CheatRefused = 126,
    Unknown = 127,
};

enum class Key : uint32_t {
    None = 0u,
    Escape = BML_KEY_ESCAPE,
    Num1 = BML_KEY_1,
    Num2 = BML_KEY_2,
    Num3 = BML_KEY_3,
    Num4 = BML_KEY_4,
    Num5 = BML_KEY_5,
    Num6 = BML_KEY_6,
    Num7 = BML_KEY_7,
    Num8 = BML_KEY_8,
    Num9 = BML_KEY_9,
    Num0 = BML_KEY_0,
    Minus = BML_KEY_MINUS,
    Equals = BML_KEY_EQUALS,
    Back = BML_KEY_BACK,
    Tab = BML_KEY_TAB,
    Q = BML_KEY_Q,
    W = BML_KEY_W,
    E = BML_KEY_E,
    R = BML_KEY_R,
    T = BML_KEY_T,
    Y = BML_KEY_Y,
    U = BML_KEY_U,
    I = BML_KEY_I,
    O = BML_KEY_O,
    P = BML_KEY_P,
    LBracket = BML_KEY_LBRACKET,
    RBracket = BML_KEY_RBRACKET,
    Return = BML_KEY_RETURN,
    LControl = BML_KEY_LCONTROL,
    A = BML_KEY_A,
    S = BML_KEY_S,
    D = BML_KEY_D,
    F = BML_KEY_F,
    G = BML_KEY_G,
    H = BML_KEY_H,
    J = BML_KEY_J,
    K = BML_KEY_K,
    L = BML_KEY_L,
    Semicolon = BML_KEY_SEMICOLON,
    Apostrophe = BML_KEY_APOSTROPHE,
    Grave = BML_KEY_GRAVE,
    LShift = BML_KEY_LSHIFT,
    Backslash = BML_KEY_BACKSLASH,
    Z = BML_KEY_Z,
    X = BML_KEY_X,
    C = BML_KEY_C,
    V = BML_KEY_V,
    B = BML_KEY_B,
    N = BML_KEY_N,
    M = BML_KEY_M,
    Comma = BML_KEY_COMMA,
    Period = BML_KEY_PERIOD,
    Slash = BML_KEY_SLASH,
    RShift = BML_KEY_RSHIFT,
    Multiply = BML_KEY_MULTIPLY,
    LMenu = BML_KEY_LMENU,
    Space = BML_KEY_SPACE,
    Capital = BML_KEY_CAPITAL,
    F1 = BML_KEY_F1,
    F2 = BML_KEY_F2,
    F3 = BML_KEY_F3,
    F4 = BML_KEY_F4,
    F5 = BML_KEY_F5,
    F6 = BML_KEY_F6,
    F7 = BML_KEY_F7,
    F8 = BML_KEY_F8,
    F9 = BML_KEY_F9,
    F10 = BML_KEY_F10,
    NumLock = BML_KEY_NUMLOCK,
    Scroll = BML_KEY_SCROLL,
    Numpad7 = BML_KEY_NUMPAD7,
    Numpad8 = BML_KEY_NUMPAD8,
    Numpad9 = BML_KEY_NUMPAD9,
    Subtract = BML_KEY_SUBTRACT,
    Numpad4 = BML_KEY_NUMPAD4,
    Numpad5 = BML_KEY_NUMPAD5,
    Numpad6 = BML_KEY_NUMPAD6,
    Add = BML_KEY_ADD,
    Numpad1 = BML_KEY_NUMPAD1,
    Numpad2 = BML_KEY_NUMPAD2,
    Numpad3 = BML_KEY_NUMPAD3,
    Numpad0 = BML_KEY_NUMPAD0,
    Decimal = BML_KEY_DECIMAL,
    F11 = BML_KEY_F11,
    F12 = BML_KEY_F12,
    F13 = BML_KEY_F13,
    F14 = BML_KEY_F14,
    F15 = BML_KEY_F15,
    Kana = BML_KEY_KANA,
    Convert = BML_KEY_CONVERT,
    NoConvert = BML_KEY_NOCONVERT,
    Yen = BML_KEY_YEN,
    NumpadEquals = BML_KEY_NUMPADEQUALS,
    Circumflex = BML_KEY_CIRCUMFLEX,
    At = BML_KEY_AT,
    Colon = BML_KEY_COLON,
    Underline = BML_KEY_UNDERLINE,
    Kanji = BML_KEY_KANJI,
    Stop = BML_KEY_STOP,
    Ax = BML_KEY_AX,
    Unlabeled = BML_KEY_UNLABELED,
    NumpadEnter = BML_KEY_NUMPADENTER,
    RControl = BML_KEY_RCONTROL,
    NumpadComma = BML_KEY_NUMPADCOMMA,
    Divide = BML_KEY_DIVIDE,
    SysRq = BML_KEY_SYSRQ,
    RMenu = BML_KEY_RMENU,
    Home = BML_KEY_HOME,
    Up = BML_KEY_UP,
    Prior = BML_KEY_PRIOR,
    Left = BML_KEY_LEFT,
    Right = BML_KEY_RIGHT,
    End = BML_KEY_END,
    Down = BML_KEY_DOWN,
    Next = BML_KEY_NEXT,
    Insert = BML_KEY_INSERT,
    Delete = BML_KEY_DELETE,
    LWin = BML_KEY_LWIN,
    RWin = BML_KEY_RWIN,
    Apps = BML_KEY_APPS,
};

enum class KeyEventState : uint32_t {
    None = BML_INPUT_KEY_NONE,
    Pressed = BML_INPUT_KEY_PRESSED,
    Released = BML_INPUT_KEY_RELEASED,
};

enum class InputDevice : uint32_t {
    Keyboard = BML_INPUT_DEVICE_KEYBOARD,
    Mouse = BML_INPUT_DEVICE_MOUSE,
    Joystick = BML_INPUT_DEVICE_JOYSTICK,
};

enum class InputMask : uint32_t {
    None = 0u,
    Keyboard = BML_INPUT_BLOCK_KEYBOARD,
    Mouse = BML_INPUT_BLOCK_MOUSE,
    Joystick = BML_INPUT_BLOCK_JOYSTICK,
    All = BML_INPUT_BLOCK_ALL,
};

[[nodiscard]] constexpr InputMask operator|(InputMask lhs, InputMask rhs) noexcept {
    return static_cast<InputMask>(static_cast<uint32_t>(lhs) | static_cast<uint32_t>(rhs));
}

[[nodiscard]] constexpr InputMask operator&(InputMask lhs, InputMask rhs) noexcept {
    return static_cast<InputMask>(static_cast<uint32_t>(lhs) & static_cast<uint32_t>(rhs));
}

constexpr InputMask &operator|=(InputMask &lhs, InputMask rhs) noexcept {
    lhs = lhs | rhs;
    return lhs;
}

[[nodiscard]] constexpr bool HasFlag(InputMask value, InputMask flag) noexcept {
    return (static_cast<uint32_t>(value) & static_cast<uint32_t>(flag)) != 0u;
}

enum class CursorShape : uint32_t {
    NormalSelect = BML_CURSOR_NORMALSELECT,
    Busy = BML_CURSOR_BUSY,
    Move = BML_CURSOR_MOVE,
    LinkSelect = BML_CURSOR_LINKSELECT,
};

// Matches BML_UIHUDElement values in BML/UI.h.
enum class HudFlags : uint32_t {
    None = 0u,
    Title = 1u,
    FPS = 2u,
    Speedrun = 4u,
    All = 7u,
};

[[nodiscard]] constexpr HudFlags operator|(HudFlags lhs, HudFlags rhs) noexcept {
    return static_cast<HudFlags>(static_cast<uint32_t>(lhs) | static_cast<uint32_t>(rhs));
}

[[nodiscard]] constexpr HudFlags operator&(HudFlags lhs, HudFlags rhs) noexcept {
    return static_cast<HudFlags>(static_cast<uint32_t>(lhs) & static_cast<uint32_t>(rhs));
}

constexpr HudFlags &operator|=(HudFlags &lhs, HudFlags rhs) noexcept {
    lhs = lhs | rhs;
    return lhs;
}

[[nodiscard]] constexpr bool HasFlag(HudFlags value, HudFlags flag) noexcept {
    return (static_cast<uint32_t>(value) & static_cast<uint32_t>(flag)) != 0u;
}

// Matches BML_OBJECT_* values in BML/Scene.h.
enum class ShowOption : uint32_t {
    Hide = 0u,
    Show = 1u,
    HierarchicalHide = 2u,
};

// Opt-in move-only RAII scope adapter for otherwise Mod-lifetime-managed handles.
template <class Handle>
class Scoped final {
public:
    Scoped() noexcept = default;
    explicit Scoped(Handle handle) noexcept : m_Handle(std::move(handle)), m_Active(true) {}

    ~Scoped() noexcept { Reset(); }

    Scoped(const Scoped &) = delete;
    Scoped &operator=(const Scoped &) = delete;

    Scoped(Scoped &&other) noexcept
        : m_Handle(std::move(other.m_Handle)),
          m_Active(std::exchange(other.m_Active, false)) {}

    Scoped &operator=(Scoped &&other) noexcept {
        if (this != &other) {
            Reset();
            m_Handle = std::move(other.m_Handle);
            m_Active = std::exchange(other.m_Active, false);
        }
        return *this;
    }

    void Reset() noexcept {
        if (!std::exchange(m_Active, false))
            return;
        if constexpr (requires(Handle &h) { (void)h.Cancel(); }) {
            (void)m_Handle.Cancel();
        } else if constexpr (requires(Handle &h) { (void)h.Release(); }) {
            (void)m_Handle.Release();
        }
        m_Handle = Handle{};
    }

    [[nodiscard]] Handle Release() noexcept {
        m_Active = false;
        return std::exchange(m_Handle, Handle{});
    }

    [[nodiscard]] bool IsActive() const noexcept { return m_Active; }
    [[nodiscard]] explicit operator bool() const noexcept { return m_Active; }
    [[nodiscard]] Handle &Get() noexcept { return m_Handle; }
    [[nodiscard]] const Handle &Get() const noexcept { return m_Handle; }
    [[nodiscard]] Handle *operator->() noexcept { return &m_Handle; }
    [[nodiscard]] const Handle *operator->() const noexcept { return &m_Handle; }

private:
    Handle m_Handle{};
    bool m_Active = false;
};

} // namespace BML

#endif // BML_TYPES_HPP
