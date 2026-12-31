#include "Behavior/NamedBlocks.h"
#include "Behavior/Detached.h"
#include "Behavior/LoadFile.h"
#include "BML/Guids/Narratives.h"
#include "BML/Guids/physics_RT.h"
#include <algorithm>
#include <list>
#include <memory>
#include <vector>

namespace BML::NamedBlocks {
namespace {

std::list<std::unique_ptr<Block>> active;

// Keep the block on the stack until configured. Reserve the list node before
// invoking CK so a completed side effect cannot be lost on allocation failure.
template <class F> int Start(CKContext *ck, Owner c, F fn) {
    std::list<std::unique_ptr<Block>> hold;
    hold.push_back(std::make_unique<Block>(ck, c));
    auto &b = *hold.front();
    int status = fn(b);
    b.busy = false;
    if (b.Valid() && (b.pending || b.force))
        active.splice(active.end(), hold);
    return status;
}

VxVector Vector(const float v[3]) {
    return VxVector(v[0], v[1], v[2]);
}

} // namespace

int SetForce(Owner c, CK3dEntity *target, const Force *o) {
    return Run(c, [&](ModContext &host, bool) {
        CKContext *ck = host.GetCKContext();
        auto *entity = target;
        if (!o || !Live(ck, entity, CKCID_3DENTITY))
            return BML_ERROR_INVALID_PARAMETER;
        auto *p = o->PositionReference;
        auto *d = o->DirectionReference;
        if ((p && !Live(ck, p, CKCID_3DENTITY)) || (d && !Live(ck, d, CKCID_3DENTITY)))
            return BML_ERROR_OBJECT_INVALID;
        auto bind = [&](Block &b) {
            b.references = {Stamp(p), Stamp(d)};
            return b.Pin(0, Vector(o->Position)) && b.Pin(1, p ? p->GetID() : CK_ID(0)) &&
                   b.Pin(2, Vector(o->Direction)) && b.Pin(3, d ? d->GetID() : CK_ID(0)) &&
                   b.Pin(4, o->Magnitude);
        };
        for (auto &item : active) {
            auto &b = *item;
            if (!b.force || b.owner != c || b.target.object != entity || !b.Valid())
                continue;
            if (b.busy || b.stopping)
                return BML_ERROR_BUSY;
            if (!b.Controller()) {
                b.busy = true;
                bool accepted = bind(b) && b.Notify(CKM_BEHAVIOREDITED);
                b.busy = false;
                return accepted ? BML_OK : BML_ERROR_FAIL;
            }
            b.busy = true;
            int rc = b.StopForce();
            b.busy = false;
            if (rc || b.pending || b.Controller())
                return rc ? rc : BML_ERROR_BUSY;
            b.force = false;
            break;
        }
        return Start(ck, c, [&](Block &b) {
            if (!b.Create(PHYSICS_RT_PHYSICSFORCE, entity) || !bind(b))
                return BML_ERROR_FAIL;
            int status = b.Start(0);
            b.force = status == BML_OK;
            return status;
        });
    });
}

int ClearForce(Owner c, CK3dEntity *target) {
    return Run(c, [&](ModContext &host, bool) {
        if (!Live(host.GetCKContext(), target, CKCID_3DENTITY))
            return BML_ERROR_OBJECT_INVALID;
        for (auto &item : active) {
            auto &b = *item;
            if (b.force && b.owner == c && b.target.object == target && b.Valid() && !b.stopping) {
                if (b.busy)
                    return BML_ERROR_BUSY;
                b.busy = true;
                int result = b.StopForce();
                b.busy = false;
                if (!result && !b.cancelledBeforeStart && !b.pending && !b.Controller())
                    b.force = false;
                return result;
            }
        }
        return BML_ERROR_NOT_FOUND;
    });
}

// Both public loaders run on the CK thread and share one suffix per load.
void RenameLoadedObjects(CKContext *ck, XObjectArray &objects) {
    static uint64_t serial = 0;
    const auto suffix = "_BMLLoad_" + std::to_string(++serial);
    for (auto *id = objects.Begin(); id != objects.End(); ++id) {
        auto *obj = ck->GetObject(*id);
        if (obj && CKIsChildClassOf(obj, CKCID_BEOBJECT)) {
            std::string name = obj->GetName() ? obj->GetName() : "";
            name += suffix;
            obj->SetName(name.data());
        }
    }
}

int ExecuteLoad(Block &b, const LoadOptions &options, XObjectArray *&objects, CKObject *&master) {
    auto settings = [&] { return b.Set(b.Setting(0), options.Dynamic); };
    if (!b.Create(VT_NARRATIVES_OBJECTLOAD, nullptr, settings, true) || !options.BindInputs(b))
        return BML_ERROR_FAIL;
    if (auto status = b.Start(0))
        return status;
    if (b.pending)
        return BML_ERROR_BUSY;
    if (b.bb->GetOutputParameterCount() < 2)
        return BML_ERROR_FAIL;
    auto **out = static_cast<XObjectArray **>(b.bb->GetOutputParameterWriteDataPtr(0));
    objects = out ? *out : nullptr;
    master = b.bb->GetOutputParameterObject(1);
    return BML_OK;
}

int Load(Owner c, const LoadOptions *o, Visitor visit, void *data) {
    return Run(c, [&](ModContext &host, bool system) {
        if (!o || !o->File || !*o->File || !o->MasterName || !visit)
            return BML_ERROR_INVALID_PARAMETER;
        std::string file;
        // Loader callers have already resolved Gameplay resources. Preserve their
        // exact name for LoadObject notifications and indirect texture lookup.
        if (system) {
            file = o->File;
        } else {
            int rc = ResolveLoadFile(c, o->File, file);
            if (rc)
                return rc;
        }

        CKContext *ck = host.GetCKContext();
        return Start(ck, c, [&](Block &b) {
            auto path = NativeText(file.c_str());
            auto name = NativeText(o->MasterName);
            auto native = *o;
            native.File = path.c_str();
            native.MasterName = name.c_str();
            XObjectArray *list{};
            CKObject *primary{};
            if (auto status = ExecuteLoad(b, native, list, primary))
                return status;
            if (!list || !b.bb->IsOutputActive(0) ||
                (b.bb->GetOutputCount() > 2 && b.bb->IsOutputActive(2)))
                return BML_ERROR_FAIL;
            std::vector<BML_ObjectRef> refs;
            BML_ObjectRef main{};
            for (auto *id = list->Begin(); id != list->End(); ++id) {
                auto *obj = ck->GetObject(*id);
                if (!obj || obj->IsToBeDeleted())
                    return BML_ERROR_OBJECT_INVALID;
                auto ref = host.ObjectRefs().Issue(obj);
                if (!ref.Domain)
                    return BML_ERROR_OBJECT_INVALID;
                refs.push_back(ref);
                if (CKIsChildClassOf(obj, o->FilterClass) &&
                    (name.empty() || (obj->GetName() && name == obj->GetName())) &&
                    (!main.Domain || primary == obj))
                    main = ref;
            }
            if (o->Rename)
                RenameLoadedObjects(ck, *list);
            return visit(data, main, refs.data(), refs.size());
        });
    });
}

void ObjectsToBeDeleted(CKContext *ck, const CK_ID *ids, int count) noexcept {
    if (!ids || count < 1)
        return;
    auto matches = [&](Stamp s) {
        return s.id && std::find(ids, ids + count, s.id) != ids + count;
    };
    for (auto &item : active) {
        auto &b = *item;
        if (b.ck != ck)
            continue;
        if (matches(b.identity)) {
            b.identity = {};
            b.invalid = true;
        }
        if (matches(b.target) || std::any_of(b.references.begin(), b.references.end(), matches)) {
            if (b.force && !b.busy && b.Valid()) {
                b.busy = true;
                (void)b.StopForce();
                b.busy = false;
            } else {
                b.invalid = true;
            }
        }
    }
}

void Process(CKContext *ck) noexcept {
    // Reentrant calls may queue new jobs. Those start on the following frame.
    static bool pumping = false;
    if (pumping)
        return;
    pumping = true;
    struct Exit {
        ~Exit() { pumping = false; }
    } exit;
    auto left = active.size();
    for (auto it = active.begin(); it != active.end() && left; --left) {
        auto &b = **it;
        if (b.ck != ck || b.busy) {
            ++it;
            continue;
        }
        b.busy = true;
        if (b.Valid() && b.cancelledBeforeStart && b.Controller())
            (void)b.Execute(1);
        else if (b.Valid() && b.pending && (!b.InputsLive() || b.Execute()))
            b.invalid = true;
        if (b.Valid() && (b.pending || (b.force && !b.stopping))) {
            b.busy = false;
            ++it;
            continue;
        }
        auto done = std::move(*it);
        it = active.erase(it);
    }
}

void Retire(Owner owner) noexcept {
    for (auto &item : active) {
        auto &b = *item;
        if (b.owner != owner)
            continue;
        if (!b.force)
            b.invalid = true;
        else if (!b.busy) {
            b.busy = true;
            if (b.StopForce() != BML_OK)
                b.invalid = true;
            b.busy = false;
        }
    }
}

void Reset(CKContext *ck) noexcept {
    for (auto it = active.begin(); it != active.end();) {
        if ((*it)->ck != ck) {
            ++it;
            continue;
        }
        if ((*it)->busy) {
            (*it)->invalid = true;
            ++it;
            continue;
        }
        auto b = std::move(*it);
        it = active.erase(it);
        if (b->force)
            (void)b->StopForce();
    }
}
} // namespace BML::NamedBlocks
