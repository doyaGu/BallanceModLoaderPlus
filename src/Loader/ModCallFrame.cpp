#include "Loader/ModCallFrame.h"

namespace BML {

thread_local std::vector<ModCallFrame::CallEntry> ModCallFrame::s_CallEntries;

ModCallFrame::CallScope::CallScope(ModCallFrame &frame, bool ordinaryCallback) noexcept
    : m_Frame(&frame) {
    bool entered = false;
    try {
        for (auto &entry : s_CallEntries) {
            if (entry.Frame == &frame && entry.Depth != 0) {
                ++entry.Depth;
                entered = true;
                break;
            }
        }
        if (!entered) {
            for (auto &entry : s_CallEntries) {
                if (entry.Frame == &frame && entry.Depth == 0) {
                    entry.Depth = 1;
                    m_IsOutermost = true;
                    frame.m_ActiveCalls.fetch_add(1, std::memory_order_acq_rel);
                    entered = true;
                    break;
                }
            }
        }
        if (!entered) {
            for (auto &entry : s_CallEntries) {
                if (entry.Depth == 0) {
                    entry.Frame = &frame;
                    entry.Depth = 1;
                    m_IsOutermost = true;
                    frame.m_ActiveCalls.fetch_add(1, std::memory_order_acq_rel);
                    entered = true;
                    break;
                }
            }
        }
        if (!entered) {
            s_CallEntries.push_back({&frame, 1, {}});
            m_IsOutermost = true;
            frame.m_ActiveCalls.fetch_add(1, std::memory_order_acq_rel);
            entered = true;
        }
    } catch (...) {
        m_Frame = nullptr;
        m_IsOutermost = false;
        return;
    }

    if (ordinaryCallback) {
        const auto enterHook = frame.m_OrdinaryEnterHook.load(std::memory_order_acquire);
        const auto leaveHook = frame.m_OrdinaryLeaveHook.load(std::memory_order_acquire);
        if (enterHook && leaveHook && enterHook())
            m_LeaveHook = leaveHook;
    }
}

void ModCallFrame::CallScope::unlock() noexcept {
    if (m_LeaveHook) {
        const auto leaveHook = m_LeaveHook;
        m_LeaveHook = nullptr;
        leaveHook();
    }

    if (!m_Frame)
        return;

    for (auto &entry : s_CallEntries) {
        if (entry.Frame != m_Frame || entry.Depth == 0)
            continue;
        if (--entry.Depth == 0) {
            entry.Borrows.clear();
            m_Frame->m_ActiveCalls.fetch_sub(1, std::memory_order_acq_rel);
        }
        break;
    }

    m_Frame = nullptr;
    m_IsOutermost = false;
}

bool ModCallFrame::IsCallActiveOnCurrentThread() const noexcept {
    for (const auto &entry : s_CallEntries) {
        if (entry.Frame == this && entry.Depth != 0)
            return true;
    }
    return false;
}

size_t ModCallFrame::CallDepth() const noexcept {
    for (const auto &entry : s_CallEntries) {
        if (entry.Frame == this)
            return entry.Depth;
    }
    return 0;
}

void ModCallFrame::HoldBorrow(std::shared_ptr<const void> value) {
    if (!value)
        return;
    for (auto &entry : s_CallEntries) {
        if (entry.Frame != this || entry.Depth == 0)
            continue;
        for (const auto &held : entry.Borrows) {
            if (held.get() == value.get())
                return;
        }
        entry.Borrows.push_back(std::move(value));
        return;
    }
}

} // namespace BML
