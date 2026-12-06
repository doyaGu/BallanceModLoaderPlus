#ifndef BML_CUSTOMMAPS_LEVELLOADER_H
#define BML_CUSTOMMAPS_LEVELLOADER_H

#include <optional>
#include <string>
#include <string_view>

#include "BML/Behavior.hpp"

class CKDataArray;

namespace CustomMap {

class LevelLoader {
public:
    class Transaction {
    public:
        Transaction() = default;
        Transaction(Transaction &&) noexcept = default;
        Transaction &operator=(Transaction &&) noexcept = default;

        Transaction(const Transaction &) = delete;
        Transaction &operator=(const Transaction &) = delete;

        [[nodiscard]] explicit operator bool() const noexcept;
        [[nodiscard]] BML::Behavior::Result<void> Stage(
            std::string_view mapFile, int level,
            CKDataArray *currentLevel) const;
        [[nodiscard]] BML::Behavior::Result<void> Rollback(
            CKDataArray *currentLevel) const;
        [[nodiscard]] BML::Behavior::Result<void> ClearRoute() const;
        [[nodiscard]] BML::Behavior::ObjectRef LoadNode() const noexcept { return m_LoadNode; }

    private:
        struct Snapshot {
            std::string MapFile;
            int CurrentLevel = 0;
            int LevelRow = 0;
            bool LoadCustom = false;
        };

        Transaction(BML::Behavior::Submission::Installation instance,
                    BML::Behavior::Edit::Port mapFile,
                    BML::Behavior::Edit::Port levelRow,
                    BML::Behavior::Edit::Port loadCustom,
                    BML::Behavior::ObjectRef loadNode, Snapshot previous);

        BML::Behavior::Submission::Installation m_Instance;
        BML::Behavior::Edit::Port m_MapFile;
        BML::Behavior::Edit::Port m_LevelRow;
        BML::Behavior::Edit::Port m_LoadCustom;
        BML::Behavior::ObjectRef m_LoadNode{};
        Snapshot m_Previous;

        friend class LevelLoader;
    };

    [[nodiscard]] BML::Behavior::Result<void> Install(
        BML::Behavior::Session &behavior);
    [[nodiscard]] BML::Behavior::Result<void> Refresh();
    [[nodiscard]] BML::Behavior::Result<Transaction> Begin(
        CKDataArray *currentLevel) const;
    [[nodiscard]] BML::Behavior::Result<BML::Behavior::CloseState> Close();

    void Invalidate() noexcept;
    [[nodiscard]] bool IsReady() const noexcept;
    [[nodiscard]] bool IsRetiring() const noexcept;

private:
    template <class T>
    [[nodiscard]] static BML::Behavior::Result<T> Read(
        const BML::Behavior::Submission::Installation &instance,
        const BML::Behavior::Edit::Port &port, std::string_view name);

    [[nodiscard]] static BML::Behavior::Status AddContext(
        BML::Behavior::Status status, std::string message);
    [[nodiscard]] static BML::Behavior::Result<void> AddContext(
        BML::Behavior::Result<void> result, std::string message);

    template <class T = void>
    [[nodiscard]] static BML::Behavior::Result<T> Failure(
        int code, BML::Behavior::Error error, std::string message);

    static void RememberFirstFailure(
        BML::Behavior::Result<void> &result,
        BML::Behavior::Result<void> candidate);
    void ClearPorts();

    BML::Behavior::Submission m_Submission;
    std::optional<BML::Behavior::Submission::Installation> m_Instance;
    BML::Behavior::Edit::Node m_LoadNode;
    BML::Behavior::Edit::Port m_MapFile;
    BML::Behavior::Edit::Port m_LevelRow;
    BML::Behavior::Edit::Port m_LoadCustom;
    bool m_Retiring = false;
    bool m_ClosePending = false;
};

} // namespace CustomMap

#endif // BML_CUSTOMMAPS_LEVELLOADER_H
