#pragma once

#include <BML/Behavior.h>
#include <BML/Mod.hpp>
#include <CKAll.h>

#include <cstdint>
#include <cstring>
#include <string>
#include <string_view>
#include <vector>

namespace BML::Test::MockBehavior21 {

inline CKContext *&ContextPtr() noexcept {
    static CKContext *ctx = nullptr;
    return ctx;
}

inline int &CallCounter() noexcept {
    static int calls = 0;
    return calls;
}

inline CKBehavior *ResolveBehavior(BML_ObjectRef ref) {
    CKContext *ctx = ContextPtr();
    if (!ctx || !ref.Domain || !ref.Slot)
        return nullptr;
    return CKBehavior::Cast(ctx->GetObject(static_cast<CK_ID>(ref.Slot)));
}

inline CKParameter *ResolveParameter(CKBehavior *beh, const BML_BehaviorSlotTarget &target) {
    if (!beh || target.Slot.Kind != BML_BEHAVIOR_SELECTOR_INDEX)
        return nullptr;
    const int idx = target.Slot.Index;
    switch (target.SlotKind) {
    case BML_BEHAVIOR_SLOT_PIN: {
        CKParameterIn *pin = beh->GetInputParameter(idx);
        if (!pin)
            return nullptr;
        if (target.SourceMode == BML_BEHAVIOR_SOURCE_DIRECT)
            return pin->GetDirectSource();
        if (target.SourceMode == BML_BEHAVIOR_SOURCE_SHARED)
            return pin->GetSharedSource() ? pin->GetSharedSource()->GetRealSource() : nullptr;
        return pin->GetRealSource();
    }
    case BML_BEHAVIOR_SLOT_POUT: {
        CKParameterOut *pout = beh->GetOutputParameter(idx);
        if (!pout)
            return nullptr;
        if (target.SourceMode == BML_BEHAVIOR_SOURCE_DESTINATION) {
            if (target.DestinationIndex < 0 ||
                target.DestinationIndex >= pout->GetDestinationCount())
                return nullptr;
            return pout->GetDestination(target.DestinationIndex);
        }
        return pout;
    }
    case BML_BEHAVIOR_SLOT_LOCAL:
    case BML_BEHAVIOR_SLOT_SETTING:
        return beh->GetLocalParameter(idx);
    case BML_BEHAVIOR_SLOT_TARGET: {
        CKParameterIn *pin = beh->GetTargetParameter();
        if (!pin)
            return nullptr;
        if (target.SourceMode == BML_BEHAVIOR_SOURCE_DIRECT)
            return pin->GetDirectSource();
        return pin->GetRealSource();
    }
    default:
        return nullptr;
    }
}

inline int BML_BEHAVIOR_CALL InspectImpl(BML_BehaviorSession, BML_ObjectRef rootRef,
                                         uint32_t view, BML_BehaviorGraph *outGraph,
                                         void *payload, uint32_t payloadCapacity,
                                         uint32_t *outPayloadSize, BML_BehaviorStatus *status) {
    if (status && status->StructSize >= sizeof(*status))
        status->Error = BML_BEHAVIOR_ERROR_NONE;
    CKBehavior *root = ResolveBehavior(rootRef);
    if (!root || !outGraph || !outPayloadSize)
        return BML_ERROR_INVALID_PARAMETER;

    std::vector<BML_BehaviorGraphNode> nodes;
    std::vector<BML_BehaviorGraphPort> ports;
    std::vector<BML_BehaviorGraphLink> links;
    std::vector<char> strings;

    auto addText = [&](const char *s) -> BML_BehaviorText {
        const std::string_view sv = s ? std::string_view(s) : std::string_view{};
        const auto off = static_cast<uint32_t>(strings.size());
        strings.insert(strings.end(), sv.begin(), sv.end());
        return {off, static_cast<uint32_t>(sv.size())};
    };

    auto appendNode = [&](CKBehavior *beh, uint64_t parentId, int32_t childIndex,
                          int32_t occurrence) {
        BML_BehaviorGraphNode n{};
        n.StructSize = sizeof(n);
        n.Id = static_cast<uint64_t>(static_cast<uint32_t>(beh->GetID()));
        n.Object = {1u, static_cast<uint32_t>(beh->GetID()), 1u};
        n.Parent = parentId;
        n.Index = childIndex;
        n.Occurrence = occurrence;
        n.Kind = beh->IsUsingFunction() ? BML_BEHAVIOR_KIND_FUNCTION : BML_BEHAVIOR_KIND_GRAPH;
        n.Role = BML_BEHAVIOR_NODE_LOGICAL;
        n.LayoutGeneration = 1u;
        n.Active = beh->IsActive() ? 1u : 0u;
        n.Name = addText(beh->GetName());
        n.PortOffset = static_cast<uint32_t>(ports.size());

        auto pushPort = [&](uint32_t kind, int32_t idx, int32_t occ, CKGUID type, bool active,
                            const char *name) {
            BML_BehaviorGraphPort p{};
            p.StructSize = sizeof(p);
            p.Node = n.Id;
            p.LayoutGeneration = 1u;
            p.Kind = kind;
            p.Index = idx;
            p.Occurrence = occ;
            p.Type = {type.d1, type.d2};
            p.Active = active ? 1u : 0u;
            p.Name = addText(name);
            ports.push_back(p);
        };

        for (int i = 0; i < beh->GetInputCount(); ++i) {
            CKBehaviorIO *io = beh->GetInput(i);
            pushPort(BML_BEHAVIOR_SLOT_IN, i, 0, CKGUID(0, 0), io && io->IsActive(),
                     io ? io->GetName() : "");
        }
        for (int i = 0; i < beh->GetOutputCount(); ++i) {
            CKBehaviorIO *io = beh->GetOutput(i);
            pushPort(BML_BEHAVIOR_SLOT_OUT, i, 0, CKGUID(0, 0), io && io->IsActive(),
                     io ? io->GetName() : "");
        }
        for (int i = 0; i < beh->GetInputParameterCount(); ++i) {
            CKParameterIn *p = beh->GetInputParameter(i);
            pushPort(BML_BEHAVIOR_SLOT_PIN, i, 0, p ? p->GetGUID() : CKGUID(0, 0), false,
                     p ? p->GetName() : "");
        }
        for (int i = 0; i < beh->GetOutputParameterCount(); ++i) {
            CKParameterOut *p = beh->GetOutputParameter(i);
            pushPort(BML_BEHAVIOR_SLOT_POUT, i, 0, p ? p->GetGUID() : CKGUID(0, 0), false,
                     p ? p->GetName() : "");
        }
        for (int i = 0; i < beh->GetLocalParameterCount(); ++i) {
            CKParameterLocal *p = beh->GetLocalParameter(i);
            pushPort(BML_BEHAVIOR_SLOT_LOCAL, i, 0, p ? p->GetGUID() : CKGUID(0, 0), false,
                     p ? p->GetName() : "");
        }
        if (CKParameterIn *t = beh->GetTargetParameter()) {
            pushPort(BML_BEHAVIOR_SLOT_TARGET, 0, 0, t->GetGUID(), false, t->GetName());
        }
        n.PortCount = static_cast<uint32_t>(ports.size()) - n.PortOffset;
        nodes.push_back(n);
    };

    const uint64_t rootId = static_cast<uint64_t>(static_cast<uint32_t>(root->GetID()));
    appendNode(root, 0, -1, 0);
    std::vector<std::string> seenNames;
    for (int i = 0; i < root->GetSubBehaviorCount(); ++i) {
        CKBehavior *sub = root->GetSubBehavior(i);
        if (!sub)
            continue;
        std::string name = sub->GetName() ? sub->GetName() : "";
        int32_t occ = 0;
        for (const auto &s : seenNames) {
            if (s == name)
                ++occ;
        }
        seenNames.push_back(name);
        appendNode(sub, rootId, i, occ);
    }

    for (int i = 0; i < root->GetSubBehaviorLinkCount(); ++i) {
        CKBehaviorLink *lnk = root->GetSubBehaviorLink(i);
        if (!lnk)
            continue;
        CKBehaviorIO *inIo = lnk->GetInBehaviorIO();
        CKBehaviorIO *outIo = lnk->GetOutBehaviorIO();
        CKBehavior *src = inIo ? inIo->GetOwner() : nullptr;
        CKBehavior *dst = outIo ? outIo->GetOwner() : nullptr;
        if (!src || !dst)
            continue;
        int srcIdx = src->GetOutputPosition(inIo);
        uint32_t srcKind = BML_BEHAVIOR_SLOT_OUT;
        if (srcIdx < 0) {
            srcIdx = src->GetInputPosition(inIo);
            srcKind = BML_BEHAVIOR_SLOT_IN;
        }
        int dstIdx = dst->GetInputPosition(outIo);
        uint32_t dstKind = BML_BEHAVIOR_SLOT_IN;
        if (dstIdx < 0) {
            dstIdx = dst->GetOutputPosition(outIo);
            dstKind = BML_BEHAVIOR_SLOT_OUT;
        }
        if (srcIdx < 0 || dstIdx < 0)
            continue;
        BML_BehaviorGraphLink record{};
        record.StructSize = sizeof(record);
        record.Id = static_cast<uint64_t>(static_cast<uint32_t>(lnk->GetID()));
        record.Object = {1u, static_cast<uint32_t>(lnk->GetID()), 1u};
        record.SourceNode = static_cast<uint64_t>(static_cast<uint32_t>(src->GetID()));
        record.SourceKind = srcKind;
        record.SourceIndex = srcIdx;
        record.TargetNode = static_cast<uint64_t>(static_cast<uint32_t>(dst->GetID()));
        record.TargetKind = dstKind;
        record.TargetIndex = dstIdx;
        record.SourceOrder = i;
        record.Pending = BML_BEHAVIOR_UNKNOWN;
        links.push_back(record);
    }

    const uint32_t nodeOffset = 0;
    const uint32_t linkOffset = static_cast<uint32_t>(nodes.size() * sizeof(BML_BehaviorGraphNode));
    const uint32_t portOffset =
        linkOffset + static_cast<uint32_t>(links.size() * sizeof(BML_BehaviorGraphLink));
    const uint32_t stringBase =
        portOffset + static_cast<uint32_t>(ports.size() * sizeof(BML_BehaviorGraphPort));
    const uint32_t totalSize = stringBase + static_cast<uint32_t>(strings.size());

    for (auto &n : nodes) {
        n.Name.Offset += stringBase;
        if (n.PortCount)
            n.PortOffset = portOffset + n.PortOffset * sizeof(BML_BehaviorGraphPort);
    }
    for (auto &p : ports)
        p.Name.Offset += stringBase;

    *outPayloadSize = totalSize;
    if (payloadCapacity < totalSize)
        return BML_ERROR_BUFFER_TOO_SMALL;

    auto *dstBytes = static_cast<uint8_t *>(payload);
    if (!nodes.empty())
        std::memcpy(dstBytes + nodeOffset, nodes.data(),
                    nodes.size() * sizeof(BML_BehaviorGraphNode));
    if (!links.empty())
        std::memcpy(dstBytes + linkOffset, links.data(),
                    links.size() * sizeof(BML_BehaviorGraphLink));
    if (!ports.empty())
        std::memcpy(dstBytes + portOffset, ports.data(),
                    ports.size() * sizeof(BML_BehaviorGraphPort));
    if (!strings.empty())
        std::memcpy(dstBytes + stringBase, strings.data(), strings.size());

    *outGraph = {};
    outGraph->StructSize = sizeof(*outGraph);
    outGraph->View = view;
    outGraph->Root = rootRef;
    outGraph->Generation = 1u;
    outGraph->Fingerprint = rootId;
    outGraph->NodeOffset = nodeOffset;
    outGraph->NodeCount = static_cast<uint32_t>(nodes.size());
    outGraph->LinkOffset = linkOffset;
    outGraph->LinkCount = static_cast<uint32_t>(links.size());
    outGraph->OperationOffset = stringBase;
    outGraph->OperationCount = 0;
    return BML_OK;
}

inline int BML_BEHAVIOR_CALL ReadNodeStateImpl(BML_BehaviorSession, BML_ObjectRef nodeRef,
                                               uint64_t expectedLayoutGen, uint32_t queryKind,
                                               int32_t queryIndex,
                                               BML_BehaviorNodeState *outState,
                                               BML_BehaviorStatus *status) {
    if (status && status->StructSize >= sizeof(*status))
        status->Error = BML_BEHAVIOR_ERROR_NONE;
    CKBehavior *beh = ResolveBehavior(nodeRef);
    if (!beh || !outState || outState->StructSize < sizeof(*outState))
        return BML_ERROR_INVALID_PARAMETER;
    if (queryKind != 0 && expectedLayoutGen == 0)
        return BML_ERROR_INVALID_PARAMETER;
    *outState = {};
    outState->StructSize = sizeof(*outState);
    outState->Active = beh->IsActive() ? 1u : 0u;
    outState->InputCount = static_cast<uint32_t>(beh->GetInputCount());
    outState->OutputCount = static_cast<uint32_t>(beh->GetOutputCount());
    outState->LayoutGeneration = 1u;
    for (int i = 0; i < beh->GetInputCount() && i < 64; ++i)
        if (beh->IsInputActive(i))
            outState->ActiveInputsMask |= (uint64_t{1} << i);
    for (int i = 0; i < beh->GetOutputCount() && i < 64; ++i)
        if (beh->IsOutputActive(i))
            outState->ActiveOutputsMask |= (uint64_t{1} << i);
    if (queryKind == BML_BEHAVIOR_SLOT_IN) {
        if (queryIndex < 0 || queryIndex >= beh->GetInputCount())
            return BML_ERROR_NOT_FOUND;
        outState->QuerySlotActive = beh->IsInputActive(queryIndex) ? 1u : 0u;
    } else if (queryKind == BML_BEHAVIOR_SLOT_OUT) {
        if (queryIndex < 0 || queryIndex >= beh->GetOutputCount())
            return BML_ERROR_NOT_FOUND;
        outState->QuerySlotActive = beh->IsOutputActive(queryIndex) ? 1u : 0u;
    }
    return BML_OK;
}

inline int BML_BEHAVIOR_CALL ActivateNodeImpl(BML_BehaviorSession,
                                              const BML_BehaviorActivateRequest *req,
                                              BML_BehaviorStatus *status) {
    if (status && status->StructSize >= sizeof(*status))
        status->Error = BML_BEHAVIOR_ERROR_NONE;
    if (!req)
        return BML_ERROR_INVALID_PARAMETER;
    CKBehavior *beh = ResolveBehavior(req->Node);
    if (!beh)
        return BML_ERROR_OBJECT_INVALID;
    if (req->InputIndex >= 0) {
        if (req->InputIndex >= beh->GetInputCount())
            return BML_ERROR_NOT_FOUND;
        beh->ActivateInput(req->InputIndex, TRUE);
    }
    if (req->Flags & BML_BEHAVIOR_ACTIVATE_NODE)
        beh->Activate(TRUE);
    if (req->Flags & BML_BEHAVIOR_ACTIVATE_PARENT) {
        if (CKBehavior *parent = beh->GetParent())
            parent->Activate(TRUE);
    }
    if (req->Flags & BML_BEHAVIOR_ACTIVATE_SCENE_RESET) {
        if (CKContext *ctx = ContextPtr(); ctx && ctx->GetCurrentScene())
            ctx->GetCurrentScene()->Activate(beh, TRUE);
    }
    return BML_OK;
}

inline int BML_BEHAVIOR_CALL ReadSlotValueImpl(BML_BehaviorSession,
                                               const BML_BehaviorSlotTarget *target,
                                               BML_BehaviorGraphValue *value, void *payload,
                                               uint32_t payloadCapacity,
                                               uint32_t *outPayloadSize,
                                               BML_BehaviorStatus *status) {
    if (status && status->StructSize >= sizeof(*status))
        status->Error = BML_BEHAVIOR_ERROR_NONE;
    if (!target || !value || !outPayloadSize)
        return BML_ERROR_INVALID_PARAMETER;
    CKBehavior *beh = ResolveBehavior(target->Node);
    CKParameter *param = ResolveParameter(beh, *target);
    *value = {};
    value->StructSize = sizeof(*value);
    value->Relation = BML_BEHAVIOR_VALUE_STORED;
    if (!param) {
        value->State = BML_BEHAVIOR_VALUE_INDETERMINATE;
        *outPayloadSize = 0;
        return BML_OK;
    }
    const CKGUID guid = param->GetGUID();
    value->Type = {guid.d1, guid.d2};
    value->State = BML_BEHAVIOR_VALUE_AVAILABLE;
    if (guid == CKPGUID_FLOAT) {
        float v = 0.0f;
        param->GetValue(&v);
        value->Kind = BML_BEHAVIOR_VALUE_FLOAT32;
        value->ValueSize = sizeof(float);
        *outPayloadSize = sizeof(float);
        if (payloadCapacity < sizeof(float))
            return BML_ERROR_BUFFER_TOO_SMALL;
        std::memcpy(payload, &v, sizeof(float));
        return BML_OK;
    }
    if (guid == CKPGUID_INT || guid == CKPGUID_KEY) {
        int32_t v = 0;
        param->GetValue(&v);
        value->Kind = BML_BEHAVIOR_VALUE_INT32;
        value->ValueSize = sizeof(int32_t);
        *outPayloadSize = sizeof(int32_t);
        if (payloadCapacity < sizeof(int32_t))
            return BML_ERROR_BUFFER_TOO_SMALL;
        std::memcpy(payload, &v, sizeof(int32_t));
        return BML_OK;
    }
    if (guid == CKPGUID_STRING) {
        const char *str = static_cast<const char *>(param->GetReadDataPtr(FALSE));
        const uint32_t len = str ? static_cast<uint32_t>(std::strlen(str)) : 0u;
        value->Kind = BML_BEHAVIOR_VALUE_UTF8;
        value->ValueSize = len;
        *outPayloadSize = len;
        if (payloadCapacity < len)
            return BML_ERROR_BUFFER_TOO_SMALL;
        if (len)
            std::memcpy(payload, str, len);
        return BML_OK;
    }
    value->State = BML_BEHAVIOR_VALUE_UNSUPPORTED;
    *outPayloadSize = 0;
    return BML_OK;
}

inline bool &FailSlotWrite() {
    static bool fail = false;
    return fail;
}

inline int BML_BEHAVIOR_CALL WriteSlotValueImpl(BML_BehaviorSession,
                                                const BML_BehaviorSlotTarget *target,
                                                const BML_BehaviorValue *value,
                                                BML_BehaviorStatus *status) {
    if (status && status->StructSize >= sizeof(*status))
        status->Error = BML_BEHAVIOR_ERROR_NONE;
    if (!target || !value)
        return BML_ERROR_INVALID_PARAMETER;
    if (FailSlotWrite())
        return BML_ERROR_FAIL;
    CKBehavior *beh = ResolveBehavior(target->Node);
    CKParameter *param = ResolveParameter(beh, *target);
    if (!param)
        return BML_ERROR_NOT_FOUND;
    if (value->Kind == BML_BEHAVIOR_VALUE_FLOAT32) {
        float v = value->Data.Float32;
        return param->SetValue(&v, sizeof(v)) == CK_OK ? BML_OK : BML_ERROR_FAIL;
    }
    if (value->Kind == BML_BEHAVIOR_VALUE_INT32) {
        int32_t v = value->Data.Int32;
        return param->SetValue(&v, sizeof(v)) == CK_OK ? BML_OK : BML_ERROR_FAIL;
    }
    if (value->Kind == BML_BEHAVIOR_VALUE_UTF8) {
        std::string s(value->Data.Utf8.Data ? value->Data.Utf8.Data : "",
                      value->Data.Utf8.Length);
        return param->SetStringValue(const_cast<char *>(s.c_str())) == CK_OK
                   ? BML_OK
                   : BML_ERROR_FAIL;
    }
    return BML_ERROR_TYPE_MISMATCH;
}

inline const BML_BehaviorInterfaceV2 &Api() {
    static const BML_BehaviorInterfaceV2 table{
        .Header = BML_IFACE_HEADER(BML_BehaviorInterfaceV2, BML_BEHAVIOR_INTERFACE_ID,
                                   BML_BEHAVIOR_INTERFACE_MAJOR, BML_BEHAVIOR_INTERFACE_MINOR),
        .OpenSession = BML::Detail::Cdecl<[](BML_ModContextHandle, BML_BehaviorSession *outSession,
                                              BML_BehaviorStatus *) -> int {
            *outSession = reinterpret_cast<BML_BehaviorSession>(0x1);
            return BML_OK;
        }>::Call,
        .CloseSession = BML::Detail::Cdecl<[](BML_BehaviorSession) -> int { return BML_OK; }>::Call,
        .Call = BML::Detail::Cdecl<[](BML_BehaviorSession, BML_ObjectRef,
                                      const BML_BehaviorBlock *block,
                                      const BML_BehaviorFramePolicy *,
                                      const BML_BehaviorSelector *, BML_BehaviorRun *outRun,
                                      BML_BehaviorRunInfo *info, BML_BehaviorStatus *) -> int {
            ++CallCounter();
            *outRun = reinterpret_cast<BML_BehaviorRun>(0x2);
            if (info) {
                info->StructSize = sizeof(*info);
                info->Kind = BML_BEHAVIOR_RUN_CALL;
                info->State = BML_BEHAVIOR_RUN_READY;
                info->Flags = 0;
                info->Prototype.StructSize = sizeof(info->Prototype);
                if (block) {
                    info->Prototype.Prototype = block->Prototype;
                    info->Prototype.Generation =
                        block->PrototypeGeneration ? block->PrototypeGeneration : 1;
                }
                info->Status.StructSize = sizeof(info->Status);
            }
            return BML_OK;
        }>::Call,
        .ReadRun = BML::Detail::Cdecl<[](BML_BehaviorRun, BML_BehaviorRunInfo *info,
                                         BML_BehaviorStatus *) -> int {
            if (info) {
                info->StructSize = sizeof(*info);
                info->Kind = BML_BEHAVIOR_RUN_CALL;
                info->State = BML_BEHAVIOR_RUN_READY;
                info->Flags = 0;
                info->Status.StructSize = sizeof(info->Status);
            }
            return BML_OK;
        }>::Call,
        .CloseRun = BML::Detail::Cdecl<[](BML_BehaviorRun) -> int { return BML_OK; }>::Call,
        .Inspect = &InspectImpl,
        .Reference = BML::Detail::Cdecl<[](BML_BehaviorSession, uint32_t object,
                                           BML_ObjectRef *outRef, BML_BehaviorStatus *) -> int {
            *outRef = {1u, object, 1u};
            return BML_OK;
        }>::Call,
        .ValidateBlock = BML::Detail::Cdecl<[](BML_BehaviorSession, const BML_BehaviorBlock *block,
                                               BML_BehaviorPrototypeRef *outPrototype,
                                               BML_BehaviorStatus *) -> int {
            if (outPrototype && block) {
                outPrototype->StructSize = sizeof(*outPrototype);
                outPrototype->Prototype = block->Prototype;
                outPrototype->Generation = 1;
            }
            return BML_OK;
        }>::Call,
        .AttachHook = BML::Detail::Cdecl<[](BML_BehaviorSession, BML_ObjectRef,
                                            const BML_BehaviorHookFunction *,
                                            const BML_BehaviorHookBlock *, BML_BehaviorRun *,
                                            BML_BehaviorRunInfo *, BML_BehaviorStatus *) -> int {
            return BML_OK;
        }>::Call,
        .ReadNodeState = &ReadNodeStateImpl,
        .ActivateNode = &ActivateNodeImpl,
        .ReadSlotValue = &ReadSlotValueImpl,
        .WriteSlotValue = &WriteSlotValueImpl,
    };
    return table;
}

} // namespace BML::Test::MockBehavior21
