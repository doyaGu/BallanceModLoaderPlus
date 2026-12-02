#include "ScriptBuiltinFacade.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <new>
#include <string>
#include <vector>

#include <angelscript.h>

#include "BML/Gameplay.h"

#include "Api/BuiltinCapabilities.h"
#include "Loader/ModContext.h"
#include "ScriptMod.h"
#include "ScriptModRuntime.h"
#include "ScriptRuntimeScope.h"
#include "ScriptFunctionSupport.h"
#include "ScriptStringInterop.h"

namespace {

struct LevelState {
    int Id = 0;
    BML_ObjectRef ActiveBall{};
    BML_Mat4 ResetMatrix{};
    int Points = 0;
};

struct EnergyState {
    int Points = 0;
    int Lives = 0;
    int StartPoints = 0;
    int StartLives = 0;
    float TimeFactor = 0.0f;
    int LifeBonus = 0;
};

struct CatalogEntry {
    std::string File;
    std::string StartBall;
    std::string Sky;
    int Bonus = 0;
    int Music = 0;
    bool FileTruncated = false;
    bool StartBallTruncated = false;
    bool SkyTruncated = false;
};

struct Checkpoint {
    BML_Mat4 Matrix{};
    BML_ObjectRef Object{};
};

struct Resetpoint {
    BML_ObjectRef Object{};
};

std::string g_FacadeRegistrationError;

template <typename T>
void ConstructValue(T *self) {
    new (self) T();
}

template <typename T>
void CopyConstructValue(const T &other, T *self) {
    new (self) T(other);
}

template <typename T>
void DestructValue(T *self) {
    self->~T();
}

template <typename T>
T &AssignValue(const T &other, T *self) {
    *self = other;
    return *self;
}

#define BML_AS_DEFINE_IMC_VALUE(Type, Suffix)                                     \
    static void Construct##Suffix(Type *self) { ConstructValue(self); }            \
    static void CopyConstruct##Suffix(const Type &other, Type *self) {              \
        CopyConstructValue(other, self);                                            \
    }                                                                                \
    static void Destruct##Suffix(Type *self) { DestructValue(self); }               \
    static Type &Assign##Suffix(const Type &other, Type *self) {                    \
        return AssignValue(other, self);                                            \
    }

BML_AS_DEFINE_IMC_VALUE(LevelState, LevelState)
BML_AS_DEFINE_IMC_VALUE(EnergyState, EnergyState)
BML_AS_DEFINE_IMC_VALUE(CatalogEntry, CatalogEntry)
BML_AS_DEFINE_IMC_VALUE(Checkpoint, Checkpoint)
BML_AS_DEFINE_IMC_VALUE(Resetpoint, Resetpoint)

#undef BML_AS_DEFINE_IMC_VALUE

struct ValueTypeRegistration {
    const char *Name;
    int Size;
    asQWORD Flags;
    asSFuncPtr Construct;
    asSFuncPtr CopyConstruct;
    asSFuncPtr Destruct;
    asSFuncPtr Assign;
};

template <typename T>
ValueTypeRegistration ValueType(const char *name,
                                asSFuncPtr construct,
                                asSFuncPtr copyConstruct,
                                asSFuncPtr destruct,
                                asSFuncPtr assign) {
    return {name, sizeof(T), asOBJ_VALUE | asGetTypeTraits<T>(), construct, copyConstruct, destruct, assign};
}

bool Register(asIScriptEngine *engine, int status, const char *declaration, const char **errorMessage) {
    if (status >= 0)
        return true;
    g_FacadeRegistrationError = "Failed to register built-in facade declaration: ";
    g_FacadeRegistrationError += declaration;
    g_FacadeRegistrationError += " returned ";
    g_FacadeRegistrationError += std::to_string(status);
    if (errorMessage)
        *errorMessage = g_FacadeRegistrationError.c_str();
    if (engine)
        engine->SetDefaultNamespace("");
    return false;
}

bool RegisterValue(asIScriptEngine *engine, const ValueTypeRegistration &registration, const char **errorMessage) {
    const std::string copyConstructor = std::string("void f(const ") + registration.Name + " &in)";
    const std::string assign = std::string(registration.Name) + " &opAssign(const " + registration.Name + " &in)";
    return Register(engine,
                    engine->RegisterObjectType(registration.Name, registration.Size, registration.Flags),
                    registration.Name,
                    errorMessage) &&
           Register(engine,
                    engine->RegisterObjectBehaviour(registration.Name,
                                                    asBEHAVE_CONSTRUCT,
                                                    "void f()",
                                                    registration.Construct,
                                                    asCALL_CDECL_OBJLAST),
                    "value default constructor",
                    errorMessage) &&
           Register(engine,
                    engine->RegisterObjectBehaviour(registration.Name,
                                                    asBEHAVE_CONSTRUCT,
                                                    copyConstructor.c_str(),
                                                    registration.CopyConstruct,
                                                    asCALL_CDECL_OBJLAST),
                    "value copy constructor",
                    errorMessage) &&
           Register(engine,
                    engine->RegisterObjectBehaviour(registration.Name,
                                                    asBEHAVE_DESTRUCT,
                                                    "void f()",
                                                    registration.Destruct,
                                                    asCALL_CDECL_OBJLAST),
                    "value destructor",
                    errorMessage) &&
           Register(engine,
                    engine->RegisterObjectMethod(registration.Name,
                                                 assign.c_str(),
                                                 registration.Assign,
                                                 asCALL_CDECL_OBJLAST),
                    "value assignment",
                    errorMessage);
}

ModContext *GetCurrentModContext() {
    BML::ScriptMod *mod = BML::ScriptModRuntime::GetCurrentScriptMod();
    return mod ? mod->GetModContext() : nullptr;
}

int ReadHighScore(const BML::ScriptGameplayView *view, int &out) {
    ModContext *context = nullptr;
    const int status = BML::ValidateScriptGameplayView(view, context);
    return status == BML_OK ? ReadBuiltinGameplayHighScore(*context, out) : status;
}

int ReadLevel(const BML::ScriptGameplayView *view, LevelState &out) {
    ModContext *context = nullptr;
    int status = BML::ValidateScriptGameplayView(view, context);
    BML_GameplayLevelState value = {};
    if (status == BML_OK) status = ReadBuiltinGameplayLevel(*context, value);
    if (status == BML_OK)
        out = {value.Id, value.ActiveBall, value.ResetMatrix, value.Points};
    return status;
}

int ReadEnergy(const BML::ScriptGameplayView *view, EnergyState &out) {
    ModContext *context = nullptr;
    int status = BML::ValidateScriptGameplayView(view, context);
    BML_GameplayEnergyState value = {};
    if (status == BML_OK) status = ReadBuiltinGameplayEnergy(*context, value);
    if (status == BML_OK) {
        out = {value.Points, value.Lives, value.StartPoints, value.StartLives,
               value.TimeFactor, value.LifeBonus};
    }
    return status;
}

CKObject *ResolveScriptObject(const BML_ObjectRef &reference) {
    ModContext *context = GetCurrentModContext();
    return context && reference.Domain != 0
               ? context->ObjectRefs().Resolve(reference)
               : nullptr;
}

CKObject *BorrowActiveBall(const LevelState *value) {
    return value ? ResolveScriptObject(value->ActiveBall) : nullptr;
}

CKObject *BorrowCheckpointObject(const Checkpoint *value) {
    return value ? ResolveScriptObject(value->Object) : nullptr;
}

CKObject *BorrowResetpointObject(const Resetpoint *value) {
    return value ? ResolveScriptObject(value->Object) : nullptr;
}

template <class T, const char *OutOfBoundsMessage>
class SnapshotList final {
public:
    explicit SnapshotList(std::vector<T> items) : m_Items(std::move(items)) {}
    void AddRef() { ++m_References; }
    void Release() {
        if (!--m_References)
            delete this;
    }
    uint32_t Length() const { return static_cast<uint32_t>(m_Items.size()); }
    bool IsEmpty() const { return m_Items.empty(); }
    int Get(uint32_t index, T &out) const try {
        if (index >= m_Items.size())
            return BML_ERROR_NOT_FOUND;
        out = m_Items[index];
        return BML_OK;
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
    T OpIndex(uint32_t index) const {
        if (index >= m_Items.size()) {
            BML::ScriptStringInterop::RaiseActiveException(OutOfBoundsMessage);
            return {};
        }
        return m_Items[index];
    }

private:
    unsigned m_References = 1;
    std::vector<T> m_Items;
};

inline constexpr char kCatalogListOutOfBoundsMessage[] = "CatalogList index out of bounds.";
inline constexpr char kCheckpointListOutOfBoundsMessage[] = "CheckpointList index out of bounds.";
inline constexpr char kResetpointListOutOfBoundsMessage[] = "ResetpointList index out of bounds.";
using CatalogList = SnapshotList<CatalogEntry, kCatalogListOutOfBoundsMessage>;
using CheckpointList = SnapshotList<Checkpoint, kCheckpointListOutOfBoundsMessage>;
using ResetpointList = SnapshotList<Resetpoint, kResetpointListOutOfBoundsMessage>;

template <typename ListT, typename ElemT, typename CountFn, typename ReadFn>
int ReadGameplayList(const BML::ScriptGameplayView *view, ListT *&out,
                     CountFn readCount, ReadFn readEntry) try {
    out = nullptr;
    ModContext *context = nullptr;
    int status = BML::ValidateScriptGameplayView(view, context);
    if (status != BML_OK)
        return status;
    std::size_t count = 0;
    status = readCount(*context, count);
    if (status != BML_OK)
        return status;
    std::vector<ElemT> entries;
    entries.reserve(count);
    for (std::size_t index = 0; index < count; ++index) {
        ElemT item{};
        status = readEntry(*context, index, item);
        if (status != BML_OK)
            return status;
        entries.push_back(std::move(item));
    }
    out = new (std::nothrow) ListT(std::move(entries));
    return out ? BML_OK : BML_ERROR_OUT_OF_MEMORY;
} catch (const std::bad_alloc &) {
    out = nullptr;
    return BML_ERROR_OUT_OF_MEMORY;
} catch (...) {
    out = nullptr;
    return BML_ERROR_FAIL;
}

int Catalog(const BML::ScriptGameplayView *view, CatalogList *&out) {
    return ReadGameplayList<CatalogList, CatalogEntry>(
        view, out, &ReadBuiltinGameplayCatalogCount,
        [](ModContext &context, std::size_t index, CatalogEntry &entry) {
            BML_GameplayCatalogEntry row = {};
            const int status = ReadBuiltinGameplayCatalogEntry(context, index, row);
            if (status != BML_OK)
                return status;
            entry = {
                std::string(row.File),
                std::string(row.StartBall),
                std::string(row.Sky),
                row.Bonus,
                row.Music,
                row.FileLength >= static_cast<int>(BML_GAMEPLAY_NAME_CAPACITY),
                row.StartBallLength >= static_cast<int>(BML_GAMEPLAY_NAME_CAPACITY),
                row.SkyLength >= static_cast<int>(BML_GAMEPLAY_NAME_CAPACITY),
            };
            return BML_OK;
        });
}

int Checkpoints(const BML::ScriptGameplayView *view, CheckpointList *&out) {
    return ReadGameplayList<CheckpointList, Checkpoint>(
        view, out, &ReadBuiltinGameplayCheckpointCount,
        [](ModContext &context, std::size_t index, Checkpoint &entry) {
            BML_GameplayCheckpoint row = {};
            const int status = ReadBuiltinGameplayCheckpoint(context, index, row);
            if (status != BML_OK)
                return status;
            entry = {row.Matrix, row.Object};
            return BML_OK;
        });
}

int Resetpoints(const BML::ScriptGameplayView *view, ResetpointList *&out) {
    return ReadGameplayList<ResetpointList, Resetpoint>(
        view, out, &ReadBuiltinGameplayResetpointCount,
        [](ModContext &context, std::size_t index, Resetpoint &entry) {
            BML_GameplayResetpoint row = {};
            const int status = ReadBuiltinGameplayResetpoint(context, index, row);
            if (status != BML_OK)
                return status;
            entry = {row.Object};
            return BML_OK;
        });
}

template <typename ListT>
bool RegisterSnapshotList(asIScriptEngine *engine, const char *listName, const char *elementType,
                          const char **errorMessage) {
    const std::string getDecl = std::string("int Get(uint index, ") + elementType + " &out entry) const";
    const std::string opIndexDecl = std::string(elementType) + " opIndex(uint index) const";
    return Register(engine, engine->RegisterObjectType(listName, 0, asOBJ_REF), listName, errorMessage) &&
           Register(engine, engine->RegisterObjectBehaviour(listName, asBEHAVE_ADDREF, "void f()", asMETHOD(ListT, AddRef), asCALL_THISCALL), listName, errorMessage) &&
           Register(engine, engine->RegisterObjectBehaviour(listName, asBEHAVE_RELEASE, "void f()", asMETHOD(ListT, Release), asCALL_THISCALL), listName, errorMessage) &&
           Register(engine, engine->RegisterObjectMethod(listName, "uint get_Length() const", BML_AS_GENERIC_METHOD(&ListT::Length), asCALL_GENERIC), listName, errorMessage) &&
           Register(engine, engine->RegisterObjectMethod(listName, "bool get_IsEmpty() const", BML_AS_GENERIC_METHOD(&ListT::IsEmpty), asCALL_GENERIC), listName, errorMessage) &&
           Register(engine, engine->RegisterObjectMethod(listName, getDecl.c_str(), BML_AS_GENERIC_METHOD(&ListT::Get), asCALL_GENERIC), listName, errorMessage) &&
           Register(engine, engine->RegisterObjectMethod(listName, opIndexDecl.c_str(), BML_AS_GENERIC_METHOD(&ListT::OpIndex), asCALL_GENERIC), listName, errorMessage);
}

bool RegisterGameplay(asIScriptEngine *engine, const char **errorMessage) {
    if (!Register(engine, engine->SetDefaultNamespace("BML::Gameplay"), "namespace BML::Gameplay", errorMessage))
        return false;
    const ValueTypeRegistration values[] = {
        ValueType<LevelState>("LevelState", asFUNCTION(ConstructLevelState), asFUNCTION(CopyConstructLevelState), asFUNCTION(DestructLevelState), asFUNCTION(AssignLevelState)),
        ValueType<EnergyState>("EnergyState", asFUNCTION(ConstructEnergyState), asFUNCTION(CopyConstructEnergyState), asFUNCTION(DestructEnergyState), asFUNCTION(AssignEnergyState)),
        ValueType<CatalogEntry>("CatalogEntry", asFUNCTION(ConstructCatalogEntry), asFUNCTION(CopyConstructCatalogEntry), asFUNCTION(DestructCatalogEntry), asFUNCTION(AssignCatalogEntry)),
        ValueType<Checkpoint>("Checkpoint", asFUNCTION(ConstructCheckpoint), asFUNCTION(CopyConstructCheckpoint), asFUNCTION(DestructCheckpoint), asFUNCTION(AssignCheckpoint)),
        ValueType<Resetpoint>("Resetpoint", asFUNCTION(ConstructResetpoint), asFUNCTION(CopyConstructResetpoint), asFUNCTION(DestructResetpoint), asFUNCTION(AssignResetpoint)),
    };
    for (const ValueTypeRegistration &value : values) {
        if (!RegisterValue(engine, value, errorMessage))
            return false;
    }
    if (!RegisterSnapshotList<CatalogList>(engine, "CatalogList", "BML::Gameplay::CatalogEntry", errorMessage) ||
        !RegisterSnapshotList<CheckpointList>(engine, "CheckpointList", "BML::Gameplay::Checkpoint", errorMessage) ||
        !RegisterSnapshotList<ResetpointList>(engine, "ResetpointList", "BML::Gameplay::Resetpoint", errorMessage)) {
        return false;
    }
#define BML_AS_PROPERTY(Type, Declaration, Field) \
    if (!Register(engine, engine->RegisterObjectProperty(Type, Declaration, Field), Declaration, errorMessage)) return false
    BML_AS_PROPERTY("LevelState", "int Id", asOFFSET(LevelState, Id));
    BML_AS_PROPERTY("LevelState", "BML::Mat4 ResetMatrix", asOFFSET(LevelState, ResetMatrix));
    BML_AS_PROPERTY("LevelState", "int Points", asOFFSET(LevelState, Points));
    BML_AS_PROPERTY("EnergyState", "int Points", asOFFSET(EnergyState, Points));
    BML_AS_PROPERTY("EnergyState", "int Lives", asOFFSET(EnergyState, Lives));
    BML_AS_PROPERTY("EnergyState", "int StartPoints", asOFFSET(EnergyState, StartPoints));
    BML_AS_PROPERTY("EnergyState", "int StartLives", asOFFSET(EnergyState, StartLives));
    BML_AS_PROPERTY("EnergyState", "float TimeFactor", asOFFSET(EnergyState, TimeFactor));
    BML_AS_PROPERTY("EnergyState", "int LifeBonus", asOFFSET(EnergyState, LifeBonus));
    BML_AS_PROPERTY("CatalogEntry", "int Bonus", asOFFSET(CatalogEntry, Bonus));
    BML_AS_PROPERTY("CatalogEntry", "int Music", asOFFSET(CatalogEntry, Music));
    BML_AS_PROPERTY("CatalogEntry", "bool FileTruncated", asOFFSET(CatalogEntry, FileTruncated));
    BML_AS_PROPERTY("CatalogEntry", "bool StartBallTruncated", asOFFSET(CatalogEntry, StartBallTruncated));
    BML_AS_PROPERTY("CatalogEntry", "bool SkyTruncated", asOFFSET(CatalogEntry, SkyTruncated));
    BML_AS_PROPERTY("Checkpoint", "BML::Mat4 Matrix", asOFFSET(Checkpoint, Matrix));
#undef BML_AS_PROPERTY
    return Register(engine, engine->RegisterObjectMethod("LevelState", "CKObject@ BorrowActiveBall() const", BML_AS_GENERIC_OBJECT_FIRST_FUNCTION(&BorrowActiveBall), asCALL_GENERIC), "LevelState::BorrowActiveBall", errorMessage) &&
           Register(engine, engine->RegisterObjectMethod("CatalogEntry", "string get_File() const", BML_AS_STRING_FIELD_GETTER(CatalogEntry, File), asCALL_GENERIC), "CatalogEntry::File", errorMessage) &&
           Register(engine, engine->RegisterObjectMethod("CatalogEntry", "string get_StartBall() const", BML_AS_STRING_FIELD_GETTER(CatalogEntry, StartBall), asCALL_GENERIC), "CatalogEntry::StartBall", errorMessage) &&
           Register(engine, engine->RegisterObjectMethod("CatalogEntry", "string get_Sky() const", BML_AS_STRING_FIELD_GETTER(CatalogEntry, Sky), asCALL_GENERIC), "CatalogEntry::Sky", errorMessage) &&
           Register(engine, engine->RegisterObjectMethod("Checkpoint", "CKObject@ BorrowObject() const", BML_AS_GENERIC_OBJECT_FIRST_FUNCTION(&BorrowCheckpointObject), asCALL_GENERIC), "Checkpoint::BorrowObject", errorMessage) &&
           Register(engine, engine->RegisterObjectMethod("Resetpoint", "CKObject@ BorrowObject() const", BML_AS_GENERIC_OBJECT_FIRST_FUNCTION(&BorrowResetpointObject), asCALL_GENERIC), "Resetpoint::BorrowObject", errorMessage) &&
           Register(engine, engine->RegisterObjectMethod("View", "int ReadLevel(BML::Gameplay::LevelState &out state) const", BML_AS_GENERIC_OBJECT_FIRST_FUNCTION(&ReadLevel), asCALL_GENERIC), "BML::Gameplay::View::ReadLevel", errorMessage) &&
           Register(engine, engine->RegisterObjectMethod("View", "int ReadEnergy(BML::Gameplay::EnergyState &out state) const", BML_AS_GENERIC_OBJECT_FIRST_FUNCTION(&ReadEnergy), asCALL_GENERIC), "BML::Gameplay::View::ReadEnergy", errorMessage) &&
           Register(engine, engine->RegisterObjectMethod("View", "int ReadHighScore(int &out score) const", BML_AS_GENERIC_OBJECT_FIRST_FUNCTION(&ReadHighScore), asCALL_GENERIC), "BML::Gameplay::View::ReadHighScore", errorMessage) &&
           Register(engine, engine->RegisterObjectMethod("View", "int Catalog(BML::Gameplay::CatalogList@ &out entries) const", BML_AS_GENERIC_OBJECT_FIRST_FUNCTION(&Catalog), asCALL_GENERIC), "BML::Gameplay::View::Catalog", errorMessage) &&
           Register(engine, engine->RegisterObjectMethod("View", "int Checkpoints(BML::Gameplay::CheckpointList@ &out entries) const", BML_AS_GENERIC_OBJECT_FIRST_FUNCTION(&Checkpoints), asCALL_GENERIC), "BML::Gameplay::View::Checkpoints", errorMessage) &&
           Register(engine, engine->RegisterObjectMethod("View", "int Resetpoints(BML::Gameplay::ResetpointList@ &out entries) const", BML_AS_GENERIC_OBJECT_FIRST_FUNCTION(&Resetpoints), asCALL_GENERIC), "BML::Gameplay::View::Resetpoints", errorMessage) &&
           Register(engine, engine->SetDefaultNamespace(""), "namespace reset", errorMessage);
}

} // namespace

int RegisterScriptBuiltinFacade(asIScriptEngine *engine, const char **errorMessage) {
    if (!engine) {
        g_FacadeRegistrationError = "The built-in script facade received a null engine.";
        if (errorMessage)
            *errorMessage = g_FacadeRegistrationError.c_str();
        return asERROR;
    }
    if (!RegisterGameplay(engine, errorMessage)) {
        engine->SetDefaultNamespace("");
        return asERROR;
    }
    return asSUCCESS;
}
