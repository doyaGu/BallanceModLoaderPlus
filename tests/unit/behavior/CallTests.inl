// Independent C and C++ consumers exercise the same table as the production registry.
extern "C" int BML_CDECL CheckBehaviorC(const BML_BehaviorInterface *, BML_ModContextHandle,
                                        BML_BehaviorGuid);
extern "C" int BML_CDECL CheckBehaviorCpp(const BML_BehaviorInterface *, BML_ModContextHandle,
                                          BML_BehaviorGuid);

class BehaviorCall : public testing::Test {
protected:
    BehaviorHost host;
    BehaviorHost::ActiveMod mod;
    const BML_BehaviorInterface &api = BML::BehaviorRuntime::Calls();
    BML_BehaviorGuid probe{ProbeId.d1, ProbeId.d2};
    BML_BehaviorRequest req{};
    BML_BehaviorHandle result{};

    void SetUp() override {
        host.SetUp();
        mod = host.LoadBuiltinMod("dynamicfov");
        ASSERT_TRUE(mod.Context);
        req.StructSize = sizeof(req);
        ASSERT_EQ(api.CreateBlock(probe, &req.Description), BML_OK);
        probeExecutions = 0;
    }

    void TearDown() override {
        if (result && mod.Context)
            EXPECT_EQ(api.Release(mod.Context, result), BML_OK);
        EXPECT_EQ(api.Release(0, req.Description), BML_OK);
        host.UnloadMod(mod);
    }

    int Input(int32_t n) {
        BML_BehaviorValue v{BML_BehaviorIntType(), &n, sizeof(n)};
        return api.SetPin(req.Description, BML_BehaviorIndex(0), &v);
    }
};

TEST_F(BehaviorCall, IndependentNativeConsumersUseThePublishedTable) {
    const void *table = &api;
    EXPECT_EQ(BML_GetInterface(BML_BEHAVIOR_INTERFACE_ID, 2, &table), BML_OK);
    EXPECT_EQ(table, &api);
    EXPECT_EQ(BML_BehaviorCheck(&api), BML_OK);
    host.CK()->m_BehaviorContext.DeltaTime = 16.f;
    EXPECT_EQ(CheckBehaviorC(&api, mod.Context, probe), 0) << "C consumer line";
    EXPECT_EQ(CheckBehaviorCpp(&api, mod.Context, probe), 0) << "C++ consumer line";
}

TEST_F(BehaviorCall, CheckAndFirstStepNeverContinueOrLeaveDetachedObjects) {
    ASSERT_EQ(Input(-1), BML_OK);
    const int old = host.CK()->GetObjectsCountByClassID(CKCID_BEHAVIOR);
    const int literals = host.CK()->GetObjectsCountByClassID(CKCID_PARAMETERLOCAL);
    ASSERT_EQ(api.Validate(mod.Context, &req), BML_OK);
    EXPECT_EQ(probeExecutions, 0);
    EXPECT_EQ(api.Call(mod.Context, &req, &result), BML_ERROR_REQUIRES_CONTINUATION);
    EXPECT_EQ(result, 0u);
    EXPECT_EQ(probeExecutions, 1);
    EXPECT_EQ(host.CK()->GetObjectsCountByClassID(CKCID_BEHAVIOR), old);
    EXPECT_EQ(host.CK()->GetObjectsCountByClassID(CKCID_PARAMETERLOCAL), literals);
    BML::GraphRuntime::Drain();
    EXPECT_EQ(probeExecutions, 1);
}

TEST_F(BehaviorCall, RejectsBadLayoutsTargetsAndRecycledCallersBeforeExecution) {
    ASSERT_EQ(Input(7), BML_OK);
    --req.StructSize;
    EXPECT_EQ(api.Call(mod.Context, &req, &result), BML_ERROR_INVALID_PARAMETER);
    ++req.StructSize;
    req.HasOwner = 1;
    EXPECT_EQ(api.Call(mod.Context, &req, &result), BML_ERROR_INVALID_OWNER);
    req.HasOwner = 0;
    req.Owner = {11, 12, 13};
    EXPECT_EQ(api.Validate(mod.Context, &req), BML_ERROR_INVALID_PARAMETER);
    req.Owner = {};
    ASSERT_EQ(api.SetPolicy(req.Description, BML_BEHAVIOR_OWNER_REQUIRED), BML_OK);
    EXPECT_EQ(api.Validate(mod.Context, &req), BML_ERROR_INVALID_OWNER);
    ASSERT_EQ(api.SetPolicy(req.Description, BML_BEHAVIOR_OWNER_OPTIONAL), BML_OK);
    ASSERT_EQ(api.SetTarget(req.Description, {11, 12, 13}), BML_OK);
    EXPECT_EQ(api.Call(mod.Context, &req, &result), BML_ERROR_INVALID_TARGET);
    for (auto reserved : {PHYSICS_RT_PHYSICSFORCE, VT_NARRATIVES_OBJECTLOAD}) {
        BML_BehaviorRequest r{};
        r.StructSize = sizeof r;
        ASSERT_EQ(api.CreateBlock({reserved.d1, reserved.d2}, &r.Description), BML_OK);
        EXPECT_EQ(api.Validate(mod.Context, &r), BML_ERROR_ACCESS_DENIED);
        EXPECT_EQ(api.Call(mod.Context, &r, &result), BML_ERROR_ACCESS_DENIED);
        EXPECT_EQ(api.Release(0, r.Description), BML_OK);
    }
    EXPECT_EQ(result, 0u);
    EXPECT_EQ(probeExecutions, 0);
}

TEST_F(BehaviorCall, RejectsUnsupportedSnapshotBeforeAnySideEffect) {
    ASSERT_EQ(api.Release(0, req.Description), BML_OK);
    const BML_BehaviorGuid id{UnsupportedOutputId.d1, UnsupportedOutputId.d2};
    ASSERT_EQ(api.CreateBlock(id, &req.Description), BML_OK);
    EXPECT_EQ(api.Validate(mod.Context, &req), BML_ERROR_TYPE_MISMATCH);
    EXPECT_EQ(api.Call(mod.Context, &req, &result), BML_ERROR_TYPE_MISMATCH);
    EXPECT_EQ(result, 0u);
    EXPECT_EQ(probeExecutions, 0);
}

TEST_F(BehaviorCall, ExtractOnceAndPreserveStrictReadFailures) {
    ASSERT_EQ(Input(8), BML_OK);

    struct State {
        int calls{}, releases{};
        BML_BehaviorHandle borrowed{}, retained{};
    } state;

    req.UserData = &state;
    req.Release = [](void *p) { ++static_cast<State *>(p)->releases; };
    req.Extract = [](void *p, BML_ModContextHandle ctx, BML_BehaviorHandle raw,
                     BML_BehaviorEmit emit, void *sink) -> int {
        auto &s = *static_cast<State *>(p);
        ++s.calls;
        s.borrowed = raw;
        if (s.calls == 2)
            return BML_ERROR_NOT_FOUND;
        const auto &a = BML::BehaviorRuntime::Calls();
        int32_t value{};
        size_t bytes = sizeof value;
        if (int rc =
                a.GetOutput(ctx, raw, BML_BehaviorIndex(0), BML_BehaviorIntType(), &value, &bytes))
            return rc;
        if (int rc = a.Retain(ctx, raw))
            return rc;
        s.retained = raw;
        ++value;
        BML_BehaviorValue v{BML_BehaviorIntType(), &value, sizeof value};
        return emit(sink, &v);
    };
    EXPECT_EQ(api.Validate(mod.Context, &req), BML_OK);
    EXPECT_EQ(state.calls, 0);
    ASSERT_EQ(api.Call(mod.Context, &req, &result), BML_OK);
    for (int i = 0; i < 2; ++i) {
        int32_t n{};
        size_t size = sizeof n;
        EXPECT_EQ(api.ReadValue(mod.Context, result, BML_BehaviorIntType(), &n, &size), BML_OK);
        EXPECT_EQ(n, 17);
        EXPECT_EQ(api.GetOutput(mod.Context, result, BML_BehaviorIndex(0), BML_BehaviorIntType(),
                                &n, &size),
                  BML_ERROR_INVALID_HANDLE);
        EXPECT_EQ(api.GetOutput(mod.Context, state.retained, BML_BehaviorIndex(0),
                                BML_BehaviorIntType(), &n, &size),
                  BML_OK);
        EXPECT_EQ(n, 16);
    }
    EXPECT_EQ(state.calls, 1);
    EXPECT_EQ(api.Release(mod.Context, state.retained), BML_OK);
    BML_BehaviorHandle failed = 1234;
    EXPECT_EQ(api.Call(mod.Context, &req, &failed), BML_ERROR_NOT_FOUND);
    EXPECT_EQ(failed, 0u);
    EXPECT_EQ(state.calls, 2);
    EXPECT_EQ(state.releases, 0);
    uint32_t valid = 1;
    EXPECT_EQ(api.IsValid(mod.Context, state.borrowed, &valid), BML_OK);
    EXPECT_EQ(valid, 0u);
}

TEST_F(BehaviorCall, RejectsCrossOwnerWorkerAndRetiredHandles) {
    ASSERT_EQ(Input(13), BML_OK);
    auto ctx = mod.Context;
    int worker = BML_OK;
    std::thread t([&] { worker = api.Call(ctx, &req, &result); });
    t.join();
    EXPECT_EQ(worker, BML_ERROR_WRONG_THREAD);
    EXPECT_EQ(probeExecutions, 0);
    ASSERT_EQ(api.Call(ctx, &req, &result), BML_OK);
    auto other = host.LoadBuiltinMod("ballsticky");
    EXPECT_EQ(api.Release(other.Context, result), BML_ERROR_INVALID_HANDLE);
    EXPECT_EQ(api.Retain(ctx, req.Description), BML_ERROR_INVALID_HANDLE);
    EXPECT_EQ(api.Release(0, result), BML_ERROR_INVALID_HANDLE);
    EXPECT_EQ(api.Retain(ctx, result), BML_OK);
    host.UnloadMod(mod);
    uint32_t active{};
    EXPECT_NE(api.OutputActive(ctx, result, BML_BehaviorIndex(0), &active), BML_OK);
    EXPECT_NE(api.OutputActive(other.Context, result, BML_BehaviorIndex(0), &active), BML_OK);
    EXPECT_NE(api.Validate(ctx, &req), BML_OK);
    host.UnloadMod(other);
    EXPECT_EQ(probeExecutions, 1);
}

TEST_F(BehaviorCall, ExplicitOwnerDoesNotReplaceTargetAndNoSignalIsSuccess) {
    auto *a = host.CK()->CreateObject(CKCID_3DOBJECT, const_cast<char *>("Parent"));
    auto *b = host.CK()->CreateObject(CKCID_3DOBJECT, const_cast<char *>("Target"));
    ASSERT_TRUE(a && b);
    auto parent = host.Host().ObjectRefs().Issue(a);
    auto target = host.Host().ObjectRefs().Issue(b);
    ASSERT_TRUE(parent.Domain && target.Domain);
    snapshotRuns = 0;
    ASSERT_EQ(api.Release(0, req.Description), BML_OK);
    ASSERT_EQ(api.CreateBlock({SnapshotId.d1, SnapshotId.d2}, &req.Description), BML_OK);
    ASSERT_EQ(api.SetPolicy(req.Description, BML_BEHAVIOR_OWNER_TARGET), BML_OK);
    ASSERT_EQ(api.SetTarget(req.Description, target), BML_OK);
    req.HasOwner = 1;
    req.Owner = parent;
    auto ctx = mod.Context;
    uint32_t on = 1;
    BML_BehaviorValue switchValue{BML_BehaviorBoolType(), &on, sizeof on};
    ASSERT_EQ(Input(0), BML_OK);
    ASSERT_EQ(api.SetSetting(req.Description, BML_BehaviorName("Switch"), &switchValue), BML_OK);
    ASSERT_EQ(api.RefreshBlock(req.Description), BML_OK);
    int count = 17;
    BML_BehaviorValue v{BML_BehaviorIntType(), &count, sizeof count};
    ASSERT_EQ(api.SetLocal(req.Description, BML_BehaviorName("Count"), &v), BML_OK);
    ASSERT_EQ(api.Validate(ctx, &req), BML_OK);
    EXPECT_EQ(snapshotRuns, 0);
    ASSERT_EQ(api.Call(ctx, &req, &result), BML_OK);
    EXPECT_EQ(snapshotRuns, 1);
    uint32_t signal = 1;
    EXPECT_EQ(api.OutputActive(ctx, result, BML_BehaviorName("Done"), &signal),
              BML_ERROR_AMBIGUOUS);
    EXPECT_EQ(api.OutputActive(ctx, result, BML_BehaviorIndex(0), &signal), BML_OK);
    EXPECT_EQ(signal, 0u);
    BML_ObjectRef ref{};
    size_t bytes = sizeof ref;
    EXPECT_EQ(
        api.GetOutput(ctx, result, BML_BehaviorName("Who"), BML_BehaviorObjectType(), &ref, &bytes),
        BML_ERROR_AMBIGUOUS);
    auto read = [&](int index) {
        EXPECT_EQ(api.GetOutput(ctx, result, BML_BehaviorIndex(index), BML_BehaviorObjectType(),
                                &ref, &bytes),
                  BML_OK);
        return host.Host().ObjectRefs().Resolve(ref);
    };
    EXPECT_EQ(read(0), a);
    EXPECT_EQ(read(1), b);
    EXPECT_EQ(api.Release(ctx, result), BML_OK);
    req.HasOwner = 0;
    req.Owner = {};
    ASSERT_EQ(Input(1), BML_OK);
    ASSERT_EQ(api.Call(ctx, &req, &result), BML_OK);
    EXPECT_EQ(read(0), b);
    EXPECT_EQ(read(1), b);
    for (unsigned i = 0; i < 2; ++i) {
        EXPECT_EQ(api.OutputActive(ctx, result, BML_BehaviorIndex(i), &signal), BML_OK);
        EXPECT_EQ(signal, 1u);
    }
    host.CK()->DestroyObject(b);
    EXPECT_EQ(read(1), nullptr);
    EXPECT_EQ(api.Validate(ctx, &req), BML_ERROR_INVALID_TARGET);
    EXPECT_EQ(snapshotRuns, 2);
}

TEST_F(BehaviorCall, RefusesUnsafeConversionsAndNeverReplaysAfterFailure) {
    ASSERT_EQ(Input(8388609), BML_OK);
    ASSERT_EQ(api.Call(mod.Context, &req, &result), BML_OK);
    float f = -9;
    size_t bytes = sizeof f;
    EXPECT_EQ(api.GetOutput(mod.Context, result, BML_BehaviorIndex(0), BML_BehaviorFloatType(), &f,
                            &bytes),
              BML_OK);
    EXPECT_EQ(f, 16777218.0f);
    float huge = 2147483648.0f;
    BML_BehaviorValue bad{BML_BehaviorFloatType(), &huge, sizeof huge};
    ASSERT_EQ(api.SetPin(req.Description, BML_BehaviorIndex(0), &bad), BML_OK);
    EXPECT_EQ(api.Validate(mod.Context, &req), BML_ERROR_TYPE_MISMATCH);
    BML_BehaviorHandle none = 1;
    EXPECT_EQ(api.Call(mod.Context, &req, &none), BML_ERROR_TYPE_MISMATCH);
    EXPECT_EQ(none, 0u);
    EXPECT_EQ(probeExecutions, 1);
}

TEST_F(BehaviorCall, DuplicateEmissionFailsEvenWhenTheExtractorIgnoresIt) {
    ASSERT_EQ(Input(5), BML_OK);
    req.Extract = [](void *, BML_ModContextHandle, BML_BehaviorHandle, BML_BehaviorEmit emit,
                     void *sink) {
        int32_t n = 55;
        BML_BehaviorValue v{BML_BehaviorIntType(), &n, sizeof n};
        EXPECT_EQ(emit(sink, &v), BML_OK);
        EXPECT_EQ(emit(sink, &v), BML_ERROR_INVALID_PARAMETER);
        return BML_OK;
    };
    EXPECT_EQ(api.Call(mod.Context, &req, &result), BML_ERROR_INVALID_PARAMETER);
    EXPECT_EQ(result, 0u);
    EXPECT_EQ(probeExecutions, 1);
}

TEST_F(BehaviorCall, OnlyTheEffectiveObjectInputIsResolved) {
    auto *obj = host.CK()->CreateObject(CKCID_3DOBJECT, const_cast<char *>("Valid"));
    ASSERT_NE(obj, nullptr);
    const auto valid = host.Host().ObjectRefs().Issue(obj);
    auto stale = valid;
    ++stale.Generation;
    ASSERT_EQ(api.Release(0, req.Description), BML_OK);
    ASSERT_EQ(api.CreateBlock({SnapshotId.d1, SnapshotId.d2}, &req.Description), BML_OK);
    ASSERT_EQ(api.SetTarget(req.Description, valid), BML_OK);
    ASSERT_EQ(api.SetPolicy(req.Description, BML_BEHAVIOR_OWNER_TARGET), BML_OK);
    ASSERT_EQ(Input(2), BML_OK);
    BML_BehaviorValue v{BML_BehaviorObjectType(), &stale, sizeof stale};
    ASSERT_EQ(api.SetPin(req.Description, BML_BehaviorName("Reference"), &v), BML_OK);
    v.Data = &valid;
    ASSERT_EQ(api.SetPin(req.Description, BML_BehaviorIndex(1), &v), BML_OK);
    const auto ctx = mod.Context;
    snapshotRuns = 0;
    EXPECT_EQ(api.Validate(ctx, &req), BML_OK);
    ASSERT_EQ(api.Call(ctx, &req, &result), BML_OK);
    EXPECT_EQ(snapshotRuns, 1);
    v.Data = &stale;
    ASSERT_EQ(api.SetPin(req.Description, BML_BehaviorName("Reference"), &v), BML_OK);
    EXPECT_EQ(api.Validate(ctx, &req), BML_ERROR_OBJECT_INVALID);
    BML_BehaviorHandle rejected{};
    EXPECT_EQ(api.Call(ctx, &req, &rejected), BML_ERROR_OBJECT_INVALID);
    EXPECT_EQ(rejected, 0u);
    EXPECT_EQ(snapshotRuns, 1);
}

TEST_F(BehaviorCall, DeniesInvocationDuringGraphMutationWithoutBorrowingTheNewDescription) {
    ASSERT_EQ(Input(19), BML_OK);
    auto graph = BML::Context(mod.Context).Behavior();
    auto *script = CKBehavior::Cast(host.CK()->CreateObject(CKCID_BEHAVIOR));
    ASSERT_TRUE(script);
    script->UseGraph();
    script->SetType(CKBEHAVIORTYPE_SCRIPT);
    bool attempted = false;
    auto snap = graph.Inspect(host.Host().ObjectRefs().Issue(script));
    ASSERT_TRUE(snap);
    auto draft = snap->Edit();
    ASSERT_EQ(BML_OK, BML::GraphRuntime::Extend(draft, [&](uint64_t) {
                  attempted = true;
                  EXPECT_EQ(api.Validate(mod.Context, &req), BML_ERROR_BUSY);
                  EXPECT_EQ(api.Call(mod.Context, &req, &result), BML_ERROR_BUSY);
                  EXPECT_EQ(result, 0u);
                  return BML_ERROR_FAIL;
              }));
    auto edit = graph.Commit(draft);
    EXPECT_TRUE(attempted);
    EXPECT_FALSE(edit);
    EXPECT_EQ(probeExecutions, 0);
    ASSERT_EQ(api.Call(mod.Context, &req, &result), BML_OK);
    EXPECT_EQ(probeExecutions, 1);
}

TEST_F(BehaviorCall, KnownContinuationIsRejectedBeforeExecution) {
    auto id = VT_LOGICS_KEEPACTIVE;
    ASSERT_EQ(api.Release(0, req.Description), BML_OK);
    ASSERT_EQ(api.CreateBlock({id.d1, id.d2}, &req.Description), BML_OK);
    ASSERT_EQ(api.SetEntry(req.Description, BML_BehaviorName("In")), BML_OK);
    EXPECT_EQ(api.Validate(mod.Context, &req), BML_ERROR_REQUIRES_CONTINUATION);
    EXPECT_EQ(api.Call(mod.Context, &req, &result), BML_ERROR_REQUIRES_CONTINUATION);
    EXPECT_EQ(result, 0u);
    ASSERT_EQ(api.SetEntry(req.Description, BML_BehaviorName("Stop")), BML_OK);
    EXPECT_EQ(api.Validate(mod.Context, &req), BML_OK);
}

TEST_F(BehaviorCall, NonEmittingExtractorReturnsValidHandleAndNullKeyFailsInvalidParameter) {
    ASSERT_EQ(Input(6), BML_OK);
    int extractedCalls = 0;
    req.UserData = &extractedCalls;
    req.Extract = [](void *p, BML_ModContextHandle ctx, BML_BehaviorHandle raw, BML_BehaviorEmit,
                     void *) -> int {
        ++*static_cast<int *>(p);
        const auto &a = BML::BehaviorRuntime::Calls();
        int32_t out = 0;
        size_t bytes = sizeof out;
        if (int rc =
                a.GetOutput(ctx, raw, BML_BehaviorIndex(0), BML_BehaviorIntType(), &out, &bytes))
            return rc;
        EXPECT_EQ(out, 12);
        return BML_OK;
    };
    ASSERT_EQ(api.Call(mod.Context, &req, &result), BML_OK);
    EXPECT_EQ(extractedCalls, 1);
    ASSERT_NE(result, 0u);

    uint32_t valid = 0;
    EXPECT_EQ(api.IsValid(mod.Context, result, &valid), BML_OK);
    EXPECT_EQ(valid, 1u);

    int32_t dummy = 0;
    size_t bytes = sizeof dummy;
    EXPECT_EQ(api.ReadValue(mod.Context, result, BML_BehaviorIntType(), &dummy, &bytes),
              BML_ERROR_TYPE_MISMATCH);
    EXPECT_EQ(api.ReadValue(mod.Context, result, BML_BehaviorGuid{0, 0}, nullptr, &bytes),
              BML_ERROR_TYPE_MISMATCH);
    EXPECT_EQ(
        api.GetOutput(mod.Context, result, BML_BehaviorIndex(0), BML_BehaviorIntType(), &dummy, &bytes),
        BML_ERROR_INVALID_HANDLE);
    EXPECT_EQ(api.Release(mod.Context, result), BML_OK);
    result = 0;

    // Null const char* keys in C++ SDK must fail with BML_ERROR_INVALID_PARAMETER.
    auto service = BML::Context(mod.Context).Behavior();
    const char *nullName = nullptr;
    auto badBlock = BML::Block(probe).Pin(nullName, 3);
    EXPECT_EQ(service.Validate(badBlock).Code(), BML_ERROR_INVALID_PARAMETER);
    auto goodCall = service.Call(BML::Block(probe).Pin(0, 3));
    ASSERT_TRUE(goodCall);
    EXPECT_EQ(goodCall->Out(nullName).Code(), BML_ERROR_INVALID_PARAMETER);
    EXPECT_EQ(goodCall->Get<int32_t>(nullName).Code(), BML_ERROR_INVALID_PARAMETER);
}
