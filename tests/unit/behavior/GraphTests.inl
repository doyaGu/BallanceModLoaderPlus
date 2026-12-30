extern "C" int BML_CDECL CheckBehaviorGraphC(const BML_BehaviorInterface *, BML_ModContextHandle,
                                             BML_BehaviorGuid);
extern "C" int BML_CDECL CheckBehaviorGraphCpp(const BML_BehaviorInterface *, BML_ModContextHandle,
                                               BML_BehaviorGuid, AdvanceFn);

TEST_F(BehaviorCall, NativeGraphConsumersBuildAgainstTheSameTable) {
    EXPECT_EQ(CheckBehaviorGraphC(&api, mod.Context, probe), 0) << "C graph consumer line";
    EXPECT_EQ(CheckBehaviorGraphCpp(
                  &api, mod.Context, probe, +[] { BML::BehaviorRuntime::Advance(); }),
              0)
        << "C++ graph consumer line";
}

class BehaviorGraph : public BehaviorRun {
protected:
    Id graph{}, block{}, entry{}, done{};
    std::vector<Id> symbols;

    Id Keep(Id id) {
        if (id)
            symbols.push_back(id);
        return id;
    }

    Id Root(uint32_t kind, const char *name, BML_BehaviorGuid type = {},
            const BML_BehaviorValue *initial = nullptr) {
        Id id{};
        EXPECT_EQ(api.AddGraphPort(0, graph, 0, kind, name, type, initial, &id), BML_OK);
        return Keep(id);
    }

    void SetUp() override {
        ASSERT_NO_FATAL_FAILURE(BehaviorCall::SetUp());
        ctx = mod.Context;
        streamExecutions = snapshotRuns = 0;
        block = Keep(req.Description);
        ASSERT_EQ(api.CreateGraph("Test", &req.Description), BML_OK);
        graph = req.Description;
        entry = Root(BML_BEHAVIOR_IN, "Go");
        done = Root(BML_BEHAVIOR_OUT, "Done");
    }

    void TearDown() override {
        for (auto id : symbols)
            EXPECT_EQ(api.Release(0, id), BML_OK);
        BehaviorCall::TearDown();
    }

    Id Add(Id description) {
        Id node{};
        EXPECT_EQ(api.Add(0, graph, description, &node), BML_OK);
        return Keep(node);
    }

    Id Slot(Id node, uint32_t kind, unsigned i = 0) {
        Id id{};
        EXPECT_EQ(api.Port(0, node, kind, BML_BehaviorIndex(i), &id), BML_OK);
        return Keep(id);
    }

    Id Flow(Id from, Id to, int delay = 0, unsigned mode = BML_BEHAVIOR_NORMAL) {
        Id id{};
        EXPECT_EQ(api.Flow(0, graph, from, to, delay, mode, &id), BML_OK);
        return Keep(id);
    }

    Id Local(const char *name, int32_t n, uint32_t access) {
        Id id{};
        BML_BehaviorValue value{BML_BehaviorIntType(), &n, sizeof n};
        EXPECT_EQ(api.AddLocal(0, graph, name, &value, access, &id), BML_OK);
        return Keep(id);
    }

    int Read(Id port) {
        int32_t n{};
        size_t bytes = sizeof n;
        EXPECT_EQ(api.ReadValue(ctx, port, BML_BehaviorIntType(), &n, &bytes), BML_OK);
        return n;
    }
};

TEST_F(BehaviorGraph, StructuralRejectionsLeaveTheGraphUnchangedAndCopiesOwnTheirSymbols) {
    auto a = Add(block), b = Add(block);
    auto ai = Slot(a, BML_BEHAVIOR_IN), ao = Slot(a, BML_BEHAVIOR_OUT);
    auto bi = Slot(b, BML_BEHAVIOR_IN), bo = Slot(b, BML_BEHAVIOR_OUT);
    Id bad{};
    EXPECT_NE(api.Add(0, block, block, &bad), BML_OK);
    EXPECT_NE(api.Flow(0, graph, done, ai, 0, BML_BEHAVIOR_NORMAL, &bad), BML_OK);
    EXPECT_NE(api.Flow(0, graph, ao, entry, 0, BML_BEHAVIOR_NORMAL, &bad), BML_OK);
    EXPECT_NE(api.Flow(0, graph, ao, bi, -1, BML_BEHAVIOR_ALLOW_CYCLE, &bad), BML_OK);
    Flow(ao, bi, 3);
    EXPECT_NE(api.Flow(0, graph, bo, ai, 0, BML_BEHAVIOR_NORMAL, &bad), BML_OK);
    Id copy{};
    ASSERT_EQ(api.CopyDescription(graph, &copy), BML_OK);
    Keep(copy);
    EXPECT_NE(api.Flow(0, copy, bo, ai, 0, BML_BEHAVIOR_ALLOW_CYCLE, &bad), BML_OK);
    auto loop = Flow(bo, ai, 0, BML_BEHAVIOR_ALLOW_CYCLE); // Never execute a zero-delay loop.
    size_t count{};
    ASSERT_EQ(api.Count(0, copy, BML_BEHAVIOR_NODES, &count), BML_OK);
    EXPECT_EQ(count, 2u);
    ASSERT_EQ(api.Count(0, copy, BML_BEHAVIOR_LINKS, &count), BML_OK);
    EXPECT_EQ(count, 1u);
    ASSERT_EQ(api.Count(0, graph, BML_BEHAVIOR_LINKS, &count), BML_OK);
    EXPECT_EQ(count, 2u);
    Id edge{};
    ASSERT_EQ(api.At(0, copy, BML_BEHAVIOR_LINKS, 0, &edge), BML_OK);
    Keep(edge);
    for (Id link : {edge, loop}) {
        Id from{}, to{};
        int32_t delay{};
        ASSERT_EQ(api.LinkInfo(0, link, &from, &to, &delay), BML_OK);
        Keep(from);
        Keep(to);
        EXPECT_EQ(delay, link == edge ? 3 : 0);
    }
    Id updated{};
    ASSERT_EQ(api.RefreshNode(0, graph, a, &updated), BML_OK);
    Keep(updated);
    uint32_t valid{};
    EXPECT_EQ(api.IsValid(0, ai, &valid), BML_OK);
    EXPECT_EQ(valid, 0u);
    EXPECT_NE(Slot(updated, BML_BEHAVIOR_IN), 0u);
}

TEST_F(BehaviorGraph, SharingBindingAndPropagationHaveDistinctDirections) {
    auto a = Add(block), b = Add(block);
    auto ai = Slot(a, BML_BEHAVIOR_PIN), bi = Slot(b, BML_BEHAVIOR_PIN);
    auto ao = Slot(a, BML_BEHAVIOR_POUT), bo = Slot(b, BML_BEHAVIOR_POUT);
    auto gain = Local("Gain", 5, BML_BEHAVIOR_READ_WRITE);
    auto frozen = Local("Constant", 8, BML_BEHAVIOR_READ_ONLY);
    Local("Private", 11, BML_BEHAVIOR_PRIVATE);
    auto output = Root(BML_BEHAVIOR_POUT, "Result", BML_BehaviorIntType());
    ASSERT_EQ(api.ShareTo(0, graph, ai, bi), BML_OK);
    EXPECT_NE(api.ShareTo(0, graph, bi, ai), BML_OK);
    ASSERT_EQ(api.Disconnect(0, graph, bi), BML_OK);
    ASSERT_EQ(api.BindTo(0, graph, gain, ai), BML_OK);
    ASSERT_EQ(api.BindTo(0, graph, ao, bi), BML_OK);
    EXPECT_NE(api.BindTo(0, graph, frozen, ai), BML_OK);
    int32_t n = 30;
    BML_BehaviorValue value{BML_BehaviorIntType(), &n, sizeof n};
    EXPECT_NE(api.Set(0, graph, ai, &value), BML_OK);
    ASSERT_EQ(api.Push(0, graph, bo, output), BML_OK);
    Flow(entry, Slot(a, BML_BEHAVIOR_IN));
    Flow(Slot(a, BML_BEHAVIOR_OUT), Slot(b, BML_BEHAVIOR_IN));
    Flow(Slot(b, BML_BEHAVIOR_OUT), done);
    ASSERT_EQ(api.Spawn(ctx, &req, &result), BML_OK);
    Id rw = Port(result, BML_BEHAVIOR_LOCAL), ro = Port(result, BML_BEHAVIOR_LOCAL, 1);
    Id pout = Port(result, BML_BEHAVIOR_POUT), denied{};
    EXPECT_EQ(api.Port(ctx, result, BML_BEHAVIOR_LOCAL, BML_BehaviorName("Private"), &denied),
              BML_ERROR_ACCESS_DENIED);
    EXPECT_EQ(Write(ro, 13), BML_ERROR_ACCESS_DENIED);
    EXPECT_EQ(Read(ro), 8);
    ASSERT_EQ(api.Activate(ctx, result, BML_BehaviorIndex(0), 0), BML_OK);
    Advance();
    EXPECT_EQ(Read(pout), 20);
    EXPECT_EQ(Read(rw), 5);
    ASSERT_EQ(Write(rw, 7), BML_OK);
    EXPECT_EQ(Read(pout), 20); // Push happens on propagation, not on a Local write.
    ASSERT_EQ(api.Activate(ctx, result, BML_BehaviorIndex(0), 0), BML_OK);
    Advance();
    EXPECT_EQ(Read(pout), 28);
    for (Id id : {rw, ro, pout})
        EXPECT_EQ(api.Release(ctx, id), BML_OK);
}

TEST_F(BehaviorGraph, DisconnectAndRebindResolveTheSameInputByNameAndIndex) {
    auto n = Add(block);
    auto byIndex = Slot(n, BML_BEHAVIOR_PIN);
    Id byName{};
    ASSERT_EQ(api.Port(0, n, BML_BEHAVIOR_PIN, BML_BehaviorName("Number"), &byName), BML_OK);
    Keep(byName);
    auto oldSource = Local("Old", 4, BML_BEHAVIOR_PRIVATE);
    auto newSource = Local("New", 9, BML_BEHAVIOR_PRIVATE);
    ASSERT_EQ(api.BindTo(0, graph, oldSource, byName), BML_OK);
    ASSERT_EQ(api.Disconnect(0, graph, byIndex), BML_OK);
    ASSERT_EQ(api.BindTo(0, graph, newSource, byIndex), BML_OK);
    auto sink = Root(BML_BEHAVIOR_POUT, "Value", BML_BehaviorIntType());
    ASSERT_EQ(api.Push(0, graph, Slot(n, BML_BEHAVIOR_POUT), sink), BML_OK);
    Flow(entry, Slot(n, BML_BEHAVIOR_IN));
    Flow(Slot(n, BML_BEHAVIOR_OUT), done);
    ASSERT_EQ(api.Validate(ctx, &req), BML_OK);
    ASSERT_EQ(api.Call(ctx, &req, &result), BML_OK);
    EXPECT_EQ(Output(result), 18);
}

TEST_F(BehaviorGraph, DelayedBranchesCompleteAtTheLastExitAndNeverStartDisconnectedNodes) {
    Id early = Add(block), late = Add(block);
    Add(block);
    auto last = Root(BML_BEHAVIOR_OUT, "Last");
    auto amount = Local("Amount", 12, BML_BEHAVIOR_PRIVATE);
    for (Id node : {early, late})
        ASSERT_EQ(api.BindTo(0, graph, amount, Slot(node, BML_BEHAVIOR_PIN)), BML_OK);
    Flow(entry, Slot(early, BML_BEHAVIOR_IN), 1);
    Flow(entry, Slot(late, BML_BEHAVIOR_IN), 2);
    Flow(Slot(early, BML_BEHAVIOR_OUT), done);
    Flow(Slot(late, BML_BEHAVIOR_OUT), last, 1);
    ASSERT_EQ(api.Validate(ctx, &req), BML_OK);
    EXPECT_EQ(api.Call(ctx, &req, &result), BML_ERROR_REQUIRES_CONTINUATION);
    EXPECT_EQ(probeExecutions, 0);
    first.fn = [this](Id, Id out, BML_Subscription) {
        uint32_t a{}, b{};
        EXPECT_EQ(api.OutputActive(ctx, out, BML_BehaviorIndex(0), &a), BML_OK);
        EXPECT_EQ(api.OutputActive(ctx, out, BML_BehaviorIndex(1), &b), BML_OK);
        progress.push_back(int(a + 2 * b));
        return BML_OK;
    };
    ASSERT_EQ(api.Start(ctx, &req, &first.sub, &result, nullptr), BML_OK);
    EXPECT_EQ(probeExecutions, 0);
    Advance();
    EXPECT_EQ(probeExecutions, 1);
    EXPECT_EQ(progress, (std::vector<int>{1}));
    Status(result, BML_BEHAVIOR_RUNNING, BML_ERROR_NOT_READY);
    Advance();
    EXPECT_EQ(probeExecutions, 2);
    EXPECT_EQ(first.calls, 1);
    Status(result, BML_BEHAVIOR_RUNNING, BML_ERROR_NOT_READY);
    Advance();
    EXPECT_EQ(progress, (std::vector<int>{1, 2}));
    Id summary{};
    ASSERT_EQ(api.TaskResult(ctx, result, &summary), BML_OK);
    for (unsigned i : {0u, 1u}) {
        uint32_t active{};
        EXPECT_EQ(api.OutputActive(ctx, summary, BML_BehaviorIndex(i), &active), BML_OK);
        EXPECT_EQ(active, 1u);
    }
    EXPECT_EQ(api.Release(ctx, summary), BML_OK);
    EXPECT_EQ(probeExecutions, 2);
}

TEST_F(BehaviorGraph, FailingChildCannotTurnIntoASuccessfulSilentGraph) {
    Id stream{};
    ASSERT_EQ(api.CreateBlock({StreamId.d1, StreamId.d2}, &stream), BML_OK);
    Keep(stream);
    int n = -1;
    BML_BehaviorValue invalid{BML_BehaviorIntType(), &n, sizeof n};
    ASSERT_EQ(api.SetPin(stream, BML_BehaviorIndex(0), &invalid), BML_OK);
    auto node = Add(stream);
    Flow(entry, Slot(node, BML_BEHAVIOR_IN));
    Flow(Slot(node, BML_BEHAVIOR_OUT), done);
    ASSERT_EQ(api.Validate(ctx, &req), BML_OK);
    ASSERT_EQ(api.Start(ctx, &req, &first.sub, &result, nullptr), BML_OK);
    Status(result, BML_BEHAVIOR_FAILED, BML_ERROR_FAIL);
    Advance();
    EXPECT_EQ(streamExecutions, 1);
    EXPECT_EQ(first.calls, 0);
}

TEST_F(BehaviorGraph, NestedGraphsInheritOneOwnerAndRetainSeparateTargets) {
    auto *owner = host.CK()->CreateObject(CKCID_3DOBJECT, const_cast<char *>("Owner"));
    auto *a = host.CK()->CreateObject(CKCID_3DOBJECT, const_cast<char *>("A"));
    auto *b = host.CK()->CreateObject(CKCID_3DOBJECT, const_cast<char *>("B"));
    ASSERT_TRUE(owner && a && b);
    req.HasOwner = 1;
    req.Owner = host.Host().ObjectRefs().Issue(owner);
    Id leaf{};
    ASSERT_EQ(api.CreateBlock({SnapshotId.d1, SnapshotId.d2}, &leaf), BML_OK);
    Keep(leaf);
    ASSERT_EQ(api.SetPolicy(leaf, BML_BEHAVIOR_OWNER_TARGET), BML_OK);
    int32_t mode = 1;
    BML_BehaviorValue v{BML_BehaviorIntType(), &mode, sizeof mode};
    ASSERT_EQ(api.SetPin(leaf, BML_BehaviorIndex(0), &v), BML_OK);
    ASSERT_EQ(api.SetTarget(leaf, host.Host().ObjectRefs().Issue(a)), BML_OK);
    Id firstNode = Add(leaf);
    ASSERT_EQ(api.SetTarget(leaf, host.Host().ObjectRefs().Issue(b)), BML_OK);
    Id secondNode = Add(leaf);
    Flow(entry, Slot(firstNode, BML_BEHAVIOR_IN));
    Flow(Slot(firstNode, BML_BEHAVIOR_OUT), Slot(secondNode, BML_BEHAVIOR_IN));
    Flow(Slot(secondNode, BML_BEHAVIOR_OUT), done);
    const char *names[] = {"OwnerA", "TargetA", "OwnerB", "TargetB"};
    for (unsigned i = 0; i < 4; ++i) {
        auto port = Slot(i < 2 ? firstNode : secondNode, BML_BEHAVIOR_POUT, i % 2);
        auto dst = Root(BML_BEHAVIOR_POUT, names[i], BML_BehaviorObjectType());
        ASSERT_EQ(api.Push(0, graph, port, dst), BML_OK);
    }

    // Reuse the completed graph as a child. Neither child may pick its own Target as Owner.
    Id child = Keep(graph);
    ASSERT_EQ(api.CreateGraph("Parent", &req.Description), BML_OK);
    graph = req.Description;
    Id nested = Add(child);
    Flow(Root(BML_BEHAVIOR_IN, "Go"), Slot(nested, BML_BEHAVIOR_IN));
    Flow(Slot(nested, BML_BEHAVIOR_OUT), Root(BML_BEHAVIOR_OUT, "Done"));
    for (unsigned i = 0; i < 4; ++i) {
        auto dst = Root(BML_BEHAVIOR_POUT, names[i], BML_BehaviorObjectType());
        ASSERT_EQ(api.Push(0, graph, Slot(nested, BML_BEHAVIOR_POUT, i), dst), BML_OK);
    }
    ASSERT_EQ(api.Validate(ctx, &req), BML_OK);
    EXPECT_EQ(snapshotRuns, 0);
    ASSERT_EQ(api.Call(ctx, &req, &result), BML_OK);
    EXPECT_EQ(snapshotRuns, 2);
    for (unsigned i = 0; i < 4; ++i) {
        BML_ObjectRef ref{};
        size_t bytes = sizeof ref;
        ASSERT_EQ(api.GetOutput(ctx, result, BML_BehaviorName(names[i]), BML_BehaviorObjectType(),
                                &ref, &bytes),
                  BML_OK);
        EXPECT_EQ(host.Host().ObjectRefs().Resolve(ref), i % 2 == 0 ? owner : i == 1 ? a : b);
    }
}

TEST_F(BehaviorGraph, RedirectKeepsDelayAndInsertRunsExactlyOneAdditionalNode) {
    int32_t n = 5;
    BML_BehaviorValue literal{BML_BehaviorIntType(), &n, sizeof n};
    ASSERT_EQ(api.SetPin(block, BML_BehaviorIndex(0), &literal), BML_OK);
    auto a = Add(block), b = Add(block), c = Add(block);
    auto edge = Flow(entry, Slot(a, BML_BEHAVIOR_IN), 2);
    auto input = Slot(b, BML_BEHAVIOR_IN);
    ASSERT_EQ(api.Reconnect(0, graph, edge, entry, input, BML_BEHAVIOR_NORMAL), BML_OK);
    EXPECT_NE(api.Reconnect(0, graph, edge, entry, Slot(a, BML_BEHAVIOR_IN), BML_BEHAVIOR_NORMAL),
              BML_OK);
    auto exit = Flow(Slot(b, BML_BEHAVIOR_OUT), done);
    ASSERT_EQ(api.Insert(0, graph, exit, c), BML_OK);
    ASSERT_EQ(api.Start(ctx, &req, &first.sub, &result, nullptr), BML_OK);
    Advance();
    EXPECT_EQ(probeExecutions, 0);
    Advance();
    EXPECT_EQ(probeExecutions, 2);
    EXPECT_EQ(first.calls, 1);
}

TEST_F(BehaviorGraph, ExplicitFlowCyclePermissionDoesNotPermitPropagationCycles) {
    auto a = Add(block), b = Add(block);
    Flow(Slot(a, BML_BEHAVIOR_OUT), Slot(b, BML_BEHAVIOR_IN));
    Flow(Slot(b, BML_BEHAVIOR_OUT), Slot(a, BML_BEHAVIOR_IN), 1, BML_BEHAVIOR_ALLOW_CYCLE);
    auto ao = Slot(a, BML_BEHAVIOR_POUT), bo = Slot(b, BML_BEHAVIOR_POUT);
    ASSERT_EQ(api.Push(0, graph, ao, bo), BML_OK);
    EXPECT_NE(api.Push(0, graph, bo, ao), BML_OK);
    EXPECT_EQ(probeExecutions, 0);
}

TEST_F(BehaviorGraph, EachAddFreezesItsOwnInputsAndExecutionReclaimsAllCKStorage) {
    int32_t amount = 100;
    BML_BehaviorValue v{BML_BehaviorIntType(), &amount, sizeof amount};
    for (int i = 0; i != 2; ++i) {
        ASSERT_EQ(api.SetPin(block, BML_BehaviorIndex(0), &v), BML_OK);
        auto node = Add(block);
        auto param = Root(BML_BEHAVIOR_POUT, "Repeated", v.Type);
        ASSERT_EQ(api.Push(0, graph, Slot(node, BML_BEHAVIOR_POUT), param), BML_OK);
        Flow(entry, Slot(node, BML_BEHAVIOR_IN));
        amount += 100;
    }
    Id none{};
    EXPECT_EQ(api.Port(0, graph, BML_BEHAVIOR_POUT, BML_BehaviorName("Repeated"), &none),
              BML_ERROR_AMBIGUOUS);
    auto counts = [&] {
        std::vector<int> result;
        for (auto id : {CKCID_BEHAVIOR, CKCID_BEHAVIORIO, CKCID_PARAMETERIN, CKCID_PARAMETEROUT,
                        CKCID_PARAMETERLOCAL})
            result.push_back(host.CK()->GetObjectsCountByClassID(id));
        return result;
    };
    const auto before = counts();
    ASSERT_EQ(api.Validate(ctx, &req), BML_OK);
    EXPECT_EQ(counts(), before);
    ASSERT_EQ(api.Call(ctx, &req, &result), BML_OK);
    EXPECT_EQ(Output(result, 0), 200);
    EXPECT_EQ(Output(result, 1), 400);
    EXPECT_EQ(counts(), before);
    auto bad = Root(BML_BEHAVIOR_POUT, "Flag", BML_BehaviorBoolType());
    Id firstNode{};
    ASSERT_EQ(api.At(0, graph, BML_BEHAVIOR_NODES, 0, &firstNode), BML_OK);
    ASSERT_EQ(api.Push(0, graph, Slot(Keep(firstNode), BML_BEHAVIOR_POUT), bad), BML_OK);
    EXPECT_EQ(api.Validate(ctx, &req), BML_ERROR_TYPE_MISMATCH);
    EXPECT_EQ(api.Call(ctx, &req, &none), BML_ERROR_TYPE_MISMATCH);
    EXPECT_EQ(api.Start(ctx, &req, nullptr, &none, nullptr), BML_ERROR_TYPE_MISMATCH);
    EXPECT_EQ(api.Spawn(ctx, &req, &none), BML_ERROR_TYPE_MISMATCH);
    EXPECT_EQ(none, 0u);
    EXPECT_EQ(probeExecutions, 2);
    EXPECT_EQ(counts(), before);
}

TEST_F(BehaviorGraph, ImmediateAndDelayedParallelEdgesRejectCallBeforeAnySideEffect) {
    auto n = Add(block);
    auto input = Slot(n, BML_BEHAVIOR_IN);
    ASSERT_EQ(
        api.BindTo(0, graph, Local("Value", 5, BML_BEHAVIOR_PRIVATE), Slot(n, BML_BEHAVIOR_PIN)),
        BML_OK);
    Flow(entry, input);
    Flow(entry, input, 1);
    Flow(Slot(n, BML_BEHAVIOR_OUT), done);
    EXPECT_EQ(api.Call(ctx, &req, &result), BML_ERROR_REQUIRES_CONTINUATION);
    EXPECT_EQ(probeExecutions, 0);
    ASSERT_EQ(api.Start(ctx, &req, &first.sub, &result, nullptr), BML_OK);
    EXPECT_EQ(probeExecutions, 1);
    EXPECT_EQ(first.calls, 1);
    Advance();
    EXPECT_EQ(probeExecutions, 2);
    EXPECT_EQ(first.calls, 2);
    EXPECT_EQ(first.released, 1);
}

TEST_F(BehaviorGraph, AllowedZeroDelayLoopExitsThroughSampleInTheSameStep) {
    Id stream{};
    ASSERT_EQ(api.CreateBlock({StreamId.d1, StreamId.d2}, &stream), BML_OK);
    auto n = Add(Keep(stream));
    auto amount = Local("Amount", 100, BML_BEHAVIOR_PRIVATE);
    ASSERT_EQ(api.BindTo(0, graph, amount, Slot(n, BML_BEHAVIOR_PIN)), BML_OK);
    Flow(entry, Slot(n, BML_BEHAVIOR_IN));
    Flow(Slot(n, BML_BEHAVIOR_OUT), Slot(n, BML_BEHAVIOR_IN, 1), 0, BML_BEHAVIOR_ALLOW_CYCLE);
    Flow(Slot(n, BML_BEHAVIOR_OUT, 2), done);
    auto value = Root(BML_BEHAVIOR_POUT, "Final", BML_BehaviorIntType());
    ASSERT_EQ(api.Push(0, graph, Slot(n, BML_BEHAVIOR_POUT), value), BML_OK);
    ASSERT_EQ(api.Call(ctx, &req, &result), BML_OK);
    EXPECT_EQ(streamExecutions, 2);
    EXPECT_EQ(Output(result), 100);
    uint32_t active{};
    EXPECT_EQ(api.OutputActive(ctx, result, BML_BehaviorIndex(0), &active), BML_OK);
    EXPECT_EQ(active, 1u);
    Advance();
    EXPECT_EQ(streamExecutions, 2);
}

TEST_F(BehaviorGraph, BoundGraphInputReadsThroughItsSourceButCannotMutateIt) {
    int32_t n = 0;
    BML_BehaviorValue v{BML_BehaviorIntType(), &n, sizeof n};
    auto pin = Root(BML_BEHAVIOR_PIN, "Input", v.Type, &v);
    auto local = Local("Data", 10, BML_BEHAVIOR_READ_WRITE);
    ASSERT_EQ(api.BindTo(0, graph, local, pin), BML_OK);
    ASSERT_EQ(api.Spawn(ctx, &req, &result), BML_OK);
    auto source = Port(result, BML_BEHAVIOR_LOCAL), bound = Port(result, BML_BEHAVIOR_PIN);
    EXPECT_EQ(Read(bound), 10);
    EXPECT_EQ(Write(bound, 42), BML_ERROR_ACCESS_DENIED);
    EXPECT_EQ(Read(source), 10);
    ASSERT_EQ(Write(source, 20), BML_OK);
    EXPECT_EQ(Read(bound), 20);
    ASSERT_EQ(api.CloseInstance(ctx, result), BML_OK);
    for (auto id : {source, bound}) {
        EXPECT_EQ(Write(id, 30), BML_ERROR_INVALID_HANDLE);
        EXPECT_EQ(api.Release(ctx, id), BML_OK);
    }
}

TEST_F(BehaviorGraph, IncompatibleTargetRejectedBeforeAnyChildRuns) {
    auto *wrong = host.CK()->CreateObject(CKCID_GROUP);
    ASSERT_TRUE(wrong);
    Id leaf{};
    ASSERT_EQ(api.CreateBlock({SnapshotId.d1, SnapshotId.d2}, &leaf), BML_OK);
    Keep(leaf);
    ASSERT_EQ(api.SetTarget(leaf, host.Host().ObjectRefs().Issue(wrong)), BML_OK);
    auto node = Add(leaf);
    Flow(entry, Slot(node, BML_BEHAVIOR_IN));
    EXPECT_EQ(api.Validate(ctx, &req), BML_ERROR_INVALID_TARGET);
    EXPECT_EQ(api.Call(ctx, &req, &result), BML_ERROR_INVALID_TARGET);
    EXPECT_EQ(snapshotRuns, 0);
}

TEST_F(BehaviorGraph, TargetWiringSharesTheOriginalSourceAndRejectsImplicitDowncasts) {
    auto *entity = host.CK()->CreateObject(CKCID_3DOBJECT);
    ASSERT_TRUE(entity);
    auto ref = host.Host().ObjectRefs().Issue(entity);
    Id leaf{};
    ASSERT_EQ(api.CreateBlock({SnapshotId.d1, SnapshotId.d2}, &leaf), BML_OK);
    Keep(leaf);
    int32_t n = 1;
    BML_BehaviorValue v{BML_BehaviorIntType(), &n, sizeof n};
    ASSERT_EQ(api.SetPin(leaf, BML_BehaviorIndex(0), &v), BML_OK);
    auto a = Add(leaf), b = Add(leaf);
    auto target = Slot(a, BML_BEHAVIOR_TARGET);
    BML_BehaviorValue object{BML_BehaviorObjectType(), &ref, sizeof ref};
    ASSERT_EQ(api.Set(0, graph, target, &object), BML_OK);
    ASSERT_EQ(api.ShareTo(0, graph, target, Slot(b, BML_BEHAVIOR_TARGET)), BML_OK);
    auto output = Root(BML_BEHAVIOR_POUT, "Last", object.Type);
    ASSERT_EQ(api.Push(0, graph, Slot(b, BML_BEHAVIOR_POUT, 1), output), BML_OK);
    Flow(entry, Slot(a, BML_BEHAVIOR_IN));
    Flow(Slot(a, BML_BEHAVIOR_OUT), Slot(b, BML_BEHAVIOR_IN));
    ASSERT_EQ(api.Call(ctx, &req, &result), BML_OK);
    BML_ObjectRef returned{};
    size_t size = sizeof returned;
    ASSERT_EQ(api.GetOutput(ctx, result, BML_BehaviorIndex(0), object.Type, &returned, &size),
              BML_OK);
    EXPECT_EQ(host.Host().ObjectRefs().Resolve(returned), entity);
    ASSERT_EQ(api.Push(0, graph, output, Slot(a, BML_BEHAVIOR_POUT)), BML_OK);
    EXPECT_EQ(api.Validate(ctx, &req), BML_ERROR_TYPE_MISMATCH);
    EXPECT_EQ(snapshotRuns, 2);
}

TEST_F(BehaviorGraph, PendingChildOutlivesItsFirstSignalAndSilentGraphCompletes) {
    Id stream{};
    ASSERT_EQ(api.CreateBlock({StreamId.d1, StreamId.d2}, &stream), BML_OK);
    auto node = Add(Keep(stream));
    auto pin = Slot(node, BML_BEHAVIOR_PIN);
    int32_t amount = 80;
    BML_BehaviorValue v{BML_BehaviorIntType(), &amount, sizeof amount};
    ASSERT_EQ(api.Set(0, graph, pin, &v), BML_OK);
    auto value = Root(BML_BEHAVIOR_POUT, "Progress", v.Type);
    ASSERT_EQ(api.Push(0, graph, Slot(node, BML_BEHAVIOR_POUT), value), BML_OK);
    Flow(entry, Slot(node, BML_BEHAVIOR_IN));
    Flow(Slot(node, BML_BEHAVIOR_OUT), done);
    ASSERT_EQ(api.Start(ctx, &req, &first.sub, &result, nullptr), BML_OK);
    EXPECT_EQ(first.calls, 1);
    amount = 0;
    ASSERT_EQ(api.Set(0, graph, pin, &v), BML_OK);
    Id silent{};
    ASSERT_EQ(api.Start(ctx, &req, &second.sub, &silent, nullptr), BML_OK);
    uint32_t state{};
    EXPECT_EQ(api.TaskState(ctx, silent, &state), BML_OK);
    EXPECT_EQ(state, BML_BEHAVIOR_SUCCEEDED);
    EXPECT_EQ(second.calls, 0);
    EXPECT_EQ(api.Release(ctx, silent), BML_OK);
    Advance();
    EXPECT_EQ(api.TaskState(ctx, result, &state), BML_OK);
    EXPECT_EQ(state, BML_BEHAVIOR_RUNNING);
    Advance();
    Id outputs{};
    ASSERT_EQ(api.TaskResult(ctx, result, &outputs), BML_OK);
    EXPECT_EQ(Output(outputs), 80);
    EXPECT_EQ(api.OutputActive(ctx, outputs, BML_BehaviorIndex(0), &state), BML_OK);
    EXPECT_EQ(state, 1u);
    EXPECT_EQ(first.calls, 1);
    EXPECT_EQ(api.Release(ctx, outputs), BML_OK);
}

TEST_F(BehaviorGraph, LosingOwnerClosesEveryPendingBranchAndReclaimsDetachedChildren) {
    auto *owner = host.CK()->CreateObject(CKCID_3DOBJECT);
    ASSERT_TRUE(owner);
    req.HasOwner = 1;
    req.Owner = host.Host().ObjectRefs().Issue(owner);
    auto node = Add(block);
    auto pin = Slot(node, BML_BEHAVIOR_PIN);
    ASSERT_EQ(api.BindTo(0, graph, Local("Amount", 21, BML_BEHAVIOR_PRIVATE), pin), BML_OK);
    Flow(entry, Slot(node, BML_BEHAVIOR_IN), 2);
    Flow(Slot(node, BML_BEHAVIOR_OUT), done);
    const auto before = host.CK()->GetObjectsCountByClassID(CKCID_BEHAVIOR);
    ASSERT_EQ(api.Start(ctx, &req, &first.sub, &result, nullptr), BML_OK);
    ASSERT_EQ(host.CK()->DestroyObject(owner), CK_OK);
    Advance();
    Status(result, BML_BEHAVIOR_FAILED, BML_ERROR_INVALID_OWNER);
    Advance();
    EXPECT_EQ(probeExecutions, 0);
    EXPECT_EQ(first.calls, 0);
    EXPECT_EQ(first.released, 1);
    EXPECT_EQ(host.CK()->GetObjectsCountByClassID(CKCID_BEHAVIOR), before);
}

TEST_F(BehaviorGraph, MultipleEntriesMergeBeforeTheNodeRunsAndOnlyReachableDelaysBlockCall) {
    Id stream{};
    ASSERT_EQ(api.CreateBlock({StreamId.d1, StreamId.d2}, &stream), BML_OK);
    auto n = Add(Keep(stream));
    auto secondary = Root(BML_BEHAVIOR_IN, "Sample");
    auto later = Root(BML_BEHAVIOR_IN, "Later");
    Flow(entry, Slot(n, BML_BEHAVIOR_IN));
    Flow(secondary, Slot(n, BML_BEHAVIOR_IN, 1));
    Flow(later, done, 4);
    ASSERT_EQ(
        api.BindTo(0, graph, Local("Amount", 32, BML_BEHAVIOR_PRIVATE), Slot(n, BML_BEHAVIOR_PIN)),
        BML_OK);
    auto mask = Root(BML_BEHAVIOR_POUT, "Mask", BML_BehaviorIntType());
    ASSERT_EQ(api.Push(0, graph, Slot(n, BML_BEHAVIOR_POUT, 1), mask), BML_OK);
    ASSERT_EQ(api.SetEntry(graph, BML_BehaviorName("Sample")), BML_OK);
    Id outputs{};
    ASSERT_EQ(api.Call(ctx, &req, &outputs), BML_OK);
    EXPECT_EQ(Output(outputs), 2);
    ASSERT_EQ(api.Release(ctx, outputs), BML_OK);
    ASSERT_EQ(api.Spawn(ctx, &req, &result), BML_OK);
    ASSERT_EQ(api.Activate(ctx, result, BML_BehaviorIndex(0), 0), BML_OK);
    ASSERT_EQ(api.Activate(ctx, result, BML_BehaviorIndex(1), 0), BML_OK);
    Advance();
    auto value = Port(result, BML_BEHAVIOR_POUT);
    EXPECT_EQ(Read(value), 3);
    EXPECT_EQ(streamExecutions, 2);
    EXPECT_EQ(api.Release(ctx, value), BML_OK);
    EXPECT_EQ(api.CloseInstance(ctx, result), BML_OK);
    Advance();
    EXPECT_EQ(streamExecutions, 2);
}

TEST_F(BehaviorGraph, MessagePinsValidateByName) {
    for (std::string text : {"Review", "Play"}) {
        BML_BehaviorValue v{BML_BehaviorMessageType(), text.data(), text.size()};
        Root(BML_BEHAVIOR_PIN, text.c_str(), v.Type, &v);
    }
    EXPECT_EQ(api.Validate(ctx, &req), BML_OK);
}

TEST_F(BehaviorGraph, MessagePinReadsBackTheOriginalName) {
    std::string text = "Review";
    BML_BehaviorValue v{BML_BehaviorMessageType(), text.data(), text.size()};
    Root(BML_BEHAVIOR_PIN, "msg", v.Type, &v);
    ASSERT_EQ(api.Spawn(ctx, &req, &result), BML_OK);
    auto pin = Port(result, BML_BEHAVIOR_PIN);
    char out[16]{};
    size_t len = sizeof(out);
    ASSERT_EQ(api.ReadValue(ctx, pin, v.Type, out, &len), BML_OK);
    EXPECT_EQ(std::string(out, len), text);
    EXPECT_EQ(api.Release(ctx, pin), BML_OK);
}

TEST_F(BehaviorGraph, ConsecutiveInputsPreserveEachDelayedOutput) {
    Flow(entry, done, 2);
    Id instance{};
    ASSERT_EQ(api.Spawn(ctx, &req, &instance), BML_OK);
    auto out = Port(instance, BML_BEHAVIOR_OUT, 0);
    for (int frame = 0; frame < 4; ++frame) {
        if (frame < 2)
            ASSERT_EQ(api.Activate(ctx, instance, BML_BehaviorIndex(0), 0), BML_OK);
        Advance();
        uint32_t active{};
        ASSERT_EQ(api.IsActive(ctx, out, &active), BML_OK);
        EXPECT_EQ(active, frame >= 2) << frame;
    }
    EXPECT_EQ(api.Release(ctx, out), BML_OK);
    EXPECT_EQ(api.Release(ctx, instance), BML_OK);
}

TEST_F(BehaviorGraph, KeyRequiresExactSemanticGuid) {
    int32_t code = 12;
    BML_BehaviorValue key{BML_BehaviorKeyType(), &code, sizeof(code)};
    Root(BML_BEHAVIOR_PIN, "K", key.Type, &key);
    ASSERT_EQ(api.Spawn(ctx, &req, &result), BML_OK);
    auto pin = Port(result, BML_BEHAVIOR_PIN);
    int32_t out{};
    size_t size = sizeof(out);
    ASSERT_EQ(api.ReadValue(ctx, pin, key.Type, &out, &size), BML_OK);
    EXPECT_EQ(out, code);
    EXPECT_EQ(api.ReadValue(ctx, pin, BML_BehaviorIntType(), &out, &size), BML_ERROR_TYPE_MISMATCH);
    EXPECT_EQ(api.Release(ctx, pin), BML_OK);
}

TEST_F(BehaviorGraph, RegisteredFixedScalarPreservesItsIdentity) {
    ASSERT_TRUE(host.CK()->GetParameterManager()->GetParameterTypeDescription(CKPGUID_ANGLE));
    float radians = .7f;
    BML_BehaviorValue angle{BML_BehaviorAngleType(), &radians, sizeof(radians)};
    Id local{};
    ASSERT_EQ(api.AddLocal(0, graph, "Angle", &angle, BML_BEHAVIOR_READ_WRITE, &local), BML_OK);
    Keep(local);
    ASSERT_EQ(api.Spawn(ctx, &req, &result), BML_OK);
    auto port = Port(result, BML_BEHAVIOR_LOCAL);
    float out{};
    size_t n = sizeof(out);
    ASSERT_EQ(api.ReadValue(ctx, port, angle.Type, &out, &n), BML_OK);
    EXPECT_FLOAT_EQ(out, radians);
    EXPECT_EQ(api.ReadValue(ctx, port, BML_BehaviorFloatType(), &out, &n), BML_ERROR_TYPE_MISMATCH);
    EXPECT_EQ(api.Release(ctx, port), BML_OK);
}

TEST_F(BehaviorGraph, CustomScalarNeedsARegisteredValueLayout) {
    auto b = BML::Context(ctx).Behavior();
    BML::Guid scalar{0x7c45ad01, 0x1472568b};
    BML::Graph g("Types");
    g.AddInput("Go");
    g.AddPin("Tag", BML::Value::As(scalar, uint32_t{123}));
    g.AddPin("Percent", BML::Value::As(BML_BehaviorPercentageType(), .25f));
    g.AddPin("Key", BML::Value::As(BML_BehaviorKeyType(), 12));
    g.AddPin("Message", BML::Value::As(BML_BehaviorMessageType(), "Play"));
    g.AddPin("Class", BML::Value::As(BML_BehaviorClassIdType(), int(CKCID_3DOBJECT)));
    auto instance = b.Spawn(g);
    ASSERT_TRUE(instance) << instance.Code();
    auto tag = instance->Pin("Tag");
    EXPECT_EQ(tag.Get<uint32_t>(scalar).ValueOr(0), 123u);
    EXPECT_FALSE(tag.Get<int>());
    EXPECT_FALSE(tag.Get<int>(scalar));
    EXPECT_FALSE(tag.Get<uint32_t>(BML_BehaviorKeyType()));
    EXPECT_TRUE(tag.Set(BML::Value::As(scalar, uint32_t{32})));
    EXPECT_EQ(tag.Get<uint32_t>(scalar).ValueOr(0), 32u);
    EXPECT_FLOAT_EQ(instance->Pin("Percent").Get<float>(BML_BehaviorPercentageType()).ValueOr(0), .25f);
    EXPECT_EQ(instance->Pin("Key").Get<int>(BML_BehaviorKeyType()).ValueOr(0), 12);
    EXPECT_FALSE(instance->Pin("Key").Get<float>(BML_BehaviorKeyType()));
    EXPECT_EQ(instance->Pin("Class").Get<int>(BML_BehaviorClassIdType()).ValueOr(-1), CKCID_3DOBJECT);
    EXPECT_EQ(instance->Pin("Message").Get<std::string>(BML_BehaviorMessageType()).ValueOr(""), "Play");
    for (CKGUID guid : {CKPGUID_POINTER, CKPGUID_MESH, CKGUID(0xab0123, 0xfed234)}) {
        BML::Graph bad("Rejected");
        bad.AddInput("Go");
        bad.AddPin("Tag", BML::Value::As({guid.d1, guid.d2}, uint32_t{12}));
        EXPECT_FALSE(b.Validate(bad));
        EXPECT_FALSE(b.Spawn(bad));
    }
}

extern "C" int BML_CDECL CheckEntityReadsC(const BML_BehaviorInterface *, BML_ModContextHandle,
                                           BML_BehaviorHandle, BML_BehaviorHandle, BML_ObjectRef);

TEST_F(BehaviorGraph, EntityInputAndSnapshotSupportTypedAndGenericReadsC) {
    auto *obj = host.CK()->CreateObject(CKCID_3DOBJECT);
    ASSERT_TRUE(obj);
    auto ref = host.Host().ObjectRefs().Issue(obj);
    BML_BehaviorValue value{BML_BehaviorEntityType(), &ref, sizeof ref};
    Root(BML_BEHAVIOR_PIN, "Entity", value.Type, &value);
    auto output = Root(BML_BEHAVIOR_POUT, "Result", value.Type);
    Root(BML_BEHAVIOR_POUT, "Empty", value.Type);
    ASSERT_EQ(api.Set(0, graph, output, &value), BML_OK);
    ASSERT_EQ(api.Spawn(ctx, &req, &result), BML_OK);
    auto pin = Port(result, BML_BEHAVIOR_PIN);
    Id outputs{};
    ASSERT_EQ(api.Call(ctx, &req, &outputs), BML_OK);
    EXPECT_EQ(CheckEntityReadsC(&api, ctx, pin, outputs, ref), 0) << "C consumer line";
    EXPECT_EQ(api.Release(ctx, outputs), BML_OK);
    EXPECT_EQ(api.Release(ctx, pin), BML_OK);
    EXPECT_EQ(api.CloseInstance(ctx, result), BML_OK);
}

TEST_F(BehaviorGraph, EntityReadsRespectTheDeclaredTypeRatherThanTheCurrentObject) {
    auto *obj = host.CK()->CreateObject(CKCID_3DOBJECT);
    ASSERT_TRUE(obj);
    auto ref = host.Host().ObjectRefs().Issue(obj);
    auto service = BML::Context(ctx).Behavior();
    auto type = BML_BehaviorEntityType();
    BML::Graph g("Types");
    g.AddInput("Go");
    g.AddPin("Entity", BML::Value::As(type, ref));
    g.AddPin("Object", ref);
    g.Set(g.AddPout("Entity", type), BML::Value::As(type, ref));
    g.Set(g.AddPout("Object", BML_BehaviorObjectType()), ref);
    auto instance = service.Spawn(g);
    ASSERT_TRUE(instance) << instance.Code();
    auto pin = instance->Pin("Entity");
    auto outputs = service.Call(g);
    ASSERT_TRUE(outputs) << outputs.Code();
    auto &refs = host.Host().ObjectRefs();
    EXPECT_EQ(refs.Resolve(pin.Get<BML_ObjectRef>().ValueOr({})), obj);
    EXPECT_EQ(refs.Resolve(pin.Get<BML_ObjectRef>(type).ValueOr({})), obj);
    EXPECT_EQ(refs.Resolve(outputs->Get<BML_ObjectRef>("Entity", type).ValueOr({})), obj);
    EXPECT_EQ(refs.Resolve(outputs->Get<BML_ObjectRef>("Entity").ValueOr({})), obj);
    EXPECT_EQ(instance->Pin("Object").Get<BML_ObjectRef>(type).Code(), BML_ERROR_TYPE_MISMATCH);
    EXPECT_EQ(outputs->Get<BML_ObjectRef>("Object", type).Code(), BML_ERROR_TYPE_MISMATCH);
}

TEST_F(BehaviorGraph, BoundObjectInputDoesNotAcquireEntityType) {
    auto *obj = host.CK()->CreateObject(CKCID_3DOBJECT);
    auto ref = host.Host().ObjectRefs().Issue(obj);
    BML_BehaviorValue declared{BML_BehaviorObjectType(), &ref, sizeof(ref)};
    BML_BehaviorValue source{BML_BehaviorEntityType(), &ref, sizeof(ref)};
    auto pin = Root(BML_BEHAVIOR_PIN, "Object", declared.Type, &declared);
    Id local{};
    ASSERT_EQ(api.AddLocal(0, graph, "Entity", &source, BML_BEHAVIOR_READ_WRITE, &local), BML_OK);
    Keep(local);
    ASSERT_EQ(api.BindTo(0, graph, local, pin), BML_OK);
    ASSERT_EQ(api.Spawn(ctx, &req, &result), BML_OK);
    auto port = Port(result, BML_BEHAVIOR_PIN);
    auto data = Port(result, BML_BEHAVIOR_LOCAL);
    BML_ObjectRef got{};
    size_t size = sizeof(got);
    EXPECT_EQ(api.ReadValue(ctx, data, source.Type, &got, &size), BML_OK);
    EXPECT_EQ(api.ReadValue(ctx, port, declared.Type, &got, &size), BML_OK);
    EXPECT_EQ(got.Slot, ref.Slot);
    EXPECT_EQ(api.ReadValue(ctx, port, source.Type, &got, &size), BML_ERROR_TYPE_MISMATCH);
    EXPECT_EQ(api.WriteValue(ctx, port, &declared), BML_ERROR_ACCESS_DENIED);
    EXPECT_EQ(api.Release(ctx, data), BML_OK);
    EXPECT_EQ(api.Release(ctx, port), BML_OK);
}

TEST_F(BehaviorGraph, TypedObjectReadsCheckCapacityAndLifetime) {
    auto *obj = host.CK()->CreateObject(CKCID_3DOBJECT);
    auto ref = host.Host().ObjectRefs().Issue(obj);
    BML_BehaviorValue value{BML_BehaviorEntityType(), &ref, sizeof(ref)};
    Root(BML_BEHAVIOR_PIN, "Entity", value.Type, &value);
    ASSERT_EQ(api.Spawn(ctx, &req, &result), BML_OK);
    auto pin = Port(result, BML_BEHAVIOR_PIN);
    for (auto type : {value.Type, BML_BehaviorObjectType()}) {
        BML_ObjectRef got{1, 2, 3};
        size_t n = sizeof(got) - 1;
        EXPECT_EQ(api.ReadValue(ctx, pin, type, &got, &n), BML_ERROR_BUFFER_TOO_SMALL);
        EXPECT_EQ(n, sizeof got);
        EXPECT_EQ(got.Domain, 1u);
        EXPECT_EQ(got.Slot, 2u);
        EXPECT_EQ(got.Generation, 3u);
        EXPECT_EQ(api.ReadValue(ctx, pin, type, &got, &n), BML_OK);
        EXPECT_EQ(host.Host().ObjectRefs().Resolve(got), obj);
    }
    BML_ObjectRef other{};
    size_t n = sizeof other;
    ASSERT_EQ(host.CK()->DestroyObject(obj), CK_OK);
    EXPECT_EQ(api.ReadValue(ctx, pin, value.Type, &other, &n), BML_ERROR_OBJECT_INVALID);
    EXPECT_EQ(api.ReadValue(ctx, pin, BML_BehaviorObjectType(), &other, &n),
              BML_ERROR_OBJECT_INVALID);
    EXPECT_EQ(api.Release(ctx, pin), BML_OK);
}
