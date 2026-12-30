#ifndef BML_CUSTOMMAPS_LEVELLOADER_H
#define BML_CUSTOMMAPS_LEVELLOADER_H

#include <string>
#include <string_view>

#include "BML/Behavior.hpp"

#include "CustomMaps/LevelWrites.h"

class CKBehavior;
class CKDataArray;
class ModContext;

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

        [[nodiscard]] BML::Result<void> Stage(
            std::string_view mapFile, int level,
            CKDataArray *currentLevel);
        [[nodiscard]] BML::Result<void> Rollback(
            CKDataArray *currentLevel);
        [[nodiscard]] BML::Result<void> ClearRoute() const;
        [[nodiscard]] BML_ObjectRef LoadNode() const noexcept { return m_LoadNode; }

    private:
        struct Snapshot {
            std::string MapFile;
            int CurrentLevel = 0;
            int LevelRow = 0;
            bool LoadCustom = false;
        };

        ModContext *m_Context = nullptr;
        BML::PortRef m_MapFile, m_LevelRow, m_LoadCustom;
        BML_ObjectRef m_LoadNode{}, m_Table{};
        LevelWrites m_Writes;
        Snapshot m_Previous;

        friend class LevelLoader;
    };

    void Install(ModContext &context, CKBehavior *script);
    [[nodiscard]] BML::Result<void> Refresh();
    [[nodiscard]] BML::Result<Transaction> Begin(CKDataArray *currentLevel) const;
    [[nodiscard]] BML::Result<void> Close();
    [[nodiscard]] bool IsReady() const noexcept { return !m_Pending && m_Patch.IsValid(); }

private:
    ModContext *m_Context = nullptr;
    BML_ObjectRef m_Script{}, m_LoadNode{};
    BML::PortRef m_MapFile, m_LevelRow, m_LoadCustom;
    BML::Patch m_Patch;
    bool m_Pending = false;
};

} // namespace CustomMap

#endif // BML_CUSTOMMAPS_LEVELLOADER_H
