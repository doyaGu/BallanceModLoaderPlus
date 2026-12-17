#pragma once

#include <cstdint>
#include <cmath>

// IBML::AddTimer cannot report a rejected timer. Keep the two delays and
// interpolation on the game tick instead, so a reset cancels them together.
class BallSwitch {
public:
    enum class Phase { Idle, Waiting, Transform, Camera };

    bool Idle() const { return m_Phase == Phase::Idle; }
    unsigned Generation() const { return m_Generation; }
    void Reset() {
        ++m_Generation;
        m_Phase = Phase::Idle;
        m_Progress = 0;
    }

    void Begin(std::uint32_t tick) {
        if (!Idle())
            return;
        m_Phase = Phase::Waiting;
        m_Start = tick;
    }

    template <typename Suspend, typename Transform, typename Camera, typename Resume>
    void Advance(std::uint32_t tick, float delta, Suspend suspend, Transform transform,
                 Camera camera, Resume resume) {
        switch (m_Phase) {
        case Phase::Idle: return;
        case Phase::Waiting:
            if (tick - m_Start < 2)
                return;
            if (!suspend()) {
                m_Phase = Phase::Idle;
                return;
            }
            m_Start = tick;
            m_Phase = Phase::Transform;
            return;
        case Phase::Transform:
            if (tick == m_Start)
                return;
            if (transform()) {
                m_Start = tick;
                m_Progress = 1;
                m_Phase = Phase::Camera;
                return;
            }
            break;
        case Phase::Camera:
            if (tick == m_Start)
                return;
            m_Start = tick;
            if (m_Progress > 0 && std::isfinite(delta) && delta > 0 &&
                camera(m_Progress * m_Progress * m_Progress)) {
                m_Progress -= delta / 200;
                return;
            }
            camera(0);
            break;
        }
        Cancel(resume);
    }

    template <typename Resume>
    void Cancel(Resume resume) {
        const bool suspended = m_Phase == Phase::Transform || m_Phase == Phase::Camera;
        m_Phase = Phase::Idle;
        m_Progress = 0;
        if (suspended)
            resume();
    }

    // Only the last operation activates the game's transformation. Before it
    // succeeds each completed change can be undone in reverse order.
    template <typename Write, typename Release, typename Swap, typename Activate, typename Rollback>
    static bool Commit(Write write, Release release, Swap swap, Activate activate, Rollback rollback) {
        if (!write())
            return false;
        const bool released = release();
        const bool swapped = released && swap();
        if (swapped && activate())
            return true;
        rollback(released, swapped);
        return false;
    }

private:
    Phase m_Phase = Phase::Idle;
    std::uint32_t m_Start = 0;
    unsigned m_Generation = 0;
    float m_Progress = 0;
};
