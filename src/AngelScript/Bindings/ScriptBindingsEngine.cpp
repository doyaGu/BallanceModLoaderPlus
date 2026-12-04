#include "AngelScript/Bindings/ScriptBindingsEngine.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <new>
#include <string>
#include <utility>
#include <vector>

#include "AngelScript/Bindings/ScriptBindingContext.h"
#include "AngelScript/Bindings/ScriptBindingHelpers.h"
#include "AngelScript/Bindings/ScriptBindingsCore.h"
#include "AngelScript/ScriptFunctionSupport.h"
#include "AngelScript/ScriptHookBlockService.h"
#include "AngelScript/ScriptMod.h"
#include "AngelScript/ScriptModContextView.h"
#include "AngelScript/ScriptRuntimeScope.h"
#include "AngelScript/ScriptStringInterop.h"
#include "BML/Behavior/Blocks.hpp"
#include "BML/Engine.hpp"
#include "Behavior/Block.h"
#include "Engine/DataArray.h"
#include "Engine/Text.h"
#include "Loader/ModContext.h"
#include "UI/GameFontCatalog.h"

// CK headers define GetObject as a Win32 alias.
#undef GetObject

namespace BML {
namespace {

using Bindings::NativeContext;
using Bindings::PublishResult;
using Bindings::RegisterRefMethods;
using Bindings::RegisterValueMethods;
using Bindings::RegisterValueType;

struct ScriptPhysicalizeDefinition {
    bool Fixed = false;
    float Friction = 0.7f;
    float Elasticity = 0.4f;
    float Mass = 1.0f;
    std::string CollisionGroup;
    bool StartFrozen = false;
    bool EnableCollision = true;
    bool CalcMassCenter = false;
    float LinearDamp = 0.1f;
    float RotDamp = 0.1f;
    std::string CollisionSurface;
    VxVector MassCenter = VxVector(0.0f, 0.0f, 0.0f);
};

struct ScriptObjectLoadOptions {
    std::string File;
    bool Rename = true;
    std::string MasterName;
    int FilterClass = CKCID_3DOBJECT;
    bool AddToScene = true;
    bool ReuseMeshes = true;
    bool ReuseMaterials = true;
    bool Dynamic = true;
};

struct ScriptText2DDefinition {
    int Font = static_cast<int>(BML::GameFont::None);
    std::string Text;
    int Align = 0;
    ScriptVxRect Margin = {2.0f, 2.0f, 2.0f, 2.0f};
    Vx2DVector Offset = Vx2DVector(0.0f, 0.0f);
    Vx2DVector ParagraphIndent = Vx2DVector(0.0f, 0.0f);
    float CaretSize = 0.1f;
    int Flags = 1;
};

class ScriptObjectLoadResult final {
public:
    ScriptObjectLoadResult(const std::shared_ptr<ScriptRuntimeScope> &scope,
                           bool success,
                           BML_ObjectRef mainObject,
                           std::vector<BML_ObjectRef> objects)
        : m_Ticket(scope),
          m_Success(success),
          m_MainObject(mainObject),
          m_Objects(std::move(objects)) {}

    void AddRef() { ++m_RefCount; }
    void Release() {
        if (--m_RefCount == 0)
            delete this;
    }

    bool IsSuccess() const { return m_Success; }
    int GetCount() const { return static_cast<int>(m_Objects.size()); }

    BML_ObjectRef GetMainObjectRef() const { return m_MainObject; }
    BML_ObjectRef GetObjectRef(int index) const {
        if (index < 0 || index >= GetCount())
            return {};
        return m_Objects[static_cast<std::size_t>(index)];
    }

    CKObject *BorrowMainObject() const { return Resolve(m_MainObject); }
    CKObject *BorrowObject(int index) const {
        if (index < 0 || index >= GetCount())
            return nullptr;
        return Resolve(m_Objects[static_cast<std::size_t>(index)]);
    }

private:
    CKObject *Resolve(const BML_ObjectRef &ref) const {
        if (ref.Domain == 0)
            return nullptr;
        ScriptRuntimeAccess access(m_Ticket);
        if (access.Code() != BML_OK || !access.Context().IsMainThread())
            return nullptr;
        return access.Context().ObjectRefs().Resolve(ref);
    }

    int m_RefCount = 1;
    ScriptControlTicket m_Ticket;
    bool m_Success = false;
    BML_ObjectRef m_MainObject{};
    std::vector<BML_ObjectRef> m_Objects;
};

ScriptObjectLoadResult *CreateObjectLoadResult(const std::shared_ptr<ScriptRuntimeScope> &scope,
                                               bool success,
                                               BML_ObjectRef mainObject,
                                               std::vector<BML_ObjectRef> objects) {
    auto *result =
        new (std::nothrow) ScriptObjectLoadResult(scope, success, mainObject, std::move(objects));
    if (!result)
        ScriptStringInterop::RaiseActiveException("Out of memory creating BML::ObjectLoadResult.");
    return result;
}

BML::GameFont ToGameFont(int value) {
    if (value < static_cast<int>(BML::GameFont::None) ||
        value > static_cast<int>(BML::GameFont::CreditsBig)) {
        return BML::GameFont::None;
    }
    return static_cast<BML::GameFont>(value);
}

template <typename T>
bool HasScalarDataArrayCell(CKDataArray *array, int row, int column,
                            CK_ARRAYTYPE scalarType, CKGUID parameterType) {
    if (!array || row < 0 || column < 0 || row >= array->GetRowCount() ||
        column >= array->GetColumnCount())
        return false;
    const CK_ARRAYTYPE type = array->GetColumnType(column);
    if (type == scalarType)
        return true;
    if (type != CKARRAYTYPE_PARAMETER || array->GetColumnParameterGuid(column) != parameterType)
        return false;
    const auto *cell = array->GetElement(row, column);
    auto *parameter = cell ? reinterpret_cast<CKParameter *>(*cell) : nullptr;
    return parameter && parameter->GetGUID() == parameterType &&
           parameter->GetDataSize() == static_cast<int>(sizeof(T));
}

BML::Behavior::Blocks::Physicalize::Options MakePhysicalizeOptions(
    CK3dEntity *target, const ScriptPhysicalizeDefinition &definition) {
    BML::Behavior::Blocks::Physicalize::Options recipe;
    recipe.Target = target;
    recipe.Fixed = definition.Fixed;
    recipe.Friction = definition.Friction;
    recipe.Elasticity = definition.Elasticity;
    recipe.Mass = definition.Mass;
    recipe.CollisionGroup = definition.CollisionGroup;
    recipe.StartFrozen = definition.StartFrozen;
    recipe.EnableCollision = definition.EnableCollision;
    recipe.CalculateMassCenter = definition.CalcMassCenter;
    recipe.LinearDamping = definition.LinearDamp;
    recipe.RotationalDamping = definition.RotDamp;
    recipe.CollisionSurface = definition.CollisionSurface;
    recipe.MassCenter = definition.MassCenter;
    return recipe;
}

template <typename Options>
Options MakeForceOptions(CK3dEntity *target,
                         const VxVector &position,
                         CK3dEntity *positionReference,
                         const VxVector &direction,
                         CK3dEntity *directionReference,
                         float magnitude) {
    Options recipe;
    recipe.Target = target;
    recipe.Position = position;
    recipe.PositionReference = positionReference;
    recipe.Direction = direction;
    recipe.DirectionReference = directionReference;
    recipe.Magnitude = magnitude;
    return recipe;
}

bool RunBehaviorBlock(ModContext &context,
                      CKBeObject *owner,
                      const BML::Behavior::Internal::BlockSpec &spec,
                      int input = 0) {
    const BML::Behavior::Internal::RunResult result = context.EngineCalls().Run(owner, spec, input);
    return result && result.State != BML::Behavior::Internal::RunState::Failed;
}

void HookBlockRefSetEnabled(ScriptHookBlockRef *self, bool enabled) {
    if (self)
        self->SetEnabled(enabled);
}

void HookBlockRefSetAutoActivateOutputs(ScriptHookBlockRef *self, bool enabled) {
    if (self)
        self->SetAutoActivateOutputs(enabled);
}

int FreeBorrowContext(const ScriptModContextView &view, CKContext *&out) try {
    out = nullptr;
    ScriptRuntimeAccess a(view);
    if (a.Code() != BML_OK)
        return a.Code();
    out = a.Context().GetCKContext();
    return out ? BML_OK : BML_ERROR_UNAVAILABLE;
} catch (const std::bad_alloc &) {
    return BML_ERROR_OUT_OF_MEMORY;
} catch (...) {
    return BML_ERROR_FAIL;
}

int FreeBorrowRenderContext(const ScriptModContextView &view, CKRenderContext *&out) try {
    out = nullptr;
    ScriptRuntimeAccess a(view);
    if (a.Code() != BML_OK)
        return a.Code();
    out = a.Context().GetRenderContext();
    return out ? BML_OK : BML_ERROR_UNAVAILABLE;
} catch (const std::bad_alloc &) {
    return BML_ERROR_OUT_OF_MEMORY;
} catch (...) {
    return BML_ERROR_FAIL;
}

int FreeReferenceObject(const ScriptModContextView &view, CKObject *object, BML_ObjectRef &out) try {
    ScriptRuntimeAccess a(view);
    return a.Code() == BML_OK ? PublishResult(Engine::ReferenceObject(NativeContext(a), object), out)
                              : a.Code();
} catch (const std::bad_alloc &) {
    return BML_ERROR_OUT_OF_MEMORY;
} catch (...) {
    return BML_ERROR_FAIL;
}

int FreeBorrowObject(const ScriptModContextView &view, const BML_ObjectRef &object, int type,
                     CKObject *&out) try {
    out = nullptr;
    ScriptRuntimeAccess a(view);
    if (a.Code() != BML_OK)
        return a.Code();
    const auto *api = Engine::Detail::Api();
    void *value = nullptr;
    const int code =
        api ? api->BorrowObject(a.Handle(), object, type, &value) : BML_ERROR_UNAVAILABLE;
    if (code == BML_OK)
        out = static_cast<CKObject *>(value);
    return code;
} catch (const std::bad_alloc &) {
    return BML_ERROR_OUT_OF_MEMORY;
} catch (...) {
    return BML_ERROR_FAIL;
}

template <class T, class Getter>
int FreeBorrowManagerImpl(const ScriptModContextView &view, T *&out, Getter &&getter) try {
    out = nullptr;
    ScriptRuntimeAccess a(view);
    if (a.Code() != BML_OK)
        return a.Code();
    auto *context = a.Context().GetCKContext();
    out = context ? getter(*context) : nullptr;
    return out ? BML_OK : BML_ERROR_UNAVAILABLE;
} catch (const std::bad_alloc &) {
    return BML_ERROR_OUT_OF_MEMORY;
} catch (...) {
    return BML_ERROR_FAIL;
}

int FreeBorrowAttributeManager(const ScriptModContextView &view, CKAttributeManager *&out) {
    return FreeBorrowManagerImpl(view, out, [](CKContext &c) { return c.GetAttributeManager(); });
}
int FreeBorrowBehaviorManager(const ScriptModContextView &view, CKBehaviorManager *&out) {
    return FreeBorrowManagerImpl(view, out, [](CKContext &c) { return c.GetBehaviorManager(); });
}
int FreeBorrowCollisionManager(const ScriptModContextView &view, CKCollisionManager *&out) {
    return FreeBorrowManagerImpl(view, out, [](CKContext &c) {
        return static_cast<CKCollisionManager *>(c.GetManagerByGuid(COLLISION_MANAGER_GUID));
    });
}
int FreeBorrowMessageManager(const ScriptModContextView &view, CKMessageManager *&out) {
    return FreeBorrowManagerImpl(view, out, [](CKContext &c) { return c.GetMessageManager(); });
}
int FreeBorrowPathManager(const ScriptModContextView &view, CKPathManager *&out) {
    return FreeBorrowManagerImpl(view, out, [](CKContext &c) { return c.GetPathManager(); });
}
int FreeBorrowParameterManager(const ScriptModContextView &view, CKParameterManager *&out) {
    return FreeBorrowManagerImpl(view, out, [](CKContext &c) { return c.GetParameterManager(); });
}
int FreeBorrowRenderManager(const ScriptModContextView &view, CKRenderManager *&out) {
    return FreeBorrowManagerImpl(view, out, [](CKContext &c) { return c.GetRenderManager(); });
}
int FreeBorrowSoundManager(const ScriptModContextView &view, CKSoundManager *&out) {
    return FreeBorrowManagerImpl(view, out, [](CKContext &c) {
        return static_cast<CKSoundManager *>(c.GetManagerByGuid(SOUND_MANAGER_GUID));
    });
}
int FreeBorrowTimeManager(const ScriptModContextView &view, CKTimeManager *&out) {
    return FreeBorrowManagerImpl(view, out, [](CKContext &c) { return c.GetTimeManager(); });
}

} // namespace

class ScriptEngineView final : public ScriptView {
public:
    using ScriptView::ScriptView;

    bool IsObjectValid(CKObject *object) const {
        ScriptRuntimeAccess access(Ticket);
        if (access.Code() != BML_OK || !object)
            return false;
        CKContext *ck = access.Context().GetCKContext();
        if (!ck)
            return false;
        const XObjectPointerArray &objects = ck->GetObjectListByType(CKCID_OBJECT, TRUE);
        for (XObjectPointerArray::ConstIterator it = objects.Begin(); it != objects.End(); ++it) {
            if (*it == object)
                return !object->IsToBeDeleted();
        }
        return false;
    }

    bool IsObjectRefValid(const BML_ObjectRef &reference) const {
        ScriptRuntimeAccess access(Ticket);
        if (access.Code() != BML_OK || reference.Domain == 0)
            return false;
        return access.Context().ObjectRefs().Resolve(reference) != nullptr;
    }

    int GetId(CKObject *object) const {
        ScriptRuntimeAccess access(Ticket);
        return access.Code() == BML_OK && object ? static_cast<int>(object->GetID()) : 0;
    }

    std::string GetName(CKObject *object) const {
        ScriptRuntimeAccess access(Ticket);
        if (access.Code() != BML_OK || !object)
            return {};
        CKSTRING name = object->GetName();
        if (!name)
            return {};
        std::string storage;
        return std::string(BML::CKText::Utf8Text(name, storage));
    }

    int GetClassId(CKObject *object) const {
        ScriptRuntimeAccess access(Ticket);
        return access.Code() == BML_OK && object ? static_cast<int>(object->GetClassID()) : 0;
    }

    bool IsVisible(CKObject *object) const {
        ScriptRuntimeAccess access(Ticket);
        return access.Code() == BML_OK && object && object->IsVisible();
    }

    bool IsDynamic(CKObject *object) const {
        ScriptRuntimeAccess access(Ticket);
        return access.Code() == BML_OK && object && object->IsDynamic();
    }

    int GetPriority(CKBeObject *object) const {
        ScriptRuntimeAccess access(Ticket);
        return access.Code() == BML_OK && object ? object->GetPriority() : 0;
    }

    int GetScriptCount(CKBeObject *object) const {
        ScriptRuntimeAccess access(Ticket);
        return access.Code() == BML_OK && object ? object->GetScriptCount() : 0;
    }

    int GetAttributeCount(CKBeObject *object) const {
        ScriptRuntimeAccess access(Ticket);
        return access.Code() == BML_OK && object ? object->GetAttributeCount() : 0;
    }

    void SetIC(CKBeObject *object, bool hierarchy) const {
        ScriptRuntimeAccess access(Ticket);
        if (access.CheckMutatingAdmission() == BML_OK && object)
            access.Context().SetIC(object, hierarchy);
    }

    void RestoreIC(CKBeObject *object, bool hierarchy) const {
        ScriptRuntimeAccess access(Ticket);
        if (access.CheckMutatingAdmission() == BML_OK && object)
            access.Context().RestoreIC(object, hierarchy);
    }

    void Show(CKBeObject *object, CK_OBJECT_SHOWOPTION show, bool hierarchy) const {
        ScriptRuntimeAccess access(Ticket);
        if (access.CheckMutatingAdmission() == BML_OK && object)
            access.Context().Show(object, show, hierarchy);
    }

    VxVector GetPosition(CK3dEntity *entity) const {
        VxVector position(0.0f, 0.0f, 0.0f);
        ScriptRuntimeAccess access(Ticket);
        if (access.Code() == BML_OK && entity)
            entity->GetPosition(&position);
        return position;
    }

    void SetPosition(CK3dEntity *entity, const VxVector &position) const {
        ScriptRuntimeAccess access(Ticket);
        if (access.CheckMutatingAdmission() == BML_OK && entity)
            entity->SetPosition(&position);
    }

    VxVector GetScale(CK3dEntity *entity, bool local) const {
        VxVector scale(0.0f, 0.0f, 0.0f);
        ScriptRuntimeAccess access(Ticket);
        if (access.Code() == BML_OK && entity)
            entity->GetScale(&scale, local ? TRUE : FALSE);
        return scale;
    }

    void SetScale(CK3dEntity *entity, const VxVector &scale, bool local) const {
        ScriptRuntimeAccess access(Ticket);
        if (access.CheckMutatingAdmission() == BML_OK && entity)
            entity->SetScale(&scale, FALSE, local ? TRUE : FALSE);
    }

    int GetChildCount(CK3dEntity *entity) const {
        ScriptRuntimeAccess access(Ticket);
        return access.Code() == BML_OK && entity ? entity->GetChildrenCount() : 0;
    }

    CK3dEntity *BorrowChild(CK3dEntity *entity, int index) const {
        ScriptRuntimeAccess access(Ticket);
        if (access.Code() != BML_OK || !entity || index < 0 || index >= entity->GetChildrenCount())
            return nullptr;
        return entity->GetChild(index);
    }

    CK3dEntity *BorrowParent(CK3dEntity *entity) const {
        ScriptRuntimeAccess access(Ticket);
        return access.Code() == BML_OK && entity ? entity->GetParent() : nullptr;
    }

    int GetRowCount(CKDataArray *array) const {
        ScriptRuntimeAccess access(Ticket);
        return access.Code() == BML_OK && array ? array->GetRowCount() : 0;
    }

    int GetColumnCount(CKDataArray *array) const {
        ScriptRuntimeAccess access(Ticket);
        return access.Code() == BML_OK && array ? array->GetColumnCount() : 0;
    }

    std::string GetColumnName(CKDataArray *array, int column) const {
        ScriptRuntimeAccess access(Ticket);
        return access.Code() == BML_OK ? BML::CKData::ColumnName(array, column) : std::string();
    }

    int FindColumn(CKDataArray *array, const std::string &name) const {
        ScriptRuntimeAccess access(Ticket);
        return access.Code() == BML_OK ? BML::CKData::FindColumn(array, name) : -1;
    }

    std::string GetString(CKDataArray *array, int row, int column,
                          const std::string &defaultValue) const {
        ScriptRuntimeAccess access(Ticket);
        if (access.Code() != BML_OK)
            return defaultValue;
        std::string value;
        return BML::CKData::ReadString(array, row, column, value) ? value : defaultValue;
    }

    bool GetBool(CKDataArray *array, int row, int column, bool defaultValue) const {
        ScriptRuntimeAccess access(Ticket);
        if (access.Code() != BML_OK || !HasScalarDataArrayCell<CKBOOL>(array, row, column, CKARRAYTYPE_INT, CKPGUID_BOOL))
            return defaultValue;
        CKBOOL value = defaultValue ? 1 : 0;
        return array->GetElementValue(row, column, &value) ? value != 0 : defaultValue;
    }

    int GetInt(CKDataArray *array, int row, int column, int defaultValue) const {
        ScriptRuntimeAccess access(Ticket);
        if (access.Code() != BML_OK || !HasScalarDataArrayCell<int>(array, row, column, CKARRAYTYPE_INT, CKPGUID_INT))
            return defaultValue;
        int value = defaultValue;
        return array->GetElementValue(row, column, &value) ? value : defaultValue;
    }

    float GetFloat(CKDataArray *array, int row, int column, float defaultValue) const {
        ScriptRuntimeAccess access(Ticket);
        if (access.Code() != BML_OK || !HasScalarDataArrayCell<float>(array, row, column, CKARRAYTYPE_FLOAT, CKPGUID_FLOAT))
            return defaultValue;
        float value = defaultValue;
        return array->GetElementValue(row, column, &value) ? value : defaultValue;
    }

    bool SetString(CKDataArray *array, int row, int column, const std::string &value) const {
        ScriptRuntimeAccess access(Ticket);
        return access.CheckMutatingAdmission() == BML_OK && BML::CKData::WriteString(array, row, column, value);
    }

    bool SetBool(CKDataArray *array, int row, int column, bool value) const {
        ScriptRuntimeAccess access(Ticket);
        if (access.CheckMutatingAdmission() != BML_OK || !HasScalarDataArrayCell<CKBOOL>(array, row, column, CKARRAYTYPE_INT, CKPGUID_BOOL))
            return false;
        CKBOOL stored = value ? 1 : 0;
        return array->SetElementValue(row, column, &stored, sizeof(stored)) != 0;
    }

    bool SetInt(CKDataArray *array, int row, int column, int value) const {
        ScriptRuntimeAccess access(Ticket);
        return access.CheckMutatingAdmission() == BML_OK && HasScalarDataArrayCell<int>(array, row, column, CKARRAYTYPE_INT, CKPGUID_INT) &&
               array->SetElementValue(row, column, &value, sizeof(value)) != 0;
    }

    bool SetFloat(CKDataArray *array, int row, int column, float value) const {
        ScriptRuntimeAccess access(Ticket);
        return access.CheckMutatingAdmission() == BML_OK && HasScalarDataArrayCell<float>(array, row, column, CKARRAYTYPE_FLOAT, CKPGUID_FLOAT) &&
               array->SetElementValue(row, column, &value, sizeof(value)) != 0;
    }

    ScriptObjectLoadResult *LoadObject(const ScriptObjectLoadOptions &options) const {
        ScriptRuntimeAccess access(Ticket);
        if (access.CheckMutatingAdmission() != BML_OK || !access.Context().AreModsLoaded())
            return CreateObjectLoadResult(Ticket.Scope.lock(), false, {}, {});

        const auto encodedFile = BML::CKText::EncodeEnginePath(options.File);
        if (!encodedFile.Ok)
            return CreateObjectLoadResult(Ticket.Scope.lock(), false, {}, {});
        std::string encodedMaster;
        if (!options.MasterName.empty() &&
            !BML::CKText::EncodeNativeText(options.MasterName, encodedMaster)) {
            return CreateObjectLoadResult(Ticket.Scope.lock(), false, {}, {});
        }

        BML::Behavior::Blocks::ObjectLoad::Options definition;
        definition.File = encodedFile.EncodedPath;
        definition.MasterName = encodedMaster;
        definition.FilterClass = static_cast<CK_CLASSID>(options.FilterClass);
        definition.AddToScene = options.AddToScene ? TRUE : FALSE;
        definition.ReuseMeshes = options.ReuseMeshes ? TRUE : FALSE;
        definition.ReuseMaterials = options.ReuseMaterials ? TRUE : FALSE;
        definition.Dynamic = options.Dynamic ? TRUE : FALSE;
        const auto [loaded, master] =
            access.Context().EngineCalls().LoadObjects(definition, options.Rename);

        CKContext *ck = access.Context().GetCKContext();
        BML_ObjectRef mainRef =
            master ? access.Context().ObjectRefs().Issue(master) : BML_ObjectRef{};
        std::vector<BML_ObjectRef> refs;
        if (loaded) {
            refs.reserve(static_cast<std::size_t>(loaded->Size()));
            for (XObjectArray::Iterator it = loaded->Begin(); it != loaded->End(); ++it) {
                CKObject *obj = ck ? ck->GetObject(*it) : nullptr;
                refs.push_back(obj ? access.Context().ObjectRefs().Issue(obj) : BML_ObjectRef{});
            }
        }
        return CreateObjectLoadResult(access.Scope(), loaded != nullptr || master != nullptr,
                                      mainRef, std::move(refs));
    }

    int BorrowContext(CKContext *&out) const try {
        out = nullptr;
        ScriptRuntimeAccess a(Ticket);
        if (a.Code() != BML_OK)
            return a.Code();
        out = a.Context().GetCKContext();
        return out ? BML_OK : BML_ERROR_UNAVAILABLE;
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }

    int BorrowRenderContext(CKRenderContext *&out) const try {
        out = nullptr;
        ScriptRuntimeAccess a(Ticket);
        if (a.Code() != BML_OK)
            return a.Code();
        out = a.Context().GetRenderContext();
        return out ? BML_OK : BML_ERROR_UNAVAILABLE;
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }

    int ReferenceObject(CKObject *object, BML_ObjectRef &out) const try {
        ScriptRuntimeAccess a(Ticket);
        return a.Code() == BML_OK
                   ? PublishResult(Engine::ReferenceObject(NativeContext(a), object), out)
                   : a.Code();
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }

    int BorrowObject(const BML_ObjectRef &object, int type, CKObject *&out) const try {
        out = nullptr;
        ScriptRuntimeAccess a(Ticket);
        if (a.Code() != BML_OK)
            return a.Code();
        const auto *api = Engine::Detail::Api();
        void *value = nullptr;
        const int code =
            api ? api->BorrowObject(a.Handle(), object, type, &value) : BML_ERROR_UNAVAILABLE;
        if (code == BML_OK)
            out = static_cast<CKObject *>(value);
        return code;
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }

    int BorrowAttributeManager(CKAttributeManager *&out) const {
        return BorrowManager(out, [](CKContext &c) { return c.GetAttributeManager(); });
    }
    int BorrowBehaviorManager(CKBehaviorManager *&out) const {
        return BorrowManager(out, [](CKContext &c) { return c.GetBehaviorManager(); });
    }
    int BorrowCollisionManager(CKCollisionManager *&out) const {
        return BorrowManager(out, [](CKContext &c) {
            return static_cast<CKCollisionManager *>(c.GetManagerByGuid(COLLISION_MANAGER_GUID));
        });
    }
    int BorrowMessageManager(CKMessageManager *&out) const {
        return BorrowManager(out, [](CKContext &c) { return c.GetMessageManager(); });
    }
    int BorrowPathManager(CKPathManager *&out) const {
        return BorrowManager(out, [](CKContext &c) { return c.GetPathManager(); });
    }
    int BorrowParameterManager(CKParameterManager *&out) const {
        return BorrowManager(out, [](CKContext &c) { return c.GetParameterManager(); });
    }
    int BorrowRenderManager(CKRenderManager *&out) const {
        return BorrowManager(out, [](CKContext &c) { return c.GetRenderManager(); });
    }
    int BorrowSoundManager(CKSoundManager *&out) const {
        return BorrowManager(out, [](CKContext &c) {
            return static_cast<CKSoundManager *>(c.GetManagerByGuid(SOUND_MANAGER_GUID));
        });
    }
    int BorrowTimeManager(CKTimeManager *&out) const {
        return BorrowManager(out, [](CKContext &c) { return c.GetTimeManager(); });
    }

private:
    template <class T, class Getter>
    int BorrowManager(T *&out, Getter &&getter) const try {
        out = nullptr;
        ScriptRuntimeAccess a(Ticket);
        if (a.Code() != BML_OK)
            return a.Code();
        auto *ck = a.Context().GetCKContext();
        out = ck ? getter(*ck) : nullptr;
        return out ? BML_OK : BML_ERROR_UNAVAILABLE;
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
};

class ScriptPhysicsView final : public ScriptView {
public:
    using ScriptView::ScriptView;

    bool PhysicalizeConvex(CK3dEntity *target, const ScriptPhysicalizeDefinition &definition,
                           CKMesh *mesh) const {
        ScriptRuntimeAccess access(Ticket);
        if (access.CheckMutatingAdmission() != BML_OK || !target ||
            !access.Context().AreModsLoaded())
            return false;
        auto options = MakePhysicalizeOptions(target, definition);
        options.Geometry = BML::Behavior::Blocks::Physicalize::Shape::Convex;
        options.Mesh = mesh;
        return RunBehaviorBlock(access.Context(), target,
                                BML::Behavior::Internal::BlockSpec::From(options));
    }

    bool PhysicalizeBall(CK3dEntity *target, const ScriptPhysicalizeDefinition &definition,
                         const VxVector &center, float radius) const {
        ScriptRuntimeAccess access(Ticket);
        if (access.CheckMutatingAdmission() != BML_OK || !target ||
            !access.Context().AreModsLoaded())
            return false;
        auto options = MakePhysicalizeOptions(target, definition);
        options.Geometry = BML::Behavior::Blocks::Physicalize::Shape::Ball;
        options.Center = center;
        options.Radius = radius;
        return RunBehaviorBlock(access.Context(), target,
                                BML::Behavior::Internal::BlockSpec::From(options));
    }

    bool PhysicalizeConcave(CK3dEntity *target, const ScriptPhysicalizeDefinition &definition,
                            CKMesh *mesh) const {
        ScriptRuntimeAccess access(Ticket);
        if (access.CheckMutatingAdmission() != BML_OK || !target ||
            !access.Context().AreModsLoaded())
            return false;
        auto options = MakePhysicalizeOptions(target, definition);
        options.Geometry = BML::Behavior::Blocks::Physicalize::Shape::Concave;
        options.Mesh = mesh;
        return RunBehaviorBlock(access.Context(), target,
                                BML::Behavior::Internal::BlockSpec::From(options));
    }

    bool Unphysicalize(CK3dEntity *target) const {
        ScriptRuntimeAccess access(Ticket);
        if (access.CheckMutatingAdmission() != BML_OK || !target ||
            !access.Context().AreModsLoaded())
            return false;
        auto options = MakePhysicalizeOptions(target, ScriptPhysicalizeDefinition());
        return RunBehaviorBlock(access.Context(), target,
                                BML::Behavior::Internal::BlockSpec::From(options), 1);
    }

    bool SetForce(CK3dEntity *target, const VxVector &position, CK3dEntity *positionReference,
                  const VxVector &direction, CK3dEntity *directionReference, float force) const {
        ScriptRuntimeAccess access(Ticket);
        if (access.CheckMutatingAdmission() != BML_OK || !target ||
            !access.Context().AreModsLoaded())
            return false;
        return static_cast<bool>(access.Context().PhysicsForce().Set(
            MakeForceOptions<BML::Behavior::Blocks::PhysicsForce::Options>(
                target, position, positionReference, direction, directionReference, force)));
    }

    bool ClearForce(CK3dEntity *target) const {
        ScriptRuntimeAccess access(Ticket);
        if (access.CheckMutatingAdmission() != BML_OK || !target ||
            !access.Context().AreModsLoaded())
            return false;
        return static_cast<bool>(access.Context().PhysicsForce().Clear(target));
    }

    bool Impulse(CK3dEntity *target, const VxVector &position, CK3dEntity *positionReference,
                 const VxVector &direction, CK3dEntity *directionReference, float impulse) const {
        ScriptRuntimeAccess access(Ticket);
        if (access.CheckMutatingAdmission() != BML_OK || !target ||
            !access.Context().AreModsLoaded())
            return false;
        return RunBehaviorBlock(
            access.Context(), target,
            BML::Behavior::Internal::BlockSpec::From(
                MakeForceOptions<BML::Behavior::Blocks::PhysicsImpulse::Options>(
                    target, position, positionReference, direction, directionReference, impulse)));
    }

    bool WakeUp(CK3dEntity *target) const {
        ScriptRuntimeAccess access(Ticket);
        if (access.CheckMutatingAdmission() != BML_OK || !target ||
            !access.Context().AreModsLoaded())
            return false;
        return RunBehaviorBlock(
            access.Context(), target,
            BML::Behavior::Internal::BlockSpec::From(
                BML::Behavior::Blocks::PhysicsWakeUp::Options{target}));
    }
};

class ScriptTextView final : public ScriptView {
public:
    using ScriptView::ScriptView;

    CKBehavior *Create2DText(CKBehavior *ownerScript, CK2dEntity *target,
                             const ScriptText2DDefinition &definition,
                             CKMaterial *backgroundMaterial, CKMaterial *caretMaterial) const {
        ScriptRuntimeAccess access(Ticket);
        if (access.CheckMutatingAdmission() != BML_OK || !ownerScript || !target ||
            !access.Context().AreModsLoaded()) {
            return nullptr;
        }
        std::string encodedText;
        if (!BML::CKText::EncodeNativeText(definition.Text, encodedText))
            return nullptr;
        BML::Behavior::Blocks::Text2D::Options recipe;
        recipe.Target = target;
        recipe.FontIndex = access.Context().GetGameFonts().Resolve(ToGameFont(definition.Font));
        recipe.Text = encodedText;
        recipe.Alignment = definition.Align;
        recipe.Margin = definition.Margin.ToNative();
        recipe.Offset = definition.Offset;
        recipe.ParagraphIndentation = definition.ParagraphIndent;
        recipe.BackgroundMaterial = backgroundMaterial;
        recipe.CaretSize = definition.CaretSize;
        recipe.CaretMaterial = caretMaterial;
        recipe.Flags = definition.Flags;
        return access.Context().EngineCalls().CreateUnmanaged(
            ownerScript, BML::Behavior::Internal::BlockSpec::From(recipe));
    }

    CKBehavior *Create2DTextDefaultMaterials(CKBehavior *ownerScript, CK2dEntity *target,
                                             const ScriptText2DDefinition &definition) const {
        return Create2DText(ownerScript, target, definition, nullptr, nullptr);
    }
};

ScriptEngineView *AttachScriptEngineView(ScriptRuntimeScope &scope,
                                         const std::shared_ptr<ScriptRuntimeScope> &self) {
    return Bindings::AttachOwnedView(scope, self, &ScriptRuntimeScope::Engine);
}

ScriptPhysicsView *AttachScriptPhysicsView(ScriptRuntimeScope &scope,
                                           const std::shared_ptr<ScriptRuntimeScope> &self) {
    return Bindings::AttachOwnedView(scope, self, &ScriptRuntimeScope::Physics);
}

ScriptTextView *AttachScriptTextView(ScriptRuntimeScope &scope,
                                     const std::shared_ptr<ScriptRuntimeScope> &self) {
    return Bindings::AttachOwnedView(scope, self, &ScriptRuntimeScope::Text);
}

int RegisterScriptEngineTypes(ScriptRegistrationContext &reg) try {
    asIScriptEngine *engine = reg.Engine();
    {
        ScopedScriptNamespace ns(engine, "BML");
        BML_AS_REQUIRE(reg, ns.Status(), "namespace BML");
        if (RegisterValueType<ScriptPhysicalizeDefinition>(reg, "PhysicalizeDefinition") < 0 ||
            RegisterValueType<ScriptObjectLoadOptions>(reg, "ObjectLoadOptions") < 0 ||
            RegisterValueType<ScriptText2DDefinition>(reg, "Text2DDefinition") < 0 ||
            RegisterValueType<ScriptHookBlockEventView>(reg, "HookBlockEvent") < 0)
            return asERROR;
        BML_AS_REQUIRE(reg, engine->RegisterObjectType("ObjectLoadResult", 0, asOBJ_REF),
                       "class ObjectLoadResult");
        BML_AS_REQUIRE(reg, engine->RegisterObjectType("HookBlockRef", 0, asOBJ_REF),
                       "class HookBlockRef");
    }
    {
        ScopedScriptNamespace ns(engine, "BML::Engine");
        BML_AS_REQUIRE(reg, ns.Status(), "namespace BML::Engine");
        BML_AS_REQUIRE(reg, engine->RegisterObjectType("View", 0, asOBJ_REF),
                       "class BML::Engine::View");
    }
    {
        ScopedScriptNamespace ns(engine, "BML::Physics");
        BML_AS_REQUIRE(reg, ns.Status(), "namespace BML::Physics");
        BML_AS_REQUIRE(reg, engine->RegisterObjectType("View", 0, asOBJ_REF),
                       "class BML::Physics::View");
    }
    {
        ScopedScriptNamespace ns(engine, "BML::Text");
        BML_AS_REQUIRE(reg, ns.Status(), "namespace BML::Text");
        BML_AS_REQUIRE(reg, engine->RegisterObjectType("View", 0, asOBJ_REF),
                       "class BML::Text::View");
    }
    return asSUCCESS;
} catch (const std::bad_alloc &) {
    return reg.Fail("Out of memory registering BML AngelScript engine types.", asOUT_OF_MEMORY);
} catch (...) {
    return reg.Fail("Unexpected error registering BML AngelScript engine types.", asERROR);
}

int RegisterScriptEngineFuncdefs(ScriptRegistrationContext &reg) try {
    asIScriptEngine *engine = reg.Engine();
    ScopedScriptNamespace ns(engine, "BML");
    BML_AS_REQUIRE(reg, ns.Status(), "namespace BML");
    BML_AS_REQUIRE(
        reg,
        engine->RegisterFuncdef(
            "int HookBlockCallback(const BML::Context &in, const BML::HookBlockEvent &in)"),
        "funcdef HookBlockCallback");
    return asSUCCESS;
} catch (const std::bad_alloc &) {
    return reg.Fail("Out of memory registering BML AngelScript engine funcdefs.", asOUT_OF_MEMORY);
} catch (...) {
    return reg.Fail("Unexpected error registering BML AngelScript engine funcdefs.", asERROR);
}

int RegisterScriptEngineMembers(ScriptRegistrationContext &reg) try {
    asIScriptEngine *engine = reg.Engine();
    {
        ScopedScriptNamespace ns(engine, "BML");
        BML_AS_REQUIRE(reg, ns.Status(), "namespace BML");

        if (RegisterValueMethods<ScriptPhysicalizeDefinition>(reg, "PhysicalizeDefinition") < 0 ||
            RegisterValueMethods<ScriptObjectLoadOptions>(reg, "ObjectLoadOptions") < 0 ||
            RegisterValueMethods<ScriptText2DDefinition>(reg, "Text2DDefinition") < 0 ||
            RegisterValueMethods<ScriptHookBlockEventView>(reg, "HookBlockEvent") < 0 ||
            RegisterRefMethods<ScriptObjectLoadResult>(reg, "ObjectLoadResult") < 0 ||
            RegisterRefMethods<ScriptHookBlockRef>(reg, "HookBlockRef") < 0)
            return asERROR;

#define BML_AS_ENG_PROP(TypeName, CppType, Decl, Field)                                            \
    BML_AS_REQUIRE(reg, engine->RegisterObjectProperty(TypeName, Decl, asOFFSET(CppType, Field)),  \
                   TypeName "::" Decl)
        BML_AS_ENG_PROP("PhysicalizeDefinition", ScriptPhysicalizeDefinition, "bool Fixed", Fixed);
        BML_AS_ENG_PROP("PhysicalizeDefinition", ScriptPhysicalizeDefinition, "float Friction", Friction);
        BML_AS_ENG_PROP("PhysicalizeDefinition", ScriptPhysicalizeDefinition, "float Elasticity", Elasticity);
        BML_AS_ENG_PROP("PhysicalizeDefinition", ScriptPhysicalizeDefinition, "float Mass", Mass);
        BML_AS_ENG_PROP("PhysicalizeDefinition", ScriptPhysicalizeDefinition, "bool StartFrozen", StartFrozen);
        BML_AS_ENG_PROP("PhysicalizeDefinition", ScriptPhysicalizeDefinition, "bool EnableCollision", EnableCollision);
        BML_AS_ENG_PROP("PhysicalizeDefinition", ScriptPhysicalizeDefinition, "bool CalcMassCenter", CalcMassCenter);
        BML_AS_ENG_PROP("PhysicalizeDefinition", ScriptPhysicalizeDefinition, "float LinearDamp", LinearDamp);
        BML_AS_ENG_PROP("PhysicalizeDefinition", ScriptPhysicalizeDefinition, "float RotDamp", RotDamp);
        BML_AS_ENG_PROP("PhysicalizeDefinition", ScriptPhysicalizeDefinition, "VxVector MassCenter", MassCenter);

        BML_AS_ENG_PROP("ObjectLoadOptions", ScriptObjectLoadOptions, "bool Rename", Rename);
        BML_AS_ENG_PROP("ObjectLoadOptions", ScriptObjectLoadOptions, "int FilterClass", FilterClass);
        BML_AS_ENG_PROP("ObjectLoadOptions", ScriptObjectLoadOptions, "bool AddToScene", AddToScene);
        BML_AS_ENG_PROP("ObjectLoadOptions", ScriptObjectLoadOptions, "bool ReuseMeshes", ReuseMeshes);
        BML_AS_ENG_PROP("ObjectLoadOptions", ScriptObjectLoadOptions, "bool ReuseMaterials", ReuseMaterials);
        BML_AS_ENG_PROP("ObjectLoadOptions", ScriptObjectLoadOptions, "bool Dynamic", Dynamic);

        BML_AS_ENG_PROP("Text2DDefinition", ScriptText2DDefinition, "FontType Font", Font);
        BML_AS_ENG_PROP("Text2DDefinition", ScriptText2DDefinition, "int Align", Align);
        BML_AS_ENG_PROP("Text2DDefinition", ScriptText2DDefinition, "VxRect Margin", Margin);
        BML_AS_ENG_PROP("Text2DDefinition", ScriptText2DDefinition, "Vx2DVector Offset", Offset);
        BML_AS_ENG_PROP("Text2DDefinition", ScriptText2DDefinition, "Vx2DVector ParagraphIndent", ParagraphIndent);
        BML_AS_ENG_PROP("Text2DDefinition", ScriptText2DDefinition, "float CaretSize", CaretSize);
        BML_AS_ENG_PROP("Text2DDefinition", ScriptText2DDefinition, "int Flags", Flags);
#undef BML_AS_ENG_PROP

#define BML_AS_ENG_STR(TypeName, CppType, Field)                                                   \
    BML_AS_REQUIRE(reg,                                                                            \
                   engine->RegisterObjectMethod(TypeName, "string get_" #Field "() const",         \
                                                BML_AS_STRING_FIELD_GETTER(CppType, Field),        \
                                                asCALL_GENERIC),                                   \
                   TypeName "::get_" #Field);                                                      \
    BML_AS_REQUIRE(reg,                                                                            \
                   engine->RegisterObjectMethod(TypeName,                                          \
                                                "void set_" #Field "(const string &in value)",     \
                                                BML_AS_STRING_FIELD_SETTER(CppType, Field),        \
                                                asCALL_GENERIC),                                   \
                   TypeName "::set_" #Field)
        BML_AS_ENG_STR("PhysicalizeDefinition", ScriptPhysicalizeDefinition, CollisionGroup);
        BML_AS_ENG_STR("PhysicalizeDefinition", ScriptPhysicalizeDefinition, CollisionSurface);
        BML_AS_ENG_STR("ObjectLoadOptions", ScriptObjectLoadOptions, File);
        BML_AS_ENG_STR("ObjectLoadOptions", ScriptObjectLoadOptions, MasterName);
        BML_AS_ENG_STR("Text2DDefinition", ScriptText2DDefinition, Text);
#undef BML_AS_ENG_STR

        BML_AS_REQUIRE(reg,
                       engine->RegisterObjectMethod("ObjectLoadResult", "bool get_Success() const",
                                                    asMETHOD(ScriptObjectLoadResult, IsSuccess),
                                                    asCALL_THISCALL),
                       "ObjectLoadResult::Success");
        BML_AS_REQUIRE(reg,
                       engine->RegisterObjectMethod("ObjectLoadResult", "int get_Count() const",
                                                    asMETHOD(ScriptObjectLoadResult, GetCount),
                                                    asCALL_THISCALL),
                       "ObjectLoadResult::Count");
        BML_AS_REQUIRE(reg,
                       engine->RegisterObjectMethod(
                           "ObjectLoadResult", "ObjectRef get_MainObjectRef() const",
                           BML_AS_GENERIC_METHOD(&ScriptObjectLoadResult::GetMainObjectRef),
                           asCALL_GENERIC),
                       "ObjectLoadResult::MainObjectRef");
        BML_AS_REQUIRE(reg,
                       engine->RegisterObjectMethod(
                           "ObjectLoadResult", "ObjectRef GetObjectRef(int index) const",
                           BML_AS_GENERIC_METHOD(&ScriptObjectLoadResult::GetObjectRef),
                           asCALL_GENERIC),
                       "ObjectLoadResult::GetObjectRef");
        BML_AS_REQUIRE(reg,
                       engine->RegisterObjectMethod("ObjectLoadResult",
                                                    "CKObject@ BorrowMainObject() const",
                                                    asMETHOD(ScriptObjectLoadResult, BorrowMainObject),
                                                    asCALL_THISCALL),
                       "ObjectLoadResult::BorrowMainObject");
        BML_AS_REQUIRE(reg,
                       engine->RegisterObjectMethod("ObjectLoadResult",
                                                    "CKObject@ BorrowObject(int index) const",
                                                    asMETHOD(ScriptObjectLoadResult, BorrowObject),
                                                    asCALL_THISCALL),
                       "ObjectLoadResult::BorrowObject");

        BML_AS_REQUIRE(reg,
                       engine->RegisterObjectMethod("HookBlockEvent", "bool get_IsValid() const",
                                                    asMETHOD(ScriptHookBlockEventView, IsValid),
                                                    asCALL_THISCALL),
                       "HookBlockEvent::IsValid");
        BML_AS_REQUIRE(reg,
                       engine->RegisterObjectMethod("HookBlockEvent", "int get_BlockId() const",
                                                    asMETHOD(ScriptHookBlockEventView, GetBlockId),
                                                    asCALL_THISCALL),
                       "HookBlockEvent::BlockId");
        BML_AS_REQUIRE(reg,
                       engine->RegisterObjectMethod(
                           "HookBlockEvent", "string get_BlockName() const",
                           BML_AS_GENERIC_METHOD(&ScriptHookBlockEventView::GetBlockName),
                           asCALL_GENERIC),
                       "HookBlockEvent::BlockName");
        BML_AS_REQUIRE(reg,
                       engine->RegisterObjectMethod("HookBlockEvent", "float get_DeltaTime() const",
                                                    asMETHOD(ScriptHookBlockEventView, GetDeltaTime),
                                                    asCALL_THISCALL),
                       "HookBlockEvent::DeltaTime");
        BML_AS_REQUIRE(reg,
                       engine->RegisterObjectMethod("HookBlockEvent", "int get_InputCount() const",
                                                    asMETHOD(ScriptHookBlockEventView, GetInputCount),
                                                    asCALL_THISCALL),
                       "HookBlockEvent::InputCount");
        BML_AS_REQUIRE(reg,
                       engine->RegisterObjectMethod("HookBlockEvent", "int get_OutputCount() const",
                                                    asMETHOD(ScriptHookBlockEventView, GetOutputCount),
                                                    asCALL_THISCALL),
                       "HookBlockEvent::OutputCount");
        BML_AS_REQUIRE(reg,
                       engine->RegisterObjectMethod("HookBlockEvent", "CKBehavior@ BorrowBlock() const",
                                                    asMETHOD(ScriptHookBlockEventView, BorrowBlock),
                                                    asCALL_THISCALL),
                       "HookBlockEvent::BorrowBlock");
        BML_AS_REQUIRE(
            reg,
            engine->RegisterObjectMethod("HookBlockEvent", "CKBehavior@ BorrowOwnerScript() const",
                                         asMETHOD(ScriptHookBlockEventView, BorrowOwnerScript),
                                         asCALL_THISCALL),
            "HookBlockEvent::BorrowOwnerScript");
        BML_AS_REQUIRE(reg,
                       engine->RegisterObjectMethod("HookBlockEvent",
                                                    "bool ActivateOutput(int index) const",
                                                    asMETHOD(ScriptHookBlockEventView, ActivateOutput),
                                                    asCALL_THISCALL),
                       "HookBlockEvent::ActivateOutput");
        BML_AS_REQUIRE(
            reg,
            engine->RegisterObjectMethod("HookBlockEvent", "void ActivateAllOutputs() const",
                                         asMETHOD(ScriptHookBlockEventView, ActivateAllOutputs),
                                         asCALL_THISCALL),
            "HookBlockEvent::ActivateAllOutputs");

        BML_AS_REQUIRE(reg,
                       engine->RegisterObjectMethod("HookBlockRef", "bool get_IsValid() const",
                                                    asMETHOD(ScriptHookBlockRef, IsValid),
                                                    asCALL_THISCALL),
                       "HookBlockRef::IsValid");
        BML_AS_REQUIRE(reg,
                       engine->RegisterObjectMethod("HookBlockRef", "bool get_IsInstalled() const",
                                                    asMETHOD(ScriptHookBlockRef, IsInstalled),
                                                    asCALL_THISCALL),
                       "HookBlockRef::IsInstalled");
        BML_AS_REQUIRE(reg,
                       engine->RegisterObjectMethod("HookBlockRef", "bool get_Enabled() const",
                                                    asMETHOD(ScriptHookBlockRef, IsEnabled),
                                                    asCALL_THISCALL),
                       "HookBlockRef::Enabled");
        BML_AS_REQUIRE(reg,
                       engine->RegisterObjectMethod("HookBlockRef", "void set_Enabled(bool enabled)",
                                                    asFUNCTION(HookBlockRefSetEnabled),
                                                    asCALL_CDECL_OBJFIRST),
                       "HookBlockRef::set_Enabled");
        BML_AS_REQUIRE(reg,
                       engine->RegisterObjectMethod("HookBlockRef", "bool SetEnabled(bool enabled)",
                                                    asMETHOD(ScriptHookBlockRef, SetEnabled),
                                                    asCALL_THISCALL),
                       "HookBlockRef::SetEnabled");
        BML_AS_REQUIRE(
            reg,
            engine->RegisterObjectMethod("HookBlockRef", "bool get_AutoActivateOutputs() const",
                                         asMETHOD(ScriptHookBlockRef, GetAutoActivateOutputs),
                                         asCALL_THISCALL),
            "HookBlockRef::AutoActivateOutputs");
        BML_AS_REQUIRE(reg,
                       engine->RegisterObjectMethod(
                           "HookBlockRef", "void set_AutoActivateOutputs(bool enabled)",
                           asFUNCTION(HookBlockRefSetAutoActivateOutputs), asCALL_CDECL_OBJFIRST),
                       "HookBlockRef::set_AutoActivateOutputs");
        BML_AS_REQUIRE(
            reg,
            engine->RegisterObjectMethod("HookBlockRef", "bool SetAutoActivateOutputs(bool enabled)",
                                         asMETHOD(ScriptHookBlockRef, SetAutoActivateOutputs),
                                         asCALL_THISCALL),
            "HookBlockRef::SetAutoActivateOutputs");
        BML_AS_REQUIRE(reg,
                       engine->RegisterObjectMethod("HookBlockRef", "int get_BlockId() const",
                                                    asMETHOD(ScriptHookBlockRef, GetBlockId),
                                                    asCALL_THISCALL),
                       "HookBlockRef::BlockId");
        BML_AS_REQUIRE(reg,
                       engine->RegisterObjectMethod("HookBlockRef", "string get_Name() const",
                                                    BML_AS_GENERIC_METHOD(&ScriptHookBlockRef::GetName),
                                                    asCALL_GENERIC),
                       "HookBlockRef::Name");
        BML_AS_REQUIRE(reg,
                       engine->RegisterObjectMethod("HookBlockRef", "CKBehavior@ BorrowBlock() const",
                                                    asMETHOD(ScriptHookBlockRef, BorrowBlock),
                                                    asCALL_THISCALL),
                       "HookBlockRef::BorrowBlock");
        BML_AS_REQUIRE(
            reg,
            engine->RegisterObjectMethod("HookBlockRef", "CKBehavior@ BorrowOwnerScript() const",
                                         asMETHOD(ScriptHookBlockRef, BorrowOwnerScript),
                                         asCALL_THISCALL),
            "HookBlockRef::BorrowOwnerScript");
        BML_AS_REQUIRE(reg,
                       engine->RegisterObjectMethod("HookBlockRef", "bool Uninstall()",
                                                    asMETHOD(ScriptHookBlockRef, Uninstall),
                                                    asCALL_THISCALL),
                       "HookBlockRef::Uninstall");
    }

    {
        ScopedScriptNamespace ns(engine, "BML::Engine");
        BML_AS_REQUIRE(reg, ns.Status(), "namespace BML::Engine");

        if (RegisterRefMethods<ScriptEngineView>(reg, "View") < 0)
            return asERROR;

#define BML_AS_ENGINE_METHOD(decl, fn, diag)                                                       \
    BML_AS_REQUIRE(reg,                                                                            \
                   engine->RegisterObjectMethod("View", decl, BML_AS_GENERIC_METHOD(fn),           \
                                                asCALL_GENERIC),                                   \
                   diag)

        BML_AS_ENGINE_METHOD("bool IsValid() const", &ScriptEngineView::IsValid,
                             "BML::Engine::View::IsValid");
        BML_AS_ENGINE_METHOD("bool IsValid(CKObject@ object) const",
                             &ScriptEngineView::IsObjectValid, "BML::Engine::View::IsValid(object)");
        BML_AS_ENGINE_METHOD("bool IsValid(const BML::ObjectRef &in reference) const",
                             &ScriptEngineView::IsObjectRefValid,
                             "BML::Engine::View::IsValid(reference)");
        BML_AS_ENGINE_METHOD("int GetId(CKObject@ object) const", &ScriptEngineView::GetId,
                             "BML::Engine::View::GetId");
        BML_AS_ENGINE_METHOD("string GetName(CKObject@ object) const", &ScriptEngineView::GetName,
                             "BML::Engine::View::GetName");
        BML_AS_ENGINE_METHOD("int GetClassId(CKObject@ object) const",
                             &ScriptEngineView::GetClassId, "BML::Engine::View::GetClassId");
        BML_AS_ENGINE_METHOD("bool IsVisible(CKObject@ object) const",
                             &ScriptEngineView::IsVisible, "BML::Engine::View::IsVisible");
        BML_AS_ENGINE_METHOD("bool IsDynamic(CKObject@ object) const",
                             &ScriptEngineView::IsDynamic, "BML::Engine::View::IsDynamic");
        BML_AS_ENGINE_METHOD("int GetPriority(CKBeObject@ object) const",
                             &ScriptEngineView::GetPriority, "BML::Engine::View::GetPriority");
        BML_AS_ENGINE_METHOD("int GetScriptCount(CKBeObject@ object) const",
                             &ScriptEngineView::GetScriptCount,
                             "BML::Engine::View::GetScriptCount");
        BML_AS_ENGINE_METHOD("int GetAttributeCount(CKBeObject@ object) const",
                             &ScriptEngineView::GetAttributeCount,
                             "BML::Engine::View::GetAttributeCount");
        BML_AS_ENGINE_METHOD("void SetIC(CKBeObject@ object, bool hierarchy = false) const",
                             &ScriptEngineView::SetIC, "BML::Engine::View::SetIC");
        BML_AS_ENGINE_METHOD("void RestoreIC(CKBeObject@ object, bool hierarchy = false) const",
                             &ScriptEngineView::RestoreIC, "BML::Engine::View::RestoreIC");
        BML_AS_ENGINE_METHOD(
            "void Show(CKBeObject@ object, CK_OBJECT_SHOWOPTION show = CKSHOW, bool hierarchy = false) const",
            &ScriptEngineView::Show, "BML::Engine::View::Show");
        BML_AS_ENGINE_METHOD("VxVector GetPosition(CK3dEntity@ entity) const",
                             &ScriptEngineView::GetPosition, "BML::Engine::View::GetPosition");
        BML_AS_ENGINE_METHOD("void SetPosition(CK3dEntity@ entity, const VxVector &in position) const",
                             &ScriptEngineView::SetPosition, "BML::Engine::View::SetPosition");
        BML_AS_ENGINE_METHOD("VxVector GetScale(CK3dEntity@ entity, bool local = true) const",
                             &ScriptEngineView::GetScale, "BML::Engine::View::GetScale");
        BML_AS_ENGINE_METHOD(
            "void SetScale(CK3dEntity@ entity, const VxVector &in scale, bool local = true) const",
            &ScriptEngineView::SetScale, "BML::Engine::View::SetScale");
        BML_AS_ENGINE_METHOD("int GetChildCount(CK3dEntity@ entity) const",
                             &ScriptEngineView::GetChildCount, "BML::Engine::View::GetChildCount");
        BML_AS_ENGINE_METHOD("CK3dEntity@ BorrowChild(CK3dEntity@ entity, int index) const",
                             &ScriptEngineView::BorrowChild, "BML::Engine::View::BorrowChild");
        BML_AS_ENGINE_METHOD("CK3dEntity@ BorrowParent(CK3dEntity@ entity) const",
                             &ScriptEngineView::BorrowParent, "BML::Engine::View::BorrowParent");
        BML_AS_ENGINE_METHOD("int GetRowCount(CKDataArray@ array) const",
                             &ScriptEngineView::GetRowCount, "BML::Engine::View::GetRowCount");
        BML_AS_ENGINE_METHOD("int GetColumnCount(CKDataArray@ array) const",
                             &ScriptEngineView::GetColumnCount,
                             "BML::Engine::View::GetColumnCount");
        BML_AS_ENGINE_METHOD("string GetColumnName(CKDataArray@ array, int column) const",
                             &ScriptEngineView::GetColumnName, "BML::Engine::View::GetColumnName");
        BML_AS_ENGINE_METHOD("int FindColumn(CKDataArray@ array, const string &in name) const",
                             &ScriptEngineView::FindColumn, "BML::Engine::View::FindColumn");
        BML_AS_ENGINE_METHOD(
            "string GetString(CKDataArray@ array, int row, int column, const string &in defaultValue = \"\") const",
            &ScriptEngineView::GetString, "BML::Engine::View::GetString");
        BML_AS_ENGINE_METHOD(
            "bool GetBool(CKDataArray@ array, int row, int column, bool defaultValue = false) const",
            &ScriptEngineView::GetBool, "BML::Engine::View::GetBool");
        BML_AS_ENGINE_METHOD(
            "int GetInt(CKDataArray@ array, int row, int column, int defaultValue = 0) const",
            &ScriptEngineView::GetInt, "BML::Engine::View::GetInt");
        BML_AS_ENGINE_METHOD(
            "float GetFloat(CKDataArray@ array, int row, int column, float defaultValue = 0.0f) const",
            &ScriptEngineView::GetFloat, "BML::Engine::View::GetFloat");
        BML_AS_ENGINE_METHOD(
            "bool SetString(CKDataArray@ array, int row, int column, const string &in value) const",
            &ScriptEngineView::SetString, "BML::Engine::View::SetString");
        BML_AS_ENGINE_METHOD(
            "bool SetBool(CKDataArray@ array, int row, int column, bool value) const",
            &ScriptEngineView::SetBool, "BML::Engine::View::SetBool");
        BML_AS_ENGINE_METHOD(
            "bool SetInt(CKDataArray@ array, int row, int column, int value) const",
            &ScriptEngineView::SetInt, "BML::Engine::View::SetInt");
        BML_AS_ENGINE_METHOD(
            "bool SetFloat(CKDataArray@ array, int row, int column, float value) const",
            &ScriptEngineView::SetFloat, "BML::Engine::View::SetFloat");
        BML_AS_ENGINE_METHOD(
            "BML::ObjectLoadResult@ LoadObject(const BML::ObjectLoadOptions &in options) const",
            &ScriptEngineView::LoadObject, "BML::Engine::View::LoadObject");

        BML_AS_ENGINE_METHOD("int BorrowContext(CKContext@ &out context) const",
                             &ScriptEngineView::BorrowContext, "BML::Engine::View::BorrowContext");
        BML_AS_ENGINE_METHOD("int BorrowRenderContext(CKRenderContext@ &out context) const",
                             &ScriptEngineView::BorrowRenderContext,
                             "BML::Engine::View::BorrowRenderContext");
        BML_AS_ENGINE_METHOD(
            "int ReferenceObject(CKObject@ object, BML::ObjectRef &out reference) const",
            &ScriptEngineView::ReferenceObject, "BML::Engine::View::ReferenceObject");
        BML_AS_ENGINE_METHOD(
            "int BorrowObject(const BML::ObjectRef &in reference, int expectedClass, CKObject@ &out object) const",
            &ScriptEngineView::BorrowObject, "BML::Engine::View::BorrowObject");
        BML_AS_ENGINE_METHOD("int BorrowAttributeManager(CKAttributeManager@ &out manager) const",
                             &ScriptEngineView::BorrowAttributeManager,
                             "BML::Engine::View::BorrowAttributeManager");
        BML_AS_ENGINE_METHOD("int BorrowBehaviorManager(CKBehaviorManager@ &out manager) const",
                             &ScriptEngineView::BorrowBehaviorManager,
                             "BML::Engine::View::BorrowBehaviorManager");
        BML_AS_ENGINE_METHOD("int BorrowCollisionManager(CKCollisionManager@ &out manager) const",
                             &ScriptEngineView::BorrowCollisionManager,
                             "BML::Engine::View::BorrowCollisionManager");
        BML_AS_ENGINE_METHOD("int BorrowMessageManager(CKMessageManager@ &out manager) const",
                             &ScriptEngineView::BorrowMessageManager,
                             "BML::Engine::View::BorrowMessageManager");
        BML_AS_ENGINE_METHOD("int BorrowPathManager(CKPathManager@ &out manager) const",
                             &ScriptEngineView::BorrowPathManager,
                             "BML::Engine::View::BorrowPathManager");
        BML_AS_ENGINE_METHOD("int BorrowParameterManager(CKParameterManager@ &out manager) const",
                             &ScriptEngineView::BorrowParameterManager,
                             "BML::Engine::View::BorrowParameterManager");
        BML_AS_ENGINE_METHOD("int BorrowRenderManager(CKRenderManager@ &out manager) const",
                             &ScriptEngineView::BorrowRenderManager,
                             "BML::Engine::View::BorrowRenderManager");
        BML_AS_ENGINE_METHOD("int BorrowSoundManager(CKSoundManager@ &out manager) const",
                             &ScriptEngineView::BorrowSoundManager,
                             "BML::Engine::View::BorrowSoundManager");
        BML_AS_ENGINE_METHOD("int BorrowTimeManager(CKTimeManager@ &out manager) const",
                             &ScriptEngineView::BorrowTimeManager,
                             "BML::Engine::View::BorrowTimeManager");
#undef BML_AS_ENGINE_METHOD

        // Explicit-context free helpers in BML::Engine.
        BML_AS_REQUIRE(
            reg,
            engine->RegisterGlobalFunction(
                "int BorrowContext(const BML::Context &in ctx, CKContext@ &out context)",
                BML_AS_GENERIC_FUNCTION(&FreeBorrowContext), asCALL_GENERIC),
            "BML::Engine::BorrowContext");
        BML_AS_REQUIRE(
            reg,
            engine->RegisterGlobalFunction(
                "int BorrowRenderContext(const BML::Context &in ctx, CKRenderContext@ &out context)",
                BML_AS_GENERIC_FUNCTION(&FreeBorrowRenderContext), asCALL_GENERIC),
            "BML::Engine::BorrowRenderContext");
        BML_AS_REQUIRE(
            reg,
            engine->RegisterGlobalFunction(
                "int ReferenceObject(const BML::Context &in ctx, CKObject@ object, BML::ObjectRef &out reference)",
                BML_AS_GENERIC_FUNCTION(&FreeReferenceObject), asCALL_GENERIC),
            "BML::Engine::ReferenceObject");
        BML_AS_REQUIRE(
            reg,
            engine->RegisterGlobalFunction(
                "int BorrowObject(const BML::Context &in ctx, const BML::ObjectRef &in reference, int expectedClass, CKObject@ &out object)",
                BML_AS_GENERIC_FUNCTION(&FreeBorrowObject), asCALL_GENERIC),
            "BML::Engine::BorrowObject");
        BML_AS_REQUIRE(
            reg,
            engine->RegisterGlobalFunction(
                "int BorrowAttributeManager(const BML::Context &in ctx, CKAttributeManager@ &out manager)",
                BML_AS_GENERIC_FUNCTION(&FreeBorrowAttributeManager), asCALL_GENERIC),
            "BML::Engine::BorrowAttributeManager");
        BML_AS_REQUIRE(
            reg,
            engine->RegisterGlobalFunction(
                "int BorrowBehaviorManager(const BML::Context &in ctx, CKBehaviorManager@ &out manager)",
                BML_AS_GENERIC_FUNCTION(&FreeBorrowBehaviorManager), asCALL_GENERIC),
            "BML::Engine::BorrowBehaviorManager");
        BML_AS_REQUIRE(
            reg,
            engine->RegisterGlobalFunction(
                "int BorrowCollisionManager(const BML::Context &in ctx, CKCollisionManager@ &out manager)",
                BML_AS_GENERIC_FUNCTION(&FreeBorrowCollisionManager), asCALL_GENERIC),
            "BML::Engine::BorrowCollisionManager");
        BML_AS_REQUIRE(
            reg,
            engine->RegisterGlobalFunction(
                "int BorrowMessageManager(const BML::Context &in ctx, CKMessageManager@ &out manager)",
                BML_AS_GENERIC_FUNCTION(&FreeBorrowMessageManager), asCALL_GENERIC),
            "BML::Engine::BorrowMessageManager");
        BML_AS_REQUIRE(
            reg,
            engine->RegisterGlobalFunction(
                "int BorrowPathManager(const BML::Context &in ctx, CKPathManager@ &out manager)",
                BML_AS_GENERIC_FUNCTION(&FreeBorrowPathManager), asCALL_GENERIC),
            "BML::Engine::BorrowPathManager");
        BML_AS_REQUIRE(
            reg,
            engine->RegisterGlobalFunction(
                "int BorrowParameterManager(const BML::Context &in ctx, CKParameterManager@ &out manager)",
                BML_AS_GENERIC_FUNCTION(&FreeBorrowParameterManager), asCALL_GENERIC),
            "BML::Engine::BorrowParameterManager");
        BML_AS_REQUIRE(
            reg,
            engine->RegisterGlobalFunction(
                "int BorrowRenderManager(const BML::Context &in ctx, CKRenderManager@ &out manager)",
                BML_AS_GENERIC_FUNCTION(&FreeBorrowRenderManager), asCALL_GENERIC),
            "BML::Engine::BorrowRenderManager");
        BML_AS_REQUIRE(
            reg,
            engine->RegisterGlobalFunction(
                "int BorrowSoundManager(const BML::Context &in ctx, CKSoundManager@ &out manager)",
                BML_AS_GENERIC_FUNCTION(&FreeBorrowSoundManager), asCALL_GENERIC),
            "BML::Engine::BorrowSoundManager");
        BML_AS_REQUIRE(
            reg,
            engine->RegisterGlobalFunction(
                "int BorrowTimeManager(const BML::Context &in ctx, CKTimeManager@ &out manager)",
                BML_AS_GENERIC_FUNCTION(&FreeBorrowTimeManager), asCALL_GENERIC),
            "BML::Engine::BorrowTimeManager");
    }

    {
        ScopedScriptNamespace ns(engine, "BML::Physics");
        BML_AS_REQUIRE(reg, ns.Status(), "namespace BML::Physics");

        if (RegisterRefMethods<ScriptPhysicsView>(reg, "View") < 0)
            return asERROR;

#define BML_AS_PHYSICS_METHOD(decl, fn, diag)                                                      \
    BML_AS_REQUIRE(reg,                                                                            \
                   engine->RegisterObjectMethod("View", decl, BML_AS_GENERIC_METHOD(fn),           \
                                                asCALL_GENERIC),                                   \
                   diag)

        BML_AS_PHYSICS_METHOD("bool IsValid() const", &ScriptPhysicsView::IsValid,
                              "BML::Physics::View::IsValid");
        BML_AS_PHYSICS_METHOD(
            "bool PhysicalizeConvex(CK3dEntity@ target, const BML::PhysicalizeDefinition &in definition, CKMesh@ mesh = null) const",
            &ScriptPhysicsView::PhysicalizeConvex, "BML::Physics::View::PhysicalizeConvex");
        BML_AS_PHYSICS_METHOD(
            "bool PhysicalizeBall(CK3dEntity@ target, const BML::PhysicalizeDefinition &in definition, const VxVector &in center, float radius) const",
            &ScriptPhysicsView::PhysicalizeBall, "BML::Physics::View::PhysicalizeBall");
        BML_AS_PHYSICS_METHOD(
            "bool PhysicalizeConcave(CK3dEntity@ target, const BML::PhysicalizeDefinition &in definition, CKMesh@ mesh = null) const",
            &ScriptPhysicsView::PhysicalizeConcave, "BML::Physics::View::PhysicalizeConcave");
        BML_AS_PHYSICS_METHOD("bool Unphysicalize(CK3dEntity@ target) const",
                              &ScriptPhysicsView::Unphysicalize,
                              "BML::Physics::View::Unphysicalize");
        BML_AS_PHYSICS_METHOD(
            "bool SetForce(CK3dEntity@ target, const VxVector &in position, CK3dEntity@ positionReference, const VxVector &in direction, CK3dEntity@ directionReference, float force) const",
            &ScriptPhysicsView::SetForce, "BML::Physics::View::SetForce");
        BML_AS_PHYSICS_METHOD("bool ClearForce(CK3dEntity@ target) const",
                              &ScriptPhysicsView::ClearForce, "BML::Physics::View::ClearForce");
        BML_AS_PHYSICS_METHOD(
            "bool Impulse(CK3dEntity@ target, const VxVector &in position, CK3dEntity@ positionReference, const VxVector &in direction, CK3dEntity@ directionReference, float impulse) const",
            &ScriptPhysicsView::Impulse, "BML::Physics::View::Impulse");
        BML_AS_PHYSICS_METHOD("bool WakeUp(CK3dEntity@ target) const", &ScriptPhysicsView::WakeUp,
                              "BML::Physics::View::WakeUp");
#undef BML_AS_PHYSICS_METHOD
    }

    {
        ScopedScriptNamespace ns(engine, "BML::Text");
        BML_AS_REQUIRE(reg, ns.Status(), "namespace BML::Text");

        if (RegisterRefMethods<ScriptTextView>(reg, "View") < 0)
            return asERROR;

        BML_AS_REQUIRE(reg,
                       engine->RegisterObjectMethod("View", "bool IsValid() const",
                                                    BML_AS_GENERIC_METHOD(&ScriptTextView::IsValid),
                                                    asCALL_GENERIC),
                       "BML::Text::View::IsValid");
        BML_AS_REQUIRE(
            reg,
            engine->RegisterObjectMethod(
                "View",
                "CKBehavior@ Create2DText(CKBehavior@ ownerScript, CK2dEntity@ target, const BML::Text2DDefinition &in definition) const",
                BML_AS_GENERIC_METHOD(&ScriptTextView::Create2DTextDefaultMaterials),
                asCALL_GENERIC),
            "BML::Text::View::Create2DText");
        BML_AS_REQUIRE(
            reg,
            engine->RegisterObjectMethod(
                "View",
                "CKBehavior@ Create2DText(CKBehavior@ ownerScript, CK2dEntity@ target, const BML::Text2DDefinition &in definition, CKMaterial@ backgroundMaterial, CKMaterial@ caretMaterial) const",
                BML_AS_GENERIC_METHOD(&ScriptTextView::Create2DText), asCALL_GENERIC),
            "BML::Text::View::Create2DText(materials)");
    }

    return asSUCCESS;
} catch (const std::bad_alloc &) {
    return reg.Fail("Out of memory registering BML AngelScript engine members.", asOUT_OF_MEMORY);
} catch (...) {
    return reg.Fail("Unexpected error registering BML AngelScript engine members.", asERROR);
}

} // namespace BML
