bool BMLAS_IsObjectValid(CKObject *object) {
    ModContext *context = GetActiveContext();
    return context &&
           BML::ScriptFacadeAccess::IsObjectValid(context->GetCKContext(), object);
}

int BMLAS_GetObjectId(CKObject *object) {
    return BML::ScriptFacadeAccess::GetObjectId(object);
}

std::string BMLAS_GetObjectName(CKObject *object) {
    return BML::ScriptFacadeAccess::GetObjectName(object);
}

int BMLAS_GetObjectClassId(CKObject *object) {
    return BML::ScriptFacadeAccess::GetObjectClassId(object);
}

bool BMLAS_IsObjectVisible(CKObject *object) {
    return BML::ScriptFacadeAccess::IsObjectVisible(object);
}

bool BMLAS_IsObjectDynamic(CKObject *object) {
    return BML::ScriptFacadeAccess::IsObjectDynamic(object);
}

int BMLAS_GetBeObjectPriority(CKBeObject *object) {
    return BML::ScriptFacadeAccess::GetBeObjectPriority(object);
}

int BMLAS_GetBeObjectScriptCount(CKBeObject *object) {
    return BML::ScriptFacadeAccess::GetBeObjectScriptCount(object);
}

int BMLAS_GetBeObjectAttributeCount(CKBeObject *object) {
    return BML::ScriptFacadeAccess::GetBeObjectAttributeCount(object);
}

VxVector BMLAS_Get3dEntityPosition(CK3dEntity *entity) {
    return BML::ScriptFacadeAccess::Get3dEntityPosition(entity);
}

VxVector BMLAS_Get3dEntityScale(CK3dEntity *entity, bool local) {
    return BML::ScriptFacadeAccess::Get3dEntityScale(entity, local);
}

int BMLAS_Get3dEntityChildCount(CK3dEntity *entity) {
    return BML::ScriptFacadeAccess::Get3dEntityChildCount(entity);
}

CK3dEntity *BMLAS_Get3dEntityParent(CK3dEntity *entity) {
    return BML::ScriptFacadeAccess::Get3dEntityParent(entity);
}

void BMLAS_SetIC(CKBeObject *object, bool hierarchy) {
    ModContext *ctx = nullptr;
    if (RequireContext(ctx) && object)
        ctx->SetIC(object, hierarchy);
}

void BMLAS_RestoreIC(CKBeObject *object, bool hierarchy) {
    ModContext *ctx = nullptr;
    if (RequireContext(ctx) && object)
        ctx->RestoreIC(object, hierarchy);
}

void BMLAS_Show(CKBeObject *object, CK_OBJECT_SHOWOPTION show, bool hierarchy) {
    ModContext *ctx = nullptr;
    if (RequireContext(ctx) && object)
        ctx->Show(object, show, hierarchy);
}

struct BMLAS_PhysicalizeDefinition {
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

struct BMLAS_VxRect {
    float Left = 0.0f;
    float Top = 0.0f;
    float Right = 0.0f;
    float Bottom = 0.0f;

    VxRect ToNative() const {
        return VxRect(Left, Top, Right, Bottom);
    }
};

// ABI v2 math values are intentionally separate from VxVector/VxMatrix.  The
// field layout is the public row-major ABI layout, not an SDK implementation
// detail.
using BMLAS_Vec2 = BML_Vec2;
using BMLAS_Vec3 = BML_Vec3;
using BMLAS_Mat4 = BML_Mat4;

struct BMLAS_ObjectLoadOptions {
    std::string File;
    bool Rename = true;
    std::string MasterName;
    int FilterClass = CKCID_3DOBJECT;
    bool AddToScene = true;
    bool ReuseMeshes = true;
    bool ReuseMaterials = true;
    bool Dynamic = true;
};

struct BMLAS_Text2DDefinition {
    int Font = static_cast<int>(BML::GameFont::None);
    std::string Text;
    int Align = 0;
    BMLAS_VxRect Margin = {2.0f, 2.0f, 2.0f, 2.0f};
    Vx2DVector Offset = Vx2DVector(0.0f, 0.0f);
    Vx2DVector ParagraphIndent = Vx2DVector(0.0f, 0.0f);
    float CaretSize = 0.1f;
    int Flags = 1;
};

class BMLAS_ObjectLoadResult {
public:
    BMLAS_ObjectLoadResult(CKContext *context, bool success, CK_ID mainObjectId, std::vector<CK_ID> objectIds)
        : m_Context(context), m_Success(success), m_MainObjectId(mainObjectId), m_ObjectIds(std::move(objectIds)) {}

    void AddRef() { ++m_RefCount; }

    void Release() {
        if (--m_RefCount == 0)
            delete this;
    }

    bool IsSuccess() const { return m_Success; }

    int GetCount() const { return static_cast<int>(m_ObjectIds.size()); }

    CKObject *BorrowMainObject() const {
        return Resolve(m_MainObjectId);
    }

    CKObject *BorrowObject(int index) const {
        if (index < 0 || index >= GetCount())
            return nullptr;
        return Resolve(m_ObjectIds[static_cast<std::size_t>(index)]);
    }

private:
    CKObject *Resolve(CK_ID id) const {
        return m_Context && id != 0 ? m_Context->GetObject(id) : nullptr;
    }

    int m_RefCount = 1;
    CKContext *m_Context = nullptr;
    bool m_Success = false;
    CK_ID m_MainObjectId = 0;
    std::vector<CK_ID> m_ObjectIds;
};

static BMLAS_ObjectLoadResult *BMLAS_CreateObjectLoadResult(CKContext *context,
                                                            bool success,
                                                            CK_ID mainObjectId,
                                                            std::vector<CK_ID> objectIds) {
    BMLAS_ObjectLoadResult *result = new (std::nothrow) BMLAS_ObjectLoadResult(context,
                                                                               success,
                                                                               mainObjectId,
                                                                               std::move(objectIds));
    if (!result)
        BMLAS_SetActiveContextException("Out of memory creating BML::ObjectLoadResult.");
    return result;
}

static BMLAS_ObjectLoadResult *BMLAS_CK_LoadObject(const BMLAS_ObjectLoadOptions &options) {
    ModContext *ctx = nullptr;
    if (!RequireLoadedContext(ctx))
        return BMLAS_CreateObjectLoadResult(nullptr, false, 0, {});

    const auto [loaded, master] = ctx->ExecuteBB().LoadObjects({
        options.File.c_str(), options.MasterName.c_str(), static_cast<CK_CLASSID>(options.FilterClass),
        options.AddToScene, options.ReuseMeshes, options.ReuseMaterials, options.Dynamic, options.Rename});
    std::vector<CK_ID> objects;
    if (loaded)
        objects.assign(loaded->Begin(), loaded->End());
    const CK_ID masterId = master ? master->GetID() : 0;
    return BMLAS_CreateObjectLoadResult(ctx->GetCKContext(), loaded || master,
                                        masterId, std::move(objects));
}

static BML::GameFont BMLAS_ToGameFont(int value) {
    if (value < static_cast<int>(BML::GameFont::None) ||
        value > static_cast<int>(BML::GameFont::CreditsBig)) {
        return BML::GameFont::None;
    }
    return static_cast<BML::GameFont>(value);
}

static CKBehavior *BMLAS_Text_Create2DText(CKBehavior *ownerScript,
                                           CK2dEntity *target,
                                           const BMLAS_Text2DDefinition &definition,
                                           CKMaterial *backgroundMaterial,
                                           CKMaterial *caretMaterial) {
    ModContext *ctx = nullptr;
    if (!ownerScript || !target || !RequireLoadedContext(ctx))
        return nullptr;

    return ctx->ExecuteBB().CreateText(
        ownerScript, target, ctx->GetGameFonts().Resolve(BMLAS_ToGameFont(definition.Font)),
        definition.Text.c_str(), definition.Align, definition.Margin.ToNative(),
        definition.Offset, definition.ParagraphIndent, backgroundMaterial, definition.CaretSize,
        caretMaterial, definition.Flags);
}

static CKBehavior *BMLAS_Text_Create2DTextDefaultMaterials(CKBehavior *ownerScript,
                                                          CK2dEntity *target,
                                                          const BMLAS_Text2DDefinition &definition) {
    return BMLAS_Text_Create2DText(ownerScript, target, definition, nullptr, nullptr);
}

static void BMLAS_CK_Set3dEntityPosition(CK3dEntity *entity, const VxVector &position) {
    if (entity)
        entity->SetPosition(&position);
}

static void BMLAS_CK_Set3dEntityScale(CK3dEntity *entity, const VxVector &scale, bool local) {
    if (entity)
        entity->SetScale(&scale, FALSE, local ? TRUE : FALSE);
}

static CK3dEntity *BMLAS_CK_Borrow3dEntityChild(CK3dEntity *entity, int index) {
    if (!entity || index < 0 || index >= entity->GetChildrenCount())
        return nullptr;
    return entity->GetChild(index);
}

static bool BMLAS_CK_HasDataArrayCell(CKDataArray *array, int row, int column) {
    return array && row >= 0 && column >= 0 && row < array->GetRowCount() && column < array->GetColumnCount();
}

static int BMLAS_CK_GetDataArrayRowCount(CKDataArray *array) {
    return array ? array->GetRowCount() : 0;
}

static int BMLAS_CK_GetDataArrayColumnCount(CKDataArray *array) {
    return array ? array->GetColumnCount() : 0;
}

static std::string BMLAS_CK_GetDataArrayColumnName(CKDataArray *array, int column) {
    if (!array || column < 0 || column >= array->GetColumnCount())
        return "";
    char *name = array->GetColumnName(column);
    return name ? name : "";
}

static int BMLAS_CK_FindDataArrayColumn(CKDataArray *array, const std::string &name) {
    if (!array)
        return -1;
    const int count = array->GetColumnCount();
    for (int i = 0; i < count; ++i) {
        char *columnName = array->GetColumnName(i);
        if (columnName && name == columnName)
            return i;
    }
    return -1;
}

static std::string BMLAS_CK_GetDataArrayString(CKDataArray *array,
                                               int row,
                                               int column,
                                               const std::string &defaultValue) {
    if (!BMLAS_CK_HasDataArrayCell(array, row, column))
        return defaultValue;

    char buffer[4096] = {};
    const int result = array->GetElementStringValue(row, column, buffer);
    if (result <= 0 && buffer[0] == '\0')
        return defaultValue;
    return buffer;
}

static bool BMLAS_CK_GetDataArrayBool(CKDataArray *array, int row, int column, bool defaultValue) {
    if (!BMLAS_CK_HasDataArrayCell(array, row, column))
        return defaultValue;
    int value = defaultValue ? 1 : 0;
    return array->GetElementValue(row, column, &value) ? value != 0 : defaultValue;
}

static int BMLAS_CK_GetDataArrayInt(CKDataArray *array, int row, int column, int defaultValue) {
    if (!BMLAS_CK_HasDataArrayCell(array, row, column))
        return defaultValue;
    int value = defaultValue;
    return array->GetElementValue(row, column, &value) ? value : defaultValue;
}

static float BMLAS_CK_GetDataArrayFloat(CKDataArray *array, int row, int column, float defaultValue) {
    if (!BMLAS_CK_HasDataArrayCell(array, row, column))
        return defaultValue;
    float value = defaultValue;
    return array->GetElementValue(row, column, &value) ? value : defaultValue;
}

static bool BMLAS_CK_SetDataArrayString(CKDataArray *array,
                                        int row,
                                        int column,
                                        const std::string &value) {
    if (!BMLAS_CK_HasDataArrayCell(array, row, column))
        return false;
    std::string copy = value;
    return array->SetElementStringValue(row, column, copy.empty() ? const_cast<char *>("") : &copy[0]) != 0;
}

static bool BMLAS_CK_SetDataArrayBool(CKDataArray *array, int row, int column, bool value) {
    if (!BMLAS_CK_HasDataArrayCell(array, row, column))
        return false;
    int stored = value ? 1 : 0;
    return array->SetElementValue(row, column, &stored) != 0;
}

static bool BMLAS_CK_SetDataArrayInt(CKDataArray *array, int row, int column, int value) {
    return BMLAS_CK_HasDataArrayCell(array, row, column) && array->SetElementValue(row, column, &value) != 0;
}

static bool BMLAS_CK_SetDataArrayFloat(CKDataArray *array, int row, int column, float value) {
    return BMLAS_CK_HasDataArrayCell(array, row, column) && array->SetElementValue(row, column, &value) != 0;
}

static BML_Vec3 BMLAS_ToVector(const VxVector &value) {
    return {value.x, value.y, value.z};
}

static BML::BB::PhysicsOptions BMLAS_MakePhysicalizeOptions(
    const BMLAS_PhysicalizeDefinition &definition) {
    BML::BB::PhysicsOptions recipe;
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
    recipe.MassCenter = BMLAS_ToVector(definition.MassCenter);
    return recipe;
}

static BML::BB::ForceOptions BMLAS_MakeForceOptions(
    ModContext &context, const VxVector &position, CK3dEntity *positionReference,
    const VxVector &direction, CK3dEntity *directionReference, float magnitude) {
    return {BMLAS_ToVector(position), BMLAS_ToVector(direction),
            context.ObjectRefs().Issue(positionReference), context.ObjectRefs().Issue(directionReference),
            magnitude};
}

static bool BMLAS_Physics_HasTarget(CK3dEntity *target, ModContext *&context) {
    return target && RequireLoadedContext(context);
}

static bool BMLAS_RunBehavior(ModContext &context, const BML::TypedBehavior<void> &action) {
    return static_cast<bool>(BML::GraphRuntime::System(context.GetCKContext()).Call(action));
}

static bool BMLAS_Physics_PhysicalizeConvex(CK3dEntity *target,
                                            const BMLAS_PhysicalizeDefinition &definition,
                                            CKMesh *mesh) {
    ModContext *context = nullptr;
    if (!BMLAS_Physics_HasTarget(target, context))
        return false;
    return BMLAS_RunBehavior(*context, BML::BB::Physicalize(context->ObjectRefs().Issue(target),
        BML::BB::Convex(context->ObjectRefs().Issue(mesh)), BMLAS_MakePhysicalizeOptions(definition)));
}

static bool BMLAS_Physics_PhysicalizeBall(CK3dEntity *target,
                                          const BMLAS_PhysicalizeDefinition &definition,
                                          const VxVector &center,
                                          float radius) {
    ModContext *context = nullptr;
    if (!BMLAS_Physics_HasTarget(target, context))
        return false;
    auto options = BMLAS_MakePhysicalizeOptions(definition);
    options.Center = BMLAS_ToVector(center);
    return BMLAS_RunBehavior(*context, BML::BB::Physicalize(
        context->ObjectRefs().Issue(target), BML::BB::Sphere(radius), options));
}

static bool BMLAS_Physics_PhysicalizeConcave(CK3dEntity *target,
                                             const BMLAS_PhysicalizeDefinition &definition,
                                             CKMesh *mesh) {
    ModContext *context = nullptr;
    if (!BMLAS_Physics_HasTarget(target, context))
        return false;
    return BMLAS_RunBehavior(*context, BML::BB::Physicalize(context->ObjectRefs().Issue(target),
        BML::BB::Concave(context->ObjectRefs().Issue(mesh)), BMLAS_MakePhysicalizeOptions(definition)));
}

static bool BMLAS_Physics_Unphysicalize(CK3dEntity *target) {
    ModContext *context = nullptr;
    if (!BMLAS_Physics_HasTarget(target, context))
        return false;
    return BMLAS_RunBehavior(*context, BML::BB::Unphysicalize(context->ObjectRefs().Issue(target)));
}

static bool BMLAS_Physics_SetForce(CK3dEntity *target,
                                   const VxVector &position,
                                   CK3dEntity *positionReference,
                                   const VxVector &direction,
                                   CK3dEntity *directionReference,
                                   float force) {
    ModContext *context = nullptr;
    if (!BMLAS_Physics_HasTarget(target, context))
        return false;
    return BMLAS_RunBehavior(*context, BML::BB::SetForce(context->ObjectRefs().Issue(target),
        BMLAS_MakeForceOptions(*context, position, positionReference, direction, directionReference, force)));
}

static bool BMLAS_Physics_ClearForce(CK3dEntity *target) {
    ModContext *context = nullptr;
    if (!BMLAS_Physics_HasTarget(target, context))
        return false;
    return BMLAS_RunBehavior(*context, BML::BB::ClearForce(context->ObjectRefs().Issue(target)));
}

static bool BMLAS_Physics_Impulse(CK3dEntity *target,
                                  const VxVector &position,
                                  CK3dEntity *positionReference,
                                  const VxVector &direction,
                                  CK3dEntity *directionReference,
                                  float impulse) {
    ModContext *context = nullptr;
    if (!BMLAS_Physics_HasTarget(target, context))
        return false;
    BML::BB::ImpulseOptions options;
    static_cast<BML::BB::ForceOptions &>(options) =
        BMLAS_MakeForceOptions(*context, position, positionReference, direction, directionReference, impulse);
    options.Target = context->ObjectRefs().Issue(target);
    return BMLAS_RunBehavior(*context, BML::BB::PhysicsImpulse(options));
}

static bool BMLAS_Physics_WakeUp(CK3dEntity *target) {
    ModContext *context = nullptr;
    if (!BMLAS_Physics_HasTarget(target, context))
        return false;
    return BMLAS_RunBehavior(*context, BML::BB::WakeUp(context->ObjectRefs().Issue(target)));
}

static const ScriptFunction kObjectLoadResultMethods[] = {
    {"bool get_Success() const", asMETHOD(BMLAS_ObjectLoadResult, IsSuccess), asCALL_THISCALL},
    {"int get_Count() const", asMETHOD(BMLAS_ObjectLoadResult, GetCount), asCALL_THISCALL},
    {"CKObject@ BorrowMainObject() const", asMETHOD(BMLAS_ObjectLoadResult, BorrowMainObject), asCALL_THISCALL},
    {"CKObject@ BorrowObject(int index) const", asMETHOD(BMLAS_ObjectLoadResult, BorrowObject), asCALL_THISCALL},
};

static const ScriptFunction kCkFunctions[] = {
    {"bool IsValid(CKObject@ object)", asFUNCTION(BMLAS_IsObjectValid), asCALL_CDECL},
    {"int GetId(CKObject@ object)", asFUNCTION(BMLAS_GetObjectId), asCALL_CDECL},
    {"string GetName(CKObject@ object)", BML_AS_GENERIC_FUNCTION(&BMLAS_GetObjectName), asCALL_GENERIC},
    {"int GetClassId(CKObject@ object)", asFUNCTION(BMLAS_GetObjectClassId), asCALL_CDECL},
    {"bool IsVisible(CKObject@ object)", asFUNCTION(BMLAS_IsObjectVisible), asCALL_CDECL},
    {"bool IsDynamic(CKObject@ object)", asFUNCTION(BMLAS_IsObjectDynamic), asCALL_CDECL},
    {"int GetPriority(CKBeObject@ object)", asFUNCTION(BMLAS_GetBeObjectPriority), asCALL_CDECL},
    {"int GetScriptCount(CKBeObject@ object)", asFUNCTION(BMLAS_GetBeObjectScriptCount), asCALL_CDECL},
    {"int GetAttributeCount(CKBeObject@ object)", asFUNCTION(BMLAS_GetBeObjectAttributeCount), asCALL_CDECL},
    {"void SetIC(CKBeObject@ object, bool hierarchy = false)", asFUNCTION(BMLAS_SetIC), asCALL_CDECL},
    {"void RestoreIC(CKBeObject@ object, bool hierarchy = false)", asFUNCTION(BMLAS_RestoreIC), asCALL_CDECL},
    {"void Show(CKBeObject@ object, CK_OBJECT_SHOWOPTION show = CKSHOW, bool hierarchy = false)", asFUNCTION(BMLAS_Show), asCALL_CDECL},
    {"VxVector GetPosition(CK3dEntity@ entity)", asFUNCTION(BMLAS_Get3dEntityPosition), asCALL_CDECL},
    {"void SetPosition(CK3dEntity@ entity, const VxVector &in position)", asFUNCTION(BMLAS_CK_Set3dEntityPosition), asCALL_CDECL},
    {"VxVector GetScale(CK3dEntity@ entity, bool local = true)", asFUNCTION(BMLAS_Get3dEntityScale), asCALL_CDECL},
    {"void SetScale(CK3dEntity@ entity, const VxVector &in scale, bool local = true)", asFUNCTION(BMLAS_CK_Set3dEntityScale), asCALL_CDECL},
    {"int GetChildCount(CK3dEntity@ entity)", asFUNCTION(BMLAS_Get3dEntityChildCount), asCALL_CDECL},
    {"CK3dEntity@ BorrowChild(CK3dEntity@ entity, int index)", asFUNCTION(BMLAS_CK_Borrow3dEntityChild), asCALL_CDECL},
    {"CK3dEntity@ BorrowParent(CK3dEntity@ entity)", asFUNCTION(BMLAS_Get3dEntityParent), asCALL_CDECL},
    {"int GetRowCount(CKDataArray@ array)", asFUNCTION(BMLAS_CK_GetDataArrayRowCount), asCALL_CDECL},
    {"int GetColumnCount(CKDataArray@ array)", asFUNCTION(BMLAS_CK_GetDataArrayColumnCount), asCALL_CDECL},
    {"string GetColumnName(CKDataArray@ array, int column)", BML_AS_GENERIC_FUNCTION(&BMLAS_CK_GetDataArrayColumnName), asCALL_GENERIC},
    {"int FindColumn(CKDataArray@ array, const string &in name)", BML_AS_GENERIC_FUNCTION(&BMLAS_CK_FindDataArrayColumn), asCALL_GENERIC},
    {"string GetString(CKDataArray@ array, int row, int column, const string &in defaultValue = \"\")", BML_AS_GENERIC_FUNCTION(&BMLAS_CK_GetDataArrayString), asCALL_GENERIC},
    {"bool GetBool(CKDataArray@ array, int row, int column, bool defaultValue = false)", asFUNCTION(BMLAS_CK_GetDataArrayBool), asCALL_CDECL},
    {"int GetInt(CKDataArray@ array, int row, int column, int defaultValue = 0)", asFUNCTION(BMLAS_CK_GetDataArrayInt), asCALL_CDECL},
    {"float GetFloat(CKDataArray@ array, int row, int column, float defaultValue = 0.0f)", asFUNCTION(BMLAS_CK_GetDataArrayFloat), asCALL_CDECL},
    {"bool SetString(CKDataArray@ array, int row, int column, const string &in value)", BML_AS_GENERIC_FUNCTION(&BMLAS_CK_SetDataArrayString), asCALL_GENERIC},
    {"bool SetBool(CKDataArray@ array, int row, int column, bool value)", asFUNCTION(BMLAS_CK_SetDataArrayBool), asCALL_CDECL},
    {"bool SetInt(CKDataArray@ array, int row, int column, int value)", asFUNCTION(BMLAS_CK_SetDataArrayInt), asCALL_CDECL},
    {"bool SetFloat(CKDataArray@ array, int row, int column, float value)", asFUNCTION(BMLAS_CK_SetDataArrayFloat), asCALL_CDECL},
    {"ObjectLoadResult@ LoadObject(const BML::ObjectLoadOptions &in options)", asFUNCTION(BMLAS_CK_LoadObject), asCALL_CDECL},
};

static const ScriptFunction kPhysicsFunctions[] = {
    {"bool PhysicalizeConvex(CK3dEntity@ target, const BML::PhysicalizeDefinition &in definition, CKMesh@ mesh = null)", asFUNCTION(BMLAS_Physics_PhysicalizeConvex), asCALL_CDECL},
    {"bool PhysicalizeBall(CK3dEntity@ target, const BML::PhysicalizeDefinition &in definition, const VxVector &in center, float radius)", asFUNCTION(BMLAS_Physics_PhysicalizeBall), asCALL_CDECL},
    {"bool PhysicalizeConcave(CK3dEntity@ target, const BML::PhysicalizeDefinition &in definition, CKMesh@ mesh = null)", asFUNCTION(BMLAS_Physics_PhysicalizeConcave), asCALL_CDECL},
    {"bool Unphysicalize(CK3dEntity@ target)", asFUNCTION(BMLAS_Physics_Unphysicalize), asCALL_CDECL},
    {"bool SetForce(CK3dEntity@ target, const VxVector &in position, CK3dEntity@ positionReference, const VxVector &in direction, CK3dEntity@ directionReference, float force)", asFUNCTION(BMLAS_Physics_SetForce), asCALL_CDECL},
    {"bool ClearForce(CK3dEntity@ target)", asFUNCTION(BMLAS_Physics_ClearForce), asCALL_CDECL},
    {"bool Impulse(CK3dEntity@ target, const VxVector &in position, CK3dEntity@ positionReference, const VxVector &in direction, CK3dEntity@ directionReference, float impulse)", asFUNCTION(BMLAS_Physics_Impulse), asCALL_CDECL},
    {"bool WakeUp(CK3dEntity@ target)", asFUNCTION(BMLAS_Physics_WakeUp), asCALL_CDECL},
};

static const ScriptFunction kTextFunctions[] = {
    {"CKBehavior@ Create2DText(CKBehavior@ ownerScript, CK2dEntity@ target, const BML::Text2DDefinition &in definition)", asFUNCTION(BMLAS_Text_Create2DTextDefaultMaterials), asCALL_CDECL},
    {"CKBehavior@ Create2DText(CKBehavior@ ownerScript, CK2dEntity@ target, const BML::Text2DDefinition &in definition, CKMaterial@ backgroundMaterial, CKMaterial@ caretMaterial)", asFUNCTION(BMLAS_Text_Create2DText), asCALL_CDECL},
};
