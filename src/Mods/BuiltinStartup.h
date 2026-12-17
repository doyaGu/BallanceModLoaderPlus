#pragma once

namespace BML {

class BuiltinStartup {
public:
    enum class Stage { None, Behavior, Gui, Maps, Events, Tweaks, Console, Hud, Capabilities };

    // Record entry before calling the initializer: it may acquire only part
    // of its resources and then throw.
    void Enter(Stage stage) noexcept { m_Last = stage; }

    template <typename Cleanup>
    bool Unwind(Cleanup cleanup) noexcept {
        bool ok = true;
        while (m_Last != Stage::None) {
            const Stage stage = m_Last;
            m_Last = static_cast<Stage>(static_cast<int>(stage) - 1);
            try {
                cleanup(stage);
            } catch (...) {
                ok = false;
            }
        }
        return ok;
    }

private:
    Stage m_Last = Stage::None;
};

} // namespace BML
