#include "Api/BehaviorApi.h"

#include <cstdint>
#include <intrin.h>
#include <memory>
#include <new>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "Api/Behavior/Codec.h"
#include "Behavior/Blocks/HookBlock.h"
#include "Loader/ModContext.h"

namespace BML::Api::Behavior {
namespace {

using BML::Behavior::Internal::ActivateRequest;
using BML::Behavior::Internal::LiveNodeState;
using BML::Behavior::Internal::Phase;
using BML::Behavior::Internal::PlanCallbackState;
using BML::Behavior::Internal::PortQuery;
using BML::Behavior::Internal::ReleaseScope;
using BML::Behavior::Internal::SlotSource;
using BML::Behavior::Internal::SlotTarget;
namespace HookBlock = BML::Behavior::Internal::HookBlock;

template <typename Record>
void ClearRecord(Record *record) noexcept {
    if (!HasStructSize(record))
        return;
    const auto size = record->StructSize;
    *record = {};
    record->StructSize = size;
}

template <typename Value>
void ClearOutput(Value *out) noexcept {
    if (out)
        *out = {};
}

// Every entry checks its own pointers first. Enter then takes the
// ModContext lease, refuses every call off the game thread, runs body and
// writes the Status body leaves behind, including when body throws.
template <typename Body>
int Enter(BML_BehaviorStatus *status, Body &&body) noexcept {
    Status result;
    int code;
    try {
        ModContextLease context;
        if (!context) {
            code = BML_ERROR_FROZEN;
        } else if (!context->IsMainThread()) {
            code = BML_ERROR_WRONG_THREAD;
        } else {
            // Author Releases dropped by this call run once it is done.
            ReleaseScope releases;
            code = body(*context, result);
        }
    } catch (const std::bad_alloc &) {
        code = BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        code = BML_ERROR_FAIL;
    }
    WriteStatus(status, result);
    return code;
}

bool ReadSessionOwner(BML_BehaviorSession session, ModContext &context,
                      SessionOwner &out, Status &status) {
    status = context.BehaviorSessions().ReadOwner(SessionId(session), out);
    return static_cast<bool>(status);
}

int OpenRunResult(const BML::Behavior::Internal::OpenRun &opened,
                  BML_BehaviorRun *outRun, BML_BehaviorRunInfo *info,
                  Status &result) {
    result = opened.Result;
    if (!opened)
        return ResultCode(result);
    *outRun = RunHandle(opened.Id);
    WriteRunInfo(info, opened.Info);
    return BML_OK;
}

int BML_BEHAVIOR_CALL OpenSession(BML_ModContextHandle ctx,
                                  BML_BehaviorSession *outSession,
                                  BML_BehaviorStatus *status) {
    const void *caller = _ReturnAddress();
    ClearOutput(outSession);
    if (!PrepareStatus(status) || !outSession)
        return BML_ERROR_INVALID_PARAMETER;
    return Enter(status, [&](ModContext &context, Status &result) {
        if (!context.AreModsLoaded())
            return BML_ERROR_FROZEN;
        const auto owner = context.GetModLoader().GetBehaviorOwnerId(caller, ctx);
        if (owner.empty())
            return BML_ERROR_ACCESS_DENIED;
        std::uintptr_t id = 0;
        result = context.BehaviorSessions().OpenSession(owner, id);
        if (!result)
            return ResultCode(result);
        *outSession = SessionHandle(id);
        return BML_OK;
    });
}

int BML_BEHAVIOR_CALL CloseSession(BML_BehaviorSession session) {
    if (!session)
        return BML_ERROR_INVALID_HANDLE;
    return Enter(nullptr, [&](ModContext &context, Status &) {
        const std::uintptr_t id = SessionId(session);
        context.BehaviorSessions().CloseSession(id);
        context.BehaviorScripts().CloseSession(id);
        return BML_OK;
    });
}

enum class OpenKind { Call, Start, Spawn };

int OpenRunEntry(OpenKind kind, BML_BehaviorSession session,
                 BML_ObjectRef ownerReference,
                 const BML_BehaviorBlock *block,
                 const BML_BehaviorFramePolicy *frames,
                 const BML_BehaviorSelector *input,
                 BML_BehaviorRun *outRun,
                 BML_BehaviorRunInfo *info,
                 BML_BehaviorStatus *status) noexcept {
    ClearOutput(outRun);
    ClearRecord(info);
    if (!ValidOutputs(info, status) || !block || !frames || !outRun ||
        (kind != OpenKind::Spawn && !input))
        return BML_ERROR_INVALID_PARAMETER;
    if (!session)
        return BML_ERROR_INVALID_HANDLE;
    return Enter(status, [&](ModContext &context, Status &result) {
        BlockSpec spec;
        FrameRetention retention;
        if (!ReadBlock(*block, context, spec, result) ||
            !ReadFrames(*frames, retention, result))
            return ReadFailure(result, BML_ERROR_INVALID_PARAMETER);
        CKBeObject *owner = ReadOwner(ownerReference, context, result);
        if (ownerReference.Domain && !owner)
            return BML_ERROR_OBJECT_INVALID;
        Slot in;
        if (kind != OpenKind::Spawn &&
            !ReadSelector(*input, SlotKind::Input, CKGUID(), in, result))
            return BML_ERROR_INVALID_PARAMETER;

        Sessions &sessions = context.BehaviorSessions();
        const std::uintptr_t id = SessionId(session);
        const auto opened = kind == OpenKind::Call
            ? sessions.Call(id, owner, spec, in, retention)
            : kind == OpenKind::Start
                ? sessions.Start(id, owner, spec, in, retention)
                : sessions.Spawn(id, owner, spec, retention);
        return OpenRunResult(opened, outRun, info, result);
    });
}

int BML_BEHAVIOR_CALL Call(BML_BehaviorSession session, BML_ObjectRef owner,
                           const BML_BehaviorBlock *block,
                           const BML_BehaviorFramePolicy *frames,
                           const BML_BehaviorSelector *input,
                           BML_BehaviorRun *outRun,
                           BML_BehaviorRunInfo *info,
                           BML_BehaviorStatus *status) {
    return OpenRunEntry(OpenKind::Call, session, owner, block, frames, input,
                        outRun, info, status);
}

int BML_BEHAVIOR_CALL Start(BML_BehaviorSession session, BML_ObjectRef owner,
                            const BML_BehaviorBlock *block,
                            const BML_BehaviorFramePolicy *frames,
                            const BML_BehaviorSelector *input,
                            BML_BehaviorRun *outRun,
                            BML_BehaviorRunInfo *info,
                            BML_BehaviorStatus *status) {
    return OpenRunEntry(OpenKind::Start, session, owner, block, frames, input,
                        outRun, info, status);
}

int BML_BEHAVIOR_CALL Spawn(BML_BehaviorSession session, BML_ObjectRef owner,
                            const BML_BehaviorBlock *block,
                            const BML_BehaviorFramePolicy *frames,
                            BML_BehaviorRun *outRun,
                            BML_BehaviorRunInfo *info,
                            BML_BehaviorStatus *status) {
    return OpenRunEntry(OpenKind::Spawn, session, owner, block, frames, nullptr,
                        outRun, info, status);
}

int BML_BEHAVIOR_CALL AttachBlock(BML_BehaviorSession session,
                                  BML_ObjectRef graph,
                                  const BML_BehaviorBlock *block,
                                  const BML_BehaviorFramePolicy *frames,
                                  BML_BehaviorRun *outRun,
                                  BML_BehaviorRunInfo *info,
                                  BML_BehaviorStatus *status) {
    ClearOutput(outRun);
    ClearRecord(info);
    if (!ValidOutputs(info, status) || !block || !frames ||
        !outRun)
        return BML_ERROR_INVALID_PARAMETER;
    if (!session)
        return BML_ERROR_INVALID_HANDLE;
    return Enter(status, [&](ModContext &context, Status &result) {
        BlockSpec spec;
        FrameRetention retention;
        if (!ReadBlock(*block, context, spec, result) ||
            !ReadFrames(*frames, retention, result))
            return ReadFailure(result, BML_ERROR_INVALID_PARAMETER);
        CKBehavior *parent = ReadBehavior(graph, context, result);
        if (!parent)
            return BML_ERROR_OBJECT_INVALID;
        return OpenRunResult(
            context.BehaviorSessions().Attach(
                SessionId(session), parent, spec, retention),
            outRun, info, result);
    });
}

int BML_BEHAVIOR_CALL AttachHook(BML_BehaviorSession session,
                                 BML_ObjectRef graph,
                                 const BML_BehaviorHookFunction *hook,
                                 const BML_BehaviorHookBlock *block,
                                 BML_BehaviorRun *outRun,
                                 BML_BehaviorRunInfo *info,
                                 BML_BehaviorStatus *status) {
    ClearOutput(outRun);
    ClearRecord(info);
    if (!ValidOutputs(info, status) || !hook || !block ||
        !outRun)
        return BML_ERROR_INVALID_PARAMETER;
    if (!session)
        return BML_ERROR_INVALID_HANDLE;
    return Enter(status, [&](ModContext &context, Status &result) {
        if (!HasStructSize(block) || block->Inputs == 0 ||
            block->Inputs > BML_BEHAVIOR_HOOK_BLOCK_MAX_PORTS ||
            block->Outputs > BML_BEHAVIOR_HOOK_BLOCK_MAX_PORTS ||
            (block->Flags & ~std::uint32_t{
                 BML_BEHAVIOR_HOOK_BLOCK_MANUAL_OUTPUTS}) != 0) {
            result = InvalidValue(
                "A Hook Block needs 1 to 256 Ins, at most 256 Outs and "
                "known flags.");
            return BML_ERROR_INVALID_PARAMETER;
        }
        SessionOwner owner;
        if (!ReadSessionOwner(session, context, owner, result))
            return ResultCode(result);
        CKBehavior *parent = ReadBehavior(graph, context, result);
        if (!parent)
            return BML_ERROR_OBJECT_INVALID;
        HookBlock::Hook callback;
        result = ReadHook(hook, callback);
        if (!result)
            return ResultCode(result);
        std::shared_ptr<HookBlock::Binding> binding = callback.Bind();
        if (!binding) {
            result = {Error::CallbackFailed, CK_OK, CKBR_BEHAVIORERROR,
                      "The Hook callback could not be admitted."};
            return ResultCode(result);
        }
        // Closing the Session closes the callback before the Run close
        // reaches the Block.
        binding->AdmitThrough(owner.Admission);
        const BlockSpec spec = HookBlock::Make(
            std::move(binding), static_cast<int>(block->Inputs),
            static_cast<int>(block->Outputs),
            (block->Flags & BML_BEHAVIOR_HOOK_BLOCK_MANUAL_OUTPUTS) == 0);
        return OpenRunResult(
            context.BehaviorSessions().Attach(SessionId(session), parent, spec),
            outRun, info, result);
    });
}

int BML_BEHAVIOR_CALL Continue(BML_BehaviorRun run,
                              BML_BehaviorRunInfo *info,
                              BML_BehaviorStatus *status) {
    ClearRecord(info);
    if (!ValidOutputs(info, status))
        return BML_ERROR_INVALID_PARAMETER;
    if (!run)
        return BML_ERROR_INVALID_HANDLE;
    return Enter(status, [&](ModContext &context, Status &result) {
        Sessions &sessions = context.BehaviorSessions();
        result = sessions.Continue(RunId(run)).Detail;
        RunInfo current;
        if (result && sessions.ReadRun(RunId(run), current))
            WriteRunInfo(info, current);
        return ResultCode(result);
    });
}

int BML_BEHAVIOR_CALL Pulse(BML_BehaviorRun run,
                           const BML_BehaviorSelector *input,
                           std::uint32_t *admission,
                           BML_BehaviorRunInfo *info,
                           BML_BehaviorStatus *status) {
    ClearOutput(admission);
    ClearRecord(info);
    if (!ValidOutputs(info, status) || !input || !admission)
        return BML_ERROR_INVALID_PARAMETER;
    if (!run)
        return BML_ERROR_INVALID_HANDLE;
    return Enter(status, [&](ModContext &context, Status &result) {
        Slot in;
        if (!ReadSelector(*input, SlotKind::Input, CKGUID(), in, result))
            return BML_ERROR_INVALID_PARAMETER;
        Sessions &sessions = context.BehaviorSessions();
        RunResult pulsed = sessions.Pulse(RunId(run), in);
        result = std::move(pulsed.Detail);
        if (pulsed.Admission == AdmissionState::Failed)
            return ResultCode(result);
        *admission = pulsed.Admission == AdmissionState::Queued
            ? BML_BEHAVIOR_ADMISSION_QUEUED
            : BML_BEHAVIOR_ADMISSION_EXECUTED;
        RunInfo current;
        if (sessions.ReadRun(RunId(run), current))
            WriteRunInfo(info, current);
        return BML_OK;
    });
}

int BML_BEHAVIOR_CALL ReadRun(BML_BehaviorRun run,
                             BML_BehaviorRunInfo *info,
                             BML_BehaviorStatus *status) {
    ClearRecord(info);
    if (!ValidOutputs(info, status) || !info)
        return BML_ERROR_INVALID_PARAMETER;
    if (!run)
        return BML_ERROR_INVALID_HANDLE;
    return Enter(status, [&](ModContext &context, Status &result) {
        RunInfo current;
        result = context.BehaviorSessions().ReadRun(RunId(run), current);
        if (!result)
            return ResultCode(result);
        WriteRunInfo(info, current);
        return BML_OK;
    });
}

int BML_BEHAVIOR_CALL TakeFrames(
    BML_BehaviorRun run, BML_BehaviorRunFrame *headers,
    std::uint32_t headerCapacity, std::uint32_t headerStride,
    void *payload, std::uint32_t payloadCapacity,
    std::uint32_t *outHeaderCount, std::uint32_t *outPayloadSize,
    BML_BehaviorStatus *status) {
    ClearOutput(outHeaderCount);
    ClearOutput(outPayloadSize);
    if (!PrepareStatus(status) || !outHeaderCount || !outPayloadSize ||
        (headerCapacity && (!headers || headerStride < sizeof(*headers))) ||
        (payloadCapacity && !payload))
        return BML_ERROR_INVALID_PARAMETER;
    if (!run)
        return BML_ERROR_INVALID_HANDLE;
    return Enter(status, [&](ModContext &context, Status &) {
        std::shared_ptr<FrameStore> store =
            context.BehaviorSessions().Frames(RunId(run));
        if (!store)
            return BML_ERROR_INVALID_HANDLE;
        return WriteFrames(*store, headers, headerCapacity, headerStride,
                           payload, payloadCapacity, outHeaderCount,
                           outPayloadSize);
    });
}

int BML_BEHAVIOR_CALL CloseRun(BML_BehaviorRun run) {
    if (!run)
        return BML_ERROR_INVALID_HANDLE;
    return Enter(nullptr, [&](ModContext &context, Status &) {
        context.BehaviorSessions().CloseRun(RunId(run));
        return BML_OK;
    });
}

int BML_BEHAVIOR_CALL FindPrototypes(
    BML_BehaviorSession session, const BML_BehaviorPrototypeQuery *query,
    BML_BehaviorPrototypeInfo *prototypes, std::uint32_t prototypeCapacity,
    std::uint32_t prototypeStride, void *payload,
    std::uint32_t payloadCapacity, std::uint32_t *outPrototypeCount,
    std::uint32_t *outPayloadSize, BML_BehaviorStatus *status) {
    ClearOutput(outPrototypeCount);
    ClearOutput(outPayloadSize);
    if (!PrepareStatus(status) || !query ||
        !outPrototypeCount || !outPayloadSize ||
        (prototypeCapacity &&
         (!prototypes || prototypeStride < sizeof(*prototypes))) ||
        (payloadCapacity && !payload))
        return BML_ERROR_INVALID_PARAMETER;
    if (!session)
        return BML_ERROR_INVALID_HANDLE;
    return Enter(status, [&](ModContext &context, Status &result) {
        PrototypeQuery requested;
        if (!ReadPrototypeQuery(*query, requested, result))
            return BML_ERROR_INVALID_PARAMETER;
        std::vector<PrototypeInfo> found;
        result = context.BehaviorSessions().FindPrototypes(
            SessionId(session), requested, found);
        if (!result)
            return ResultCode(result);
        return WritePrototypes(found, prototypes, prototypeCapacity,
                               prototypeStride, payload, payloadCapacity,
                               outPrototypeCount, outPayloadSize);
    });
}

int BML_BEHAVIOR_CALL ReadDeclaredLayout(
    BML_BehaviorSession session, const BML_BehaviorPrototypeRef *prototype,
    BML_BehaviorLayout *layout, void *payload,
    std::uint32_t payloadCapacity, std::uint32_t *outPayloadSize,
    BML_BehaviorStatus *status) {
    ClearRecord(layout);
    ClearOutput(outPayloadSize);
    if (!PrepareStatus(status) || !HasStructSize(prototype) ||
        !HasStructSize(layout) || !outPayloadSize ||
        (payloadCapacity && !payload))
        return BML_ERROR_INVALID_PARAMETER;
    if (!session)
        return BML_ERROR_INVALID_HANDLE;
    return Enter(status, [&](ModContext &context, Status &result) {
        Layout source;
        result = context.BehaviorSessions().ReadDeclaredLayout(
            SessionId(session),
            PrototypeRef{Guid(prototype->Prototype), prototype->Generation},
            source);
        if (!result)
            return ResultCode(result);
        return WriteLayoutResult(source, layout, payload, payloadCapacity,
                                 outPayloadSize);
    });
}

int BML_BEHAVIOR_CALL ValidateBlock(BML_BehaviorSession session,
                                    const BML_BehaviorBlock *block,
                                    BML_BehaviorPrototypeRef *outPrototype,
                                    BML_BehaviorStatus *status) {
    ClearRecord(outPrototype);
    if (!PrepareStatus(status) || !block ||
        !HasStructSize(outPrototype))
        return BML_ERROR_INVALID_PARAMETER;
    if (!session)
        return BML_ERROR_INVALID_HANDLE;
    return Enter(status, [&](ModContext &context, Status &result) {
        // The identity checks come before ReadBlock resolves any object, so
        // a Block without a Prototype reports that rather than its Target.
        if (HasStructSize(block) && !Guid(block->Prototype).IsValid()) {
            result = {Error::PrototypeNotFound, CKERR_INVALIDPARAMETER,
                      CKBR_PARAMETERERROR, "A Block requires a Prototype GUID."};
            result.Details.Stage = Phase::PrototypeResolution;
            return BML_ERROR_INVALID_PARAMETER;
        }
        if (HasStructSize(block) &&
            block->Target.StructSize >= sizeof(block->Target) &&
            block->Target.Kind != BML_BEHAVIOR_TARGET_OWNER &&
            !Guid(block->Target.Type).IsValid()) {
            result = {Error::TargetInvalid, CKERR_INVALIDPARAMETER,
                      CKBR_PARAMETERERROR,
                      "An explicit Target requires a parameter type."};
            result.Details.Stage = Phase::TargetBinding;
            result.Details.Prototype = Guid(block->Prototype);
            return BML_ERROR_INVALID_PARAMETER;
        }
        BlockSpec spec;
        if (!ReadBlock(*block, context, spec, result))
            return ReadFailure(result, BML_ERROR_INVALID_PARAMETER);
        Layout declared;
        result = context.BehaviorSessions().ReadDeclaredLayout(
            SessionId(session),
            PrototypeRef{spec.Prototype(), spec.PrototypeGeneration()},
            declared);
        if (!result)
            return ResultCode(result);
        result = CheckDeclared(declared, spec, context.GetParameterManager());
        if (!result)
            return ResultCode(result);
        outPrototype->Prototype = Guid(declared.Prototype);
        outPrototype->Generation = declared.ProviderGeneration;
        return BML_OK;
    });
}

int BML_BEHAVIOR_CALL ReadLiveLayout(
    BML_BehaviorRun run, BML_BehaviorLayout *layout, void *payload,
    std::uint32_t payloadCapacity, std::uint32_t *outPayloadSize,
    BML_BehaviorStatus *status) {
    ClearRecord(layout);
    ClearOutput(outPayloadSize);
    if (!PrepareStatus(status) || !HasStructSize(layout) ||
        !outPayloadSize || (payloadCapacity && !payload))
        return BML_ERROR_INVALID_PARAMETER;
    if (!run)
        return BML_ERROR_INVALID_HANDLE;
    return Enter(status, [&](ModContext &context, Status &result) {
        Layout source;
        result = context.BehaviorSessions().ReadLiveLayout(RunId(run), source);
        if (!result)
            return ResultCode(result);
        return WriteLayoutResult(source, layout, payload, payloadCapacity,
                                 outPayloadSize);
    });
}

bool ReadView(std::uint32_t view, GraphView &out) noexcept {
    if (view == BML_BEHAVIOR_GRAPH_LOGICAL)
        out = GraphView::Logical;
    else if (view == BML_BEHAVIOR_GRAPH_LIVE)
        out = GraphView::Live;
    else
        return false;
    return true;
}

int BML_BEHAVIOR_CALL Inspect(
    BML_BehaviorSession session, BML_ObjectRef root, std::uint32_t view,
    BML_BehaviorGraph *graph, void *payload, std::uint32_t payloadCapacity,
    std::uint32_t *outPayloadSize, BML_BehaviorStatus *status) {
    ClearRecord(graph);
    ClearOutput(outPayloadSize);
    GraphView graphView;
    if (!PrepareStatus(status) || !HasStructSize(graph) ||
        !outPayloadSize || (payloadCapacity && !payload) ||
        !ReadView(view, graphView))
        return BML_ERROR_INVALID_PARAMETER;
    if (!session)
        return BML_ERROR_INVALID_HANDLE;
    return Enter(status, [&](ModContext &context, Status &result) {
        CKBehavior *native = ReadBehavior(root, context, result);
        if (!native)
            return BML_ERROR_OBJECT_INVALID;
        GraphModel source;
        result = context.BehaviorSessions().ReadGraph(
            SessionId(session), native, graphView, source);
        if (!result)
            return ResultCode(result);
        return WriteGraphResult(source, graph, payload, payloadCapacity,
                                outPayloadSize);
    });
}

int BML_BEHAVIOR_CALL InspectRun(
    BML_BehaviorRun run, std::uint32_t view, BML_BehaviorGraph *graph,
    void *payload, std::uint32_t payloadCapacity,
    std::uint32_t *outPayloadSize, BML_BehaviorStatus *status) {
    ClearRecord(graph);
    ClearOutput(outPayloadSize);
    GraphView graphView;
    if (!PrepareStatus(status) || !HasStructSize(graph) ||
        !outPayloadSize || (payloadCapacity && !payload) ||
        !ReadView(view, graphView))
        return BML_ERROR_INVALID_PARAMETER;
    if (!run)
        return BML_ERROR_INVALID_HANDLE;
    return Enter(status, [&](ModContext &context, Status &result) {
        GraphModel source;
        result = context.BehaviorSessions().ReadGraph(
            RunId(run), graphView, source);
        if (!result)
            return ResultCode(result);
        return WriteGraphResult(source, graph, payload, payloadCapacity,
                                outPayloadSize);
    });
}

int BML_BEHAVIOR_CALL ReadNodeLayout(
    BML_BehaviorSession session, BML_ObjectRef node,
    BML_BehaviorLayout *layout, void *payload,
    std::uint32_t payloadCapacity, std::uint32_t *outPayloadSize,
    BML_BehaviorStatus *status) {
    ClearRecord(layout);
    ClearOutput(outPayloadSize);
    if (!PrepareStatus(status) || !HasStructSize(layout) ||
        !outPayloadSize || (payloadCapacity && !payload))
        return BML_ERROR_INVALID_PARAMETER;
    if (!session)
        return BML_ERROR_INVALID_HANDLE;
    return Enter(status, [&](ModContext &context, Status &result) {
        CKBehavior *native = ReadBehavior(node, context, result);
        if (!native)
            return BML_ERROR_OBJECT_INVALID;
        Layout source;
        result = context.BehaviorSessions().ReadNodeLayout(
            SessionId(session), native, source);
        if (!result)
            return ResultCode(result);
        return WriteLayoutResult(source, layout, payload, payloadCapacity,
                                 outPayloadSize);
    });
}

int BML_BEHAVIOR_CALL ReadGraphValue(
    BML_BehaviorSession session, BML_ObjectRef node, std::uint32_t slotKind,
    std::uint64_t layoutGeneration,
    const BML_BehaviorSelector *slot, std::uint32_t read,
    BML_BehaviorGraphValue *value, void *payload,
    std::uint32_t payloadCapacity, std::uint32_t *outPayloadSize,
    BML_BehaviorStatus *status) {
    ClearRecord(value);
    ClearOutput(outPayloadSize);
    if (!PrepareStatus(status) || !slot ||
        !HasStructSize(value) || !outPayloadSize ||
        (payloadCapacity && !payload) ||
        read != BML_BEHAVIOR_READ_NON_FORCING)
        return BML_ERROR_INVALID_PARAMETER;
    if (!session)
        return BML_ERROR_INVALID_HANDLE;
    return Enter(status, [&](ModContext &context, Status &result) {
        SlotKind kind;
        if (!ReadDataSlotKind(slotKind, kind))
            return BML_ERROR_INVALID_PARAMETER;
        if (slot->Kind == BML_BEHAVIOR_SELECTOR_INDEX &&
            layoutGeneration == 0) {
            result = InvalidValue(
                "An indexed graph port requires its Layout generation.");
            return BML_ERROR_INVALID_PARAMETER;
        }
        Slot selector;
        if (!ReadSelector(*slot, kind, CKGUID(), selector, result))
            return BML_ERROR_INVALID_PARAMETER;
        CKBehavior *native = ReadBehavior(node, context, result);
        if (!native)
            return BML_ERROR_OBJECT_INVALID;
        GraphValue source;
        result = context.BehaviorSessions().ReadGraphValue(
            SessionId(session), native, layoutGeneration, selector,
            ReadMode::NonForcing, source);
        if (!result)
            return ResultCode(result);
        return WriteGraphValueResult(source, value, payload,
                                     payloadCapacity, outPayloadSize);
    });
}

int BML_BEHAVIOR_CALL OpenWatch(
    BML_BehaviorSession session, const BML_BehaviorWatchSpec *source,
    const BML_BehaviorWatchFunction *callback,
    BML_BehaviorWatch *outWatch, BML_BehaviorStatus *status) {
    ClearOutput(outWatch);
    if (!PrepareStatus(status) || !HasStructSize(source) ||
        !HasStructSize(callback) || !outWatch || !callback->Invoke ||
        (!!callback->Retain != !!callback->Release))
        return BML_ERROR_INVALID_PARAMETER;
    if (!session)
        return BML_ERROR_INVALID_HANDLE;
    return Enter(status, [&](ModContext &context, Status &result) {
        WatchSpec spec;
        CKBehavior *root = nullptr;
        CKBehavior *node = nullptr;
        const int read =
            ReadWatchSpec(*source, context, spec, root, node, result);
        if (read != BML_OK)
            return read;
        PlanCallbackState state = callback->Retain
            ? PlanCallbackState::Retained(
                  callback->State, callback->Retain, callback->Release)
            : PlanCallbackState::Static(callback->State);
        std::uintptr_t id = 0;
        result = context.BehaviorSessions().OpenWatch(
            SessionId(session), root, node, std::move(spec), std::move(state),
            WatchThunk(context, *callback), id);
        if (!result)
            return ResultCode(result);
        *outWatch = WatchHandle(id);
        return BML_OK;
    });
}

int BML_BEHAVIOR_CALL CloseWatch(BML_BehaviorWatch watch) {
    if (!watch)
        return BML_ERROR_INVALID_HANDLE;
    return Enter(nullptr, [&](ModContext &context, Status &) {
        context.BehaviorSessions().CloseWatch(WatchId(watch));
        return BML_OK;
    });
}

int BML_BEHAVIOR_CALL ReadWatch(BML_BehaviorWatch watch,
                                BML_BehaviorWatchInfo *info,
                                BML_BehaviorStatus *status) {
    ClearRecord(info);
    if (!PrepareStatus(status) || !HasStructSize(info))
        return BML_ERROR_INVALID_PARAMETER;
    if (!watch)
        return BML_ERROR_INVALID_HANDLE;
    return Enter(status, [&](ModContext &context, Status &result) {
        BML::Behavior::Internal::WatchInfo current;
        result = context.BehaviorSessions().ReadWatch(WatchId(watch), current);
        if (!result)
            return ResultCode(result);
        WriteWatchInfo(info, current);
        return BML_OK;
    });
}

int BML_BEHAVIOR_CALL Set(
    BML_BehaviorRun run, const BML_BehaviorSlotRef *slot,
    const BML_BehaviorValue *value, std::uint64_t *outLayoutGeneration,
    BML_BehaviorStatus *status) {
    ClearOutput(outLayoutGeneration);
    if (!PrepareStatus(status) || !HasStructSize(slot) ||
        !HasStructSize(value) || !outLayoutGeneration)
        return BML_ERROR_INVALID_PARAMETER;
    if (!run)
        return BML_ERROR_INVALID_HANDLE;
    return Enter(status, [&](ModContext &context, Status &result) {
        Slot target;
        Parameter::Binding binding;
        if (!ReadLiveSlot(*slot, target, result) ||
            !ReadValue(*value, context, binding, result))
            return ReadFailure(result);
        result = context.BehaviorSessions().Set(
            RunId(run), slot->LayoutGeneration, target, binding,
            *outLayoutGeneration);
        return ResultCode(result);
    });
}

int BML_BEHAVIOR_CALL Bind(
    BML_BehaviorRun run, const BML_BehaviorSlotRef *slot,
    const BML_BehaviorValueRef *source, std::uint32_t relation,
    std::uint64_t *outLayoutGeneration, BML_BehaviorStatus *status) {
    ClearOutput(outLayoutGeneration);
    if (!PrepareStatus(status) || !HasStructSize(slot) ||
        !HasStructSize(source) || !outLayoutGeneration)
        return BML_ERROR_INVALID_PARAMETER;
    if (!run)
        return BML_ERROR_INVALID_HANDLE;
    return Enter(status, [&](ModContext &context, Status &result) {
        Slot targetSlot;
        Slot sourceSlot;
        SlotKind sourceKind;
        if (!ReadLiveSlot(*slot, targetSlot, result) ||
            !ReadSlotKind(source->Kind, sourceKind) ||
            (source->Slot.Kind == BML_BEHAVIOR_SELECTOR_INDEX &&
             source->LayoutGeneration == 0) ||
            !ReadSelector(source->Slot, sourceKind, CKGUID(),
                          sourceSlot, result)) {
            if (result)
                result = InvalidValue("A Behavior Bind source is invalid.");
            return ResultCode(result);
        }
        Parameter::BindingKind nativeRelation;
        if (relation == BML_BEHAVIOR_VALUE_DIRECT) {
            nativeRelation = Parameter::BindingKind::Direct;
        } else if (relation == BML_BEHAVIOR_VALUE_SHARED) {
            nativeRelation = Parameter::BindingKind::Shared;
        } else {
            result = InvalidValue(
                "Behavior Bind accepts direct or shared source semantics.");
            return ResultCode(result);
        }
        CKBehavior *native = ReadBehavior(source->Node, context, result);
        if (!native)
            return BML_ERROR_OBJECT_INVALID;
        result = context.BehaviorSessions().Bind(
            RunId(run), slot->LayoutGeneration, targetSlot, native,
            source->LayoutGeneration, sourceSlot, nativeRelation,
            *outLayoutGeneration);
        return ResultCode(result);
    });
}

int BML_BEHAVIOR_CALL Configure(
    BML_BehaviorRun run, const BML_BehaviorSettingStage *stages,
    std::uint32_t stageCount, std::uint64_t *outLayoutGeneration,
    BML_BehaviorStatus *status) {
    ClearOutput(outLayoutGeneration);
    if (!PrepareStatus(status) || !stages || stageCount == 0 ||
        !outLayoutGeneration)
        return BML_ERROR_INVALID_PARAMETER;
    if (!run)
        return BML_ERROR_INVALID_HANDLE;
    return Enter(status, [&](ModContext &context, Status &result) {
        BlockSpec settings;
        for (std::uint32_t index = 0; index < stageCount; ++index) {
            const BML_BehaviorSettingStage &stage = stages[index];
            if (!HasStructSize(&stage)) {
                result = InvalidValue(
                    "A Behavior Setting stage has an unsupported StructSize.");
                return ResultCode(result);
            }
            if (index)
                settings.NextSettingStage();
            if (!ReadBindings(stage.Settings, stage.SettingCount,
                              SlotKind::Setting, context, settings, result))
                return ReadFailure(result);
        }
        result = context.BehaviorSessions().Configure(
            RunId(run), settings, *outLayoutGeneration);
        return ResultCode(result);
    });
}

int BML_BEHAVIOR_CALL SubmitPlan(
    BML_BehaviorSession session, const BML_BehaviorPlanSpec *spec,
    BML_BehaviorPlan *outPlan, BML_BehaviorPlanInfo *info,
    BML_BehaviorStatus *status) {
    ClearOutput(outPlan);
    ClearRecord(info);
    if (!PrepareStatus(status) || !HasStructSize(spec) ||
        !outPlan || (info && !HasStructSize(info)) || !spec->EditCount ||
        !spec->Edits)
        return BML_ERROR_INVALID_PARAMETER;
    if (!session)
        return BML_ERROR_INVALID_HANDLE;
    return Enter(status, [&](ModContext &context, Status &result) {
        std::string name;
        if (!ReadString(spec->Name, name) || name.empty())
            return BML_ERROR_INVALID_PARAMETER;
        SessionOwner owner;
        if (!ReadSessionOwner(session, context, owner, result))
            return ResultCode(result);
        std::vector<Installations::Rule> rules;
        result = ReadScriptEdits(spec->Edits, spec->EditCount, context, rules);
        if (!result)
            return ReadFailure(result);

        Installations &installations = context.BehaviorInstallations();
        std::uintptr_t id = 0;
        result = installations.SubmitEdit(owner, std::move(name), false,
                                          {}, std::move(rules), id);
        if (!result)
            return ResultCode(result);
        *outPlan = PlanHandleOf(id);
        PlanInfo read;
        if (info && installations.ReadPlan(owner, installations.SubmittedPlan(owner, id), read))
            WritePlanInfo(info, read);
        return BML_OK;
    });
}

int BML_BEHAVIOR_CALL ReadPlan(
    BML_BehaviorSession session, BML_BehaviorPlan plan,
    BML_BehaviorPlanInfo *info, BML_BehaviorStatus *status) {
    ClearRecord(info);
    if (!PrepareStatus(status) || !HasStructSize(info))
        return BML_ERROR_INVALID_PARAMETER;
    if (!session || !plan)
        return BML_ERROR_INVALID_HANDLE;
    return Enter(status, [&](ModContext &context, Status &result) {
        SessionOwner owner;
        if (!ReadSessionOwner(session, context, owner, result))
            return ResultCode(result);
        PlanInfo read;
        result = context.BehaviorInstallations().ReadPlan(
            owner, context.BehaviorInstallations().SubmittedPlan(owner, PlanIdOf(plan)), read);
        if (!result)
            return ResultCode(result);
        WritePlanInfo(info, read);
        return BML_OK;
    });
}

int BML_BEHAVIOR_CALL ReadPlanFailures(
    BML_BehaviorSession session, BML_BehaviorPlan plan,
    BML_BehaviorFailures *failures, BML_BehaviorStatus *status) {
    ClearRecord(failures);
    if (!PrepareStatus(status) ||
        !HasStructSize(failures))
        return BML_ERROR_INVALID_PARAMETER;
    if (!session || !plan)
        return BML_ERROR_INVALID_HANDLE;
    return Enter(status, [&](ModContext &context, Status &result) {
        SessionOwner owner;
        if (!ReadSessionOwner(session, context, owner, result))
            return ResultCode(result);
        PlanInfo read;
        result = context.BehaviorInstallations().ReadPlan(
            owner, context.BehaviorInstallations().SubmittedPlan(owner, PlanIdOf(plan)), read);
        if (!result)
            return ResultCode(result);
        WriteFailures(failures, read.ApplyFailure, read.RestoreFailure);
        return BML_OK;
    });
}

int BML_BEHAVIOR_CALL ReadPlanInstances(
    BML_BehaviorSession session, BML_BehaviorPlan plan,
    BML_BehaviorPlanInstance *instances,
    std::uint32_t instanceCapacity, std::uint32_t instanceStride,
    std::uint32_t *outInstanceCount, BML_BehaviorStatus *status) {
    ClearOutput(outInstanceCount);
    if (!PrepareStatus(status) || !outInstanceCount ||
        (instanceCapacity &&
         (!instances || instanceStride < sizeof(*instances))))
        return BML_ERROR_INVALID_PARAMETER;
    if (!session || !plan)
        return BML_ERROR_INVALID_HANDLE;
    return Enter(status, [&](ModContext &context, Status &result) {
        SessionOwner owner;
        if (!ReadSessionOwner(session, context, owner, result))
            return ResultCode(result);
        std::vector<Installations::PlanInstance> found;
        result = context.BehaviorInstallations().ReadPlanInstances(
            owner, context.BehaviorInstallations().SubmittedPlan(owner, PlanIdOf(plan)), found);
        if (!result)
            return ResultCode(result);
        return WritePlanInstances(found, instances, instanceCapacity,
                                  instanceStride, outInstanceCount);
    });
}

int BML_BEHAVIOR_CALL ClosePlan(BML_BehaviorSession session,
                                BML_BehaviorPlan plan) {
    if (!session || !plan)
        return BML_ERROR_INVALID_HANDLE;
    return Enter(nullptr, [&](ModContext &context, Status &result) {
        SessionOwner owner;
        if (!ReadSessionOwner(session, context, owner, result))
            return ResultCode(result);
        auto &edits = context.BehaviorInstallations();
        const auto id = PlanIdOf(plan);
        return edits.SubmittedPlan(owner, id) ? ResultCode(edits.CloseSubmission(owner, id)) : BML_OK;
    });
}

int BML_BEHAVIOR_CALL SetPlanActive(
    BML_BehaviorSession session, BML_BehaviorPlan plan,
    std::uint32_t active, BML_BehaviorPlanInfo *info,
    BML_BehaviorStatus *status) {
    ClearRecord(info);
    if (!PrepareStatus(status) || active > 1 ||
        (info && !HasStructSize(info)))
        return BML_ERROR_INVALID_PARAMETER;
    if (!session || !plan)
        return BML_ERROR_INVALID_HANDLE;
    return Enter(status, [&](ModContext &context, Status &result) {
        SessionOwner owner;
        if (!ReadSessionOwner(session, context, owner, result))
            return ResultCode(result);
        Installations &installations = context.BehaviorInstallations();
        if (!installations.SubmittedPlan(owner, PlanIdOf(plan)))
            return BML_ERROR_INVALID_HANDLE;
        result = installations.SetSubmissionEnabled(owner, PlanIdOf(plan), active != 0);
        PlanInfo read;
        if (result && info && installations.ReadPlan(owner, context.BehaviorInstallations().SubmittedPlan(owner, PlanIdOf(plan)), read))
            WritePlanInfo(info, read);
        return ResultCode(result);
    });
}

int BML_BEHAVIOR_CALL ReplacePlan(
    BML_BehaviorSession session, BML_BehaviorPlan plan,
    const BML_BehaviorScriptEdit *edits, std::uint32_t editCount,
    BML_BehaviorPlanInfo *info, BML_BehaviorStatus *status) {
    ClearRecord(info);
    if (!PrepareStatus(status) ||
        (info && !HasStructSize(info)))
        return BML_ERROR_INVALID_PARAMETER;
    if (!session || !plan)
        return BML_ERROR_INVALID_HANDLE;
    return Enter(status, [&](ModContext &context, Status &result) {
        SessionOwner owner;
        if (!ReadSessionOwner(session, context, owner, result))
            return ResultCode(result);
        Installations &installations = context.BehaviorInstallations();
        std::vector<Installations::Rule> rules;
        result = ReadScriptEdits(edits, editCount, context, rules);
        const bool decoded = static_cast<bool>(result);
        if (decoded)
            result = installations.ReplaceSubmission(owner, PlanIdOf(plan), {}, std::move(rules));
        PlanInfo read;
        if (result && info && installations.ReadPlan(owner, context.BehaviorInstallations().SubmittedPlan(owner, PlanIdOf(plan)), read))
            WritePlanInfo(info, read);
        return decoded ? ResultCode(result) : ReadFailure(result);
    });
}

int BML_BEHAVIOR_CALL ApplyPatch(
    BML_BehaviorSession session, const BML_BehaviorPatchSpec *spec,
    BML_BehaviorPatch *outPatch, BML_BehaviorPatchInfo *info,
    BML_BehaviorStatus *status) {
    ClearOutput(outPatch);
    ClearRecord(info);
    if (!PrepareStatus(status) || !HasStructSize(spec) ||
        !outPatch || (info && !HasStructSize(info)) || !spec->EditCount ||
        !spec->Edits)
        return BML_ERROR_INVALID_PARAMETER;
    if (!session)
        return BML_ERROR_INVALID_HANDLE;
    return Enter(status, [&](ModContext &context, Status &result) {
        std::string name;
        if (!ReadString(spec->Name, name) || name.empty())
            return BML_ERROR_INVALID_PARAMETER;
        SessionOwner owner;
        if (!ReadSessionOwner(session, context, owner, result))
            return ResultCode(result);
        std::vector<Installations::Target> targets;
        result = ReadGraphEdits(spec->Edits, spec->EditCount, context,
                                targets);
        if (!result)
            return ReadFailure(result);

        Installations &installations = context.BehaviorInstallations();
        std::uintptr_t id = 0;
        result = installations.SubmitEdit(owner, std::move(name), false,
                                          std::move(targets), {}, id);
        if (!result) {
            if (id)
                (void)installations.CloseSubmission(owner, id);
            return ResultCode(result);
        }
        *outPatch = PatchHandleOf(id);
        PatchInfo read;
        if (info && installations.Read(owner, installations.SubmittedPatch(owner, id), read))
            WritePatchInfo(info, read);
        return BML_OK;
    });
}

int BML_BEHAVIOR_CALL ReadPatch(
    BML_BehaviorSession session, BML_BehaviorPatch patch,
    BML_BehaviorPatchInfo *info, BML_BehaviorStatus *status) {
    ClearRecord(info);
    if (!PrepareStatus(status) || !HasStructSize(info))
        return BML_ERROR_INVALID_PARAMETER;
    if (!session || !patch)
        return BML_ERROR_INVALID_HANDLE;
    return Enter(status, [&](ModContext &context, Status &result) {
        SessionOwner owner;
        if (!ReadSessionOwner(session, context, owner, result))
            return ResultCode(result);
        PatchInfo read;
        result = context.BehaviorInstallations().Read(
            owner, context.BehaviorInstallations().SubmittedPatch(owner, PatchIdOf(patch)), read);
        if (!result)
            return ResultCode(result);
        WritePatchInfo(info, read);
        return BML_OK;
    });
}

int BML_BEHAVIOR_CALL ReadPatchFailures(
    BML_BehaviorSession session, BML_BehaviorPatch patch,
    BML_BehaviorFailures *failures, BML_BehaviorStatus *status) {
    ClearRecord(failures);
    if (!PrepareStatus(status) ||
        !HasStructSize(failures))
        return BML_ERROR_INVALID_PARAMETER;
    if (!session || !patch)
        return BML_ERROR_INVALID_HANDLE;
    return Enter(status, [&](ModContext &context, Status &result) {
        SessionOwner owner;
        if (!ReadSessionOwner(session, context, owner, result))
            return ResultCode(result);
        PatchInfo read;
        result = context.BehaviorInstallations().Read(
            owner, context.BehaviorInstallations().SubmittedPatch(owner, PatchIdOf(patch)), read);
        if (!result)
            return ResultCode(result);
        WriteFailures(failures, read.ApplyFailure, read.RestoreFailure);
        return BML_OK;
    });
}

int BML_BEHAVIOR_CALL ClosePatch(BML_BehaviorSession session,
                                 BML_BehaviorPatch patch) {
    if (!session || !patch)
        return BML_ERROR_INVALID_HANDLE;
    return Enter(nullptr, [&](ModContext &context, Status &result) {
        SessionOwner owner;
        if (!ReadSessionOwner(session, context, owner, result))
            return ResultCode(result);
        auto &edits = context.BehaviorInstallations();
        const auto id = PatchIdOf(patch);
        return edits.SubmittedPatch(owner, id) ? ResultCode(edits.CloseSubmission(owner, id)) : BML_OK;
    });
}

int BML_BEHAVIOR_CALL SetPatchActive(
    BML_BehaviorSession session, BML_BehaviorPatch patch,
    std::uint32_t active, BML_BehaviorPatchInfo *info,
    BML_BehaviorStatus *status) {
    ClearRecord(info);
    if (!PrepareStatus(status) || active > 1 ||
        (info && !HasStructSize(info)))
        return BML_ERROR_INVALID_PARAMETER;
    if (!session || !patch)
        return BML_ERROR_INVALID_HANDLE;
    return Enter(status, [&](ModContext &context, Status &result) {
        SessionOwner owner;
        if (!ReadSessionOwner(session, context, owner, result))
            return ResultCode(result);
        Installations &installations = context.BehaviorInstallations();
        if (!installations.SubmittedPatch(owner, PatchIdOf(patch)))
            return BML_ERROR_INVALID_HANDLE;
        result = installations.SetSubmissionEnabled(owner, PatchIdOf(patch), active != 0);
        PatchInfo read;
        if (result && info && installations.Read(owner, context.BehaviorInstallations().SubmittedPatch(owner, PatchIdOf(patch)), read))
            WritePatchInfo(info, read);
        return ResultCode(result);
    });
}

int BML_BEHAVIOR_CALL ReplacePatch(
    BML_BehaviorSession session, BML_BehaviorPatch patch,
    const BML_BehaviorGraphEdit *edits, std::uint32_t editCount,
    BML_BehaviorPatchInfo *info, BML_BehaviorStatus *status) {
    ClearRecord(info);
    if (!PrepareStatus(status) ||
        (info && !HasStructSize(info)))
        return BML_ERROR_INVALID_PARAMETER;
    if (!session || !patch)
        return BML_ERROR_INVALID_HANDLE;
    return Enter(status, [&](ModContext &context, Status &result) {
        SessionOwner owner;
        if (!ReadSessionOwner(session, context, owner, result))
            return ResultCode(result);
        Installations &installations = context.BehaviorInstallations();
        std::vector<Installations::Target> targets;
        result = ReadGraphEdits(edits, editCount, context, targets);
        const bool decoded = static_cast<bool>(result);
        if (decoded)
            result = installations.ReplaceSubmission(owner, PatchIdOf(patch), std::move(targets), {});
        PatchInfo read;
        if (result && info && installations.Read(owner, context.BehaviorInstallations().SubmittedPatch(owner, PatchIdOf(patch)), read))
            WritePatchInfo(info, read);
        return decoded ? ResultCode(result) : ReadFailure(result);
    });
}

int BML_BEHAVIOR_CALL Reference(BML_BehaviorSession session,
                                std::uint32_t object,
                                BML_ObjectRef *outReference,
                                BML_BehaviorStatus *status) {
    ClearOutput(outReference);
    if (!PrepareStatus(status) || !outReference)
        return BML_ERROR_INVALID_PARAMETER;
    if (!session)
        return BML_ERROR_INVALID_HANDLE;
    return Enter(status, [&](ModContext &context, Status &result) {
        SessionOwner owner;
        if (!ReadSessionOwner(session, context, owner, result))
            return ResultCode(result);
        CKContext *ck = context.GetCKContext();
        CKObject *found = ck && object
            ? ck->GetObject(static_cast<CK_ID>(object)) : nullptr;
        if (!found || found->IsToBeDeleted())
            return BML_ERROR_NOT_FOUND;
        const BML_ObjectRef issued = context.ObjectRefs().Issue(found);
        if (!issued.Domain)
            return BML_ERROR_FAIL;
        *outReference = issued;
        return BML_OK;
    });
}

BML_ObjectRef PublicRef(
    const BML::Behavior::Internal::ObjectRef &from) noexcept {
    return {from.Domain, from.Slot, from.Generation};
}

int BML_BEHAVIOR_CALL ResolvePatchNode(BML_BehaviorSession session,
                                      BML_BehaviorPatch patch,
                                      const BML_BehaviorNodeRef *node,
                                      BML_ObjectRef *outNode,
                                      BML_BehaviorStatus *status) {
    ClearOutput(outNode);
    if (!PrepareStatus(status) || !node || !outNode)
        return BML_ERROR_INVALID_PARAMETER;
    if (!session || !patch)
        return BML_ERROR_INVALID_HANDLE;
    return Enter(status, [&](ModContext &context, Status &result) {
        Installations::SymbolRef selected;
        if (!ReadNodeRef(*node, selected, result))
            return BML_ERROR_INVALID_PARAMETER;
        SessionOwner owner;
        if (!ReadSessionOwner(session, context, owner, result))
            return ResultCode(result);
        BML::Behavior::Internal::ObjectRef resolved;
        result = context.BehaviorInstallations().ResolveNode(
            owner, context.BehaviorInstallations().SubmittedPatch(owner, PatchIdOf(patch)), selected, resolved);
        if (!result)
            return ResultCode(result);
        *outNode = PublicRef(resolved);
        return BML_OK;
    });
}

int BML_BEHAVIOR_CALL ResolvePlanInstanceNode(
    BML_BehaviorSession session, BML_BehaviorPlan plan,
    const BML_BehaviorPlanInstance *instance,
    const BML_BehaviorNodeRef *node, BML_ObjectRef *outNode,
    BML_BehaviorStatus *status) {
    ClearOutput(outNode);
    if (!PrepareStatus(status) || !instance ||
        !node || !outNode)
        return BML_ERROR_INVALID_PARAMETER;
    if (!session || !plan)
        return BML_ERROR_INVALID_HANDLE;
    return Enter(status, [&](ModContext &context, Status &result) {
        Installations::PlanInstance selected;
        Installations::SymbolRef selectedNode;
        if (!ReadPlanInstance(*instance, selected, result) ||
            !ReadNodeRef(*node, selectedNode, result))
            return BML_ERROR_INVALID_PARAMETER;
        SessionOwner owner;
        if (!ReadSessionOwner(session, context, owner, result))
            return ResultCode(result);
        BML::Behavior::Internal::ObjectRef resolved;
        result = context.BehaviorInstallations().ResolvePlanNode(
            owner, context.BehaviorInstallations().SubmittedPlan(owner, PlanIdOf(plan)), selected, selectedNode, resolved);
        if (!result)
            return ResultCode(result);
        *outNode = PublicRef(resolved);
        return BML_OK;
    });
}

int BML_BEHAVIOR_CALL ReadPatchValue(
    BML_BehaviorSession session, BML_BehaviorPatch patch,
    const BML_BehaviorPortRef *port, BML_BehaviorGraphValue *value,
    void *payload, std::uint32_t payloadCapacity,
    std::uint32_t *outPayloadSize, BML_BehaviorStatus *status) {
    ClearRecord(value);
    ClearOutput(outPayloadSize);
    if (!PrepareStatus(status) || !port ||
        !HasStructSize(value) || !outPayloadSize ||
        (payloadCapacity && !payload))
        return BML_ERROR_INVALID_PARAMETER;
    if (!session || !patch)
        return BML_ERROR_INVALID_HANDLE;
    return Enter(status, [&](ModContext &context, Status &result) {
        Installations::PortQuery selected;
        if (!ReadPortQuery(*port, selected, result))
            return BML_ERROR_INVALID_PARAMETER;
        SessionOwner owner;
        if (!ReadSessionOwner(session, context, owner, result))
            return ResultCode(result);
        GraphValue read;
        result = context.BehaviorInstallations().ReadValue(
            owner, context.BehaviorInstallations().SubmittedPatch(owner, PatchIdOf(patch)), selected, read);
        if (!result)
            return ResultCode(result);
        return WriteGraphValueResult(read, value, payload, payloadCapacity,
                                     outPayloadSize);
    });
}

int BML_BEHAVIOR_CALL WritePatchValue(
    BML_BehaviorSession session, BML_BehaviorPatch patch,
    const BML_BehaviorPortRef *port, const BML_BehaviorValue *value,
    BML_BehaviorStatus *status) {
    if (!PrepareStatus(status) || !port || !value)
        return BML_ERROR_INVALID_PARAMETER;
    if (!session || !patch)
        return BML_ERROR_INVALID_HANDLE;
    return Enter(status, [&](ModContext &context, Status &result) {
        Installations::PortQuery selected;
        Parameter::Binding binding;
        if (!ReadPortQuery(*port, selected, result) ||
            !ReadValue(*value, context, binding, result))
            return ReadFailure(result, BML_ERROR_INVALID_PARAMETER);
        SessionOwner owner;
        if (!ReadSessionOwner(session, context, owner, result))
            return ResultCode(result);
        result = context.BehaviorInstallations().WriteValue(
            owner, context.BehaviorInstallations().SubmittedPatch(owner, PatchIdOf(patch)), selected, binding);
        return ResultCode(result);
    });
}

int BML_BEHAVIOR_CALL ReadPlanInstanceValue(
    BML_BehaviorSession session, BML_BehaviorPlan plan,
    const BML_BehaviorPlanInstance *instance,
    const BML_BehaviorPortRef *port, BML_BehaviorGraphValue *value,
    void *payload, std::uint32_t payloadCapacity,
    std::uint32_t *outPayloadSize, BML_BehaviorStatus *status) {
    ClearRecord(value);
    ClearOutput(outPayloadSize);
    if (!PrepareStatus(status) || !instance ||
        !port || !HasStructSize(value) || !outPayloadSize ||
        (payloadCapacity && !payload))
        return BML_ERROR_INVALID_PARAMETER;
    if (!session || !plan)
        return BML_ERROR_INVALID_HANDLE;
    return Enter(status, [&](ModContext &context, Status &result) {
        Installations::PlanInstance selected;
        Installations::PortQuery selectedPort;
        if (!ReadPlanInstance(*instance, selected, result) ||
            !ReadPortQuery(*port, selectedPort, result))
            return BML_ERROR_INVALID_PARAMETER;
        SessionOwner owner;
        if (!ReadSessionOwner(session, context, owner, result))
            return ResultCode(result);
        GraphValue read;
        result = context.BehaviorInstallations().ReadPlanValue(
            owner, context.BehaviorInstallations().SubmittedPlan(owner, PlanIdOf(plan)), selected, selectedPort, read);
        if (!result)
            return ResultCode(result);
        return WriteGraphValueResult(read, value, payload, payloadCapacity,
                                     outPayloadSize);
    });
}

int BML_BEHAVIOR_CALL WritePlanInstanceValue(
    BML_BehaviorSession session, BML_BehaviorPlan plan,
    const BML_BehaviorPlanInstance *instance,
    const BML_BehaviorPortRef *port, const BML_BehaviorValue *value,
    BML_BehaviorStatus *status) {
    if (!PrepareStatus(status) || !instance ||
        !port || !value)
        return BML_ERROR_INVALID_PARAMETER;
    if (!session || !plan)
        return BML_ERROR_INVALID_HANDLE;
    return Enter(status, [&](ModContext &context, Status &result) {
        Installations::PlanInstance selected;
        Installations::PortQuery selectedPort;
        Parameter::Binding binding;
        if (!ReadPlanInstance(*instance, selected, result) ||
            !ReadPortQuery(*port, selectedPort, result) ||
            !ReadValue(*value, context, binding, result))
            return ReadFailure(result, BML_ERROR_INVALID_PARAMETER);
        SessionOwner owner;
        if (!ReadSessionOwner(session, context, owner, result))
            return ResultCode(result);
        result = context.BehaviorInstallations().WritePlanValue(
            owner, context.BehaviorInstallations().SubmittedPlan(owner, PlanIdOf(plan)), selected, selectedPort, binding);
        return ResultCode(result);
    });
}

int BML_BEHAVIOR_CALL CreateScript(
    BML_BehaviorSession session, const BML_BehaviorScriptSpec *spec,
    BML_BehaviorScript *outScript, BML_BehaviorScriptInfo *info,
    BML_BehaviorStatus *status) {
    ClearOutput(outScript);
    ClearRecord(info);
    if (!PrepareStatus(status) || !HasStructSize(spec) ||
        !outScript || (info && !HasStructSize(info)) || !spec->Owner.Domain)
        return BML_ERROR_INVALID_PARAMETER;
    if (!session)
        return BML_ERROR_INVALID_HANDLE;
    return Enter(status, [&](ModContext &context, Status &result) {
        std::string name;
        if (!ReadNativeString(spec->Name, name))
            return BML_ERROR_INVALID_PARAMETER;
        SessionOwner owner;
        if (!ReadSessionOwner(session, context, owner, result))
            return ResultCode(result);
        Program body;
        result = DecodeProgram(spec->Program, context, body);
        if (!result)
            return ReadFailure(result);
        CKBeObject *nativeOwner = ReadOwner(spec->Owner, context, result);
        if (!nativeOwner)
            return BML_ERROR_OBJECT_INVALID;
        ScriptResult opened = context.BehaviorScripts().Create(
            owner, SessionId(session), nativeOwner, std::move(name),
            spec->Priority, std::move(body));
        result = opened.Result;
        if (!opened)
            return ResultCode(result);
        *outScript = ScriptHandle(opened.Id);
        WriteScriptInfo(info, opened.Info);
        return BML_OK;
    });
}

int BML_BEHAVIOR_CALL ReadScript(
    BML_BehaviorSession session, BML_BehaviorScript script,
    BML_BehaviorScriptInfo *info, BML_BehaviorStatus *status) {
    ClearRecord(info);
    if (!PrepareStatus(status) ||
        !HasStructSize(info))
        return BML_ERROR_INVALID_PARAMETER;
    if (!session || !script)
        return BML_ERROR_INVALID_HANDLE;
    return Enter(status, [&](ModContext &context, Status &result) {
        SessionOwner owner;
        if (!ReadSessionOwner(session, context, owner, result))
            return ResultCode(result);
        ScriptInfo read;
        result = context.BehaviorScripts().Read(
            owner, ScriptIdOf(script), read);
        if (!result)
            return ResultCode(result);
        WriteScriptInfo(info, read);
        return BML_OK;
    });
}

int BML_BEHAVIOR_CALL SetScriptActive(
    BML_BehaviorSession session, BML_BehaviorScript script,
    std::uint32_t active, std::uint32_t reset,
    BML_BehaviorScriptInfo *info, BML_BehaviorStatus *status) {
    ClearRecord(info);
    if (!PrepareStatus(status) ||
        (info && !HasStructSize(info)) || active > 1 || reset > 1 ||
        (!active && reset))
        return BML_ERROR_INVALID_PARAMETER;
    if (!session || !script)
        return BML_ERROR_INVALID_HANDLE;
    return Enter(status, [&](ModContext &context, Status &result) {
        SessionOwner owner;
        if (!ReadSessionOwner(session, context, owner, result))
            return ResultCode(result);
        ScriptInfo read;
        result = context.BehaviorScripts().SetActive(
            owner, ScriptIdOf(script), active != 0, reset != 0, read);
        if (!result)
            return ResultCode(result);
        WriteScriptInfo(info, read);
        return BML_OK;
    });
}

int BML_BEHAVIOR_CALL CloseScript(BML_BehaviorSession session,
                                  BML_BehaviorScript script) {
    if (!session || !script)
        return BML_ERROR_INVALID_HANDLE;
    return Enter(nullptr, [&](ModContext &context, Status &result) {
        SessionOwner owner;
        if (!ReadSessionOwner(session, context, owner, result))
            return ResultCode(result);
        return ResultCode(context.BehaviorScripts().Close(
            owner, ScriptIdOf(script)));
    });
}

int BML_BEHAVIOR_CALL SubmitEdit(
    BML_BehaviorSession session, const BML_BehaviorSubmissionSpec *spec,
    BML_BehaviorSubmission *out, BML_BehaviorStatus *status) {
    ClearOutput(out);
    if (!PrepareStatus(status) || !HasStructSize(spec) || !out ||
        (spec->Reserved & ~BML_BEHAVIOR_SUBMIT_DISABLED) || !spec->Count ||
        bool(spec->Graphs) == bool(spec->Scripts) ||
        (spec->Ownership != BML_BEHAVIOR_EDIT_OWNED_BY_GRAPH &&
         spec->Ownership != BML_BEHAVIOR_EDIT_OWNED_BY_SUBMISSION))
        return BML_ERROR_INVALID_PARAMETER;
    if (!session)
        return BML_ERROR_INVALID_HANDLE;
    return Enter(status, [&](ModContext &context, Status &result) {
        SessionOwner owner;
        std::string name;
        if (!ReadString(spec->Name, name) || name.empty())
            return BML_ERROR_INVALID_PARAMETER;
        if (!ReadSessionOwner(session, context, owner, result))
            return ResultCode(result);
        std::vector<Installations::Target> graphs;
        std::vector<Installations::Rule> scripts;
        result = spec->Graphs
            ? ReadGraphEdits(spec->Graphs, spec->Count, context, graphs)
            : ReadScriptEdits(spec->Scripts, spec->Count, context, scripts);
        if (!result)
            return ReadFailure(result);
        std::uintptr_t id = 0;
        auto &installations = context.BehaviorInstallations();
        result = installations.SubmitEdit(
            owner, std::move(name), spec->Ownership == BML_BEHAVIOR_EDIT_OWNED_BY_GRAPH,
            std::move(graphs), std::move(scripts), id,
            (spec->Reserved & BML_BEHAVIOR_SUBMIT_DISABLED) == 0);
        if (!result) {
            if (id)
                (void)installations.CloseSubmission(owner, id);
            return ResultCode(result);
        }
        *out = reinterpret_cast<BML_BehaviorSubmission>(id);
        return BML_OK;
    });
}

template <typename Action>
int InSubmission(BML_BehaviorSession session, BML_BehaviorSubmission submission,
                 BML_BehaviorStatus *status, Action action) {
    if (!PrepareStatus(status))
        return BML_ERROR_INVALID_PARAMETER;
    if (!session || !submission)
        return BML_ERROR_INVALID_HANDLE;
    return Enter(status, [&](ModContext &context, Status &result) {
        SessionOwner owner;
        if (!ReadSessionOwner(session, context, owner, result))
            return ResultCode(result);
        return action(context, owner, reinterpret_cast<std::uintptr_t>(submission), result);
    });
}

int BML_BEHAVIOR_CALL ReadSubmission(
    BML_BehaviorSession session, BML_BehaviorSubmission submission,
    BML_BehaviorSubmissionInfo *out, BML_BehaviorStatus *status) {
    if (!PrepareStatus(status) || !out || out->StructSize < BML_BEHAVIOR_SUBMISSION_INFO_1_2_SIZE)
        return BML_ERROR_INVALID_PARAMETER;
    out->State = 0;
    out->ApplyFailure = {};
    out->RestoreFailure = {};
    if (HasStructSize(out))
        out->RequestedEnabled = 0;
    return InSubmission(session, submission, status,
        [&](ModContext &context, const SessionOwner &owner, std::uintptr_t id, Status &result) {
            Installations::SubmissionInfo info;
            result = context.BehaviorInstallations().ReadSubmission(owner, id, info);
            if (result) {
                out->State = static_cast<std::uint32_t>(info.State);
                if (HasStructSize(out)) {
                    out->RequestedEnabled = info.RequestedEnabled;
                } else if (info.State == Installations::SubmissionState::Partial) {
                    out->State = info.ApplyFailure ? BML_BEHAVIOR_SUBMISSION_APPLIED
                                                   : BML_BEHAVIOR_SUBMISSION_FAILED;
                } else if (info.State == Installations::SubmissionState::Conflicted) {
                    out->State = BML_BEHAVIOR_SUBMISSION_FAILED;
                } else if (out->State > BML_BEHAVIOR_SUBMISSION_FAILED) {
                    out->State = BML_BEHAVIOR_SUBMISSION_PENDING;
                }
                out->ApplyFailure.StructSize = sizeof(out->ApplyFailure);
                out->RestoreFailure.StructSize = sizeof(out->RestoreFailure);
                WriteStatus(&out->ApplyFailure, info.ApplyFailure);
                WriteStatus(&out->RestoreFailure, info.RestoreFailure);
            }
            return ResultCode(result);
        });
}

int BML_BEHAVIOR_CALL CloseSubmission(
    BML_BehaviorSession session, BML_BehaviorSubmission submission,
    BML_BehaviorStatus *status) {
    return InSubmission(session, submission, status,
        [](ModContext &context, const SessionOwner &owner, std::uintptr_t id, Status &result) {
            result = context.BehaviorInstallations().CloseSubmission(owner, id);
            return ResultCode(result);
        });
}

BML_BehaviorInstallation WriteInstallation(const Installations::InstalledEdit &entry) {
    return {sizeof(BML_BehaviorInstallation), 0, PublicRef(entry.Value.Target),
            entry.Value.Id, entry.Value.World, entry.Value.Revision, entry.Binding};
}

int BML_BEHAVIOR_CALL FindInstallation(
    BML_BehaviorSession session, BML_BehaviorSubmission submission,
    BML_ObjectRef graph, std::uint64_t binding, BML_BehaviorInstallation *out,
    BML_BehaviorStatus *status) {
    ClearRecord(out);
    if (!PrepareStatus(status) || !HasStructSize(out))
        return BML_ERROR_INVALID_PARAMETER;
    return InSubmission(session, submission, status,
        [&](ModContext &context, const SessionOwner &owner, std::uintptr_t id, Status &result) {
            Installations::InstalledEdit found;
            result = context.BehaviorInstallations().FindInstallation(
                owner, id, {graph.Domain, graph.Slot, graph.Generation}, binding, found);
            if (result)
                *out = WriteInstallation(found);
            return ResultCode(result);
        });
}

Installations::InstalledEdit ReadInstallation(const BML_BehaviorInstallation &from) {
    return {{{from.Graph.Domain, from.Graph.Slot, from.Graph.Generation},
             from.Id, from.World, from.Revision}, from.Binding};
}

int BML_BEHAVIOR_CALL SetSubmissionEnabled(
    BML_BehaviorSession session, BML_BehaviorSubmission submission,
    std::uint32_t enabled, BML_BehaviorStatus *status) {
    if (!PrepareStatus(status) || enabled > 1)
        return BML_ERROR_INVALID_PARAMETER;
    return InSubmission(session, submission, status,
        [&](ModContext &context, const SessionOwner &owner, std::uintptr_t id, Status &result) {
            result = context.BehaviorInstallations().SetSubmissionEnabled(owner, id, enabled != 0);
            return ResultCode(result);
        });
}

int BML_BEHAVIOR_CALL ReplaceSubmission(
    BML_BehaviorSession session, BML_BehaviorSubmission submission,
    const BML_BehaviorSubmissionSpec *spec, BML_BehaviorStatus *status) {
    if (!PrepareStatus(status) || !HasStructSize(spec) || spec->Ownership || spec->Reserved || spec->Name.Data ||
        spec->Name.Length || !spec->Count || bool(spec->Graphs) == bool(spec->Scripts))
        return BML_ERROR_INVALID_PARAMETER;
    return InSubmission(session, submission, status,
        [&](ModContext &context, const SessionOwner &owner, std::uintptr_t id, Status &result) {
            std::vector<Installations::Target> graphs;
            std::vector<Installations::Rule> scripts;
            result = spec->Graphs
                ? ReadGraphEdits(spec->Graphs, spec->Count, context, graphs)
                : ReadScriptEdits(spec->Scripts, spec->Count, context, scripts);
            if (!result)
                return ReadFailure(result);
            result = context.BehaviorInstallations().ReplaceSubmission(
                owner, id, std::move(graphs), std::move(scripts));
            return ResultCode(result);
        });
}

int BML_BEHAVIOR_CALL ListInstallations(
    BML_BehaviorSession session, BML_BehaviorSubmission submission,
    BML_BehaviorInstallation *out, std::uint32_t capacity, std::uint32_t *count,
    BML_BehaviorStatus *status) {
    ClearOutput(count);
    if (!PrepareStatus(status) || !count || (capacity && !out))
        return BML_ERROR_INVALID_PARAMETER;
    return InSubmission(session, submission, status,
        [&](ModContext &context, const SessionOwner &owner, std::uintptr_t id, Status &result) {
            std::vector<Installations::InstalledEdit> entries;
            result = context.BehaviorInstallations().ListInstallations(owner, id, entries);
            if (!result)
                return ResultCode(result);
            *count = static_cast<std::uint32_t>(entries.size());
            if (capacity < *count)
                return BML_ERROR_BUFFER_TOO_SMALL;
            for (std::uint32_t i = 0; i < *count; ++i)
                out[i] = WriteInstallation(entries[i]);
            return BML_OK;
        });
}

int BML_BEHAVIOR_CALL ResolveInstallationNode(
    BML_BehaviorSession session, BML_BehaviorSubmission submission,
    const BML_BehaviorInstallation *installation, const BML_BehaviorNodeRef *node,
    BML_ObjectRef *out, BML_BehaviorStatus *status) {
    ClearOutput(out);
    if (!PrepareStatus(status) || !HasStructSize(installation) || installation->Reserved || !node || !out)
        return BML_ERROR_INVALID_PARAMETER;
    return InSubmission(session, submission, status,
        [&](ModContext &context, const SessionOwner &owner, std::uintptr_t id, Status &result) {
            Installations::SymbolRef selected;
            if (!ReadNodeRef(*node, selected, result))
                return ReadFailure(result);
            BML::Behavior::Internal::ObjectRef found;
            result = context.BehaviorInstallations().ResolveInstallationNode(
                owner, id, ReadInstallation(*installation), selected, found);
            if (result)
                *out = PublicRef(found);
            return ResultCode(result);
        });
}

int BML_BEHAVIOR_CALL ReadSubmissionBindings(
    BML_BehaviorSession session, BML_BehaviorSubmission submission,
    std::uint64_t *out, std::uint32_t capacity, std::uint32_t *count,
    BML_BehaviorStatus *status) {
    ClearOutput(count);
    if (!PrepareStatus(status) || !count || (capacity && !out))
        return BML_ERROR_INVALID_PARAMETER;
    return InSubmission(session, submission, status,
        [&](ModContext &context, const SessionOwner &owner, std::uintptr_t id, Status &result) {
            std::vector<std::uint64_t> bindings;
            result = context.BehaviorInstallations().ReadSubmissionBindings(owner, id, bindings);
            if (!result)
                return ResultCode(result);
            *count = static_cast<std::uint32_t>(bindings.size());
            if (capacity < *count)
                return BML_ERROR_BUFFER_TOO_SMALL;
            for (std::uint32_t i = 0; i < *count; ++i)
                out[i] = bindings[i];
            return BML_OK;
        });
}

int BML_BEHAVIOR_CALL ReadInstallationValue(
    BML_BehaviorSession session, BML_BehaviorSubmission submission,
    const BML_BehaviorInstallation *installation, const BML_BehaviorPortRef *port,
    BML_BehaviorGraphValue *value, void *payload, std::uint32_t capacity,
    std::uint32_t *size, BML_BehaviorStatus *status) {
    ClearRecord(value);
    ClearOutput(size);
    if (!PrepareStatus(status) || !HasStructSize(installation) || installation->Reserved || !port ||
        !HasStructSize(value) || !size || (capacity && !payload))
        return BML_ERROR_INVALID_PARAMETER;
    return InSubmission(session, submission, status,
        [&](ModContext &context, const SessionOwner &owner, std::uintptr_t id, Status &result) {
            Installations::PortQuery query;
            if (!ReadPortQuery(*port, query, result))
                return ReadFailure(result, BML_ERROR_INVALID_PARAMETER);
            GraphValue read;
            result = context.BehaviorInstallations().ReadInstallation(
                owner, id, ReadInstallation(*installation), query, read);
            if (!result)
                return ResultCode(result);
            return WriteGraphValueResult(read, value, payload, capacity, size);
        });
}

int WriteSubmissionValue(
    BML_BehaviorSession session, BML_BehaviorSubmission submission,
    const BML_BehaviorInstallation *installation, const BML_BehaviorPortRef *port,
    const BML_BehaviorValue *value, BML_BehaviorStatus *status) {
    if (!PrepareStatus(status) || !port || !value)
        return BML_ERROR_INVALID_PARAMETER;
    return InSubmission(session, submission, status,
        [&](ModContext &context, const SessionOwner &owner, std::uintptr_t id, Status &result) {
            Installations::PortQuery query;
            Parameter::Binding binding;
            if (!ReadPortQuery(*port, query, result) ||
                !ReadValue(*value, context, binding, result))
                return ReadFailure(result, BML_ERROR_INVALID_PARAMETER);
            auto &edits = context.BehaviorInstallations();
            result = installation
                ? edits.WriteInstallation(owner, id, ReadInstallation(*installation), query, binding)
                : edits.SetInputs(owner, id, {&query, 1}, binding);
            return ResultCode(result);
        });
}

int BML_BEHAVIOR_CALL WriteInstallationValue(
    BML_BehaviorSession session, BML_BehaviorSubmission submission,
    const BML_BehaviorInstallation *installation, const BML_BehaviorPortRef *port,
    const BML_BehaviorValue *value, BML_BehaviorStatus *status) {
    if (!PrepareStatus(status) || !HasStructSize(installation) || installation->Reserved)
        return BML_ERROR_INVALID_PARAMETER;
    return WriteSubmissionValue(session, submission, installation, port, value, status);
}

int BML_BEHAVIOR_CALL SetSubmissionInput(
    BML_BehaviorSession session, BML_BehaviorSubmission submission,
    const BML_BehaviorPortRef *port, const BML_BehaviorValue *value,
    BML_BehaviorStatus *status) {
    return WriteSubmissionValue(session, submission, nullptr, port, value, status);
}

int BML_BEHAVIOR_CALL SetSubmissionInputs(
    BML_BehaviorSession session, BML_BehaviorSubmission submission,
    const BML_BehaviorPortRef *ports, std::uint32_t count,
    const BML_BehaviorValue *value, BML_BehaviorStatus *status) {
    if (!PrepareStatus(status) || !ports || !count || !value)
        return BML_ERROR_INVALID_PARAMETER;
    return InSubmission(session, submission, status,
        [&](ModContext &context, const SessionOwner &owner, std::uintptr_t id, Status &result) {
            Parameter::Binding binding;
            if (!ReadValue(*value, context, binding, result))
                return ReadFailure(result, BML_ERROR_INVALID_PARAMETER);
            std::vector<Installations::PortQuery> queries(count);
            for (std::size_t i = 0; i < count; ++i) {
                if (!ReadPortQuery(ports[i], queries[i], result))
                    return ReadFailure(result, BML_ERROR_INVALID_PARAMETER);
            }
            result = context.BehaviorInstallations().SetInputs(owner, id, queries, binding);
            return ResultCode(result);
        });
}

bool ReadSlotSourceMode(std::uint32_t raw, SlotSource &out) noexcept {
    switch (raw) {
    case BML_BEHAVIOR_SOURCE_REAL:
        out = SlotSource::Real;
        return true;
    case BML_BEHAVIOR_SOURCE_DIRECT:
        out = SlotSource::Direct;
        return true;
    case BML_BEHAVIOR_SOURCE_SHARED:
        out = SlotSource::Shared;
        return true;
    case BML_BEHAVIOR_SOURCE_DESTINATION:
        out = SlotSource::Destination;
        return true;
    default:
        return false;
    }
}

int BML_BEHAVIOR_CALL ReadNodeState(
    BML_BehaviorSession session,
    BML_ObjectRef node,
    std::uint64_t expectedLayoutGeneration,
    std::uint32_t querySlotKind,
    std::int32_t querySlotIndex,
    BML_BehaviorNodeState *outState,
    BML_BehaviorStatus *status) {
    ClearRecord(outState);
    if (!PrepareStatus(status) || !HasStructSize(outState))
        return BML_ERROR_INVALID_PARAMETER;
    if (!session)
        return BML_ERROR_INVALID_HANDLE;
    std::optional<PortQuery> query;
    if (querySlotKind == BML_BEHAVIOR_SLOT_IN) {
        query = PortQuery{SlotKind::Input, querySlotIndex};
    } else if (querySlotKind == BML_BEHAVIOR_SLOT_OUT) {
        query = PortQuery{SlotKind::Output, querySlotIndex};
    } else if (querySlotKind != 0) {
        return BML_ERROR_INVALID_PARAMETER;
    }
    if (query && query->Index < 0)
        return BML_ERROR_INVALID_PARAMETER;

    return Enter(status, [&](ModContext &context, Status &result) {
        if (query && expectedLayoutGeneration == 0) {
            result = InvalidValue(
                "An indexed Behavior port query requires its Layout generation.");
            return BML_ERROR_INVALID_PARAMETER;
        }
        CKBehavior *native = ReadBehavior(node, context, result);
        if (!native)
            return BML_ERROR_OBJECT_INVALID;
        LiveNodeState state;
        result = context.BehaviorSessions().ReadNodeState(
            SessionId(session), native, expectedLayoutGeneration, query, state);
        if (!result)
            return ResultCode(result);
        *outState = {};
        outState->StructSize = sizeof(*outState);
        outState->Active = state.Active ? 1u : 0u;
        outState->InputCount = state.InputCount;
        outState->OutputCount = state.OutputCount;
        outState->ActiveInputsMask = state.ActiveInputsMask;
        outState->ActiveOutputsMask = state.ActiveOutputsMask;
        outState->LayoutGeneration = state.LayoutGeneration;
        outState->QuerySlotActive = state.QuerySlotActive ? 1u : 0u;
        return BML_OK;
    });
}

int BML_BEHAVIOR_CALL ActivateNode(
    BML_BehaviorSession session,
    const BML_BehaviorActivateRequest *request,
    BML_BehaviorStatus *status) {
    if (!PrepareStatus(status) || !HasStructSize(request))
        return BML_ERROR_INVALID_PARAMETER;
    if (!session)
        return BML_ERROR_INVALID_HANDLE;
    const std::uint32_t knownFlags = BML_BEHAVIOR_ACTIVATE_NODE |
                                     BML_BEHAVIOR_ACTIVATE_PARENT |
                                     BML_BEHAVIOR_ACTIVATE_SCENE_RESET;
    if ((request->Flags & ~knownFlags) != 0 || request->InputIndex < -1)
        return BML_ERROR_INVALID_PARAMETER;
    if (request->Flags == 0 && request->InputIndex < 0)
        return BML_ERROR_INVALID_PARAMETER;

    return Enter(status, [&](ModContext &context, Status &result) {
        if (request->InputIndex >= 0 && request->LayoutGeneration == 0) {
            result = InvalidValue(
                "An indexed Behavior input activation requires its Layout generation.");
            return BML_ERROR_INVALID_PARAMETER;
        }
        CKBehavior *native = ReadBehavior(request->Node, context, result);
        if (!native)
            return BML_ERROR_OBJECT_INVALID;
        ActivateRequest decoded;
        decoded.LayoutGeneration = request->LayoutGeneration;
        decoded.InputIndex = request->InputIndex;
        decoded.ActivateNode = (request->Flags & BML_BEHAVIOR_ACTIVATE_NODE) != 0;
        decoded.ActivateParent = (request->Flags & BML_BEHAVIOR_ACTIVATE_PARENT) != 0;
        decoded.ActivateSceneReset = (request->Flags & BML_BEHAVIOR_ACTIVATE_SCENE_RESET) != 0;
        result = context.BehaviorSessions().ActivateNode(
            SessionId(session), native, decoded);
        return ResultCode(result);
    });
}

int DecodeLiveSlotTarget(
    const BML_BehaviorSlotTarget &wire,
    ModContext &context,
    CKBehavior *&outNative,
    SlotTarget &outTarget,
    Status &result) {
    outNative = nullptr;
    outTarget = SlotTarget{};
    SlotKind kind;
    if (!ReadDataSlotKind(wire.SlotKind, kind))
        return BML_ERROR_INVALID_PARAMETER;
    if (!ReadSlotSourceMode(wire.SourceMode, outTarget.Source))
        return BML_ERROR_INVALID_PARAMETER;
    if (wire.Slot.Kind == BML_BEHAVIOR_SELECTOR_INDEX &&
        wire.LayoutGeneration == 0) {
        result = InvalidValue(
            "An indexed graph port requires its Layout generation.");
        return BML_ERROR_INVALID_PARAMETER;
    }
    if (!ReadSelector(wire.Slot, kind, CKGUID(), outTarget.Selector, result))
        return BML_ERROR_INVALID_PARAMETER;
    outNative = ReadBehavior(wire.Node, context, result);
    if (!outNative)
        return BML_ERROR_OBJECT_INVALID;
    outTarget.LayoutGeneration = wire.LayoutGeneration;
    outTarget.DestinationIndex = wire.DestinationIndex;
    return BML_OK;
}

int BML_BEHAVIOR_CALL ReadSlotValue(
    BML_BehaviorSession session,
    const BML_BehaviorSlotTarget *target,
    BML_BehaviorGraphValue *value,
    void *payload,
    std::uint32_t payloadCapacity,
    std::uint32_t *outPayloadSize,
    BML_BehaviorStatus *status) {
    ClearRecord(value);
    ClearOutput(outPayloadSize);
    if (!PrepareStatus(status) || !HasStructSize(target) ||
        !HasStructSize(value) || !outPayloadSize ||
        (payloadCapacity && !payload) || target->Flags != 0) {
        return BML_ERROR_INVALID_PARAMETER;
    }

    if (!session)
        return BML_ERROR_INVALID_HANDLE;
    return Enter(status, [&](ModContext &context, Status &result) {
        CKBehavior *native = nullptr;
        SlotTarget decoded;
        const int decodeCode = DecodeLiveSlotTarget(
            *target, context, native, decoded, result);
        if (decodeCode != BML_OK)
            return decodeCode;
        GraphValue graphValue;
        result = context.BehaviorSessions().ReadSlotValue(
            SessionId(session), native, decoded, graphValue);
        if (!result)
            return ResultCode(result);
        return WriteGraphValueResult(graphValue, value, payload,
                                     payloadCapacity, outPayloadSize);
    });
}

int BML_BEHAVIOR_CALL WriteSlotValue(
    BML_BehaviorSession session,
    const BML_BehaviorSlotTarget *target,
    const BML_BehaviorValue *value,
    BML_BehaviorStatus *status) {
    if (!PrepareStatus(status) || !HasStructSize(target) ||
        !HasStructSize(value))
        return BML_ERROR_INVALID_PARAMETER;
    if (!session)
        return BML_ERROR_INVALID_HANDLE;
    if ((target->Flags & ~std::uint32_t{BML_BEHAVIOR_WRITE_PROPAGATE}) != 0)
        return BML_ERROR_INVALID_PARAMETER;

    return Enter(status, [&](ModContext &context, Status &result) {
        CKBehavior *native = nullptr;
        SlotTarget decoded;
        const int decodeCode = DecodeLiveSlotTarget(
            *target, context, native, decoded, result);
        if (decodeCode != BML_OK)
            return decodeCode;
        Parameter::Binding binding;
        if (!ReadValue(*value, context, binding, result))
            return ReadFailure(result, BML_ERROR_INVALID_PARAMETER);
        const bool propagate = (target->Flags & BML_BEHAVIOR_WRITE_PROPAGATE) != 0;
        result = context.BehaviorSessions().WriteSlotValue(
            SessionId(session), native, decoded, propagate, binding);
        return ResultCode(result);
    });
}

const BML_BehaviorInterfaceV2 kBehaviorInterface = {
    BML_IFACE_HEADER(BML_BehaviorInterfaceV2, BML_BEHAVIOR_INTERFACE_ID,
                     BML_BEHAVIOR_INTERFACE_MAJOR,
                     BML_BEHAVIOR_INTERFACE_MINOR),
    &OpenSession,
    &CloseSession,
    &Call,
    &Start,
    &Spawn,
    &Continue,
    &Pulse,
    &ReadRun,
    &TakeFrames,
    &CloseRun,
    &FindPrototypes,
    &ReadDeclaredLayout,
    &ReadLiveLayout,
    &Inspect,
    &ReadNodeLayout,
    &ReadGraphValue,
    &OpenWatch,
    &CloseWatch,
    &SubmitPlan,
    &ReadPlan,
    &ClosePlan,
    &InspectRun,
    &Set,
    &Bind,
    &Configure,
    &ApplyPatch,
    &ReadPatch,
    &ClosePatch,
    &ReadWatch,
    &Reference,
    &ResolvePatchNode,
    &AttachBlock,
    &CreateScript,
    &ReadScript,
    &SetScriptActive,
    &CloseScript,
    &SetPatchActive,
    &ReplacePatch,
    &SetPlanActive,
    &ReplacePlan,
    &ReadPatchFailures,
    &ReadPlanFailures,
    &ReadPlanInstances,
    &ResolvePlanInstanceNode,
    &ReadPatchValue,
    &WritePatchValue,
    &ReadPlanInstanceValue,
    &WritePlanInstanceValue,
    &ValidateBlock,
    &AttachHook,
    &SubmitEdit,
    &ReadSubmission,
    &CloseSubmission,
    &FindInstallation,
    &ReadInstallationValue,
    &WriteInstallationValue,
    &SetSubmissionInput,
    &SetSubmissionInputs,
    &SetSubmissionEnabled,
    &ReplaceSubmission,
    &ListInstallations,
    &ResolveInstallationNode,
    &ReadSubmissionBindings,
    &ReadNodeState,
    &ActivateNode,
    &ReadSlotValue,
    &WriteSlotValue,
};

} // namespace
} // namespace BML::Api::Behavior

namespace BML::Api {

const BML_BehaviorInterfaceV2 &BehaviorInterface() noexcept {
    return Behavior::kBehaviorInterface;
}

int OpenBehaviorSessionFor(std::string_view ownerId,
                           BML_BehaviorSession *outSession,
                           BML_BehaviorStatus *status) noexcept {
    if (!Behavior::PrepareStatus(status) || !outSession || ownerId.empty())
        return BML_ERROR_INVALID_PARAMETER;
    *outSession = nullptr;
    return Behavior::Enter(status, [&](ModContext &context,
                                       Behavior::Status &result) {
        std::uintptr_t id = 0;
        result = context.BehaviorSessions().OpenSession(std::string(ownerId), id);
        if (!result)
            return Behavior::ResultCode(result);
        *outSession = Behavior::SessionHandle(id);
        return BML_OK;
    });
}

} // namespace BML::Api
