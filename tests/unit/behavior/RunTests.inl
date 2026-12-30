// Call the same loader table from a C11 translation unit and the public C++ SDK.
using AdvanceFn = void(BML_CDECL *)();
extern "C" int BML_CDECL CheckBehaviorRunsC(const BML_BehaviorInterface *, BML_ModContextHandle,
                                            BML_BehaviorGuid, AdvanceFn);
extern "C" int BML_CDECL CheckBehaviorRunsCpp(const BML_BehaviorInterface *, BML_ModContextHandle,
                                              BML_BehaviorGuid, AdvanceFn);

TEST_F(BehaviorCall, NativeConsumersShareRunAndSubscriptionSemantics) {
    AdvanceFn advance = +[] { BML::BehaviorRuntime::Advance(); };
    EXPECT_EQ(CheckBehaviorRunsC(&api, mod.Context, probe, advance), 0) << "C consumer line";
    EXPECT_EQ(CheckBehaviorRunsCpp(&api, mod.Context, probe, advance), 0) << "C++ consumer line";
}

class BehaviorRun : public BehaviorCall {
protected:
    using Id = BML_BehaviorHandle;
    BML_ModContextHandle ctx{};

    struct Watch {
        std::function<int(Id, Id, BML_Subscription)> fn;
        int calls{}, released{};
        bool invoking{};
        BML_BehaviorSubscription sub{
            sizeof(BML_BehaviorSubscription),
            [](void *ptr, BML_ModContextHandle, Id source, Id out, BML_Subscription id) {
                auto &w = *static_cast<Watch *>(ptr);
                EXPECT_FALSE(w.invoking);
                EXPECT_EQ(w.released, 0);
                w.invoking = true;
                ++w.calls;
                int rc = w.fn ? w.fn(source, out, id) : BML_OK;
                w.invoking = false;
                return rc;
            },
            this,
            [](void *ptr) {
                auto &w = *static_cast<Watch *>(ptr);
                EXPECT_FALSE(w.invoking);
                EXPECT_EQ(++w.released, 1);
            }};
    } first, second;

    int extracted{}, dropped{}, extractionError{};
    Id saved{}, retained{};
    BML_Subscription initial{};
    std::vector<int> progress, inputs;

    void SetUp() override {
        ASSERT_NO_FATAL_FAILURE(BehaviorCall::SetUp());
        ctx = mod.Context;
        streamExecutions = snapshotRuns = 0;
        ASSERT_EQ(api.Release(0, req.Description), BML_OK);
        ASSERT_EQ(api.CreateBlock({StreamId.d1, StreamId.d2}, &req.Description), BML_OK);
        ASSERT_EQ(Input(100), BML_OK);
    }

    void Extract() {
        req.UserData = this;
        req.Release = [](void *p) { ++static_cast<BehaviorRun *>(p)->dropped; };
        req.Extract = [](void *p, BML_ModContextHandle, Id out, BML_BehaviorEmit emit, void *sink) {
            auto &r = *static_cast<BehaviorRun *>(p);
            ++r.extracted;
            if (r.extractionError)
                return r.extractionError;
            int n = 1 + r.Output(out);
            BML_BehaviorValue v{BML_BehaviorIntType(), &n, sizeof n};
            return emit(sink, &v);
        };
    }

    void Snapshot(BML_ObjectRef target) {
        ASSERT_EQ(api.Release(0, req.Description), BML_OK);
        ASSERT_EQ(api.CreateBlock({SnapshotId.d1, SnapshotId.d2}, &req.Description), BML_OK);
        ASSERT_EQ(api.SetPolicy(req.Description, BML_BEHAVIOR_OWNER_TARGET), BML_OK);
        ASSERT_EQ(api.SetTarget(req.Description, target), BML_OK);
        ASSERT_EQ(Input(1), BML_OK);
    }

    int Output(Id out, unsigned index = 0) {
        int32_t n{};
        size_t bytes = sizeof n;
        EXPECT_EQ(
            api.GetOutput(ctx, out, BML_BehaviorIndex(index), BML_BehaviorIntType(), &n, &bytes),
            BML_OK);
        return n;
    }

    void Status(Id task, uint32_t expected, int error) {
        uint32_t state = ~0u;
        ASSERT_EQ(api.TaskState(ctx, task, &state), BML_OK);
        EXPECT_EQ(state, expected);
        for (int i = 0; i < 2; ++i) {
            Id none = 42;
            EXPECT_EQ(api.TaskResult(ctx, task, &none), error);
            EXPECT_EQ(none, 0u);
        }
    }

    Id Port(Id instance, uint32_t kind, unsigned index = 0) {
        Id port{};
        EXPECT_EQ(api.Port(ctx, instance, kind, BML_BehaviorIndex(index), &port), BML_OK);
        return port;
    }

    int Write(Id port, int32_t n) {
        BML_BehaviorValue v{BML_BehaviorIntType(), &n, sizeof n};
        return api.WriteValue(ctx, port, &v);
    }

    int Write(Id port, BML_ObjectRef object) {
        BML_BehaviorValue v{BML_BehaviorObjectType(), &object, sizeof object};
        return api.WriteValue(ctx, port, &v);
    }

    bool Live(Id id) {
        uint32_t valid{};
        EXPECT_EQ(api.IsValid(ctx, id, &valid), BML_OK);
        return valid != 0;
    }

    static void Advance() { BML::BehaviorRuntime::Advance(); }
};

TEST_F(BehaviorRun, FirstStepRunsNowLaterObserversSeeNoHistoryAndExtractionRunsOnce) {
    Extract();
    const int before = host.CK()->GetObjectsCountByClassID(CKCID_BEHAVIOR);
    first.fn = [this](Id source, Id out, BML_Subscription) {
        Status(source, BML_BEHAVIOR_RUNNING, BML_ERROR_NOT_READY);
        EXPECT_EQ(extracted, 0);
        progress.push_back(Output(out));
        if (!saved) {
            EXPECT_EQ(api.Retain(ctx, source), BML_OK);
            retained = source;
            EXPECT_EQ(api.Retain(ctx, out), BML_OK);
            saved = out;
        }
        for (unsigned i = 0; i < 3; ++i) {
            uint32_t bit{};
            EXPECT_EQ(api.OutputActive(ctx, out, BML_BehaviorIndex(i), &bit), BML_OK);
            EXPECT_EQ(bit, i + 1 == progress.size());
        }
        return BML_OK;
    };
    ASSERT_EQ(api.Start(ctx, &req, &first.sub, &result, &initial), BML_OK);
    EXPECT_NE(initial, 0u);
    EXPECT_EQ(progress, (std::vector<int>{25}));
    EXPECT_EQ(streamExecutions, 1);
    Status(result, BML_BEHAVIOR_RUNNING, BML_ERROR_NOT_READY);
    EXPECT_NE(api.Activate(ctx, result, BML_BehaviorIndex(0), 0), BML_OK);
    Id refused{};
    EXPECT_NE(api.Port(ctx, result, BML_BEHAVIOR_PIN, BML_BehaviorIndex(0), &refused), BML_OK);
    BML_Subscription later{};
    ASSERT_EQ(api.OnOutput(ctx, result, &second.sub, &later), BML_OK);
    EXPECT_EQ(second.calls, 0);
    ASSERT_EQ(Input(0), BML_OK); // Modifying the descriptor must not affect the task.
    Advance();
    Status(result, BML_BEHAVIOR_RUNNING, BML_ERROR_NOT_READY);
    EXPECT_EQ(second.calls, 1);
    Advance();
    EXPECT_EQ(progress, (std::vector<int>{25, 50, 100}));
    EXPECT_EQ(second.calls, 2);
    EXPECT_EQ(first.released, 1);
    EXPECT_EQ(second.released, 1);
    EXPECT_EQ(extracted, 1);
    EXPECT_EQ(dropped, 1);
    EXPECT_EQ(streamExecutions, 3);
    EXPECT_EQ(Output(saved), 25);
    EXPECT_EQ(api.Release(ctx, saved), BML_OK);
    EXPECT_EQ(host.CK()->GetObjectsCountByClassID(CKCID_BEHAVIOR), before);
    EXPECT_EQ(api.CancelTask(ctx, result), BML_OK);
    for (Id task : {result, retained}) {
        uint32_t state{};
        ASSERT_EQ(api.TaskState(ctx, task, &state), BML_OK);
        EXPECT_EQ(state, BML_BEHAVIOR_SUCCEEDED);
        Id out{};
        ASSERT_EQ(api.TaskResult(ctx, task, &out), BML_OK);
        EXPECT_EQ(Output(out), 100);
        for (unsigned i = 0; i < 3; ++i) {
            uint32_t bit{};
            EXPECT_EQ(api.OutputActive(ctx, out, BML_BehaviorIndex(i), &bit), BML_OK);
            EXPECT_EQ(bit, 1u);
        }
        int32_t n{};
        size_t bytes = sizeof n;
        EXPECT_EQ(api.ReadValue(ctx, out, BML_BehaviorIntType(), &n, &bytes), BML_OK);
        EXPECT_EQ(n, 101);
        EXPECT_EQ(api.Release(ctx, out), BML_OK);
    }
    EXPECT_EQ(api.Release(ctx, retained), BML_OK);
    EXPECT_EQ(extracted, 1);
}

TEST_F(BehaviorRun, LastObserverReleaseDoesNotStopTaskAndSelfUnsubscribeDoesNotCancelIt) {
    first.fn = [this](Id, Id, BML_Subscription sub) {
        EXPECT_EQ(api.Unsubscribe(ctx, sub), BML_OK);
        EXPECT_EQ(first.released, 0);
        return BML_OK;
    };
    Id task{};
    ASSERT_EQ(api.Start(ctx, &req, &first.sub, &task, nullptr), BML_OK);
    EXPECT_EQ(first.calls, 1);
    EXPECT_EQ(api.Release(ctx, task), BML_OK);
    Advance();
    Advance();
    EXPECT_EQ(streamExecutions, 3);
    EXPECT_EQ(first.calls, 1);
    EXPECT_EQ(first.released, 1);
    EXPECT_FALSE(Live(task));
}

TEST_F(BehaviorRun, InvalidRequestIsNotAdoptedAndExecutionFailuresAreTerminal) {
    Extract();
    auto bad = first.sub;
    --bad.StructSize;
    Id task{};
    EXPECT_EQ(api.Start(ctx, &req, &bad, &task, &initial), BML_ERROR_INVALID_PARAMETER);
    EXPECT_EQ(task, 0u);
    ASSERT_EQ(api.SetEntry(req.Description, BML_BehaviorName("Missing")), BML_OK);
    EXPECT_EQ(api.Start(ctx, &req, &first.sub, &task, &initial), BML_ERROR_NOT_FOUND);
    EXPECT_EQ(task, 0u);
    EXPECT_EQ(streamExecutions, 0);
    EXPECT_EQ(first.released, 0);
    EXPECT_EQ(dropped, 0);
    ASSERT_EQ(api.SetEntry(req.Description, BML_BehaviorName("Sample")), BML_OK);
    ASSERT_EQ(Input(-1), BML_OK);
    ASSERT_EQ(api.Start(ctx, &req, &first.sub, &task, &initial), BML_OK);
    Advance();
    EXPECT_EQ(streamExecutions, 1);
    EXPECT_EQ(first.calls, 0);
    EXPECT_EQ(first.released, 1);
    EXPECT_EQ(dropped, 1);
    EXPECT_EQ(extracted, 0);
    EXPECT_EQ(api.CancelTask(ctx, task), BML_OK);
    Status(task, BML_BEHAVIOR_FAILED, BML_ERROR_FAIL);
    EXPECT_EQ(api.Release(ctx, task), BML_OK);
    ASSERT_EQ(Input(20), BML_OK);
    extractionError = BML_ERROR_NOT_FOUND;
    ASSERT_EQ(api.Start(ctx, &req, nullptr, &result, nullptr), BML_OK);
    Status(result, BML_BEHAVIOR_FAILED, extractionError);
    Advance();
    EXPECT_EQ(extracted, 1);
    EXPECT_EQ(dropped, 2);
}

TEST_F(BehaviorRun, ExtractorErrorCodeIsNotAnExplicitCancellationRequest) {
    Extract();
    extractionError = BML_ERROR_CANCELLED;
    ASSERT_EQ(api.SetEntry(req.Description, BML_BehaviorName("Sample")), BML_OK);
    ASSERT_EQ(api.Start(ctx, &req, nullptr, &result, nullptr), BML_OK);
    Status(result, BML_BEHAVIOR_FAILED, BML_ERROR_CANCELLED);
    ASSERT_EQ(api.CancelTask(ctx, result), BML_OK);
    Advance();
    Status(result, BML_BEHAVIOR_FAILED, BML_ERROR_CANCELLED);
    EXPECT_EQ(extracted, 1);
    EXPECT_EQ(dropped, 1);
}

TEST_F(BehaviorRun, NoOutputIsSuccessfulAndVoidResultStillOwnsItsSnapshot) {
    ASSERT_EQ(Input(0), BML_OK);
    req.Extract = [](void *, BML_ModContextHandle, Id, BML_BehaviorEmit, void *) { return BML_OK; };
    ASSERT_EQ(api.Start(ctx, &req, &first.sub, &result, nullptr), BML_OK);
    ASSERT_EQ(streamExecutions, 1);
    uint32_t state{};
    ASSERT_EQ(api.TaskState(ctx, result, &state), BML_OK);
    EXPECT_EQ(state, BML_BEHAVIOR_SUCCEEDED);
    Id raw{};
    ASSERT_EQ(api.TaskResult(ctx, result, &raw), BML_OK);
    ASSERT_NE(raw, 0u);
    uint32_t active = 1;
    EXPECT_EQ(api.OutputActive(ctx, raw, BML_BehaviorIndex(0), &active), BML_OK);
    EXPECT_EQ(active, 0u);
    EXPECT_EQ(api.Release(ctx, raw), BML_OK);
    EXPECT_EQ(first.calls, 0);
    BML_Subscription late{};
    EXPECT_EQ(api.OnOutput(ctx, result, &second.sub, &late), BML_ERROR_FROZEN);
    EXPECT_EQ(late, 0u);
    EXPECT_EQ(second.released, 0);
}

TEST_F(BehaviorRun, CancelOnFinalOutputSkipsRemainingObserversAndExtraction) {
    Extract();
    first.fn = [this](Id source, Id out, BML_Subscription) {
        if (first.calls == 3) {
            EXPECT_EQ(api.CancelTask(ctx, source), BML_OK);
            EXPECT_EQ(api.CancelTask(ctx, source), BML_OK);
            Status(source, BML_BEHAVIOR_RUNNING, BML_ERROR_NOT_READY);
            EXPECT_EQ(Output(out), 100);
            EXPECT_EQ(first.released, 0);
        }
        return BML_OK;
    };
    ASSERT_EQ(api.Start(ctx, &req, &first.sub, &result, nullptr), BML_OK);
    BML_Subscription id{};
    ASSERT_EQ(api.OnOutput(ctx, result, &second.sub, &id), BML_OK);
    Advance();
    Advance();
    EXPECT_EQ(api.CancelTask(ctx, result), BML_OK);
    Status(result, BML_BEHAVIOR_CANCELLED, BML_ERROR_CANCELLED);
    EXPECT_EQ(second.calls, 1); // only 50, never 100
    EXPECT_EQ(first.released, 1);
    EXPECT_EQ(second.released, 1);
    EXPECT_EQ(extracted, 0);
    EXPECT_EQ(dropped, 1);
}

TEST_F(BehaviorRun, FirstOutputMayCancelBeforeStartReturns) {
    first.fn = [this](Id source, Id out, BML_Subscription) {
        EXPECT_EQ(api.CancelTask(ctx, source), BML_OK);
        EXPECT_EQ(Output(out), 25);
        Status(source, BML_BEHAVIOR_RUNNING, BML_ERROR_NOT_READY);
        return BML_OK;
    };
    ASSERT_EQ(api.Start(ctx, &req, &first.sub, &result, nullptr), BML_OK);
    Advance();
    Status(result, BML_BEHAVIOR_CANCELLED, BML_ERROR_CANCELLED);
    EXPECT_EQ(streamExecutions, 1);
    EXPECT_EQ(first.released, 1);
}

TEST_F(BehaviorRun, ObserverFailureIsLocalAndDoesNotPreventCompletion) {
    first.fn = [this](Id, Id, BML_Subscription) {
        return first.calls == 2 ? BML_ERROR_FAIL : BML_OK;
    };
    ASSERT_EQ(api.Start(ctx, &req, &first.sub, &result, nullptr), BML_OK);
    BML_Subscription id{};
    ASSERT_EQ(api.OnOutput(ctx, result, &second.sub, &id), BML_OK);
    Advance();
    Advance();
    EXPECT_EQ(first.calls, 2);
    EXPECT_EQ(second.calls, 2);
    EXPECT_EQ(first.released, 1);
    Id out{};
    ASSERT_EQ(api.TaskResult(ctx, result, &out), BML_OK);
    EXPECT_EQ(Output(out), 100);
    EXPECT_EQ(api.Release(ctx, out), BML_OK);
}

TEST_F(BehaviorRun, InstanceCoalescesInputsAndQueuesReentrantActivationForNextStep) {
    Extract();
    ASSERT_EQ(api.Spawn(ctx, &req, &result), BML_OK);
    auto pin = Port(result, BML_BEHAVIOR_PIN);
    auto pout = Port(result, BML_BEHAVIOR_POUT);
    auto sample = Port(result, BML_BEHAVIOR_IN, 1);
    ASSERT_EQ(Write(pin, 10), BML_OK);
    EXPECT_NE(Write(pout, 99), BML_OK);
    Id denied{};
    EXPECT_EQ(api.Port(ctx, result, BML_BEHAVIOR_PIN, BML_BehaviorName("amount"), &denied),
              BML_ERROR_NOT_FOUND);
    EXPECT_NE(api.Port(ctx, result, BML_BEHAVIOR_LOCAL, BML_BehaviorName("Step"), &denied), BML_OK);
    EXPECT_NE(api.Activate(ctx, result, BML_BehaviorIndex(0), 42), BML_OK);
    first.fn = [this](Id self, Id out, BML_Subscription) {
        progress.push_back(Output(out));
        inputs.push_back(Output(out, 1));
        if (first.calls == 1) {
            EXPECT_EQ(api.Retain(ctx, out), BML_OK);
            saved = out;
            EXPECT_EQ(api.Activate(ctx, self, BML_BehaviorIndex(1), 0), BML_OK);
            Advance(); // A nested frame pump may not reenter the instance.
            EXPECT_EQ(streamExecutions, 1);
        }
        return BML_OK;
    };
    ASSERT_EQ(api.OnOutput(ctx, result, &first.sub, &initial), BML_OK);
    Advance();
    EXPECT_EQ(streamExecutions, 0);
    for (unsigned i : {0u, 0u, 1u})
        ASSERT_EQ(api.Activate(ctx, result, BML_BehaviorIndex(i), 0), BML_OK);
    uint32_t active{};
    EXPECT_EQ(api.IsActive(ctx, sample, &active), BML_OK);
    EXPECT_EQ(active, 1u);
    EXPECT_EQ(streamExecutions, 0);
    ASSERT_EQ(Write(pin, 20), BML_OK);
    Advance();
    EXPECT_EQ(inputs, (std::vector<int>{3}));
    EXPECT_EQ(progress, (std::vector<int>{5}));
    ASSERT_EQ(Write(pin, 40), BML_OK);
    Advance();
    EXPECT_EQ(inputs, (std::vector<int>{3, 2}));
    EXPECT_EQ(progress, (std::vector<int>{5, 40}));
    Advance();
    EXPECT_EQ(streamExecutions, 2);
    EXPECT_EQ(Output(saved), 5);
    int32_t n{};
    size_t bytes = sizeof n;
    EXPECT_EQ(api.ReadValue(ctx, pout, BML_BehaviorIntType(), &n, &bytes), BML_OK);
    EXPECT_EQ(n, 40);
    EXPECT_EQ(api.IsActive(ctx, sample, &active), BML_OK);
    EXPECT_EQ(active, 0u);
    EXPECT_EQ(api.CloseInstance(ctx, result), BML_OK);
    Advance();
    EXPECT_EQ(first.released, 1);
    EXPECT_EQ(extracted, 0);
    EXPECT_EQ(dropped, 0); // Spawn never owns the extractor.
    for (Id id : {pin, pout, sample, saved})
        EXPECT_EQ(api.Release(ctx, id), BML_OK);
}

TEST_F(BehaviorRun, BoundParameterReportsChangingSourceButRejectsDirectWrites) {
    ASSERT_EQ(api.Spawn(ctx, &req, &result), BML_OK);
    ASSERT_EQ(api.Activate(ctx, result, BML_BehaviorIndex(0), 0), BML_OK);
    Advance();
    auto bound = Port(result, BML_BEHAVIOR_PIN, 1);
    for (int step = 1; step <= 3; ++step) {
        int32_t actual{};
        size_t bytes = sizeof actual;
        EXPECT_EQ(api.ReadValue(ctx, bound, BML_BehaviorIntType(), &actual, &bytes), BML_OK);
        EXPECT_EQ(actual, step);
        EXPECT_EQ(Write(bound, 88), BML_ERROR_ACCESS_DENIED);
        EXPECT_EQ(api.ReadValue(ctx, bound, BML_BehaviorIntType(), &actual, &bytes), BML_OK);
        EXPECT_EQ(actual, step);
        Advance();
    }
    EXPECT_EQ(streamExecutions, 3);
    EXPECT_EQ(api.Release(ctx, bound), BML_OK);
}

TEST_F(BehaviorRun, OnlyOwningHandlesKeepAnInstanceAliveAndOldPortsNeverRevive) {
    Id instance{}, weak{}, locked{};
    ASSERT_EQ(api.Spawn(ctx, &req, &instance), BML_OK);
    ASSERT_EQ(api.InstanceRef(ctx, instance, &weak), BML_OK);
    Id pin = Port(weak, BML_BEHAVIOR_PIN);
    ASSERT_EQ(api.Retain(ctx, instance), BML_OK);
    EXPECT_EQ(api.Release(ctx, instance), BML_OK);
    ASSERT_EQ(api.LockInstance(ctx, weak, &locked), BML_OK);
    EXPECT_EQ(api.Release(ctx, instance), BML_OK);
    ASSERT_EQ(Write(pin, 40), BML_OK);
    ASSERT_EQ(api.Activate(ctx, weak, BML_BehaviorIndex(0), 0), BML_OK);
    EXPECT_EQ(api.Release(ctx, locked), BML_OK);
    EXPECT_FALSE(Live(weak));
    EXPECT_FALSE(Live(pin));
    Advance();
    EXPECT_EQ(streamExecutions, 0);
    ASSERT_EQ(api.Spawn(ctx, &req, &result), BML_OK);
    EXPECT_TRUE(Live(result));
    EXPECT_EQ(api.LockInstance(ctx, weak, &locked), BML_ERROR_INVALID_HANDLE);
    EXPECT_EQ(Write(pin, 80), BML_ERROR_INVALID_HANDLE);
    EXPECT_EQ(api.Release(ctx, pin), BML_OK);
    EXPECT_EQ(api.Release(ctx, weak), BML_OK);
}

TEST_F(BehaviorRun, CallbackMayCloseItsSourceWithoutInvalidatingTheDeliveredSnapshot) {
    ASSERT_EQ(api.Spawn(ctx, &req, &result), BML_OK);
    Id weak{}, locked{};
    ASSERT_EQ(api.InstanceRef(ctx, result, &weak), BML_OK);
    ASSERT_EQ(api.LockInstance(ctx, weak, &locked), BML_OK);
    first.fn = [this](Id self, Id out, BML_Subscription) {
        EXPECT_EQ(api.CloseInstance(ctx, self), BML_OK);
        EXPECT_FALSE(Live(self));
        EXPECT_FALSE(Live(result));
        EXPECT_EQ(first.released, 0);
        EXPECT_EQ(Output(out), 25);
        return BML_OK;
    };
    ASSERT_EQ(api.OnOutput(ctx, weak, &first.sub, &initial), BML_OK);
    BML_Subscription later{};
    ASSERT_EQ(api.OnOutput(ctx, result, &second.sub, &later), BML_OK);
    ASSERT_EQ(api.Activate(ctx, locked, BML_BehaviorName("Stream"), 0), BML_OK);
    Advance();
    Advance();
    EXPECT_FALSE(Live(locked));
    EXPECT_FALSE(Live(weak));
    EXPECT_EQ(first.calls, 1);
    EXPECT_EQ(second.calls, 0);
    EXPECT_EQ(first.released, 1);
    EXPECT_EQ(second.released, 1);
    EXPECT_EQ(streamExecutions, 1);
    EXPECT_EQ(api.Release(ctx, locked), BML_OK);
    EXPECT_EQ(api.Release(ctx, weak), BML_OK);
}

TEST_F(BehaviorRun, DestroyingOwnerAbortsOutstandingWorkButPreservesTerminalResults) {
    auto *parent = host.CK()->CreateObject(CKCID_3DOBJECT, const_cast<char *>("Parent"));
    ASSERT_TRUE(parent);
    req.HasOwner = 1;
    req.Owner = host.Host().ObjectRefs().Issue(parent);
    Id running{}, instance{};
    ASSERT_EQ(api.Start(ctx, &req, &first.sub, &running, nullptr), BML_OK);
    ASSERT_EQ(api.Spawn(ctx, &req, &instance), BML_OK);
    ASSERT_EQ(api.OnOutput(ctx, instance, &second.sub, &initial), BML_OK);
    ASSERT_EQ(api.SetEntry(req.Description, BML_BehaviorName("Sample")), BML_OK);
    ASSERT_EQ(api.Start(ctx, &req, nullptr, &result, nullptr), BML_OK);
    ASSERT_EQ(streamExecutions, 2);
    ASSERT_EQ(host.CK()->DestroyObject(parent), CK_OK);
    Advance();
    // Reading a handle must not be what triggers observer cleanup.
    EXPECT_EQ(first.released, 1);
    EXPECT_EQ(second.released, 1);
    Status(running, BML_BEHAVIOR_FAILED, BML_ERROR_INVALID_OWNER);
    EXPECT_FALSE(Live(instance));
    EXPECT_EQ(streamExecutions, 2);
    Id out{};
    ASSERT_EQ(api.TaskResult(ctx, result, &out), BML_OK);
    EXPECT_EQ(Output(out), 100);
    for (Id id : {out, running, instance})
        EXPECT_EQ(api.Release(ctx, id), BML_OK);
}

TEST_F(BehaviorRun, ChangingTargetWhileIdleDoesNotRebindTheOriginalOwner) {
    auto *a = host.CK()->CreateObject(CKCID_3DOBJECT, const_cast<char *>("A"));
    auto *b = host.CK()->CreateObject(CKCID_3DOBJECT, const_cast<char *>("B"));
    ASSERT_TRUE(a && b);
    auto refA = host.Host().ObjectRefs().Issue(a);
    auto refB = host.Host().ObjectRefs().Issue(b);
    ASSERT_NO_FATAL_FAILURE(Snapshot(refA));
    ASSERT_EQ(api.Spawn(ctx, &req, &result), BML_OK);
    Id target = Port(result, BML_BEHAVIOR_TARGET);
    first.fn = [this, target, refA](Id, Id, BML_Subscription) {
        EXPECT_EQ(Write(target, refA), BML_ERROR_BUSY);
        return BML_OK;
    };
    ASSERT_EQ(api.OnOutput(ctx, result, &first.sub, &initial), BML_OK);
    ASSERT_EQ(Write(target, refB), BML_OK);
    ASSERT_EQ(api.Activate(ctx, result, BML_BehaviorIndex(0), 0), BML_OK);
    EXPECT_EQ(Write(target, refA), BML_ERROR_BUSY);
    Advance();
    EXPECT_EQ(snapshotRuns, 1);
    EXPECT_EQ(first.calls, 1);
    for (unsigned i : {0u, 1u}) {
        Id object = Port(result, BML_BEHAVIOR_POUT, i);
        BML_ObjectRef ref{};
        size_t bytes = sizeof ref;
        ASSERT_EQ(api.ReadValue(ctx, object, BML_BehaviorObjectType(), &ref, &bytes), BML_OK);
        EXPECT_EQ(host.Host().ObjectRefs().Resolve(ref), i == 0 ? a : b);
        EXPECT_EQ(api.Release(ctx, object), BML_OK);
    }
    ASSERT_EQ(host.CK()->DestroyObject(a), CK_OK);
    Advance();
    EXPECT_FALSE(Live(result));
    EXPECT_FALSE(Live(target));
    EXPECT_EQ(first.released, 1);
    EXPECT_EQ(snapshotRuns, 1);
    EXPECT_EQ(api.Release(ctx, target), BML_OK);
}

TEST_F(BehaviorRun, ExpiredTargetNeedsExplicitRepairAndReactivation) {
    auto *a = host.CK()->CreateObject(CKCID_3DOBJECT, const_cast<char *>("A"));
    auto *b = host.CK()->CreateObject(CKCID_3DOBJECT, const_cast<char *>("B"));
    ASSERT_TRUE(a && b);
    auto refA = host.Host().ObjectRefs().Issue(a);
    auto refB = host.Host().ObjectRefs().Issue(b);
    ASSERT_NO_FATAL_FAILURE(Snapshot(refB));
    req.HasOwner = 1;
    req.Owner = refA;
    ASSERT_EQ(api.Spawn(ctx, &req, &result), BML_OK);
    auto target = Port(result, BML_BEHAVIOR_TARGET);
    ASSERT_EQ(api.Activate(ctx, result, BML_BehaviorIndex(0), 0), BML_OK);
    ASSERT_EQ(host.CK()->DestroyObject(b), CK_OK);
    Advance();
    EXPECT_EQ(snapshotRuns, 0);
    EXPECT_TRUE(Live(result));
    EXPECT_EQ(api.Activate(ctx, result, BML_BehaviorIndex(0), 0), BML_ERROR_INVALID_TARGET);
    EXPECT_EQ(Write(target, refA), BML_OK);
    Advance();
    EXPECT_EQ(snapshotRuns, 0);
    EXPECT_EQ(api.Activate(ctx, result, BML_BehaviorIndex(0), 0), BML_OK);
    Advance();
    EXPECT_EQ(snapshotRuns, 1);
    EXPECT_EQ(api.Release(ctx, target), BML_OK);
}

TEST_F(BehaviorRun, ResolvesCurrentObjectInputBeforeEachStepAndNeverSilentlyClearsIt) {
    auto *a = host.CK()->CreateObject(CKCID_3DOBJECT, const_cast<char *>("Target"));
    auto *b = host.CK()->CreateObject(CKCID_3DOBJECT, const_cast<char *>("Reference"));
    ASSERT_TRUE(a && b);
    auto refA = host.Host().ObjectRefs().Issue(a);
    auto refB = host.Host().ObjectRefs().Issue(b);
    ASSERT_NO_FATAL_FAILURE(Snapshot(refA));
    ASSERT_EQ(Input(2), BML_OK);
    BML_BehaviorValue v{BML_BehaviorObjectType(), &refB, sizeof refB};
    ASSERT_EQ(api.SetPin(req.Description, BML_BehaviorIndex(1), &v), BML_OK);
    ASSERT_EQ(api.Spawn(ctx, &req, &result), BML_OK);
    auto ref = Port(result, BML_BEHAVIOR_PIN, 1);
    ASSERT_EQ(api.Activate(ctx, result, BML_BehaviorIndex(0), 0), BML_OK);
    ASSERT_EQ(host.CK()->DestroyObject(b), CK_OK);
    Advance();
    EXPECT_EQ(snapshotRuns, 0);
    EXPECT_TRUE(Live(result));
    EXPECT_EQ(Write(ref, refA), BML_OK);
    ASSERT_EQ(api.Activate(ctx, result, BML_BehaviorIndex(0), 0), BML_OK);
    Advance();
    EXPECT_EQ(snapshotRuns, 1);
    EXPECT_EQ(api.Release(ctx, ref), BML_OK);
}

TEST_F(BehaviorRun, WorkerForeignCallerAndUnloadCannotControlOrReviveRuns) {
    auto other = host.LoadBuiltinMod("ballsticky");
    ASSERT_TRUE(other.Context);
    Id task{}, instance{};
    ASSERT_EQ(api.Start(ctx, &req, &first.sub, &task, nullptr), BML_OK);
    ASSERT_EQ(api.Spawn(ctx, &req, &instance), BML_OK);
    ASSERT_EQ(api.OnOutput(ctx, instance, &second.sub, &initial), BML_OK);
    std::thread worker([&] {
        EXPECT_EQ(api.Activate(ctx, instance, BML_BehaviorIndex(0), 0), BML_ERROR_WRONG_THREAD);
        EXPECT_EQ(api.CancelTask(ctx, task), BML_ERROR_WRONG_THREAD);
    });
    worker.join();
    EXPECT_EQ(api.CancelTask(other.Context, task), BML_ERROR_INVALID_HANDLE);
    EXPECT_EQ(api.CloseInstance(other.Context, instance), BML_ERROR_INVALID_HANDLE);
    EXPECT_NE(api.Unsubscribe(other.Context, initial), BML_OK);
    EXPECT_TRUE(Live(instance));
    Status(task, BML_BEHAVIOR_RUNNING, BML_ERROR_NOT_READY);
    host.UnloadMod(mod);
    Advance();
    EXPECT_EQ(first.released, 1);
    EXPECT_EQ(second.released, 1);
    EXPECT_EQ(streamExecutions, 1);
    EXPECT_NE(api.Activate(ctx, instance, BML_BehaviorIndex(0), 0), BML_OK);
    EXPECT_NE(api.CancelTask(ctx, task), BML_OK);
    host.UnloadMod(other);
}

TEST_F(BehaviorRun, AnInstanceWithOpaqueNativeTargetStateRequiresFreshSpawn) {
    auto *owner = host.CK()->CreateObject(CKCID_3DOBJECT, const_cast<char *>("Owner"));
    auto *old = host.CK()->CreateObject(CKCID_3DOBJECT, const_cast<char *>("Cached"));
    ASSERT_TRUE(owner && old);
    auto a = host.Host().ObjectRefs().Issue(owner);
    auto b = host.Host().ObjectRefs().Issue(old);
    ASSERT_NO_FATAL_FAILURE(Snapshot(b));
    req.HasOwner = 1;
    req.Owner = a;
    ASSERT_EQ(Input(3), BML_OK);
    ASSERT_EQ(api.Spawn(ctx, &req, &result), BML_OK);
    auto target = Port(result, BML_BEHAVIOR_TARGET);
    ASSERT_EQ(api.OnOutput(ctx, result, &first.sub, &initial), BML_OK);
    ASSERT_EQ(api.Activate(ctx, result, BML_BehaviorIndex(0), 0), BML_OK);
    Advance();
    ASSERT_EQ(snapshotRuns, 1);
    EXPECT_EQ(Write(target, a), BML_ERROR_FROZEN);
    BML_ObjectRef got{};
    size_t bytes = sizeof got;
    ASSERT_EQ(api.ReadValue(ctx, target, BML_BehaviorObjectType(), &got, &bytes), BML_OK);
    EXPECT_EQ(host.Host().ObjectRefs().Resolve(got), old);
    ASSERT_EQ(host.CK()->DestroyObject(old), CK_OK);
    Advance();
    EXPECT_EQ(first.released, 1);
    EXPECT_FALSE(Live(result));
    EXPECT_FALSE(Live(target));
    EXPECT_EQ(api.Release(ctx, target), BML_OK);
}

TEST_F(BehaviorRun, BoundTargetIsReadOnlyAndCannotBeDetachedByWriting) {
    auto *one = host.CK()->CreateObject(CKCID_3DOBJECT, const_cast<char *>("A"));
    auto *two = host.CK()->CreateObject(CKCID_3DOBJECT, const_cast<char *>("B"));
    ASSERT_TRUE(one && two);
    auto a = host.Host().ObjectRefs().Issue(one);
    auto b = host.Host().ObjectRefs().Issue(two);
    ASSERT_NO_FATAL_FAILURE(Snapshot(a));
    ASSERT_EQ(Input(4), BML_OK);
    ASSERT_EQ(api.Spawn(ctx, &req, &result), BML_OK);
    auto target = Port(result, BML_BEHAVIOR_TARGET);
    ASSERT_EQ(api.Activate(ctx, result, BML_BehaviorIndex(0), 0), BML_OK);
    Advance();
    EXPECT_EQ(Write(target, b), BML_ERROR_ACCESS_DENIED);
    BML_ObjectRef actual{};
    size_t bytes = sizeof actual;
    ASSERT_EQ(api.ReadValue(ctx, target, BML_BehaviorObjectType(), &actual, &bytes), BML_OK);
    EXPECT_EQ(host.Host().ObjectRefs().Resolve(actual), one);
    EXPECT_EQ(api.Release(ctx, target), BML_OK);
}

TEST_F(BehaviorRun, RoleConfusionAndClosedHandlesCannotAcquireControl) {
    Id instance{}, weak{}, wrong{};
    ASSERT_EQ(api.Start(ctx, &req, nullptr, &result, nullptr), BML_OK);
    ASSERT_EQ(api.Spawn(ctx, &req, &instance), BML_OK);
    ASSERT_EQ(api.InstanceRef(ctx, instance, &weak), BML_OK);
    auto pin = Port(instance, BML_BEHAVIOR_PIN);
    EXPECT_EQ(api.Activate(ctx, result, BML_BehaviorIndex(0), 0), BML_ERROR_INVALID_HANDLE);
    EXPECT_EQ(api.Port(ctx, result, BML_BEHAVIOR_PIN, BML_BehaviorIndex(0), &wrong),
              BML_ERROR_INVALID_HANDLE);
    EXPECT_EQ(api.CloseInstance(ctx, result), BML_ERROR_INVALID_HANDLE);
    EXPECT_EQ(api.CancelTask(ctx, instance), BML_ERROR_INVALID_HANDLE);
    EXPECT_EQ(api.LockInstance(ctx, instance, &wrong), BML_ERROR_INVALID_HANDLE);
    EXPECT_EQ(api.OnOutput(ctx, pin, &first.sub, &initial), BML_ERROR_INVALID_HANDLE);
    EXPECT_EQ(api.CloseInstance(ctx, pin), BML_ERROR_INVALID_HANDLE);
    EXPECT_EQ(api.CloseInstance(ctx, weak), BML_OK);
    EXPECT_EQ(api.CloseInstance(ctx, instance), BML_OK);
    for (Id id : {pin, weak, instance}) {
        EXPECT_EQ(api.Retain(ctx, id), BML_ERROR_INVALID_HANDLE);
        EXPECT_EQ(api.Release(ctx, id), BML_OK);
    }
    EXPECT_EQ(api.CancelTask(ctx, result), BML_OK);
    EXPECT_EQ(api.OnOutput(ctx, result, &first.sub, &initial), BML_ERROR_FROZEN);
    EXPECT_EQ(first.released, 0);
    EXPECT_EQ(first.calls, 0);
}

TEST_F(BehaviorRun, LateObserverDuringDispatchStartsOnTheFollowingOutput) {
    BML_Subscription late{};
    first.fn = [this, &late](Id self, Id, BML_Subscription id) {
        EXPECT_EQ(api.OnOutput(ctx, self, &second.sub, &late), BML_OK);
        EXPECT_EQ(api.Unsubscribe(ctx, id), BML_OK);
        return BML_OK;
    };
    ASSERT_EQ(api.Start(ctx, &req, &first.sub, &result, &initial), BML_OK);
    EXPECT_EQ(first.calls, 1);
    EXPECT_EQ(second.calls, 0);
    Advance();
    EXPECT_EQ(second.calls, 1);
    Advance();
    EXPECT_EQ(second.calls, 2);
    EXPECT_EQ(second.released, 1);
    Id snapshot{}, signal{};
    ASSERT_EQ(api.TaskResult(ctx, result, &snapshot), BML_OK);
    ASSERT_EQ(api.Port(ctx, snapshot, BML_BEHAVIOR_OUT, BML_BehaviorName("First"), &signal),
              BML_OK);
    EXPECT_EQ(api.Release(ctx, snapshot), BML_OK);
    uint32_t active{};
    EXPECT_EQ(api.IsActive(ctx, signal, &active), BML_OK);
    EXPECT_EQ(active, 1u);
    EXPECT_EQ(api.Release(ctx, signal), BML_OK);
}

TEST_F(BehaviorRun, LoaderFrameAdvancesOnceAndWorldResetRetiresLiveExecutions) {
    Extract();
    Id task{}, instance{};
    ASSERT_EQ(api.Start(ctx, &req, nullptr, &task, nullptr), BML_OK);
    ASSERT_EQ(streamExecutions, 1);
    host.Host().ProcessVirtoolsFrame();
    EXPECT_EQ(streamExecutions, 2);
    req.Extract = nullptr;
    req.Release = nullptr;
    req.UserData = nullptr;
    ASSERT_EQ(api.Spawn(ctx, &req, &instance), BML_OK);
    ASSERT_TRUE(Live(task) && Live(instance));
    host.Host().ResetVirtoolsWorld();
    EXPECT_FALSE(Live(task));
    EXPECT_FALSE(Live(instance));
    EXPECT_EQ(dropped, 1);
    EXPECT_EQ(extracted, 0);
    host.Host().ProcessVirtoolsFrame();
    EXPECT_EQ(streamExecutions, 2);
}
