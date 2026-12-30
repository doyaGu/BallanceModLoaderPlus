// Keep authorization and deferred force cleanup in the existing named-block
// service. A detached instance holds the editable inputs, never the controller.
// Only a root request can opt in. An engine-scheduled child cannot bypass this
// dispatch by using the same prototype or copying its description.
using Managed = Prepared::Managed;

int IdentifyManaged(Description &d, Prepared &p) {
    if (d.prototype == VT_NARRATIVES_OBJECTLOAD) {
        if (d.target)
            return BML_ERROR_INVALID_TARGET;
        auto rename =
            std::find_if(d.assignments.begin(), d.assignments.end(), [](const Assignment &a) {
                return a.kind == Kind::Setting && a.key.name == "Rename";
            });
        if (rename == d.assignments.end())
            return BML_ERROR_ACCESS_DENIED;
        if (rename->value.type != CKPGUID_BOOL)
            return BML_ERROR_TYPE_MISMATCH;
        p.rename = rename->value.As<uint32_t>() != 0;
        d.assignments.erase(rename);
        p.managed = Managed::Load;
    } else if (d.prototype == PHYSICS_RT_PHYSICSFORCE) {
        if (!d.target)
            return BML_ERROR_ACCESS_DENIED;
        p.managed = Managed::Force;
    }
    return BML_OK;
}

int ValidateManaged(ModContext &host, Prepared &p) {
    auto *b = p.block.bb;
    if (p.managed == Managed::Force) {
        if (b->GetInputCount() < 2 || b->GetInputParameterCount() < 5 ||
            b->GetOutputParameterCount() || p.entry > 1)
            return BML_ERROR_TYPE_MISMATCH;
        if (!p.entry) {
            const CKGUID pins[] = {CKPGUID_VECTOR, CKPGUID_3DENTITY, CKPGUID_VECTOR,
                                   CKPGUID_3DENTITY, CKPGUID_FLOAT};
            for (int i = 0; i < 5; ++i)
                if (!b->GetInputParameter(i) || b->GetInputParameter(i)->GetGUID() != pins[i] ||
                    !b->GetInputParameter(i)->GetRealSource())
                    return BML_ERROR_TYPE_MISMATCH;
        }
        return CheckOutputs(p.block);
    }
    if (p.entry || b->GetInputParameterCount() < 6 || !p.block.Setting(0) ||
        b->GetOutputParameterCount() != 2 || !b->GetOutputParameter(0) ||
        !b->GetOutputParameter(1) || b->GetOutputParameter(0)->GetGUID() != CKPGUID_OBJECTARRAY ||
        !b->GetOutputCount())
        return BML_ERROR_TYPE_MISMATCH;
    const CKGUID pins[] = {CKPGUID_STRING, CKPGUID_STRING, CKPGUID_CLASSID,
                           CKPGUID_BOOL,   CKPGUID_BOOL,   CKPGUID_BOOL};
    for (int i = 0; i < 6; ++i)
        if (!b->GetInputParameter(i) || b->GetInputParameter(i)->GetGUID() != pins[i] ||
            !b->GetInputParameter(i)->GetRealSource())
            return BML_ERROR_TYPE_MISMATCH;
    auto file = Utf8(static_cast<const char *>(b->GetInputParameterReadDataPtr(0)));
    if (file.empty())
        return BML_ERROR_INVALID_PARAMETER;
    if (host.IsLoaderOwnerActive() && p.block.owner == host.LoaderContextHandle())
        return BML_OK;
    std::string resolved;
    return NamedBlocks::ResolveLoadFile(p.block.owner, file.c_str(), resolved);
}

int BML_CDECL KeepLoaded(void *data, Ref main, const Ref *objects, size_t count) {
    auto &p = *static_cast<Prepared *>(data);
    return Runtime::Guard([&] {
        auto values = std::make_unique<Value[]>(2);
        values[0].type = CKPGUID_OBJECTARRAY;
        values[0].Save(objects, count * sizeof(Ref));
        values[1].type = CKPGUID_OBJECT;
        values[1].Save(&main, sizeof(main));
        p.loaded = std::move(values);
        return BML_OK;
    });
}

int RunLoad(Prepared &p) {
    p.loaded.reset();
    auto *b = p.block.bb;
    const auto file = Utf8(static_cast<const char *>(b->GetInputParameterReadDataPtr(0)));
    const auto name = Utf8(static_cast<const char *>(b->GetInputParameterReadDataPtr(1)));
    NamedBlocks::LoadOptions o{file.c_str(), name.c_str()};
    if (b->GetInputParameterValue(2, &o.FilterClass) != CK_OK ||
        b->GetInputParameterValue(3, &o.AddToScene) != CK_OK ||
        b->GetInputParameterValue(4, &o.ReuseMeshes) != CK_OK ||
        b->GetInputParameterValue(5, &o.ReuseMaterials) != CK_OK ||
        p.block.Setting(0)->GetValue(&o.Dynamic) != CK_OK)
        return BML_ERROR_TYPE_MISMATCH;
    o.Rename = p.rename;
    return NamedBlocks::Load(p.block.owner, &o, KeepLoaded, &p);
}

int RunForce(ModContext &host, Prepared &p, bool clear) {
    auto *target = CK3dEntity::Cast(Resolve(host, p.target));
    if (!target)
        return BML_ERROR_INVALID_TARGET;
    if (clear)
        return NamedBlocks::ClearForce(p.block.owner, target);
    auto *b = p.block.bb;
    NamedBlocks::Force o{};
    if (b->GetInputParameterValue(0, o.Position) != CK_OK ||
        b->GetInputParameterValue(2, o.Direction) != CK_OK ||
        b->GetInputParameterValue(4, &o.Magnitude) != CK_OK)
        return BML_ERROR_TYPE_MISMATCH;
    o.PositionReference = CK3dEntity::Cast(b->GetInputParameterObject(1));
    o.DirectionReference = CK3dEntity::Cast(b->GetInputParameterObject(3));
    return NamedBlocks::SetForce(p.block.owner, target, &o);
}

int RunPrepared(ModContext &host, Prepared &p, int entry = -1) {
    if (p.managed == Managed::None)
        return RunBehavior(host, p, entry);
    auto *b = p.block.bb;
    if (entry >= 0)
        b->ActivateInput(entry);
    for (int i = 0; i < b->GetInputCount(); ++i) {
        if (!b->IsInputActive(i))
            continue;
        b->ActivateInput(i, FALSE);
        if (i > (p.managed == Managed::Force ? 1 : 0))
            return BML_ERROR_INVALID_PARAMETER;
        int rc = p.managed == Managed::Load ? RunLoad(p) : RunForce(host, p, i != 0);
        if (rc)
            return rc;
        if (!p.block.Valid())
            return BML_ERROR_OBJECT_INVALID;
        if (i < b->GetOutputCount())
            b->ActivateOutput(i);
    }
    b->Activate(FALSE, FALSE);
    return BML_OK;
}

int CapturePrepared(ModContext &host, Prepared &p, Snapshot &snapshot) {
    if (p.managed != Managed::Load)
        return Capture(host, p.block.bb, snapshot);
    if (!p.loaded)
        return BML_ERROR_NOT_READY;
    auto *b = p.block.bb;
    for (int i = 0; i < b->GetOutputCount(); ++i)
        snapshot.signals.emplace_back(Utf8(b->GetOutput(i)->GetName()),
                                      b->IsOutputActive(i) != FALSE);
    for (int i = 0; i < 2; ++i)
        snapshot.values.emplace_back(Utf8(b->GetOutputParameter(i)->GetName()), p.loaded[i]);
    return BML_OK;
}
