#pragma once

namespace BML {

class RuntimeLifecycle {
public:
    bool Running() const noexcept { return m_State == State::Running; }
    bool CleanupPending() const noexcept { return m_State == State::CleanupPending; }

    template <typename StartFn, typename StopFn>
    bool Start(StartFn start, StopFn stop) {
        if (Running())
            return true;
        if (CleanupPending() && !Stop(stop))
            return false;
        if (m_State != State::Stopped)
            return false;
        m_State = State::Starting;
        try {
            if (start()) {
                m_State = State::Running;
                return true;
            }
        } catch (...) {
            // Never propagate a startup exception into CK.
        }
        m_State = State::CleanupPending;
        Stop(stop);
        return false;
    }

    template <typename StopFn>
    bool Stop(StopFn stop) {
        if (m_State == State::Stopped)
            return true;
        if (!Running() && !CleanupPending())
            return false;
        m_State = State::Stopping;
        try {
            if (stop()) {
                m_State = State::Stopped;
                return true;
            }
        } catch (...) {
            // The next reset or frame can retry the remaining cleanup.
        }
        m_State = State::CleanupPending;
        return false;
    }

private:
    enum class State { Stopped, Starting, Running, Stopping, CleanupPending };
    State m_State = State::Stopped;
};

} // namespace BML
