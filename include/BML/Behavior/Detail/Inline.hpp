#ifndef BML_BEHAVIOR_DETAIL_INLINE_HPP
#define BML_BEHAVIOR_DETAIL_INLINE_HPP

#include "BML/Behavior/Session.hpp"
#include "BML/Behavior/Detail/EditProgram.hpp"


#include <algorithm>
#include <functional>
#include <limits>
#include <map>
#include <memory>
#include <new>
#include <unordered_map>
#include <unordered_set>
#include <utility>

namespace BML::Behavior {

namespace Detail {

inline Status BlockError(std::uint32_t error, std::uint32_t phase,
                         Prototype prototype, CKGUID type,
                         std::string message) {
    Status status;
    status.Error = static_cast<Behavior::Error>(error);
    status.Phase = static_cast<Behavior::Phase>(phase);
    status.Prototype = prototype.Id;
    status.Type = type;
    status.Message = std::move(message);
    return status;
}

inline Result<std::vector<PrototypeInfo>> FindPrototypes(
    const std::shared_ptr<SessionState> &session,
    const PrototypeQuery &query) {
    if (!session || !session->Api || !session->Handle)
        return Result<std::vector<PrototypeInfo>>::Failure(
            BML_ERROR_INVALID_HANDLE);
    if (!BML_IFACE_HAS(session->Api, BML_BehaviorInterfaceV2,
                       FindPrototypes))
        return Result<std::vector<PrototypeInfo>>::Failure(
            BML_ERROR_VERSION_MISMATCH);

    try {
        if (query.RequiredManagers.size() >
            (std::numeric_limits<std::uint32_t>::max)())
            return Result<std::vector<PrototypeInfo>>::Failure(
                BML_ERROR_INVALID_PARAMETER);
        std::vector<BML_BehaviorGuid> managers;
        managers.reserve(query.RequiredManagers.size());
        for (CKGUID manager : query.RequiredManagers)
            managers.push_back(WireGuid(manager));

        BML_BehaviorPrototypeQuery wireQuery{};
        wireQuery.StructSize = sizeof(wireQuery);
        if (query.Id) {
            wireQuery.Match |= BML_BEHAVIOR_MATCH_PROTOTYPE;
            wireQuery.Prototype = WireGuid(*query.Id);
        }
        if (query.Name) {
            wireQuery.Match |= BML_BEHAVIOR_MATCH_NAME;
            wireQuery.Name = Text(*query.Name);
        }
        if (query.Category) {
            wireQuery.Match |= BML_BEHAVIOR_MATCH_CATEGORY;
            wireQuery.Category = Text(*query.Category);
        }
        if (query.Provider) {
            wireQuery.Match |= BML_BEHAVIOR_MATCH_PROVIDER;
            wireQuery.Provider = Text(*query.Provider);
        }
        if (query.ProviderId) {
            wireQuery.Match |= BML_BEHAVIOR_MATCH_PROVIDER_GUID;
            wireQuery.ProviderGuid = WireGuid(*query.ProviderId);
        }
        if (query.CompatibleClass) {
            wireQuery.Match |= BML_BEHAVIOR_MATCH_COMPATIBLE_CLASS;
            wireQuery.CompatibleClass = *query.CompatibleClass;
        }
        if (!managers.empty()) {
            wireQuery.Match |= BML_BEHAVIOR_MATCH_REQUIRED_MANAGERS;
            wireQuery.RequiredManagers = managers.data();
            wireQuery.RequiredManagerCount =
                static_cast<std::uint32_t>(managers.size());
        }

        BML_BehaviorStatus status = EmptyStatus();
        std::uint32_t count = 0;
        std::uint32_t payloadSize = 0;
        int code = session->Api->FindPrototypes(
            session->Handle, &wireQuery, nullptr, 0,
            sizeof(BML_BehaviorPrototypeInfo), nullptr, 0, &count,
            &payloadSize, &status);
        code = WireCode(code, status);
        if (code == BML_OK && count == 0 && payloadSize == 0)
            return Result<std::vector<PrototypeInfo>>::Success(
                {}, ReadStatus(status));
        if (code != BML_ERROR_BUFFER_TOO_SMALL)
            return Result<std::vector<PrototypeInfo>>::Failure(
                code, ReadStatus(status));

        std::vector<BML_BehaviorPrototypeInfo> records(count);
        std::vector<std::uint8_t> payload(payloadSize);
        status = EmptyStatus();
        std::uint32_t writtenCount = 0;
        std::uint32_t writtenBytes = 0;
        code = session->Api->FindPrototypes(
            session->Handle, &wireQuery, records.data(), count,
            sizeof(BML_BehaviorPrototypeInfo), payload.data(), payloadSize,
            &writtenCount, &writtenBytes, &status);
        code = WireCode(code, status);
        if (code != BML_OK)
            return Result<std::vector<PrototypeInfo>>::Failure(
                code, ReadStatus(status));
        if (writtenCount != count || writtenBytes != payloadSize)
            return Result<std::vector<PrototypeInfo>>::Failure(
                BML_ERROR_MALFORMED_MESSAGE, ReadStatus(status));

        std::vector<PrototypeInfo> found;
        found.reserve(records.size());
        for (const BML_BehaviorPrototypeInfo &record : records) {
            if (record.StructSize < sizeof(record) ||
                record.Ref.StructSize < sizeof(record.Ref) ||
                !RecordsFit<BML_BehaviorManagerInfo>(
                    payload, record.ManagerOffset, record.ManagerCount))
                return Result<std::vector<PrototypeInfo>>::Failure(
                    BML_ERROR_MALFORMED_MESSAGE, ReadStatus(status));

            PrototypeInfo info;
            info.Ref = Prototype(NativeGuid(record.Ref.Prototype),
                                 record.Ref.Generation);
            info.Provider = NativeGuid(record.Provider);
            info.Version = record.Version;
            info.CompatibleClass = record.CompatibleClass;
            if (!TextAt(payload, record.Name.Offset, record.Name.Length,
                        info.Name) ||
                !TextAt(payload, record.Category.Offset, record.Category.Length,
                        info.Category) ||
                !TextAt(payload, record.ProviderName.Offset,
                        record.ProviderName.Length, info.ProviderName) ||
                !TextAt(payload, record.Author.Offset, record.Author.Length,
                        info.Author) ||
                !TextAt(payload, record.Description.Offset,
                        record.Description.Length, info.Description))
                return Result<std::vector<PrototypeInfo>>::Failure(
                    BML_ERROR_MALFORMED_MESSAGE, ReadStatus(status));

            info.Managers.reserve(record.ManagerCount);
            for (std::uint32_t index = 0; index < record.ManagerCount; ++index) {
                BML_BehaviorManagerInfo manager{};
                if (!RecordAt(payload, record.ManagerOffset, index, manager) ||
                    !KnownFlag(manager.Available))
                    return Result<std::vector<PrototypeInfo>>::Failure(
                        BML_ERROR_MALFORMED_MESSAGE, ReadStatus(status));
                info.Managers.push_back(
                    {NativeGuid(manager.Guid), manager.Available != 0});
            }
            found.push_back(std::move(info));
        }
        return Result<std::vector<PrototypeInfo>>::Success(
            std::move(found), ReadStatus(status));
    } catch (const std::bad_alloc &) {
        return Result<std::vector<PrototypeInfo>>::Failure(
            BML_ERROR_OUT_OF_MEMORY);
    } catch (...) {
        return Result<std::vector<PrototypeInfo>>::Failure(BML_ERROR_FAIL);
    }
}

inline Result<Behavior::Layout> ReadDeclared(
    const std::shared_ptr<SessionState> &session, Prototype prototype) {
    if (!session || !session->Api || !session->Handle)
        return Result<Behavior::Layout>::Failure(BML_ERROR_INVALID_HANDLE);
    if (!BML_IFACE_HAS(session->Api, BML_BehaviorInterfaceV2,
                       ReadDeclaredLayout))
        return Result<Behavior::Layout>::Failure(BML_ERROR_VERSION_MISMATCH);

    BML_BehaviorPrototypeRef requested{};
    requested.StructSize = sizeof(requested);
    requested.Prototype = WireGuid(prototype.Id);
    requested.Generation = prototype.Generation;
    BML_BehaviorLayout wire{};
    wire.StructSize = sizeof(wire);
    BML_BehaviorStatus status = EmptyStatus();
    std::uint32_t payloadSize = 0;
    int code = session->Api->ReadDeclaredLayout(
        session->Handle, &requested, &wire, nullptr, 0, &payloadSize, &status);
    code = WireCode(code, status);
    if (code != BML_OK && code != BML_ERROR_BUFFER_TOO_SMALL)
        return Result<Behavior::Layout>::Failure(code, ReadStatus(status));
    if (code == BML_OK && payloadSize != 0) {
        return Result<Behavior::Layout>::Failure(
            BML_ERROR_MALFORMED_MESSAGE,
            BlockError(BML_BEHAVIOR_ERROR_LAYOUT_UNAVAILABLE,
                       BML_BEHAVIOR_PHASE_LAYOUT, prototype, CKGUID(0, 0),
                       "The declared Layout reported an incomplete payload."));
    }

    std::vector<std::uint8_t> payload(payloadSize);
    if (payloadSize) {
        wire = {};
        wire.StructSize = sizeof(wire);
        status = EmptyStatus();
        std::uint32_t written = 0;
        code = session->Api->ReadDeclaredLayout(
            session->Handle, &requested, &wire, payload.data(), payloadSize,
            &written, &status);
        code = WireCode(code, status);
        if (code != BML_OK)
            return Result<Behavior::Layout>::Failure(code, ReadStatus(status));
        if (written != payload.size()) {
            return Result<Behavior::Layout>::Failure(
                BML_ERROR_MALFORMED_MESSAGE,
                BlockError(BML_BEHAVIOR_ERROR_LAYOUT_UNAVAILABLE,
                           BML_BEHAVIOR_PHASE_LAYOUT, prototype, CKGUID(0, 0),
                           "The declared Layout payload is malformed."));
        }
    }

    const bool samePrototype =
        wire.Prototype.Prototype.Data1 == prototype.Id.d1 &&
        wire.Prototype.Prototype.Data2 == prototype.Id.d2;
    if (wire.StructSize < sizeof(wire) ||
        wire.Prototype.StructSize < sizeof(wire.Prototype) ||
        wire.Origin != BML_BEHAVIOR_LAYOUT_DECLARED || !samePrototype ||
        !wire.Prototype.Generation ||
        (prototype.Generation &&
         wire.Prototype.Generation != prototype.Generation)) {
        return Result<Behavior::Layout>::Failure(
            BML_ERROR_MALFORMED_MESSAGE,
            BlockError(BML_BEHAVIOR_ERROR_LAYOUT_UNAVAILABLE,
                       BML_BEHAVIOR_PHASE_LAYOUT, prototype, CKGUID(0, 0),
                       "The declared Layout does not identify the requested Prototype."));
    }

    const Prototype resolved(NativeGuid(wire.Prototype.Prototype),
                             wire.Prototype.Generation);
    Behavior::Layout layout;
    if (!ReadLayout(wire, payload, layout)) {
        return Result<Behavior::Layout>::Failure(
            BML_ERROR_MALFORMED_MESSAGE,
            BlockError(BML_BEHAVIOR_ERROR_LAYOUT_UNAVAILABLE,
                       BML_BEHAVIOR_PHASE_LAYOUT, resolved, CKGUID(0, 0),
                       "The declared Layout payload is malformed."));
    }
    return Result<Behavior::Layout>::Success(std::move(layout),
                                              ReadStatus(status));
}

inline CompiledBlock::CompiledBlock(BlockSpec spec,
                                    bool declared)
    : Spec(std::move(spec)), Declared(declared) {
    while (Spec.Settings.size() > 1 &&
           Spec.Settings.back().empty())
        Spec.Settings.pop_back();
    if (Spec.Settings.size() == 1 && Spec.Settings.front().empty())
        Spec.Settings.clear();

    SettingBindings.reserve(Spec.Settings.size());
    SettingStages.reserve(Spec.Settings.size());
    for (const std::vector<SlotValue> &stage : Spec.Settings) {
        std::vector<BML_BehaviorBinding> bindings;
        bindings.reserve(stage.size());
        for (const SlotValue &binding : stage) {
            BML_BehaviorBinding wire{};
            wire.StructSize = sizeof(wire);
            wire.Slot = Wire::From(binding.Slot);
            wire.Value = Wire::From(binding.Data);
            bindings.push_back(wire);
        }
        SettingBindings.push_back(std::move(bindings));
    }
    for (const auto &bindings : SettingBindings) {
        BML_BehaviorSettingStage stage{};
        stage.StructSize = sizeof(stage);
        stage.Settings = bindings.empty() ? nullptr : bindings.data();
        stage.SettingCount = static_cast<std::uint32_t>(bindings.size());
        SettingStages.push_back(stage);
    }
    const auto add = [](const std::vector<SlotValue> &from,
                        std::vector<BML_BehaviorBinding> &to) {
        to.reserve(from.size());
        for (const SlotValue &binding : from) {
            BML_BehaviorBinding wire{};
            wire.StructSize = sizeof(wire);
            wire.Slot = Wire::From(binding.Slot);
            wire.Value = Wire::From(binding.Data);
            to.push_back(wire);
        }
    };
    add(Spec.Pins, Pins);
    add(Spec.Locals, Locals);
    const auto addTypes = [](
        const std::vector<BlockSpec::ParameterType> &from,
        std::vector<BML_BehaviorParameterType> &to) {
        to.reserve(from.size());
        for (const BlockSpec::ParameterType &parameter : from) {
            BML_BehaviorParameterType wire{};
            wire.StructSize = sizeof(wire);
            wire.Slot = Wire::From(parameter.Slot);
            wire.Type = WireGuid(parameter.Type);
            to.push_back(wire);
        }
    };
    addTypes(Spec.PinTypes, PinTypes);
    addTypes(Spec.PoutTypes, PoutTypes);

    Wire.StructSize = sizeof(Wire);
    Wire.Prototype = WireGuid(Spec.PrototypeRef.Id);
    Wire.Target.StructSize = sizeof(Wire.Target);
    Wire.Target.Kind = Spec.TargetKind;
    Wire.Target.Type = WireGuid(Spec.TargetType);
    Wire.Target.Object = Spec.TargetObject;
    Wire.SettingStages = SettingStages.empty() ? nullptr : SettingStages.data();
    Wire.SettingStageCount = static_cast<std::uint32_t>(SettingStages.size());
    Wire.Pins = Pins.empty() ? nullptr : Pins.data();
    Wire.PinCount = static_cast<std::uint32_t>(Pins.size());
    Wire.Locals = Locals.empty() ? nullptr : Locals.data();
    Wire.LocalCount = static_cast<std::uint32_t>(Locals.size());
    Wire.PinTypes = PinTypes.empty() ? nullptr : PinTypes.data();
    Wire.PinTypeCount = static_cast<std::uint32_t>(PinTypes.size());
    Wire.PoutTypes = PoutTypes.empty() ? nullptr : PoutTypes.data();
    Wire.PoutTypeCount = static_cast<std::uint32_t>(PoutTypes.size());
    Wire.PrototypeGeneration = Spec.PrototypeRef.Generation;
}

inline Result<std::shared_ptr<const CompiledBlock>> Compiler::operator()(
    const std::shared_ptr<SessionState> &session,
    BlockSpec spec, bool requireDeclared) const {
    using Compiled = Result<std::shared_ptr<const CompiledBlock>>;
    if (!session || !session->Api || !session->Handle)
        return Compiled::Failure(BML_ERROR_INVALID_HANDLE);
    if (!BML_IFACE_HAS(session->Api, BML_BehaviorInterfaceV2, ValidateBlock))
        return Compiled::Failure(BML_ERROR_VERSION_MISMATCH);

    // The Loader checks the Block against the declared Layout; a Prototype
    // without one is left to the native lifecycle unless the caller needs it.
    auto block = std::make_shared<CompiledBlock>(std::move(spec), false);
    BML_BehaviorPrototypeRef resolved{};
    resolved.StructSize = sizeof(resolved);
    BML_BehaviorStatus status = EmptyStatus();
    const int code = WireCode(
        session->Api->ValidateBlock(
            session->Handle, &block->Wire, &resolved, &status),
        status);
    if (code == BML_ERROR_UNAVAILABLE && !requireDeclared)
        return Compiled::Success(std::move(block));
    if (code != BML_OK)
        return Compiled::Failure(code, ReadStatus(status));

    block->Spec.PrototypeRef =
        Prototype(NativeGuid(resolved.Prototype), resolved.Generation);
    block->Wire.Prototype = resolved.Prototype;
    block->Wire.PrototypeGeneration = resolved.Generation;
    block->Declared = true;
    return Compiled::Success(std::move(block), ReadStatus(status));
}

} // namespace Detail

inline Result<std::vector<PrototypeInfo>> Session::Prototypes(
    const PrototypeQuery &query) const {
    return Detail::FindPrototypes(m_State, query);
}

inline Result<Behavior::Layout> Session::Layout(Prototype prototype) const {
    return Detail::ReadDeclared(m_State, prototype);
}

inline Result<Instance> Session::SpawnIn(
    ObjectRef graph, const Hook &hook, HookBlock shape) const {
    if (!*this)
        return Result<Instance>::Failure(BML_ERROR_INVALID_HANDLE);
    if (!hook || shape.Inputs < 0 || shape.Outputs < 0)
        return Result<Instance>::Failure(BML_ERROR_INVALID_PARAMETER);
    try {
        BML_BehaviorHookBlock block{};
        block.StructSize = sizeof(block);
        block.Inputs = static_cast<std::uint32_t>(shape.Inputs);
        block.Outputs = static_cast<std::uint32_t>(shape.Outputs);
        block.Flags = shape.ActivatesOutputs
            ? 0u : std::uint32_t{BML_BEHAVIOR_HOOK_BLOCK_MANUAL_OUTPUTS};
        BML_BehaviorRun run = nullptr;
        BML_BehaviorRunInfo info = Detail::EmptyRunInfo();
        BML_BehaviorStatus status = Detail::EmptyStatus();
        const int code = Detail::WireCode(
            m_State->Api->AttachHook(m_State->Handle, graph,
                                     &hook.m_Record->Function, &block, &run,
                                     &info, &status),
            status);
        if (code != BML_OK) {
            if (run)
                (void) m_State->Api->CloseRun(run);
            return Result<Instance>::Failure(code, Detail::ReadStatus(status));
        }
        if (!run)
            return Result<Instance>::Failure(
                BML_ERROR_MALFORMED_MESSAGE, Detail::ReadStatus(status));
        const Prototype prototype(
            Detail::NativeGuid(info.Prototype.Prototype),
            info.Prototype.Generation);
        Detail::Run owned(m_State, run, RunKind::Instance, prototype);
        if (!Detail::ValidRunInfo(info) ||
            info.Kind != static_cast<std::uint32_t>(RunKind::Instance) ||
            !Detail::HasGuid(prototype.Id))
            return Result<Instance>::Failure(
                BML_ERROR_MALFORMED_MESSAGE, Detail::ReadStatus(status));
        return Result<Instance>::Success(
            Instance(std::move(owned)), Detail::ReadStatus(status));
    } catch (const std::bad_alloc &) {
        return Result<Instance>::Failure(BML_ERROR_OUT_OF_MEMORY);
    } catch (...) {
        return Result<Instance>::Failure(BML_ERROR_FAIL);
    }
}

namespace Detail {

template <class Payload>
inline bool ReadObserved(const BML_BehaviorGraphValue &source,
                         const Payload &payload,
                         ObservedValue &out) {
    if (source.StructSize < sizeof(source))
        return false;
    out = {};
    out.State = static_cast<ObservationState>(source.State);
    out.Source = static_cast<Relation>(source.Relation);
    out.Type = NativeGuid(source.Type);
    if (source.State != BML_BEHAVIOR_VALUE_AVAILABLE)
        return source.Kind == 0 && source.ValueSize == 0;
    if (source.Kind < BML_BEHAVIOR_VALUE_BOOL ||
        source.Kind > BML_BEHAVIOR_VALUE_OBJECT)
        return false;
    out.Kind = static_cast<ValueKind>(source.Kind);
    BML_BehaviorPoutRecord value{};
    value.StructSize = sizeof(value);
    value.Kind = source.Kind;
    value.ValueOffset = source.ValueOffset;
    value.ValueSize = source.ValueSize;
    if (!ReadPoutData(value, payload, out.Data))
        return false;
    if (source.Kind == BML_BEHAVIOR_VALUE_OBJECT &&
        !ValidObjectRef(std::get<BML_ObjectRef>(out.Data)))
        return false;
    return true;
}

template <class Read>
inline Result<ObservedValue> ReadInstallationPayload(Read read) {
    try {
        BML_BehaviorGraphValue wire{};
        wire.StructSize = sizeof(wire);
        BML_BehaviorStatus status = EmptyStatus();
        std::uint32_t payloadSize = 0;
        int code = read(&wire, nullptr, 0, &payloadSize, &status);
        code = WireCode(code, status);
        if (code != BML_OK && code != BML_ERROR_BUFFER_TOO_SMALL)
            return Result<ObservedValue>::Failure(code, ReadStatus(status));

        std::vector<std::uint8_t> payload(payloadSize);
        if (payloadSize) {
            wire = {};
            wire.StructSize = sizeof(wire);
            status = EmptyStatus();
            std::uint32_t written = 0;
            code = read(&wire, payload.data(), payloadSize, &written, &status);
            code = WireCode(code, status);
            if (code != BML_OK)
                return Result<ObservedValue>::Failure(
                    code, ReadStatus(status));
            if (written != payload.size())
                return Result<ObservedValue>::Failure(
                    BML_ERROR_MALFORMED_MESSAGE, ReadStatus(status));
        }
        ObservedValue observed;
        if (!ReadObserved(wire, payload, observed))
            return Result<ObservedValue>::Failure(
                BML_ERROR_MALFORMED_MESSAGE, ReadStatus(status));
        return Result<ObservedValue>::Success(
            std::move(observed), ReadStatus(status));
    } catch (const std::bad_alloc &) {
        return Result<ObservedValue>::Failure(BML_ERROR_OUT_OF_MEMORY);
    } catch (...) {
        return Result<ObservedValue>::Failure(BML_ERROR_FAIL);
    }
}

inline Result<ObservedValue> ReadInstalledValue(
    const std::shared_ptr<SessionState> &session,
    BML_BehaviorPatch patch, BML_BehaviorPlan plan,
    const BML_BehaviorPlanInstance *instance, const BML_BehaviorPortRef &port) {
    return ReadInstallationPayload(
        [&](auto *value, void *payload, auto capacity, auto *size, auto *status) {
            return patch ? session->Api->ReadPatchValue(session->Handle, patch, &port,
                               value, payload, capacity, size, status)
                         : session->Api->ReadPlanInstanceValue(session->Handle, plan, instance,
                               &port, value, payload, capacity, size, status);
        });
}

inline bool ReadWatchValue(const BML_BehaviorWatchValue &source,
                           ObservedValue &out) {
    if (source.StructSize < sizeof(source) ||
        source.Value.StructSize < sizeof(source.Value))
        return false;
    out = {};
    out.State = static_cast<ObservationState>(source.State);
    out.Source = static_cast<Relation>(source.Relation);
    out.Type = NativeGuid(source.Value.Type);
    if (source.State != BML_BEHAVIOR_VALUE_AVAILABLE)
        return source.Value.Kind == 0;
    if (source.Value.Kind < BML_BEHAVIOR_VALUE_BOOL ||
        source.Value.Kind > BML_BEHAVIOR_VALUE_OBJECT)
        return false;
    out.Kind = static_cast<ValueKind>(source.Value.Kind);
    switch (source.Value.Kind) {
    case BML_BEHAVIOR_VALUE_BOOL:
        if (!KnownFlag(source.Value.Data.Bool))
            return false;
        out.Data = source.Value.Data.Bool != 0;
        break;
    case BML_BEHAVIOR_VALUE_INT32:
        out.Data = source.Value.Data.Int32;
        break;
    case BML_BEHAVIOR_VALUE_FLOAT32:
        out.Data = source.Value.Data.Float32;
        break;
    case BML_BEHAVIOR_VALUE_UTF8:
        if (!source.Value.Data.Utf8.Data && source.Value.Data.Utf8.Length)
            return false;
        out.Data = std::string(
            source.Value.Data.Utf8.Data ? source.Value.Data.Utf8.Data : "",
            source.Value.Data.Utf8.Length);
        break;
    case BML_BEHAVIOR_VALUE_VEC2: out.Data = source.Value.Data.Vec2; break;
    case BML_BEHAVIOR_VALUE_VEC3: out.Data = source.Value.Data.Vec3; break;
    case BML_BEHAVIOR_VALUE_QUATERNION:
        out.Data = source.Value.Data.Quaternion; break;
    case BML_BEHAVIOR_VALUE_EULER: out.Data = source.Value.Data.Euler; break;
    case BML_BEHAVIOR_VALUE_RECT: out.Data = source.Value.Data.Rect; break;
    case BML_BEHAVIOR_VALUE_COLOR: out.Data = source.Value.Data.Color; break;
    case BML_BEHAVIOR_VALUE_BOX: out.Data = source.Value.Data.Box; break;
    case BML_BEHAVIOR_VALUE_MAT4: out.Data = source.Value.Data.Mat4; break;
    case BML_BEHAVIOR_VALUE_OBJECT:
        if (!ValidObjectRef(source.Value.Data.Object))
            return false;
        out.Data = source.Value.Data.Object;
        break;
    default: return false;
    }
    return true;
}

inline bool ReadChange(const BML_BehaviorWatchEvent *source, Change &out) {
    if (!source || source->StructSize < sizeof(*source) ||
        source->Kind < BML_BEHAVIOR_WATCH_GRAPH ||
        source->Kind > BML_BEHAVIOR_WATCH_SAMPLED_VALUE)
        return false;
    out = {};
    out.Kind = static_cast<ChangeKind>(source->Kind);
    out.Sequence = source->Sequence;
    out.GameFrame = source->Frame;
    out.Before = source->Before;
    out.After = source->After;
    return ReadWatchValue(source->PreviousValue, out.PreviousValue) &&
           ReadWatchValue(source->CurrentValue, out.CurrentValue);
}

template <class Function>
struct WatchFunction {
    using Callable = std::decay_t<Function>;

    explicit WatchFunction(Function &&function)
        : Value(std::forward<Function>(function)) {}

    static void BML_BEHAVIOR_CALL Retain(void *state) {
        ++static_cast<WatchFunction *>(state)->References;
    }
    static void BML_BEHAVIOR_CALL Release(void *state) {
        auto *self = static_cast<WatchFunction *>(state);
        if (self->References.fetch_sub(1) == 1)
            delete self;
    }
    static int BML_BEHAVIOR_CALL Invoke(
        void *state, const BML_BehaviorWatchEvent *source) noexcept {
        try {
            Change change;
            if (!state || !ReadChange(source, change))
                return BML_BEHAVIOR_WATCH_ERROR;
            std::invoke(static_cast<WatchFunction *>(state)->Value, change);
            return BML_BEHAVIOR_WATCH_OK;
        } catch (...) {
            return BML_BEHAVIOR_WATCH_ERROR;
        }
    }

    std::atomic<std::uint32_t> References{1};
    Callable Value;
};

} // namespace Detail

template <class Handle>
inline Result<ObservedValue> Patch::Read(const Handle &port) const {
    static_assert(std::is_same_v<std::decay_t<Handle>, Edit::Port>,
                  "A Behavior Patch reads only an Edit::Port.");
    if (!*this)
        return Result<ObservedValue>::Failure(BML_ERROR_INVALID_HANDLE);
    if (!BML_IFACE_HAS(m_Session->Api, BML_BehaviorInterfaceV2,
                       ReadPatchValue))
        return Result<ObservedValue>::Failure(BML_ERROR_VERSION_MISMATCH);
    const Result<BML_BehaviorPortRef> resolved = ResolvePort(port);
    if (!resolved)
        return Result<ObservedValue>::Failure(
            resolved.Code(), resolved.GetStatus());
    return Detail::ReadInstalledValue(
        m_Session, m_Handle, nullptr, nullptr, resolved.Value());
}

template <class Handle>
inline Result<void> Patch::Set(const Handle &port,
                               const Value &value) const {
    static_assert(std::is_same_v<std::decay_t<Handle>, Edit::Port>,
                  "A Behavior Patch writes only an Edit::Port.");
    if (!*this)
        return Result<void>::Failure(BML_ERROR_INVALID_HANDLE);
    if (!BML_IFACE_HAS(m_Session->Api, BML_BehaviorInterfaceV2,
                       WritePatchValue))
        return Result<void>::Failure(BML_ERROR_VERSION_MISMATCH);
    const Result<BML_BehaviorPortRef> resolved = ResolvePort(port);
    if (!resolved)
        return Result<void>::Failure(resolved.Code(), resolved.GetStatus());
    const BML_BehaviorValue wire = Detail::Wire::From(value);
    BML_BehaviorStatus status = Detail::EmptyStatus();
    const int code = Detail::WireCode(
        m_Session->Api->WritePatchValue(
            m_Session->Handle, m_Handle, &resolved.Value(), &wire, &status),
        status);
    return code == BML_OK
        ? Result<void>::Success(Detail::ReadStatus(status))
        : Result<void>::Failure(code, Detail::ReadStatus(status));
}

inline Result<ObservedValue> Plan::Instance::Read(
    const Edit::Port &port) const {
    if (!*this)
        return Result<ObservedValue>::Failure(BML_ERROR_INVALID_HANDLE);
    if (!BML_IFACE_HAS(m_Session->Api, BML_BehaviorInterfaceV2,
                       ReadPlanInstanceValue))
        return Result<ObservedValue>::Failure(BML_ERROR_VERSION_MISMATCH);
    const Result<BML_BehaviorPortRef> resolved = ResolvePort(port);
    if (!resolved)
        return Result<ObservedValue>::Failure(
            resolved.Code(), resolved.GetStatus());
    return Detail::ReadInstalledValue(
        m_Session, nullptr, m_Plan, &m_Wire, resolved.Value());
}

inline Result<void> Plan::Instance::Set(
    const Edit::Port &port, const Value &value) const {
    if (!*this)
        return Result<void>::Failure(BML_ERROR_INVALID_HANDLE);
    if (!BML_IFACE_HAS(m_Session->Api, BML_BehaviorInterfaceV2,
                       WritePlanInstanceValue))
        return Result<void>::Failure(BML_ERROR_VERSION_MISMATCH);
    const Result<BML_BehaviorPortRef> resolved = ResolvePort(port);
    if (!resolved)
        return Result<void>::Failure(resolved.Code(), resolved.GetStatus());
    const BML_BehaviorValue wire = Detail::Wire::From(value);
    BML_BehaviorStatus status = Detail::EmptyStatus();
    const int code = Detail::WireCode(
        m_Session->Api->WritePlanInstanceValue(
            m_Session->Handle, m_Plan, &m_Wire, &resolved.Value(),
            &wire, &status),
        status);
    return code == BML_OK
        ? Result<void>::Success(Detail::ReadStatus(status))
        : Result<void>::Failure(code, Detail::ReadStatus(status));
}

inline Result<Graph> Graph::Read(
    std::shared_ptr<Detail::SessionState> session,
    BML_ObjectRef root, View view) {
    if (!session || !session->Api || !session->Handle ||
        !Detail::ValidObjectRef(root) || !root.Domain)
        return Result<Graph>::Failure(BML_ERROR_INVALID_HANDLE);
    try {
        BML_BehaviorGraph wire{};
        BML_BehaviorStatus status = Detail::EmptyStatus();
        std::uint32_t payloadSize = 0;
        const int code = Detail::ReadPayload(
            *session, [&](void *payload, std::uint32_t capacity,
                          std::uint32_t &written) {
                wire = {};
                wire.StructSize = sizeof(wire);
                status = Detail::EmptyStatus();
                return Detail::WireCode(session->Api->Inspect(
                    session->Handle, root, static_cast<std::uint32_t>(view),
                    &wire, payload, capacity, &written, &status), status);
            }, payloadSize);
        if (code != BML_OK)
            return Result<Graph>::Failure(code, Detail::ReadStatus(status));
        const std::uint8_t *payload = session->Buffer.data();
        return Decode(std::move(session), view, root, wire,
                      payload, payloadSize, status);
    } catch (const std::bad_alloc &) {
        return Result<Graph>::Failure(BML_ERROR_OUT_OF_MEMORY);
    } catch (...) {
        return Result<Graph>::Failure(BML_ERROR_FAIL);
    }
}

inline Result<Graph> Graph::ReadRun(
    std::shared_ptr<Detail::SessionState> session,
    BML_BehaviorRun run, View view) {
    if (!session || !session->Api || !session->Handle || !run ||
        !BML_IFACE_HAS(session->Api, BML_BehaviorInterfaceV2, InspectRun))
        return Result<Graph>::Failure(BML_ERROR_INVALID_HANDLE);
    try {
        BML_BehaviorGraph wire{};
        BML_BehaviorStatus status = Detail::EmptyStatus();
        std::uint32_t payloadSize = 0;
        const int code = Detail::ReadPayload(
            *session, [&](void *payload, std::uint32_t capacity,
                          std::uint32_t &written) {
                wire = {};
                wire.StructSize = sizeof(wire);
                status = Detail::EmptyStatus();
                return Detail::WireCode(session->Api->InspectRun(
                    run, static_cast<std::uint32_t>(view), &wire,
                    payload, capacity, &written, &status), status);
            }, payloadSize);
        if (code != BML_OK)
            return Result<Graph>::Failure(code, Detail::ReadStatus(status));
        const std::uint8_t *payload = session->Buffer.data();
        return Decode(std::move(session), view, {}, wire,
                      payload, payloadSize, status);
    } catch (const std::bad_alloc &) {
        return Result<Graph>::Failure(BML_ERROR_OUT_OF_MEMORY);
    } catch (...) {
        return Result<Graph>::Failure(BML_ERROR_FAIL);
    }
}

inline Result<Graph> Graph::Decode(
    std::shared_ptr<Detail::SessionState> session, View view,
    BML_ObjectRef expectedRoot,
    const BML_BehaviorGraph &wire,
    const std::uint8_t *payloadData, std::size_t payloadSize,
    const BML_BehaviorStatus &status) {
    const Detail::PayloadView payload{payloadData, payloadSize};
    const auto malformed = [](std::string message) {
        Behavior::Status detail;
        detail.Message = std::move(message);
        return Result<Graph>::Failure(BML_ERROR_MALFORMED_MESSAGE,
                                      std::move(detail));
    };
    if (wire.StructSize < sizeof(wire) ||
        wire.View != static_cast<std::uint32_t>(view) ||
        !Detail::ValidObjectRef(wire.Root) || !wire.Root.Domain ||
        (expectedRoot.Domain &&
         !(Detail::ObjectKey(expectedRoot) == Detail::ObjectKey(wire.Root))) ||
        !Detail::RecordsFit<BML_BehaviorGraphNode>(
            payload, wire.NodeOffset, wire.NodeCount) ||
        !Detail::RecordsFit<BML_BehaviorGraphLink>(
            payload, wire.LinkOffset, wire.LinkCount) ||
        !Detail::RecordsFit<BML_BehaviorGraphOperation>(
            payload, wire.OperationOffset, wire.OperationCount))
        return Result<Graph>::Failure(BML_ERROR_MALFORMED_MESSAGE);

    Graph graph;
    graph.m_Session = std::move(session);
    graph.m_Root = wire.Root;
    graph.m_View = view;
    graph.m_Generation = wire.Generation;
    graph.m_Fingerprint = wire.Fingerprint;
    auto data = std::make_shared<Detail::GraphData>();
    std::size_t portCount = 0;
    for (std::uint32_t index = 0; index < wire.NodeCount; ++index) {
        BML_BehaviorGraphNode record{};
        if (!Detail::RecordAt(payload, wire.NodeOffset, index, record) ||
            !Detail::RecordsFit<BML_BehaviorGraphPort>(
                payload, record.PortOffset, record.PortCount) ||
            record.PortCount >
                (std::numeric_limits<std::size_t>::max)() - portCount)
            return Result<Graph>::Failure(BML_ERROR_MALFORMED_MESSAGE);
        portCount += record.PortCount;
    }
    data->Nodes.reserve(wire.NodeCount);
    data->Ports.reserve(portCount);
    if (wire.LinkCount >
            (std::numeric_limits<std::size_t>::max)() - wire.NodeCount ||
        wire.OperationCount >
            (std::numeric_limits<std::size_t>::max)() - wire.NodeCount -
                wire.LinkCount)
        return Result<Graph>::Failure(BML_ERROR_MALFORMED_MESSAGE);
    const std::size_t identityCount =
        static_cast<std::size_t>(wire.NodeCount) + wire.LinkCount +
        wire.OperationCount;
    std::unordered_set<std::uint64_t> identities;
    std::unordered_set<Detail::ObjectKey, Detail::ObjectKeyHash> objects;
    std::unordered_map<Detail::PortKey, std::size_t,
                       Detail::PortKeyHash> ports;
    identities.reserve(identityCount);
    objects.reserve(identityCount);
    ports.reserve(portCount);
    for (std::uint32_t index = 0; index < wire.NodeCount; ++index) {
        BML_BehaviorGraphNode record{};
        if (!Detail::RecordAt(payload, wire.NodeOffset, index, record) ||
            !Detail::RecordsFit<BML_BehaviorGraphPort>(
                payload, record.PortOffset, record.PortCount))
            return Result<Graph>::Failure(BML_ERROR_MALFORMED_MESSAGE);
        Detail::GraphNodeData node;
        node.Id = record.Id;
        node.Object = record.Object;
        node.Parent = record.Parent;
        node.Index = record.Index;
        node.Occurrence = record.Occurrence;
        node.LayoutGeneration = record.LayoutGeneration;
        node.Kind = static_cast<BehaviorKind>(record.Kind);
        node.Role = static_cast<NodeRole>(record.Role);
        node.Prototype = Detail::NativeGuid(record.Prototype);
        node.Priority = record.Priority;
        node.Active = record.Active != 0;
        node.Shape = record.Shape;
        if (!node.Id || !Detail::ValidObjectRef(node.Object) ||
            !node.Object.Domain || node.Index < -1 || node.Occurrence < 0 ||
            !node.LayoutGeneration ||
            !identities.emplace(node.Id).second ||
            !objects.emplace(node.Object).second)
            return Result<Graph>::Failure(BML_ERROR_MALFORMED_MESSAGE);
        if (!Detail::TextAt(payload, record.Name.Offset,
                            record.Name.Length, node.Name))
            return Result<Graph>::Failure(BML_ERROR_MALFORMED_MESSAGE);
        node.PortOffset = data->Ports.size();
        node.PortCount = record.PortCount;
        const std::size_t nodeIndex = data->Nodes.size();
        std::unordered_map<std::uint32_t, std::int32_t> portIndices;
        std::map<std::pair<std::uint32_t, std::string>, std::int32_t>
            portOccurrences;
        for (std::uint32_t portIndex = 0;
             portIndex < record.PortCount; ++portIndex) {
            BML_BehaviorGraphPort portRecord{};
            if (!Detail::RecordAt(payload, record.PortOffset,
                                  portIndex, portRecord))
                return Result<Graph>::Failure(BML_ERROR_MALFORMED_MESSAGE);
            Detail::GraphPortData port;
            port.Node = nodeIndex;
            port.LayoutGeneration = portRecord.LayoutGeneration;
            if (portRecord.Node != node.Id || portRecord.Index < 0 ||
                portRecord.LayoutGeneration != node.LayoutGeneration ||
                portRecord.Occurrence < 0 ||
                (portRecord.Kind != BML_BEHAVIOR_SLOT_IN &&
                 portRecord.Kind != BML_BEHAVIOR_SLOT_OUT &&
                 portRecord.Active != 0))
                return Result<Graph>::Failure(BML_ERROR_MALFORMED_MESSAGE);
            port.Kind = static_cast<SlotKind>(portRecord.Kind);
            port.Type = Detail::NativeGuid(portRecord.Type);
            port.Dynamic =
                (portRecord.Flags & BML_BEHAVIOR_SLOT_DYNAMIC) != 0;
            port.Index = portRecord.Index;
            port.Occurrence = portRecord.Occurrence;
            port.Active = portRecord.Active != 0;
            if (!Detail::TextAt(payload, portRecord.Name.Offset,
                                 portRecord.Name.Length, port.Name))
                return Result<Graph>::Failure(BML_ERROR_MALFORMED_MESSAGE);
            const std::int32_t expectedIndex =
                portIndices[portRecord.Kind]++;
            const std::int32_t expectedOccurrence =
                portOccurrences[{portRecord.Kind, port.Name}]++;
            if ((port.Kind != SlotKind::Local &&
                 port.Index != expectedIndex) ||
                port.Occurrence != expectedOccurrence)
                return malformed(
                    "A Behavior Graph port has a non-canonical index or name occurrence.");
            if (!ports.emplace(
                    Detail::PortKey{
                        node.Id, portRecord.Kind, portRecord.Index},
                    data->Ports.size()).second)
                return Result<Graph>::Failure(BML_ERROR_MALFORMED_MESSAGE);
            data->Ports.push_back(std::move(port));
        }
        data->Nodes.push_back(std::move(node));
    }
    std::size_t rootCount = 0;
    std::uint64_t rootId = 0;
    for (std::size_t index = 0; index < data->Nodes.size(); ++index) {
        const Detail::GraphNodeData &node = data->Nodes[index];
        const bool root = node.Object.Domain == graph.m_Root.Domain &&
            node.Object.Slot == graph.m_Root.Slot &&
            node.Object.Generation == graph.m_Root.Generation;
        if (!root)
            continue;
        if (node.Parent != 0)
            return malformed(
                "The Behavior Graph root unexpectedly has a parent.");
        ++rootCount;
        rootId = node.Id;
        data->Root = index;
    }
    if (rootCount != 1)
        return malformed(
            "The Behavior Graph does not contain exactly one root record.");
    std::int32_t childIndex = 0;
    std::unordered_map<std::string, std::int32_t> nodeOccurrences;
    for (const Detail::GraphNodeData &node : data->Nodes) {
        if (node.Id == rootId) {
            if (node.Index != -1 || node.Occurrence != 0)
                return Result<Graph>::Failure(BML_ERROR_MALFORMED_MESSAGE);
            continue;
        }
        const std::int32_t expectedOccurrence =
            nodeOccurrences[node.Name]++;
        if (node.Parent != rootId || node.Index != childIndex++ ||
            node.Occurrence != expectedOccurrence)
            return malformed(
                "A Behavior Graph child has a non-canonical parent, index, or name occurrence.");
    }
    const auto endpoint = [&](std::uint64_t nodeId, std::uint32_t kind,
                              std::int32_t index, std::size_t &out) {
        const auto port = ports.find(
            Detail::PortKey{nodeId, kind, index});
        if (port == ports.end())
            return false;
        out = port->second;
        return true;
    };
    data->Links.reserve(wire.LinkCount);
    for (std::uint32_t index = 0; index < wire.LinkCount; ++index) {
        BML_BehaviorGraphLink record{};
        if (!Detail::RecordAt(payload, wire.LinkOffset, index, record))
            return Result<Graph>::Failure(BML_ERROR_MALFORMED_MESSAGE);
        if (!record.Id || !Detail::ValidObjectRef(record.Object) ||
            !record.Object.Domain ||
            !identities.emplace(record.Id).second ||
            !objects.emplace(record.Object).second ||
            record.SourceIndex < 0 || record.TargetIndex < 0 ||
            (record.SourceKind != BML_BEHAVIOR_SLOT_IN &&
             record.SourceKind != BML_BEHAVIOR_SLOT_OUT) ||
            (record.TargetKind != BML_BEHAVIOR_SLOT_IN &&
             record.TargetKind != BML_BEHAVIOR_SLOT_OUT))
            return Result<Graph>::Failure(BML_ERROR_MALFORMED_MESSAGE);
        if (record.SourceOrder < 0)
            return malformed(
                "A Behavior Graph Link has an invalid source order.");
        Detail::GraphLinkData link;
        link.Id = record.Id;
        link.Object = record.Object;
        if (!endpoint(record.SourceNode, record.SourceKind,
                      record.SourceIndex, link.Source) ||
            !endpoint(record.TargetNode, record.TargetKind,
                      record.TargetIndex, link.Target))
            return Result<Graph>::Failure(BML_ERROR_MALFORMED_MESSAGE);
        link.SourceOrder = record.SourceOrder;
        link.InitialDelay = record.InitialDelay;
        link.RemainingDelay = record.RemainingDelay;
        link.Pending = static_cast<TruthValue>(record.Pending);
        data->Links.push_back(std::move(link));
    }
    data->OutgoingLinks.resize(data->Links.size());
    for (std::size_t index = 0; index < data->OutgoingLinks.size(); ++index)
        data->OutgoingLinks[index] = index;
    std::sort(
        data->OutgoingLinks.begin(), data->OutgoingLinks.end(),
        [&](std::size_t left, std::size_t right) {
            const auto &a = data->Links[left];
            const auto &b = data->Links[right];
            if (a.Source != b.Source)
                return a.Source < b.Source;
            if (a.SourceOrder != b.SourceOrder)
                return a.SourceOrder < b.SourceOrder;
            return a.Id < b.Id;
        });
    for (std::size_t index = 1; index < data->OutgoingLinks.size(); ++index) {
        const auto &before = data->Links[data->OutgoingLinks[index - 1]];
        const auto &after = data->Links[data->OutgoingLinks[index]];
        if (before.Source == after.Source &&
            before.SourceOrder == after.SourceOrder)
            return malformed(
                "Two Behavior Graph Links occupy the same source order.");
    }
    data->IncomingLinks.resize(data->Links.size());
    for (std::size_t index = 0; index < data->IncomingLinks.size(); ++index)
        data->IncomingLinks[index] = index;
    std::stable_sort(
        data->IncomingLinks.begin(), data->IncomingLinks.end(),
        [&](std::size_t left, std::size_t right) {
            return data->Links[left].Target < data->Links[right].Target;
        });
    data->Operations.reserve(wire.OperationCount);
    for (std::uint32_t index = 0; index < wire.OperationCount; ++index) {
        BML_BehaviorGraphOperation record{};
        if (!Detail::RecordAt(payload, wire.OperationOffset, index, record))
            return Result<Graph>::Failure(BML_ERROR_MALFORMED_MESSAGE);
        Detail::GraphOperationData operation;
        operation.Id = record.Id;
        operation.Object = record.Object;
        operation.Owner = record.Owner;
        operation.Function = Detail::NativeGuid(record.Function);
        operation.Result = Detail::NativeGuid(record.Result);
        operation.Input1 = Detail::NativeGuid(record.Input1);
        operation.Input2 = Detail::NativeGuid(record.Input2);
        if (!operation.Id || operation.Owner != rootId ||
            !Detail::ValidObjectRef(operation.Object) ||
            !operation.Object.Domain || !operation.Function.IsValid() ||
            !operation.Result.IsValid() ||
            (!operation.Input1.IsValid() && operation.Input2.IsValid()) ||
            !identities.emplace(operation.Id).second ||
            !objects.emplace(operation.Object).second ||
            !Detail::TextAt(payload, record.Name.Offset,
                            record.Name.Length, operation.Name))
            return Result<Graph>::Failure(BML_ERROR_MALFORMED_MESSAGE);
        data->Operations.push_back(std::move(operation));
    }
    graph.m_Data = std::move(data);
    return Result<Graph>::Success(std::move(graph),
                                  Detail::ReadStatus(status));
}

namespace Detail {

inline Result<Link> UniqueLink(LinkRange links, std::string_view direction) {
    auto current = links.begin();
    if (current == links.end()) {
        Status status;
        status.Error = Error::LinkNotFound;
        status.Phase = Phase::Edit;
        status.Message = "No Behavior Link is " + std::string(direction) +
            " the selected graph object.";
        return Result<Link>::Failure(BML_ERROR_NOT_FOUND, std::move(status));
    }
    Link match = *current;
    if (++current != links.end()) {
        Status status;
        status.Error = Error::QueryAmbiguous;
        status.Phase = Phase::Edit;
        status.Message = "More than one Behavior Link is " +
            std::string(direction) + " the selected graph object.";
        return Result<Link>::Failure(BML_ERROR_FAIL, std::move(status));
    }
    return Result<Link>::Success(std::move(match));
}

} // namespace Detail

inline Result<Link> Graph::Entering(const Node &node) const {
    return Detail::UniqueLink(Incoming(node), "entering");
}

inline Result<Link> Graph::Entering(const Port &port) const {
    return Detail::UniqueLink(Incoming(port), "entering");
}

inline Result<Link> Graph::Leaving(const Node &node) const {
    return Detail::UniqueLink(Outgoing(node), "leaving");
}

inline Result<Link> Graph::Leaving(const Port &port) const {
    return Detail::UniqueLink(Outgoing(port), "leaving");
}

inline Result<Node> Graph::Previous(const Node &node) const {
    auto link = Entering(node);
    if (!link)
        return Result<Node>::Failure(link.Code(), link.GetStatus());
    const Port source = link->Source();
    return Result<Node>::Success(
        Node(m_Data, m_Data->Ports[source.m_Index].Node));
}

inline Result<Node> Graph::Previous(const Port &port) const {
    auto link = Entering(port);
    if (!link)
        return Result<Node>::Failure(link.Code(), link.GetStatus());
    const Port source = link->Source();
    return Result<Node>::Success(
        Node(m_Data, m_Data->Ports[source.m_Index].Node));
}

inline Result<Node> Graph::Next(const Node &node) const {
    auto link = Leaving(node);
    if (!link)
        return Result<Node>::Failure(link.Code(), link.GetStatus());
    const Port target = link->Target();
    return Result<Node>::Success(
        Node(m_Data, m_Data->Ports[target.m_Index].Node));
}

inline Result<Node> Graph::Next(const Port &port) const {
    auto link = Leaving(port);
    if (!link)
        return Result<Node>::Failure(link.Code(), link.GetStatus());
    const Port target = link->Target();
    return Result<Node>::Success(
        Node(m_Data, m_Data->Ports[target.m_Index].Node));
}

template <class Function>
inline Result<void> Graph::VisitNodesImpl(bool recursive, Function &visitor,
                                          bool &stopped) const {
    for (Node node : Nodes()) {
        if (node.Index() < 0)
            continue;
        if (recursive && node.IsGraph()) {
            auto sub = Inspect(node);
            if (!sub)
                return Result<void>::Failure(sub.Code(), sub.GetStatus());
            auto subResult = sub->VisitNodesImpl(true, visitor, stopped);
            if (!subResult)
                return subResult;
            if (stopped)
                return Result<void>::Success();
        }
        if constexpr (std::is_void_v<std::invoke_result_t<
                          Function &, const Graph &, const Node &>>) {
            std::invoke(visitor, *this, node);
        } else {
            if (!static_cast<bool>(std::invoke(visitor, *this, node))) {
                stopped = true;
                return Result<void>::Success();
            }
        }
    }
    return Result<void>::Success();
}

template <class Function>
inline Result<void> Graph::VisitNodes(bool recursive,
                                      Function &&visitor) const {
    bool stopped = false;
    return VisitNodesImpl(recursive, visitor, stopped);
}

inline Result<Node> Graph::FindFirstRecursive(
    std::string_view name, CKGUID prototype) const {
    Node match;
    auto visited = VisitNodes(true, [&](const Graph &, const Node &node) {
        if (node.Name() != name ||
            (Detail::HasGuid(prototype) && node.Prototype() != prototype))
            return true;
        match = node;
        return false;
    });
    if (!visited)
        return Result<Node>::Failure(visited.Code(), visited.GetStatus());
    if (!match) {
        Status status;
        status.Error = Error::QueryNotFound;
        status.Message = "The Behavior Node name matched nothing.";
        return Result<Node>::Failure(BML_ERROR_NOT_FOUND, std::move(status));
    }
    return Result<Node>::Success(std::move(match));
}

inline Result<Link> Graph::FindNextLink(
    const Node &source, std::string_view targetName,
    std::int32_t sourceOutIndex, std::int32_t targetInIndex) const {
    if (!m_Data || !source || source.m_Graph != m_Data) {
        Status status;
        status.Error = Error::GraphLocalityInvalid;
        status.Phase = Phase::Edit;
        status.Message = "The Behavior Node belongs to another Graph snapshot.";
        return Result<Link>::Failure(BML_ERROR_INVALID_PARAMETER,
                                      std::move(status));
    }
    for (Link link : Outgoing(source)) {
        const Port src = link.Source();
        if (sourceOutIndex >= 0 &&
            (src.Kind() != SlotKind::Out || src.Index() != sourceOutIndex))
            continue;
        const Port dst = link.Target();
        const Node dstNode(m_Data, m_Data->Ports[dst.m_Index].Node);
        if (!targetName.empty() && dstNode.Name() != targetName)
            continue;
        if (targetInIndex >= 0 &&
            (dst.Kind() != SlotKind::In || dst.Index() != targetInIndex))
            continue;
        return Result<Link>::Success(std::move(link));
    }
    Status status;
    status.Error = Error::LinkNotFound;
    status.Phase = Phase::Edit;
    status.Message = "No matching Behavior Link leaves the selected Node.";
    return Result<Link>::Failure(BML_ERROR_NOT_FOUND, std::move(status));
}

inline Result<Link> Graph::FindNextLink(
    const Port &sourcePort, std::string_view targetName,
    std::int32_t targetInIndex) const {
    if (!m_Data || !sourcePort || sourcePort.m_Graph != m_Data) {
        Status status;
        status.Error = Error::GraphLocalityInvalid;
        status.Phase = Phase::Edit;
        status.Message = "The Behavior Port belongs to another Graph snapshot.";
        return Result<Link>::Failure(BML_ERROR_INVALID_PARAMETER,
                                      std::move(status));
    }
    for (Link link : Outgoing(sourcePort)) {
        const Port dst = link.Target();
        const Node dstNode(m_Data, m_Data->Ports[dst.m_Index].Node);
        if (!targetName.empty() && dstNode.Name() != targetName)
            continue;
        if (targetInIndex >= 0 &&
            (dst.Kind() != SlotKind::In || dst.Index() != targetInIndex))
            continue;
        return Result<Link>::Success(std::move(link));
    }
    Status status;
    status.Error = Error::LinkNotFound;
    status.Phase = Phase::Edit;
    status.Message = "No matching Behavior Link leaves the selected Port.";
    return Result<Link>::Failure(BML_ERROR_NOT_FOUND, std::move(status));
}

inline Result<Node> Graph::FindNext(
    const Node &source, std::string_view targetName,
    std::int32_t sourceOutIndex, std::int32_t targetInIndex) const {
    auto link = FindNextLink(source, targetName, sourceOutIndex, targetInIndex);
    if (!link)
        return Result<Node>::Failure(link.Code(), link.GetStatus());
    const Port target = link->Target();
    return Result<Node>::Success(
        Node(m_Data, m_Data->Ports[target.m_Index].Node));
}

inline Result<Node> Graph::FindNext(
    const Port &sourcePort, std::string_view targetName,
    std::int32_t targetInIndex) const {
    auto link = FindNextLink(sourcePort, targetName, targetInIndex);
    if (!link)
        return Result<Node>::Failure(link.Code(), link.GetStatus());
    const Port target = link->Target();
    return Result<Node>::Success(
        Node(m_Data, m_Data->Ports[target.m_Index].Node));
}

inline Result<NodeState> LiveNode::ReadState(const Session &session) const {
    return ReadStateRaw(session, 0u, -1);
}

inline Result<NodeState> LiveNode::ReadState(
    const Session &session, SlotKind queryKind,
    std::int32_t queryIndex) const {
    const std::uint32_t rawKind = static_cast<std::uint32_t>(queryKind);
    if ((rawKind != BML_BEHAVIOR_SLOT_IN && rawKind != BML_BEHAVIOR_SLOT_OUT) ||
        queryIndex < 0)
        return Result<NodeState>::Failure(BML_ERROR_INVALID_PARAMETER);
    return ReadStateRaw(session, rawKind, queryIndex);
}

inline Result<NodeState> LiveNode::ReadStateRaw(
    const Session &session, std::uint32_t rawKind,
    std::int32_t queryIndex) const {
    if (!*this || !session)
        return Result<NodeState>::Failure(BML_ERROR_INVALID_HANDLE);
    const BML_BehaviorInterfaceV2 *api = session.Api();
    if (!api || !BML_BEHAVIOR_HAS_2_1(api))
        return Result<NodeState>::Failure(BML_ERROR_VERSION_MISMATCH);

    BML_BehaviorNodeState wire{};
    wire.StructSize = sizeof(wire);
    BML_BehaviorStatus status = Detail::EmptyStatus();
    const int code = Detail::WireCode(
        api->ReadNodeState(session.Handle(), m_Object, m_LayoutGeneration,
                           rawKind, queryIndex, &wire, &status),
        status);
    if (code != BML_OK)
        return Result<NodeState>::Failure(code, Detail::ReadStatus(status));
    if (wire.StructSize < sizeof(wire) || !Detail::KnownFlag(wire.Active) ||
        !Detail::KnownFlag(wire.QuerySlotActive))
        return Result<NodeState>::Failure(
            BML_ERROR_MALFORMED_MESSAGE, Detail::ReadStatus(status));

    NodeState state;
    state.Active = wire.Active != 0;
    state.InputCount = wire.InputCount;
    state.OutputCount = wire.OutputCount;
    state.ActiveInputsMask = wire.ActiveInputsMask;
    state.ActiveOutputsMask = wire.ActiveOutputsMask;
    state.LayoutGeneration = wire.LayoutGeneration;
    state.QuerySlotActive = wire.QuerySlotActive != 0;
    return Result<NodeState>::Success(state, Detail::ReadStatus(status));
}

inline Result<bool> LiveNode::IsActive(const Session &session) const {
    auto state = ReadState(session);
    return state ? Result<bool>::Success(state->Active, state.GetStatus())
                 : Result<bool>::Failure(state.Code(), state.GetStatus());
}

inline Result<bool> LiveNode::IsInputActive(const Session &session,
                                            std::int32_t index) const {
    auto state = ReadState(session, SlotKind::In, index);
    return state ? Result<bool>::Success(state->QuerySlotActive, state.GetStatus())
                 : Result<bool>::Failure(state.Code(), state.GetStatus());
}

inline Result<bool> LiveNode::IsOutputActive(const Session &session,
                                             std::int32_t index) const {
    auto state = ReadState(session, SlotKind::Out, index);
    return state ? Result<bool>::Success(state->QuerySlotActive, state.GetStatus())
                 : Result<bool>::Failure(state.Code(), state.GetStatus());
}

inline Result<void> LiveNode::SendActivate(const Session &session,
                                           std::int32_t inputIndex,
                                           std::uint32_t flags) const {
    if (!*this || !session)
        return Result<void>::Failure(BML_ERROR_INVALID_HANDLE);
    const BML_BehaviorInterfaceV2 *api = session.Api();
    if (!api || !BML_BEHAVIOR_HAS_2_1(api))
        return Result<void>::Failure(BML_ERROR_VERSION_MISMATCH);
    BML_BehaviorActivateRequest request{};
    request.StructSize = sizeof(request);
    request.Node = m_Object;
    request.LayoutGeneration = m_LayoutGeneration;
    request.InputIndex = inputIndex;
    request.Flags = flags;
    BML_BehaviorStatus status = Detail::EmptyStatus();
    const int code = Detail::WireCode(
        api->ActivateNode(session.Handle(), &request, &status), status);
    return code == BML_OK
        ? Result<void>::Success(Detail::ReadStatus(status))
        : Result<void>::Failure(code, Detail::ReadStatus(status));
}

inline Result<void> LiveNode::Activate(const Session &session) const {
    return SendActivate(session, -1, BML_BEHAVIOR_ACTIVATE_NODE);
}

inline Result<void> LiveNode::ActivateInput(const Session &session,
                                            std::int32_t index,
                                            bool activateNode,
                                            bool activateParent) const {
    if (index < 0)
        return Result<void>::Failure(BML_ERROR_INVALID_PARAMETER);
    const std::uint32_t flags =
        (activateNode ? BML_BEHAVIOR_ACTIVATE_NODE : 0u) |
        (activateParent ? BML_BEHAVIOR_ACTIVATE_PARENT : 0u);
    return SendActivate(session, index, flags);
}

inline Result<void> LiveNode::ActivateSceneReset(const Session &session) const {
    return SendActivate(session, -1, BML_BEHAVIOR_ACTIVATE_SCENE_RESET);
}

inline BML_BehaviorSlotTarget LiveSlot::MakeWireTarget(
    const Selector &slotSelector, std::uint32_t flags) const noexcept {
    BML_BehaviorSlotTarget target{};
    target.StructSize = sizeof(target);
    target.Node = m_Node;
    target.LayoutGeneration = m_LayoutGeneration;
    target.SlotKind = static_cast<std::uint32_t>(m_Kind);
    target.SourceMode = static_cast<std::uint32_t>(m_Source);
    target.DestinationIndex = m_DestinationIndex;
    target.Flags = flags;
    target.Slot = Detail::Wire::From(slotSelector);
    return target;
}

inline Result<ObservedValue> LiveSlot::Read(const Session &session) const {
    if (!*this || !session)
        return Result<ObservedValue>::Failure(BML_ERROR_INVALID_HANDLE);
    const BML_BehaviorInterfaceV2 *api = session.Api();
    if (!api || !BML_BEHAVIOR_HAS_2_1(api))
        return Result<ObservedValue>::Failure(BML_ERROR_VERSION_MISMATCH);
    try {
        const Selector slotSelector = Selector::At(m_Index);
        const BML_BehaviorSlotTarget target = MakeWireTarget(
            slotSelector, BML_BEHAVIOR_WRITE_NONE);
        const auto decode = [](const BML_BehaviorGraphValue &wire,
                               const auto &bytes,
                               const BML_BehaviorStatus &wireStatus) {
            ObservedValue observed;
            if (!Detail::ReadObserved(wire, bytes, observed))
                return Result<ObservedValue>::Failure(
                    BML_ERROR_MALFORMED_MESSAGE, Detail::ReadStatus(wireStatus));
            return Result<ObservedValue>::Success(
                std::move(observed), Detail::ReadStatus(wireStatus));
        };

        alignas(8) std::uint8_t stackBuffer[128];
        BML_BehaviorGraphValue wire{};
        wire.StructSize = sizeof(wire);
        BML_BehaviorStatus status = Detail::EmptyStatus();
        std::uint32_t payloadSize = 0;
        int code = Detail::WireCode(
            api->ReadSlotValue(session.Handle(), &target, &wire, stackBuffer,
                               static_cast<std::uint32_t>(sizeof(stackBuffer)),
                               &payloadSize, &status),
            status);
        if (code == BML_OK) {
            if (payloadSize > sizeof(stackBuffer))
                return Result<ObservedValue>::Failure(
                    BML_ERROR_MALFORMED_MESSAGE, Detail::ReadStatus(status));
            return decode(wire, Detail::PayloadView{stackBuffer, payloadSize}, status);
        }
        if (code != BML_ERROR_BUFFER_TOO_SMALL)
            return Result<ObservedValue>::Failure(code, Detail::ReadStatus(status));
        if (payloadSize == 0)
            return Result<ObservedValue>::Failure(
                BML_ERROR_MALFORMED_MESSAGE, Detail::ReadStatus(status));

        std::vector<std::uint8_t> payload(payloadSize);
        wire = {};
        wire.StructSize = sizeof(wire);
        status = Detail::EmptyStatus();
        std::uint32_t written = 0;
        code = Detail::WireCode(
            api->ReadSlotValue(session.Handle(), &target, &wire,
                               payload.data(), payloadSize, &written, &status),
            status);
        if (code != BML_OK)
            return Result<ObservedValue>::Failure(code, Detail::ReadStatus(status));
        if (written != payload.size())
            return Result<ObservedValue>::Failure(
                BML_ERROR_MALFORMED_MESSAGE, Detail::ReadStatus(status));
        return decode(wire, payload, status);
    } catch (const std::bad_alloc &) {
        return Result<ObservedValue>::Failure(BML_ERROR_OUT_OF_MEMORY);
    } catch (...) {
        return Result<ObservedValue>::Failure(BML_ERROR_FAIL);
    }
}

template <class T>
inline Result<T> LiveSlot::ReadAs(const Session &session) const {
    auto observed = Read(session);
    if (!observed)
        return Result<T>::Failure(observed.Code(), observed.GetStatus());
    return observed->As<T>();
}

inline Result<void> LiveSlot::Write(const Session &session,
                                    const Value &value,
                                    bool propagate) const {
    if (!*this || !session)
        return Result<void>::Failure(BML_ERROR_INVALID_HANDLE);
    const BML_BehaviorInterfaceV2 *api = session.Api();
    if (!api || !BML_BEHAVIOR_HAS_2_1(api))
        return Result<void>::Failure(BML_ERROR_VERSION_MISMATCH);
    const Selector slotSelector = Selector::At(m_Index);
    const BML_BehaviorSlotTarget target = MakeWireTarget(
        slotSelector, propagate ? BML_BEHAVIOR_WRITE_PROPAGATE
                                : BML_BEHAVIOR_WRITE_NONE);

    const BML_BehaviorValue wire = Detail::Wire::From(value);
    BML_BehaviorStatus status = Detail::EmptyStatus();
    const int code = Detail::WireCode(
        api->WriteSlotValue(session.Handle(), &target, &wire, &status), status);
    return code == BML_OK
        ? Result<void>::Success(Detail::ReadStatus(status))
        : Result<void>::Failure(code, Detail::ReadStatus(status));
}

inline Result<Graph> Graph::Inspect(const Node &node) const {
    if (!m_Data || node.m_Graph != m_Data) {
        Status status;
        status.Error = Error::GraphLocalityInvalid;
        status.Phase = Phase::Edit;
        status.Message = "The Behavior Node belongs to another Graph snapshot.";
        return Result<Graph>::Failure(BML_ERROR_INVALID_PARAMETER,
                                      std::move(status));
    }
    if (!node.IsGraph()) {
        Status status;
        status.Error = Error::InterfaceUnsupported;
        status.Phase = Phase::Edit;
        status.Message = "The selected Behavior Node is not graph-backed.";
        return Result<Graph>::Failure(BML_ERROR_INVALID_PARAMETER,
                                      std::move(status));
    }
    return Read(m_Session, node.Object(), m_View);
}

inline Result<Behavior::Layout> Detail::Run::Layout() const {
    if (!*this)
        return Result<Behavior::Layout>::Failure(BML_ERROR_INVALID_HANDLE);
    try {
        BML_BehaviorLayout wire{};
        wire.StructSize = sizeof(wire);
        BML_BehaviorStatus status = EmptyStatus();
        std::uint32_t payloadSize = 0;
        int code = m_Session->Api->ReadLiveLayout(
            m_Handle, &wire, nullptr, 0, &payloadSize, &status);
        code = WireCode(code, status);
        if (code != BML_OK && code != BML_ERROR_BUFFER_TOO_SMALL)
            return Result<Behavior::Layout>::Failure(code, ReadStatus(status));
        std::vector<std::uint8_t> payload(payloadSize);
        if (payloadSize) {
            wire = {};
            wire.StructSize = sizeof(wire);
            status = EmptyStatus();
            std::uint32_t written = 0;
            code = m_Session->Api->ReadLiveLayout(
                m_Handle, &wire, payload.data(), payloadSize,
                &written, &status);
            code = WireCode(code, status);
            if (code != BML_OK)
                return Result<Behavior::Layout>::Failure(
                    code, ReadStatus(status));
            if (written != payload.size())
                return Result<Behavior::Layout>::Failure(
                    BML_ERROR_MALFORMED_MESSAGE);
        }
        Behavior::Layout layout;
        if (!ReadLayout(wire, payload, layout) ||
            layout.Origin != LayoutOrigin::Live ||
            layout.PrototypeRef.Id != m_Prototype.Id ||
            (m_Prototype.Generation &&
             layout.PrototypeRef.Generation != m_Prototype.Generation))
            return Result<Behavior::Layout>::Failure(
                BML_ERROR_MALFORMED_MESSAGE);
        return Result<Behavior::Layout>::Success(
            std::move(layout), ReadStatus(status));
    } catch (const std::bad_alloc &) {
        return Result<Behavior::Layout>::Failure(BML_ERROR_OUT_OF_MEMORY);
    } catch (...) {
        return Result<Behavior::Layout>::Failure(BML_ERROR_FAIL);
    }
}

inline Result<Graph> Detail::Run::Inspect(View view) const {
    if (!*this)
        return Result<Graph>::Failure(BML_ERROR_INVALID_HANDLE);
    return Graph::ReadRun(m_Session, m_Handle, view);
}

inline Result<Behavior::Slot> ResolveLiveSlot(
    const Behavior::Layout &layout, SlotKind kind,
    const Selector &selector) {
    const BML_BehaviorSelector wire = Detail::Wire::From(selector);
    const Behavior::Slot *match = nullptr;
    for (const Behavior::Slot &slot : layout.Slots) {
        if (slot.Kind != kind)
            continue;
        bool selected = false;
        switch (wire.Kind) {
        case BML_BEHAVIOR_SELECTOR_ONLY:
            selected = true;
            break;
        case BML_BEHAVIOR_SELECTOR_INDEX:
            selected = slot.Index == wire.Index;
            break;
        case BML_BEHAVIOR_SELECTOR_NAME:
            selected = slot.Occurrence == wire.Occurrence &&
                slot.Name == std::string_view(
                    wire.Name.Data ? wire.Name.Data : "", wire.Name.Length);
            break;
        case BML_BEHAVIOR_SELECTOR_UNIQUE_NAME:
            selected = slot.Name == std::string_view(
                wire.Name.Data ? wire.Name.Data : "", wire.Name.Length);
            break;
        default:
            return Result<Behavior::Slot>::Failure(
                BML_ERROR_INVALID_PARAMETER);
        }
        if (!selected)
            continue;
        if (match) {
            Status status;
            status.Error = Error::SlotAmbiguous;
            status.Phase = Phase::Binding;
            status.Message = "The live Behavior slot selector is ambiguous.";
            return Result<Behavior::Slot>::Failure(
                BML_ERROR_FAIL, std::move(status));
        }
        match = &slot;
    }
    if (!match) {
        Status status;
        status.Error = Error::SlotNotFound;
        status.Phase = Phase::Binding;
        status.Message = "The live Behavior slot selector did not match.";
        return Result<Behavior::Slot>::Failure(
            BML_ERROR_NOT_FOUND, std::move(status));
    }
    return Result<Behavior::Slot>::Success(*match);
}

inline Result<std::uint64_t> Detail::Run::Set(
    const Behavior::Slot &slot, const Behavior::Value &value) const {
    if (!*this || !BML_IFACE_HAS(m_Session->Api, BML_BehaviorInterfaceV2, Set))
        return Result<std::uint64_t>::Failure(BML_ERROR_INVALID_HANDLE);
    BML_BehaviorSlotRef target = Wire::From(slot);
    const BML_BehaviorValue wire = Wire::From(value);
    BML_BehaviorStatus status = EmptyStatus();
    std::uint64_t generation = 0;
    const int code = WireCode(
        m_Session->Api->Set(
            m_Handle, &target, &wire, &generation, &status),
        status);
    return code == BML_OK
        ? Result<std::uint64_t>::Success(generation, ReadStatus(status))
        : Result<std::uint64_t>::Failure(code, ReadStatus(status));
}

inline Result<std::uint64_t> Detail::Run::Set(
    SlotKind kind, const Selector &slot,
    const Behavior::Value &value) const {
    if (!*this)
        return Result<std::uint64_t>::Failure(BML_ERROR_INVALID_HANDLE);
    auto layout = Layout();
    if (!layout)
        return Result<std::uint64_t>::Failure(
            layout.Code(), layout.GetStatus());
    auto resolved = ResolveLiveSlot(layout.Value(), kind, slot);
    if (!resolved)
        return Result<std::uint64_t>::Failure(
            resolved.Code(), resolved.GetStatus());
    return Set(resolved.Value(), value);
}

inline Result<std::uint64_t> Detail::Run::Bind(
    const Behavior::Slot &slot, const Port &source,
    Relation relation) const {
    if (!*this || !BML_IFACE_HAS(m_Session->Api, BML_BehaviorInterfaceV2, Bind))
        return Result<std::uint64_t>::Failure(BML_ERROR_INVALID_HANDLE);
    BML_BehaviorSlotRef target = Wire::From(slot);
    BML_BehaviorValueRef value{};
    value.StructSize = sizeof(value);
    value.Kind = static_cast<std::uint32_t>(source.Kind());
    value.LayoutGeneration = source.LayoutGeneration();
    value.Node = source.Object();
    value.Slot = Wire::From(source.Slot());
    BML_BehaviorStatus status = EmptyStatus();
    std::uint64_t generation = 0;
    const int code = WireCode(
        m_Session->Api->Bind(
            m_Handle, &target, &value,
            static_cast<std::uint32_t>(relation), &generation, &status),
        status);
    return code == BML_OK
        ? Result<std::uint64_t>::Success(generation, ReadStatus(status))
        : Result<std::uint64_t>::Failure(code, ReadStatus(status));
}

inline Result<std::uint64_t> Detail::Run::Settings(
    std::initializer_list<SlotValue> values) const {
    try {
        return Settings(std::vector<SlotValue>(values));
    } catch (const std::bad_alloc &) {
        return Result<std::uint64_t>::Failure(BML_ERROR_OUT_OF_MEMORY);
    } catch (...) {
        return Result<std::uint64_t>::Failure(BML_ERROR_FAIL);
    }
}

inline Result<std::uint64_t> Detail::Run::Settings(
    const std::vector<SlotValue> &values) const {
    if (!*this || values.size() == 0 ||
        !BML_IFACE_HAS(m_Session->Api, BML_BehaviorInterfaceV2, Configure))
        return Result<std::uint64_t>::Failure(BML_ERROR_INVALID_HANDLE);
    try {
        std::vector<BML_BehaviorBinding> bindings;
        bindings.reserve(values.size());
        for (const SlotValue &value : values) {
            BML_BehaviorBinding wire{};
            wire.StructSize = sizeof(wire);
            wire.Slot = Wire::From(value.Slot);
            wire.Value = Wire::From(value.Data);
            bindings.push_back(wire);
        }
        BML_BehaviorSettingStage stage{};
        stage.StructSize = sizeof(stage);
        stage.Settings = bindings.data();
        stage.SettingCount = static_cast<std::uint32_t>(bindings.size());
        BML_BehaviorStatus status = EmptyStatus();
        std::uint64_t generation = 0;
        const int code = WireCode(
            m_Session->Api->Configure(
                m_Handle, &stage, 1, &generation, &status),
            status);
        return code == BML_OK
            ? Result<std::uint64_t>::Success(generation, ReadStatus(status))
            : Result<std::uint64_t>::Failure(code, ReadStatus(status));
    } catch (const std::bad_alloc &) {
        return Result<std::uint64_t>::Failure(BML_ERROR_OUT_OF_MEMORY);
    } catch (...) {
        return Result<std::uint64_t>::Failure(BML_ERROR_FAIL);
    }
}

inline Result<Graph> Graph::Logical() const {
    return Read(m_Session, m_Root, View::Logical);
}

inline Result<Graph> Graph::Live() const {
    return Read(m_Session, m_Root, View::Live);
}

inline Result<Behavior::Layout> Graph::Layout(const Node &node) const {
    if (!m_Session || !m_Session->Api || !m_Session->Handle)
        return Result<Behavior::Layout>::Failure(BML_ERROR_INVALID_HANDLE);
    if (!node || node.m_Graph != m_Data) {
        Status status;
        status.Error = Error::GraphLocalityInvalid;
        status.Phase = Phase::Layout;
        status.Message = "The Node belongs to a different Graph snapshot.";
        return Result<Behavior::Layout>::Failure(
            BML_ERROR_INVALID_PARAMETER, std::move(status));
    }
    try {
        BML_BehaviorLayout wire{};
        wire.StructSize = sizeof(wire);
        BML_BehaviorStatus status = Detail::EmptyStatus();
        std::uint32_t payloadSize = 0;
        int code = m_Session->Api->ReadNodeLayout(
            m_Session->Handle, node.Object(), &wire, nullptr, 0,
            &payloadSize, &status);
        code = Detail::WireCode(code, status);
        if (code != BML_OK && code != BML_ERROR_BUFFER_TOO_SMALL)
            return Result<Behavior::Layout>::Failure(
                code, Detail::ReadStatus(status));
        std::vector<std::uint8_t> payload(payloadSize);
        if (payloadSize) {
            wire = {};
            wire.StructSize = sizeof(wire);
            status = Detail::EmptyStatus();
            std::uint32_t written = 0;
            code = m_Session->Api->ReadNodeLayout(
                m_Session->Handle, node.Object(), &wire, payload.data(),
                payloadSize, &written, &status);
            code = Detail::WireCode(code, status);
            if (code != BML_OK)
                return Result<Behavior::Layout>::Failure(
                    code, Detail::ReadStatus(status));
            if (written != payload.size())
                return Result<Behavior::Layout>::Failure(
                    BML_ERROR_MALFORMED_MESSAGE);
        }
        Behavior::Layout layout;
        if (!Detail::ReadLayout(wire, payload, layout) ||
            layout.Origin != LayoutOrigin::Live ||
            layout.PrototypeRef.Id != node.Prototype())
            return Result<Behavior::Layout>::Failure(
                BML_ERROR_MALFORMED_MESSAGE);
        if (layout.Generation != node.LayoutGeneration()) {
            Status changed;
            changed.Error = Error::LayoutChanged;
            changed.Phase = Phase::Binding;
            changed.Message =
                "The Node belongs to an older Behavior Layout.";
            return Result<Behavior::Layout>::Failure(
                BML_ERROR_FAIL, std::move(changed));
        }
        return Result<Behavior::Layout>::Success(
            std::move(layout), Detail::ReadStatus(status));
    } catch (const std::bad_alloc &) {
        return Result<Behavior::Layout>::Failure(BML_ERROR_OUT_OF_MEMORY);
    } catch (...) {
        return Result<Behavior::Layout>::Failure(BML_ERROR_FAIL);
    }
}

inline Result<ObservedValue> Graph::Read(const Port &port) const {
    if (!m_Session || !m_Session->Api || !m_Session->Handle)
        return Result<ObservedValue>::Failure(BML_ERROR_INVALID_HANDLE);
    if (!port || port.m_Graph != m_Data) {
        Status status;
        status.Error = Error::GraphLocalityInvalid;
        status.Phase = Phase::Binding;
        status.Message = "The Port belongs to a different Graph snapshot.";
        return Result<ObservedValue>::Failure(
            BML_ERROR_INVALID_PARAMETER, std::move(status));
    }
    try {
        BML_BehaviorSelector selector = Detail::Wire::From(port.Slot());
        BML_BehaviorGraphValue wire{};
        wire.StructSize = sizeof(wire);
        BML_BehaviorStatus status = Detail::EmptyStatus();
        std::uint32_t payloadSize = 0;
        int code = m_Session->Api->ReadValue(
            m_Session->Handle, port.Object(),
            static_cast<std::uint32_t>(port.Kind()), port.LayoutGeneration(),
            &selector,
            BML_BEHAVIOR_READ_NON_FORCING, &wire, nullptr, 0,
            &payloadSize, &status);
        code = Detail::WireCode(code, status);
        if (code != BML_OK && code != BML_ERROR_BUFFER_TOO_SMALL)
            return Result<ObservedValue>::Failure(
                code, Detail::ReadStatus(status));
        std::vector<std::uint8_t> payload(payloadSize);
        if (payloadSize) {
            wire = {};
            wire.StructSize = sizeof(wire);
            status = Detail::EmptyStatus();
            std::uint32_t written = 0;
            code = m_Session->Api->ReadValue(
                m_Session->Handle, port.Object(),
                static_cast<std::uint32_t>(port.Kind()),
                port.LayoutGeneration(), &selector,
                BML_BEHAVIOR_READ_NON_FORCING, &wire, payload.data(),
                payloadSize, &written, &status);
            code = Detail::WireCode(code, status);
            if (code != BML_OK)
                return Result<ObservedValue>::Failure(
                    code, Detail::ReadStatus(status));
            if (written != payload.size())
                return Result<ObservedValue>::Failure(
                    BML_ERROR_MALFORMED_MESSAGE);
        }
        ObservedValue observed;
        if (!Detail::ReadObserved(wire, payload, observed))
            return Result<ObservedValue>::Failure(
                BML_ERROR_MALFORMED_MESSAGE);
        return Result<ObservedValue>::Success(
            std::move(observed), Detail::ReadStatus(status));
    } catch (const std::bad_alloc &) {
        return Result<ObservedValue>::Failure(BML_ERROR_OUT_OF_MEMORY);
    } catch (...) {
        return Result<ObservedValue>::Failure(BML_ERROR_FAIL);
    }
}

template <class Function>
Result<Behavior::Watch> Graph::OpenWatch(
    BML_BehaviorWatchSpec spec, Function &&callback) const {
    if (!m_Session || !m_Session->Api || !m_Session->Handle)
        return Result<Behavior::Watch>::Failure(BML_ERROR_INVALID_HANDLE);
    using Holder = Detail::WatchFunction<Function>;
    Holder *holder = nullptr;
    try {
        holder = new Holder(std::forward<Function>(callback));
        BML_BehaviorWatchFunction function{};
        function.StructSize = sizeof(function);
        function.State = holder;
        function.Retain = &Holder::Retain;
        function.Release = &Holder::Release;
        function.Invoke = &Holder::Invoke;
        BML_BehaviorWatch handle = nullptr;
        BML_BehaviorStatus status = Detail::EmptyStatus();
        const int code = Detail::WireCode(
            m_Session->Api->Watch(
                m_Session->Handle, &spec, &function, &handle, &status),
            status);
        Behavior::Watch owned(m_Session, handle);
        Holder::Release(holder);
        holder = nullptr;
        if (code != BML_OK || !handle) {
            return Result<Behavior::Watch>::Failure(
                code == BML_OK ? BML_ERROR_MALFORMED_MESSAGE : code,
                Detail::ReadStatus(status));
        }
        return Result<Behavior::Watch>::Success(
            std::move(owned),
            Detail::ReadStatus(status));
    } catch (const std::bad_alloc &) {
        if (holder)
            Holder::Release(holder);
        return Result<Behavior::Watch>::Failure(BML_ERROR_OUT_OF_MEMORY);
    } catch (...) {
        if (holder)
            Holder::Release(holder);
        return Result<Behavior::Watch>::Failure(BML_ERROR_FAIL);
    }
}

template <class Function>
Result<Behavior::Watch> Graph::Watch(
    GraphChanged, Function &&callback) const {
    BML_BehaviorWatchSpec spec{};
    spec.StructSize = sizeof(spec);
    spec.Kind = BML_BEHAVIOR_WATCH_GRAPH;
    spec.View = static_cast<std::uint32_t>(m_View);
    spec.Root = m_Root;
    spec.Slot.StructSize = sizeof(spec.Slot);
    spec.Read = BML_BEHAVIOR_READ_NON_FORCING;
    return OpenWatch(spec, std::forward<Function>(callback));
}

template <class Function>
Result<Behavior::Watch> Graph::Watch(
    LayoutChanged change, Function &&callback) const {
    BML_BehaviorWatchSpec spec{};
    spec.StructSize = sizeof(spec);
    spec.Kind = BML_BEHAVIOR_WATCH_LAYOUT;
    spec.View = static_cast<std::uint32_t>(m_View);
    spec.Node = change.Node;
    spec.LayoutGeneration = change.LayoutGeneration;
    spec.Slot.StructSize = sizeof(spec.Slot);
    spec.Read = BML_BEHAVIOR_READ_NON_FORCING;
    return OpenWatch(spec, std::forward<Function>(callback));
}

template <class Function>
Result<Behavior::Watch> Graph::Watch(
    Sampled change, Function &&callback) const {
    BML_BehaviorWatchSpec spec{};
    spec.StructSize = sizeof(spec);
    spec.Kind = BML_BEHAVIOR_WATCH_SAMPLED_VALUE;
    spec.View = static_cast<std::uint32_t>(m_View);
    spec.Node = change.Value.Object();
    spec.SlotKind = static_cast<std::uint32_t>(change.Value.Kind());
    spec.LayoutGeneration = change.Value.LayoutGeneration();
    spec.Slot = Detail::Wire::From(change.Value.Slot());
    spec.Read = BML_BEHAVIOR_READ_NON_FORCING;
    return OpenWatch(spec, std::forward<Function>(callback));
}

inline Detail::BlockSpec &Block::Change() {
    if (!m_State)
        throw std::logic_error("Cannot configure an empty Behavior Block.");
    if (m_State.use_count() != 1)
        m_State = std::make_shared<Detail::BlockState>(m_State->Spec);
    else
        m_State->Compiled.reset();
    return m_State->Spec;
}

inline void Block::SetType(
    std::vector<Detail::BlockSpec::ParameterType> &types,
    const Selector &slot, CKGUID type) {
    const BML_BehaviorSelector requested = Detail::Wire::From(slot);
    const auto same = [&](const Detail::BlockSpec::ParameterType &current) {
        const BML_BehaviorSelector existing =
            Detail::Wire::From(current.Slot);
        if (existing.Kind != requested.Kind ||
            existing.Index != requested.Index ||
            existing.Occurrence != requested.Occurrence ||
            existing.Name.Length != requested.Name.Length)
            return false;
        if (!existing.Name.Length)
            return true;
        return std::string_view(existing.Name.Data, existing.Name.Length) ==
            std::string_view(requested.Name.Data, requested.Name.Length);
    };
    const auto found = std::find_if(types.begin(), types.end(), same);
    if (found == types.end())
        types.push_back({slot, type});
    else
        found->Type = type;
}

inline Result<std::shared_ptr<const Detail::CompiledBlock>> Block::Compile(
    bool requireDeclared) const {
    if (!m_Session || !m_Session->Api || !m_Session->Handle || !m_State)
        return Result<std::shared_ptr<const Detail::CompiledBlock>>::Failure(
            BML_ERROR_INVALID_HANDLE);
    if (m_State->Compiled &&
        (!requireDeclared || m_State->Compiled->Declared)) {
        return Result<std::shared_ptr<const Detail::CompiledBlock>>::Success(
            m_State->Compiled);
    }
    try {
        auto compiled = Detail::Compiler{}(
            m_Session, m_State->Spec, requireDeclared);
        if (!compiled)
            return compiled;
        m_State->Spec = compiled.Value()->Spec;
        m_State->Compiled = compiled.Value();
        return compiled;
    } catch (const std::bad_alloc &) {
        return Result<std::shared_ptr<const Detail::CompiledBlock>>::Failure(
            BML_ERROR_OUT_OF_MEMORY);
    } catch (...) {
        return Result<std::shared_ptr<const Detail::CompiledBlock>>::Failure(
            BML_ERROR_FAIL);
    }
}

inline Result<void> Block::Validate() const {
    auto compiled = Compile(true);
    if (!compiled)
        return Result<void>::Failure(compiled.Code(), compiled.GetStatus());
    return Result<void>::Success(compiled.GetStatus());
}

inline Status Block::Accept(const BML_BehaviorRunInfo &info,
                            RunKind kind) const {
    Status status;
    const auto reject = [&](Error error, std::string message) {
        status.Error = error;
        status.Phase = Phase::Prototype;
        status.Prototype = m_State
            ? m_State->Spec.PrototypeRef.Id : CKGUID(0, 0);
        status.Message = std::move(message);
    };
    if (!m_State || !Detail::ValidRunInfo(info) ||
        info.Kind != static_cast<std::uint32_t>(kind)) {
        reject(Error::StateInvalid,
               "The Behavior Run description is malformed.");
        return status;
    }

    const Prototype actual(
        Detail::NativeGuid(info.Prototype.Prototype),
        info.Prototype.Generation);
    const Prototype selected = m_State->Spec.PrototypeRef;
    if (!Detail::HasGuid(actual.Id) || actual.Id != selected.Id) {
        reject(Error::PrototypeChanged,
               "The created Behavior does not use the selected Prototype.");
        return status;
    }
    if (selected.Generation &&
        actual.Generation != selected.Generation) {
        reject(Error::PrototypeChanged,
               "The created Behavior uses another Prototype provider generation.");
        return status;
    }
    if (!selected.Generation && actual.Generation) {
        // This is the first authoritative provider identity for a Block whose
        // declared Layout was unavailable. All unchanged copies share it.
        m_State->Spec.PrototypeRef = actual;
        m_State->Compiled.reset();
    }
    return status;
}

template <class Handle, class Function>
Result<Handle> Block::Open(RunKind kind, FramePolicy frames,
                           Function function) const {
    auto compiled = Compile();
    if (!compiled)
        return Result<Handle>::Failure(compiled.Code(), compiled.GetStatus());
    try {
        BML_BehaviorRun run = nullptr;
        BML_BehaviorRunInfo info = Detail::EmptyRunInfo();
        BML_BehaviorStatus status = Detail::EmptyStatus();
        const BML_BehaviorBlock wire = compiled.Value()->Wire;
        BML_BehaviorFramePolicy wireFrames{};
        wireFrames.StructSize = sizeof(wireFrames);
        wireFrames.Kind = frames.Kind;
        wireFrames.Limit = frames.Limit;
        wireFrames.Flags = frames.Flags;
        const int code = Detail::WireCode(
            function(&wire, &wireFrames, &run, &info, &status), status);
        if (code != BML_OK) {
            if (run && m_Session->Api->CloseRun)
                m_Session->Api->CloseRun(run);
            return Result<Handle>::Failure(code, Detail::ReadStatus(status));
        }
        if (!run)
            return Result<Handle>::Failure(
                BML_ERROR_MALFORMED_MESSAGE, Detail::ReadStatus(status));
        const Prototype prototype(
            Detail::NativeGuid(info.Prototype.Prototype),
            info.Prototype.Generation);
        Detail::Run owned(m_Session, run, kind, prototype);
        Status accepted = Accept(info, kind);
        if (!accepted) {
            return Result<Handle>::Failure(
                BML_ERROR_MALFORMED_MESSAGE, std::move(accepted));
        }
        return Result<Handle>::Success(
            Handle(std::move(owned)),
            Detail::ReadStatus(status));
    } catch (const std::bad_alloc &) {
        return Result<Handle>::Failure(BML_ERROR_OUT_OF_MEMORY);
    } catch (...) {
        return Result<Handle>::Failure(BML_ERROR_FAIL);
    }
}

inline Result<Behavior::Call> Block::Call(
    const Selector &input, FramePolicy frames) const {
    return Call(ObjectRef{}, input, frames);
}

inline Result<Behavior::Call> Block::Call(
    ObjectRef owner, const Selector &input,
    FramePolicy frames) const {
    return Open<Behavior::Call>(
        RunKind::Call, frames,
        [&](const BML_BehaviorBlock *wire,
            const BML_BehaviorFramePolicy *policy, BML_BehaviorRun *run,
            BML_BehaviorRunInfo *info, BML_BehaviorStatus *status) {
            const BML_BehaviorSelector selector = Detail::Wire::From(input);
            return m_Session->Api->Call(m_Session->Handle, owner, wire, policy,
                                        &selector, run, info, status);
        });
}

inline Result<Task> Block::Start(
    const Selector &input, FramePolicy frames) const {
    return Start(ObjectRef{}, input, frames);
}

inline Result<Task> Block::Start(
    ObjectRef owner, const Selector &input,
    FramePolicy frames) const {
    return Open<Task>(
        RunKind::Task, frames,
        [&](const BML_BehaviorBlock *wire,
            const BML_BehaviorFramePolicy *policy, BML_BehaviorRun *run,
            BML_BehaviorRunInfo *info, BML_BehaviorStatus *status) {
            const BML_BehaviorSelector selector = Detail::Wire::From(input);
            return m_Session->Api->Start(m_Session->Handle, owner, wire, policy,
                                         &selector, run, info, status);
        });
}

inline Result<Instance> Block::Spawn(
    FramePolicy frames) const {
    return Spawn(ObjectRef{}, frames);
}

inline Result<Instance> Block::Spawn(
    ObjectRef owner, FramePolicy frames) const {
    return Open<Instance>(
        RunKind::Instance, frames,
        [&](const BML_BehaviorBlock *wire,
            const BML_BehaviorFramePolicy *policy, BML_BehaviorRun *run,
            BML_BehaviorRunInfo *info, BML_BehaviorStatus *status) {
            return m_Session->Api->Spawn(m_Session->Handle, owner, wire, policy,
                                         run, info, status);
        });
}

inline Result<Instance> Block::SpawnIn(
    ObjectRef graph, FramePolicy frames) const {
    return Open<Instance>(
        RunKind::Instance, frames,
        [&](const BML_BehaviorBlock *wire,
            const BML_BehaviorFramePolicy *policy, BML_BehaviorRun *run,
            BML_BehaviorRunInfo *info, BML_BehaviorStatus *status) {
            if (!BML_IFACE_HAS(m_Session->Api, BML_BehaviorInterfaceV2,
                               AttachBlock))
                return BML_ERROR_VERSION_MISMATCH;
            return m_Session->Api->AttachBlock(m_Session->Handle, graph, wire,
                                               policy, run, info, status);
        });
}

inline Result<Instance> Block::SpawnIn(
    const Graph &graph, FramePolicy frames) const {
    return SpawnIn(graph.m_Root, frames);
}

inline Result<Task> Call::Continue() {
    if (!m_Run)
        return Result<Task>::Failure(BML_ERROR_INVALID_HANDLE);
    BML_BehaviorRunInfo info = Detail::EmptyRunInfo();
    BML_BehaviorStatus status = Detail::EmptyStatus();
    const int code = Detail::WireCode(
        m_Run.m_Session->Api->Continue(
            m_Run.m_Handle, &info, &status),
        status);
    if (code != BML_OK)
        return Result<Task>::Failure(code, Detail::ReadStatus(status));
    if (!m_Run.Matches(info, RunKind::Task))
        return Result<Task>::Failure(BML_ERROR_MALFORMED_MESSAGE,
                                     Detail::ReadStatus(status));
    m_Run.m_Kind = RunKind::Task;
    return Result<Task>::Success(Task(std::move(m_Run)),
                                 Detail::ReadStatus(status));
}


struct Submission::State {
    std::shared_ptr<Detail::SessionState> Session;
    BML_BehaviorSubmission Handle = nullptr;
    // The loader retains callback state. Port and Node matching only needs
    // the author's control block, even after its Edit has gone out of scope.
    struct Symbols {
        std::weak_ptr<Detail::EditProgram> Edit;
        std::uint64_t Binding;
        std::uint32_t HandleLimit;
    };
    std::vector<Symbols> Edits;
    std::uint64_t NextBinding = 1;

    void Remember(const std::vector<Detail::PatchSymbols> &symbols) {
        Edits.reserve(Edits.size() + symbols.size());
        for (const auto &entry : symbols)
            Edits.push_back({entry.Edit, entry.Binding, entry.HandleLimit});
        NextBinding = symbols.back().Binding + 1;
    }

    ~State() {
        if (Handle)
            (void) Session->Api->CloseSubmission(Session->Handle, Handle, nullptr);
    }

    bool OwnsSymbol(const std::weak_ptr<Detail::EditProgram> &author,
                    std::uint32_t scope, std::uint32_t id, std::uint64_t binding) const {
        const std::owner_less<std::weak_ptr<Detail::EditProgram>> before;
        return std::any_of(Edits.begin(), Edits.end(), [&](const auto &edit) {
            return edit.Binding == binding && id && id < edit.HandleLimit &&
                scope < edit.HandleLimit && !before(author, edit.Edit) && !before(edit.Edit, author);
        });
    }

    [[nodiscard]] Result<BML_BehaviorPortRef> Resolve(
        const Edit::Port &port, std::uint64_t binding = 0) const {
        const std::owner_less<std::weak_ptr<Detail::EditProgram>> before;
        const auto it = std::find_if(Edits.begin(), Edits.end(),
            [&](const Symbols &edit) {
                const std::weak_ptr<Detail::EditProgram> authored = edit.Edit;
                return (!binding || binding == edit.Binding) &&
                    port.m_Id && port.m_Id < edit.HandleLimit &&
                    port.m_Scope < edit.HandleLimit &&
                    !before(authored, port.m_Edit) && !before(port.m_Edit, authored);
            });
        if (it == Edits.end())
            return Result<BML_BehaviorPortRef>::Failure(BML_ERROR_INVALID_PARAMETER);
        BML_BehaviorPortRef wire{};
        wire.StructSize = sizeof(wire);
        wire.Graph = port.m_Scope;
        wire.Handle = port.m_Id;
        wire.Kind = port.m_Kind;
        wire.Binding = it->Binding;
        wire.Type = Detail::WireGuid(port.m_Type);
        wire.Slot = Detail::Wire::From(port.m_Slot);
        return Result<BML_BehaviorPortRef>::Success(wire);
    }
};

inline Submission::operator bool() const noexcept {
    return m_State && m_State->Handle;
}

inline Result<SubmissionInfo> Submission::Info() const {
    if (!*this)
        return Result<SubmissionInfo>::Failure(BML_ERROR_INVALID_HANDLE);
    BML_BehaviorSubmissionInfo info{};
    info.StructSize = sizeof(info);
    info.RequestedEnabled = 1;
    auto status = Detail::EmptyStatus();
    const auto &session = m_State->Session;
    const int code = Detail::WireCode(session->Api->ReadSubmission(
        session->Handle, m_State->Handle, &info, &status), status);
    if (code != BML_OK)
        return Result<SubmissionInfo>::Failure(code, Detail::ReadStatus(status));
    if (info.State < BML_BEHAVIOR_SUBMISSION_PENDING ||
        info.State > BML_BEHAVIOR_SUBMISSION_CONFLICTED || info.RequestedEnabled > 1)
        return Result<SubmissionInfo>::Failure(BML_ERROR_MALFORMED_MESSAGE);
    return Result<SubmissionInfo>::Success({
        static_cast<SubmissionState>(info.State), Detail::ReadStatus(info.ApplyFailure),
        Detail::ReadStatus(info.RestoreFailure), info.RequestedEnabled != 0});
}

inline Result<void> Submission::SetEnabled(bool enabled) {
    if (!*this)
        return Result<void>::Failure(BML_ERROR_INVALID_HANDLE);
    const auto state = m_State;
    const auto &session = state->Session;
    if (!BML_IFACE_HAS(session->Api, BML_BehaviorInterfaceV2, SetSubmissionEnabled))
        return Result<void>::Failure(BML_ERROR_VERSION_MISMATCH);
    auto status = Detail::EmptyStatus();
    const int code = Detail::WireCode(session->Api->SetSubmissionEnabled(
        session->Handle, state->Handle, enabled, &status), status);
    return code == BML_OK ? Result<void>::Success(Detail::ReadStatus(status))
                          : Result<void>::Failure(code, Detail::ReadStatus(status));
}

namespace Detail {

template <class T, class Read>
Result<std::vector<T>> ReadSubmissionList(Read read) {
    using Entries = Result<std::vector<T>>;
    auto status = EmptyStatus();
    std::uint32_t count = 0;
    int code = WireCode(read(static_cast<T *>(nullptr), 0u, &count, &status), status);
    if (code == BML_OK && !count)
        return Entries::Success(std::vector<T>{});
    if (code != BML_ERROR_BUFFER_TOO_SMALL || !count)
        return Entries::Failure(code == BML_OK ? BML_ERROR_MALFORMED_MESSAGE : code, ReadStatus(status));
    try {
        std::vector<T> entries(count);
        const auto capacity = count;
        status = EmptyStatus();
        code = WireCode(read(entries.data(), capacity, &count, &status), status);
        if (code != BML_OK || count > capacity)
            return Entries::Failure(code == BML_OK ? BML_ERROR_MALFORMED_MESSAGE : code, ReadStatus(status));
        entries.resize(count);
        return Entries::Success(std::move(entries));
    } catch (const std::bad_alloc &) {
        return Entries::Failure(BML_ERROR_OUT_OF_MEMORY);
    }
}

inline bool ValidInstallation(const BML_BehaviorInstallation &receipt) {
    return receipt.StructSize == sizeof(receipt) && !receipt.Reserved &&
        receipt.Id && receipt.World && receipt.Revision && receipt.Binding &&
        receipt.Graph.Domain && ValidObjectRef(receipt.Graph);
}

template <class Target, class Action>
auto WithSubmissionDefinition(const std::shared_ptr<SessionState> &session,
                              const std::vector<Target> &targets, std::uint64_t binding,
                              bool verifySnapshots, BML_BehaviorSubmissionSpec &spec,
                              Action action) {
    using Outcome = decltype(action(std::declval<std::vector<PatchSymbols> &>()));
    spec.Count = static_cast<std::uint32_t>(targets.size());
    if constexpr (std::is_same_v<Target, PatchTarget>) {
        auto compiled = PatchWire::Compile(session, targets, verifySnapshots, binding);
        if (!compiled)
            return Outcome::Failure(compiled.Code(), compiled.GetStatus());
        auto wire = std::move(compiled).Value();
        spec.Graphs = wire.Targets.data();
        return action(wire.Symbols);
    } else {
        static_assert(std::is_same_v<Target, PlanRule>);
        auto compiled = PlanWire::Compile(session, targets, binding);
        if (!compiled)
            return Outcome::Failure(compiled.Code(), compiled.GetStatus());
        auto wire = std::move(compiled).Value();
        spec.Scripts = wire.Rules.data();
        return action(wire.Symbols);
    }
}

} // namespace Detail

inline Result<std::vector<Submission::Installation>> Submission::Installations() const {
    using Entries = Result<std::vector<Installation>>;
    if (!*this)
        return Entries::Failure(BML_ERROR_INVALID_HANDLE);
    const auto &session = m_State->Session;
    if (!BML_IFACE_HAS(session->Api, BML_BehaviorInterfaceV2, ListInstallations))
        return Entries::Failure(BML_ERROR_VERSION_MISMATCH);
    auto result = Detail::ReadSubmissionList<BML_BehaviorInstallation>(
        [&](auto *out, auto capacity, auto *count, auto *status) {
            return session->Api->ListInstallations(session->Handle, m_State->Handle,
                                                    out, capacity, count, status);
        });
    if (!result)
        return Entries::Failure(result.Code(), result.GetStatus());
    try {
        std::vector<Installation> entries;
        entries.reserve(result->size());
        for (const auto &receipt : *result) {
            if (!Detail::ValidInstallation(receipt))
                return Entries::Failure(BML_ERROR_MALFORMED_MESSAGE);
            entries.push_back(Installation(m_State, receipt));
        }
        return Entries::Success(std::move(entries));
    } catch (const std::bad_alloc &) {
        return Entries::Failure(BML_ERROR_OUT_OF_MEMORY);
    }
}

template <class First, class... More>
inline Result<void> Submission::Replace(First &&first, More &&...more) {
    using Target = std::decay_t<First>;
    static_assert((std::is_same_v<Target, std::decay_t<More>> && ...));
    if (!*this)
        return Result<void>::Failure(BML_ERROR_INVALID_HANDLE);
    const auto state = m_State;
    const auto &session = state->Session;
    if (!BML_IFACE_HAS(session->Api, BML_BehaviorInterfaceV2, ReplaceSubmission))
        return Result<void>::Failure(BML_ERROR_VERSION_MISMATCH);
    try {
        std::vector<Target> targets;
        targets.reserve(1 + sizeof...(more));
        targets.push_back(std::forward<First>(first));
        (targets.push_back(std::forward<More>(more)), ...);
        BML_BehaviorSubmissionSpec spec{};
        spec.StructSize = sizeof(spec);
        return Detail::WithSubmissionDefinition(session, targets, state->NextBinding, false, spec,
            [&](auto &symbols) {
                state->Remember(symbols);
                auto status = Detail::EmptyStatus();
                const int code = Detail::WireCode(session->Api->ReplaceSubmission(
                    session->Handle, state->Handle, &spec, &status), status);
                // Keep prior identities while a deferred edit can still fall
                // back. Never prune a nested replacement made by a callback.
                if (state->Handle && state->NextBinding == symbols.back().Binding + 1) {
                    if (code != BML_OK) {
                        state->Edits.resize(state->Edits.size() - symbols.size());
                    } else if (BML_IFACE_HAS(session->Api, BML_BehaviorInterfaceV2, ReadSubmission)) {
                        BML_BehaviorSubmissionInfo info{};
                        info.StructSize = sizeof(info);
                        if (session->Api->ReadSubmission(session->Handle, state->Handle, &info, nullptr) == BML_OK &&
                            (info.State == BML_BEHAVIOR_SUBMISSION_APPLIED ||
                             info.State == BML_BEHAVIOR_SUBMISSION_DISABLED)) {
                            state->Edits.erase(state->Edits.begin(), state->Edits.end() - symbols.size());
                        }
                    }
                }
                return code == BML_OK ? Result<void>::Success(Detail::ReadStatus(status))
                                      : Result<void>::Failure(code, Detail::ReadStatus(status));
            });
    } catch (const std::bad_alloc &) {
        return Result<void>::Failure(BML_ERROR_OUT_OF_MEMORY);
    }
}

inline Result<Submission::Installation> Submission::Find(ObjectRef graph) const {
    return FindBinding(graph, 0);
}

inline Result<Submission::Installation> Submission::Find(
    ObjectRef graph, const Edit::Port &port) const {
    if (!*this)
        return Result<Installation>::Failure(BML_ERROR_INVALID_HANDLE);
    const auto first = m_State->Resolve(port);
    if (!first)
        return Result<Installation>::Failure(first.Code(), first.GetStatus());
    auto result = FindBinding(graph, first->Binding);
    for (const auto &edit : m_State->Edits) {
        if (edit.Binding == first->Binding || !m_State->Resolve(port, edit.Binding))
            continue;
        if (!result && result.GetStatus().Error != Error::QueryNotFound)
            return result;
        auto match = FindBinding(graph, edit.Binding);
        if (!match) {
            if (match.GetStatus().Error == Error::QueryNotFound)
                continue;
            return match;
        }
        if (result) {
            Status status;
            status.Error = Error::QueryAmbiguous;
            status.Phase = Phase::Edit;
            status.Message = "More than one installation matches the Edit Port.";
            return Result<Installation>::Failure(BML_ERROR_FAIL, std::move(status));
        }
        result = std::move(match);
    }
    return result;
}

inline Result<Submission::Installation> Submission::FindBinding(
    ObjectRef graph, std::uint64_t binding) const {
    if (!*this)
        return Result<Installation>::Failure(BML_ERROR_INVALID_HANDLE);
    BML_BehaviorInstallation receipt{};
    receipt.StructSize = sizeof(receipt);
    auto status = Detail::EmptyStatus();
    const auto &session = m_State->Session;
    const int code = Detail::WireCode(session->Api->FindInstallation(
        session->Handle, m_State->Handle, graph, binding, &receipt, &status), status);
    if (code != BML_OK)
        return Result<Installation>::Failure(code, Detail::ReadStatus(status));
    if (receipt.StructSize < sizeof(receipt) || !receipt.Id || !receipt.World ||
        !receipt.Revision || !receipt.Binding || !receipt.Graph.Domain ||
        !Detail::ValidObjectRef(receipt.Graph))
        return Result<Installation>::Failure(BML_ERROR_MALFORMED_MESSAGE);
    return Result<Installation>::Success(Installation(m_State, receipt));
}

inline Submission::Installation::operator bool() const noexcept {
    const auto state = m_State.lock();
    if (!state || !state->Handle || !m_Receipt.Id)
        return false;
    BML_BehaviorInstallation current{};
    current.StructSize = sizeof(current);
    const auto &session = state->Session;
    return session->Api->FindInstallation(session->Handle, state->Handle,
               m_Receipt.Graph, m_Receipt.Binding, &current, nullptr) == BML_OK &&
        current.Id == m_Receipt.Id && current.World == m_Receipt.World &&
        current.Revision == m_Receipt.Revision;
}

inline Result<ObjectRef> Submission::Installation::Resolve(const Edit::Node &node) const {
    const auto state = m_State.lock();
    if (!state || !state->Handle)
        return Result<ObjectRef>::Failure(BML_ERROR_INVALID_HANDLE);
    const auto &session = state->Session;
    if (!BML_IFACE_HAS(session->Api, BML_BehaviorInterfaceV2, ResolveInstallationNode))
        return Result<ObjectRef>::Failure(BML_ERROR_VERSION_MISMATCH);
    if (!state->OwnsSymbol(node.m_Edit, node.m_Scope, node.m_Id, m_Receipt.Binding))
        return Result<ObjectRef>::Failure(BML_ERROR_INVALID_PARAMETER);
    const BML_BehaviorNodeRef ref{sizeof(ref), node.m_Scope, node.m_Id, m_Receipt.Binding};
    auto status = Detail::EmptyStatus();
    ObjectRef object{};
    const int code = Detail::WireCode(session->Api->ResolveInstallationNode(
        session->Handle, state->Handle, &m_Receipt, &ref, &object, &status), status);
    if (code != BML_OK)
        return Result<ObjectRef>::Failure(code, Detail::ReadStatus(status));
    if (!object.Domain || !Detail::ValidObjectRef(object))
        return Result<ObjectRef>::Failure(BML_ERROR_MALFORMED_MESSAGE);
    return Result<ObjectRef>::Success(object);
}

inline Result<ObservedValue> Submission::Installation::Read(const Edit::Port &port) const {
    const auto state = m_State.lock();
    if (!state || !state->Handle)
        return Result<ObservedValue>::Failure(BML_ERROR_INVALID_HANDLE);
    const auto ref = state->Resolve(port, m_Receipt.Binding);
    if (!ref)
        return Result<ObservedValue>::Failure(ref.Code(), ref.GetStatus());
    const auto &session = state->Session;
    return Detail::ReadInstallationPayload(
        [&](auto *value, void *payload, auto capacity, auto *size, auto *status) {
            return session->Api->ReadInstallationValue(session->Handle, state->Handle,
                &m_Receipt, &ref.Value(), value, payload, capacity, size, status);
        });
}

inline Result<void> Submission::Installation::Set(const Edit::Port &port, const Value &value) const {
    const auto state = m_State.lock();
    if (!state || !state->Handle)
        return Result<void>::Failure(BML_ERROR_INVALID_HANDLE);
    const auto ref = state->Resolve(port, m_Receipt.Binding);
    if (!ref)
        return Result<void>::Failure(ref.Code(), ref.GetStatus());
    const auto &session = state->Session;
    const auto wire = Detail::Wire::From(value);
    auto status = Detail::EmptyStatus();
    const int code = Detail::WireCode(session->Api->WriteInstallationValue(
        session->Handle, state->Handle, &m_Receipt, &ref.Value(), &wire, &status), status);
    return code == BML_OK ? Result<void>::Success(Detail::ReadStatus(status))
                          : Result<void>::Failure(code, Detail::ReadStatus(status));
}

inline Result<void> Submission::SetInput(const Edit::Port &port, const Value &value) const {
    if (!*this)
        return Result<void>::Failure(BML_ERROR_INVALID_HANDLE);
    const auto &session = m_State->Session;
    const auto wire = Detail::Wire::From(value);
    auto status = Detail::EmptyStatus();
    if (BML_IFACE_HAS(session->Api, BML_BehaviorInterfaceV2, ReadSubmissionBindings) &&
        BML_IFACE_HAS(session->Api, BML_BehaviorInterfaceV2, SetSubmissionInputs)) {
        auto bindings = Detail::ReadSubmissionList<std::uint64_t>(
            [&](auto *out, auto capacity, auto *count, auto *readStatus) {
                return session->Api->ReadSubmissionBindings(session->Handle, m_State->Handle,
                                                             out, capacity, count, readStatus);
            });
        if (!bindings)
            return Result<void>::Failure(bindings.Code(), bindings.GetStatus());
        try {
            std::vector<BML_BehaviorPortRef> ports;
            for (const auto binding : *bindings) {
                if (auto match = m_State->Resolve(port, binding); match)
                    ports.push_back(match.Value());
            }
            if (ports.empty())
                return Result<void>::Failure(BML_ERROR_INVALID_PARAMETER);
            const int code = Detail::WireCode(session->Api->SetSubmissionInputs(
                session->Handle, m_State->Handle, ports.data(),
                static_cast<std::uint32_t>(ports.size()), &wire, &status), status);
            return code == BML_OK ? Result<void>::Success(Detail::ReadStatus(status))
                                  : Result<void>::Failure(code, Detail::ReadStatus(status));
        } catch (const std::bad_alloc &) {
            return Result<void>::Failure(BML_ERROR_OUT_OF_MEMORY);
        }
    }

    const auto ref = m_State->Resolve(port);
    if (!ref)
        return Result<void>::Failure(ref.Code(), ref.GetStatus());
    int code;
    if (std::count_if(m_State->Edits.begin(), m_State->Edits.end(),
            [&](const auto &edit) {
                return !edit.Edit.owner_before(port.m_Edit) && !port.m_Edit.owner_before(edit.Edit);
            }) == 1) {
        code = session->Api->SetSubmissionInput(
            session->Handle, m_State->Handle, &ref.Value(), &wire, &status);
    } else {
        if (!BML_IFACE_HAS(session->Api, BML_BehaviorInterfaceV2, SetSubmissionInputs))
            return Result<void>::Failure(BML_ERROR_VERSION_MISMATCH);
        try {
            std::vector<BML_BehaviorPortRef> ports;
            for (const auto &edit : m_State->Edits) {
                auto match = m_State->Resolve(port, edit.Binding);
                if (match)
                    ports.push_back(match.Value());
            }
            code = session->Api->SetSubmissionInputs(session->Handle, m_State->Handle,
                ports.data(), static_cast<std::uint32_t>(ports.size()), &wire, &status);
        } catch (const std::bad_alloc &) {
            return Result<void>::Failure(BML_ERROR_OUT_OF_MEMORY);
        }
    }
    code = Detail::WireCode(code, status);
    return code == BML_OK ? Result<void>::Success(Detail::ReadStatus(status))
                          : Result<void>::Failure(code, Detail::ReadStatus(status));
}

inline Result<CloseState> Submission::Close() {
    if (!*this)
        return Result<CloseState>::Success(CloseState::Closed);
    const auto &session = m_State->Session;
    auto status = Detail::EmptyStatus();
    const int code = Detail::WireCode(session->Api->CloseSubmission(
        session->Handle, m_State->Handle, &status), status);
    if (code == BML_OK) {
        m_State->Handle = nullptr;
        m_State.reset();
        return Result<CloseState>::Success(CloseState::Closed, Detail::ReadStatus(status));
    }
    if (code == BML_ERROR_BUSY)
        return Result<CloseState>::Success(CloseState::Closing);
    return Result<CloseState>::Failure(code, Detail::ReadStatus(status));
}

template <class First, class... More>
inline Result<Submission> Session::Apply(
    std::string_view name, EditOwnership ownership, First &&first, More &&...more) const {
    return Apply(name, ApplyOptions{ownership}, std::forward<First>(first),
                 std::forward<More>(more)...);
}

template <class First, class... More>
inline Result<Submission> Session::Apply(
    std::string_view name, ApplyOptions options, First &&first, More &&...more) const {
    using Target = std::decay_t<First>;
    static_assert((std::is_same_v<Target, Detail::PatchTarget> ||
                   std::is_same_v<Target, Detail::PlanRule>) &&
                  (std::is_same_v<Target, std::decay_t<More>> && ...),
                  "Apply requires On(Graph, Edit) entries or On(Scripts, Edit) entries.");
    if (!m_State || !m_State->Api || !m_State->Handle)
        return Result<Submission>::Failure(BML_ERROR_INVALID_HANDLE);
    if (!BML_BEHAVIOR_HAS_1_1(m_State->Api))
        return Result<Submission>::Failure(BML_ERROR_VERSION_MISMATCH);
    if (name.empty())
        return Result<Submission>::Failure(BML_ERROR_INVALID_PARAMETER);
    if (!options.Enabled && !BML_IFACE_HAS(m_State->Api, BML_BehaviorInterfaceV2, SetSubmissionEnabled))
        return Result<Submission>::Failure(BML_ERROR_VERSION_MISMATCH);
    try {
        std::vector<Target> targets;
        targets.reserve(1 + sizeof...(more));
        targets.push_back(std::forward<First>(first));
        (targets.push_back(std::forward<More>(more)), ...);
        Submission owned;
        owned.m_State = std::make_shared<Submission::State>();
        owned.m_State->Session = m_State;
        BML_BehaviorSubmissionSpec spec{};
        spec.StructSize = sizeof(spec);
        spec.Name = Detail::Text(name);
        spec.Ownership = static_cast<std::uint32_t>(options.Ownership);
        spec.Reserved = options.Enabled ? 0 : BML_BEHAVIOR_SUBMIT_DISABLED;
        auto status = Detail::EmptyStatus();
        const auto submit = [&](auto &symbols) {
            owned.m_State->Remember(symbols);
            const int code = Detail::WireCode(m_State->Api->SubmitEdit(
                m_State->Handle, &spec, &owned.m_State->Handle, &status), status);
            if (code != BML_OK || !owned)
                return Result<Submission>::Failure(
                    code == BML_OK ? BML_ERROR_MALFORMED_MESSAGE : code,
                    Detail::ReadStatus(status));
            return Result<Submission>::Success(std::move(owned), Detail::ReadStatus(status));
        };
        return Detail::WithSubmissionDefinition(m_State, targets, 1, true, spec, submit);
    } catch (const std::bad_alloc &) {
        return Result<Submission>::Failure(BML_ERROR_OUT_OF_MEMORY);
    } catch (...) {
        return Result<Submission>::Failure(BML_ERROR_FAIL);
    }
}

} // namespace BML::Behavior

#endif // BML_BEHAVIOR_DETAIL_INLINE_HPP
