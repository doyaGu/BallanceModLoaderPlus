#include "Behavior/Runtime.h"

#include "Behavior/Engine/Graph.h"
#include "Behavior/Engine/Message.h"
#include "Behavior/Engine/Pout.h"
#include "Behavior/Engine/Scope.h"
#include "Engine/Text.h"

#include <algorithm>
#include <sstream>

namespace BML::Behavior::Internal {
namespace {

Status Failure(Error error, std::string message, CKERROR ckError = CK_OK,
                       int behaviorResult = CKBR_OK,
                       Phase phase = Phase::None,
                       CKGUID prototype = CKGUID()) {
    Status status{error, ckError, behaviorResult, std::move(message)};
    status.Details.Stage = phase;
    status.Details.Prototype = prototype;
    return status;
}

Status SlotFailure(Error error, std::string message,
                           const Slot &selector, CKGUID actualType = CKGUID(),
                           CKERROR ckError = CK_OK) {
    Status status = Failure(error, std::move(message), ckError, CKBR_OK,
                                    Phase::ParameterBinding);
    status.Details.Selector = selector;
    status.Details.ActualType = actualType;
    return status;
}

Status Annotate(Status status, Phase phase,
                        CKGUID prototype, const Slot *selector = nullptr) {
    if (!status) {
        status.Details.Stage = phase;
        status.Details.Prototype = prototype;
        if (selector)
            status.Details.Selector = *selector;
    }
    return status;
}

std::string SafeName(CKObject *object) {
    if (!object || !object->GetName())
        return "<unnamed>";
    std::string storage;
    const std::string_view decoded = CKText::Utf8Text(object->GetName(), storage);
    return decoded.empty() ? std::string("<unnamed>") : std::string(decoded);
}

bool IsExecutionError(int result) {
    return result == CKBR_ATTACHFAILED || result == CKBR_DETACHFAILED ||
           result == CKBR_LOCKED || result == CKBR_INFINITELOOP ||
           result >= CKBR_GENERICERROR;
}

bool HasContinuation(int result) {
    return (result & CKBR_ACTIVATENEXTFRAME) != 0;
}

Status ExecutionFailure(const ExecutionFault &fault,
                        CKGUID prototype = CKGUID()) {
    return Failure(ToError(fault.Code), fault.Message, CK_OK, fault.NativeCode,
                   Phase::Execution, prototype);
}

bool ContainsId(const CK_ID *ids, int count, CK_ID reference) {
    if (!ids || reference == 0)
        return false;
    for (int i = 0; i < count; ++i) {
        if (ids[i] == reference)
            return true;
    }
    return false;
}

Slot LiveSelector(const SlotInfo &slot) {
    if (!slot.Name.empty())
        return Slot::OccurrenceOf(slot.Kind, slot.Name, slot.Occurrence,
                                  slot.Type);
    if (slot.Kind == SlotKind::Target)
        return Slot::Only(slot.Kind, slot.Type);
    return Slot::At(slot.Kind, slot.Index, slot.Type);
}

std::string GuidText(CKGUID guid) {
    std::ostringstream stream;
    stream << std::hex << "0x" << guid.d1 << ":0x" << guid.d2;
    return stream.str();
}

class FlagScope final {
public:
    explicit FlagScope(bool &flag) : m_Flag(flag) { m_Flag = true; }
    ~FlagScope() { m_Flag = false; }

private:
    bool &m_Flag;
};

} // namespace

class Runtime::NativeAdapter final : public ExecutionAdapter {
public:
    NativeAdapter(Runtime &runtime, std::uint64_t instanceId,
                  const CKBehaviorContext *frame)
        : m_Runtime(runtime), m_InstanceId(instanceId), m_Frame(frame) {}

    bool Resolve(const ExecutionInput &input, ResolvedInput &resolved,
                 ExecutionFault &fault) override {
        Record *record = m_Runtime.FindRecord(m_InstanceId);
        CKBehavior *behavior = record ? m_Runtime.ResolveBehavior(*record) : nullptr;
        if (!record || !behavior) {
            fault = {ExecutionError::InvalidState, CKBR_BEHAVIORERROR,
                     "Behavior instance has expired."};
            return false;
        }

        if (input.Selector == InputSelector::Index) {
            int index = input.Index;
            if (input.Identity.Id != 0) {
                // A queued input follows the In it resolved to at admission,
                // whether its own Run moved the Layout generation or code
                // outside Execute rearranged the Ins. Only a vanished In
                // stales it.
                index = FindInput(behavior, input.Identity);
                if (index < 0) {
                    fault = {ExecutionError::LayoutStale, CKBR_PARAMETERERROR,
                             "Queued behavior input names an In the live layout no longer has."};
                    return false;
                }
            } else if (input.LayoutGeneration != record->LayoutGeneration) {
                fault = {ExecutionError::LayoutStale, CKBR_PARAMETERERROR,
                         "Queued behavior input belongs to an older live layout."};
                return false;
            }
            if (index < 0 || index >= behavior->GetInputCount()) {
                fault = {ExecutionError::SelectorNotFound, CKBR_PARAMETERERROR,
                         "Behavior input index no longer exists."};
                return false;
            }
            const ObjectStamp io = m_Runtime.CaptureObject(
                behavior->GetInput(index));
            resolved.Index = index;
            resolved.Identity = {static_cast<std::uint32_t>(io.Id),
                                 io.Address};
            return true;
        }

        Slot selector = input.RequireUnique
            ? Slot::Named(SlotKind::Input, input.Name)
            : Slot::OccurrenceOf(SlotKind::Input, input.Name, input.Occurrence);
        SlotInfo slot;
        Status status = m_Runtime.Resolve(behavior, selector, slot);
        if (!status) {
            fault = FromStatus(status);
            return false;
        }
        resolved.Index = slot.NativeIndex;
        return true;
    }

    bool Activate(const ResolvedInput &input, ExecutionFault &fault) override {
        Record *record = m_Runtime.FindRecord(m_InstanceId);
        CKBehavior *behavior = record ? m_Runtime.ResolveBehavior(*record) : nullptr;
        if (!record || !behavior || input.Index < 0 ||
            input.Index >= behavior->GetInputCount()) {
            // Earlier inputs of a queued batch may already be activated; a
            // partially activated OwnerDriven Block must not stay visible to
            // the parent-graph scheduler while the Run fails.
            if (behavior && record && record->GraphResident &&
                record->OwnerDriven)
                behavior->Activate(FALSE, FALSE);
            fault = {ExecutionError::ActivationFailed, CKBR_PARAMETERERROR,
                     "Resolved behavior input is no longer valid."};
            return false;
        }
        behavior->Activate(TRUE, FALSE);
        behavior->ActivateInput(input.Index, TRUE);
        return true;
    }

    NativeExecution Execute() override {
        NativeExecution result;
        Record *record = m_Runtime.FindRecord(m_InstanceId);
        CKBehavior *behavior = record ? m_Runtime.ResolveBehavior(*record) : nullptr;
        if (!record || !behavior) {
            result.Fault = {ExecutionError::InvalidState, CKBR_BEHAVIORERROR,
                            "Behavior instance disappeared before execution."};
            return result;
        }

        // The host sets CKBEHAVIOR_ACTIVE when it schedules a Block: the
        // engine's graph loop does it in CheckIOsActivation and
        // FindNextBehaviorsToExecute, and ExecuteFunction only ever clears
        // the flag, never sets it.  The Run is an OwnerDriven Block's host,
        // so a continuation must set the flag before the native call or the
        // post-Execute state reads as finished.
        const bool hidden = record->GraphResident && record->OwnerDriven;
        if (hidden)
            behavior->Activate(TRUE, FALSE);

        const bool dynamicLayout = IsLayoutDynamic(behavior);
        const std::uint64_t layoutBefore =
            dynamicLayout ? LayoutIdentity(behavior) : 0;
        result.ReturnCode = m_Runtime.ExecuteNative(behavior, m_Frame);
        result.Retry = HasContinuation(result.ReturnCode);
        result.Error = IsExecutionError(result.ReturnCode);
        result.Break = result.ReturnCode == CKBR_BREAK;

        record = m_Runtime.FindRecord(m_InstanceId);
        if (!record) {
            result.Fault = {ExecutionError::NativeFailed, result.ReturnCode,
                            "Behavior Runtime state disappeared during execution."};
            return result;
        }
        if (record->Expired) {
            result.Fault = {
                ExecutionError::Cancelled, result.ReturnCode,
                "Behavior object, owner, or parent graph was deleted during execution."};
            return result;
        }
        if (m_Runtime.ResolveBehavior(*record) != behavior) {
            result.Fault = {ExecutionError::NativeFailed, result.ReturnCode,
                            "Building Block destroyed itself during execution."};
            return result;
        }
        if (dynamicLayout) {
            const std::uint64_t layoutAfter = LayoutIdentity(behavior);
            if (layoutAfter != layoutBefore) {
                ++record->LayoutGeneration;
                record->LayoutFingerprint = layoutAfter;
            }
        }
        // Ballanced's ExecuteFunction clears CKBEHAVIOR_ACTIVE unless the
        // Block asks for the next frame, while CheckBehaviorActivity keeps
        // the parent active from delayed links and active/waiting
        // sub-behaviors.  The post-Execute flag is therefore the native
        // continuation truth for both representations.
        result.Active = behavior->IsActive() != FALSE;
        // And the Run clears it again: Ballanced's CheckIOsActivation also
        // schedules every ACTIVE sub-behavior whether or not a Link reaches
        // it, so an OwnerDriven Block left ACTIVE would be executed by its
        // parent graph as well as by ProcessTasks.  The continuation truth
        // is captured above and the Run keeps the continuation, so the
        // Block stays hidden from the parent graph's scheduler.  The input
        // IOs stay as the Block left them: a waiting Block such as
        // WaitForAll keeps its reached inputs active across frames and
        // clears them itself when it completes.
        if (hidden)
            behavior->Activate(FALSE, FALSE);
        return result;
    }

    bool ReadOutputs(std::vector<ExecutionOutput> &activeOutputs,
                     ExecutionFault &fault) override {
        Record *record = m_Runtime.FindRecord(m_InstanceId);
        CKBehavior *behavior = record ? m_Runtime.ResolveBehavior(*record) : nullptr;
        if (!record || !behavior) {
            fault = {ExecutionError::OutUnavailable, CKBR_BEHAVIORERROR,
                     "Behavior disappeared before its outputs were read."};
            return false;
        }
        if (!ReadOutputLayout(*record, behavior, fault)) {
            // The Run fails here and cannot name the Outs the Block left
            // active. Clear them all: a graph-resident Block's parent would
            // otherwise still fire their Links in CheckIOsActivation.
            for (int index = 0; index < behavior->GetOutputCount(); ++index)
                behavior->ActivateOutput(index, FALSE);
            return false;
        }
        activeOutputs.reserve(activeOutputs.size() + record->Outputs.size());
        for (const OutputLayout &output : record->Outputs) {
            if (!behavior->IsOutputActive(output.Index))
                continue;
            activeOutputs.push_back(
                {output.Index, output.Name, output.Occurrence});
        }
        return true;
    }

    bool ReadPouts(std::vector<Pout> &pouts,
                   ExecutionFault &fault) override {
        Record *record = m_Runtime.FindRecord(m_InstanceId);
        CKBehavior *behavior = record ? m_Runtime.ResolveBehavior(*record) : nullptr;
        if (!record || !behavior) {
            fault = {ExecutionError::PoutReadFailed, CKBR_BEHAVIORERROR,
                     "Behavior disappeared before its Pouts were read."};
            return false;
        }
        if (!ReadPoutLayout(*record, behavior, fault))
            return false;
        pouts.reserve(pouts.size() + record->Pouts.size());
        for (const PoutLayout &port : record->Pouts) {
            CKObject *object = m_Runtime.ResolveObject(port.Object);
            CKParameterOut *parameter = object &&
                CKIsChildClassOf(object, CKCID_PARAMETEROUT)
                ? static_cast<CKParameterOut *>(object) : nullptr;
            if (!parameter || parameter !=
                    behavior->GetOutputParameter(port.Index)) {
                return Fail(
                    ExecutionError::PoutReadFailed, CKBR_PARAMETERERROR,
                    "A Pout disappeared before the Frame was read.",
                    fault);
            }

            Pout value;
            value.Index = port.Index;
            value.Name = port.Name;
            value.Occurrence = port.Occurrence;
            value.TypeGuid1 = static_cast<std::uint32_t>(port.Type.d1);
            value.TypeGuid2 = static_cast<std::uint32_t>(port.Type.d2);
            value.Kind = port.Kind;
            if (!Engine::ReadPout(m_Runtime.m_Context, parameter, port.Size,
                                  m_Runtime.m_IssueObjectRef, value, fault))
                return false;
            pouts.push_back(std::move(value));
        }
        return true;
    }

    bool ClearOutputs(const std::vector<ExecutionOutput> &outputs,
                      ExecutionFault &fault) override {
        Record *record = m_Runtime.FindRecord(m_InstanceId);
        CKBehavior *behavior = record ? m_Runtime.ResolveBehavior(*record) : nullptr;
        if (!record || !behavior) {
            fault = {ExecutionError::OutUnavailable, CKBR_BEHAVIORERROR,
                     "Behavior disappeared before its active outputs were cleared."};
            return false;
        }
        for (const ExecutionOutput &output : outputs) {
            if (output.Index >= 0 && output.Index < behavior->GetOutputCount())
                behavior->ActivateOutput(output.Index, FALSE);
        }
        return true;
    }

private:
    int FindInput(CKBehavior *behavior, const InputIdentity &identity) const {
        CKObject *object = m_Runtime.ResolveObject(
            {static_cast<CK_ID>(identity.Id),
             static_cast<CKObject *>(identity.Address)});
        if (!object)
            return -1;
        for (int index = 0; index < behavior->GetInputCount(); ++index) {
            if (behavior->GetInput(index) == object)
                return index;
        }
        return -1;
    }

    bool ReadOutputLayout(Record &record, CKBehavior *behavior,
                          ExecutionFault &fault) {
        if (record.OutputLayoutGeneration == record.LayoutGeneration) {
            if (behavior->GetOutputCount() !=
                static_cast<int>(record.Outputs.size())) {
                return Fail(
                    ExecutionError::OutUnavailable, CKBR_PARAMETERERROR,
                    "The Behavior Out layout changed without a Layout update.",
                    fault);
            }
            for (const OutputLayout &output : record.Outputs) {
                CKBehaviorIO *current = behavior->GetOutput(output.Index);
                const char *name = current && current->GetName()
                    ? current->GetName() : "";
                if (m_Runtime.ResolveObject(output.Object) != current ||
                    output.Name != name) {
                    return Fail(
                        ExecutionError::OutUnavailable, CKBR_PARAMETERERROR,
                        "A Behavior Out changed without a Layout update.",
                        fault);
                }
            }
            return true;
        }

        std::vector<OutputLayout> outputs;
        outputs.reserve(static_cast<std::size_t>(behavior->GetOutputCount()));
        std::unordered_map<std::string, int> outputOccurrences;

        for (int index = 0; index < behavior->GetOutputCount(); ++index) {
            CKBehaviorIO *output = behavior->GetOutput(index);
            if (!output) {
                return Fail(ExecutionError::OutUnavailable,
                            CKBR_PARAMETERERROR,
                            "A Behavior Out is missing from its live Layout.",
                            fault);
            }
            std::string name = output->GetName() ? output->GetName() : "";
            const int occurrence = outputOccurrences[name]++;
            outputs.push_back({m_Runtime.CaptureObject(output), index,
                               std::move(name), occurrence});
        }

        record.Outputs = std::move(outputs);
        record.OutputLayoutGeneration = record.LayoutGeneration;
        return true;
    }

    bool ReadPoutLayout(Record &record, CKBehavior *behavior,
                        ExecutionFault &fault) {
        if (record.PoutLayoutGeneration == record.LayoutGeneration) {
            if (behavior->GetOutputParameterCount() !=
                static_cast<int>(record.Pouts.size())) {
                return Fail(
                    ExecutionError::PoutReadFailed, CKBR_PARAMETERERROR,
                    "The Behavior Pout layout changed without a Layout update.",
                    fault);
            }
            for (const PoutLayout &port : record.Pouts) {
                CKParameterOut *current =
                    behavior->GetOutputParameter(port.Index);
                const char *name = current && current->GetName()
                    ? current->GetName() : "";
                if (m_Runtime.ResolveObject(port.Object) != current ||
                    !current || current->GetGUID() != port.Type ||
                    port.Name != name) {
                    return Fail(
                        ExecutionError::PoutReadFailed, CKBR_PARAMETERERROR,
                        "A Behavior Pout changed without a Layout update.",
                        fault);
                }
            }
            return true;
        }

        std::vector<PoutLayout> pouts;
        pouts.reserve(static_cast<std::size_t>(
            behavior->GetOutputParameterCount()));
        std::unordered_map<std::string, int> poutOccurrences;

        for (int index = 0; index < behavior->GetOutputParameterCount(); ++index) {
            CKParameterOut *parameter = behavior->GetOutputParameter(index);
            PoutKind kind = PoutKind::Int32;
            std::size_t size = 0;
            if (!parameter ||
                !Engine::PoutForm(m_Runtime.m_Context, parameter, kind, size)) {
                return Fail(
                    ExecutionError::UnsupportedPout, CKBR_PARAMETERERROR,
                    std::string("Pout '") + SafeName(parameter) +
                        "' has no supported Frame representation.",
                    fault);
            }
            std::string name = parameter->GetName()
                ? parameter->GetName() : "";
            const int occurrence = poutOccurrences[name]++;
            pouts.push_back({m_Runtime.CaptureObject(parameter), index,
                             std::move(name), occurrence,
                             parameter->GetGUID(), kind, size});
        }

        record.Pouts = std::move(pouts);
        record.PoutLayoutGeneration = record.LayoutGeneration;
        return true;
    }

    static bool Fail(ExecutionError code, int nativeCode,
                     std::string message, ExecutionFault &fault) {
        fault = {code, nativeCode, std::move(message)};
        return false;
    }

    static ExecutionFault FromStatus(const Status &status) {
        ExecutionError code = ExecutionError::InvalidState;
        switch (status.Code) {
        case Error::SlotNotFound:
            code = ExecutionError::SelectorNotFound;
            break;
        case Error::AmbiguousSlot:
            code = ExecutionError::SelectorAmbiguous;
            break;
        case Error::StaleLayout:
            code = ExecutionError::LayoutStale;
            break;
        default:
            break;
        }
        return {code, status.BehaviorResult, status.Message};
    }

    Runtime &m_Runtime;
    std::uint64_t m_InstanceId;
    const CKBehaviorContext *m_Frame;
};

class Runtime::NativeLifecycleAdapter final : public LifecycleAdapter {
public:
    NativeLifecycleAdapter(Runtime &runtime, Record &record,
                           CKBeObject *owner, CKBehavior *parent,
                           const BlockSpec *spec,
                           const CKBehaviorContext *frame)
        : m_Runtime(runtime), m_Record(record),
          m_Owner(runtime.CaptureObject(owner)),
          m_Parent(runtime.CaptureObject(parent)),
          m_Spec(spec), m_Frame(frame) {}

    bool InitializeAndReflect(LifecycleLayout &layout,
                              LifecycleFault &fault) override {
        CKBehavior *behavior = Behavior(fault);
        if (!behavior)
            return false;
        CKBehaviorPrototype *prototype = m_Record.Prototype;
        if (!prototype) {
            return Fail(Failure(Error::PrototypeNotFound,
                                "Building Block Prototype is unavailable.",
                                CK_OK, CKBR_OK, Phase::Initialization,
                                m_Record.PrototypeGuid),
                        LifecycleError::InitializationFailed, fault);
        }
        Status status = m_Runtime.EnsurePrototypeLayout(behavior, prototype, false);
        if (!status)
            return Fail(std::move(status), LifecycleError::LayoutFailed, fault);
        layout.Generation = m_Record.LayoutGeneration;
        return true;
    }

    bool WriteSettingStage(std::size_t stage,
                           const LifecycleLayout &,
                           LifecycleFault &fault) override {
        CKBehavior *behavior = Behavior(fault);
        if (!behavior)
            return false;
        if (!m_Spec || stage >= m_Spec->m_SettingStages.size()) {
            return Fail(Failure(Error::InvalidState,
                                "Behavior Setting stage does not exist."),
                        LifecycleError::SettingFailed, fault);
        }
        for (const BlockSpec::Binding &binding : m_Spec->m_SettingStages[stage]) {
            SlotInfo slot;
            Status status = m_Runtime.Resolve(behavior, binding.Target, slot);
            if (!status) {
                return Fail(Annotate(std::move(status), Phase::Settings,
                                     m_Record.PrototypeGuid,
                                     &binding.Target),
                            LifecycleError::SettingFailed, fault);
            }
            status = Parameter::Write(
                m_Runtime.m_Context,
                m_Runtime.ResolveParameter(behavior, slot), binding.Source);
            if (!status) {
                return Fail(Annotate(std::move(status), Phase::Settings,
                                     m_Record.PrototypeGuid,
                                     &binding.Target),
                            LifecycleError::SettingFailed, fault);
            }
        }
        return true;
    }

    bool AlignRelationsAndPlace(LifecycleFault &fault) override {
        CKBehavior *behavior = Behavior(fault);
        if (!behavior || !m_Spec)
            return false;
        CKBeObject *owner = Owner(fault);
        if (m_Owner.Id != 0 && !owner)
            return false;

        if (owner) {
            CKERROR ownerError = behavior->SetOwner(owner, FALSE);
            if (ownerError == CK_OK)
                ownerError = behavior->SetSubBehaviorOwner(owner, FALSE);
            if (ownerError != CK_OK) {
                return Fail(Failure(Error::OwnerInvalid,
                                    "Failed to align Building Block owner tree.",
                                    ownerError, CKBR_OK, Phase::OwnerBinding,
                                    m_Record.PrototypeGuid),
                            LifecycleError::RelationFailed, fault);
            }
        }

        Status status = m_Runtime.BindTarget(behavior, owner, *m_Spec, m_Record);
        if (!status)
            return Fail(std::move(status), LifecycleError::RelationFailed, fault);
        status = m_Runtime.EnsurePrototypeDefaults(
            behavior, m_Record.Prototype, m_Record);
        if (!status)
            return Fail(std::move(status), LifecycleError::RelationFailed, fault);

        CKBehavior *parent = Parent(fault);
        if (m_Parent.Id != 0 && !parent)
            return false;
        if (parent) {
            const CKERROR addError = Engine::AddChild(parent, behavior);
            if (addError != CK_OK) {
                return Fail(Failure(Error::OwnerInvalid,
                                    "Failed to add Building Block to parent graph.",
                                    addError, CKBR_OK, Phase::OwnerBinding,
                                    m_Record.PrototypeGuid),
                            LifecycleError::RelationFailed, fault);
            }
        }
        return true;
    }

    bool CaptureIdentity(LifecycleIdentity &identity,
                         LifecycleFault &fault) override {
        CKBehavior *behavior = Behavior(fault);
        if (!behavior)
            return false;

        identity = {};
        identity.Behavior = Convert(m_Runtime.CaptureObject(behavior));
        const CKGUID guid = m_Record.PrototypeGuid;
        // CKBehavior::GetPrototype also resolves the current registration,
        // but graph-backed instances no longer expose their original block
        // data. Resolve by the recorded GUID for both representations so a
        // provider removed by the preceding callback becomes identity drift;
        // never carry its freed CKBehaviorPrototype pointer into reflection.
        CKBehaviorPrototype *prototype = CKGetPrototypeFromGuid(guid);
        identity.Prototype = {
            (static_cast<std::uint64_t>(guid.d1) << 32u) ^
                static_cast<std::uint32_t>(guid.d2),
            reinterpret_cast<std::uintptr_t>(prototype)};
        identity.Owner = Convert(m_Runtime.CaptureObject(behavior->GetOwner()));
        CKBehavior *parent = behavior->GetParent();
        identity.Parent = Convert(m_Runtime.CaptureObject(parent));
        identity.ParentContainsBehavior = Engine::Contains(parent, behavior);
        return true;
    }

    bool Invoke(LifecycleCallback callback, LifecycleFault &fault) override {
        CKBehavior *behavior = Behavior(fault);
        if (!behavior)
            return false;
        Status status = m_Runtime.CallCallback(
            m_Record, Message(callback), m_Frame);
        if (!status)
            return Fail(std::move(status), LifecycleError::CallbackFailed, fault);
        return true;
    }

    bool Revalidate(const LifecycleIdentity &identity,
                    LifecycleFault &fault) override {
        LifecycleIdentity current;
        if (!CaptureIdentity(current, fault))
            return false;
        if (current == identity)
            return true;
        std::string changed;
        const auto recordChange = [&](const char *name, bool differs) {
            if (!differs)
                return;
            if (!changed.empty())
                changed += ", ";
            changed += name;
        };
        recordChange("Behavior", !(current.Behavior == identity.Behavior));
        recordChange("Prototype", !(current.Prototype == identity.Prototype));
        recordChange("owner", !(current.Owner == identity.Owner));
        recordChange("parent", !(current.Parent == identity.Parent));
        recordChange("parent graph membership",
                     current.ParentContainsBehavior !=
                         identity.ParentContainsBehavior);
        CKBehavior *behavior = m_Runtime.ResolveBehavior(m_Record);
        return Fail(Failure(
                        Error::InvalidState,
                        "A native callback changed protected lifecycle identity: " +
                            changed + ".",
                        CK_OK, CKBR_OK, Phase::LifecycleCallback,
                        behavior ? m_Record.PrototypeGuid : CKGUID()),
                    LifecycleError::IdentityChanged, fault);
    }

    bool Reflect(LifecycleLayout &layout, LifecycleFault &fault) override {
        CKBehavior *behavior = Behavior(fault);
        if (!behavior)
            return false;
        CKBehaviorPrototype *prototype = m_Record.Prototype;
        if (!prototype) {
            return Fail(Failure(Error::PrototypeNotFound,
                                "Building Block Prototype disappeared after callback."),
                        LifecycleError::LayoutFailed, fault);
        }
        Status status = m_Runtime.EnsurePrototypeLayout(behavior, prototype, true);
        if (!status)
            return Fail(std::move(status), LifecycleError::LayoutFailed, fault);
        m_Runtime.m_SharedBindings->Sources.Update(behavior);
        layout.Generation = ++m_Record.LayoutGeneration;
        m_Record.LayoutFingerprint = LayoutIdentity(behavior);
        return true;
    }

    bool ApplyBindings(LifecycleFault &fault) override {
        CKBehavior *behavior = Behavior(fault);
        if (!behavior || !m_Spec)
            return false;
        CKBeObject *owner = Owner(fault);
        if (m_Owner.Id != 0 && !owner)
            return false;
        Status status = m_Runtime.BindTarget(
            behavior, owner, *m_Spec, m_Record);
        if (status)
            status = m_Runtime.ApplyBindings(behavior, *m_Spec, m_Record);
        if (!status)
            return Fail(std::move(status), LifecycleError::BindingFailed, fault);
        return true;
    }

    bool ApplyInterface(LifecycleFault &fault) override {
        CKBehavior *behavior = Behavior(fault);
        if (!behavior || !m_Spec)
            return false;
        // CKBehavior::CreateInput and CreateOutput never consult the
        // variable-interface flags, so neither does this. A block whose code
        // ignores the appended port is the author's problem, not an error the
        // Runtime can detect.
        for (const std::string &name : m_Spec->m_AddedInputs) {
            if (!behavior->CreateInput(const_cast<CKSTRING>(name.c_str()))) {
                return Fail(Failure(Error::CreateFailed,
                                    "Failed to add a Building Block input."),
                            LifecycleError::BindingFailed, fault);
            }
        }
        for (const std::string &name : m_Spec->m_AddedOutputs) {
            if (!behavior->CreateOutput(const_cast<CKSTRING>(name.c_str()))) {
                return Fail(Failure(Error::CreateFailed,
                                    "Failed to add a Building Block output."),
                LifecycleError::BindingFailed, fault);
            }
        }
        return true;
    }

    bool ApplyParameterTypes(LifecycleFault &fault) override {
        CKBehavior *behavior = Behavior(fault);
        if (!behavior || !m_Spec)
            return false;
        Status status = m_Runtime.ApplyParameterTypes(
            behavior, *m_Spec, m_Record);
        if (!status)
            return Fail(std::move(status), LifecycleError::BindingFailed,
                        fault);
        return true;
    }

    bool ReconcileBindings(const LifecycleLayout &,
                           LifecycleFault &fault) override {
        CKBehavior *behavior = Behavior(fault);
        if (!behavior || !m_Spec)
            return false;
        auto validate = [&](const Slot &selector) {
            SlotInfo slot;
            Status status = m_Runtime.Resolve(behavior, selector, slot);
            if (!status) {
                Fail(Annotate(std::move(status), Phase::ParameterBinding,
                              m_Record.PrototypeGuid, &selector),
                     LifecycleError::BindingFailed, fault);
                return false;
            }
            return true;
        };
        for (const BlockSpec::Binding &binding : m_Spec->m_Inputs) {
            if (!validate(binding.Target))
                return false;
        }
        for (const BlockSpec::Binding &binding : m_Spec->m_Locals) {
            if (!validate(binding.Target))
                return false;
        }
        Status types = m_Runtime.ValidateParameterTypes(
            behavior, *m_Spec, m_Record);
        if (!types) {
            Fail(std::move(types), LifecycleError::BindingFailed, fault);
            return false;
        }
        if (m_Spec->m_TargetMode != TargetMode::Owner &&
            !validate(Slot::At(SlotKind::Target, 0, m_Spec->m_TargetType)))
            return false;
        m_Runtime.m_SharedBindings->Sources.Update(behavior);
        m_Runtime.PruneOwnedSources(m_Record);
        return true;
    }

    bool Deactivate(LifecycleFault &) override {
        if (CKBehavior *behavior = m_Runtime.ResolveBehavior(m_Record))
            behavior->Activate(FALSE, FALSE);
        return true;
    }

    bool DisconnectAndDestroy(LifecycleFault &) override {
        Runtime::CloseCallbacks(m_Record);
        m_Runtime.QueueDestroy(m_Record);
        return true;
    }

    [[nodiscard]] const Status &LastStatus() const noexcept {
        return m_LastStatus;
    }

private:
    static LifecycleObject Convert(ObjectStamp stamp) {
        return {static_cast<std::uint64_t>(stamp.Id),
                reinterpret_cast<std::uintptr_t>(stamp.Address)};
    }

    static CKDWORD Message(LifecycleCallback callback) {
        switch (callback) {
        case LifecycleCallback::Create: return CKM_BEHAVIORCREATE;
        case LifecycleCallback::Attach: return CKM_BEHAVIORATTACH;
        case LifecycleCallback::SettingsEdited: return CKM_BEHAVIORSETTINGSEDITED;
        case LifecycleCallback::Edited: return CKM_BEHAVIOREDITED;
        case LifecycleCallback::Reset: return CKM_BEHAVIORRESET;
        case LifecycleCallback::Detach: return CKM_BEHAVIORDETACH;
        case LifecycleCallback::Delete: return CKM_BEHAVIORDELETE;
        }
        return 0;
    }

    bool Fail(Status status, LifecycleError code,
              LifecycleFault &fault) {
        if (m_LastStatus)
            m_LastStatus = status;
        fault = {code,
                 status.CkError != CK_OK
                     ? static_cast<int>(status.CkError)
                     : status.BehaviorResult,
                 status.Message};
        return false;
    }

    CKBehavior *Behavior(LifecycleFault &fault) {
        CKBehavior *behavior = m_Runtime.ResolveBehavior(m_Record);
        if (behavior)
            return behavior;
        Fail(Failure(Error::InvalidState,
                     "Building Block disappeared during native lifecycle processing.",
                     CK_OK, CKBR_BEHAVIORERROR, Phase::LifecycleCallback),
             LifecycleError::IdentityChanged, fault);
        return nullptr;
    }

    CKBeObject *Owner(LifecycleFault &fault) {
        if (m_Owner.Id == 0)
            return nullptr;
        CKObject *object = m_Runtime.ResolveObject(m_Owner);
        if (object && CKIsChildClassOf(object, CKCID_BEOBJECT))
            return static_cast<CKBeObject *>(object);
        Fail(Failure(Error::OwnerInvalid,
                     "Building Block owner disappeared before configuration."),
             LifecycleError::IdentityChanged, fault);
        return nullptr;
    }

    CKBehavior *Parent(LifecycleFault &fault) {
        if (m_Parent.Id == 0)
            return nullptr;
        CKObject *object = m_Runtime.ResolveObject(m_Parent);
        if (object && CKIsChildClassOf(object, CKCID_BEHAVIOR))
            return static_cast<CKBehavior *>(object);
        Fail(Failure(Error::OwnerInvalid,
                     "Parent graph disappeared before configuration."),
             LifecycleError::IdentityChanged, fault);
        return nullptr;
    }

    Runtime &m_Runtime;
    Record &m_Record;
    ObjectStamp m_Owner;
    ObjectStamp m_Parent;
    const BlockSpec *m_Spec;
    const CKBehaviorContext *m_Frame;
    Status m_LastStatus;
};

Instance::~Instance() {
    Reset();
}

Instance::Instance(Instance &&other) noexcept
    : m_Access(std::move(other.m_Access)),
      m_Id(std::exchange(other.m_Id, 0)) {}

Instance &Instance::operator=(Instance &&other) noexcept {
    if (this == &other)
        return *this;
    Reset();
    m_Access = std::move(other.m_Access);
    m_Id = std::exchange(other.m_Id, 0);
    return *this;
}

Instance::operator bool() const noexcept {
    std::shared_ptr<Access> access = m_Access.lock();
    return access && m_Id != 0 && access->Owner != nullptr;
}

CKBehavior *Instance::Get() const {
    std::shared_ptr<Access> access = m_Access.lock();
    if (!access)
        return nullptr;
    Runtime *runtime = access->Owner;
    if (!runtime || !runtime->ReadyStatus())
        return nullptr;
    const Runtime::Record *record = runtime->FindRecord(*this);
    return record ? runtime->ResolveBehavior(*record) : nullptr;
}

std::uint64_t Instance::LayoutGeneration() const {
    std::shared_ptr<Access> access = m_Access.lock();
    if (!access)
        return 0;
    Runtime *runtime = access->Owner;
    if (!runtime || !runtime->ReadyStatus())
        return 0;
    const Runtime::Record *record = runtime->FindRecord(*this);
    return record ? record->LayoutGeneration : 0;
}

void Instance::Reset() {
    std::shared_ptr<Access> access = m_Access.lock();
    const std::uint64_t id = std::exchange(m_Id, 0);
    m_Access.reset();
    if (access && id && access->Owner)
        access->Owner->RequestRelease(id);
}

Runtime::Runtime(CKContext *context,
                 std::function<ObjectRef(const void *)> issueObjectRef,
                 PrototypeCatalog *catalog,
                 Runtime *sourceRuntime)
    : m_Context(context), m_IssueObjectRef(std::move(issueObjectRef)),
      m_Catalog(catalog),
      m_Thread(std::this_thread::get_id()),
      m_Access(std::make_shared<Instance::Access>()),
      m_SharedBindings(sourceRuntime && sourceRuntime->m_Context == context
            ? sourceRuntime->m_SharedBindings
            : std::make_shared<SharedBindings>(context)) {
    m_Access->Owner = this;
}

Runtime::~Runtime() {
    m_Access->Owner = nullptr;
    Close();
}

Status Runtime::ReadyStatus() const {
    if (!m_Context)
        return Failure(Error::ContextExpired, "Virtools context is no longer available.");
    if (m_Thread != std::this_thread::get_id())
        return Failure(Error::WrongThread, "Runtime may only be used on the game thread.");
    return {};
}

Status Runtime::Admit(const Instance &instance, Record *&record,
                      CKBehavior **behavior, const char *idle) {
    record = nullptr;
    Status ready = ReadyStatus();
    if (!ready)
        return ready;
    Record *found = FindRecord(instance);
    CKBehavior *block = found && behavior ? ResolveBehavior(*found) : nullptr;
    if (!found || (behavior && !block))
        return Failure(Error::InvalidState, "Behavior instance has expired.");
    if (found->Failure.Code != Error::None)
        return found->Failure;
    // A lifecycle callback may reach its own Instance while CK2 is still
    // configuring or closing the Block. Refuse the call without recording
    // a failure, so the Instance stays usable once the callback returns.
    if (found->NativeLifecycle.State() != LifecycleState::Ready)
        return Failure(Error::InvalidState,
                       "Behavior instance is being configured or closed.");
    if (idle && found->Protocol.State() != ExecutionState::Idle)
        return Failure(Error::InvalidState, idle);
    record = found;
    if (behavior)
        *behavior = block;
    return {};
}

Status Runtime::ResolvePrototype(PrototypeRef requested,
                                 PrototypeRef &selected) const {
    selected = {};
    const CKGUID guid = requested.Guid;
    if (m_Catalog && m_Catalog->TracksRetirement()) {
        Layout layout;
        Status status = m_Catalog->DeclaredLayout(requested, layout);
        if (!status)
            return status;
        for (const ManagerRequirement &manager : layout.Managers) {
            if (!manager.Available) {
                std::ostringstream message;
                message << "Required manager " << GuidText(manager.Guid)
                        << " is missing for Building Block '"
                        << layout.PrototypeName << "'.";
                Status missing = Failure(
                    Error::RequiredManagerMissing, message.str(), CK_OK,
                    CKBR_OK, Phase::ManagerValidation, guid);
                missing.Details.RequiredManager = manager.Guid;
                return missing;
            }
        }
        selected = {guid, layout.ProviderGeneration};
        return {};
    }
    if (requested.Generation) {
        return Failure(
            Error::Unavailable,
            "The requested Building Block provider generation cannot be verified because provider retirement is not observable.",
            CK_OK, CKBR_OK, Phase::PrototypeResolution, guid);
    }
    if (!CKGetPrototypeFromGuid(guid)) {
        return Failure(Error::PrototypeNotFound,
                       "Building Block Prototype GUID " + GuidText(guid) +
                           " is not registered.",
                       CK_OK, CKBR_OK, Phase::PrototypeResolution, guid);
    }
    if (CKObjectDeclaration *declaration = CKGetObjectDeclarationFromGuid(guid)) {
        for (int i = 0; i < declaration->GetManagerNeededCount(); ++i) {
            const CKGUID managerGuid = declaration->GetManagerNeeded(i);
            if (!m_Context->GetManagerByGuid(managerGuid)) {
                std::ostringstream message;
                message << "Required manager " << GuidText(managerGuid)
                        << " is missing for Building Block '"
                        << (declaration->GetName() ? declaration->GetName() : "<unnamed>")
                        << "'.";
                Status status = Failure(
                    Error::RequiredManagerMissing, message.str(), CK_OK, CKBR_OK,
                    Phase::ManagerValidation, guid);
                status.Details.RequiredManager = managerGuid;
                return status;
            }
        }
    }
    selected = {guid, 0};
    return {};
}

Status Runtime::ValidateProvider(const Record &record) const {
    CKBehaviorPrototype *current = CKGetPrototypeFromGuid(record.PrototypeGuid);
    if (!current) {
        return Failure(Error::PrototypeNotFound,
                       "The Building Block provider was unloaded.",
                       CKERR_INVALIDOBJECT, CKBR_BEHAVIORERROR,
                       Phase::PrototypeResolution, record.PrototypeGuid);
    }
    if (current != record.Prototype) {
        return Failure(Error::PrototypeChanged,
                       "The Building Block provider changed while its instance was alive.",
                       CKERR_INVALIDOBJECT, CKBR_BEHAVIORERROR,
                       Phase::PrototypeResolution, record.PrototypeGuid);
    }
    if (m_Catalog && m_Catalog->TracksRetirement() &&
        record.ProviderGeneration) {
        return m_Catalog->Current(
            {record.PrototypeGuid, record.ProviderGeneration});
    }
    return {};
}

Status Runtime::ValidateTarget(CKBeObject *owner, const BlockSpec &spec) const {
    if (!m_Catalog || !m_Catalog->TracksRetirement())
        return {};
    Layout declared;
    Status status = m_Catalog->DeclaredLayout(
        {spec.Prototype(), spec.PrototypeGeneration()}, declared);
    if (!status)
        return status;

    if (spec.m_TargetMode == TargetMode::Owner && owner &&
        !CKIsChildClassOf(owner, declared.CompatibleClass)) {
        return Failure(Error::OwnerInvalid,
                       "Behavior owner is incompatible with the Prototype.",
                       CKERR_INVALIDOBJECT, CKBR_OWNERERROR,
                       Phase::OwnerBinding, spec.Prototype());
    }
    if (spec.m_TargetMode == TargetMode::Owner)
        return {};
    if (!(declared.BehaviorFlags & CKBEHAVIOR_TARGETABLE)) {
        return Failure(Error::TargetInvalid,
                       "The Prototype does not accept an explicit Target.",
                       CKERR_INVALIDPARAMETER, CKBR_PARAMETERERROR,
                       Phase::TargetBinding, spec.Prototype());
    }

    CKParameterManager *parameters = m_Context
        ? m_Context->GetParameterManager() : nullptr;
    const Parameter::Type targetType =
        Parameter::Describe(parameters, spec.m_TargetType);
    if (!targetType.Valid)
        return Failure(Error::ParameterTypeUnavailable,
                       "The Behavior Target parameter type is unavailable.",
                       CKERR_INVALIDPARAMETERTYPE, CKBR_PARAMETERERROR,
                       Phase::TargetBinding, spec.Prototype());
    if (!targetType.ObjectDerived())
        return Failure(Error::TypeMismatch,
                       "The Behavior Target type is not object-derived.",
                       CKERR_INVALIDPARAMETERTYPE, CKBR_PARAMETERERROR,
                       Phase::TargetBinding, spec.Prototype());
    if (targetType.ClassId &&
        !CKIsChildClassOf(targetType.ClassId, declared.CompatibleClass)) {
        return Failure(Error::TargetInvalid,
                       "The typed Target cannot satisfy the Prototype compatible class.",
                       CKERR_INVALIDPARAMETERTYPE, CKBR_PARAMETERERROR,
                       Phase::TargetBinding, spec.Prototype());
    }
    if (spec.m_TargetMode == TargetMode::Explicit) {
        if (spec.m_TargetValue.Kind() == Parameter::BindingKind::Object) {
            CKObject *object = spec.m_TargetValue.ObjectValue();
            CKObject *live = object && m_Context
                ? m_Context->GetObject(spec.m_TargetValue.ObjectId()) : nullptr;
            if (live != object || !live || live->IsToBeDeleted())
                return Failure(Error::TargetInvalid,
                               "The explicit Behavior Target has expired.",
                               CKERR_INVALIDOBJECT, CKBR_PARAMETERERROR,
                               Phase::TargetBinding, spec.Prototype());
            if ((targetType.ClassId &&
                 !CKIsChildClassOf(live, targetType.ClassId)) ||
                !CKIsChildClassOf(live, declared.CompatibleClass)) {
                return Failure(Error::TargetInvalid,
                               "The explicit Behavior Target has an incompatible class.",
                               CKERR_INVALIDOBJECT, CKBR_PARAMETERERROR,
                               Phase::TargetBinding, spec.Prototype());
            }
        } else if (spec.m_TargetValue.Kind() ==
                   Parameter::BindingKind::Direct) {
            CKParameter *source = spec.m_TargetValue.Source();
            CKObject *live = source && m_Context
                ? m_Context->GetObject(spec.m_TargetValue.SourceId()) : nullptr;
            if (live != source || !live || live->IsToBeDeleted() ||
                !CKIsChildClassOf(live, CKCID_PARAMETER)) {
                return Failure(Error::TargetInvalid,
                               "The direct Target source has expired.",
                               CKERR_INVALIDOBJECT, CKBR_PARAMETERERROR,
                               Phase::TargetBinding, spec.Prototype());
            }
        } else if (spec.m_TargetValue.Kind() ==
                   Parameter::BindingKind::Shared) {
            CKParameterIn *source = spec.m_TargetValue.SharedSource();
            CKObject *live = source && m_Context
                ? m_Context->GetObject(spec.m_TargetValue.SharedSourceId())
                : nullptr;
            if (live != source || !live || live->IsToBeDeleted() ||
                !CKIsChildClassOf(live, CKCID_PARAMETERIN)) {
                return Failure(Error::TargetInvalid,
                               "The shared Target source has expired.",
                               CKERR_INVALIDOBJECT, CKBR_PARAMETERERROR,
                               Phase::TargetBinding, spec.Prototype());
            }
        } else {
            return Failure(Error::TargetInvalid,
                           "An explicit Behavior Target requires an object or parameter source.",
                           CKERR_INVALIDPARAMETER, CKBR_PARAMETERERROR,
                           Phase::TargetBinding, spec.Prototype());
        }
    }
    return {};
}

Status Runtime::CreateBehavior(const BlockSpec &spec, CKBehavior *&behavior,
                               Record &record) const {
    behavior = nullptr;
    PrototypeRef selected;
    Status status = ResolvePrototype(
        {spec.Prototype(), spec.PrototypeGeneration()}, selected);
    if (!status)
        return status;

    CKBehaviorPrototype *prototype = CKGetPrototypeFromGuid(spec.Prototype());
    if (!prototype) {
        return Failure(Error::PrototypeNotFound,
                       "Building Block Prototype disappeared before creation.",
                       CKERR_INVALIDOBJECT, CKBR_OK,
                       Phase::PrototypeResolution, spec.Prototype());
    }

    // CK dynamic flags control dependency filtering, not Runtime ownership.
    // Dynamic IOs leave retail CK2's dependency stack unbalanced and can
    // exclude unrelated static objects from the same copy or deletion batch.
    // Sessions and graph journals already own our objects' lifetimes.
    behavior = static_cast<CKBehavior *>(m_Context->CreateObject(CKCID_BEHAVIOR));
    if (!behavior) {
        return Failure(Error::CreateFailed, "Failed to create CKBehavior.",
                       CK_OK, CKBR_OK, Phase::Creation, spec.Prototype());
    }
    const CKERROR initError = behavior->InitFromGuid(spec.Prototype());
    if (initError != CK_OK) {
        m_Context->DestroyObject(behavior);
        behavior = nullptr;
        return Failure(Error::InitFailed,
                       "Failed to initialize Building Block from Prototype.",
                       initError, CKBR_OK, Phase::Initialization,
                       spec.Prototype());
    }
    record.PrototypeGuid = spec.Prototype();
    record.Prototype = prototype;
    record.ProviderGeneration = selected.Generation;
    return {};
}

Status Runtime::CheckDetached(
    const BlockSpec &spec, DetachedCompatibility &compatibility,
    bool graphResident) const {
    compatibility = DetachedCompatibility::Unverified;
    if (!m_Catalog || !m_Catalog->TracksRetirement())
        return {};

    Status status = m_Catalog->Detached(
        {spec.Prototype(), spec.PrototypeGeneration()}, compatibility);
    if (!status)
        return status;
    if (!graphResident &&
        compatibility == DetachedCompatibility::GraphOnly) {
        return Failure(
            Error::DetachedUnsupported,
            "This Building Block requires a parent graph and cannot be run detached.",
            CKERR_INVALIDPARAMETER, CKBR_PARAMETERERROR,
            Phase::PrototypeResolution, spec.Prototype());
    }
    return {};
}

Runtime::Opened Runtime::Open(const BlockSpec &spec,
                              const Placement &placement,
                              const CKBehaviorContext *frame) {
    Opened result;
    result.Detail = ReadyStatus();
    if (!result.Detail)
        return result;
    CKBehavior *const parent = placement.Graph ? placement.Parent : nullptr;
    CKBeObject *owner = placement.Owner;
    DetachedCompatibility compatibility = DetachedCompatibility::Unverified;
    if (!placement.Graph) {
        result.Detail = CheckDetached(spec, result.Detached);
        if (!result.Detail)
            return result;
        if (owner && owner->GetCKContext() != m_Context) {
            result.Detail = Failure(Error::OwnerInvalid, "Behavior owner belongs to another CKContext.");
            return result;
        }
        // CaptureObject drops a to-be-deleted object silently. An owner in that
        // state must fail admission instead of degrading into an ownerless ATTACH.
        if (owner && (owner->IsToBeDeleted() ||
                      CKGetObject(m_Context, owner->GetID()) != owner)) {
            result.Detail = Failure(Error::OwnerInvalid,
                                    "Behavior owner is being deleted.");
            return result;
        }
    } else {
        if (!parent || parent->GetCKContext() != m_Context ||
            parent->IsToBeDeleted() || parent->IsUsingFunction()) {
            result.Detail = Failure(
                Error::OwnerInvalid,
                "Parent graph is invalid, retiring, or belongs to another CKContext.");
            return result;
        }
        owner = parent->GetOwner();
        // A Prototype the catalog never heard of still parks fine; it just
        // reports Unverified.
        if (placement.Managed && !CheckDetached(spec, compatibility, true))
            compatibility = DetachedCompatibility::Unverified;
    }
    result.Detail = ValidateTarget(owner, spec);
    if (!result.Detail)
        return result;

    Record record;
    record.Id = m_NextInstanceId++;
    record.Parent = CaptureObject(parent);
    record.GraphResident = placement.Graph;
    record.OwnerDriven = placement.Graph && placement.Managed;
    record.KeepAlive = spec.m_KeepAlive;
    record.Protocol = Execution(placement.Managed ? placement.Retention
                                                  : FrameRetention::Ignore());
    CKBehavior *behavior = nullptr;
    result.Detail = CreateBehavior(spec, behavior, record);
    if (!result.Detail)
        return result;
    for (const std::shared_ptr<CallbackResource> &resource : record.KeepAlive) {
        if (void *data = resource ? resource->Place(behavior) : nullptr)
            behavior->SetAppData(data);
    }

    record.Behavior = CaptureObject(behavior);
    result.Detail = placement.Staged
        ? CreateBlock(behavior, owner, parent, spec, frame, record)
        : Configure(behavior, owner, parent, spec, frame, record);
    if (!result.Detail) {
        // Lifecycle has already balanced every callback it admitted and
        // queued this unowned Block for destruction. Creation runs at a safe
        // point, so leave no transient child in the graph.
        DestroyReady(DestroyMode::Ready);
        return result;
    }
    // A staged Block keeps its whole spec until EditInGraph applies it.
    record.Desired = spec;
    if (!placement.Staged)
        StripDesired(record.Desired);

    result.Block = behavior;
    result.Id = record.Id;
    if (placement.Graph)
        result.Detached = compatibility;
    m_Records.emplace(result.Id, std::move(record));
    result.Descriptor = Describe(
        behavior, m_Records.at(result.Id).LayoutGeneration);
    return result;
}

void Runtime::StripDesired(BlockSpec &spec) {
    spec.m_SettingStages.clear();
    spec.m_AddedInputs.clear();
    spec.m_AddedOutputs.clear();
    spec.m_KeepAlive.clear();
}

CreateResult Runtime::Instantiate(CKBeObject *owner, const BlockSpec &spec,
                                  const CKBehaviorContext *frame,
                                  FrameRetention retention) {
    Opened opened = Open(
        spec, {.Owner = owner, .Retention = retention}, frame);
    CreateResult result;
    result.Detail = std::move(opened.Detail);
    result.Descriptor = std::move(opened.Descriptor);
    result.Detached = opened.Detached;
    if (result.Detail)
        result.Handle = Instance(m_Access, opened.Id);
    return result;
}

CallResult Runtime::Call(CKBeObject *owner, const BlockSpec &spec,
                         const Slot &input,
                         const CKBehaviorContext *frame,
                         FrameRetention retention) {
    CallResult result;
    CreateResult created = Instantiate(owner, spec, frame, retention);
    result.Detail = created.Detail;
    if (!created)
        return result;
    result.Descriptor = std::move(created.Descriptor);
    result.Handle = std::move(created.Handle);
    result.Detached = created.Detached;
    Slot entry = input;
    entry.Kind = SlotKind::Input;
    SlotRef slot;
    Status resolved = Resolve(result.Handle, entry, slot);
    Record *record = resolved ? FindRecord(result.Handle) : nullptr;
    if (!resolved || !record) {
        if (!resolved)
            resolved.Details.Stage = Phase::Execution;
        result.Run = {resolved ? Failure(Error::InvalidState,
                                         "Behavior instance has expired.")
                                      : std::move(resolved),
                      RunState::Failed, CKBR_PARAMETERERROR, {}};
    } else {
        const ExecutionInput activation = entry.UsesName()
            ? ExecutionInput::Named(entry.Name, entry.Occurrence,
                                    entry.RequireUnique)
            : ExecutionInput::At(slot.Slot.NativeIndex,
                                 record->LayoutGeneration);
        result.Run = Execute(record->Id, &activation, true, frame);
    }
    if (!result.Run)
        result.Detail = result.Run.Detail;
    return result;
}

AttachResult Runtime::AddToGraph(CKBehavior *parent, const BlockSpec &spec,
                                 const CKBehaviorContext *frame) {
    Opened opened = Open(
        spec, {.Graph = true, .Parent = parent, .Managed = false}, frame);
    return {std::move(opened.Detail), opened.Block,
            std::move(opened.Descriptor)};
}

CreateResult Runtime::AttachToGraph(CKBehavior *parent, const BlockSpec &spec,
                                    const CKBehaviorContext *frame,
                                    FrameRetention retention) {
    Opened opened = Open(
        spec, {.Graph = true, .Parent = parent, .Retention = retention},
        frame);
    CreateResult result;
    result.Detail = std::move(opened.Detail);
    result.Descriptor = std::move(opened.Descriptor);
    result.Detached = opened.Detached;
    if (result.Detail)
        result.Handle = Instance(m_Access, opened.Id);
    return result;
}

AttachResult Runtime::CreateInGraph(CKBehavior *parent,
                                    const BlockSpec &spec,
                                    const CKBehaviorContext *frame) {
    Opened opened = Open(spec,
                         {.Graph = true, .Parent = parent,
                          .Managed = false, .Staged = true},
                         frame);
    return {std::move(opened.Detail), opened.Block,
            std::move(opened.Descriptor)};
}

Status Runtime::EditInGraph(CKBehavior *behavior, const BlockSpec &spec,
                            const CKBehaviorContext *frame) {
    Status ready = ReadyStatus();
    if (!ready)
        return ready;
    Record *record = FindRecord(behavior);
    CKObject *parentObject = record ? ResolveObject(record->Parent) : nullptr;
    CKBehavior *parent = parentObject &&
        CKIsChildClassOf(parentObject, CKCID_BEHAVIOR)
        ? static_cast<CKBehavior *>(parentObject) : nullptr;
    if (!record || !record->GraphResident || !parent ||
        record->NativeLifecycle.State() != LifecycleState::Configuring) {
        return Failure(
            Error::InvalidState,
            "Only a newly created graph Block can receive its final relations.");
    }

    record->Desired = spec;
    const std::uint64_t id = record->Id;
    Status status = EditBlock(
        behavior, parent->GetOwner(), parent, record->Desired, frame, *record);
    if (!status) {
        record = FindRecord(id);
        if (record) {
            CloseRecord(*record);
        }
        DrainCloseQueue();
        DestroyReady(DestroyMode::Ready);
        return status;
    }

    record = FindRecord(id);
    if (!record)
        return Failure(Error::InvalidState,
                       "The graph Block disappeared during EDITED.");
    StripDesired(record->Desired);
    return {};
}

int Runtime::NotifyEdited(CKBehavior *behavior) {
    const auto refresh = [this](Record *record) {
        CKBehavior *live = record ? ResolveBehavior(*record) : nullptr;
        if (!live)
            return;
        const std::uint64_t identity = LayoutIdentity(live);
        if (identity != record->LayoutFingerprint) {
            ++record->LayoutGeneration;
            record->LayoutFingerprint = identity;
        }
    };
    Record *record = FindRecord(behavior);
    const std::uint64_t id = record ? record->Id : 0;
    // Include interface edits already made before the callback, while leaving
    // value-only edits compatible with existing graph snapshots.
    refresh(record);
    const int result = Engine::Send(m_Context, behavior, CKM_BEHAVIOREDITED);
    // Provider callbacks may close the Run or reset Runtime. Never retain a
    // Record pointer across them. Account for callback-created interfaces too.
    refresh(id ? FindRecord(id) : nullptr);
    return result;
}

Layout Runtime::Describe(CKBehavior *behavior, std::uint64_t generation) const {
    if (!ReadyStatus() || !behavior)
        return {};
    const Record *record = FindRecord(behavior);
    if (record && !ValidateProvider(*record))
        return {};
    if (!generation)
        generation = LayoutGeneration(behavior);
    Layout declared;
    const Layout *metadata = nullptr;
    if (m_Catalog && m_Catalog->TracksRetirement()) {
        if (m_Catalog->DeclaredLayout(
                {PrototypeGuid(behavior), 0}, declared))
            metadata = &declared;
    }
    Layout layout = LiveLayout(
        m_Context, behavior, PrototypeGuid(behavior), PrototypeOf(behavior))
        .Describe(generation, metadata);
    if (record && record->ProviderGeneration) {
        layout.ProviderGeneration = record->ProviderGeneration;
    } else if (m_Catalog && m_Catalog->TracksRetirement() &&
               !layout.ProviderGeneration) {
        PrototypeRef selected;
        if (m_Catalog->Resolve({layout.Prototype, 0}, selected))
            layout.ProviderGeneration = selected.Generation;
    }
    return layout;
}

std::uint64_t Runtime::LayoutGeneration(CKBehavior *behavior) const noexcept {
    const Record *record = FindRecord(behavior);
    return record ? record->LayoutGeneration : 0;
}

Status Runtime::Describe(const Instance &instance, Layout &layout) const {
    layout = {};
    Status ready = ReadyStatus();
    if (!ready)
        return ready;
    const Record *record = FindRecord(instance);
    CKBehavior *behavior = record ? ResolveBehavior(*record) : nullptr;
    if (!record || !behavior)
        return Failure(Error::LayoutUnavailable,
                       "The Run no longer owns a native Behavior Layout.",
                       CKERR_INVALIDOBJECT, CKBR_PARAMETERERROR,
                       Phase::StaticLayout);
    Status provider = ValidateProvider(*record);
    if (!provider)
        return provider;
    layout = Describe(behavior, record->LayoutGeneration);
    return {};
}

Status Runtime::Resolve(CKBehavior *behavior, const Slot &selector,
                                        SlotInfo &slot) const {
    Status ready = ReadyStatus();
    if (!ready)
        return ready;
    if (!behavior)
        return Failure(Error::InvalidState, "Behavior no longer exists.");
    if (const Record *record = FindRecord(behavior)) {
        Status provider = ValidateProvider(*record);
        if (!provider)
            return provider;
    }
    return LiveLayout(m_Context, behavior, PrototypeGuid(behavior),
                      PrototypeOf(behavior)).Resolve(selector, slot);
}

Status Runtime::Resolve(const Instance &instance,
                                        const Slot &selector,
                                        SlotRef &slot) const {
    Status ready = ReadyStatus();
    if (!ready)
        return ready;
    const Record *record = FindRecord(instance);
    CKBehavior *behavior = record ? ResolveBehavior(*record) : nullptr;
    if (!record || !behavior)
        return Failure(Error::InvalidState, "Behavior instance has expired.");
    if (record->Failure.Code != Error::None)
        return record->Failure;
    Status provider = ValidateProvider(*record);
    if (!provider)
        return provider;
    Status status = Resolve(behavior, selector, slot.Slot);
    if (!status)
        return status;
    CKObject *object = ResolveSlotObject(behavior, slot.Slot);
    slot.InstanceId = record->Id;
    slot.Object = object;
    if (!object)
        return Failure(Error::StaleLayout, "Resolved slot object has expired.");
    slot.LayoutGeneration = record->LayoutGeneration;
    return {};
}

CKParameter *Runtime::ResolveParameter(CKBehavior *behavior, const SlotInfo &slot) const {
    return LiveLayout(m_Context, behavior, PrototypeGuid(behavior),
                      PrototypeOf(behavior)).Parameter(slot);
}

CKObject *Runtime::ResolveSlotObject(CKBehavior *behavior, const SlotInfo &slot) const {
    return LiveLayout(m_Context, behavior, PrototypeGuid(behavior),
                      PrototypeOf(behavior)).Object(slot);
}

Status Runtime::ValidateSlot(const Record &record,
                                             const SlotRef &slot) const {
    Status provider = ValidateProvider(record);
    if (!provider)
        return provider;
    if (record.Id != slot.InstanceId ||
        record.LayoutGeneration != slot.LayoutGeneration) {
        return Failure(Error::StaleLayout,
                       "Resolved slot belongs to an older Building Block layout.");
    }
    CKBehavior *behavior = ResolveBehavior(record);
    CKObject *object = ResolveSlotObject(behavior, slot.Slot);
    if (!object || object != slot.Object) {
        return Failure(Error::StaleLayout,
                       "Resolved slot object has been replaced or deleted.");
    }
    return {};
}

CKParameter *Runtime::Parameter(const Instance &instance, const Slot &selector,
                                         Status *status) const {
    Status ready = ReadyStatus();
    if (!ready) {
        if (status)
            *status = ready;
        return nullptr;
    }
    const Record *record = FindRecord(instance);
    CKBehavior *behavior = record ? ResolveBehavior(*record) : nullptr;
    SlotInfo slot;
    Status resolved;
    if (!record || !behavior) {
        resolved = Failure(Error::InvalidState, "Behavior instance has expired.");
    } else if (record->Failure.Code != Error::None) {
        resolved = record->Failure;
    } else {
        resolved = Resolve(behavior, selector, slot);
    }
    if (status)
        *status = resolved;
    return resolved ? ResolveParameter(behavior, slot) : nullptr;
}

CKParameter *Runtime::Parameter(const Instance &instance,
                                        const SlotRef &slot,
                                        Status *status) const {
    Status ready = ReadyStatus();
    const Record *record = ready ? FindRecord(instance) : nullptr;
    if (ready && !record)
        ready = Failure(Error::InvalidState, "Behavior instance has expired.");
    if (ready && record->Failure.Code != Error::None)
        ready = record->Failure;
    if (ready)
        ready = ValidateSlot(*record, slot);
    if (status)
        *status = ready;
    return ready ? ResolveParameter(ResolveBehavior(*record), slot.Slot) : nullptr;
}

Status Runtime::BindInput(CKBehavior *behavior, Record &record,
                                          const SlotInfo &slot,
                                          const Parameter::Binding &value) {
    if (!behavior)
        return Failure(Error::InvalidState, "Behavior is unavailable.");
    CKParameterIn *input = slot.Kind == SlotKind::Target
        ? behavior->GetTargetParameter()
        : behavior->GetInputParameter(slot.NativeIndex);
    if (!input)
        return Failure(Error::SlotNotFound, "Input parameter no longer exists.");
    m_SharedBindings->Sources.Update(input);

    CKParameter *oldDirect = input->GetDirectSource();
    const ObjectStamp oldRef = CaptureObject(oldDirect);
    // Only remember whether the previous source is Runtime-owned. The literal
    // branch below appends to OwnedSources, so an iterator taken here would
    // not survive; the entry is looked up again when it is released.
    const auto findOwned = [&] {
        return std::find_if(record.OwnedSources.begin(),
                            record.OwnedSources.end(),
                            [&](ObjectStamp candidate) {
                                return candidate == oldRef;
                            });
    };
    const bool oldOwned = findOwned() != record.OwnedSources.end();

    const bool storedValue = value.Kind() != Parameter::BindingKind::Direct &&
                             value.Kind() != Parameter::BindingKind::Shared;
    if (storedValue && oldOwned && oldDirect &&
        oldDirect->GetGUID() == input->GetGUID() &&
        m_SharedBindings->Sources.Count(oldDirect) == 1) {
        return Parameter::Write(m_Context, oldDirect, value);
    }

    if (value.Kind() == Parameter::BindingKind::Direct) {
        CKObject *sourceObject = value.SourceId()
            ? m_Context->GetObject(value.SourceId()) : nullptr;
        if (sourceObject != value.Source() || !sourceObject || sourceObject->IsToBeDeleted() ||
            !CKIsChildClassOf(sourceObject, CKCID_PARAMETER)) {
            return Failure(Error::SourceInvalid, "Direct source is invalid.");
        }
        const CKERROR error = input->SetDirectSource(value.Source());
        if (error != CK_OK)
            return Failure(Error::TypeMismatch, "Input rejected its direct source.", error);
    } else if (value.Kind() == Parameter::BindingKind::Shared) {
        CKObject *sourceObject = value.SharedSourceId()
            ? m_Context->GetObject(value.SharedSourceId()) : nullptr;
        if (sourceObject != value.SharedSource() || !sourceObject || sourceObject->IsToBeDeleted() ||
            !CKIsChildClassOf(sourceObject, CKCID_PARAMETERIN)) {
            return Failure(Error::SourceInvalid, "Shared input source is invalid.");
        }
        const CKERROR error = input->ShareSourceWith(value.SharedSource());
        if (error != CK_OK)
            return Failure(Error::TypeMismatch, "Input rejected its shared source.", error);
    } else {
        std::ostringstream name;
        name << "__BML_BehaviorSource_" << behavior->GetID() << "_"
             << static_cast<int>(slot.Kind) << "_" << slot.NativeIndex;
        CKParameterLocal *literal = m_Context->CreateCKParameterLocal(
            const_cast<CKSTRING>(name.str().c_str()), input->GetGUID(), TRUE);
        if (!literal)
            return Failure(Error::CreateFailed, "Failed to create an input source parameter.");
        Status status = Parameter::Write(m_Context, literal, value);
        if (!status) {
            m_Context->DestroyObject(literal);
            return status;
        }
        const CKERROR error = input->SetDirectSource(literal);
        if (error != CK_OK) {
            m_Context->DestroyObject(literal);
            return Failure(Error::TypeMismatch, "Input rejected its literal source.", error);
        }
        m_SharedBindings->Sources.Own(literal);
        record.OwnedSources.push_back(CaptureObject(literal));
    }

    m_SharedBindings->Sources.Update(input);
    if (oldOwned && m_SharedBindings->Sources.Count(oldDirect) == 0) {
        QueueSourceDestroy(oldRef);
        const auto owned = findOwned();
        if (owned != record.OwnedSources.end())
            record.OwnedSources.erase(owned);
    }
    return {};
}

Status Runtime::EnsurePrototypeLayout(CKBehavior *behavior,
                                                      CKBehaviorPrototype *prototype,
                                                      bool afterSettings) {
    if (!behavior || !prototype) {
        return Failure(Error::InvalidState,
                       "Behavior Prototype is unavailable while restoring its static layout.",
                       CK_OK, CKBR_OK, Phase::StaticLayout);
    }

    const CKDWORD flags = behavior->GetFlags();
    const bool repairInputs = !afterSettings ||
        (flags & CKBEHAVIOR_INTERNALLYCREATEDINPUTS) == 0;
    const bool repairOutputs = !afterSettings ||
        (flags & CKBEHAVIOR_INTERNALLYCREATEDOUTPUTS) == 0;
    const bool repairInputParameters = !afterSettings ||
        (flags & (CKBEHAVIOR_VARIABLEPARAMETERINPUTS |
                  CKBEHAVIOR_INTERNALLYCREATEDINPUTPARAMS)) == 0;
    const bool repairOutputParameters = !afterSettings ||
        (flags & (CKBEHAVIOR_VARIABLEPARAMETEROUTPUTS |
                  CKBEHAVIOR_INTERNALLYCREATEDOUTPUTPARAMS)) == 0;

    if (repairInputs) {
        CKBEHAVIORIO_DESC **descriptions = prototype->GetInIOList();
        for (int i = behavior->GetInputCount(); i < prototype->GetInputCount(); ++i) {
            CKBEHAVIORIO_DESC *description = descriptions ? descriptions[i] : nullptr;
            CKSTRING name = description && description->Name
                ? description->Name : const_cast<CKSTRING>("In");
            if (!behavior->CreateInput(name)) {
                return Failure(Error::CreateFailed,
                               "Failed to restore static behavior input #" +
                                   std::to_string(i) + ".",
                               CK_OK, CKBR_OK, Phase::StaticLayout,
                               prototype->GetGuid());
            }
        }
    }

    if (repairOutputs) {
        CKBEHAVIORIO_DESC **descriptions = prototype->GetOutIOList();
        for (int i = behavior->GetOutputCount(); i < prototype->GetOutputCount(); ++i) {
            CKBEHAVIORIO_DESC *description = descriptions ? descriptions[i] : nullptr;
            CKSTRING name = description && description->Name
                ? description->Name : const_cast<CKSTRING>("Out");
            if (!behavior->CreateOutput(name)) {
                return Failure(Error::CreateFailed,
                               "Failed to restore static behavior output #" +
                                   std::to_string(i) + ".",
                               CK_OK, CKBR_OK, Phase::StaticLayout,
                               prototype->GetGuid());
            }
        }
    }

    CKParameterManager *manager = m_Context ? m_Context->GetParameterManager() : nullptr;
    if (repairInputParameters) {
        CKPARAMETER_DESC **descriptions = prototype->GetInParameterList();
        for (int i = 0; i < prototype->GetInParameterCount(); ++i) {
            CKPARAMETER_DESC *description = descriptions ? descriptions[i] : nullptr;
            if (!description) {
                return Failure(Error::InvalidState,
                               "Prototype input parameter metadata is missing.",
                               CK_OK, CKBR_OK, Phase::StaticLayout,
                               prototype->GetGuid());
            }
            CKParameterIn *input = behavior->GetInputParameter(i);
            const std::string expectedName = description->Name ? description->Name : "";
            if (input && input->GetGUID() == description->Guid &&
                std::string(input->GetName() ? input->GetName() : "") == expectedName) {
                continue;
            }

            CKSTRING name = description->Name
                ? description->Name : const_cast<CKSTRING>("");
            if (i < behavior->GetInputParameterCount()) {
                const CKParameterType type = manager
                    ? manager->ParameterGuidToType(description->Guid) : -1;
                input = type >= 0 ? behavior->InsertInputParameter(i, name, type) : nullptr;
                if (input && input->GetGUID() != description->Guid)
                    input->SetGUID(description->Guid, TRUE, name);
            } else {
                input = behavior->CreateInputParameter(name, description->Guid);
            }
            if (!input) {
                Status status = Failure(
                    Error::CreateFailed,
                    "Failed to restore static input parameter #" + std::to_string(i) +
                        " '" + expectedName + "'.",
                    CK_OK, CKBR_OK, Phase::StaticLayout, prototype->GetGuid());
                status.Details.ActualType = description->Guid;
                return status;
            }
        }
    }

    if (repairOutputParameters) {
        CKPARAMETER_DESC **descriptions = prototype->GetOutParameterList();
        for (int i = 0; i < prototype->GetOutParameterCount(); ++i) {
            CKPARAMETER_DESC *description = descriptions ? descriptions[i] : nullptr;
            if (!description) {
                return Failure(Error::InvalidState,
                               "Prototype output parameter metadata is missing.",
                               CK_OK, CKBR_OK, Phase::StaticLayout,
                               prototype->GetGuid());
            }
            CKParameterOut *output = behavior->GetOutputParameter(i);
            const std::string expectedName = description->Name ? description->Name : "";
            if (output && output->GetGUID() == description->Guid &&
                std::string(output->GetName() ? output->GetName() : "") == expectedName) {
                continue;
            }

            CKSTRING name = description->Name
                ? description->Name : const_cast<CKSTRING>("");
            if (i < behavior->GetOutputParameterCount()) {
                const CKParameterType type = manager
                    ? manager->ParameterGuidToType(description->Guid) : -1;
                output = type >= 0 ? behavior->InsertOutputParameter(i, name, type) : nullptr;
                if (output && output->GetGUID() != description->Guid)
                    output->SetGUID(description->Guid);
            } else {
                output = behavior->CreateOutputParameter(name, description->Guid);
            }
            if (!output) {
                Status status = Failure(
                    Error::CreateFailed,
                    "Failed to restore static output parameter #" + std::to_string(i) +
                        " '" + expectedName + "'.",
                    CK_OK, CKBR_OK, Phase::StaticLayout, prototype->GetGuid());
                status.Details.ActualType = description->Guid;
                return status;
            }
        }
    }
    return {};
}

Status Runtime::EnsurePrototypeDefaults(CKBehavior *behavior,
                                                        CKBehaviorPrototype *prototype,
                                                        Record &record) {
    if (!behavior || !prototype)
        return Failure(Error::InvalidState, "Behavior Prototype is unavailable.");
    CKPARAMETER_DESC **descriptions = prototype->GetInParameterList();
    const int count = (std::min)(behavior->GetInputParameterCount(),
                                 prototype->GetInParameterCount());
    for (int index = 0; index < count; ++index) {
        CKParameterIn *input = behavior->GetInputParameter(index);
        CKPARAMETER_DESC *description = descriptions ? descriptions[index] : nullptr;
        if (!input || !description || input->GetRealSource() ||
            input->GetGUID() != description->Guid ||
            std::string(input->GetName() ? input->GetName() : "") !=
                (description->Name ? description->Name : "")) {
            continue;
        }
        const bool hasRaw = description->DefaultValue && description->DefaultValueSize > 0;
        const bool hasText = description->DefaultValueString &&
                             description->DefaultValueString[0] != '\0';
        if (!hasRaw && !hasText)
            continue;
        const Value value = hasRaw
            ? Value::Raw(description->Guid, description->DefaultValue,
                                  static_cast<std::size_t>(description->DefaultValueSize))
            : Value::Text(description->Guid, description->DefaultValueString);
        SlotInfo slot{SlotKind::InputParameter, index, index,
                          input->GetName() ? input->GetName() : "", input->GetGUID(),
                          input->GetRealSource() ? input->GetRealSource()->GetDataSize() : 0};
        Status status = BindInput(behavior, record, slot, value);
        if (!status)
            return status;
        if (CKParameter *source = input->GetDirectSource())
            behavior->SetInputParameterDefaultValue(input, source);
    }
    return {};
}

Status Runtime::BindTarget(CKBehavior *behavior, CKBeObject *owner,
                                           const BlockSpec &spec, Record &record) {
    if (!behavior)
        return Failure(Error::InvalidState, "Behavior is unavailable.",
                       CK_OK, CKBR_OK, Phase::TargetBinding);
    if (spec.m_TargetMode == TargetMode::Owner) {
        const CKERROR error = behavior->UseTarget(FALSE);
        if (error != CK_OK)
            return Failure(Error::TargetInvalid,
                           "Failed to disable the explicit target.", error,
                           CKBR_OK, Phase::TargetBinding,
                           record.PrototypeGuid);
        if (owner && !CKIsChildClassOf(owner, behavior->GetCompatibleClassID())) {
            return Failure(Error::OwnerInvalid,
                           "Owner is incompatible with the Building Block Prototype.",
                           CK_OK, CKBR_OK, Phase::OwnerBinding,
                           record.PrototypeGuid);
        }
        return {};
    }

    const CKERROR useError = behavior->UseTarget(TRUE);
    if (useError != CK_OK)
        return Failure(Error::TargetInvalid,
                       "Failed to enable the explicit target.", useError,
                       CKBR_OK, Phase::TargetBinding,
                       record.PrototypeGuid);
    if (spec.m_TargetValue.Kind() == Parameter::BindingKind::Object &&
        spec.m_TargetValue.ObjectValue()) {
        CKObject *target = spec.m_TargetValue.ObjectId()
            ? m_Context->GetObject(spec.m_TargetValue.ObjectId()) : nullptr;
        if (target != spec.m_TargetValue.ObjectValue() || target->IsToBeDeleted())
            return Failure(Error::TargetInvalid, "Explicit target has expired.",
                           CK_OK, CKBR_OK, Phase::TargetBinding,
                           record.PrototypeGuid);
        if (!CKIsChildClassOf(target, behavior->GetCompatibleClassID())) {
            return Failure(Error::TargetInvalid,
                           "Explicit target is incompatible with the Building Block Prototype.",
                           CK_OK, CKBR_OK, Phase::TargetBinding,
                           record.PrototypeGuid);
        }
    }
    SlotInfo targetSlot;
    Status status = Resolve(
        behavior, Slot::At(SlotKind::Target, 0, spec.m_TargetType), targetSlot);
    if (status)
        status = BindInput(behavior, record, targetSlot, spec.m_TargetValue);
    return Annotate(std::move(status), Phase::TargetBinding,
                    record.PrototypeGuid);
}

Status Runtime::ApplyBindings(CKBehavior *behavior, const BlockSpec &spec,
                                              Record &record) {
    for (const BlockSpec::Binding &binding : spec.m_Locals) {
        SlotInfo slot;
        Status status = Resolve(behavior, binding.Target, slot);
        if (!status)
            return Annotate(std::move(status), Phase::ParameterBinding,
                            record.PrototypeGuid, &binding.Target);
        status = Parameter::Write(
            m_Context, ResolveParameter(behavior, slot), binding.Source);
        if (!status)
            return Annotate(std::move(status), Phase::ParameterBinding,
                            record.PrototypeGuid, &binding.Target);
    }
    for (const BlockSpec::Binding &binding : spec.m_Inputs) {
        SlotInfo slot;
        Status status = Resolve(behavior, binding.Target, slot);
        if (!status)
            return Annotate(std::move(status), Phase::ParameterBinding,
                            record.PrototypeGuid, &binding.Target);
        status = BindInput(behavior, record, slot, binding.Source);
        if (!status)
            return Annotate(std::move(status), Phase::ParameterBinding,
                            record.PrototypeGuid, &binding.Target);
    }
    return {};
}

Status Runtime::ApplyParameterTypes(CKBehavior *behavior,
                                    const BlockSpec &spec,
                                    Record &record) {
    if (!behavior)
        return Failure(Error::InvalidState,
                       "Behavior parameter type target is invalid.");
    CKParameterManager *parameters = m_Context
        ? m_Context->GetParameterManager() : nullptr;
    if (!parameters)
        return Failure(Error::RequiredManagerMissing,
                       "The Virtools Parameter Manager is unavailable.");
    const CKDWORD flags = behavior->GetFlags();
    if (!spec.m_PinTypes.empty() &&
        (flags & (CKBEHAVIOR_VARIABLEPARAMETERINPUTS |
                  CKBEHAVIOR_INTERNALLYCREATEDINPUTPARAMS)) == 0) {
        return Failure(
            Error::InterfaceUnsupported,
            "This Building Block does not expose variable Pins.",
            CK_OK, CKBR_PARAMETERERROR, Phase::ParameterBinding,
            record.PrototypeGuid);
    }
    if (!spec.m_PoutTypes.empty() &&
        (flags & (CKBEHAVIOR_VARIABLEPARAMETEROUTPUTS |
                  CKBEHAVIOR_INTERNALLYCREATEDOUTPUTPARAMS)) == 0) {
        return Failure(
            Error::InterfaceUnsupported,
            "This Building Block does not expose variable Pouts.",
            CK_OK, CKBR_PARAMETERERROR, Phase::ParameterBinding,
            record.PrototypeGuid);
    }

    const auto apply = [&](const BlockSpec::ParameterType &parameter,
                           SlotKind kind) -> Status {
        Slot selector = parameter.Target;
        selector.Kind = kind;
        selector.ExpectedType = CKGUID();
        SlotInfo slot;
        Status status = Resolve(behavior, selector, slot);
        if (!status)
            return Annotate(std::move(status), Phase::ParameterBinding,
                            record.PrototypeGuid, &selector);
        const CKParameterType type =
            parameters->ParameterGuidToType(parameter.Type);
        if (type < 0) {
            Status unavailable = Failure(
                Error::ParameterTypeUnavailable,
                "The selected Virtools parameter type is not registered.",
                CKERR_INVALIDPARAMETERTYPE, CKBR_PARAMETERERROR,
                Phase::ParameterBinding, record.PrototypeGuid);
            unavailable.Details.ActualType = parameter.Type;
            return unavailable;
        }
        CKObject *object = ResolveSlotObject(behavior, slot);
        if (kind == SlotKind::InputParameter) {
            CKParameterIn *input = CKParameterIn::Cast(object);
            if (!input)
                return Failure(Error::TypeMismatch,
                               "The selected Pin is no longer a CKParameterIn.");
            // CK's UpdateSource only retypes a Local owned by the parent graph.
            // Runtime literals deliberately have no graph owner, and foreign
            // bindings must never be retyped as a side effect of PinType.
            input->SetType(type, FALSE);
            if (input->GetGUID() != parameter.Type) {
                Status mismatch = Failure(
                    Error::TypeMismatch,
                    "Virtools did not apply the selected Pin type.",
                    CKERR_INVALIDPARAMETERTYPE, CKBR_PARAMETERERROR,
                    Phase::ParameterBinding, record.PrototypeGuid);
                mismatch.Details.ActualType = input->GetGUID();
                return mismatch;
            }
            CKParameter *source = input->GetDirectSource();
            const ObjectStamp sourceRef = CaptureObject(source);
            const bool owned = source &&
                std::find(record.OwnedSources.begin(), record.OwnedSources.end(),
                          sourceRef) != record.OwnedSources.end();
            if (owned && source->GetGUID() != parameter.Type) {
                m_SharedBindings->Sources.Update(input);
                if (m_SharedBindings->Sources.Count(source) == 1) {
                    source->SetType(type);
                    if (source->GetGUID() != parameter.Type)
                        return Failure(Error::TypeMismatch,
                                       "Virtools did not apply the default Pin source type.");
                } else {
                    // Preserve a literal still used by another managed Pin.
                    // Retype an independent copy, then use normal binding
                    // ownership to replace this Pin's source.
                    CKParameterLocal *copy = m_Context->CreateCKParameterLocal(
                        nullptr, source->GetGUID(), TRUE);
                    if (!copy)
                        return Failure(Error::CreateFailed,
                                       "Failed to copy a shared default Pin source.");
                    const CKERROR copied = copy->CopyValue(source, FALSE);
                    if (copied == CK_OK)
                        copy->SetType(type);
                    status = copied == CK_OK && copy->GetGUID() == parameter.Type
                        ? BindInput(behavior, record, slot, Parameter::Binding::Copy(copy))
                        : Failure(Error::TypeMismatch,
                                  "Virtools could not retype a shared default Pin source.", copied);
                    m_Context->DestroyObject(copy);
                    if (!status)
                        return status;
                }
            }
        } else {
            CKParameterOut *output = CKParameterOut::Cast(object);
            if (!output)
                return Failure(Error::TypeMismatch,
                               "The selected Pout is no longer a CKParameterOut.");
            output->SetType(type);
            if (output->GetGUID() != parameter.Type) {
                Status mismatch = Failure(
                    Error::TypeMismatch,
                    "Virtools did not apply the selected Pout type.",
                    CKERR_INVALIDPARAMETERTYPE, CKBR_PARAMETERERROR,
                    Phase::ParameterBinding, record.PrototypeGuid);
                mismatch.Details.ActualType = output->GetGUID();
                return mismatch;
            }
        }
        return {};
    };

    for (const BlockSpec::ParameterType &parameter : spec.m_PinTypes) {
        Status status = apply(parameter, SlotKind::InputParameter);
        if (!status)
            return status;
    }
    for (const BlockSpec::ParameterType &parameter : spec.m_PoutTypes) {
        Status status = apply(parameter, SlotKind::OutputParameter);
        if (!status)
            return status;
    }
    return {};
}

Status Runtime::ValidateParameterTypes(CKBehavior *behavior,
                                       const BlockSpec &spec,
                                       const Record &record) const {
    const auto validate = [&](const BlockSpec::ParameterType &parameter,
                              SlotKind kind) -> Status {
        Slot selector = parameter.Target;
        selector.Kind = kind;
        selector.ExpectedType = parameter.Type;
        SlotInfo slot;
        Status status = Resolve(behavior, selector, slot);
        if (status && kind == SlotKind::InputParameter) {
            CKParameterIn *input = behavior->GetInputParameter(slot.NativeIndex);
            CKParameter *source = input ? input->GetRealSource() : nullptr;
            if (source && !Parameter::Compatible(m_Context->GetParameterManager(),
                                                 parameter.Type, source->GetGUID())) {
                status = Failure(Error::TypeMismatch,
                                 "The Pin source is incompatible with its selected type.");
            }
        }
        return status
            ? Status{}
            : Annotate(std::move(status), Phase::ParameterBinding,
                       record.PrototypeGuid, &selector);
    };
    for (const BlockSpec::ParameterType &parameter : spec.m_PinTypes) {
        Status status = validate(parameter, SlotKind::InputParameter);
        if (!status)
            return status;
    }
    for (const BlockSpec::ParameterType &parameter : spec.m_PoutTypes) {
        Status status = validate(parameter, SlotKind::OutputParameter);
        if (!status)
            return status;
    }
    return {};
}

void Runtime::PruneOwnedSources(Record &record) {
    for (auto it = record.OwnedSources.begin(); it != record.OwnedSources.end();) {
        CKObject *object = ResolveObject(*it);
        auto *source = object && CKIsChildClassOf(object, CKCID_PARAMETER)
            ? static_cast<CKParameter *>(object) : nullptr;
        const bool used = source &&
            m_SharedBindings->Sources.Count(source) != 0;
        if (used) {
            ++it;
        } else {
            QueueSourceDestroy(*it);
            it = record.OwnedSources.erase(it);
        }
    }
}

void Runtime::SweepRecords() {
    for (auto &[instanceId, record] : m_Records) {
        CKBehavior *behavior = ResolveBehavior(record);
        if (!behavior) {
            record.Expired = true;
            CloseRecord(record, {
                ExecutionError::Cancelled, CKBR_BEHAVIORERROR,
                "Behavior object was deleted during execution."});
            continue;
        }
        Status provider = ValidateProvider(record);
        if (!provider) {
            if (record.Failure.Code == Error::None)
                record.Failure = provider;
            CloseRecord(record, {
                ExecutionError::InvalidState, CKBR_BEHAVIORERROR,
                provider.Message});
            continue;
        }
        m_SharedBindings->Sources.Update(behavior);
        PruneOwnedSources(record);
    }
}

Status Runtime::Configure(CKBehavior *behavior,
                          CKBeObject *owner, CKBehavior *parent,
                          const BlockSpec &spec,
                          const CKBehaviorContext *frame,
                          Record &record) {
    Status status = CreateBlock(behavior, owner, parent, spec, frame, record);
    return status ? EditBlock(behavior, owner, parent, spec, frame, record)
                  : status;
}

Status Runtime::CreateBlock(CKBehavior *behavior,
                            CKBeObject *owner, CKBehavior *parent,
                            const BlockSpec &spec,
                            const CKBehaviorContext *frame,
                            Record &record) {
    if (!behavior)
        return Failure(Error::InvalidState, "Behavior configuration target is invalid.");
    ConfigurationScope configuring(m_ConfiguringRecords, record);
    LifecyclePlan plan;
    plan.HasOwner = owner != nullptr;
    plan.HasInterface = !spec.m_AddedInputs.empty() ||
                        !spec.m_AddedOutputs.empty();
    plan.HasParameterTypes = !spec.m_PinTypes.empty() ||
                             !spec.m_PoutTypes.empty();
    plan.SettingStages.reserve(spec.m_SettingStages.size());
    for (const std::vector<BlockSpec::Binding> &stage : spec.m_SettingStages)
        plan.SettingStages.push_back(!stage.empty());

    NativeLifecycleAdapter adapter(*this, record, owner, parent, &spec, frame);
    if (record.NativeLifecycle.Create(plan, adapter)) {
        record.Owner = CaptureObject(owner);
        return {};
    }
    return LifecycleStatus(adapter, record);
}

Status Runtime::EditBlock(CKBehavior *behavior,
                          CKBeObject *owner, CKBehavior *parent,
                          const BlockSpec &spec,
                          const CKBehaviorContext *frame,
                          Record &record) {
    if (!behavior)
        return Failure(Error::InvalidState,
                       "Behavior configuration target is invalid.");
    ConfigurationScope configuring(m_ConfiguringRecords, record);

    NativeLifecycleAdapter adapter(*this, record, owner, parent, &spec, frame);
    if (record.NativeLifecycle.Edit(adapter))
        return {};
    return LifecycleStatus(adapter, record);
}

Status Runtime::LifecycleStatus(const NativeLifecycleAdapter &adapter,
                                const Record &record) const {
    if (!adapter.LastStatus())
        return adapter.LastStatus();

    const LifecycleFault &fault = record.NativeLifecycle.Failure();
    Error error = Error::InvalidState;
    Phase phase = Phase::LifecycleCallback;
    switch (fault.Code) {
    case LifecycleError::InitializationFailed:
    case LifecycleError::LayoutFailed:
        error = Error::InitFailed;
        phase = Phase::Initialization;
        break;
    case LifecycleError::SettingFailed:
        error = Error::ValueWriteFailed;
        phase = Phase::Settings;
        break;
    case LifecycleError::RelationFailed:
        error = Error::OwnerInvalid;
        phase = Phase::OwnerBinding;
        break;
    case LifecycleError::CallbackFailed:
        error = Error::CallbackFailed;
        break;
    case LifecycleError::BindingFailed:
        error = Error::SourceInvalid;
        phase = Phase::ParameterBinding;
        break;
    default:
        break;
    }
    return Failure(error,
                   fault.Message.empty()
                       ? "Behavior native lifecycle configuration failed."
                       : fault.Message,
                   CK_OK, fault.NativeCode, phase,
                   record.PrototypeGuid);
}

Status Runtime::CallCallback(Record &record, CKDWORD message,
                             const CKBehaviorContext *frame) const {
    CKBehavior *behavior = ResolveBehavior(record);
    if (!behavior || !m_Context)
        return Failure(Error::InvalidState, "Cannot invoke callback on an expired behavior.");

    const CK_ID behaviorId = behavior->GetID();
    const CKGUID prototypeGuid = record.PrototypeGuid;
    const int result = Engine::Send(m_Context, behavior, message, frame);
    CKObject *current = m_Context->GetObject(behaviorId);
    if (current != behavior || (current && current->IsToBeDeleted())) {
        Status status = Failure(
            Error::InvalidState,
            "Building Block was destroyed by its lifecycle callback.", CK_OK,
            CKBR_OK, Phase::LifecycleCallback,
            prototypeGuid);
        status.Details.CallbackMessage = message;
        return status;
    }
    if (result == CK_OK)
        return {};
    Status status = Failure(
        Error::CallbackFailed, "Building Block lifecycle callback failed.",
        result, CKBR_OK, Phase::LifecycleCallback,
        prototypeGuid);
    status.Details.CallbackMessage = message;
    return status;
}

Status Runtime::SetInput(Instance &instance, const Slot &selector,
                                         const Parameter::Binding &value) {
    SlotRef slot;
    Status status = Resolve(instance, selector, slot);
    return status ? SetInput(instance, slot, value) : status;
}

Status Runtime::SetInput(Instance &instance,
                                         const SlotRef &slot,
                                         const Parameter::Binding &value) {
    Record *record = nullptr;
    CKBehavior *behavior = nullptr;
    Status status = Admit(instance, record, &behavior,
                          "Inputs can only be rebound while the instance is idle.");
    if (status)
        status = ValidateSlot(*record, slot);
    if (!status)
        return status;
    if (slot.Slot.Kind != SlotKind::InputParameter &&
        slot.Slot.Kind != SlotKind::Target) {
        return Failure(Error::InvalidState, "Resolved slot is not an input parameter.");
    }
    status = BindInput(behavior, *record, slot.Slot, value);
    PruneOwnedSources(*record);
    if (status) {
        const Slot selector = LiveSelector(slot.Slot);
        if (slot.Slot.Kind == SlotKind::Target) {
            record->Desired.m_TargetMode = TargetMode::Explicit;
            record->Desired.m_TargetType = slot.Slot.Type;
            record->Desired.m_TargetValue = value;
        } else {
            record->Desired.Input(selector, value);
        }
    }
    return status;
}

Status Runtime::SetLocal(Instance &instance, const Slot &selector,
                                         const Parameter::Binding &value) {
    SlotRef slot;
    Status status = Resolve(instance, selector, slot);
    return status ? SetLocal(instance, slot, value) : status;
}

Status Runtime::SetLocal(Instance &instance,
                                         const SlotRef &slot,
                                         const Parameter::Binding &value) {
    Record *record = nullptr;
    CKBehavior *behavior = nullptr;
    Status status = Admit(instance, record, &behavior,
                          "Locals can only be edited while the instance is idle.");
    if (status)
        status = ValidateSlot(*record, slot);
    if (!status)
        return status;
    if (slot.Slot.Kind != SlotKind::Local)
        return Failure(Error::InvalidState, "Resolved slot is not a local parameter.");
    Status written = Parameter::Write(
        m_Context, ResolveParameter(behavior, slot.Slot), value);
    if (written)
        record->Desired.Local(LiveSelector(slot.Slot), value);
    return written;
}

Status Runtime::Bind(Instance &instance, const SlotRef &slot,
                     CKBehavior *source, const Slot &sourceSlot,
                     Parameter::BindingKind relation) {
    Status ready = ReadyStatus();
    if (!ready)
        return ready;
    if (!source || source->GetCKContext() != m_Context ||
        source->IsToBeDeleted()) {
        return Failure(Error::SourceInvalid,
                       "Behavior parameter source is stale or belongs to another CKContext.");
    }
    SlotInfo resolved;
    Status status = Resolve(source, sourceSlot, resolved);
    if (!status)
        return status;
    if (relation == Parameter::BindingKind::Direct) {
        CKParameter *parameter = LiveLayout(
            m_Context, source, PrototypeGuid(source), PrototypeOf(source))
                .Parameter(resolved);
        if (!parameter)
            return Failure(Error::SourceInvalid,
                           "The source slot has no live parameter value.");
        return SetInput(instance, slot, Parameter::Binding::Direct(parameter));
    }
    if (relation == Parameter::BindingKind::Shared) {
        if (resolved.Kind != SlotKind::InputParameter &&
            resolved.Kind != SlotKind::Target) {
            return Failure(Error::SourceInvalid,
                           "Only a Pin or Target can share its Virtools source.");
        }
        CKObject *object = LiveLayout(
            m_Context, source, PrototypeGuid(source), PrototypeOf(source))
                .Object(resolved);
        auto *input = object && CKIsChildClassOf(object, CKCID_PARAMETERIN)
            ? static_cast<CKParameterIn *>(object) : nullptr;
        if (!input)
            return Failure(Error::SourceInvalid,
                           "The source Pin or Target is no longer live.");
        return SetInput(instance, slot, Parameter::Binding::Shared(input));
    }
    return Failure(Error::SourceInvalid,
                   "Behavior Bind accepts only direct or shared Virtools sources.");
}

Status Runtime::Configure(Instance &instance, const BlockSpec &settings,
                          const CKBehaviorContext *frame) {
    Record *record = FindRecord(instance);
    if (!record)
        return Failure(Error::InvalidState, "Behavior instance has expired.");
    // A Setting callback may create another managed Behavior and rehash the
    // record table. Keep the desired native relations stable across callbacks.
    const BlockSpec desired = record->Desired;
    return ApplySettings(instance, settings.m_SettingStages,
                         desired, frame);
}

Status Runtime::Reconfigure(Instance &instance, const BlockSpec &spec,
                                            const CKBehaviorContext *frame) {
    Record *record = nullptr;
    CKBehavior *behavior = nullptr;
    Status admitted = Admit(instance, record, &behavior,
                            "Reconfiguration requires an idle behavior instance.");
    if (!admitted)
        return admitted;
    if (spec.Prototype() != record->PrototypeGuid)
        return Failure(Error::InvalidState,
                       "Reconfiguration spec names a different Building Block Prototype.");
    if (!spec.m_AddedInputs.empty() || !spec.m_AddedOutputs.empty() ||
        !spec.m_PinTypes.empty() || !spec.m_PoutTypes.empty())
        return Failure(Error::InvalidState,
                       "Reconfiguration cannot change a Block's native interface.");

    Status status = ApplySettings(instance, spec.m_SettingStages, spec, frame);
    if (status) {
        record = FindRecord(instance);
        if (record) {
            record->Desired = spec;
            StripDesired(record->Desired);
        }
    }
    return status;
}

Status Runtime::ApplySettings(
    Instance &instance,
    const std::vector<std::vector<BlockSpec::Binding>> &settings,
    const BlockSpec &desired, const CKBehaviorContext *frame) {
    Record *record = nullptr;
    CKBehavior *behavior = nullptr;
    Status admitted = Admit(instance, record, &behavior,
                            "Configuration requires an idle behavior instance.");
    if (!admitted)
        return admitted;

    Status provider = ValidateProvider(*record);
    if (!provider)
        return provider;
    CKBeObject *owner = behavior->GetOwner();
    CKBehavior *parent = nullptr;
    if (record->Parent.Id) {
        CKObject *parentObject = ResolveObject(record->Parent);
        if (!parentObject || !CKIsChildClassOf(parentObject, CKCID_BEHAVIOR))
            return Failure(Error::OwnerInvalid,
                           "The parent graph expired before reconfiguration.");
        parent = static_cast<CKBehavior *>(parentObject);
    }

    BlockSpec update = desired;
    update.m_SettingStages = settings;
    LifecyclePlan plan;
    plan.HasOwner = owner != nullptr;
    plan.HasParameterTypes = !update.m_PinTypes.empty() ||
                             !update.m_PoutTypes.empty();
    plan.SettingStages.reserve(settings.size());
    for (const auto &stage : settings)
        plan.SettingStages.push_back(!stage.empty());

    ConfigurationScope configuring(m_ConfiguringRecords, *record);

    NativeLifecycleAdapter adapter(*this, *record, owner, parent, &update,
                                   frame);
    if (record->NativeLifecycle.Reconfigure(plan, adapter))
        return {};
    Status status = LifecycleStatus(adapter, *record);
    if (record->Failure.Code == Error::None)
        record->Failure = status;
    return status;
}

RunResult Runtime::Pulse(Instance &instance, const Slot &input,
                                       const CKBehaviorContext *frame) {
    Slot entry = input;
    entry.Kind = SlotKind::Input;
    SlotRef slot;
    Status status = Resolve(instance, entry, slot);
    if (!status)
        return {std::move(status), RunState::Failed, CKBR_PARAMETERERROR, {}};
    Record *record = FindRecord(instance);
    if (!record)
        return {Failure(Error::InvalidState, "Behavior instance has expired."),
                RunState::Failed, CKBR_BEHAVIORERROR, {}};
    const ExecutionInput activation = entry.UsesName()
        ? ExecutionInput::Named(entry.Name, entry.Occurrence, entry.RequireUnique)
        : ExecutionInput::At(slot.Slot.NativeIndex, record->LayoutGeneration);
    return Execute(record->Id, &activation, false, frame);
}

RunResult Runtime::Pulse(Instance &instance,
                                       const SlotRef &input,
                                       const CKBehaviorContext *frame) {
    Record *record = nullptr;
    CKBehavior *behavior = nullptr;
    Status admitted = Admit(instance, record, &behavior);
    if (!admitted)
        return {std::move(admitted), RunState::Failed, CKBR_BEHAVIORERROR, {}};
    Status status = ValidateSlot(*record, input);
    if (!status)
        return {std::move(status), RunState::Failed, CKBR_PARAMETERERROR, {}};
    if (input.Slot.Kind != SlotKind::Input)
        return {Failure(Error::InvalidState, "Resolved slot is not a behavior input."),
                RunState::Failed, CKBR_PARAMETERERROR, {}};
    const ExecutionInput activation = ExecutionInput::At(
        input.Slot.NativeIndex, input.LayoutGeneration);
    return Execute(record->Id, &activation, false, frame);
}

RunResult Runtime::Step(Instance &instance, const CKBehaviorContext *frame) {
    Record *record = nullptr;
    Status admitted = Admit(instance, record);
    if (!admitted)
        return {std::move(admitted), RunState::Failed, CKBR_BEHAVIORERROR, {}};
    return Execute(record->Id, nullptr, false, frame);
}

RunResult Runtime::StartTask(Instance &instance, const Slot &input,
                                           const CKBehaviorContext *frame) {
    return Pulse(instance, input, frame);
}

Status Runtime::Continue(Instance &instance) {
    Record *record = nullptr;
    Status admitted = Admit(instance, record);
    if (!admitted)
        return admitted;
    Status provider = ValidateProvider(*record);
    if (!provider)
        return provider;
    if (record->Protocol.State() != ExecutionState::Pending)
        return Failure(Error::InvalidState,
                       "Only a pending behavior instance can be continued.");
    record->Protocol.Continue();
    QueueFrame(*record);
    return {};
}

bool Runtime::IsTaskActive(const Instance &instance) const {
    if (!ReadyStatus())
        return false;
    const Record *record = FindRecord(instance);
    return record && record->Protocol.NeedsFrame();
}

ExecutionState Runtime::State(const Instance &instance) const {
    if (!ReadyStatus())
        return ExecutionState::Closed;
    const Record *record = FindRecord(instance);
    if (!record)
        return ExecutionState::Closed;
    return record->Failure.Code == Error::None && ValidateProvider(*record)
        ? record->Protocol.State() : ExecutionState::Failed;
}

std::vector<RunFrame> Runtime::Take(Instance &instance) {
    if (!ReadyStatus())
        return {};
    Record *record = FindRecord(instance);
    return record ? record->Protocol.Take() : std::vector<RunFrame>{};
}

std::shared_ptr<FrameStore> Runtime::Frames(const Instance &instance) const {
    const Record *record = FindRecord(instance);
    return record ? record->Protocol.Frames() : nullptr;
}

Status Runtime::InstanceFailure(const Instance &instance) const {
    Status ready = ReadyStatus();
    if (!ready)
        return ready;
    const Record *record = FindRecord(instance);
    if (!record)
        return Failure(Error::InvalidState, "Behavior instance has expired.");
    if (record->Failure.Code != Error::None)
        return record->Failure;
    Status provider = ValidateProvider(*record);
    if (!provider)
        return provider;
    const ExecutionFault &fault = record->Protocol.Failure();
    if (!fault)
        return {};
    return ExecutionFailure(fault, record->PrototypeGuid);
}

bool Runtime::ProcessTasks(const CKBehaviorContext *frame) {
    if (!ReadyStatus())
        return false;
    if (m_ProcessingTasks)
        return false;
    FlagScope processing(m_ProcessingTasks);
    bool executed = false;
    m_FrameRecords.assign(m_FrameQueue.begin(), m_FrameQueue.end());
    m_FrameQueue.clear();
    for (std::uint64_t instanceId : m_FrameRecords) {
        auto it = m_Records.find(instanceId);
        if (it == m_Records.end())
            continue;
        it->second.QueuedForFrame = false;
        if (!it->second.Protocol.NeedsFrame())
            continue;
        executed = true;
        (void) Execute(instanceId, nullptr, false, frame);
    }
    m_FrameRecords.clear();
    return executed;
}

void Runtime::ProcessFrame() {
    if (!ReadyStatus())
        return;
    if (m_ProcessingFrame)
        return;
    FlagScope processing(m_ProcessingFrame);
    ++m_Frame;
    SweepRecords();
    const bool lifecycleRan = DrainCloseQueue();
    const bool behaviorRan = ProcessTasks(&m_Context->m_BehaviorContext);
    // Native execution and lifecycle callbacks can delete or replace any CK
    // object. With neither, the records validated above cannot change during
    // this Runtime safe point, so repeating the full CK identity walk adds no
    // information.
    if (lifecycleRan || behaviorRan) {
        SweepRecords();
        DrainCloseQueue();
    }
    AdoptSharedBindings();
    for (PendingDestroy &pending : m_PendingDestroy) {
        if (pending.Frames > 0)
            --pending.Frames;
    }
    DestroyReady(DestroyMode::Ready);
}

void Runtime::ClosePending() {
    if (!ReadyStatus())
        return;
    SweepRecords();
    DrainCloseQueue();
    AdoptSharedBindings();
    DestroyReady(DestroyMode::Ready);
}

RunResult Runtime::Execute(std::uint64_t instanceId,
                           const ExecutionInput *input, bool once,
                           const CKBehaviorContext *frame) {
    Record *record = FindRecord(instanceId);
    CKBehavior *behavior = record ? ResolveBehavior(*record) : nullptr;
    if (!record || !behavior)
        return {Failure(Error::InvalidState, "Behavior instance has expired."),
                RunState::Failed, CKBR_BEHAVIORERROR, {}};
    const CKGUID prototypeGuid = record->PrototypeGuid;
    Status provider = ValidateProvider(*record);
    if (!provider)
        return {std::move(provider), RunState::Failed,
                CKBR_BEHAVIORERROR, {}};
    if (record->GraphResident && !record->OwnerDriven)
        return {Failure(Error::InvalidState,
                        "Graph-resident Building Blocks must be executed by their parent graph.",
                        CK_OK, CKBR_OK, Phase::Execution,
                        prototypeGuid),
                RunState::Failed, CKBR_BEHAVIORERROR, {}};
    NativeAdapter adapter(*this, instanceId, frame);
    ExecutionResult executed = input
        ? (once ? record->Protocol.Call(*input, m_Frame, adapter)
                : record->Protocol.Pulse(*input, m_Frame, adapter))
        : record->Protocol.Step(m_Frame, adapter);

    RunResult result;
    result.Admission = executed.State;
    if (executed.State == AdmissionState::Queued) {
        result.State = RunState::Pending;
    } else if (executed.State == AdmissionState::Failed) {
        result.State = RunState::Failed;
    }

    if (executed.Frame) {
        result.ReturnCode = executed.Frame->ReturnCode;
        result.Detail.BehaviorResult = executed.Frame->ReturnCode;
        result.ActiveOutputs = std::move(executed.Frame->ActiveOutputs);
    }

    if (executed.Fault) {
        result.Detail = ExecutionFailure(executed.Fault, prototypeGuid);
    }

    record = FindRecord(instanceId);
    if (!record)
        return result;

    const ExecutionState state = record->Protocol.State();
    if (executed.State == AdmissionState::Executed) {
        if (state == ExecutionState::Pending)
            result.State = RunState::Pending;
        else if (state == ExecutionState::Failed ||
                 state == ExecutionState::Closing ||
                 state == ExecutionState::Closed)
            result.State = RunState::Failed;
        else
            result.State = RunState::Ready;
    }
    QueueFrame(*record);

    if (record->Expired || ResolveBehavior(*record) != behavior) {
        // CK can announce object deletion reentrantly while native execution
        // is still on the stack. Keep the Record until the next safe point so
        // lifecycle state, owned sources, and callback leases retire through
        // the normal close path instead of being destroyed here.
        record->Expired = true;
        CloseRecord(*record);
    }

    return result;
}

int Runtime::ExecuteNative(CKBehavior *behavior, const CKBehaviorContext *frame) const {
    if (!behavior || !m_Context)
        return CKBR_BEHAVIORERROR;
    Engine::ExecutionScope scope(m_Context, behavior, frame);
    return behavior->Execute(m_Context->m_BehaviorContext.DeltaTime);
}

Runtime::Record *Runtime::FindRecord(const Instance &instance) {
    if (instance.m_Access.lock() != m_Access || !instance.m_Id)
        return nullptr;
    return FindRecord(instance.m_Id);
}

const Runtime::Record *Runtime::FindRecord(const Instance &instance) const {
    if (instance.m_Access.lock() != m_Access || !instance.m_Id)
        return nullptr;
    return FindRecord(instance.m_Id);
}

Runtime::Record *Runtime::FindRecord(std::uint64_t instanceId) {
    auto it = m_Records.find(instanceId);
    return it == m_Records.end() ? nullptr : &it->second;
}

const Runtime::Record *Runtime::FindRecord(std::uint64_t instanceId) const {
    auto it = m_Records.find(instanceId);
    return it == m_Records.end() ? nullptr : &it->second;
}

Runtime::Record *Runtime::FindRecord(CKBehavior *behavior) {
    return const_cast<Record *>(
        static_cast<const Runtime *>(this)->FindRecord(behavior));
}

const Runtime::Record *Runtime::FindRecord(CKBehavior *behavior) const {
    if (!behavior)
        return nullptr;
    for (auto it = m_ConfiguringRecords.rbegin();
         it != m_ConfiguringRecords.rend(); ++it) {
        const Record *record = *it;
        if (record && record->Behavior.Address == behavior &&
            ResolveBehavior(*record) == behavior)
            return record;
    }
    for (const auto &[id, record] : m_Records) {
        (void) id;
        if (record.Behavior.Address == behavior &&
            ResolveBehavior(record) == behavior)
            return &record;
    }
    return nullptr;
}

CKGUID Runtime::PrototypeGuid(CKBehavior *behavior) const {
    const Record *record = FindRecord(behavior);
    return record ? record->PrototypeGuid
                  : (behavior ? behavior->GetPrototypeGuid() : CKGUID());
}

CKBehaviorPrototype *Runtime::PrototypeOf(CKBehavior *behavior) const {
    const Record *record = FindRecord(behavior);
    return record ? (ValidateProvider(*record) ? record->Prototype : nullptr)
                  : (behavior ? behavior->GetPrototype() : nullptr);
}

Runtime::ObjectStamp Runtime::CaptureObject(CKObject *object) const {
    if (!object || !m_Context || object->GetCKContext() != m_Context ||
        object->IsToBeDeleted()) {
        return {};
    }
    const CK_ID id = object->GetID();
    return id != 0 && CKGetObject(m_Context, id) == object
        ? ObjectStamp{id, object} : ObjectStamp{};
}

CKObject *Runtime::ResolveObject(ObjectStamp object) const {
    if (!m_Context || object.Id == 0 || !object.Address)
        return nullptr;
    CKObject *current = CKGetObject(m_Context, object.Id);
    return current == object.Address && !current->IsToBeDeleted() ? current : nullptr;
}

CKBehavior *Runtime::ResolveBehavior(const Record &record) const {
    CKObject *object = ResolveObject(record.Behavior);
    return object && CKIsChildClassOf(object, CKCID_BEHAVIOR)
        ? static_cast<CKBehavior *>(object) : nullptr;
}

void Runtime::RequestRelease(std::uint64_t instanceId) {
    // Off the game thread the Record stays until ResetWorld or Close drains
    // it on the game thread.
    if (instanceId && m_Thread == std::this_thread::get_id())
        Release(instanceId);
}

void Runtime::QueueFrame(Record &record) {
    if (!record.Protocol.NeedsFrame() || record.QueuedForFrame)
        return;
    record.QueuedForFrame = true;
    m_FrameQueue.push_back(record.Id);
}

void Runtime::Release(std::uint64_t instanceId) {
    auto it = m_Records.find(instanceId);
    if (it == m_Records.end())
        return;
    CloseRecord(it->second);
}

void Runtime::QueueDestroy(Record &record) {
    PendingDestroy pending;
    pending.Behavior = record.Behavior;
    pending.Parent = record.Parent;
    pending.Sources = std::move(record.OwnedSources);
    pending.KeepAlive = std::move(record.KeepAlive);
    pending.Frames = 0;
    pending.DestroyBehavior = true;
    pending.GraphResident = record.NativeLifecycle.Ledger().Placed;
    m_PendingDestroy.push_back(std::move(pending));
}

void Runtime::CloseRecord(Record &record, ExecutionFault reason,
                          bool reset) noexcept {
    record.Protocol.RequestClose(std::move(reason));
    record.NativeLifecycle.RequestClose(reset);
    CloseCallbacks(record);
}

void Runtime::CloseCallbacks(Record &record) noexcept {
    for (const std::shared_ptr<CallbackResource> &resource : record.KeepAlive) {
        if (resource)
            resource->CloseAdmission();
    }
}

Status Runtime::DrainRecord(Record &record, bool &closed) {
    closed = false;
    NativeLifecycleAdapter adapter(*this, record, nullptr, nullptr,
                                   nullptr, nullptr);
    if (!record.NativeLifecycle.Drain(adapter))
        return {};
    closed = true;
    record.Protocol.MarkClosed();
    return record.NativeLifecycle.Failure()
        ? LifecycleStatus(adapter, record) : Status{};
}

bool Runtime::DrainCloseQueue(bool force) {
    bool lifecycleRan = false;
    // A Block callback run by DrainRecord may open another Record, and the
    // insertion can rehash m_Records, so walk a copy of the ids instead of
    // live iterators.
    std::vector<std::uint64_t> closing;
    for (const auto &[instanceId, record] : m_Records) {
        if (record.NativeLifecycle.CloseRequested())
            closing.push_back(instanceId);
    }
    for (const std::uint64_t instanceId : closing) {
        const auto it = m_Records.find(instanceId);
        if (it == m_Records.end())
            continue;
        Record &record = it->second;
        if (!record.NativeLifecycle.CloseRequested() ||
            record.Protocol.State() == ExecutionState::Running ||
            record.NativeLifecycle.State() == LifecycleState::Configuring ||
            record.NativeLifecycle.State() == LifecycleState::Closing) {
            continue;
        }
        lifecycleRan = true;
        bool closed = false;
        (void) DrainRecord(record, closed);
        if (closed)
            m_Records.erase(instanceId);
    }
    if (force)
        DestroyReady(DestroyMode::Reset);
    return lifecycleRan;
}

void Runtime::QueueSourceDestroy(ObjectStamp source, int frames) {
    if (source.Id == 0)
        return;
    PendingDestroy pending;
    pending.Sources.push_back(source);
    pending.Frames = frames;
    m_PendingDestroy.push_back(std::move(pending));
}

void Runtime::AdoptSharedBindings() {
    if (!m_SharedBindings || m_SharedBindings->Pending.empty())
        return;
    m_PendingDestroy.splice(m_PendingDestroy.end(), m_SharedBindings->Pending);
}

void Runtime::Close() {
    if (!m_Context || m_Thread != std::this_thread::get_id())
        return;
    for (auto &[instanceId, record] : m_Records) {
        CloseRecord(record);
    }
    DrainCloseQueue();
    DestroyReady(DestroyMode::Close);
}

void Runtime::DestroyReady(DestroyMode mode) {
    const bool requestedForce = mode == DestroyMode::Reset;
    if (m_Destroying) {
        m_ForceDestroyPending = m_ForceDestroyPending || requestedForce;
        return;
    }
    m_Destroying = true;
    const bool force = requestedForce || std::exchange(m_ForceDestroyPending, false);
    const bool closing = mode == DestroyMode::Close;
    // Entries retained by this pass are collected separately and appended
    // once the walk is over. Appending to m_PendingDestroy while walking it
    // would revisit them in the same pass, and in force mode nothing changes
    // between visits: a callback still on the stack keeps RetireAtSafePoint
    // false, so the walk would never terminate.
    std::list<PendingDestroy> deferred;
    auto it = m_PendingDestroy.begin();
    while (it != m_PendingDestroy.end()) {
        if (!force && !closing && it->Frames > 0) {
            ++it;
            continue;
        }
        auto resolveBehavior = [&]() -> CKBehavior * {
            CKObject *object = ResolveObject(it->Behavior);
            return object && CKIsChildClassOf(object, CKCID_BEHAVIOR)
                ? static_cast<CKBehavior *>(object) : nullptr;
        };
        CKBehavior *behavior = resolveBehavior();
        if (behavior && it->DestroyBehavior)
            m_SharedBindings->Sources.Remove(behavior);
        behavior = resolveBehavior();

        PendingDestroy retained;
        retained.Frames = 1;
        if (!force) {
            for (auto source = it->Sources.begin(); source != it->Sources.end();) {
                CKObject *object = ResolveObject(*source);
                auto *parameter = object && CKIsChildClassOf(object, CKCID_PARAMETER)
                    ? static_cast<CKParameter *>(object) : nullptr;
                if (parameter &&
                    m_SharedBindings->Sources.Count(parameter) != 0) {
                    retained.Sources.push_back(*source);
                    source = it->Sources.erase(source);
                } else {
                    ++source;
                }
            }
        }

        std::vector<ObjectStamp> sources = std::move(it->Sources);
        it->Sources.clear();
        if (it->DestroyBehavior) {
            behavior = resolveBehavior();
            if (behavior && it->GraphResident) {
                CKObject *parentObject = ResolveObject(it->Parent);
                if (parentObject && CKIsChildClassOf(parentObject, CKCID_BEHAVIOR)) {
                    auto *parent = static_cast<CKBehavior *>(parentObject);
                    Engine::DestroyConnectedLinks(m_Context, parent, behavior);
                    parent->RemoveSubBehavior(behavior);
                }
            }
            behavior = resolveBehavior();
            if (behavior) {
                behavior->SetOwner(nullptr, FALSE);
                m_Context->DestroyObject(behavior);
            }
        }
        for (ObjectStamp source : sources) {
            if (CKObject *object = ResolveObject(source)) {
                if (CKIsChildClassOf(object, CKCID_PARAMETER))
                    m_SharedBindings->Sources.Remove(
                        static_cast<CKParameter *>(object));
                m_Context->DestroyObject(object);
            }
        }
        for (std::shared_ptr<CallbackResource> &resource : it->KeepAlive) {
            if (resource && !resource->RetireAtSafePoint())
                retained.KeepAlive.push_back(std::move(resource));
        }
        it = m_PendingDestroy.erase(it);
        if (!retained.Sources.empty() || !retained.KeepAlive.empty()) {
            if (closing && m_SharedBindings)
                m_SharedBindings->Pending.push_back(std::move(retained));
            else
                deferred.push_back(std::move(retained));
        }
    }
    m_PendingDestroy.splice(m_PendingDestroy.end(), deferred);
    m_Destroying = false;
    if (m_ForceDestroyPending) {
        AdoptSharedBindings();
        DestroyReady(DestroyMode::Reset);
    }
}

void Runtime::ObjectsToBeDeleted(const CK_ID *ids, int count) {
    if (!ids || count <= 0)
        return;
    if (!ReadyStatus())
        return;
    AdoptSharedBindings();
    m_SharedBindings->Sources.Remove(ids, count);
    for (PendingDestroy &pending : m_PendingDestroy) {
        if (ContainsId(ids, count, pending.Behavior.Id)) {
            pending.Behavior = {};
            pending.GraphResident = false;
        }
        pending.Sources.erase(
            std::remove_if(pending.Sources.begin(), pending.Sources.end(),
                           [&](ObjectStamp source) { return ContainsId(ids, count, source.Id); }),
            pending.Sources.end());
    }
    for (auto it = m_Records.begin(); it != m_Records.end();) {
        const bool deleting = ContainsId(ids, count, it->second.Behavior.Id) ||
                              ContainsId(ids, count, it->second.Owner.Id) ||
                              ContainsId(ids, count, it->second.Parent.Id);
        if (!deleting) {
            it->second.OwnedSources.erase(
                std::remove_if(it->second.OwnedSources.begin(), it->second.OwnedSources.end(),
                               [&](ObjectStamp source) { return ContainsId(ids, count, source.Id); }),
                it->second.OwnedSources.end());
            ++it;
            continue;
        }
        it->second.Expired = true;
        CloseRecord(it->second, {
            ExecutionError::Cancelled, CKBR_BEHAVIORERROR,
            "Behavior object, owner, or parent graph was deleted."});
        ++it;
    }
}

void Runtime::ResetWorld() {
    if (!m_Context || m_Thread != std::this_thread::get_id())
        return;
    AdoptSharedBindings();
    for (auto &[instanceId, record] : m_Records) {
        CloseRecord(record, {
            ExecutionError::Cancelled, CKBR_BEHAVIORERROR,
            "World reset cancelled behavior execution."}, true);
    }
    DrainCloseQueue(true);
}

Status Runtime::Close(CKBehavior *behavior) {
    Status ready = ReadyStatus();
    if (!ready)
        return ready;
    if (!behavior)
        return Failure(Error::InvalidState,
                       "Cannot close a null graph-resident Building Block.");

    for (auto it = m_ConfiguringRecords.rbegin();
         it != m_ConfiguringRecords.rend(); ++it) {
        Record *record = *it;
        if (!record || ResolveBehavior(*record) != behavior)
            continue;
        CloseRecord(*record);
        return {};
    }

    for (auto &[instanceId, record] : m_Records) {
        if (ResolveBehavior(record) != behavior)
            continue;
        if (!record.GraphResident) {
            return Failure(
                Error::InvalidState,
                "Runtime::Close only accepts Runtime-owned graph nodes.");
        }
        CloseRecord(record);
        if (record.Protocol.State() == ExecutionState::Running ||
            record.NativeLifecycle.State() == LifecycleState::Configuring ||
            record.NativeLifecycle.State() == LifecycleState::Closing) {
            return {};
        }
        const std::uint64_t recordId = record.Id;
        bool closed = false;
        Status status = DrainRecord(record, closed);
        if (closed)
            m_Records.erase(recordId);
        DrainCloseQueue();
        DestroyReady(DestroyMode::Ready);
        return status;
    }
    return Failure(Error::InvalidState,
                   "Building Block is not owned by this Behavior Runtime.");
}

} // namespace BML::Behavior::Internal
