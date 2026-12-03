#ifndef BML_LOADER_MOD_CALL_FRAME_H
#define BML_LOADER_MOD_CALL_FRAME_H

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

namespace BML {

// Tracks nested execution on the current thread and pins short-lived host
// borrows (such as keyboard snapshots) until the outermost call scope exits.
// Unlike ModInvocationGate, this does not hold any cross-thread blocking lock.
class ModCallFrame {
public:
    using OrdinaryCallbackEnterHook = bool (*)() noexcept;
    using OrdinaryCallbackLeaveHook = void (*)() noexcept;

    class CallScope {
    public:
        CallScope() noexcept = default;
        explicit CallScope(ModCallFrame &frame, bool ordinaryCallback = false) noexcept;

        CallScope(const CallScope &) = delete;
        CallScope &operator=(const CallScope &) = delete;

        CallScope(CallScope &&other) noexcept { MoveFrom(other); }

        CallScope &operator=(CallScope &&other) noexcept {
            if (this != &other) {
                unlock();
                MoveFrom(other);
            }
            return *this;
        }

        ~CallScope() { unlock(); }

        bool IsOutermost() const noexcept { return m_Frame && m_IsOutermost; }

        void unlock() noexcept;

    private:
        void MoveFrom(CallScope &other) noexcept {
            m_Frame = other.m_Frame;
            m_IsOutermost = other.m_IsOutermost;
            m_LeaveHook = other.m_LeaveHook;
            other.m_Frame = nullptr;
            other.m_IsOutermost = false;
            other.m_LeaveHook = nullptr;
        }

        ModCallFrame *m_Frame = nullptr;
        bool m_IsOutermost = false;
        OrdinaryCallbackLeaveHook m_LeaveHook = nullptr;
    };

    ModCallFrame() noexcept = default;
    ~ModCallFrame() = default;

    ModCallFrame(const ModCallFrame &) = delete;
    ModCallFrame &operator=(const ModCallFrame &) = delete;

    void SetOrdinaryCallbackHooks(OrdinaryCallbackEnterHook enter,
                                  OrdinaryCallbackLeaveHook leave) noexcept {
        m_OrdinaryEnterHook.store(enter, std::memory_order_release);
        m_OrdinaryLeaveHook.store(leave, std::memory_order_release);
    }

    CallScope EnterCall() noexcept { return CallScope(*this, false); }
    CallScope EnterOrdinaryCallback() noexcept { return CallScope(*this, true); }

    bool IsCallActiveOnCurrentThread() const noexcept;
    size_t CallDepth() const noexcept;
    uint32_t ActiveCallCount() const noexcept {
        return m_ActiveCalls.load(std::memory_order_acquire);
    }

    // Host-owned immutable snapshots are pinned until the outer call scope exits.
    // Inactive thread-local entries retain buffer capacity so steady-state reads
    // remain allocation-free.
    void HoldBorrow(std::shared_ptr<const void> value);

private:
    struct CallEntry {
        ModCallFrame *Frame = nullptr;
        size_t Depth = 0;
        std::vector<std::shared_ptr<const void>> Borrows;
    };

    static thread_local std::vector<CallEntry> s_CallEntries;
    std::atomic<uint32_t> m_ActiveCalls{0};
    std::atomic<OrdinaryCallbackEnterHook> m_OrdinaryEnterHook{nullptr};
    std::atomic<OrdinaryCallbackLeaveHook> m_OrdinaryLeaveHook{nullptr};
};

} // namespace BML

#endif // BML_LOADER_MOD_CALL_FRAME_H
