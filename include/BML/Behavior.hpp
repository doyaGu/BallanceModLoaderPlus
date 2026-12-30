#pragma once

#include <BML/BehaviorEdit.hpp>
class IMod;

namespace BML {
class BehaviorService;
class Context {
    BML_ModContextHandle token = 0;

    static auto Api() noexcept {
        return Detail::Bind<BML_BehaviorContextInterface>(BML_BEHAVIOR_CONTEXT_ID,
                                                           BML_BEHAVIOR_CONTEXT_MAJOR);
    }

public:
    Context() = default;
    explicit Context(IMod *mod) noexcept {
        if (const auto *api = Api(); api && mod)
            api->Acquire(reinterpret_cast<uintptr_t>(mod), &token);
    }
    explicit Context(BML_ModContextHandle owner) noexcept : token(owner) {}
    BML_ModContextHandle Handle() const noexcept { return token; }
    BehaviorService Behavior() const noexcept;
    Result<BML_ObjectRef> Reference(uint32_t id) const {
        BML_ObjectRef ref{};
        const auto *api = Api();
        int rc = api ? api->Reference(token, id, &ref) : BML_ERROR_NOT_FOUND;
        return rc ? Result<BML_ObjectRef>::Failure(rc) : Result<BML_ObjectRef>::Success(ref);
    }
    Result<uint32_t> Resolve(BML_ObjectRef ref) const {
        uint32_t id{};
        const auto *api = Api();
        int rc = api ? api->Resolve(token, ref, &id) : BML_ERROR_NOT_FOUND;
        return rc ? Result<uint32_t>::Failure(rc) : Result<uint32_t>::Success(id);
    }
};

namespace BehaviorDetail {
template <class Source, class Fn> struct Observer;
}
namespace Events {
class Handle {
    template <class, class> friend struct BehaviorDetail::Observer;
    struct State {
        const BML_BehaviorInterface *table;
        BML_ModContextHandle context;
        BML_Subscription id;
    };
    std::weak_ptr<State> ticket;

public:
    bool IsValid() const noexcept { return NativeHandle() != 0; }
    BML_Subscription NativeHandle() const noexcept {
        auto state = ticket.lock();
        return state ? state->id : 0;
    }
    Result<void> Cancel() noexcept {
        auto state = ticket.lock();
        if (!state || !state->id)
            return Result<void>::Failure(BML_ERROR_INVALID_HANDLE);
        int rc = state->table->Unsubscribe(state->context, state->id);
        if (!rc || rc == BML_ERROR_INVALID_HANDLE)
            state->id = 0;
        return Detail::ToResult(rc);
    }
};
} // namespace Events

namespace BehaviorDetail {
struct OutputNotice {
    Id source;
    Id outputs;
};

template <class Source, class Fn> struct Observer {
    const Table *table;
    Fn invoke;
    Events::Handle ticket;
    std::shared_ptr<Events::Handle::State> state;

    static int BML_CDECL Notify(void *data, BML_ModContextHandle ctx, Id source, Id value,
                                BML_Subscription id) noexcept {
        auto *self = static_cast<Observer *>(data);
        if (!self || !id || self->state->context != ctx)
            return BML_ERROR_INVALID_HANDLE;
        // Start may deliver its first output before returning the subscription.
        self->state->id = id;
        return Detail::Guard([&] {
            self->Deliver(Context(ctx), {source, value});
            return BML_OK;
        });
    }

    static void BML_CDECL Release(void *data) noexcept { delete static_cast<Observer *>(data); }

    void Deliver(const Context &ctx, const OutputNotice &notice) {
        const Outputs snapshot(Handle::Borrow(table, ctx.Handle(), notice.outputs));
        if constexpr (std::invocable<Fn &, const Outputs &>) {
            std::invoke(invoke, snapshot);
        } else {
            const Source self(Handle::Borrow(table, ctx.Handle(), notice.source,
                                             ctx.Handle()));
            if constexpr (std::invocable<Fn &, const Source &, const Outputs &, Events::Handle>)
                std::invoke(invoke, self, snapshot, Events::Handle(ticket));
            else
                std::invoke(invoke, self, snapshot);
        }
    }

    template <class F, class Install>
    static int Register(const Table *table, BML_ModContextHandle ctx, uint64_t generation, F &&fn,
                        Events::Handle *out, Install install) {
        if constexpr (requires { static_cast<bool>(fn); })
            if (!static_cast<bool>(fn))
                return BML_ERROR_INVALID_PARAMETER;
        using State = Events::Handle::State;
        auto state = std::make_shared<State>(State{table, ctx, 0});
        Events::Handle ticket;
        ticket.ticket = state;
        auto observer = std::unique_ptr<Observer>(new Observer{table, std::forward<F>(fn), ticket, state});
        BML_BehaviorSubscription sub{sizeof sub, Notify, observer.get(), Release};
        BML_Subscription id{};
        int rc = install(&sub, &id);
        if (!rc) {
            observer.release();
            state->id = id;
            if (out)
                *out = ticket;
        }
        return rc;
    }
};

template <class Source, class Fn> Result<Events::Handle> Subscribe(const Handle &h, Fn &&fn) {
    using R = Result<Events::Handle>;
    if (h.status)
        return R::Failure(h.status);
    Events::Handle sub;
    int rc = Detail::Guard([&] {
        return Observer<Source, std::decay_t<Fn>>::Register(
            h.table, h.ctx, h.generation, std::forward<Fn>(fn), &sub,
            [&](auto *s, auto *id) { return h.table->OnOutput(h.ctx, h.id, s, id); });
    });
    return rc ? R::Failure(rc) : R::Success(std::move(sub));
}
} // namespace BehaviorDetail

enum class TaskState : uint32_t {
    Running = BML_BEHAVIOR_RUNNING,
    Succeeded = BML_BEHAVIOR_SUCCEEDED,
    Failed = BML_BEHAVIOR_FAILED,
    Cancelled = BML_BEHAVIOR_CANCELLED
};

class Task {
    friend class BehaviorService;
    template <class, class> friend struct BehaviorDetail::Observer;

protected:
    BehaviorDetail::Handle handle;

    explicit Task(BehaviorDetail::Handle h) : handle(std::move(h)) {}

    BehaviorDetail::Handle Final() const {
        BehaviorDetail::Id id{};
        int rc = handle.status;
        if (!rc)
            rc = handle.table->TaskResult(handle.ctx, handle.id, &id);
        return {handle.table, handle.ctx, id, rc};
    }

public:
    Task() = default;

    TaskState State() const {
        uint32_t s{};
        if (handle.status || handle.table->TaskState(handle.ctx, handle.id, &s))
            return TaskState::Failed;
        return static_cast<TaskState>(s);
    }

    bool IsFinished() const { return State() != TaskState::Running; }

    Result<Outputs> GetResult() const {
        auto result = Final();
        if (result.status)
            return Result<Outputs>::Failure(result.status);
        return Result<Outputs>::Success(Outputs(std::move(result)));
    }

    Result<void> Cancel() const {
        return Detail::ToResult(handle.status ? handle.status
                                              : handle.table->CancelTask(handle.ctx, handle.id));
    }

    template <class Fn> Result<Events::Handle> OnOutput(Fn &&fn) const {
        return BehaviorDetail::Subscribe<Task>(handle, std::forward<Fn>(fn));
    }
};

namespace BehaviorDetail {
// Custom C++ aggregate results stay in the consuming module. The host still
// decides when to run the extractor and when a result is available.
template <class T>
constexpr bool LocalResult =
    !(std::is_void_v<T> || std::is_same_v<T, float> || std::is_same_v<T, int32_t> ||
      std::is_same_v<T, bool> || std::is_same_v<T, BML_ObjectRef> || std::is_same_v<T, BML_Vec3> ||
      std::is_same_v<T, std::string>);

struct Empty {};
template <class T>
using LocalValue = std::conditional_t<LocalResult<T>, std::shared_ptr<std::optional<T>>, Empty>;

template <class T> struct Extraction {
    const Table *table;
    std::function<Result<T>(const Outputs &)> fn;
    LocalValue<T> saved;

    static int BML_CDECL Extract(void *data, BML_ModContextHandle ctx, Id id, BML_BehaviorEmit emit,
                                 void *sink) noexcept {
        auto &e = *static_cast<Extraction *>(data);
        return Detail::Guard([&]() -> int {
            const Outputs outputs(Handle::Borrow(e.table, ctx, id));
            auto result = e.fn(outputs);
            if (!result)
                return result.Code();
            if constexpr (LocalResult<T>)
                e.saved->emplace(std::move(result).Value());
            else if constexpr (!std::is_void_v<T>)
                return WithValue(*result,
                                 [&](const BML_BehaviorValue &v) { return emit(sink, &v); });
            return BML_OK;
        });
    }

    static void BML_CDECL Destroy(void *data) noexcept { delete static_cast<Extraction *>(data); }
};
} // namespace BehaviorDetail

template <class T> class TypedTask : public Task {
    friend class BehaviorService;
    BehaviorDetail::LocalValue<T> saved;

public:
    Result<T> GetResult() const {
        auto result = Final();
        if (result.status)
            return Result<T>::Failure(result.status);
        if constexpr (std::is_void_v<T>)
            return Result<void>::Success();
        else if constexpr (BehaviorDetail::LocalResult<T>) {
            if (!saved || !*saved)
                return Result<T>::Failure(BML_ERROR_INVALID_HANDLE);
            return Result<T>::Success(**saved);
        } else
            return BehaviorDetail::ReadValue<T>(result);
    }
};

namespace BehaviorDetail {
class InstanceControl;

template <uint32_t Kind> class Port {
    friend class InstanceControl;
    Handle handle;

    explicit Port(Handle h) : handle(std::move(h)) {}

public:
    Port() = default;

    bool IsValid() const { return Check(handle) == BML_OK; }

    BML::Error Error() const { return {Check(handle), {}}; }

    bool IsActive() const
        requires(Kind == BML_BEHAVIOR_IN)
    {
        return Active(handle);
    }

    template <class T>
    Result<T> Get(Guid type = Type<T>()) const
        requires(Kind == BML_BEHAVIOR_PIN || Kind == BML_BEHAVIOR_POUT ||
                 Kind == BML_BEHAVIOR_LOCAL)
    {
        return ReadValue<T>(handle, type);
    }

    Result<BML_ObjectRef> Get() const
        requires(Kind == BML_BEHAVIOR_TARGET)
    {
        return ReadValue<BML_ObjectRef>(handle);
    }

    template <class T>
    Result<void> Set(const T &value) const
        requires(Kind == BML_BEHAVIOR_PIN || Kind == BML_BEHAVIOR_LOCAL)
    {
        return Write(handle, value);
    }

    Result<void> Set(BML_ObjectRef value) const
        requires(Kind == BML_BEHAVIOR_TARGET)
    {
        return Write(handle, value);
    }
};
} // namespace BehaviorDetail

using SignalRef = BehaviorDetail::Port<BML_BEHAVIOR_IN>;
using InputRef = BehaviorDetail::Port<BML_BEHAVIOR_PIN>;
using OutputRef = BehaviorDetail::Port<BML_BEHAVIOR_POUT>;
using LocalRef = BehaviorDetail::Port<BML_BEHAVIOR_LOCAL>;
using TargetRef = BehaviorDetail::Port<BML_BEHAVIOR_TARGET>;
class InstanceRef;

namespace BehaviorDetail {
class InstanceControl {
protected:
    Handle handle;
    InstanceControl() = default;

    explicit InstanceControl(Handle h) : handle(std::move(h)) {}

private:
    template <class P> P Lookup(uint32_t kind, const Key &key) const {
        return P(LookupPort(handle, kind, key));
    }

public:
    bool IsValid() const { return Check(handle) == BML_OK; }

    Result<void> Activate(Key k = 0) const {
        return BehaviorDetail::Activate(handle, k, Activation::Default);
    }

    SignalRef In(Key key) const { return Lookup<SignalRef>(BML_BEHAVIOR_IN, key); }

    SignalRef Out(Key key) const { return Lookup<SignalRef>(BML_BEHAVIOR_OUT, key); }

    InputRef Pin(Key key) const { return Lookup<InputRef>(BML_BEHAVIOR_PIN, key); }

    OutputRef Pout(Key key) const { return Lookup<OutputRef>(BML_BEHAVIOR_POUT, key); }

    LocalRef Local(Key key) const { return Lookup<LocalRef>(BML_BEHAVIOR_LOCAL, key); }

    TargetRef Target() const { return Lookup<TargetRef>(BML_BEHAVIOR_TARGET, 0); }

    template <class Fn> Result<Events::Handle> OnOutput(Fn &&fn) const {
        return Subscribe<InstanceRef>(handle, std::forward<Fn>(fn));
    }

    Result<void> Close() const {
        return Detail::ToResult(handle.status ? handle.status
                                              : handle.table->CloseInstance(handle.ctx, handle.id));
    }
};
} // namespace BehaviorDetail

class Instance final : public BehaviorDetail::InstanceControl {
    friend class BehaviorService;
    friend class InstanceRef;
    using InstanceControl::InstanceControl;

public:
    Instance() = default;
    InstanceRef Ref() const;
};

class InstanceRef final : public BehaviorDetail::InstanceControl {
    friend class Instance;
    template <class, class> friend struct BehaviorDetail::Observer;
    using InstanceControl::InstanceControl;

public:
    InstanceRef() = default;

    Result<Instance> Lock() const {
        int rc = handle.status;
        BehaviorDetail::Id id{};
        if (!rc)
            rc = handle.table->LockInstance(handle.ctx, handle.id, &id);
        if (rc)
            return Result<Instance>::Failure(rc);
        return Result<Instance>::Success(
            Instance(BehaviorDetail::Handle(handle.table, handle.ctx, id, rc, handle.generation)));
    }
};

inline InstanceRef Instance::Ref() const {
    int rc = handle.status;
    BehaviorDetail::Id id{};
    if (!rc)
        rc = handle.table->InstanceRef(handle.ctx, handle.id, &id);
    return InstanceRef(BehaviorDetail::Handle(handle.table, handle.ctx, id, rc, handle.generation));
}

class BehaviorService {
    BML_ModContextHandle ctx;
    uint64_t generation;
    std::optional<BML_ObjectRef> owner;

    BML_BehaviorRequest Request(const Behavior &b) const {
        BML_BehaviorRequest req{};
        req.StructSize = sizeof req;
        req.Description = b.handle.id;
        req.HasOwner = owner.has_value();
        req.Owner = owner.value_or(BML_ObjectRef{});
        return req;
    }

public:
    explicit BehaviorService(const Context &context)
        : ctx(context.Handle()), generation(context.Handle()) {}

    BehaviorService WithOwner(BML_ObjectRef obj) const {
        auto copy = *this;
        copy.owner = obj;
        return copy;
    }

    Result<GraphSnapshot> Inspect(BML_ObjectRef script, View view = View::Logical) const {
        auto *api = BehaviorDetail::Api();
        BehaviorDetail::Id snapshot{};
        int rc = api ? api->Inspect(ctx, script, static_cast<uint32_t>(view), &snapshot)
                     : BML_ERROR_UNAVAILABLE;
        return BehaviorDetail::Tokens::Take<GraphSnapshot>(
            BehaviorDetail::Handle(api, ctx, snapshot, rc));
    }

    [[nodiscard]] Result<Patch> Commit(Edit &edit, std::string_view name = {}) const {
        return Commit({edit}, name);
    }

    [[nodiscard]] Result<Patch> Commit(std::initializer_list<Edit> edits,
                                       std::string_view name = {}) const {
        return Commit(std::span<const Edit>(edits), name);
    }

    Result<Patch> Commit(std::span<const Edit> edits, std::string_view name = {}) const {
        auto *api = BehaviorDetail::Api();
        if (!api)
            return Result<Patch>::Failure(BML_ERROR_UNAVAILABLE);
        if (!Detail::IsText(name))
            return Result<Patch>::Failure(BML_ERROR_INVALID_PARAMETER);
        BehaviorDetail::Id patch{};
        int rc = Edit::Apply(ctx, edits, [&](auto ids, size_t count) {
            return api->Commit(ctx, ids, count, std::string(name).c_str(), &patch);
        });
        if (rc)
            return Result<Patch>::Failure(rc);
        return Result<Patch>::Success(Patch(BehaviorDetail::Handle(api, ctx, patch, rc)));
    }

    Result<void> Validate(const Behavior &b) const {
        auto req = Request(b);
        return Detail::ToResult(b.handle.status ? b.handle.status
                                                : b.handle.table->Validate(ctx, &req));
    }

    Result<Outputs> Call(const Behavior &b) const {
        auto req = Request(b);
        auto *api = b.handle.table;
        BML_BehaviorHandle id{};
        int rc = b.handle.status ? b.handle.status : api->Call(ctx, &req, &id);
        if (rc)
            return Result<Outputs>::Failure(rc);
        return Result<Outputs>::Success(Outputs(BehaviorDetail::Handle(api, ctx, id, rc)));
    }

    template <class T> Result<T> Call(const TypedBehavior<T> &b) const {
        auto outputs = Call(static_cast<const Behavior &>(b));
        if (!outputs)
            return Result<T>::Failure(outputs.Code());
        try {
            return b.extract(*outputs);
        } catch (const std::bad_alloc &) {
            return Result<T>::Failure(BML_ERROR_OUT_OF_MEMORY);
        } catch (...) {
            return Result<T>::Failure(BML_ERROR_FAIL);
        }
    }

    [[nodiscard]] Result<Script> CreateScript(const Graph &graph, int priority = 0) const {
        auto req = Request(graph);
        const auto &h = static_cast<const Behavior &>(graph).handle;
        BehaviorDetail::Id id{};
        int rc = h.status ? h.status : h.table->CreateScript(ctx, &req, priority, &id);
        if (rc)
            return Result<Script>::Failure(rc);
        return Result<Script>::Success(
            Script(BehaviorDetail::Handle(h.table, ctx, id, rc, generation)));
    }

    Result<Instance> Spawn(const Behavior &b) const {
        auto req = Request(b);
        auto api = b.handle.table;
        BehaviorDetail::Id id{};
        int rc = b.handle.status ? b.handle.status : api->Spawn(ctx, &req, &id);
        if (rc)
            return Result<Instance>::Failure(rc);
        return Result<Instance>::Success(
            Instance(BehaviorDetail::Handle(api, ctx, id, rc, generation)));
    }

    template <class B, class Fn = std::nullptr_t> auto Start(const B &b, Fn &&fn = nullptr) const {
        return Launch(b, std::forward<Fn>(fn), nullptr);
    }

    template <class B, class Fn> auto Start(const B &b, Fn &&fn, Events::Handle &initial) const {
        return Launch(b, std::forward<Fn>(fn), &initial);
    }

private:
    template <class B, class Fn> auto Launch(const B &b, Fn &&fn, Events::Handle *initial) const {
        using Run = typename B::Run;
        using ResultType = Result<Run>;
        if (b.handle.status)
            return ResultType::Failure(b.handle.status);
        auto *api = b.handle.table;
        auto req = Request(b);
        BehaviorDetail::Id id{};
        Run task;
        auto start = [&](auto &&afterStart) {
            auto callStart = [&](const BML_BehaviorSubscription *sub, BML_Subscription *token) {
                int error = api->Start(ctx, &req, sub, &id, token);
                if (!error)
                    afterStart();
                return error;
            };
            if constexpr (std::is_same_v<std::decay_t<Fn>, std::nullptr_t>)
                return callStart(nullptr, nullptr);
            else
                return BehaviorDetail::Observer<Task, std::decay_t<Fn>>::Register(
                    api, ctx, generation, std::forward<Fn>(fn), initial, callStart);
        };
        int rc = Detail::Guard([&]() -> int {
            if constexpr (std::same_as<Run, Task>)
                return start([] {});
            else {
                using T = typename B::ResultValue;
                using Adapter = BehaviorDetail::Extraction<T>;
                if constexpr (BehaviorDetail::LocalResult<T>)
                    task.saved = std::make_shared<std::optional<T>>();
                auto extractor = std::unique_ptr<Adapter>(new Adapter{api, b.extract, task.saved});
                req.Extract = Adapter::Extract;
                req.UserData = extractor.get();
                req.Release = Adapter::Destroy;
                return start([&] { extractor.release(); });
            }
        });
        if (rc)
            return ResultType::Failure(rc);
        task.handle = BehaviorDetail::Handle(api, ctx, id, rc, generation);
        return ResultType::Success(std::move(task));
    }
};

inline BehaviorService Context::Behavior() const noexcept {
    return BehaviorService(*this);
}
} // namespace BML
