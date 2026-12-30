struct BMLAS_BallTypeDefinition {
    std::string BallFile;
    std::string BallId;
    std::string BallName;
    std::string ObjectName;
    float Friction = 0.0f;
    float Elasticity = 0.0f;
    float Mass = 0.0f;
    std::string CollisionGroup;
    float LinearDamp = 0.0f;
    float RotDamp = 0.0f;
    float Force = 0.0f;
    float Radius = 0.0f;
};

struct BMLAS_FloorTypeDefinition {
    std::string Name;
    float Friction = 0.0f;
    float Elasticity = 0.0f;
    float Mass = 0.0f;
    std::string CollisionGroup;
    bool EnableCollision = true;
};

struct BMLAS_ModuleBallDefinition {
    std::string Name;
    bool Fixed = false;
    float Friction = 0.0f;
    float Elasticity = 0.0f;
    float Mass = 0.0f;
    std::string CollisionGroup;
    bool StartFrozen = false;
    bool EnableCollision = true;
    bool CalcMassCenter = false;
    float LinearDamp = 0.0f;
    float RotDamp = 0.0f;
    float Radius = 0.0f;
};

struct BMLAS_ModuleConvexDefinition {
    std::string Name;
    bool Fixed = false;
    float Friction = 0.0f;
    float Elasticity = 0.0f;
    float Mass = 0.0f;
    std::string CollisionGroup;
    bool StartFrozen = false;
    bool EnableCollision = true;
    bool CalcMassCenter = false;
    float LinearDamp = 0.0f;
    float RotDamp = 0.0f;
};

struct BMLAS_TrafoDefinition {
    std::string Name;
};

struct BMLAS_ModuleDefinition {
    std::string Name;
};

static bool BMLAS_ContextRegisterBallType(const BML::ScriptModContextView *view,
                                          const BMLAS_BallTypeDefinition &definition) {
    return view && view->RegisterBallType(definition.BallFile, definition.BallId, definition.BallName,
                                          definition.ObjectName, definition.Friction, definition.Elasticity,
                                          definition.Mass, definition.CollisionGroup, definition.LinearDamp,
                                          definition.RotDamp, definition.Force, definition.Radius);
}

static bool BMLAS_ContextRegisterFloorType(const BML::ScriptModContextView *view,
                                           const BMLAS_FloorTypeDefinition &definition) {
    return view && view->RegisterFloorType(definition.Name, definition.Friction, definition.Elasticity,
                                           definition.Mass, definition.CollisionGroup,
                                           definition.EnableCollision);
}

static bool BMLAS_ContextRegisterModuleBall(const BML::ScriptModContextView *view,
                                            const BMLAS_ModuleBallDefinition &definition) {
    return view && view->RegisterModulBall(definition.Name, definition.Fixed, definition.Friction,
                                           definition.Elasticity, definition.Mass, definition.CollisionGroup,
                                           definition.StartFrozen, definition.EnableCollision,
                                           definition.CalcMassCenter, definition.LinearDamp, definition.RotDamp,
                                           definition.Radius);
}

static bool BMLAS_ContextRegisterModuleConvex(const BML::ScriptModContextView *view,
                                              const BMLAS_ModuleConvexDefinition &definition) {
    return view && view->RegisterModulConvex(definition.Name, definition.Fixed, definition.Friction,
                                             definition.Elasticity, definition.Mass, definition.CollisionGroup,
                                             definition.StartFrozen, definition.EnableCollision,
                                             definition.CalcMassCenter, definition.LinearDamp, definition.RotDamp);
}

static bool BMLAS_ContextRegisterTrafo(const BML::ScriptModContextView *view,
                                       const BMLAS_TrafoDefinition &definition) {
    return view && view->RegisterTrafo(definition.Name);
}

static bool BMLAS_ContextRegisterModule(const BML::ScriptModContextView *view,
                                        const BMLAS_ModuleDefinition &definition) {
    return view && view->RegisterModul(definition.Name);
}
