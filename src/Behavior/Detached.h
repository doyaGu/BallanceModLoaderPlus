#pragma once

#include "Behavior/Engine/Scope.h"
#include "Behavior/World.h"
#include "Behavior/Host.h"
#include "Utils/StringUtils.h"

#include <algorithm>
#include <vector>

namespace BML::NamedBlocks {
using Owner = BML_ModContextHandle;

inline std::string NativeText(const char *s) {
    return utils::Utf8ToAnsi(s);
}

inline bool Live(CKContext *ck, CKObject *object, CK_CLASSID id) {
    return object && object->GetCKContext() == ck && !object->IsToBeDeleted() &&
           ck->GetObject(object->GetID()) == object && CKIsChildClassOf(object, id);
}

template <class F> int Run(Owner c, F fn, Runtime::Access access = Runtime::Access::Publish) noexcept {
    return Runtime::Guard([&]() -> int {
        ModContextLease host;
        if (!host)
            return BML_ERROR_FROZEN;
        if (!host->IsMainThread())
            return BML_ERROR_WRONG_THREAD;
        if (access == Runtime::Access::Publish && GraphRuntime::Editing())
            return BML_ERROR_BUSY;
        if (c && host->IsLoaderOwnerActive() && c == host->LoaderContextHandle())
            return fn(*host, true);
        if (int rc = Runtime::CheckAccess(c, access))
            return rc;
        auto lock = host->GetModLoader().LockModInvocation();
        return fn(*host, false);
    });
}

struct Stamp {
    CK_ID id;
    CKObject *object;

    Stamp(CKObject *obj = nullptr) : id(obj ? obj->GetID() : 0), object(obj) {}

    bool Valid(CKContext *ck) const {
        return id && ck->GetObject(id) == object && !object->IsToBeDeleted();
    }
};

inline CKParameter *FindSetting(CKBehavior *bb, int i) {
    auto *proto = bb->GetPrototype();
    for (int j = 0; j < bb->GetLocalParameterCount(); ++j) {
        bool setting = bb->IsLocalParameterSetting(j) != FALSE;
        if (proto && j < proto->GetLocalParameterCount()) {
            auto *list = proto->GetLocalParameterList();
            setting = list && list[j] && list[j]->Type == 3;
        }
        if (setting && i-- == 0)
            return bb->GetLocalParameter(j);
    }
    return nullptr;
}

// One detached CK behavior. Only the engine and host own the running block,
// input literals and continued execution. Never retain a Mod pointer or callback.
struct Block {
    CKContext *ck;
    Owner owner;
    CKBehavior *bb = nullptr;
    Stamp identity, target;
    std::vector<Stamp> literals, references;
    bool created = false, attached = false, invalid = false;
    bool force = false, pending = false, stopping = false, busy = true;
    bool cancelledBeforeStart = false;

    Block(CKContext *ck, Owner owner) : ck(ck), owner(owner) {}

    Block(const Block &) = delete;

    bool Valid() const { return !invalid && identity.Valid(ck); }

    bool InputsLive() const {
        return (!target.id || target.Valid(ck)) &&
               std::all_of(references.begin(), references.end(),
                           [&](Stamp ref) { return !ref.id || ref.Valid(ck); });
    }

    bool Notify(CKDWORD message) {
        if (!identity.Valid(ck))
            return false;
        return GraphDetail::Send(ck, bb, message) == CK_OK && identity.Valid(ck);
    }

    ~Block() {
        if (attached)
            Notify(CKM_BEHAVIORDETACH);
        if (created)
            Notify(CKM_BEHAVIORDELETE);
        if (identity.Valid(ck)) {
            bb->SetOwner(nullptr, FALSE);
            ck->DestroyObject(bb);
        }
        for (auto &literal : literals)
            if (literal.Valid(ck))
                ck->DestroyObject(literal.object);
    }

    CKParameterLocal *Literal(CKParameterIn *input) {
        if (!input)
            return nullptr;
        if (auto *s = input->GetDirectSource()) {
            for (auto &literal : literals)
                if (literal.object == s && literal.Valid(ck))
                    return static_cast<CKParameterLocal *>(s);
        }
        if (literals.size() == literals.capacity())
            literals.reserve(literals.size() + 8);
        auto *p = ck->CreateCKParameterLocal(nullptr, input->GetGUID(), TRUE);
        if (!p)
            return nullptr;
        literals.emplace_back(p);
        return input->SetDirectSource(p) == CK_OK ? p : nullptr;
    }

    CKParameterLocal *Pin(int i) {
        return i >= 0 && i < bb->GetInputParameterCount() ? Literal(bb->GetInputParameter(i))
                                                          : nullptr;
    }

    template <class T> bool Set(CKParameter *p, const T &v) {
        return p && p->SetValue(&v, sizeof(v)) == CK_OK;
    }

    template <class T> bool Pin(int i, const T &v) { return Set(Pin(i), v); }

    bool Text(int i, const char *value, CKGUID type = CKPGUID_STRING) {
        auto *p = Pin(i);
        auto text = NativeText(value);
        return p && p->GetGUID() == type && p->SetStringValue(text.data()) == CK_OK;
    }

    CKParameter *Setting(int i) { return FindSetting(bb, i); }

    template <class Settings>
    bool Create(CKGUID guid, CKBeObject *entity, Settings settings, bool refresh) {
        return Create(guid, entity, entity, settings, refresh);
    }

    template <class Settings>
    bool Create(CKGUID guid, CKBeObject *parent, CKBeObject *entity, Settings settings, bool refresh) {
        literals.reserve(20);
        bb = static_cast<CKBehavior *>(ck->CreateObject(CKCID_BEHAVIOR));
        identity = Stamp(bb);
        target = Stamp(entity);
        if (!bb || bb->InitFromGuid(guid) != CK_OK || !settings())
            return false;
        if (entity && bb->UseTarget(TRUE) != CK_OK)
            return false;
        if (parent && (bb->SetOwner(parent, FALSE) != CK_OK ||
                       bb->SetSubBehaviorOwner(parent, FALSE) != CK_OK))
            return false;
        if (entity && !Set(Literal(bb->GetTargetParameter()), target.id))
            return false;
        created = Notify(CKM_BEHAVIORCREATE);
        if (!created || !settings())
            return false;
        if (parent) {
            attached = Notify(CKM_BEHAVIORATTACH);
            if (!attached || !settings())
                return false;
        }
        return (!refresh || Notify(CKM_BEHAVIORSETTINGSEDITED)) && Valid();
    }

    bool Create(CKGUID guid, CK3dEntity *entity = nullptr) {
        return Create(guid, entity, [] { return true; }, false);
    }

    int Execute(int input = -1) {
        if (!Valid() || input >= bb->GetInputCount())
            return BML_ERROR_OBJECT_INVALID;
        if (input >= 0) {
            bb->Activate(TRUE, FALSE);
            bb->ActivateInput(input, TRUE);
        }
        GraphDetail::ExecutionScope scope(ck, bb, nullptr);
        const int result = bb->Execute(ck->m_BehaviorContext.DeltaTime);
        if (!Valid())
            return BML_ERROR_OBJECT_INVALID;
        if (result < CKBR_OK || result == CKBR_ATTACHFAILED || result == CKBR_DETACHFAILED ||
            result == CKBR_LOCKED || result == CKBR_INFINITELOOP || result == CKBR_BREAK ||
            result >= CKBR_GENERICERROR)
            return BML_ERROR_FAIL;
        pending = (result & CKBR_ACTIVATENEXTFRAME) || bb->IsActive();
        return BML_OK;
    }

    int Start(int input) { return Notify(CKM_BEHAVIOREDITED) ? Execute(input) : BML_ERROR_FAIL; }

    // The physics manager queues creation until its next step. Cancellation
    // before then must leave the block alive with a cleared target for one step.
    bool Controller() const {
        void *controller = nullptr;
        return Valid() && bb->GetLocalParameterCount() && bb->GetLocalParameter(0) &&
               bb->GetLocalParameter(0)->GetGUID() == CKPGUID_POINTER &&
               bb->GetLocalParameterValue(0, &controller) == CK_OK && controller;
    }

    int StopForce() {
        if (stopping || !Valid())
            return BML_OK;
        if (Controller()) {
            int rc = Execute(1);
            if (rc)
                return rc;
        } else {
            if (!Set(Literal(bb->GetTargetParameter()), CK_ID(0)))
                return BML_ERROR_FAIL;
            target = {};
            // The native manager may have already queued the creation.
            cancelledBeforeStart = true;
            pending = false;
        }
        stopping = true;
        return BML_OK;
    }
};
} // namespace BML::NamedBlocks
