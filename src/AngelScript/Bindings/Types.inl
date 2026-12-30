// Two phases allow signatures to refer to types declared later in the table.
struct ScriptType {
    const char *Name;
    int Size;
    asDWORD Flags;
    void (*Bind)(BML::ScriptRegistrationContext &, const char *);
};

template <class T> ScriptType ValueType(const char *name) {
    return {name, sizeof(T), asOBJ_VALUE | asGetTypeTraits<T>(),
            [](BML::ScriptRegistrationContext &reg, const char *type) {
                if (BML::Bindings::RegisterValueMethods<T>(reg, type) < 0)
                    throw std::runtime_error(type);
            }};
}

template <class T> ScriptType RefType(const char *name) {
    return {name, 0, asOBJ_REF, [](BML::ScriptRegistrationContext &reg, const char *type) {
                BML::Bindings::RegisterRefMethods<T>(reg, type);
            }};
}

static const ScriptType kTypes[] = {
    {"ModContext", 0, asOBJ_REF | asOBJ_SCOPED, nullptr},
    ValueType<BMLAS_VxRect>("VxRect"),
    ValueType<BMLAS_Vec2>("Vec2"),
    ValueType<BMLAS_Vec3>("Vec3"),
    ValueType<BMLAS_Mat4>("Mat4"),
    ValueType<BMLAS_PhysicalizeDefinition>("PhysicalizeDefinition"),
    ValueType<BMLAS_ObjectLoadOptions>("ObjectLoadOptions"),
    RefType<BMLAS_ObjectLoadResult>("ObjectLoadResult"),
    RefType<BMLAS_LoggerRef>("Logger"),
    RefType<BMLAS_ConfigRef>("Config"),
    RefType<BMLAS_ConfigPropertyRef>("ConfigProperty"),
    ValueType<BMLAS_Text2DDefinition>("Text2DDefinition"),
    ValueType<BMLAS_BallTypeDefinition>("BallTypeDefinition"),
    ValueType<BMLAS_FloorTypeDefinition>("FloorTypeDefinition"),
    ValueType<BMLAS_ModuleBallDefinition>("ModuleBallDefinition"),
    ValueType<BMLAS_ModuleConvexDefinition>("ModuleConvexDefinition"),
    ValueType<BMLAS_TrafoDefinition>("TrafoDefinition"),
    ValueType<BMLAS_ModuleDefinition>("ModuleDefinition"),
    {"InputHook", 0, asOBJ_REF | asOBJ_NOCOUNT, nullptr},
    RefType<BML::ScriptTimerRef>("TimerRef"),
    ValueType<BML::ScriptTimerEventView>("TimerEvent"),
    ValueType<BML::ScriptRenderEventView>("RenderEvent"),
    ValueType<BML::ScriptCheatEventView>("CheatEvent"),
    ValueType<BML::ScriptLoadObjectEventView>("LoadObjectEvent"),
    ValueType<BML::ScriptLoadScriptEventView>("LoadScriptEvent"),
    ValueType<BML::ScriptCommandEventView>("CommandEvent"),
    ValueType<BMLAS_CommandDefinition>("CommandDefinition"),
    ValueType<BMLAS_MenuPageDefinition>("MenuPageDefinition"),
    ValueType<BML::ScriptConfigEventView>("ConfigEvent"),
    {"CommandCompletion", 0, asOBJ_REF | asOBJ_SCOPED, nullptr},
    RefType<BML::ScriptCommandRef>("CommandRef"),
    {"MenuPageFrame", 0, asOBJ_REF | asOBJ_SCOPED, nullptr},
    RefType<BML::ScriptMenuPageRef>("MenuPageRef"),
    ValueType<BML::ScriptDataShareEventView>("DataShareEvent"),
    RefType<BML::ScriptDataShareRequestRef>("DataShareRequestRef"),
    RefType<BML::ScriptImcRequestRef>("ImcRequestRef"),
    RefType<BML::ScriptImcSubscriptionRef>("ImcSubscriptionRef"),
    ValueType<BMLAS_HookBlockEvent>("HookBlockEvent"),
    RefType<BML::ScriptHookBlockRef>("HookBlockRef"),
    ValueType<BML::ScriptPhysicalizeEventView>("PhysicalizeEvent"),
    ValueType<BML::ScriptObjectEventView>("ObjectEvent"),
    RefType<BMLAS_ModRef>("ModRef"),
    RefType<BML::ScriptStateBag>("StateBag"),
};

static const char *const kInterfaces[] = {
    "Command",
    "Timer",
    "DataShareRequest",
};

static const char *const kFuncdefs[] = {
    "void TimerCallback(const BML::ModContext &in, const BML::TimerEvent &in)",
    "bool TimerLoopCallback(const BML::ModContext &in, const BML::TimerEvent &in)",
    "void CommandCallback(const BML::ModContext &in, const BML::CommandEvent &in)",
    "void CommandCompletionCallback(const BML::ModContext &in, const BML::CommandEvent &in, BML::CommandCompletion &inout)",
    "void MenuPageDraw(BML::MenuPageFrame &inout)",
    "void MenuPageEnter(BML::MenuPageEnterReason)",
    "void MenuPageLeave(BML::MenuPageLeaveReason)",
    "void DataShareCallback(const BML::ModContext &in, const BML::DataShareEvent &in)",
    "int HookBlockCallback(const BML::ModContext &in, const BML::HookBlockEvent &in)",
};

struct InterfaceMethod {
    const char *Owner;
    const char *Declaration;
};

static const InterfaceMethod kInterfaceMethods[] = {
    {"Command", "string get_Name() const"},
    {"Command", "void Execute(const BML::ModContext &in, const BML::CommandEvent &in)"},
    {"Timer", "bool Tick(const BML::ModContext &in, const BML::TimerEvent &in)"},
    {"DataShareRequest", "string get_Key() const"},
    {"DataShareRequest", "int get_Type() const"},
    {"DataShareRequest", "void Receive(const BML::ModContext &in, const BML::DataShareEvent &in)"},
};

struct ScriptProperty {
    const char *Owner;
    const char *Declaration;
    int Offset;
};

static const ScriptProperty kProperties[] = {
    {"VxRect", "float Left", asOFFSET(BMLAS_VxRect, Left)},
    {"VxRect", "float Top", asOFFSET(BMLAS_VxRect, Top)},
    {"VxRect", "float Right", asOFFSET(BMLAS_VxRect, Right)},
    {"VxRect", "float Bottom", asOFFSET(BMLAS_VxRect, Bottom)},
    {"Vec2", "float x", asOFFSET(BMLAS_Vec2, x)},
    {"Vec2", "float y", asOFFSET(BMLAS_Vec2, y)},
    {"Vec3", "float x", asOFFSET(BMLAS_Vec3, x)},
    {"Vec3", "float y", asOFFSET(BMLAS_Vec3, y)},
    {"Vec3", "float z", asOFFSET(BMLAS_Vec3, z)},
    {"Mat4", "float m00", asOFFSET(BMLAS_Mat4, m00)},
    {"Mat4", "float m01", asOFFSET(BMLAS_Mat4, m01)},
    {"Mat4", "float m02", asOFFSET(BMLAS_Mat4, m02)},
    {"Mat4", "float m03", asOFFSET(BMLAS_Mat4, m03)},
    {"Mat4", "float m10", asOFFSET(BMLAS_Mat4, m10)},
    {"Mat4", "float m11", asOFFSET(BMLAS_Mat4, m11)},
    {"Mat4", "float m12", asOFFSET(BMLAS_Mat4, m12)},
    {"Mat4", "float m13", asOFFSET(BMLAS_Mat4, m13)},
    {"Mat4", "float m20", asOFFSET(BMLAS_Mat4, m20)},
    {"Mat4", "float m21", asOFFSET(BMLAS_Mat4, m21)},
    {"Mat4", "float m22", asOFFSET(BMLAS_Mat4, m22)},
    {"Mat4", "float m23", asOFFSET(BMLAS_Mat4, m23)},
    {"Mat4", "float m30", asOFFSET(BMLAS_Mat4, m30)},
    {"Mat4", "float m31", asOFFSET(BMLAS_Mat4, m31)},
    {"Mat4", "float m32", asOFFSET(BMLAS_Mat4, m32)},
    {"Mat4", "float m33", asOFFSET(BMLAS_Mat4, m33)},
    {"PhysicalizeDefinition", "bool Fixed", asOFFSET(BMLAS_PhysicalizeDefinition, Fixed)},
    {"PhysicalizeDefinition", "float Friction", asOFFSET(BMLAS_PhysicalizeDefinition, Friction)},
    {"PhysicalizeDefinition", "float Elasticity", asOFFSET(BMLAS_PhysicalizeDefinition, Elasticity)},
    {"PhysicalizeDefinition", "float Mass", asOFFSET(BMLAS_PhysicalizeDefinition, Mass)},
    {"PhysicalizeDefinition", "bool StartFrozen", asOFFSET(BMLAS_PhysicalizeDefinition, StartFrozen)},
    {"PhysicalizeDefinition", "bool EnableCollision", asOFFSET(BMLAS_PhysicalizeDefinition, EnableCollision)},
    {"PhysicalizeDefinition", "bool CalcMassCenter", asOFFSET(BMLAS_PhysicalizeDefinition, CalcMassCenter)},
    {"PhysicalizeDefinition", "float LinearDamp", asOFFSET(BMLAS_PhysicalizeDefinition, LinearDamp)},
    {"PhysicalizeDefinition", "float RotDamp", asOFFSET(BMLAS_PhysicalizeDefinition, RotDamp)},
    {"PhysicalizeDefinition", "VxVector MassCenter", asOFFSET(BMLAS_PhysicalizeDefinition, MassCenter)},
    {"ObjectLoadOptions", "bool Rename", asOFFSET(BMLAS_ObjectLoadOptions, Rename)},
    {"ObjectLoadOptions", "int FilterClass", asOFFSET(BMLAS_ObjectLoadOptions, FilterClass)},
    {"ObjectLoadOptions", "bool AddToScene", asOFFSET(BMLAS_ObjectLoadOptions, AddToScene)},
    {"ObjectLoadOptions", "bool ReuseMeshes", asOFFSET(BMLAS_ObjectLoadOptions, ReuseMeshes)},
    {"ObjectLoadOptions", "bool ReuseMaterials", asOFFSET(BMLAS_ObjectLoadOptions, ReuseMaterials)},
    {"ObjectLoadOptions", "bool Dynamic", asOFFSET(BMLAS_ObjectLoadOptions, Dynamic)},
    {"Text2DDefinition", "FontType Font", asOFFSET(BMLAS_Text2DDefinition, Font)},
    {"Text2DDefinition", "int Align", asOFFSET(BMLAS_Text2DDefinition, Align)},
    {"Text2DDefinition", "VxRect Margin", asOFFSET(BMLAS_Text2DDefinition, Margin)},
    {"Text2DDefinition", "Vx2DVector Offset", asOFFSET(BMLAS_Text2DDefinition, Offset)},
    {"Text2DDefinition", "Vx2DVector ParagraphIndent", asOFFSET(BMLAS_Text2DDefinition, ParagraphIndent)},
    {"Text2DDefinition", "float CaretSize", asOFFSET(BMLAS_Text2DDefinition, CaretSize)},
    {"Text2DDefinition", "int Flags", asOFFSET(BMLAS_Text2DDefinition, Flags)},
    {"BallTypeDefinition", "float Friction", asOFFSET(BMLAS_BallTypeDefinition, Friction)},
    {"BallTypeDefinition", "float Elasticity", asOFFSET(BMLAS_BallTypeDefinition, Elasticity)},
    {"BallTypeDefinition", "float Mass", asOFFSET(BMLAS_BallTypeDefinition, Mass)},
    {"BallTypeDefinition", "float LinearDamp", asOFFSET(BMLAS_BallTypeDefinition, LinearDamp)},
    {"BallTypeDefinition", "float RotDamp", asOFFSET(BMLAS_BallTypeDefinition, RotDamp)},
    {"BallTypeDefinition", "float Force", asOFFSET(BMLAS_BallTypeDefinition, Force)},
    {"BallTypeDefinition", "float Radius", asOFFSET(BMLAS_BallTypeDefinition, Radius)},
    {"FloorTypeDefinition", "float Friction", asOFFSET(BMLAS_FloorTypeDefinition, Friction)},
    {"FloorTypeDefinition", "float Elasticity", asOFFSET(BMLAS_FloorTypeDefinition, Elasticity)},
    {"FloorTypeDefinition", "float Mass", asOFFSET(BMLAS_FloorTypeDefinition, Mass)},
    {"FloorTypeDefinition", "bool EnableCollision", asOFFSET(BMLAS_FloorTypeDefinition, EnableCollision)},
    {"ModuleBallDefinition", "bool Fixed", asOFFSET(BMLAS_ModuleBallDefinition, Fixed)},
    {"ModuleBallDefinition", "float Friction", asOFFSET(BMLAS_ModuleBallDefinition, Friction)},
    {"ModuleBallDefinition", "float Elasticity", asOFFSET(BMLAS_ModuleBallDefinition, Elasticity)},
    {"ModuleBallDefinition", "float Mass", asOFFSET(BMLAS_ModuleBallDefinition, Mass)},
    {"ModuleBallDefinition", "bool StartFrozen", asOFFSET(BMLAS_ModuleBallDefinition, StartFrozen)},
    {"ModuleBallDefinition", "bool EnableCollision", asOFFSET(BMLAS_ModuleBallDefinition, EnableCollision)},
    {"ModuleBallDefinition", "bool CalcMassCenter", asOFFSET(BMLAS_ModuleBallDefinition, CalcMassCenter)},
    {"ModuleBallDefinition", "float LinearDamp", asOFFSET(BMLAS_ModuleBallDefinition, LinearDamp)},
    {"ModuleBallDefinition", "float RotDamp", asOFFSET(BMLAS_ModuleBallDefinition, RotDamp)},
    {"ModuleBallDefinition", "float Radius", asOFFSET(BMLAS_ModuleBallDefinition, Radius)},
    {"ModuleConvexDefinition", "bool Fixed", asOFFSET(BMLAS_ModuleConvexDefinition, Fixed)},
    {"ModuleConvexDefinition", "float Friction", asOFFSET(BMLAS_ModuleConvexDefinition, Friction)},
    {"ModuleConvexDefinition", "float Elasticity", asOFFSET(BMLAS_ModuleConvexDefinition, Elasticity)},
    {"ModuleConvexDefinition", "float Mass", asOFFSET(BMLAS_ModuleConvexDefinition, Mass)},
    {"ModuleConvexDefinition", "bool StartFrozen", asOFFSET(BMLAS_ModuleConvexDefinition, StartFrozen)},
    {"ModuleConvexDefinition", "bool EnableCollision", asOFFSET(BMLAS_ModuleConvexDefinition, EnableCollision)},
    {"ModuleConvexDefinition", "bool CalcMassCenter", asOFFSET(BMLAS_ModuleConvexDefinition, CalcMassCenter)},
    {"ModuleConvexDefinition", "float LinearDamp", asOFFSET(BMLAS_ModuleConvexDefinition, LinearDamp)},
    {"ModuleConvexDefinition", "float RotDamp", asOFFSET(BMLAS_ModuleConvexDefinition, RotDamp)},
    {"CommandDefinition", "bool Cheat", asOFFSET(BMLAS_CommandDefinition, Cheat)},
    {"CommandDefinition", "bool Hidden", asOFFSET(BMLAS_CommandDefinition, Hidden)},
    {"CommandDefinition", "bool Enabled", asOFFSET(BMLAS_CommandDefinition, Enabled)},
    {"MenuPageDefinition", "bool ShowInDetails", asOFFSET(BMLAS_MenuPageDefinition, ShowInDetails)},
};

#define BML_AS_STRING_FIELD_PROPERTY(scriptType, cppType, field) \
    {scriptType, "string get_" #field "() const", BML_AS_STRING_FIELD_GETTER(cppType, field)}, \
    {scriptType, "void set_" #field "(const string &in value)", BML_AS_STRING_FIELD_SETTER(cppType, field)}

struct StringAccessor {
    const char *Owner;
    const char *Declaration;
    asSFuncPtr Function;
};

static const StringAccessor kStringFields[] = {
    BML_AS_STRING_FIELD_PROPERTY("PhysicalizeDefinition", BMLAS_PhysicalizeDefinition, CollisionGroup),
    BML_AS_STRING_FIELD_PROPERTY("PhysicalizeDefinition", BMLAS_PhysicalizeDefinition, CollisionSurface),
    BML_AS_STRING_FIELD_PROPERTY("ObjectLoadOptions", BMLAS_ObjectLoadOptions, File),
    BML_AS_STRING_FIELD_PROPERTY("ObjectLoadOptions", BMLAS_ObjectLoadOptions, MasterName),
    BML_AS_STRING_FIELD_PROPERTY("Text2DDefinition", BMLAS_Text2DDefinition, Text),
    BML_AS_STRING_FIELD_PROPERTY("BallTypeDefinition", BMLAS_BallTypeDefinition, BallFile),
    BML_AS_STRING_FIELD_PROPERTY("BallTypeDefinition", BMLAS_BallTypeDefinition, BallId),
    BML_AS_STRING_FIELD_PROPERTY("BallTypeDefinition", BMLAS_BallTypeDefinition, BallName),
    BML_AS_STRING_FIELD_PROPERTY("BallTypeDefinition", BMLAS_BallTypeDefinition, ObjectName),
    BML_AS_STRING_FIELD_PROPERTY("BallTypeDefinition", BMLAS_BallTypeDefinition, CollisionGroup),
    BML_AS_STRING_FIELD_PROPERTY("FloorTypeDefinition", BMLAS_FloorTypeDefinition, Name),
    BML_AS_STRING_FIELD_PROPERTY("FloorTypeDefinition", BMLAS_FloorTypeDefinition, CollisionGroup),
    BML_AS_STRING_FIELD_PROPERTY("ModuleBallDefinition", BMLAS_ModuleBallDefinition, Name),
    BML_AS_STRING_FIELD_PROPERTY("ModuleBallDefinition", BMLAS_ModuleBallDefinition, CollisionGroup),
    BML_AS_STRING_FIELD_PROPERTY("ModuleConvexDefinition", BMLAS_ModuleConvexDefinition, Name),
    BML_AS_STRING_FIELD_PROPERTY("ModuleConvexDefinition", BMLAS_ModuleConvexDefinition, CollisionGroup),
    BML_AS_STRING_FIELD_PROPERTY("TrafoDefinition", BMLAS_TrafoDefinition, Name),
    BML_AS_STRING_FIELD_PROPERTY("ModuleDefinition", BMLAS_ModuleDefinition, Name),
    BML_AS_STRING_FIELD_PROPERTY("CommandDefinition", BMLAS_CommandDefinition, Name),
    BML_AS_STRING_FIELD_PROPERTY("CommandDefinition", BMLAS_CommandDefinition, Alias),
    BML_AS_STRING_FIELD_PROPERTY("CommandDefinition", BMLAS_CommandDefinition, Description),
    BML_AS_STRING_FIELD_PROPERTY("CommandDefinition", BMLAS_CommandDefinition, Usage),
    BML_AS_STRING_FIELD_PROPERTY("CommandDefinition", BMLAS_CommandDefinition, Category),
    BML_AS_STRING_FIELD_PROPERTY("MenuPageDefinition", BMLAS_MenuPageDefinition, Id),
    BML_AS_STRING_FIELD_PROPERTY("MenuPageDefinition", BMLAS_MenuPageDefinition, Label),
    BML_AS_STRING_FIELD_PROPERTY("MenuPageDefinition", BMLAS_MenuPageDefinition, Description),
};

#undef BML_AS_STRING_FIELD_PROPERTY
