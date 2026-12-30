// Main-thread execution. Only queued work is revisited each frame. Task observation
// and all live instance/port references are kept outside the CK allocation.
using Subscription = BML_BehaviorSubscription;

void ReleaseCallback(BML_ReleaseFn release, void *data) noexcept {
    if (release)
        Runtime::Guard([&] {
            release(data);
            return BML_OK;
        });
}

struct Observer {
    Subscription sub{};

    ~Observer() { ReleaseCallback(sub.Release, sub.UserData); }
};

struct Execution : Prepared {
    Id id{};
    Task task;
    Request extractor{};
    std::map<BML_Subscription, std::shared_ptr<Observer>> observers;
    std::set<int> inputs;
    std::vector<bool> fired;
    bool executing = false, closed = false;
    int failure = BML_OK;

    using Prepared::Prepared;

    ~Execution() { ReleaseCallback(extractor.Release, extractor.UserData); }

    bool Busy() const { return executing || !inputs.empty() || block.pending; }
};

using Run = std::shared_ptr<Execution>;
std::map<Id, Run> running;
std::set<Id> ready;
BML_Subscription nextSubscription = 0;

Run FindRun(ContextId ctx, Id id) {
    auto it = running.find(id);
    if (it == running.end() || it->second->block.owner != ctx)
        return {};
    return it->second;
}

// Erase admission before any Release, CK detach or delete can reenter the service.
void Finish(Run run, int error) {
    if (!running.erase(run->id))
        return;
    ready.erase(run->id);
    run->closed = true;
    if (auto &task = run->task) {
        task->error = error;
        task->state = error == BML_OK                       ? BML_BEHAVIOR_SUCCEEDED
                      : run->failure == BML_ERROR_CANCELLED ? BML_BEHAVIOR_CANCELLED
                                                            : BML_BEHAVIOR_FAILED;
        Drop(run->block.owner, run->id); // the Mod's execution reference, not the caller's
    }
    run->observers.clear();
    auto callback = std::exchange(run->extractor, Request{});
    ReleaseCallback(callback.Release, callback.UserData);
}

void Stop(Run run, int error = BML_ERROR_CANCELLED) {
    if (!run || run->closed)
        return;
    run->closed = true;
    run->failure = error;
    if (!run->executing)
        Finish(run, error);
}

void CloseLastOwner(Id id) {
    if (auto it = running.find(id); it != running.end())
        Stop(it->second);
}

void RetireExecutions(ContextId ctx) {
    Id previous = 0;
    for (;;) {
        auto it = running.upper_bound(previous);
        if (it == running.end())
            break;
        previous = it->first;
        if (!ctx || ctx == it->second->block.owner)
            Stop(it->second);
    }
}

void StopInputs(Execution &run) {
    ready.erase(run.id);
    run.inputs.clear();
    auto &b = run.block;
    b.pending = false;
    for (auto &edge : run.routes)
        edge.remaining = 0;
    for (auto *leaf : run.leaves) {
        leaf->block.pending = false;
        if (leaf->block.Valid()) {
            auto *node = leaf->block.bb;
            node->Activate(FALSE, FALSE);
            for (int i = 0; i < node->GetInputCount(); ++i)
                node->ActivateInput(i, FALSE);
        }
    }
    if (!b.Valid())
        return;
    b.bb->Activate(FALSE, FALSE);
    for (int i = 0; i < b.bb->GetInputCount(); ++i)
        b.bb->ActivateInput(i, FALSE);
}

// CK exposes no generic way to rebind opaque per-target state. Never clear a
// prototype's private storage behind its back, or reuse it with another target.
bool HasOpaqueState(const Block &block) {
    for (int i = 0; i < block.bb->GetLocalParameterCount(); ++i) {
        auto *local = block.bb->GetLocalParameter(i);
        if (!local || local->GetGUID() != CKPGUID_POINTER)
            continue;
        auto *data = static_cast<const unsigned char *>(local->GetReadDataPtr());
        if (!data || local->GetDataSize() <= 0 ||
            std::any_of(data, data + local->GetDataSize(), [](unsigned char c) { return c != 0; }))
            return true;
    }
    return false;
}

// The original Owner is immutable even if it was inferred from the first Target.
int CheckLifetime(ModContext &host, const Run &run) {
    if (run->closed)
        return BML_ERROR_INVALID_HANDLE;
    if (!Null(run->owner) && !Resolve(host, run->owner)) {
        Stop(run, BML_ERROR_INVALID_OWNER);
        return BML_ERROR_INVALID_OWNER;
    }
    if (!run->block.Valid()) {
        Stop(run, BML_ERROR_OBJECT_INVALID);
        return BML_ERROR_OBJECT_INVALID;
    }
    if (!Null(run->target) && !Resolve(host, run->target)) {
        if (run->task || HasOpaqueState(run->block))
            Stop(run, BML_ERROR_INVALID_TARGET);
        else if (!run->executing)
            StopInputs(*run);
        return BML_ERROR_INVALID_TARGET;
    }
    return BML_OK;
}

bool StillLive(ContextId ctx, Id id) {
    Id root{};
    {
        std::lock_guard lock(mutex);
        auto it = items.find(id);
        if (it == items.end() || it->second.owner != ctx)
            return false;
        if (auto *symbol = std::get_if<Symbol>(&it->second.data)) {
            if (LiveSymbol(id, ctx))
                return true;
            auto g = symbol->edit.lock();
            return ctx && g && g->sealed &&
                   (symbol->role == Role::Link || !symbol->address.node ||
                    symbol->revision == g->revisions[symbol->address.node - 1]);
        }
        if (auto *r = std::get_if<Live>(&it->second.data))
            return Current(*r);
        if (std::holds_alternative<ScriptToken>(it->second.data))
            return ScriptRoot(ctx, id) != nullptr;
        if (std::holds_alternative<PatchData>(it->second.data))
            return OpenPatch(id);
        auto *ref = std::get_if<Endpoint>(&it->second.data);
        if (!ref)
            return true;
        root = ref->instance ? ref->instance : id;
    }
    auto run = FindRun(ctx, root);
    if (!run)
        return false;
    ModContextLease host;
    if (!host)
        return false;
    CheckLifetime(*host, run);
    return !run->closed;
}

int FindInstance(ModContext &host, ContextId ctx, Id id, Run &run, Endpoint *port = nullptr) {
    Endpoint ref;
    if (int rc = Visit<Endpoint>(ctx, id, [&](const Endpoint &item) {
            ref = item;
            return BML_OK;
        }))
        return rc;
    if (ref.IsPort() != (port != nullptr))
        return BML_ERROR_INVALID_HANDLE;
    run = FindRun(ctx, ref.instance ? ref.instance : id);
    if (!run || run->task)
        return BML_ERROR_INVALID_HANDLE;
    CheckLifetime(host, run);
    if (run->closed)
        return BML_ERROR_INVALID_HANDLE;
    if (port)
        *port = ref;
    return BML_OK;
}

bool ValidObserver(const Subscription *sub) {
    return sub && sub->StructSize >= sizeof(Subscription) && sub->Notify;
}

int Subscribe(Execution &run, const Subscription &sub, BML_Subscription *id) {
    if (nextSubscription == UINT64_MAX)
        return BML_ERROR_OUT_OF_MEMORY;
    auto link = std::make_shared<Observer>();
    auto key = ++nextSubscription;
    run.observers.emplace(key, link);
    link->sub = sub;
    if (id)
        *id = key;
    return BML_OK;
}

int NotifyOutputs(ModContext &host, const Run &run, const Snapshot &snapshot) {
    if (run->observers.empty())
        return BML_OK;
    auto ctx = run->block.owner;
    Id raw{};
    if (int rc = Store(ctx, snapshot, &raw))
        return rc;
    Borrow outputs{ctx, raw};
    Id source = run->id;
    if (!run->task)
        if (int rc = Store(ctx, Endpoint{run->id}, &source))
            return rc;
    Borrow weak{ctx, run->task ? 0 : source};
    // Observers added during this notification start at the next output.
    // No map iterator or lock may survive a user callback.
    const auto last = nextSubscription;
    BML_Subscription key = 0;
    while (!run->closed) {
        auto it = run->observers.upper_bound(key);
        if (it == run->observers.end() || it->first > last)
            break;
        key = it->first;
        auto hold = it->second;
        const auto &s = hold->sub;
        int rc = Runtime::Guard([&] { return s.Notify(s.UserData, ctx, source, raw, key); });
        if (rc) {
            run->observers.erase(key);
            if (auto *log = host.GetLogger())
                log->Error("Behavior observer %llu failed (%d)",
                           static_cast<unsigned long long>(key), rc);
        }
        if (!run->closed)
            if (int rc = CheckLifetime(host, run))
                return rc;
    }
    return BML_OK;
}

int Complete(Execution &run, Snapshot snapshot) {
    for (size_t i = 0; i < snapshot.signals.size(); ++i)
        snapshot.signals[i].second = run.fired[i];
    if (auto fn = run.extractor.Extract) {
        Id raw{};
        auto ctx = run.block.owner;
        if (int rc = Store(ctx, snapshot, &raw))
            return rc;
        Borrow outputs{ctx, raw};
        Sink sink;
        if (int rc = fn(run.extractor.UserData, ctx, raw, Emit, &sink))
            return rc;
        if (sink.error)
            return sink.error;
        snapshot.extracted = std::move(sink.value);
    }
    if (!run.closed)
        run.task->result = std::move(snapshot);
    return BML_OK;
}

int ExecuteStep(ModContext &host, const Run &run) {
    if (int rc = CheckLifetime(host, run))
        return rc;
    if (int rc = run->CheckObjects(host))
        return rc;
    auto &block = run->block;
    auto *node = block.bb;
    for (int i = 0; i < node->GetOutputCount(); ++i)
        node->ActivateOutput(i, FALSE);
    if (!run->inputs.empty()) {
        node->Activate(TRUE, FALSE);
        for (int input : run->inputs)
            node->ActivateInput(input, TRUE);
        run->inputs.clear();
    }
    if (int rc = RunPrepared(host, *run))
        return rc;
    if (int rc = CheckLifetime(host, run))
        return rc;
    bool emitted = false;
    for (int i = 0; i < node->GetOutputCount(); ++i)
        emitted |= node->IsOutputActive(i) != FALSE;
    if (!emitted && (!run->task || block.pending))
        return BML_OK;

    Snapshot snapshot;
    if (int rc = CapturePrepared(host, *run, snapshot))
        return rc;
    if (run->task) {
        if (snapshot.signals.size() != run->fired.size())
            return BML_ERROR_TYPE_MISMATCH;
        for (size_t i = 0; i < snapshot.signals.size(); ++i)
            if (snapshot.signals[i].second)
                run->fired[i] = true;
    }
    if (emitted)
        if (int rc = NotifyOutputs(host, run, snapshot))
            return rc;
    if (run->task && !run->closed && !block.pending)
        return Complete(*run, std::move(snapshot));
    return BML_OK;
}

void Step(ModContext &host, const Run &run) noexcept {
    ++executionDepth;
    run->executing = true;
    int rc = Runtime::Guard([&] {
        int error = ExecuteStep(host, run);
        if (!error && !run->closed && (run->block.pending || !run->inputs.empty()))
            ready.insert(run->id);
        return error;
    });
    run->executing = false;
    if (run->closed)
        Finish(run, run->failure);
    else if (run->task && (rc || !run->block.pending))
        Finish(run, rc);
    else if (rc) {
        StopInputs(*run);
        if (auto *log = host.GetLogger())
            log->Error("Behavior instance %llu stopped (%d)",
                       static_cast<unsigned long long>(run->id), rc);
    }
    --executionDepth;
}

void AdvanceFrame() noexcept {
    ModContextLease host;
    if (!host || !host->IsMainThread() || executionDepth || GraphRuntime::Editing())
        return;
    ++executionDepth;
    std::set<Id> work;
    work.swap(ready);
    while (!work.empty()) {
        auto token = work.extract(work.begin());
        auto it = running.find(token.value());
        if (it == running.end())
            continue;
        auto run = it->second;
        if (run->closed)
            continue;
        int rc = NamedBlocks::Run(run->block.owner, [&](ModContext &context, bool) {
            ready.erase(run->id);
            if (run->Busy())
                Step(context, run);
            else
                CheckLifetime(context, run);
            return BML_OK;
        });
        // Paused owners retain their pending work. Retirement removes it.
        if (rc && !run->closed)
            ready.insert(std::move(token));
    }
    --executionDepth;
}

int Establish(ContextId ctx, const Request *request, const Subscription *initial, Id *out,
              BML_Subscription *initialId, bool task) {
    if (initialId)
        *initialId = 0;
    if (!out)
        return BML_ERROR_INVALID_PARAMETER;
    *out = 0;
    if (!request || request->StructSize < sizeof(Request) || (initial && !ValidObserver(initial)))
        return BML_ERROR_INVALID_PARAMETER;
    auto r = *request;
    return NamedBlocks::Run(ctx, [&](ModContext &host, bool) -> int {
        auto run = std::make_shared<Execution>(host.GetCKContext(), ctx);
        if (int rc = Prepare(host, r, *run, false))
            return rc;
        if (task) {
            run->task = std::make_shared<TaskData>();
            run->inputs.insert(run->entry);
            run->fired.resize(run->block.bb->GetOutputCount());
        }
        if (int rc = Store(ctx, task ? Item(run->task) : Item(Endpoint{}), &run->id))
            return rc;
        int rc = Runtime::Guard([&] {
            running.emplace(run->id, run);
            if (task) {
                if (int e = Retain(ctx, run->id))
                    return e;
                if (initial)
                    return Subscribe(*run, *initial, initialId);
            }
            return BML_OK;
        });
        if (rc) {
            running.erase(run->id);
            std::lock_guard lock(mutex);
            items.erase(run->id);
            return rc;
        }
        // Establishment is complete. Neither a first-step error nor cancellation
        // can roll back the transfer of callback ownership.
        if (task) {
            run->extractor = r;
            Step(host, run);
        }
        *out = run->id;
        return BML_OK;
    });
}

int BML_CDECL Start(ContextId ctx, const Request *request, const Subscription *initial, Id *task,
                    BML_Subscription *initialId) {
    return Establish(ctx, request, initial, task, initialId, true);
}

int BML_CDECL Spawn(ContextId ctx, const Request *request, Id *instance) {
    return Establish(ctx, request, nullptr, instance, nullptr, false);
}

template <class F>
int InspectTask(ContextId ctx, Id id, F fn, Runtime::Access op = Runtime::Access::Inspect) {
    return NamedBlocks::Run(
        ctx,
        [&](ModContext &host, bool) -> int {
            Task task;
            if (int rc = Visit<Task>(ctx, id, [&](const Task &t) {
                    task = t;
                    return BML_OK;
                }))
                return rc;
            auto run = FindRun(ctx, id);
            if (run && !run->closed)
                CheckLifetime(host, run);
            return fn(*task, run);
        },
        op);
}

int BML_CDECL TaskState(ContextId ctx, Id id, uint32_t *state) {
    if (!state)
        return BML_ERROR_INVALID_PARAMETER;
    return InspectTask(ctx, id, [&](const TaskData &task, const Run &) {
        *state = task.state;
        return BML_OK;
    });
}

int BML_CDECL TaskResult(ContextId ctx, Id id, Id *out) {
    if (!out)
        return BML_ERROR_INVALID_PARAMETER;
    *out = 0;
    return InspectTask(ctx, id, [&](const TaskData &task, const Run &) {
        return task.error ? task.error : Store(ctx, task.result, out);
    });
}

int BML_CDECL CancelTask(ContextId ctx, Id id) {
    return InspectTask(
        ctx, id,
        [](const TaskData &, const Run &run) {
            Stop(run);
            return BML_OK;
        },
        Runtime::Access::Release);
}

int BML_CDECL OnOutput(ContextId ctx, Id id, const Subscription *observer, BML_Subscription *sub) {
    if (!sub)
        return BML_ERROR_INVALID_PARAMETER;
    *sub = 0;
    if (!ValidObserver(observer))
        return BML_ERROR_INVALID_PARAMETER;
    return NamedBlocks::Run(ctx, [&](ModContext &host, bool) -> int {
        auto run = FindRun(ctx, id);
        if (!run) {
            if (Visit<Task>(ctx, id, [](const Task &) { return BML_OK; }) == BML_OK)
                return BML_ERROR_FROZEN;
            if (int rc = FindInstance(host, ctx, id, run))
                return rc;
        }
        CheckLifetime(host, run);
        return run->closed ? BML_ERROR_FROZEN : Subscribe(*run, *observer, sub);
    });
}

int BML_CDECL Unsubscribe(ContextId ctx, BML_Subscription key) {
    return Access(
        ctx,
        [&] {
            for (const auto &[_, run] : running) {
                if (run->block.owner != ctx)
                    continue;
                auto link = run->observers.extract(key);
                if (link)
                    return BML_OK;
            }
            return BML_ERROR_INVALID_HANDLE;
        },
        Runtime::Access::Release);
}
