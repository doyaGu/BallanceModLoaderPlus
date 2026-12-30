using LoadBehavior = TypedBehavior<BB::LoadResult>;

void FactoryTypes(ScriptRegistrationContext &r) {
    ScriptBehaviorSupport::Value<BB::Shape>(r, "Shape");
    ScriptBehaviorSupport::Value<BB::PhysicsOptions>(r, "PhysicsOptions");
    ScriptBehaviorSupport::Value<BB::ForceOptions>(r, "ForceOptions");
    ScriptBehaviorSupport::Value<BB::ImpulseOptions>(r, "ImpulseOptions");
    ScriptBehaviorSupport::Value<BB::LoadOptions>(r, "LoadOptions");
    ScriptBehaviorSupport::Value<BB::LoadResult>(r, "LoadResult");
    Constructible<LoadBehavior, [] { return BB::LoadObject(""); }>(r, "LoadBehavior");
    Reference<Handle<TypedTask<BB::LoadResult>>>(r, "LoadTask");
}

template <auto Member, class T> void StringField(Bind b, S name) {
    b("string get_" + name + "() const property", [](T *o) { return o->*Member; });
    b("void set_" + name + "(const string &in) property", [](T *o, S v) { o->*Member = v; });
}

template <class T> void ForceFields(ScriptRegistrationContext &r, const char *name) {
    Field<T>(r, name, "Vec3 Position", offsetof(T, Position));
    Field<T>(r, name, "Vec3 Direction", offsetof(T, Direction));
    Field<T>(r, name, "ObjectRef PositionReference", offsetof(T, PositionReference));
    Field<T>(r, name, "ObjectRef DirectionReference", offsetof(T, DirectionReference));
    Field<T>(r, name, "float Magnitude", offsetof(T, Magnitude));
}

VoidBehavior Message(S text, const Ref &target) {
    return BB::SendMessage(text, target);
}

VoidBehavior BasicPhysicalize(const Ref &target, BB::Shape shape) {
    return BB::Physicalize(target, shape);
}

LoadBehavior Load(S file) {
    return BB::LoadObject(file);
}

LoadBehavior LoadNamed(S file, S name) {
    return BB::LoadObject(file, name);
}

LoadBehavior LoadConfigured(const BB::LoadOptions &o) {
    return BB::LoadObject(o);
}

void Factories(ScriptRegistrationContext &r) {
    using namespace BB;
    ForceFields<ForceOptions>(r, "ForceOptions");
    ForceFields<ImpulseOptions>(r, "ImpulseOptions");
#define OPTION(T, Decl, Key) Field<T>(r, #T, Decl " " #Key, offsetof(T, Key))
    OPTION(ImpulseOptions, "ObjectRef", Target);
    OPTION(ImpulseOptions, "bool", DirectionAsPoint);
    OPTION(ImpulseOptions, "bool", ConstantForce);
    OPTION(PhysicsOptions, "float", Friction);
    OPTION(PhysicsOptions, "float", Elasticity);
    OPTION(PhysicsOptions, "float", Mass);
    OPTION(PhysicsOptions, "float", LinearDamping);
    OPTION(PhysicsOptions, "float", RotationalDamping);
    OPTION(PhysicsOptions, "bool", Fixed);
    OPTION(PhysicsOptions, "bool", StartFrozen);
    OPTION(PhysicsOptions, "bool", EnableCollision);
    OPTION(PhysicsOptions, "bool", CalculateMassCenter);
    OPTION(PhysicsOptions, "Vec3", MassCenter);
    OPTION(PhysicsOptions, "Vec3", Center);
    OPTION(LoadOptions, "int", FilterClass);
    OPTION(LoadOptions, "bool", AddToScene);
    OPTION(LoadOptions, "bool", ReuseMeshes);
    OPTION(LoadOptions, "bool", ReuseMaterials);
    OPTION(LoadOptions, "bool", Dynamic);
    OPTION(LoadOptions, "bool", Rename);
#undef OPTION
    Bind p{r, "PhysicsOptions"}, l{r, "LoadOptions"};
    StringField<&PhysicsOptions::CollisionGroup, PhysicsOptions>(p, "CollisionGroup");
    StringField<&PhysicsOptions::CollisionSurface, PhysicsOptions>(p, "CollisionSurface");
    StringField<&LoadOptions::File, LoadOptions>(l, "File");
    StringField<&LoadOptions::MasterName, LoadOptions>(l, "MasterName");
    Bind result{r, "LoadResult"};
    result("ObjectRef get_MainObject() const property",
           [](LoadResult *o) { return o->MainObject; });
    result("array<ObjectRef>@ get_Objects() const property", [](LoadResult *o) {
        return Array(ScriptExecutionOwner(), "array<BML::ObjectRef>", o->Objects);
    });
    Erase<LoadBehavior>({r, "LoadBehavior"});
    Bind{r, "BehaviorService"}("int Call(const LoadBehavior &in,LoadResult &out) const",
                               [](Service *s, const LoadBehavior &v, LoadResult &out) {
                                   return PublishResult(s->Get().Call(v), out);
                               });
    Tasks<LoadBehavior, TypedTask<LoadResult>, LoadResult>(r, "Load", "LoadResult");

    auto *e = r.Engine();
    ScopedScriptNamespace ns(e, "BML::BB");
    r.Check(ns.Status(), "BML::BB");
    auto add = [&](const char *decl, asSFuncPtr fn) {
        r.Check(e->RegisterGlobalFunction(decl, fn, asCALL_GENERIC), decl, "BML::BB");
    };
    add("BML::VoidBehavior WakeUp(BML::ObjectRef)", BML_AS_GENERIC_FUNCTION(&BB::WakeUp));
    add("BML::VoidBehavior SendMessage(const string &in,const BML::ObjectRef &in)",
        BML_AS_GENERIC_FUNCTION(&Message));
    add("BML::Shape Sphere(float)", BML_AS_GENERIC_FUNCTION(&BB::Sphere));
    add("BML::Shape Convex(BML::ObjectRef)", BML_AS_GENERIC_FUNCTION(&BB::Convex));
    add("BML::Shape Concave(BML::ObjectRef)", BML_AS_GENERIC_FUNCTION(&BB::Concave));
    add("BML::VoidBehavior Physicalize(const BML::ObjectRef &in,BML::Shape)",
        BML_AS_GENERIC_FUNCTION(&BasicPhysicalize));
    add("BML::VoidBehavior Physicalize(BML::ObjectRef,BML::Shape,const BML::PhysicsOptions &in)",
        BML_AS_GENERIC_FUNCTION(&BB::Physicalize));
    add("BML::VoidBehavior Unphysicalize(BML::ObjectRef)",
        BML_AS_GENERIC_FUNCTION(&BB::Unphysicalize));
    add("BML::VoidBehavior PhysicsImpulse(const BML::ImpulseOptions &in)",
        BML_AS_GENERIC_FUNCTION(&BB::PhysicsImpulse));
    add("BML::VoidBehavior SetForce(BML::ObjectRef,const BML::ForceOptions &in)",
        BML_AS_GENERIC_FUNCTION(&BB::SetForce));
    add("BML::VoidBehavior ClearForce(BML::ObjectRef)", BML_AS_GENERIC_FUNCTION(&BB::ClearForce));
    add("BML::LoadBehavior LoadObject(const string &in)", BML_AS_GENERIC_FUNCTION(&Load));
    add("BML::LoadBehavior LoadObject(const string &in,const string &in)",
        BML_AS_GENERIC_FUNCTION(&LoadNamed));
    add("BML::LoadBehavior LoadObject(const BML::LoadOptions &in)",
        BML_AS_GENERIC_FUNCTION(&LoadConfigured));
}
