#include "Api/ExecuteBBAdapter.h"

#include "Behavior/Detached.h"
#include "Behavior/World.h"
#include "BML/Guids/Interface.h"
#include "BML/Guids/Logics.h"
#include "BML/Guids/Narratives.h"
#include "BML/Guids/physics_RT.h"
#include "Loader/ModContext.h"

namespace BML {
namespace {

// The old API allows null targets and hands the caller a mutable CKBehavior.
// Use the graph runtime's edit primitives so a failed initialization rolls
// back both the new node and all literals created in its parent.
struct LegacyNode {
    const GraphOperations *api;
    GraphOperations::Key key;
    ModContext &host;
    CKBehavior *bb;

    bool Target(CKObject *value) const {
        return Object(bb->GetTargetParameter(), value ? host.ObjectRefs().Issue(value) : BML_ObjectRef{});
    }

    bool Object(CKParameterIn *pin, BML_ObjectRef ref) const {
        return pin && !api->Assign(key, pin, {CKPGUID_OBJECT, &ref, sizeof(ref), true});
    }

    bool ObjectPin(int index, CKObject *value) const {
        return Object(bb->GetInputParameter(index),
                      value ? host.ObjectRefs().Issue(value) : BML_ObjectRef{});
    }

    template <class T> bool Pin(int i, const T &value) const {
        auto *pin = bb->GetInputParameter(i);
        return pin && !api->Assign(key, pin, {pin->GetGUID(), &value, sizeof(value)});
    }

    bool Text(int i, const std::string &text) const {
        auto *pin = bb->GetInputParameter(i);
        return pin && !api->Assign(key, pin, {CKPGUID_STRING, text.c_str(), int(text.size() + 1)});
    }

    template <class T> bool Setting(int i, const T &value) const {
        auto *p = NamedBlocks::FindSetting(bb, i);
        return p && p->SetValue(&value, sizeof(value)) == CK_OK;
    }

    bool Refresh() const { return !api->Refresh(key, bb); }
};

template <class Fn>
CKBehavior *EditNode(CKBehavior *parent, Fn fn, uint64_t *lifetime = nullptr) {
    ModContextLease host;
    if (!parent || !host)
        return nullptr;
    auto *api = GraphRuntime::Api();
    auto owner = host->LoaderContextHandle();
    GraphOperations::Key key{};
    if (!api || api->Open(owner, parent, &key))
        return nullptr;
    CKBehavior *node = nullptr;
    try {
        node = fn(LegacyNode{api, key, *host, nullptr});
    } catch (...) {
        // Do not let an allocation failure escape the legacy ABI.
    }
    if (!lifetime)
        return GraphRuntime::FinishUnmanaged(owner, key, node) ? node : nullptr;
    if (api->Finish(owner, key, node ? BML_OK : BML_ERROR_FAIL))
        return nullptr;
    *lifetime = key;
    return node;
}

template <class Fn>
CKBehavior *Create(CKBehavior *parent, CKGUID guid, Fn configure, uint64_t *lifetime = nullptr) {
    return EditNode(parent, [&](LegacyNode node) {
        node.bb = node.api->Create(node.key, parent, guid);
        return node.bb && configure(node) ? node.bb : nullptr;
    }, lifetime);
}

struct Hook {
    ExecuteBBAdapter::Callback callback;
    void *argument;

    static int BML_CDECL Invoke(void *state, GraphDetail::Execution *frame) {
        auto *self = static_cast<Hook *>(state);
        return Runtime::Guard([&] {
            if (self->callback)
                frame->legacyResult = self->callback(frame->context, self->argument);
            CKBOOL automatic = TRUE;
            frame->node->GetLocalParameterValue(2, &automatic);
            for (int i = 0; i < frame->node->GetOutputCount(); ++i)
                frame->outputs[i] = automatic || !self->callback || frame->node->IsOutputActive(i);
            return BML_OK;
        });
    }

    static void BML_CDECL Release(void *state) { delete static_cast<Hook *>(state); }
};
} // namespace

ExecuteBBAdapter::ExecuteBBAdapter(CKContext *context) : m_Context(context) {}
ExecuteBBAdapter::~ExecuteBBAdapter() = default;
void ExecuteBBAdapter::Reset() {
    m_LastLoad.reset();
    m_Labels.clear(); // GraphRuntime::Reset closes all outstanding journals.
}

std::pair<XObjectArray *, CKObject *> ExecuteBBAdapter::LoadObjects(
    const BB::LoadOptions &o, bool rename) {
    ModContextLease host;
    if (!host || !host->IsMainThread() || !m_Context || GraphRuntime::Editing())
        return {};
    m_LastLoad.reset();
    // Keep the original CK array and master object until the next load. A
    // value snapshot could select a different master when the filter is broad.
    auto load = std::make_unique<NamedBlocks::Block>(m_Context, host->LoaderContextHandle());
    auto settings = [&] { return load->Set(load->Setting(0), CKBOOL(o.Dynamic)); };
    // ExecuteBB historically accepts CK-native bytes, including ANSI paths.
    auto text = [&](int i, const std::string &value) {
        auto *pin = load->Pin(i);
        return pin && pin->GetGUID() == CKPGUID_STRING &&
               pin->SetStringValue(const_cast<char *>(value.c_str())) == CK_OK;
    };
    if (!load->Create(VT_NARRATIVES_OBJECTLOAD, nullptr, settings, true) ||
        !text(0, o.File) || !text(1, o.MasterName) ||
        !load->Pin(2, o.FilterClass) || !load->Pin(3, CKBOOL(o.AddToScene)) ||
        !load->Pin(4, CKBOOL(o.ReuseMeshes)) || !load->Pin(5, CKBOOL(o.ReuseMaterials)) ||
        load->Start(0) || load->pending || load->bb->GetOutputParameterCount() < 2)
        return {};
    auto **out = static_cast<XObjectArray **>(load->bb->GetOutputParameterWriteDataPtr(0));
    auto *objects = out ? *out : nullptr;
    auto *master = load->bb->GetOutputParameterObject(1);
    if (objects && rename) {
        auto suffix = "_BMLLoad_" + std::to_string(++m_LoadCount);
        for (auto *id = objects->Begin(); id != objects->End(); ++id) {
            auto *obj = m_Context->GetObject(*id);
            if (obj && CKIsChildClassOf(obj, CKCID_BEOBJECT)) {
                std::string name = obj->GetName() ? obj->GetName() : "";
                name += suffix;
                obj->SetName(name.data());
            }
        }
    }
    m_LastLoad = std::move(load);
    return {objects, master};
}

// BGui owns a temporary block. Unlike a raw Create2DText result, all ten
// parent literals must retire with the label, even during deferred CK deletion.
CKBehavior *ExecuteBBAdapter::CreateLabel(CKBehavior *parent, CK2dEntity *target, int font) {
    uint64_t key{};
    auto *node = CreateText(parent, target, font, "", 0, {2, 2, 2, 2}, {0, 0}, {0, 0},
                            nullptr, .1f, nullptr, 1, &key);
    if (node)
        m_Labels.insert_or_assign(node, key);
    return node;
}

void ExecuteBBAdapter::DestroyLabel(CKBehavior *node) {
    auto label = m_Labels.extract(node);
    if (auto *host = BML_GetModContext(); host && !label.empty())
        GraphRuntime::Api()->Close(host->LoaderContextHandle(), label.mapped());
}

CKBehavior *ExecuteBBAdapter::CreateText(CKBehavior *parent, CK2dEntity *target, int font,
                                          const char *text, int align, VxRect margin,
                                          Vx2DVector offset, Vx2DVector pindent, CKMaterial *bgmat,
                                          float caretsize, CKMaterial *caretmat, int flags,
                                          uint64_t *lifetime) {
    return Create(parent, VT_INTERFACE_2DTEXT, [&](LegacyNode n) {
        return n.Setting(0, flags) && n.Refresh() && n.Target(target) && n.Pin(0, font) &&
               n.Text(1, text ? text : "") && n.Pin(2, align) && n.Pin(3, margin) &&
               n.Pin(4, offset) && n.Pin(5, pindent) && n.ObjectPin(6, bgmat) &&
               n.Pin(7, caretsize) && n.ObjectPin(8, caretmat);
    }, lifetime);
}

CKBehavior *ExecuteBBAdapter::CreatePhysicalize(CKBehavior *parent, CK3dEntity *target,
                                                 BB::Shape shape, const BB::PhysicsOptions &o) {
    return Create(parent, PHYSICS_RT_PHYSICALIZE, [&](LegacyNode n) {
        return n.Setting(0, int(shape.Kind == BML_BB_CONVEX)) &&
               n.Setting(1, int(shape.Kind == BML_BB_SPHERE)) &&
               n.Setting(2, int(shape.Kind == BML_BB_CONCAVE)) && n.Setting(3, o.MassCenter) &&
               n.Refresh() && n.Target(target) && n.Pin(0, CKBOOL(o.Fixed)) && n.Pin(1, o.Friction) &&
               n.Pin(2, o.Elasticity) && n.Pin(3, o.Mass) && n.Text(4, o.CollisionGroup) &&
               n.Pin(5, CKBOOL(o.StartFrozen)) && n.Pin(6, CKBOOL(o.EnableCollision)) &&
               n.Pin(7, CKBOOL(o.CalculateMassCenter)) && n.Pin(8, o.LinearDamping) &&
               n.Pin(9, o.RotationalDamping) && n.Text(10, o.CollisionSurface) &&
               (shape.Kind == BML_BB_SPHERE ? n.Pin(11, o.Center) && n.Pin(12, shape.Radius)
                                            : n.Object(n.bb->GetInputParameter(11), shape.Mesh));
    });
}

CKBehavior *ExecuteBBAdapter::CreateForce(CKBehavior *parent, CK3dEntity *target,
                                          const BB::ForceOptions &o, bool impulse) {
    return Create(parent, impulse ? PHYSICS_RT_PHYSICSIMPULSE : PHYSICS_RT_PHYSICSFORCE, [&](LegacyNode n) {
        return (!impulse || (n.Setting(0, CKBOOL(0)) && n.Setting(1, CKBOOL(0)) && n.Refresh())) &&
               n.Target(target) && n.Pin(0, o.Position) &&
               n.Object(n.bb->GetInputParameter(1), o.PositionReference) &&
               n.Pin(2, o.Direction) && n.Object(n.bb->GetInputParameter(3), o.DirectionReference) &&
               n.Pin(4, o.Magnitude);
    });
}

CKBehavior *ExecuteBBAdapter::CreateWakeUp(CKBehavior *parent, CK3dEntity *target) {
    return Create(parent, PHYSICS_RT_PHYSICSWAKEUP, [&](LegacyNode n) { return n.Target(target); });
}

CKBehavior *ExecuteBBAdapter::CreateObjectLoad(CKBehavior *parent, const BB::LoadOptions &o) {
    return Create(parent, VT_NARRATIVES_OBJECTLOAD, [&](LegacyNode n) {
        return n.Setting(0, CKBOOL(o.Dynamic)) && n.Refresh() &&
               n.Text(0, o.File) && n.Text(1, o.MasterName) && n.Pin(2, o.FilterClass) &&
               n.Pin(3, CKBOOL(o.AddToScene)) && n.Pin(4, CKBOOL(o.ReuseMeshes)) &&
               n.Pin(5, CKBOOL(o.ReuseMaterials));
    });
}

CKBehavior *ExecuteBBAdapter::CreateSend(CKBehavior *parent, const char *message, CKBeObject *dest) {
    return Create(parent, VT_LOGICS_SENDMESSAGE, [&](LegacyNode n) {
        auto *pin = n.bb->GetInputParameter(0);
        auto *p = static_cast<CKParameterLocal *>(
            n.api->AppendParameter(n.key, parent, "Message", CKPGUID_MESSAGE, 0));
        return pin && p && p->SetStringValue(const_cast<char *>(message ? message : "")) == CK_OK &&
               !n.api->Bind(n.key, pin, p) && n.ObjectPin(1, dest);
    });
}

CKBehavior *ExecuteBBAdapter::CreateHook(CKBehavior *parent, Callback callback, void *arg,
                                         int inputs, int outputs) {
    if (inputs < 0 || outputs < 0)
        return nullptr;
    return EditNode(parent, [&](LegacyNode n) -> CKBehavior * {
        auto hook = std::make_unique<Hook>(Hook{callback, arg});
        auto *bb = n.api->Hook(n.key, parent, nullptr, nullptr, "HookBlock", inputs, outputs,
                               {hook.get(), Hook::Invoke, Hook::Release, true});
        if (!bb)
            return nullptr;
        hook.release(); // Transferred to the graph, also on rollback.
        CKBOOL automatic = TRUE;
        auto *data = bb->CreateLocalParameter("Argument", CKPGUID_POINTER);
        auto *activate = bb->CreateLocalParameter("Auto Activate Outputs", CKPGUID_BOOL);
        if (!data || !activate || data->SetValue(&arg, sizeof(arg)) != CK_OK ||
            activate->SetValue(&automatic, sizeof(automatic)) != CK_OK)
            return nullptr;
        return bb;
    });
}
} // namespace BML
