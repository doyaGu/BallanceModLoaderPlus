#include "CustomMaps/LevelLoader.h"

#include <cstdint>
#include <utility>

#include "CKAll.h"

#include "BML/Guids/Logics.h"
#include "BML/Guids/Narratives.h"

#include "Behavior/World.h"
#include "Gameplay/ScriptTarget.h"
#include "Loader/ModContext.h"

namespace CustomMap {
using namespace BML;
namespace {
bool Writable(CKParameter *p) {
    if (!p)
        return false;
    if (p->GetClassID() != CKCID_PARAMETERLOCAL)
        return true;
    auto *owner = CKBehavior::Cast(p->GetOwner());
    if (!owner)
        return false;
    const int index = owner->GetLocalParameterPosition(static_cast<CKParameterLocal *>(p));
    return index >= 0 && !owner->IsLocalParameterSetting(index);
}

bool HasLevelCell(CKDataArray *table) {
    if (!table || table->GetRowCount() < 1 || table->GetColumnCount() < 1)
        return false;
    if (table->GetColumnType(0) == CKARRAYTYPE_INT)
        return true;
    if (table->GetColumnType(0) != CKARRAYTYPE_PARAMETER ||
        table->GetColumnParameterGuid(0) != CKPGUID_INT)
        return false;
    auto *cell = table->GetElement(0, 0);
    auto *p = cell ? reinterpret_cast<CKParameter *>(*cell) : nullptr;
    return p && p->GetGUID() == CKPGUID_INT && p->GetDataSize() == sizeof(int);
}

Result<void> SetLevel(CKDataArray *table, int value) {
    if (!HasLevelCell(table) || !table->SetElementValue(0, 0, &value))
        return Result<void>::Failure(BML_ERROR_FAIL);
    return Result<void>::Success();
}
} // namespace

Result<void> LevelLoader::Transaction::Stage(
    std::string_view mapFile, int level, CKDataArray *currentLevel) {
    if (!m_Context || !currentLevel || m_Context->ObjectRefs().Resolve(m_Table) != currentLevel)
        return Result<void>::Failure(BML_ERROR_INVALID_HANDLE);
    if (!m_Context->ObjectRefs().Resolve(m_LoadNode) || !m_MapFile.IsValid() ||
        !m_LevelRow.IsValid() || !m_LoadCustom.IsValid() || !HasLevelCell(currentLevel))
        return Result<void>::Failure(BML_ERROR_OBJECT_INVALID);
    return m_Writes.Stage([&](LevelWrites::Field field) {
        switch (field) {
        case LevelWrites::File: return m_MapFile.Set(mapFile);
        case LevelWrites::CurrentLevel: return SetLevel(currentLevel, level);
        case LevelWrites::Row: return m_LevelRow.Set(level - 1);
        case LevelWrites::Custom: return m_LoadCustom.Set(true);
        default: return Result<void>::Failure(BML_ERROR_INVALID_PARAMETER);
        }
    });
}

Result<void> LevelLoader::Transaction::Rollback(CKDataArray *currentLevel) {
    if (!m_Context)
        return Result<void>::Failure(BML_ERROR_INVALID_HANDLE);
    return m_Writes.Rollback([&](LevelWrites::Field field) {
        switch (field) {
        case LevelWrites::Custom: return m_LoadCustom.Set(m_Previous.LoadCustom);
        case LevelWrites::Row: return m_LevelRow.Set(m_Previous.LevelRow);
        case LevelWrites::CurrentLevel:
            if (m_Context->ObjectRefs().Resolve(m_Table) != currentLevel)
                return Result<void>::Failure(BML_ERROR_OBJECT_INVALID);
            return SetLevel(currentLevel, m_Previous.CurrentLevel);
        case LevelWrites::File: return m_MapFile.Set(m_Previous.MapFile);
        default: return Result<void>::Failure(BML_ERROR_INVALID_PARAMETER);
        }
    });
}

Result<void> LevelLoader::Transaction::ClearRoute() const {
    if (!m_Context)
        return Result<void>::Failure(BML_ERROR_INVALID_HANDLE);
    return m_LoadCustom.Set(false);
}

void LevelLoader::Install(ModContext &context, CKBehavior *script) {
    if (!UniqueGameScript(context.GetCKContext(), script))
        script = nullptr;
    if (script && context.ObjectRefs().Resolve(m_Script) == script && IsReady())
        return;
    m_Context = &context;
    m_Script = script ? context.ObjectRefs().Issue(script) : BML_ObjectRef{};
    m_Pending = true;
}

Result<void> LevelLoader::Refresh() {
    if (!m_Pending)
        return Result<void>::Success();
    auto closed = m_Patch.Close();
    if (!closed) {
        m_Pending = GraphRuntime::RestorePending(closed.Code());
        return m_Pending ? Result<void>::Failure(BML_ERROR_BUSY) : closed;
    }
    m_Pending = false;
    auto b = GraphRuntime::System(m_Context->GetCKContext());
    auto root = b.Inspect(m_Script);
    if (!root)
        return Result<void>::Failure(root.Code());
    auto graph = root->FindUnique("Load LevelXX").ValueOr({});
    auto level = graph.Inspect().ValueOr({});
    auto entry = level.NextLink(level.In(0));
    auto first = level.Next(level.In(0));
    auto loader = level.FindUnique("Object Load", GameScript::Type(VT_NARRATIVES_OBJECTLOAD));
    auto *cell = first ? GraphRuntime::Native(*first) : nullptr;
    auto *load = loader ? GraphRuntime::Native(*loader) : nullptr;
    auto *levelNode = GraphRuntime::Native(graph);
    if (!entry || !cell || !load || !levelNode ||
        first->Name() != "Get Cell" || cell->GetPrototypeGuid() != VT_LOGICS_GETCELL)
        return Result<void>::Failure(BML_ERROR_NOT_FOUND);

    // Verify the actual storage, including its native type. A successful
    // lossless numeric read alone cannot prove that this is an integer slot.
    CKParameter *path = nullptr, *index = nullptr;
    for (int i = 0; i < load->GetInputParameterCount(); ++i) {
        auto *pin = load->GetInputParameter(i);
        if (pin && pin->GetName() && std::string_view(pin->GetName()) == "File")
            path = pin->GetRealSource();
    }
    for (int i = 0; i < levelNode->GetLocalParameterCount(); ++i) {
        auto *local = levelNode->GetLocalParameter(i);
        if (local && local->GetName() && std::string_view(local->GetName()) == "AllLevel row")
            index = local;
    }
    auto file = loader->Pin("File").RealSource();
    if (!Writable(path) || path->GetGUID() != CKPGUID_STRING || !file.IsValid() ||
        !Writable(index) || index->GetGUID() != CKPGUID_INT || !level.Local("AllLevel row").IsValid())
        return Result<void>::Failure(BML_ERROR_TYPE_MISMATCH);

    auto edit = level.Edit();
    auto selector = edit.Add(Block(GameScript::Type(VT_LOGICS_BINARYSWITCH)));
    auto custom = edit.AddLocal("Custom Level", false, Access::ReadWrite);
    edit.BindTo(custom, selector.Pin(0));
    edit.Reconnect(*entry, selector.Out(1), entry->To());
    edit.Flow(level.In(0), selector.In(0));
    edit.Flow(selector.Out(0), loader->In(0));
    auto patch = b.Commit(edit, "Custom level");
    if (!patch) {
        m_Pending = patch.Code() == BML_ERROR_BUSY;
        return Result<void>::Failure(patch.Code());
    }

    // Adding a local changed the graph layout. Resolve its published storage
    // and reacquire the stock row against the committed layout.
    auto flag = patch->Resolve(custom);
    auto current = b.Inspect(m_Context->ObjectRefs().Issue(levelNode));
    if (!flag || !current)
        return Result<void>::Failure(flag ? current.Code() : flag.Code());
    auto row = current->Local("AllLevel row").Ref();
    auto newFile = current->FindUnique("Object Load", GameScript::Type(VT_NARRATIVES_OBJECTLOAD)).ValueOr({}).Pin("File").RealSource();
    if (!row || !newFile.IsValid())
        return Result<void>::Failure(BML_ERROR_OBJECT_INVALID);
    m_LoadNode = m_Context->ObjectRefs().Issue(load);
    m_MapFile = newFile;
    m_LevelRow = *row;
    m_LoadCustom = *flag;
    m_Patch = patch.Take();
    return Result<void>::Success();
}

Result<LevelLoader::Transaction> LevelLoader::Begin(CKDataArray *currentLevel) const {
    using R = Result<Transaction>;
    if (!IsReady() || !HasLevelCell(currentLevel))
        return R::Failure(BML_ERROR_INVALID_HANDLE);
    Transaction tx;
    tx.m_Context = m_Context;
    tx.m_LoadNode = m_LoadNode;
    tx.m_Table = m_Context->ObjectRefs().Issue(currentLevel);
    tx.m_MapFile = m_MapFile;
    tx.m_LevelRow = m_LevelRow;
    tx.m_LoadCustom = m_LoadCustom;
    auto file = m_MapFile.Get<std::string>();
    auto row = m_LevelRow.Get<int>();
    auto custom = m_LoadCustom.Get<bool>();
    if (!tx.m_Table.Domain || !m_Context->ObjectRefs().Resolve(m_LoadNode) || !file || !row || !custom ||
        !currentLevel->GetElementValue(0, 0, &tx.m_Previous.CurrentLevel))
        return R::Failure(BML_ERROR_UNAVAILABLE);
    tx.m_Previous.MapFile = file.Take();
    tx.m_Previous.LevelRow = row.Value();
    tx.m_Previous.LoadCustom = custom.Value();
    return R::Success(std::move(tx));
}

Result<void> LevelLoader::Close() {
    m_Pending = false;
    m_Script = m_LoadNode = {};
    m_MapFile = m_LevelRow = m_LoadCustom = {};
    m_Context = nullptr;
    return m_Patch.Close();
}

} // namespace CustomMap
