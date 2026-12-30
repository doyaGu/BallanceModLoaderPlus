#include "Loader/ModContext.h"
#include "ScriptBehaviorSupport.h"
#include <BML/Behavior.hpp>
#include <BML/BB/Logics.hpp>
#include <BML/BB/Physics.hpp>
#include <BML/BB/Messages.hpp>
#include <BML/BB/Objects.hpp>
#include <algorithm>

namespace BML::BehaviorBindings {
using namespace ScriptBehaviorSupport;
using ScriptBehaviorSupport::Bindings::PublishResult;
using Editing = Handle<Edit>;
using Installed = Handle<Patch>;
using Scene = Handle<Script>;
using LiveInstance = Handle<Instance>;
using Frame = Handle<HookContext *>;
using FloatBehavior = TypedBehavior<float>;
using VoidBehavior = TypedBehavior<void>;

template <class T> T &Live(Handle<T> *h) {
    if (!h || !h->Active())
        throw std::runtime_error("Expired Behavior handle");
    return h->value;
}

Registrations &Registry(Owner id) {
    auto *mod = Current(id);
    if (!mod)
        throw std::runtime_error("Missing Behavior caller");
    return *mod->Behaviors().Bindings();
}

std::shared_ptr<Delegate> Capture(Fn *fn) {
    auto owner = ScriptExecutionOwner();
    auto &v = Registry(owner).callbacks;
    auto result = std::make_shared<Delegate>(owner, fn);
    if (v.size() == v.capacity())
        std::erase_if(v, [](auto &w) { return w.expired(); });
    v.emplace_back(result);
    return result;
}

struct Service {
    Owner issuer{};
    std::optional<Ref> owner;

    BehaviorService Get() const {
        if (!Current(issuer))
            return Context(BML_ModContextHandle{}).Behavior();
        auto service = Context(issuer).Behavior();
        return owner ? service.WithOwner(*owner) : service;
    }
};

template <class T> bool Element(asIScriptEngine *e, const char *name) {
    return e->RegisterObjectType(name, sizeof(T), asOBJ_VALUE | asGetTypeTraits<T>()) >= 0;
}

template <class T>
void Methods(ScriptRegistrationContext &r, const char *name, asGENFUNC_t init = nullptr) {
    if (Bindings::RegisterValueMethods<T>(r, name, init) < 0)
        throw std::runtime_error(name);
}

template <class T, auto Init> void Constructible(ScriptRegistrationContext &r, const char *name) {
    if (Bindings::RegisterValueType<T>(r, name) < 0)
        throw std::runtime_error(name);
    auto init = +[](asIScriptGeneric *g) {
        InvokeGenericBinding("Behavior constructor", [&] { new (GenericObject(g)) T(Init()); });
    };
    Methods<T>(r, name, init);
}

void Check(ScriptRegistrationContext &r, int code, const char *name) {
    if (!r.Check(code, name))
        throw std::runtime_error(name);
}

void Types(ScriptRegistrationContext &r) {
    auto *e = r.Engine();

    ScriptBehaviorSupport::Value<BML::Value>(r, "Value");
    ScriptBehaviorSupport::Value<Guid>(r, "Guid");
    ScriptBehaviorSupport::Value<Service>(r, "BehaviorService");
    ScriptBehaviorSupport::Value<Behavior>(r, "Behavior");
    Constructible<Block, [] { return Block(Guid{}); }>(r, "Block");
    Constructible<Graph, [] { return Graph(""); }>(r, "Graph");
    Constructible<FloatBehavior, [] { return Block(Guid{}).Returns<float>(0); }>(r,
                                                                                 "FloatBehavior");
    Constructible<VoidBehavior, [] { return Block(Guid{}).Returns<void>(); }>(r, "VoidBehavior");
    Constructible<OutputView, [] { return OutputView(false); }>(r, "OutputView");
    ScriptBehaviorSupport::Value<Outputs>(r, "Outputs");
    ScriptBehaviorSupport::Value<GraphSnapshot>(r, "GraphSnapshot");
    ScriptBehaviorSupport::Value<NodeRef>(r, "NodeRef");
    ScriptBehaviorSupport::Value<PortRef>(r, "PortRef");
    ScriptBehaviorSupport::Value<PortView>(r, "PortView");
    ScriptBehaviorSupport::Value<Port>(r, "Port");
    ScriptBehaviorSupport::Value<SignalRef>(r, "SignalRef");
    ScriptBehaviorSupport::Value<InputRef>(r, "InputRef");
    ScriptBehaviorSupport::Value<OutputRef>(r, "OutputRef");
    ScriptBehaviorSupport::Value<LocalRef>(r, "LocalRef");
    ScriptBehaviorSupport::Value<TargetRef>(r, "TargetRef");
    ScriptBehaviorSupport::Value<InstanceRef>(r, "InstanceRef");
    ScriptBehaviorSupport::Value<Text2DOptions>(r, "Text2DOptions");
    Methods<Node>(r, "Node");
    Methods<Link>(r, "Link");
    Methods<NodeView>(r, "NodeView");
    Methods<LinkView>(r, "LinkView");
    if (Bindings::RegisterRefMethods<Editing>(r, "Edit") < 0)
        throw std::runtime_error("Edit");
    Reference<Installed>(r, "Patch");
    Reference<Frame>(r, "HookContext");
    Reference<Scene>(r, "Script");
    Reference<LiveInstance>(r, "Instance");
    Reference<Handle<Task>>(r, "Task");
    Reference<Handle<TypedTask<float>>>(r, "FloatTask");
    Reference<Handle<TypedTask<void>>>(r, "VoidTask");
    Enum(r, "OwnerPolicy", {"Optional", "Target", "Required"});
    Enum(r, "Access", {"Private", "ReadOnly", "ReadWrite"});
    Enum(r, "View", {"Logical", "Physical"});
    Enum(r, "Activation", {"Default", "InputOnly", "WithParent"});
    Enum(r, "FlowMode", {"Normal", "AllowCycle"});
    Enum(r, "TaskState", {"Running", "Succeeded", "Failed", "Cancelled"});
    Methods<Ref>(r, "ObjectRef");
    Reference<ScriptEventHandle>(r, "EventHandle");
    Enum(r, "FloatResult", {"Float"});
    for (auto d :
         {"int FloatExtractor(const Outputs &in,float &out)",
          "void HookCallback(const ModContext &in,HookContext@)", "void Observer(const Outputs &in)",
          "void TaskObserver(const Task@,const Outputs &in)",
          "void TaskSubscriptionObserver(const Task@,const Outputs &in,EventHandle@)",
          "void InstanceObserver(InstanceRef,const Outputs &in)",
          "void InstanceSubscriptionObserver(InstanceRef,const Outputs &in,EventHandle@)"})
        Check(r, e->RegisterFuncdef(d), d);
}

template <class T>
void Field(ScriptRegistrationContext &r, const char *type, const char *decl, size_t offset) {
    Check(r, r.Engine()->RegisterObjectProperty(type, decl, static_cast<int>(offset)), decl);
}

template <class F> void Keys(F fn) {
    fn.template operator()<uint32_t>("uint");
    fn.template operator()<S>("const string &in");
}

template <class F> void Values(F fn) {
    fn.template operator()<int>("int", "int");
    fn.template operator()<bool>("bool", "bool");
    fn.template operator()<float>("float", "float");
    fn.template operator()<std::string>("string", "const string &in");
    fn.template operator()<BML_Vec2>("Vec2", "const Vec2 &in");
    fn.template operator()<BML_Rect>("VxRect", "const VxRect &in");
    fn.template operator()<BML_Vec3>("Vec3", "const Vec3 &in");
    fn.template operator()<Ref>("ObjectRef", "const ObjectRef &in");
}

// Representations accepted by explicit GUID reads on ports and snapshots.
template <class F> void TaggedValues(F fn) {
    fn.template operator()<int>("int", "int");
    fn.template operator()<uint32_t>("uint", "uint");
    fn.template operator()<float>("float", "float");
    fn.template operator()<std::string>("string", "const string &in");
    fn.template operator()<Ref>("ObjectRef", "const ObjectRef &in");
}

template <class F> void Inputs(F fn) {
    Values(fn);
    fn.template operator()<BML::Value>("Value", "const Value &in");
}

template <class T> BML::Value Tagged(const Guid &g, T v) {
    return BML::Value::As(g, v);
}

int PublishObjects(Result<std::vector<Ref>> result, void *&out) {
    out = result ? Array(ScriptExecutionOwner(), "array<BML::ObjectRef>", *result) : nullptr;
    return result.Code();
}

template <class B> void Erase(Bind b) {
    b("Behavior opImplConv() const", [](B *v) -> Behavior { return *v; });
}

template <class B> void Builder(Bind b) {
    Erase<B>(b);
    b(std::string(b.name) + " &OwnerPolicy(OwnerPolicy p)",
      [](B *v, OwnerPolicy p) -> B & { return v->OwnerPolicy(p); });
    b("VoidBehavior Returns() const", [](B *v) { return v->template Returns<void>(); });
    b("FloatBehavior Returns(FloatExtractor@+ fn) const", [](B *v, Fn *fn) {
        return v->Returns([d = Capture(fn)](const Outputs &o) {
            float value{};
            int rc = d->Invoke([&](auto &vm, auto &) {
                return vm.SetArgObject(0, const_cast<Outputs *>(&o)) >= 0 &&
                       vm.SetArgAddress(1, &value) >= 0;
            });
            return rc ? Result<float>::Failure(rc) : Result<float>::Success(value);
        });
    });
    Keys([&]<class K>(S key) {
        b(std::string(b.name) + " &Entry(" + key + ")",
          [](B *v, K k) -> B & { return v->Entry(k); });
        b("FloatBehavior Returns(" + key + ", FloatResult) const",
          [](B *v, K k, int) { return v->template Returns<float>(k); });
    });
}

template <class K, class T> void BlockValue(Bind b, S key, S arg) {
    using A = std::conditional_t<std::is_arithmetic_v<T>, T, const T &>;
    b("Block &Pin(" + key + "," + arg + ")",
      [](Block *v, K k, A a) -> Block & { return v->Pin(k, a); });
    b("Block &Local(" + key + "," + arg + ")",
      [](Block *v, K k, A a) -> Block & { return v->Local(k, a); });
    b("Block &Setting(" + key + "," + arg + ")",
      [](Block *v, K k, A a) -> Block & { return v->Setting(k, a); });
}

template <class K, class T> void ReadOutput(Bind o, S key, S type) {
    o("int Get(" + key + "," + type + " &out) const",
      [](Outputs *v, K k, T &out) { return PublishResult(v->Get<T>(k), out); });
}

template <class K, class T> void ReadTaggedOutput(Bind o, S key, S type) {
    o("int Get(" + key + ",const Guid &in," + type + " &out) const",
      [](Outputs *v, K k, const Guid &tag, T &out) {
          return PublishResult(v->Get<T>(k, tag), out);
      });
}

void Descriptions(ScriptRegistrationContext &r) {
    auto *e = r.Engine();
    Field<Guid>(r, "Guid", "uint d1", offsetof(Guid, Data1));
    Field<Guid>(r, "Guid", "uint d2", offsetof(Guid, Data2));
    auto ctor = [&](const char *name, const char *decl, asGENFUNC_t fn) {
        Check(r,
              e->RegisterObjectBehaviour(name, asBEHAVE_CONSTRUCT, decl, asFUNCTION(fn),
                                         asCALL_GENERIC),
              decl);
    };
    ctor("Guid", "void f(uint,uint)", [](asIScriptGeneric *g) {
        new (GenericObject(g)) Guid{g->GetArgDWord(0), g->GetArgDWord(1)};
    });
    ctor("Block", "void f(const Guid &in)", [](asIScriptGeneric *g) {
        InvokeGenericBinding("Block", [&] {
            new (GenericObject(g)) Block(*static_cast<Guid *>(g->GetArgAddress(0)));
        });
    });
    ctor("Graph", "void f(const string &in)", [](asIScriptGeneric *g) {
        InvokeGenericBinding("Graph", [&] {
            bool ok = true;
            GenericArg<S> name(g, 0, ok);
            if (!ok)
                throw std::runtime_error("Invalid graph name");
            new (GenericObject(g)) Graph(name.Get());
        });
    });
    Bind b{r, "Block"}, o{r, "Outputs"};
    Builder<Block>(b);
    Builder<Graph>({r, "Graph"});
    Erase<FloatBehavior>({r, "FloatBehavior"});
    Erase<VoidBehavior>({r, "VoidBehavior"});
    b("Block &Target(const ObjectRef &in obj)",
      [](Block *v, const Ref &ref) -> Block & { return v->Target(ref); });
    b("Block &Refresh()", [](Block *v) -> Block & { return v->Refresh(); });
    Bind{r, "OutputView"}("bool IsActive() const", [](OutputView *v) { return v->IsActive(); });
    Keys([&]<class K>(S key) {
        o("bool IsActive(" + key + ") const", [](Outputs *v, K k) { return v->IsActive(k); });
        o("int Out(" + key + ",OutputView &out) const",
          [](Outputs *v, K k, OutputView &out) { return PublishResult(v->Out(k), out); });
        o("int Get(" + key + ",array<ObjectRef>@ &out) const", [](Outputs *v, K k, void *&out) {
            return PublishObjects(v->Get<std::vector<Ref>>(k), out);
        });
        Inputs([&]<class T>(S, S arg) { BlockValue<K, T>(b, key, arg); });
        Values([&]<class T>(S type, S) { ReadOutput<K, T>(o, key, type); });
        TaggedValues([&]<class T>(S type, S) { ReadTaggedOutput<K, T>(o, key, type); });
    });
    {
        ScopedScriptNamespace ns(e, "BML::Type");
        Check(r, ns.Status(), "BML::Type");
        static const struct {
            const char *decl;
            Guid guid;
        } types[] = {
            {"const BML::Guid Float", BML_BehaviorFloatType()},
            {"const BML::Guid Int", BML_BehaviorIntType()},
            {"const BML::Guid Bool", BML_BehaviorBoolType()},
            {"const BML::Guid Object", BML_BehaviorObjectType()},
            {"const BML::Guid ObjectArray", BML_BehaviorObjectArrayType()},
            {"const BML::Guid String", BML_BehaviorStringType()},
            {"const BML::Guid ClassId", BML_BehaviorClassIdType()},
            {"const BML::Guid Message", BML_BehaviorMessageType()},
            {"const BML::Guid Key", BML_BehaviorKeyType()},
            {"const BML::Guid Entity", BML_BehaviorEntityType()},
            {"const BML::Guid Attribute", BML_BehaviorAttributeType()},
            {"const BML::Guid Time", BML_BehaviorTimeType()},
            {"const BML::Guid Font", BML_BehaviorFontType()},
            {"const BML::Guid Alignment", BML_BehaviorAlignmentType()},
            {"const BML::Guid TextFlags", BML_BehaviorTextFlagsType()},
            {"const BML::Guid Angle", BML_BehaviorAngleType()},
            {"const BML::Guid Percentage", BML_BehaviorPercentageType()},
            {"const BML::Guid Rect", BML_BehaviorRectType()},
            {"const BML::Guid Vec2", BML_BehaviorVec2Type()},
            {"const BML::Guid Vec3", BML_BehaviorVec3Type()},
        };
        for (const auto &t : types)
            Check(r, e->RegisterGlobalProperty(t.decl, const_cast<Guid *>(&t.guid)), t.decl);
    }
    {
        ScopedScriptNamespace ns(e, "BML::Value");
        Check(r, ns.Status(), "BML::Value");
        auto factory = [&]<class T>(S, S arg) {
            using A = std::conditional_t<std::is_arithmetic_v<T>, T, const T &>;
            auto decl = "BML::Value As(const BML::Guid &in," + arg + ")";
            Check(r,
                  e->RegisterGlobalFunction(decl.c_str(), BML_AS_GENERIC_FUNCTION(&Tagged<A>),
                                            asCALL_GENERIC),
                  decl.c_str());
        };
        Values(factory);
        factory.template operator()<uint32_t>("uint", "uint");
    }
    ScopedScriptNamespace ns(e, "BML::BB");
    Check(r, ns.Status(), "BML::BB");
    Check(r,
          e->RegisterGlobalFunction("BML::FloatBehavior PerSecond(float rate)",
                                    BML_AS_GENERIC_FUNCTION(&BB::PerSecond), asCALL_GENERIC),
          "PerSecond");
}

static Owner Caller(ScriptModContextView *ctx) {
    auto *mod = ScriptModRuntime::GetCurrentScriptMod();
    return mod && mod->BorrowContextView() == ctx ? mod->Behaviors().Handle() : 0;
}

void ServiceMethods(ScriptRegistrationContext &r) {
    Bind context{r, "ModContext"};
    context("BehaviorService Behavior() const",
            [](ScriptModContextView *ctx) { return Service{Caller(ctx)}; });
    context("ObjectRef Reference(CKObject@ obj) const", [](ScriptModContextView *ctx, CKObject *obj) {
        auto *mod = Current(Caller(ctx));
        return mod ? mod->GetModContext()->ObjectRefs().Issue(obj) : Ref{};
    });
    context("int Reference(uint id, ObjectRef &out) const",
            [](ScriptModContextView *ctx, uint32_t id, Ref &out) {
                return PublishResult(Context(Caller(ctx)).Reference(id), out);
            });
    context("int Resolve(const ObjectRef &in, uint &out) const",
            [](ScriptModContextView *ctx, const Ref &ref, uint32_t &out) {
                return PublishResult(Context(Caller(ctx)).Resolve(ref), out);
            });
    Bind{r, "LoadScriptEvent"}("ObjectRef get_Script() const property",
        [](ScriptLoadScriptEventView *event) { return event->ScriptRef(); });
    Bind object{r, "ObjectRef"};
    object("uint get_Domain() const", [](Ref *v) { return v->Domain; });
    object("uint get_Slot() const", [](Ref *v) { return v->Slot; });
    object("uint get_Generation() const", [](Ref *v) { return v->Generation; });
    object("bool get_IsNull() const", [](Ref *v) { return !v->Domain; });
    object("bool IsValid() const", [](Ref *v) {
        return Context(ScriptExecutionOwner()).Resolve(*v).HasValue();
    });
    Bind{r, "EventHandle"}("bool IsValid() const", [](ScriptEventHandle *h) {
        return h->Active() && h->value.IsValid();
    });
    Bind{r, "EventHandle"}("int Cancel()", [](ScriptEventHandle *h) -> int {
        return h->Active() ? h->value.Cancel().Code() : BML_ERROR_INVALID_HANDLE;
    });
    Bind b{r, "BehaviorService"};
    b("BehaviorService WithOwner(const ObjectRef &in) const",
      [](Service *s, const Ref &ref) { return Service{s->issuer, ref}; });
    b("int Validate(const Behavior &in) const",
      [](Service *s, const Behavior &v) { return s->Get().Validate(v).Code(); });
    b("int Call(const Behavior &in, Outputs &out) const",
      [](Service *s, const Behavior &v, Outputs &out) {
          return PublishResult(s->Get().Call(v), out);
      });
    b("int Call(const FloatBehavior &in,float &out) const",
      [](Service *s, const FloatBehavior &v, float &out) {
          return PublishResult(s->Get().Call(v), out);
      });
    b("int Call(const VoidBehavior &in) const",
      [](Service *s, const VoidBehavior &v) { return s->Get().Call(v).Code(); });
    b("int Spawn(const Behavior &in, Instance@ &out) const",
      [](Service *s, const Behavior &v, LiveInstance *&out) {
          return Publish(s->Get().Spawn(v), s->issuer, out);
      });
    b("int CreateScript(const Graph &in, Script@ &out,int priority=0) const",
      [](Service *s, const Graph &v, Scene *&out, int priority) {
          return Publish(s->Get().CreateScript(v, priority), s->issuer, out);
      });
    b("int Inspect(const ObjectRef &in,GraphSnapshot &out, View mode=BML::Logical) const",
      [](Service *s, const Ref &ref, GraphSnapshot &out, View mode) {
          return PublishResult(s->Get().Inspect(ref, mode), out);
      });
}

#include "AngelScript/Behavior/Execution.inl"
#include "AngelScript/Behavior/Graphs.inl"
#include "AngelScript/Behavior/Factories.inl"
} // namespace BML::BehaviorBindings

namespace BML {
bool RegisterBehaviorSnapshots(asIScriptEngine *e) {
    ScriptBehaviorSupport::ScopedScriptNamespace ns(e, "BML");
    return ns.Status() >= 0 && BehaviorBindings::Element<BML_ObjectRef>(e, "ObjectRef") && BehaviorBindings::Element<Node>(e, "Node") &&
           BehaviorBindings::Element<Link>(e, "Link") && BehaviorBindings::Element<NodeView>(e, "NodeView") &&
           BehaviorBindings::Element<LinkView>(e, "LinkView") && e->RegisterObjectType("Edit", 0, asOBJ_REF) >= 0;
}

int RegisterScriptBehavior(asIScriptEngine *engine, const char **errorMessage) {
    using namespace BehaviorBindings;
    ScriptRegistrationContext r{engine, errorMessage};
    try {
        ScopedScriptNamespace ns(engine, "BML");
        Check(r, ns.Status(), "BML");
        Types(r);
        FactoryTypes(r);
        Descriptions(r);
        ServiceMethods(r);
        Execution(r);
        Factories(r);
        Graphs(r);
        return asSUCCESS;
    } catch (const std::exception &e) {
        return r.Fail(e.what());
    }
}

ScriptBehaviorService::ScriptBehaviorService() = default;
ScriptBehaviorService::~ScriptBehaviorService() = default;

bool ScriptBehaviorService::Bind(ModContext *context, ScriptMod *owner) {
    Release();
    if (m_State)
        return false;
    auto id = context ? context->BehaviorOwner(owner) : 0;
    if (!id)
        return false;
    m_State = std::make_unique<ScriptBehaviorSupport::Registrations>(id, owner);
    return true;
}

uint64_t ScriptBehaviorService::Handle() const {
    return m_State ? m_State->issuer : 0;
}

void ScriptBehaviorService::Release(ScriptDiagnostic *diagnostic) {
    if (!m_State)
        return;
    auto *mod = m_State->mod;
    if (!mod->GetModContext()->RetireBehaviorOwner(mod)) {
        if (diagnostic)
            *diagnostic = MakeScriptDiagnostic(ScriptDiagnosticPhase::Runtime,
                                               "Cannot retire Behavior resources.");
        return;
    }
    m_State.reset();
}
} // namespace BML
