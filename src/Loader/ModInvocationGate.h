#ifndef BML_MODINVOCATIONGATE_H
#define BML_MODINVOCATIONGATE_H

#include <cstddef>
#include <mutex>
#include <shared_mutex>
#include <utility>
#include <vector>

namespace BML {

class ModInvocationGate {
public:
    class CallLock {
    public:
        CallLock() = default;

        explicit CallLock(ModInvocationGate &gate, bool tryOnly = false)
            : m_Gate(&gate) {
            for (auto &entry : s_CallEntries) {
                if (entry.Gate == &gate) {
                    ++entry.Depth;
                    return;
                }
            }
            for (const auto &entry : s_MutationEntries) {
                if (entry.Gate == &gate) {
                    s_CallEntries.push_back({&gate, 1});
                    m_IsOutermost = true;
                    return;
                }
            }

            m_Lock = std::shared_lock<std::shared_mutex>(gate.m_Mutex, std::defer_lock);
            if (tryOnly) {
                if (!m_Lock.try_lock()) {
                    m_Gate = nullptr;
                    return;
                }
            } else {
                m_Lock.lock();
            }
            s_CallEntries.push_back({&gate, 1});
            m_OwnsUnderlyingLock = true;
            m_IsOutermost = true;
        }

        CallLock(const CallLock &) = delete;
        CallLock &operator=(const CallLock &) = delete;

        CallLock(CallLock &&other) noexcept {
            MoveFrom(other);
        }

        CallLock &operator=(CallLock &&other) noexcept {
            if (this != &other) {
                unlock();
                MoveFrom(other);
            }
            return *this;
        }

        ~CallLock() {
            unlock();
        }

        explicit operator bool() const noexcept { return m_Gate != nullptr; }

        bool IsOutermost() const noexcept {
            return m_Gate && m_IsOutermost;
        }

        void unlock() {
            if (!m_Gate)
                return;

            for (auto it = s_CallEntries.begin(); it != s_CallEntries.end(); ++it) {
                if (it->Gate != m_Gate)
                    continue;
                if (--it->Depth == 0)
                    s_CallEntries.erase(it);
                break;
            }
            if (m_OwnsUnderlyingLock)
                m_Lock.unlock();
            m_Gate = nullptr;
            m_OwnsUnderlyingLock = false;
            m_IsOutermost = false;
        }

    private:
        void MoveFrom(CallLock &other) {
            m_Gate = other.m_Gate;
            m_Lock = std::move(other.m_Lock);
            m_OwnsUnderlyingLock = other.m_OwnsUnderlyingLock;
            m_IsOutermost = other.m_IsOutermost;
            other.m_Gate = nullptr;
            other.m_OwnsUnderlyingLock = false;
            other.m_IsOutermost = false;
        }

        ModInvocationGate *m_Gate = nullptr;
        std::shared_lock<std::shared_mutex> m_Lock;
        bool m_OwnsUnderlyingLock = false;
        bool m_IsOutermost = false;
    };

    class MutationLock {
    public:
        MutationLock() = default;

        explicit MutationLock(ModInvocationGate &gate, bool tryOnly = false)
            : m_Gate(&gate) {
            for (auto &entry : s_MutationEntries) {
                if (entry.Gate == &gate) {
                    ++entry.Depth;
                    return;
                }
            }

            m_Lock = std::unique_lock<std::shared_mutex>(gate.m_Mutex, std::defer_lock);
            if (tryOnly) {
                if (!m_Lock.try_lock()) {
                    m_Gate = nullptr;
                    return;
                }
            } else {
                m_Lock.lock();
            }
            s_MutationEntries.push_back({&gate, 1});
            m_OwnsUnderlyingLock = true;
        }

        MutationLock(const MutationLock &) = delete;
        MutationLock &operator=(const MutationLock &) = delete;

        MutationLock(MutationLock &&other) noexcept {
            MoveFrom(other);
        }

        MutationLock &operator=(MutationLock &&other) noexcept {
            if (this != &other) {
                unlock();
                MoveFrom(other);
            }
            return *this;
        }

        explicit operator bool() const noexcept { return m_Gate != nullptr; }

        ~MutationLock() {
            unlock();
        }

        void unlock() {
            if (!m_Gate)
                return;

            for (auto it = s_MutationEntries.begin(); it != s_MutationEntries.end(); ++it) {
                if (it->Gate != m_Gate)
                    continue;
                if (--it->Depth == 0)
                    s_MutationEntries.erase(it);
                break;
            }
            if (m_OwnsUnderlyingLock)
                m_Lock.unlock();
            m_Gate = nullptr;
            m_OwnsUnderlyingLock = false;
        }

    private:
        void MoveFrom(MutationLock &other) {
            m_Gate = other.m_Gate;
            m_Lock = std::move(other.m_Lock);
            m_OwnsUnderlyingLock = other.m_OwnsUnderlyingLock;
            other.m_Gate = nullptr;
            other.m_OwnsUnderlyingLock = false;
        }

        ModInvocationGate *m_Gate = nullptr;
        std::unique_lock<std::shared_mutex> m_Lock;
        bool m_OwnsUnderlyingLock = false;
    };

    CallLock LockCall() {
        return CallLock(*this);
    }

    CallLock TryLockCall() { return CallLock(*this, true); }

    MutationLock LockMutation() {
        return MutationLock(*this);
    }

    MutationLock TryLockMutation() { return MutationLock(*this, true); }

    bool IsCallActiveOnCurrentThread() const {
        for (const auto &entry : s_CallEntries) {
            if (entry.Gate == this)
                return true;
        }
        return false;
    }

    bool IsMutationActiveOnCurrentThread() const {
        for (const auto &entry : s_MutationEntries) {
            if (entry.Gate == this)
                return true;
        }
        return false;
    }

private:
    struct CallEntry {
        ModInvocationGate *Gate = nullptr;
        size_t Depth = 0;
    };
    inline static thread_local std::vector<CallEntry> s_CallEntries;
    inline static thread_local std::vector<CallEntry> s_MutationEntries;
    std::shared_mutex m_Mutex;
};

} // namespace BML

#endif
