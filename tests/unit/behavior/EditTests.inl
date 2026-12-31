// Real game graphs created through CK, exercised through the public Behavior table.
extern "C" int BML_CDECL CheckBehaviorEditC(const BML_BehaviorInterface *, BML_ModContextHandle,
                                            BML_ObjectRef, BML_BehaviorGuid);
extern "C" int BML_CDECL CheckBehaviorEditCpp(const BML_BehaviorInterface *, BML_ModContextHandle,
                                              BML_ObjectRef, BML_BehaviorGuid);

class BehaviorEdit : public BehaviorRun {
protected:
    CKBehavior *root{};
    std::vector<Id> held;

    void SetUp() override {
        ASSERT_NO_FATAL_FAILURE(BehaviorCall::SetUp());
        ctx = mod.Context;
        root = Make("TestScript");
    }

    void TearDown() override {
        for (auto i = held.rbegin(); i != held.rend(); ++i)
            EXPECT_EQ(api.Release(ctx, *i), BML_OK);
        BehaviorCall::TearDown();
    }

    CKBehavior *Make(const char *name, CKBehavior *parent = nullptr) {
        auto *n =
            CKBehavior::Cast(host.CK()->CreateObject(CKCID_BEHAVIOR, const_cast<char *>(name)));
        n->UseGraph();
        n->AddInput("In");
        n->AddOutput("Out");
        if (parent)
            EXPECT_EQ(parent->AddSubBehavior(n), CK_OK);
        return n;
    }

    CKBehaviorLink *Edge(CKBehavior *a, CKBehavior *b, int delay = 0, int output = 0) {
        auto *l = static_cast<CKBehaviorLink *>(host.CK()->CreateObject(CKCID_BEHAVIORLINK));
        EXPECT_EQ(l->SetInBehaviorIO(a->GetOutput(output)), CK_OK);
        EXPECT_EQ(l->SetOutBehaviorIO(b->GetInput(0)), CK_OK);
        l->SetInitialActivationDelay(delay);
        l->SetActivationDelay(delay);
        EXPECT_EQ(root->AddSubBehaviorLink(l), CK_OK);
        return l;
    }

    Id Keep(Id id) {
        EXPECT_NE(id, 0u);
        if (id)
            held.push_back(id);
        return id;
    }

    template <class Fn, class... A> Id Get(Fn fn, A... args) {
        Id id{};
        EXPECT_EQ(fn(ctx, args..., &id), BML_OK);
        return Keep(id);
    }

    Id Inspect(CKBehavior *n, unsigned view = BML_BEHAVIOR_LOGICAL) {
        return Get(api.Inspect, host.Host().ObjectRefs().Issue(n), view);
    }

    Id Find(Id graph, const char *name) { return Get(api.FindUnique, graph, name, nullptr); }

    Id Slot(Id n, unsigned kind, unsigned index = 0) { return Keep(Port(n, kind, index)); }

    Id Draft(CKBehavior *n) { return Get(api.BeginEdit, Inspect(n)); }

    Id Block(Id e) { return Get(api.Add, e, req.Description); }

    Id Install(Id e) { return Get(api.Commit, &e, 1, "test"); }

    Id Local(Id e, int32_t n) {
        BML_BehaviorValue v{BML_BehaviorIntType(), &n, sizeof n};
        return Get(api.AddLocal, e, "Force", &v, BML_BEHAVIOR_READ_WRITE);
    }

    int Read(Id ref) {
        int32_t n{};
        size_t bytes = sizeof n;
        EXPECT_EQ(api.ReadValue(ctx, ref, BML_BehaviorIntType(), &n, &bytes), BML_OK);
        return n;
    }

    size_t Count(Id id, unsigned what = BML_BEHAVIOR_NODES) {
        size_t n{};
        EXPECT_EQ(api.Count(ctx, id, what, &n), BML_OK);
        return n;
    }

    std::string Name(Id id) {
        char buf[64]{};
        size_t bytes = sizeof buf;
        EXPECT_EQ(api.ReadName(ctx, id, buf, &bytes), BML_OK);
        return buf;
    }

    void CheckLink(Id link, const char *output, int delay) {
        Id from{}, to{};
        int32_t frames{};
        ASSERT_EQ(api.LinkInfo(ctx, link, &from, &to, &frames), BML_OK);
        EXPECT_EQ(frames, delay);
        EXPECT_EQ(Name(Keep(from)), output);
        EXPECT_EQ(Name(Keep(to)), "In");
    }
};

TEST_F(BehaviorEdit, BothNativeConsumersInstallAndRemoveOnAnExistingGraph) {
    auto script = host.Host().ObjectRefs().Issue(root);
    ASSERT_EQ(CheckBehaviorEditC(&api, ctx, script, probe), 0) << "C consumer line";
    ASSERT_EQ(root->GetSubBehaviorCount(), 0);
    ASSERT_EQ(root->GetLocalParameterCount(), 0);
    ASSERT_EQ(CheckBehaviorEditCpp(&api, ctx, script, probe), 0) << "C++ consumer line";
    EXPECT_EQ(root->GetSubBehaviorCount(), 0);
    EXPECT_EQ(root->GetLocalParameterCount(), 0);
}

TEST_F(BehaviorEdit, LookupIsLayerLocalAndUsesLinkOrderBeforePortNumber) {
    auto *a = Make("A", root), *b = Make("B", root), *c = Make("C", root);
    Make("Same", root);
    Make("Same", root);
    Make("Inner", b);
    a->AddOutput("Alt");
    Edge(a, b, 4, 1);
    Edge(a, c);
    Id g = Inspect(root), src = Find(g, "A"), dest = Find(g, "B"), bad{};
    EXPECT_EQ(api.FindUnique(ctx, g, "Same", nullptr, &bad), BML_ERROR_AMBIGUOUS);
    EXPECT_EQ(Name(Get(api.FindFirst, g, "Same", nullptr)), "Same");
    Id list = Get(api.FindAll, g, "Same", nullptr);
    EXPECT_EQ(Count(list, BML_BEHAVIOR_MATCHES), 2u);
    EXPECT_EQ(Name(Get(api.At, list, BML_BEHAVIOR_MATCHES, 1)), "Same");
    EXPECT_EQ(api.FindFirst(ctx, g, "Inner", nullptr, &bad), BML_ERROR_NOT_FOUND);
    EXPECT_EQ(Name(Find(Get(api.InspectChild, dest), "Inner")), "Inner");
    EXPECT_EQ(Name(Get(api.Next, src, nullptr)), "B");
    EXPECT_EQ(Name(Get(api.Next, src, "C")), "C");
    EXPECT_EQ(Name(Get(api.Next, Slot(src, BML_BEHAVIOR_OUT), nullptr)), "C");
    EXPECT_EQ(Name(Get(api.Previous, dest, nullptr)), "A");
    CheckLink(Get(api.NextLink, src, nullptr), "Alt", 4);
    CheckLink(Get(api.PreviousLink, Slot(dest, BML_BEHAVIOR_IN), nullptr), "Alt", 4);
    EXPECT_NE(api.FindEndOfChain(ctx, src, &bad), BML_OK);
    EXPECT_EQ(Name(Get(api.FindEndOfChain, Slot(src, BML_BEHAVIOR_OUT, 1))), "B");
}

TEST_F(BehaviorEdit, LogicalSnapshotHidesHostHooksWhilePhysicalSnapshotRetainsThem) {
    auto *a = Make("A", root);
    Edge(a, Make("B", root), 3);
    auto graph = BML::GraphRuntime::System(host.CK());
    auto snap = graph.Inspect(host.Host().ObjectRefs().Issue(root));
    ASSERT_TRUE(snap);
    auto edit = snap->Edit();
    edit.HookAfter(snap->FindFirst("A").Value(), [](BML::HookContext &) {});
    auto h = graph.Commit(edit);
    ASSERT_TRUE(h);
    Id physical = Inspect(root, BML_BEHAVIOR_PHYSICAL), logical = Inspect(root);
    EXPECT_EQ(Count(physical), 3u);
    EXPECT_EQ(Count(physical, BML_BEHAVIOR_LINKS), 2u);
    Id rejected{};
    EXPECT_EQ(api.BeginEdit(ctx, physical, &rejected), BML_ERROR_ACCESS_DENIED);
    EXPECT_EQ(api.Ref(ctx, Find(physical, "A"), &rejected), BML_ERROR_ACCESS_DENIED);
    EXPECT_EQ(Count(logical), 2u);
    EXPECT_EQ(Count(logical, BML_BEHAVIOR_LINKS), 1u);
    Id src = Find(logical, "A");
    EXPECT_EQ(Name(Get(api.Next, src, nullptr)), "B");
    CheckLink(Get(api.NextLink, src, nullptr), "Out", 3);
    ASSERT_TRUE(h.Value().Close());
    EXPECT_EQ(Count(physical), 3u);
    EXPECT_EQ(Count(Inspect(root, BML_BEHAVIOR_PHYSICAL)), 2u);
}

TEST_F(BehaviorEdit, RefValidatesLayoutAndActivatePreservesModeAndDirection) {
    auto *a = Make("A", root);
    Id g = Inspect(root), view = Find(g, "A"), n = Get(api.Ref, view);
    Id input = Get(api.Ref, Slot(view, BML_BEHAVIOR_IN));
    a->Activate(FALSE, FALSE);
    a->ActivateInput(0, FALSE);
    uint32_t active{};
    EXPECT_NE(api.ActivateSceneReset(ctx, n), BML_OK);
    EXPECT_NE(api.Activate(ctx, n, BML_BehaviorIndex(99), BML_BEHAVIOR_DEFAULT), BML_OK);
    EXPECT_FALSE(a->IsInputActive(0));
    ASSERT_EQ(api.Activate(ctx, n, BML_BehaviorIndex(0), BML_BEHAVIOR_INPUT_ONLY), BML_OK);
    EXPECT_TRUE(a->IsInputActive(0));
    ASSERT_EQ(api.IsActive(ctx, input, &active), BML_OK);
    EXPECT_TRUE(active);
    ASSERT_EQ(api.IsActive(ctx, n, &active), BML_OK);
    EXPECT_FALSE(active);
    a->ActivateInput(0, FALSE);
    ASSERT_EQ(api.Activate(ctx, n, BML_BehaviorName("In"), BML_BEHAVIOR_WITH_PARENT), BML_OK);
    EXPECT_TRUE(a->IsInputActive(0));
    ASSERT_EQ(api.IsActive(ctx, n, &active), BML_OK);
    EXPECT_TRUE(active);
    a->AddOutput("Extra");
    Id rejected{};
    EXPECT_FALSE(Live(n));
    EXPECT_FALSE(Live(input));
    EXPECT_EQ(api.Ref(ctx, view, &rejected), BML_ERROR_OBJECT_INVALID);
    EXPECT_NE(api.Port(ctx, view, BML_BEHAVIOR_OUT, BML_BehaviorIndex(1), &rejected), BML_OK);
    EXPECT_EQ(Name(Slot(Find(Inspect(root), "A"), BML_BEHAVIOR_OUT, 1)), "Extra");
}

TEST_F(BehaviorEdit, SameNameLocalsResolveBySymbolAndExclusivePatchReleaseRestores) {
    Id g = Inspect(root), e{}, patch{}, bad{};
    ASSERT_EQ(api.BeginEdit(ctx, g, &e), BML_OK);
    Keep(e);
    ASSERT_EQ(api.Retain(ctx, e), BML_OK);
    Id positive = Local(e, 3), negative = Local(e, -3);
    Id unrelated = Local(Draft(Make("Other")), 50);
    ASSERT_EQ(api.Commit(ctx, &e, 1, "force", &patch), BML_OK);
    EXPECT_NE(api.Add(ctx, e, req.Description, &bad), BML_OK);
    EXPECT_NE(api.Commit(ctx, &e, 1, "again", &bad), BML_OK);
    ASSERT_EQ(api.Release(ctx, e), BML_OK);
    EXPECT_NE(api.Resolve(ctx, patch, unrelated, &bad), BML_OK);
    Id plus = Get(api.Resolve, patch, positive), minus = Get(api.Resolve, patch, negative);
    EXPECT_EQ(Write(plus, 9), BML_OK);
    EXPECT_EQ(Read(minus), -3);
    EXPECT_EQ(Write(minus, -12), BML_OK);
    EXPECT_EQ(Read(plus), 9);
    EXPECT_EQ(api.Retain(ctx, patch), BML_ERROR_INVALID_HANDLE);
    EXPECT_EQ(Read(minus), -12);
    ASSERT_EQ(api.Release(ctx, patch), BML_OK);
    EXPECT_FALSE(Live(plus));
    EXPECT_FALSE(Live(minus));
    EXPECT_EQ(root->GetLocalParameterCount(), 0);
}

TEST_F(BehaviorEdit, StaleSecondGraphOrBusyWriterNeverInstallsAPartialOrQueuedBatch) {
    auto *peer = Make("Peer");
    Id pair[]{Draft(root), Draft(peer)}, rejected{};
    Block(pair[0]);
    Block(pair[1]);
    auto graph = BML::GraphRuntime::System(host.CK());
    auto snap = graph.Inspect(host.Host().ObjectRefs().Issue(root));
    ASSERT_TRUE(snap);
    auto lock = snap->Edit();
    bool attempted = false;
    ASSERT_EQ(BML_OK, BML::GraphRuntime::Extend(lock, [&](uint64_t) {
                  attempted = true;
                  EXPECT_EQ(api.Commit(ctx, pair, 2, "busy", &rejected), BML_ERROR_BUSY);
                  return BML_ERROR_FAIL;
              }));
    auto busy = graph.Commit(lock);
    EXPECT_TRUE(attempted);
    ASSERT_FALSE(busy);
    Advance();
    EXPECT_EQ(root->GetSubBehaviorCount(), 0);
    EXPECT_EQ(peer->GetSubBehaviorCount(), 0);
    pair[0] = Draft(root);
    pair[1] = Draft(peer);
    Block(pair[0]);
    Block(pair[1]);
    Make("External", peer);
    EXPECT_EQ(api.Commit(ctx, pair, 2, "stale", &rejected), BML_ERROR_OBJECT_INVALID);
    EXPECT_EQ(root->GetSubBehaviorCount(), 0);
    ASSERT_EQ(peer->GetSubBehaviorCount(), 1);
    EXPECT_STREQ(peer->GetSubBehavior(0)->GetName(), "External");
}

TEST_F(BehaviorEdit, DestructionOfOneMemberRetiresTheWholePatchWithoutMatchingNames) {
    auto *peer = Make("Peer");
    Id pair[]{Draft(root), Draft(peer)};
    Id a = Block(pair[0]), b = Block(pair[1]);
    Id patch = Get(api.Commit, pair, 2, "pair");
    Id liveA = Get(api.Resolve, patch, a), liveB = Get(api.Resolve, patch, b);
    ASSERT_EQ(root->GetSubBehaviorCount(), 1);
    ASSERT_EQ(peer->GetSubBehaviorCount(), 1);
    host.CK()->DestroyObject(peer);
    auto *replacement = Make("Peer");
    Advance();
    BML::GraphRuntime::Drain();
    EXPECT_FALSE(Live(liveA));
    EXPECT_FALSE(Live(liveB));
    EXPECT_EQ(root->GetSubBehaviorCount(), 0);
    EXPECT_EQ(replacement->GetSubBehaviorCount(), 0);
    EXPECT_EQ(api.ClosePatch(ctx, patch), BML_OK);
}

TEST_F(BehaviorEdit, ReinstallAndReplaceInvalidateOnlySupersededReferences) {
    Id e = Draft(root), a = Block(e);
    Id stale = Draft(root);
    Block(stale);
    Id patch = Install(e), one = Get(api.Resolve, patch, a), bad{};
    ASSERT_EQ(api.SetEnabled(ctx, patch, 0), BML_OK);
    EXPECT_EQ(root->GetSubBehaviorCount(), 0);
    EXPECT_FALSE(Live(one));
    EXPECT_NE(api.Resolve(ctx, patch, a, &bad), BML_OK);
    ASSERT_EQ(api.SetEnabled(ctx, patch, 1), BML_OK);
    Id two = Get(api.Resolve, patch, a);
    EXPECT_FALSE(Live(one));
    EXPECT_TRUE(Live(two));
    ASSERT_NE(api.Replace(ctx, patch, &stale, 1), BML_OK);
    EXPECT_TRUE(Live(two));
    ASSERT_EQ(root->GetSubBehaviorCount(), 1);
    Id current = Inspect(root), dependent = Get(api.BeginEdit, current);
    auto retiring = Get(api.At, current, BML_BEHAVIOR_NODES, 0);
    Get(api.Flow, dependent, Slot(retiring, BML_BEHAVIOR_OUT), Slot(current, BML_BEHAVIOR_OUT), 0,
        0);
    EXPECT_EQ(api.Replace(ctx, patch, &dependent, 1), BML_ERROR_BUSY);
    EXPECT_TRUE(Live(two));
    EXPECT_EQ(root->GetSubBehaviorLinkCount(), 0);
    Id replacement = Draft(root), b = Block(replacement);
    ASSERT_EQ(api.Replace(ctx, patch, &replacement, 1), BML_OK);
    EXPECT_FALSE(Live(two));
    EXPECT_NE(api.Resolve(ctx, patch, a, &bad), BML_OK);
    EXPECT_TRUE(Live(Get(api.Resolve, patch, b)));
    EXPECT_EQ(root->GetSubBehaviorCount(), 1);
    ASSERT_EQ(api.SetEnabled(ctx, patch, 0), BML_OK);
    auto *outsider = Make("External", root);
    EXPECT_NE(api.SetEnabled(ctx, patch, 1), BML_OK);
    ASSERT_EQ(root->GetSubBehaviorCount(), 1);
    EXPECT_EQ(root->GetSubBehavior(0), outsider);
    EXPECT_EQ(api.ClosePatch(ctx, patch), BML_OK);
    EXPECT_EQ(api.ClosePatch(ctx, patch), BML_OK);
    EXPECT_NE(api.SetEnabled(ctx, patch, 1), BML_OK);
}

TEST_F(BehaviorEdit, ShareReadsOriginalInputAndDisconnectAllowsExplicitRebinding) {
    auto *a = Make("A", root);
    auto *source = root->CreateLocalParameter("Original", CKPGUID_INT);
    auto *pin = a->CreateInputParameter("Value", CKPGUID_INT);
    int32_t n = 27;
    ASSERT_EQ(source->SetValue(&n, sizeof n), CK_OK);
    ASSERT_EQ(pin->SetDirectSource(source), CK_OK);
    Id g = Inspect(root), original = Slot(Find(g, "A"), BML_BEHAVIOR_PIN);
    Id e = Get(api.BeginEdit, g), node = Block(e), added = Slot(node, BML_BEHAVIOR_PIN);
    ASSERT_EQ(api.ShareTo(ctx, e, original, added), BML_OK);
    Id patch = Install(e);
    Id share = Get(api.Resolve, patch, added);
    EXPECT_EQ(Read(share), n);
    EXPECT_NE(Write(share, 4), BML_OK);
    EXPECT_EQ(pin->GetDirectSource(), source);
    ASSERT_EQ(api.ClosePatch(ctx, patch), BML_OK);

    g = Inspect(root);
    original = Slot(Find(g, "A"), BML_BEHAVIOR_PIN);
    e = Get(api.BeginEdit, g);
    Id replacement = Local(e, 77);
    ASSERT_EQ(api.Disconnect(ctx, e, original), BML_OK);
    ASSERT_EQ(api.BindTo(ctx, e, replacement, original), BML_OK);
    patch = Install(e);
    EXPECT_NE(pin->GetDirectSource(), source);
    EXPECT_EQ(Read(Get(api.Ref, Slot(Find(Inspect(root), "A"), BML_BEHAVIOR_PIN))), 77);
    ASSERT_EQ(api.ClosePatch(ctx, patch), BML_OK);
    EXPECT_EQ(pin->GetDirectSource(), source);
}

TEST_F(BehaviorEdit, RedirectUsesLinkIdentityAndProtectsSubsequentThirdPartyChanges) {
    auto *a = Make("A", root), *b = Make("B", root), *c = Make("C", root), *d = Make("D", root);
    auto *firstEdge = Edge(a, b, 3);
    auto *parallel = Edge(a, b, 5);
    Id g = Inspect(root), e = Get(api.BeginEdit, g), src = Find(g, "A"), bad{};
    EXPECT_NE(api.FindEndOfChain(ctx, src, &bad), BML_OK);
    Id edge = Get(api.NextLink, src, nullptr);
    ASSERT_EQ(api.Reconnect(ctx, e, edge, Slot(src, BML_BEHAVIOR_OUT),
                            Slot(Find(g, "C"), BML_BEHAVIOR_IN), BML_BEHAVIOR_NORMAL),
              BML_OK);
    Id patch = Install(e);
    EXPECT_EQ(root->GetSubBehaviorLink(0), firstEdge);
    EXPECT_EQ(root->GetSubBehaviorLink(1), parallel);
    EXPECT_EQ(firstEdge->GetOutBehaviorIO(), c->GetInput(0));
    EXPECT_EQ(parallel->GetOutBehaviorIO(), b->GetInput(0));
    ASSERT_EQ(firstEdge->SetOutBehaviorIO(d->GetInput(0)), CK_OK);
    EXPECT_EQ(api.ClosePatch(ctx, patch), BML_ERROR_ROLLBACK_CONFLICT);
    EXPECT_EQ(firstEdge->GetOutBehaviorIO(), d->GetInput(0));
    ASSERT_EQ(firstEdge->SetOutBehaviorIO(c->GetInput(0)), CK_OK);
    Advance();
    BML::GraphRuntime::Drain();
    EXPECT_EQ(firstEdge->GetOutBehaviorIO(), b->GetInput(0));
    EXPECT_EQ(firstEdge->GetInitialActivationDelay(), 3);
    EXPECT_EQ(parallel->GetInitialActivationDelay(), 5);
}

TEST_F(BehaviorEdit, NewCyclesRequirePermissionAndDelaysAreNeverClamped) {
    auto *a = Make("A", root), *b = Make("B", root);
    Edge(a, b);
    auto attempt = [&](int delay, uint32_t mode) {
        Id g = Inspect(root), e = Get(api.BeginEdit, g), edge{}, patch{};
        Id from = Slot(Find(g, "B"), BML_BEHAVIOR_OUT), to = Slot(Find(g, "A"), BML_BEHAVIOR_IN);
        int rc = api.Flow(ctx, e, from, to, delay, mode, &edge);
        if (rc == BML_OK) {
            Keep(edge);
            rc = api.Commit(ctx, &e, 1, "loop", &patch);
            if (rc == BML_OK) {
                EXPECT_EQ(root->GetSubBehaviorLinkCount(), 2);
                Id view = Inspect(root), bad{};
                CheckLink(Get(api.NextLink, Find(view, "B"), nullptr), "Out", delay);
                EXPECT_NE(api.FindEndOfChain(ctx, Find(view, "B"), &bad), BML_OK);
                EXPECT_EQ(api.ClosePatch(ctx, Keep(patch)), BML_OK);
            }
        }
        EXPECT_EQ(root->GetSubBehaviorLinkCount(), 1);
        return rc;
    };
    EXPECT_NE(attempt(-1, BML_BEHAVIOR_ALLOW_CYCLE), BML_OK);
    EXPECT_NE(attempt(1, BML_BEHAVIOR_NORMAL), BML_OK);
    EXPECT_EQ(attempt(1, BML_BEHAVIOR_ALLOW_CYCLE), BML_OK);
}

TEST_F(BehaviorEdit, RefreshInvalidatesOldPortsAndNewRootFlowRollsBackWithItsLayout) {
    auto *a = Make("A", root);
    Id g = Inspect(root), e = Get(api.BeginEdit, g), view = Find(g, "A");
    Id oldOut = Slot(view, BML_BEHAVIOR_OUT);
    Id live = Get(api.Ref, oldOut);
    Id extra = Get(api.AddGraphPort, e, view, BML_BEHAVIOR_OUT, "Extra", BML_BehaviorGuid{}, nullptr);
    Id refreshed = Get(api.RefreshNode, e, view), ignored{};
    Id out = Slot(e, BML_BEHAVIOR_OUT);
    EXPECT_NE(api.Flow(ctx, e, oldOut, out, 0, BML_BEHAVIOR_NORMAL, &ignored), BML_OK);
    EXPECT_NE(api.Flow(ctx, e, extra, out, 0, BML_BEHAVIOR_NORMAL, &ignored), BML_OK);
    Id current = Slot(refreshed, BML_BEHAVIOR_OUT, 1);
    Get(api.Flow, e, current, out, 2, BML_BEHAVIOR_NORMAL);
    Id patch = Install(e);
    EXPECT_FALSE(Live(live));
    ASSERT_EQ(a->GetOutputCount(), 2);
    ASSERT_EQ(root->GetSubBehaviorLinkCount(), 1);
    EXPECT_EQ(root->GetSubBehaviorLink(0)->GetInBehaviorIO(), a->GetOutput(1));
    EXPECT_EQ(root->GetSubBehaviorLink(0)->GetOutBehaviorIO(), root->GetOutput(0));
    EXPECT_EQ(api.ClosePatch(ctx, patch), BML_OK);
    EXPECT_EQ(a->GetOutputCount(), 1);
    EXPECT_EQ(root->GetSubBehaviorLinkCount(), 0);
    EXPECT_FALSE(Live(live));
}

TEST_F(BehaviorEdit, RejectedImplicitAndIllTypedRebindingsPreserveBothGraphs) {
    auto *other = Make("Other"), *a = Make("A", other);
    auto *source = other->CreateLocalParameter("Original", CKPGUID_INT);
    auto *pin = a->CreateInputParameter("Value", CKPGUID_INT);
    ASSERT_EQ(pin->SetDirectSource(source), CK_OK);
    for (bool disconnect : {false, true}) {
        Id g = Inspect(other), in = Slot(Find(g, "A"), BML_BEHAVIOR_PIN);
        Id edits[]{Draft(root), Get(api.BeginEdit, g)}, rejected{};
        Block(edits[0]);
        EXPECT_NE(api.BindTo(ctx, edits[1], Local(edits[0], 13), in), BML_OK);
        int32_t n = 8;
        BML_BehaviorValue value{disconnect ? BML_BehaviorBoolType() : BML_BehaviorIntType(), &n,
                                sizeof n};
        if (disconnect) {
            n = 1;
            ASSERT_EQ(api.Disconnect(ctx, edits[1], in), BML_OK);
        }
        Id replace = Get(api.AddLocal, edits[1], "Source", &value, BML_BEHAVIOR_READ_WRITE);
        int rc = api.BindTo(ctx, edits[1], replace, in);
        if (rc == BML_OK)
            rc = api.Commit(ctx, edits, 2, "invalid rebind", &rejected);
        ASSERT_NE(rc, BML_OK);
        EXPECT_EQ(pin->GetDirectSource(), source);
        EXPECT_EQ(root->GetSubBehaviorCount(), 0);
        EXPECT_EQ(root->GetLocalParameterCount(), 0);
        EXPECT_EQ(other->GetLocalParameterCount(), 1);
    }
}

TEST_F(BehaviorEdit, InsertRetainsOriginalEdgeDelayAndRejectsSecondRedirection) {
    auto *a = Make("A", root), *b = Make("B", root);
    auto *firstEdge = Edge(a, b, 3);
    Id g = Inspect(root), e = Get(api.BeginEdit, g);
    Id link = Get(api.NextLink, Find(g, "A"), nullptr), n = Block(e);
    ASSERT_EQ(api.Insert(ctx, e, link, n), BML_OK);
    EXPECT_EQ(api.Insert(ctx, e, link, n), BML_ERROR_ALREADY_EXISTS);
    Id patch = Install(e), changed = Inspect(root);
    Id inserted = Get(api.FindUnique, changed, nullptr, &probe);
    CheckLink(Get(api.PreviousLink, inserted, nullptr), "Out", 3);
    CheckLink(Get(api.NextLink, inserted, nullptr), "Out", 0);
    ASSERT_EQ(api.ClosePatch(ctx, patch), BML_OK);
    ASSERT_EQ(root->GetSubBehaviorLinkCount(), 1);
    EXPECT_EQ(root->GetSubBehaviorLink(0), firstEdge);
    EXPECT_EQ(firstEdge->GetOutBehaviorIO(), b->GetInput(0));
    EXPECT_EQ(firstEdge->GetInitialActivationDelay(), 3);
}

TEST_F(BehaviorEdit, BoundLocalIsReadOnlyViaSymbolNodeAndResampledViews) {
    ASSERT_EQ(Input(7), BML_OK);
    Id edit = Draft(root), node = Block(edit), pin = Slot(node, BML_BEHAVIOR_PIN),
       local = Local(edit, 23);
    ASSERT_EQ(api.BindTo(ctx, edit, local, pin), BML_OK);
    auto plain = Block(edit);
    auto patch = Install(edit);
    auto bound = Get(api.Resolve, patch, pin);
    auto throughNode = Slot(Get(api.Resolve, patch, node), BML_BEHAVIOR_PIN);
    auto fresh =
        Get(api.Ref, Slot(Get(api.At, Inspect(root), BML_BEHAVIOR_NODES, 0), BML_BEHAVIOR_PIN));
    for (auto id : {bound, throughNode, fresh}) {
        EXPECT_EQ(Read(id), 23);
        EXPECT_EQ(Write(id, 100), BML_ERROR_ACCESS_DENIED);
    }
    auto source = Get(api.Resolve, patch, local);
    EXPECT_EQ(Read(source), 23);
    ASSERT_EQ(Write(source, 5), BML_OK);
    EXPECT_EQ(Read(bound), 5);
    auto free = Slot(Get(api.Resolve, patch, plain), BML_BEHAVIOR_PIN);
    EXPECT_EQ(Read(free), 7);
    EXPECT_EQ(Write(free, 8), BML_OK);
    EXPECT_EQ(Read(free), 8);
}

TEST_F(BehaviorEdit, RejectedBatchCanBeCorrectedAndReinstalledAsOnePatch) {
    auto *peer = Make("Second");
    Id edits[]{Draft(root), Draft(peer)};
    auto n = Block(edits[0]);
    auto child = Block(edits[1]);
    auto pin = Slot(child, BML_BEHAVIOR_PIN);
    uint32_t flag = 1;
    BML_BehaviorValue boolean{BML_BehaviorBoolType(), &flag, sizeof flag};
    auto wrong = Get(api.AddLocal, edits[1], "Flag", &boolean, BML_BEHAVIOR_PRIVATE);
    ASSERT_EQ(api.BindTo(ctx, edits[1], wrong, pin), BML_OK);
    Id rejected{};
    ASSERT_EQ(api.Commit(ctx, edits, 2, "retry", &rejected), BML_ERROR_TYPE_MISMATCH);
    EXPECT_EQ(rejected, 0u);
    EXPECT_EQ(root->GetSubBehaviorCount(), 0);
    EXPECT_EQ(peer->GetSubBehaviorCount(), 0);
    ASSERT_EQ(api.Disconnect(ctx, edits[1], pin), BML_OK);
    ASSERT_EQ(api.BindTo(ctx, edits[1], Local(edits[1], 16), pin), BML_OK);
    auto patch = Get(api.Commit, edits, 2, "retry");
    EXPECT_TRUE(Live(Get(api.Resolve, patch, n)));
    EXPECT_EQ(Read(Get(api.Resolve, patch, pin)), 16);
    EXPECT_EQ(api.ClosePatch(ctx, patch), BML_OK);
    EXPECT_EQ(peer->GetLocalParameterCount(), 0);
    EXPECT_EQ(root->GetSubBehaviorCount(), 0);
}

TEST_F(BehaviorEdit, NestedDescriptionsAttachRealLinksAndUninstallWithTheirLiterals) {
    auto count = host.CK()->GetObjectsCountByClassID(CKCID_BEHAVIOR);
    auto locals = host.CK()->GetObjectsCountByClassID(CKCID_PARAMETERLOCAL);
    Id sub{}, input{}, output{}, n{}, enter{}, leave{}, a{}, b{};
    ASSERT_EQ(Input(21), BML_OK);
    ASSERT_EQ(api.CreateGraph("Child", &sub), BML_OK);
    ASSERT_EQ(api.AddGraphPort(0, sub, 0, BML_BEHAVIOR_IN, "In", {}, nullptr, &input), BML_OK);
    ASSERT_EQ(api.AddGraphPort(0, sub, 0, BML_BEHAVIOR_OUT, "Out", {}, nullptr, &output), BML_OK);
    ASSERT_EQ(api.Add(0, sub, req.Description, &n), BML_OK);
    ASSERT_EQ(api.Port(0, n, BML_BEHAVIOR_IN, BML_BehaviorIndex(0), &enter), BML_OK);
    ASSERT_EQ(api.Port(0, n, BML_BEHAVIOR_OUT, BML_BehaviorIndex(0), &leave), BML_OK);
    ASSERT_EQ(api.Flow(0, sub, input, enter, 0, 0, &a), BML_OK);
    ASSERT_EQ(api.Flow(0, sub, leave, output, 3, 0, &b), BML_OK);
    auto edit = Draft(root), child = Get(api.Add, edit, sub);
    for (auto id : {a, b, leave, enter, n, input, output, sub})
        EXPECT_EQ(api.Release(0, id), BML_OK);
    auto patch = Install(edit);
    auto live = Get(api.Resolve, patch, child);
    auto snapshot = Get(api.InspectChild, Find(Inspect(root), "Child"));
    ASSERT_EQ(Count(snapshot, BML_BEHAVIOR_LINKS), 2u);
    ASSERT_EQ(root->GetSubBehavior(0)->GetSubBehaviorLink(1)->GetInitialActivationDelay(), 3);
    ASSERT_EQ(api.ClosePatch(ctx, patch), BML_OK);
    EXPECT_EQ(Count(snapshot, BML_BEHAVIOR_LINKS), 2u);
    EXPECT_FALSE(Live(live));
    EXPECT_EQ(host.CK()->GetObjectsCountByClassID(CKCID_BEHAVIOR), count);
    EXPECT_EQ(host.CK()->GetObjectsCountByClassID(CKCID_PARAMETERLOCAL), locals);
}

TEST_F(BehaviorEdit, RejectedSecondNotificationRetainsConflictedUndoWithoutAPatch) {
    auto *a = Make("A", root), *b = Make("B", root), *c = Make("C", root), *d = Make("D", root);
    auto *edge = Edge(a, b, 3);
    auto *peer = Make("Peer");
    auto view = Inspect(root);
    Id edits[]{Get(api.BeginEdit, view), Draft(peer)};
    auto from = Find(view, "A");
    ASSERT_EQ(api.Reconnect(ctx, edits[0], Get(api.NextLink, from, nullptr),
                            Slot(from, BML_BEHAVIOR_OUT), Slot(Find(view, "C"), BML_BEHAVIOR_IN),
                            0),
              BML_OK);
    Id child{};
    ASSERT_EQ(api.CreateBlock({RejectId.d1, RejectId.d2}, &child), BML_OK);
    Get(api.Add, edits[1], child);
    EXPECT_EQ(api.Release(0, child), BML_OK);
    Id patch{};
    rejectedEdge = edge;
    externalTarget = d->GetInput(0);
    int rc = api.Commit(ctx, edits, 2, "two graph fault", &patch);
    rejectedEdge = nullptr;
    externalTarget = nullptr;
    EXPECT_EQ(rc, BML_ERROR_ROLLBACK_CONFLICT);
    EXPECT_EQ(patch, 0u);
    EXPECT_EQ(peer->GetSubBehaviorCount(), 0);
    EXPECT_EQ(edge->GetOutBehaviorIO(), d->GetInput(0));
    Id pending = Draft(root);
    Local(pending, 42);
    EXPECT_EQ(api.Commit(ctx, &pending, 1, "overlap", &patch), BML_ERROR_BUSY);
    ASSERT_EQ(edge->SetOutBehaviorIO(c->GetInput(0)), CK_OK);
    BML::GraphRuntime::Drain();
    Advance();
    EXPECT_EQ(edge->GetOutBehaviorIO(), b->GetInput(0));
    EXPECT_EQ(root->GetLocalParameterCount(), 0);
}

TEST_F(BehaviorEdit, BoundaryLinksAreVisibleButDoNotBecomeEditableChildNodes) {
    auto *child = Make("Child", root);
    auto *edge = static_cast<CKBehaviorLink *>(host.CK()->CreateObject(CKCID_BEHAVIORLINK));
    ASSERT_EQ(edge->SetInBehaviorIO(child->GetOutput(0)), CK_OK);
    ASSERT_EQ(edge->SetOutBehaviorIO(root->GetOutput(0)), CK_OK);
    ASSERT_EQ(root->AddSubBehaviorLink(edge), CK_OK);
    auto view = Inspect(root), n = Find(view, "Child");
    Id absent{};
    EXPECT_EQ(api.Next(ctx, n, nullptr, &absent), BML_ERROR_NOT_FOUND);
    EXPECT_EQ(Name(Get(api.FindEndOfChain, n)), "Child");
    EXPECT_EQ(api.FindEndOfChain(ctx, Slot(view, BML_BEHAVIOR_IN), &absent), BML_ERROR_NOT_FOUND);
    EXPECT_EQ(absent, 0u);
    EXPECT_TRUE(Live(Get(api.NextLink, n, nullptr)));
    auto diagnostic = Inspect(root, BML_BEHAVIOR_PHYSICAL);
    EXPECT_EQ(api.BeginEdit(ctx, diagnostic, &absent), BML_ERROR_ACCESS_DENIED);
    EXPECT_EQ(api.Ref(ctx, Find(diagnostic, "Child"), &absent), BML_ERROR_ACCESS_DENIED);
}

TEST_F(BehaviorEdit, RootInputBindingAndReadOnlyLocalKeepDistinctPermissions) {
    auto e = Draft(root);
    int32_t n = 12;
    BML_BehaviorValue v{BML_BehaviorIntType(), &n, sizeof n};
    auto local = Get(api.AddLocal, e, "Origin", &v, BML_BEHAVIOR_READ_ONLY);
    n = 4;
    auto input = Get(api.AddGraphPort, e, Id(0), BML_BEHAVIOR_PIN, "Data", v.Type, &v);
    ASSERT_EQ(api.BindTo(ctx, e, local, input), BML_OK);
    auto patch = Install(e);
    for (Id port : {local, input}) {
        auto live = Get(api.Resolve, patch, port);
        EXPECT_EQ(Read(live), 12);
        EXPECT_EQ(Write(live, 45), BML_ERROR_ACCESS_DENIED);
    }
    ASSERT_EQ(api.ClosePatch(ctx, patch), BML_OK);
    EXPECT_EQ(root->GetInputParameterCount(), 0);
    EXPECT_EQ(root->GetLocalParameterCount(), 0);
}

TEST_F(BehaviorEdit, DisconnectRemovesOnlyTheSelectedPushAndUndoPreservesOrder) {
    auto *a = Make("A", root);
    auto *src = a->CreateOutputParameter("Data", CKPGUID_INT);
    auto *x = root->CreateLocalParameter("X", CKPGUID_INT);
    auto *y = root->CreateLocalParameter("Y", CKPGUID_INT);
    ASSERT_TRUE(src && x && y);
    ASSERT_EQ(src->AddDestination(x), CK_OK);
    ASSERT_EQ(src->AddDestination(y), CK_OK);
    Id view = Inspect(root), edit = Get(api.BeginEdit, view);
    ASSERT_EQ(api.Disconnect(ctx, edit, Slot(view, BML_BEHAVIOR_LOCAL)), BML_OK);
    auto patch = Install(edit);
    ASSERT_EQ(src->GetDestinationCount(), 1);
    EXPECT_EQ(src->GetDestination(0), y);
    ASSERT_EQ(api.ClosePatch(ctx, patch), BML_OK);
    ASSERT_EQ(src->GetDestinationCount(), 2);
    EXPECT_EQ(src->GetDestination(0), x);
    EXPECT_EQ(src->GetDestination(1), y);
}

TEST_F(BehaviorEdit, EditingCannotCompleteCyclesThroughExistingSharedInputsOrDestinations) {
    auto *a = Make("A", root), *b = Make("B", root);
    auto *x = a->CreateOutputParameter("X", CKPGUID_INT);
    auto *y = b->CreateOutputParameter("Y", CKPGUID_INT);
    auto *u = a->CreateInputParameter("U", CKPGUID_INT);
    auto *v = b->CreateInputParameter("V", CKPGUID_INT);
    ASSERT_TRUE(x && y && u && v);
    ASSERT_EQ(x->AddDestination(y), CK_OK);
    ASSERT_EQ(v->ShareSourceWith(u), CK_OK);
    for (auto kind : {BML_BEHAVIOR_PIN, BML_BEHAVIOR_POUT}) {
        auto view = Inspect(root), edit = Get(api.BeginEdit, view);
        auto src = Slot(Find(view, "B"), kind), dst = Slot(Find(view, "A"), kind);
        auto link = kind == BML_BEHAVIOR_PIN ? api.ShareTo : api.Push;
        ASSERT_EQ(link(ctx, edit, src, dst), BML_OK);
        Id bad{};
        EXPECT_EQ(api.Commit(ctx, &edit, 1, nullptr, &bad), BML_ERROR_INVALID_PARAMETER);
        EXPECT_EQ(bad, 0u);
        EXPECT_EQ(v->GetSharedSource(), u);
        EXPECT_EQ(u->GetSharedSource(), nullptr);
        EXPECT_EQ(x->GetDestinationCount(), 1);
        EXPECT_EQ(y->GetDestinationCount(), 0);
    }
}

TEST_F(BehaviorEdit, ParentEditRespectsDeclaredChildLocalAccess) {
    for (auto access : {BML_BEHAVIOR_PRIVATE, BML_BEHAVIOR_READ_ONLY, BML_BEHAVIOR_READ_WRITE}) {
        int32_t n = 8;
        BML_BehaviorValue v{BML_BehaviorIntType(), &n, sizeof n};
        Id graph{}, decl{};
        ASSERT_EQ(api.CreateGraph("Child", &graph), BML_OK);
        ASSERT_EQ(api.AddLocal(0, graph, "Data", &v, access, &decl), BML_OK);
        auto edit = Draft(root), child = Get(api.Add, edit, graph);
        EXPECT_EQ(api.Release(0, decl), BML_OK);
        EXPECT_EQ(api.Release(0, graph), BML_OK);
        n = 9;
        auto local = Slot(child, BML_BEHAVIOR_LOCAL);
        ASSERT_EQ(api.Set(ctx, edit, local, &v), BML_OK);
        Id patch{};
        int rc = api.Commit(ctx, &edit, 1, nullptr, &patch);
        if (access == BML_BEHAVIOR_READ_WRITE) {
            ASSERT_EQ(rc, BML_OK);
            EXPECT_EQ(Read(Get(api.Resolve, Keep(patch), local)), 9);
            EXPECT_EQ(api.ClosePatch(ctx, patch), BML_OK);
        } else {
            EXPECT_EQ(rc, BML_ERROR_ACCESS_DENIED);
            EXPECT_EQ(patch, 0u);
        }
        EXPECT_EQ(root->GetSubBehaviorCount(), 0);
    }
}

// Use the registered CK probe for gate, scale and impulse so the fixture does
// not depend on a particular level's physics or button bindings.
TEST_F(BehaviorEdit, EightImpulseGroupsResolveSameNamedForcesAfterDraftRelease) {
    auto *original = Make("SetPhysicsForce", root);
    auto *pin = original->CreateInputParameter("Source", CKPGUID_INT);
    auto *data = root->CreateLocalParameter("Original", CKPGUID_INT);
    ASSERT_TRUE(pin && data);
    ASSERT_EQ(pin->SetDirectSource(data), CK_OK);
    Id view = Inspect(root), edit{};
    ASSERT_EQ(api.BeginEdit(ctx, view, &edit), BML_OK);
    Id source = Slot(Find(view, "SetPhysicsForce"), BML_BEHAVIOR_PIN);
    Id forces[2]{Local(edit, 12), Local(edit, -12)}, sinks[8]{};
    for (int i = 0; i < 8; ++i) {
        auto gate = Block(edit), scale = Block(edit), impulse = Block(edit);
        Get(api.Flow, edit, Slot(gate, BML_BEHAVIOR_OUT), Slot(scale, BML_BEHAVIOR_IN), 0, 0);
        Get(api.Flow, edit, Slot(scale, BML_BEHAVIOR_OUT), Slot(impulse, BML_BEHAVIOR_IN), 0, 0);
        sinks[i] = Slot(scale, BML_BEHAVIOR_PIN);
        ASSERT_EQ(api.ShareTo(ctx, edit, source, Slot(gate, BML_BEHAVIOR_PIN)), BML_OK);
        ASSERT_EQ(api.BindTo(ctx, edit, forces[i % 2], sinks[i]), BML_OK);
        ASSERT_EQ(
            api.BindTo(ctx, edit, Slot(scale, BML_BEHAVIOR_POUT), Slot(impulse, BML_BEHAVIOR_PIN)),
            BML_OK);
    }
    auto patch = Install(edit);
    ASSERT_EQ(api.Release(ctx, edit), BML_OK);
    EXPECT_EQ(Count(view), 1u);
    EXPECT_EQ(root->GetSubBehaviorCount(), 25);
    EXPECT_EQ(root->GetSubBehaviorLinkCount(), 16);
    EXPECT_EQ(pin->GetDirectSource(), data);
    EXPECT_EQ(pin->GetSharedSource(), nullptr);
    EXPECT_EQ(Write(Get(api.Resolve, patch, forces[0]), 31), BML_OK);
    EXPECT_EQ(Write(Get(api.Resolve, patch, forces[1]), -41), BML_OK);
    for (int i = 0; i < 8; ++i)
        EXPECT_EQ(Read(Get(api.Resolve, patch, sinks[i])), i % 2 ? -41 : 31);
    ASSERT_EQ(api.ClosePatch(ctx, patch), BML_OK);
    EXPECT_EQ(root->GetSubBehaviorCount(), 1);
    EXPECT_EQ(root->GetSubBehaviorLinkCount(), 0);
    EXPECT_EQ(root->GetLocalParameterCount(), 1);
    EXPECT_EQ(pin->GetDirectSource(), data);
}

TEST_F(BehaviorEdit, FourEventGraphsToggleAndRetireAsOneAcrossSameNamedRecreation) {
    CKBehavior *graphs[]{root, Make("Event"), Make("Event"), Make("Event")};
    Id edits[4]{}, nodes[4]{}, previous[4]{}, current[4]{};
    for (int i = 0; i < 4; ++i) {
        edits[i] = Draft(graphs[i]);
        nodes[i] = Block(edits[i]);
    }
    auto patch = Get(api.Commit, edits, 4, "events");
    for (int i = 0; i < 4; ++i) {
        EXPECT_EQ(graphs[i]->GetSubBehaviorCount(), 1);
        previous[i] = Get(api.Resolve, patch, nodes[i]);
    }
    ASSERT_EQ(api.SetEnabled(ctx, patch, 0), BML_OK);
    for (auto *g : graphs)
        EXPECT_EQ(g->GetSubBehaviorCount(), 0);
    ASSERT_EQ(api.SetEnabled(ctx, patch, 1), BML_OK);
    for (int i = 0; i < 4; ++i) {
        EXPECT_FALSE(Live(previous[i]));
        current[i] = Get(api.Resolve, patch, nodes[i]);
        EXPECT_TRUE(Live(current[i]));
    }
    host.CK()->DestroyObject(graphs[2]);
    graphs[2] = Make("Event");
    Advance();
    BML::GraphRuntime::Drain();
    for (int i = 0; i < 4; ++i) {
        EXPECT_FALSE(Live(current[i]));
        EXPECT_EQ(graphs[i]->GetSubBehaviorCount(), 0);
    }
    EXPECT_EQ(api.ClosePatch(ctx, patch), BML_OK);
}

TEST_F(BehaviorEdit, UsesCKOrderNotPortNumber) {
    auto *a = Make("Init Ingame", root);
    auto *b = Make("TT Set Dynamic Position", root);
    auto *c = Make("other", root);
    a->AddOutput("alt");
    Edge(a, b, 7, 1);
    Edge(a, c);
    auto service = BML::Context(ctx).Behavior();
    auto view = service.Inspect(host.Host().ObjectRefs().Issue(root));
    ASSERT_TRUE(view);
    auto from = view->FindUnique("Init Ingame");
    auto dest = view->FindUnique("TT Set Dynamic Position");
    ASSERT_TRUE(from && dest);
    ASSERT_TRUE(view->Next(*from));
    EXPECT_EQ(view->Next(*from)->Name(), dest->Name());
    EXPECT_TRUE(view->Next(*from, "TT Set Dynamic Position"));
    EXPECT_EQ(view->Next(from->Out("Out"))->Name(), "other");
    EXPECT_EQ(view->Previous(*dest)->Name(), from->Name());
    EXPECT_EQ(view->NextLink(from->Out(1))->Delay(), 7);
    EXPECT_EQ(view->PreviousLink(dest->In(0))->Delay(), 7);
    EXPECT_EQ(view->FindEndOfChain(*from).Code(), BML_ERROR_AMBIGUOUS);
    EXPECT_EQ(view->FindEndOfChain(from->Out(1))->Name(), dest->Name());
    EXPECT_FALSE(from->Out(2).IsValid());
    EXPECT_FALSE(view->Next(from->Out(0), dest->Name()));
}

TEST_F(BehaviorEdit, CycleBranchAndRootBoundary) {
    auto *a = Make("step", root);
    auto *b = Make("step", root);
    Make("other", root);
    auto *entry = static_cast<CKBehaviorLink *>(host.CK()->CreateObject(CKCID_BEHAVIORLINK));
    ASSERT_EQ(entry->SetInBehaviorIO(root->GetInput(0)), CK_OK);
    ASSERT_EQ(entry->SetOutBehaviorIO(a->GetInput(0)), CK_OK);
    ASSERT_EQ(root->AddSubBehaviorLink(entry), CK_OK);
    Edge(a, b);
    Edge(b, a);
    auto view = BML::Context(ctx).Behavior().Inspect(host.Host().ObjectRefs().Issue(root));
    ASSERT_TRUE(view);
    auto first = view->Next(view->In(0));
    ASSERT_TRUE(first);
    EXPECT_EQ(BML::GraphRuntime::Native(*first), a);
    EXPECT_FALSE(view->FindEndOfChain(*first));
    EXPECT_EQ(view->FindAll("step").size(), 2u);
    EXPECT_EQ(view->FindUnique("step").Code(), BML_ERROR_AMBIGUOUS);
    EXPECT_TRUE(view->FindUnique("other"));
    auto draft = view->Edit();
    EXPECT_FALSE(BML::Context().Behavior().Commit(draft));
}

TEST_F(BehaviorEdit, DirectAndSharedSourcesHaveDifferentIdentity) {
    auto *a = Make("A", root), *b = Make("B", root);
    auto *p = root->CreateLocalParameter("force", CKPGUID_FLOAT);
    auto *q = root->CreateLocalParameter("other", CKPGUID_FLOAT);
    auto *in = a->CreateInputParameter("value", CKPGUID_FLOAT);
    auto *alias = b->CreateInputParameter("alias", CKPGUID_FLOAT);
    ASSERT_TRUE(p && q && in && alias);
    float force = 3.5f;
    ASSERT_EQ(CK_OK, p->SetValue(&force, sizeof force));
    ASSERT_EQ(CK_OK, in->SetDirectSource(p));
    ASSERT_EQ(CK_OK, alias->ShareSourceWith(in));
    auto service = BML::Context(ctx).Behavior();
    auto view = service.Inspect(host.Host().ObjectRefs().Issue(root));
    ASSERT_TRUE(view);
    auto pin = view->FindFirst("A")->Pin(0);
    auto shared = view->FindFirst("B")->Pin("alias");
    auto direct = pin.DirectSource();
    auto actual = shared.RealSource();
    ASSERT_TRUE(direct.IsValid() && actual.IsValid());
    EXPECT_FALSE(shared.DirectSource().IsValid());
    EXPECT_FALSE(pin.Destination().IsValid());
    EXPECT_FALSE(actual.RealSource().IsValid());
    EXPECT_FLOAT_EQ(actual.Get<float>().ValueOr(0), force);
    EXPECT_EQ(direct.Get<int>().Code(), BML_ERROR_TYPE_MISMATCH);
    EXPECT_EQ(shared.Ref()->Set(7.f).Code(), BML_ERROR_ACCESS_DENIED);
    EXPECT_EQ(pin.Ref()->Set(7.f).Code(), BML_ERROR_ACCESS_DENIED);
    ASSERT_TRUE(actual.Set(7.f));
    EXPECT_FLOAT_EQ(direct.Get<float>().ValueOr(0), 7.f);
    Id old = Slot(Find(Inspect(root), "B"), BML_BEHAVIOR_PIN);
    Id live = Get(api.DataSource, old, BML_BEHAVIOR_REAL_SOURCE, 0);
    Id rejected = 1;
    EXPECT_EQ(api.DataSource(ctx, old, BML_BEHAVIOR_REAL_SOURCE, 1, &rejected),
              BML_ERROR_INVALID_PARAMETER);
    EXPECT_EQ(rejected, 0u);
    ASSERT_EQ(CK_OK, in->SetDirectSource(q));
    EXPECT_FALSE(actual.IsValid());
    EXPECT_FALSE(direct.Set(13.f));
    EXPECT_FALSE(Live(live));
    EXPECT_FALSE(shared.RealSource().IsValid());
    auto updated = service.Inspect(host.Host().ObjectRefs().Issue(root));
    ASSERT_TRUE(updated);
    EXPECT_TRUE(updated->FindFirst("B")->Pin(0).RealSource().Set(11.f));
    ASSERT_EQ(CK_OK, q->GetValue(&force));
    EXPECT_FLOAT_EQ(force, 11.f);
    ASSERT_EQ(CK_OK, p->GetValue(&force));
    EXPECT_FLOAT_EQ(force, 7.f);
}

TEST_F(BehaviorEdit, ExplicitSourceRespectsLocalAccessAndPatchLifetime) {
    auto *n = Make("child", root);
    ASSERT_NE(n->CreateInputParameter("value", CKPGUID_INT), nullptr);
    auto service = BML::Context(ctx).Behavior();
    for (auto access : {BML::Access::Private, BML::Access::ReadOnly, BML::Access::ReadWrite}) {
        auto view = service.Inspect(host.Host().ObjectRefs().Issue(root));
        ASSERT_TRUE(view);
        auto edit = view->Edit();
        auto local = edit.AddLocal("storage", 42, access);
        edit.BindTo(local, view->FindFirst("child")->Pin("value"));
        auto patch = service.Commit(edit);
        ASSERT_TRUE(patch) << patch.Code();
        auto fresh = service.Inspect(host.Host().ObjectRefs().Issue(root));
        ASSERT_TRUE(fresh);
        auto pin = fresh->FindFirst("child")->Pin(0);
        auto src = pin.RealSource();
        EXPECT_FALSE(pin.Ref()->Set(27));
        EXPECT_EQ(bool(src.Get<int>()), access != BML::Access::Private);
        EXPECT_EQ(bool(src.Set(17)), access == BML::Access::ReadWrite);
        ASSERT_TRUE(patch->Close());
        EXPECT_FALSE(src.IsValid());
        EXPECT_FALSE(src.Set(81));
    }
}

TEST_F(BehaviorEdit, ReinspectPreservesRootLocalPermissions) {
    auto service = BML::Context(ctx).Behavior();
    auto ref = host.Host().ObjectRefs().Issue(root);
    for (auto access : {BML::Access::ReadOnly, BML::Access::Private, BML::Access::ReadWrite}) {
        auto edit = service.Inspect(ref)->Edit();
        edit.AddLocal("storage", 42, access);
        auto patch = service.Commit(edit);
        ASSERT_TRUE(patch);
        auto view = service.Inspect(ref);
        ASSERT_TRUE(view);
        auto change = view->Edit();
        change.Set(view->Local("storage"), 52);
        auto second = service.Commit(change);
        bool writable = access == BML::Access::ReadWrite;
        EXPECT_EQ(second.Code(), writable ? BML_OK : BML_ERROR_ACCESS_DENIED);
        int n = -1;
        ASSERT_EQ(root->GetLocalParameter(0)->GetValue(&n), CK_OK);
        EXPECT_EQ(n, writable ? 52 : 42);
        if (second)
            EXPECT_TRUE(second->Close());
        EXPECT_TRUE(patch->Close());
    }
}

TEST_F(BehaviorEdit, SceneStorageChecksPermissionsAndLifetime) {
    auto *owner = host.CK()->CreateObject(CKCID_3DOBJECT);
    auto service = BML::Context(ctx).Behavior().WithOwner(host.Host().ObjectRefs().Issue(owner));
    for (auto access : {BML::Access::ReadOnly, BML::Access::Private, BML::Access::ReadWrite}) {
        BML::Graph graph("Test");
        graph.AddInput("Input");
        auto pin = graph.AddPin("input", 1);
        graph.BindTo(graph.AddLocal("data", 42, access), pin);
        auto script = service.CreateScript(graph);
        ASSERT_TRUE(script) << script.Code();
        auto image = script->Inspect();
        ASSERT_TRUE(image);
        auto live = image->Pin(0).RealSource();
        EXPECT_EQ(bool(live.Set(52)), access == BML::Access::ReadWrite);
        EXPECT_EQ(bool(live.Get<int>()), access != BML::Access::Private);
        if (access != BML::Access::Private)
            EXPECT_EQ(live.Get<int>().ValueOr(-1), access == BML::Access::ReadWrite ? 52 : 42);
        EXPECT_TRUE(script->Close());
        EXPECT_FALSE(live.Set(77));
    }
    host.CK()->DestroyObject(owner);
}

TEST_F(BehaviorEdit, MessageNamesCommitReadAndUndoRegardlessOfByteLength) {
    for (std::string text : {"Review", "Play"}) {
        Id e = Draft(root);
        BML_BehaviorValue v{BML_BehaviorMessageType(), text.data(), text.size()};
        auto local = Get(api.AddLocal, e, "msg", &v, BML_BEHAVIOR_READ_WRITE);
        Id patch = Install(e);
        ASSERT_NE(patch, 0u);
        auto ref = Get(api.Resolve, patch, local);
        char buf[64]{};
        size_t n = sizeof(buf);
        ASSERT_EQ(api.ReadValue(ctx, ref, v.Type, buf, &n), BML_OK);
        EXPECT_EQ(std::string(buf, n), text);
        ASSERT_EQ(api.ClosePatch(ctx, patch), BML_OK);
        EXPECT_EQ(root->GetLocalParameterCount(), 0);
    }
}

// Model a native block that uses a private counter as its current input.
void AttachPrivateStream(CKBehavior *root, CKParameterLocal *&counter) {
    auto *bb = CKBehavior::Cast(root->GetCKContext()->CreateObject(CKCID_BEHAVIOR));
    ASSERT_TRUE(bb);
    ASSERT_EQ(bb->InitFromGuid(StreamId), CK_OK);
    bb->SetName("stream");
    ASSERT_EQ(root->AddSubBehavior(bb), CK_OK);
    counter = bb->GetLocalParameter(0);
    ASSERT_TRUE(counter);
    int n = 42;
    ASSERT_EQ(counter->SetValue(&n, sizeof n), CK_OK);
    ASSERT_EQ(bb->GetInputParameter(1)->SetDirectSource(counter), CK_OK);
    ASSERT_EQ(bb->GetOutputParameter(0)->AddDestination(counter), CK_OK);
}

extern "C" int BML_CDECL CheckPrivateBehaviorSourcesC(const BML_BehaviorInterface *,
                                                       BML_ModContextHandle, BML_BehaviorHandle,
                                                       BML_BehaviorHandle);

TEST_F(BehaviorEdit, NativeLocalStaysPrivateThroughSourceAndDestinationC) {
    CKParameterLocal *counter{};
    ASSERT_NO_FATAL_FAILURE(AttachPrivateStream(root, counter));
    auto node = Find(Inspect(root), "stream");
    auto input = Slot(node, BML_BEHAVIOR_PIN, 1), output = Slot(node, BML_BEHAVIOR_POUT);
    EXPECT_EQ(CheckPrivateBehaviorSourcesC(&api, ctx, input, output), 0) << "C consumer line";
    int n{};
    ASSERT_EQ(counter->GetValue(&n), CK_OK);
    EXPECT_EQ(n, 42);
}

TEST_F(BehaviorEdit, BoundInputReadsEffectiveValueWithoutPublishingNativeLocal) {
    CKParameterLocal *counter{};
    ASSERT_NO_FATAL_FAILURE(AttachPrivateStream(root, counter));
    auto service = BML::Context(ctx).Behavior();
    auto view = service.Inspect(host.Host().ObjectRefs().Issue(root));
    ASSERT_TRUE(view);
    auto node = view->FindFirst("stream");
    ASSERT_TRUE(node);
    auto local = node->Local(0).Ref();
    ASSERT_TRUE(local);
    EXPECT_EQ(local->Get<int>().Code(), BML_ERROR_ACCESS_DENIED);
    EXPECT_EQ(local->Set(52).Code(), BML_ERROR_ACCESS_DENIED);
    auto pin = node->Pin(1);
    auto live = pin.Ref();
    ASSERT_TRUE(live);
    EXPECT_EQ(live->Get<int>().ValueOr(-1), 42);
    EXPECT_EQ(live->Set(63).Code(), BML_ERROR_ACCESS_DENIED);
    EXPECT_EQ(pin.DirectSource().Get<int>().Code(), BML_ERROR_ACCESS_DENIED);
    EXPECT_EQ(pin.RealSource().Set(63).Code(), BML_ERROR_ACCESS_DENIED);
    EXPECT_EQ(node->Pout(0).Destination().Set(63).Code(), BML_ERROR_ACCESS_DENIED);
    int n{};
    ASSERT_EQ(counter->GetValue(&n), CK_OK);
    EXPECT_EQ(n, 42);
}

TEST_F(BehaviorEdit, ExistingMessageEditRestoresOriginalId) {
    auto *storage = root->CreateLocalParameter("msg", CKPGUID_MESSAGE);
    ASSERT_TRUE(storage);
    auto *manager = host.CK()->GetMessageManager();
    char name[] = "RestoreOld";
    auto original = manager->AddMessageType(name);
    ASSERT_GE(original, 0);
    ASSERT_EQ(storage->SetValue(&original, sizeof original), CK_OK);

    auto view = Inspect(root), edit = Get(api.BeginEdit, view);
    auto local = Slot(view, BML_BEHAVIOR_LOCAL);
    std::string text = "Play";
    BML_BehaviorValue v{BML_BehaviorMessageType(), text.data(), text.size()};
    ASSERT_EQ(api.Set(ctx, edit, local, &v), BML_OK);
    auto patch = Install(edit);
    ASSERT_NE(patch, 0u);
    CKMessageType actual{};
    ASSERT_EQ(storage->GetValue(&actual), CK_OK);
    ASSERT_GE(actual, 0);
    ASSERT_LT(actual, manager->GetMessageTypeCount());
    EXPECT_STREQ(manager->GetMessageTypeName(actual), text.c_str());
    ASSERT_EQ(api.ClosePatch(ctx, patch), BML_OK);
    ASSERT_EQ(storage->GetValue(&actual), CK_OK);
    EXPECT_EQ(actual, original);
}

TEST_F(BehaviorEdit, ReplaceRejectsOverlappingMutationsWithoutDamagingActivePatch) {
    auto *a = Make("A", root), *b = Make("B", root), *c = Make("C", root);
    auto *edgeAB = Edge(a, b, 2);
    auto *existingLocal = root->CreateLocalParameter("Existing", CKPGUID_INT);
    auto *origSource = root->CreateLocalParameter("OrigSource", CKPGUID_INT);
    auto *pinA = a->CreateInputParameter("Value", CKPGUID_INT);
    ASSERT_TRUE(existingLocal && origSource && pinA);
    int32_t ten = 10, five = 5;
    ASSERT_EQ(existingLocal->SetValue(&ten, sizeof ten), CK_OK);
    ASSERT_EQ(origSource->SetValue(&five, sizeof five), CK_OK);
    ASSERT_EQ(pinA->SetDirectSource(origSource), CK_OK);

    // Install initial patch touching existingLocal, pinA, new link B->C, and refreshed C.
    Id g0 = Inspect(root), e1 = Get(api.BeginEdit, g0);
    Id viewA0 = Find(g0, "A"), viewB0 = Find(g0, "B"), viewC0 = Find(g0, "C");
    int32_t twenty = 20, thirty = 30;
    BML_BehaviorValue v20{BML_BehaviorIntType(), &twenty, sizeof twenty};
    BML_BehaviorValue v30{BML_BehaviorIntType(), &thirty, sizeof thirty};
    ASSERT_EQ(api.Set(ctx, e1, Slot(g0, BML_BEHAVIOR_LOCAL, 0), &v20), BML_OK);
    ASSERT_EQ(api.Disconnect(ctx, e1, Slot(viewA0, BML_BEHAVIOR_PIN, 0)), BML_OK);
    ASSERT_EQ(api.Set(ctx, e1, Slot(viewA0, BML_BEHAVIOR_PIN, 0), &v30), BML_OK);
    Get(api.Flow, e1, Slot(viewB0, BML_BEHAVIOR_OUT, 0), Slot(viewC0, BML_BEHAVIOR_IN, 0), 1, 0);
    Get(api.AddGraphPort, e1, viewC0, BML_BEHAVIOR_OUT, "Extra", BML_BehaviorGuid{}, nullptr);
    Get(api.RefreshNode, e1, viewC0);
    Id patch = Install(e1);
    ASSERT_TRUE(Live(patch));

    auto verifyPatch1Intact = [&] {
        EXPECT_TRUE(Live(patch));
        int32_t curLocal = 0, curPin = 0;
        EXPECT_EQ(existingLocal->GetValue(&curLocal), CK_OK);
        EXPECT_EQ(curLocal, 20);
        EXPECT_EQ(a->GetInputParameterValue(0, &curPin), CK_OK);
        EXPECT_EQ(curPin, 30);
        EXPECT_EQ(c->GetOutputCount(), 2);
        EXPECT_EQ(root->GetSubBehaviorLinkCount(), 2);
    };

    // 1. Overlapping existing local modified by patch1.
    {
        Id g = Inspect(root), overLocal = Get(api.BeginEdit, g);
        int32_t ninety = 90;
        BML_BehaviorValue v90{BML_BehaviorIntType(), &ninety, sizeof ninety};
        ASSERT_EQ(api.Set(ctx, overLocal, Slot(g, BML_BEHAVIOR_LOCAL, 0), &v90), BML_OK);
        EXPECT_EQ(api.Replace(ctx, patch, &overLocal, 1), BML_ERROR_BUSY);
        verifyPatch1Intact();
    }

    // 2. Overlapping existing pin modified by patch1 (both indexed and named after refresh).
    {
        Id g = Inspect(root), overPin = Get(api.BeginEdit, g);
        Id pin = Slot(Find(g, "A"), BML_BEHAVIOR_PIN, 0);
        ASSERT_EQ(api.Disconnect(ctx, overPin, pin), BML_OK);
        EXPECT_EQ(api.Replace(ctx, patch, &overPin, 1), BML_ERROR_BUSY);
        verifyPatch1Intact();

        Id overNamedPin = Get(api.BeginEdit, g);
        Id refreshedA = Get(api.RefreshNode, overNamedPin, Find(g, "A"));
        Id namedPin{};
        ASSERT_EQ(
            api.Port(ctx, refreshedA, BML_BEHAVIOR_PIN, BML_BehaviorName("Value"), &namedPin),
            BML_OK);
        Keep(namedPin);
        ASSERT_EQ(api.Disconnect(ctx, overNamedPin, namedPin), BML_OK);
        EXPECT_EQ(api.Replace(ctx, patch, &overNamedPin, 1), BML_ERROR_BUSY);
        verifyPatch1Intact();
    }

    // 3. Overlapping link created by patch1 (hooking or redirecting B->C).
    {
        Id g = Inspect(root), overHook = Get(api.BeginEdit, g);
        Id linkBC = Get(api.NextLink, Find(g, "B"), nullptr);
        BML_BehaviorHook noop{
            sizeof(BML_BehaviorHook),
            [](void *, BML_ModContextHandle, Id) { return BML_OK; },
            nullptr,
            nullptr};
        ASSERT_EQ(api.Hook(ctx, overHook, linkBC, &noop), BML_OK);
        EXPECT_EQ(api.Replace(ctx, patch, &overHook, 1), BML_ERROR_BUSY);
        verifyPatch1Intact();

        Id overRedirect = Get(api.BeginEdit, g);
        ASSERT_EQ(api.Reconnect(ctx, overRedirect, linkBC, Slot(Find(g, "B"), BML_BEHAVIOR_OUT, 0),
                                Slot(Find(g, "A"), BML_BEHAVIOR_IN, 0), BML_BEHAVIOR_ALLOW_CYCLE),
                  BML_OK);
        EXPECT_EQ(api.Replace(ctx, patch, &overRedirect, 1), BML_ERROR_BUSY);
        verifyPatch1Intact();
    }

    // 4. Overlapping node refreshed/extended by patch1.
    {
        Id g = Inspect(root), overRefresh = Get(api.BeginEdit, g);
        Get(api.RefreshNode, overRefresh, Find(g, "C"));
        EXPECT_EQ(api.Replace(ctx, patch, &overRefresh, 1), BML_ERROR_BUSY);
        verifyPatch1Intact();
    }

    // 5. Non-overlapping replacement touching only untouched local/edge succeeds and undoes patch1.
    {
        Id g = Inspect(root), clean = Get(api.BeginEdit, g);
        Id freshLocal = Local(clean, 77);
        Id linkAB = Get(api.NextLink, Find(g, "A"), nullptr);
        BML_BehaviorHook noop{
            sizeof(BML_BehaviorHook),
            [](void *, BML_ModContextHandle, Id) { return BML_OK; },
            nullptr,
            nullptr};
        ASSERT_EQ(api.Hook(ctx, clean, linkAB, &noop), BML_OK);
        ASSERT_EQ(api.Replace(ctx, patch, &clean, 1), BML_OK);
        EXPECT_TRUE(Live(patch));

        int32_t restoredLocal = 0, restoredPin = 0;
        EXPECT_EQ(existingLocal->GetValue(&restoredLocal), CK_OK);
        EXPECT_EQ(restoredLocal, 10);
        EXPECT_EQ(pinA->GetDirectSource(), origSource);
        EXPECT_EQ(a->GetInputParameterValue(0, &restoredPin), CK_OK);
        EXPECT_EQ(restoredPin, 5);
        EXPECT_EQ(c->GetOutputCount(), 1);
        EXPECT_EQ(Read(Get(api.Resolve, patch, freshLocal)), 77);

        ASSERT_EQ(api.ClosePatch(ctx, patch), BML_OK);
        EXPECT_EQ(root->GetSubBehaviorLinkCount(), 1);
        EXPECT_EQ(edgeAB->GetOutBehaviorIO(), b->GetInput(0));
        EXPECT_EQ(root->GetLocalParameterCount(), 2);
    }
}

TEST_F(BehaviorEdit, SharedInputDoesNotExposeNativePrivateStorage) {
    CKParameterLocal *storage{};
    ASSERT_NO_FATAL_FAILURE(AttachPrivateStream(root, storage));
    auto *origin = root->GetSubBehavior(0)->GetInputParameter(1);
    ASSERT_TRUE(origin);
    ASSERT_EQ(origin->GetRealSource(), storage);
    auto *b = Make("B", root);
    auto *alias = b->CreateInputParameter("alias", CKPGUID_INT);
    ASSERT_EQ(alias->ShareSourceWith(origin), CK_OK);
    ASSERT_EQ(alias->GetRealSource(), storage);
    auto service = BML::Context(ctx).Behavior();
    auto image = service.Inspect(host.Host().ObjectRefs().Issue(root));
    ASSERT_TRUE(image);
    auto input = image->FindFirst("B")->Pin(0);
    EXPECT_EQ(input.Ref()->Get<int>().ValueOr(-1), 42);
    EXPECT_EQ(input.RealSource().Get<int>().Code(), BML_ERROR_ACCESS_DENIED);
    EXPECT_EQ(input.RealSource().Set(55).Code(), BML_ERROR_ACCESS_DENIED);
    int n{};
    ASSERT_EQ(storage->GetValue(&n), CK_OK);
    EXPECT_EQ(n, 42);
}

class PatchRetirement : public BehaviorEdit {
protected:
    void Check(BML::Access level) {
        auto *a = Make("A", root), *b = Make("B", root), *c = Make("C", root), *d = Make("D", root);
        auto *link = Edge(a, b);
        auto *pin = b->CreateInputParameter("data", CKPGUID_INT);
        auto provider = host.LoadBuiltinMod("debugutilities");
        ASSERT_TRUE(provider.Context);
        auto ref = host.Host().ObjectRefs().Issue(root);
        auto reader = BML::Context(ctx).Behavior();
        auto source = [&]() {
            auto v = reader.Inspect(ref);
            EXPECT_TRUE(v);
            return v->FindFirst("B")->Pin("data").RealSource();
        };
        {
            auto service = BML::Context(provider.Context).Behavior();
            auto view = service.Inspect(ref);
            ASSERT_TRUE(view);
            auto edit = view->Edit();
            edit.BindTo(edit.AddLocal("OwnedData", 42, level), view->FindFirst("B")->Pin("data"));
            auto edge = view->NextLink(*view->FindFirst("A"));
            ASSERT_TRUE(edge);
            edit.Reconnect(*edge, edge->From(), view->FindFirst("C")->In(0));
            auto installed = service.Commit(edit);
            ASSERT_TRUE(installed) << installed.Code();
            ASSERT_EQ(link->GetOutBehaviorIO(), c->GetInput(0));
            EXPECT_EQ(source().Get<int>().Code(),
                      level == BML::Access::Private ? BML_ERROR_ACCESS_DENIED : BML_OK);
            EXPECT_EQ(source().Set(71).Code(), BML_ERROR_ACCESS_DENIED);
            ASSERT_EQ(link->SetOutBehaviorIO(d->GetInput(0)), CK_OK);
            EXPECT_EQ(installed->Close().Code(), BML_ERROR_ROLLBACK_CONFLICT);
            EXPECT_EQ(source().Set(72).Code(), BML_ERROR_ACCESS_DENIED);
        }
        host.UnloadMod(provider);
        ASSERT_EQ(link->GetOutBehaviorIO(), d->GetInput(0));
        ASSERT_TRUE(pin->GetRealSource());
        if (level == BML::Access::Private)
            EXPECT_EQ(source().Get<int>().Code(), BML_ERROR_ACCESS_DENIED);
        EXPECT_EQ(source().Set(73).Code(), BML_ERROR_ACCESS_DENIED) << "after retiring owner";
        int n{};
        ASSERT_EQ(pin->GetRealSource()->GetValue(&n), CK_OK);
        EXPECT_EQ(n, 42);
        EXPECT_EQ(link->SetOutBehaviorIO(c->GetInput(0)), CK_OK);
        host.Host().ProcessVirtoolsFrame();
        EXPECT_EQ(link->GetOutBehaviorIO(), b->GetInput(0));
        EXPECT_EQ(root->GetLocalParameterCount(), 0);
    }
};

TEST_F(PatchRetirement, PrivateLocalStaysProtectedAfterUnloadWithRollbackConflict) {
    Check(BML::Access::Private);
}

TEST_F(PatchRetirement, ReadOnlyLocalStaysProtectedAfterUnloadWithRollbackConflict) {
    Check(BML::Access::ReadOnly);
}

TEST_F(BehaviorEdit, CachedAndFreshSourceStayProtectedUntilRestore) {
    auto *a = Make("A", root), *b = Make("B", root), *c = Make("C", root), *d = Make("D", root);
    auto *edge = Edge(a, b);
    auto *pin = b->CreateInputParameter("data", CKPGUID_INT);
    auto ref = host.Host().ObjectRefs().Issue(root);
    auto service = BML::Context(ctx).Behavior();
    auto view = service.Inspect(ref);
    auto edit = view->Edit();
    edit.BindTo(edit.AddLocal("Data", 42, BML::Access::ReadOnly),
                view->FindFirst("B")->Pin("data"));
    auto route = view->NextLink(*view->FindFirst("A"));
    edit.Reconnect(*route, route->From(), view->FindFirst("C")->In(0));
    auto patch = service.Commit(edit);
    ASSERT_TRUE(patch);
    auto read = [&]() { return service.Inspect(ref)->FindFirst("B")->Pin("data").RealSource(); };
    auto before = read();
    ASSERT_TRUE(before.IsValid());
    ASSERT_EQ(edge->SetOutBehaviorIO(d->GetInput(0)), CK_OK);
    ASSERT_EQ(patch->Close().Code(), BML_ERROR_ROLLBACK_CONFLICT);
    host.Host().ProcessVirtoolsFrame();
    EXPECT_EQ(before.Set(71).Code(), BML_ERROR_ACCESS_DENIED);
    EXPECT_EQ(read().Set(72).Code(), BML_ERROR_ACCESS_DENIED);
    ASSERT_EQ(edge->SetOutBehaviorIO(c->GetInput(0)), CK_OK);
    host.Host().ProcessVirtoolsFrame();
    EXPECT_EQ(pin->GetRealSource(), nullptr);
    EXPECT_EQ(root->GetLocalParameterCount(), 0);
    EXPECT_FALSE(before.IsValid());
}

TEST_F(BehaviorEdit, FailedBatchDoesNotExposePrivateStorageDuringRollback) {
    auto *a = Make("A", root), *b = Make("B", root), *c = Make("C", root), *d = Make("D", root);
    auto *pin = b->CreateInputParameter("data", CKPGUID_INT);
    auto *edge = Edge(a, b, 3);
    auto *peer = Make("Peer");
    auto view = Inspect(root);
    Id edits[]{Get(api.BeginEdit, view), Draft(peer)};
    int32_t n = 42;
    BML_BehaviorValue v{BML_BehaviorIntType(), &n, sizeof n};
    auto local = Get(api.AddLocal, edits[0], "Private", &v, BML_BEHAVIOR_PRIVATE);
    ASSERT_EQ(api.BindTo(ctx, edits[0], local, Slot(Find(view, "B"), BML_BEHAVIOR_PIN)), BML_OK);
    auto from = Find(view, "A");
    ASSERT_EQ(api.Reconnect(ctx, edits[0], Get(api.NextLink, from, nullptr),
                            Slot(from, BML_BEHAVIOR_OUT), Slot(Find(view, "C"), BML_BEHAVIOR_IN),
                            0),
              BML_OK);
    Id child{};
    ASSERT_EQ(api.CreateBlock({RejectId.d1, RejectId.d2}, &child), BML_OK);
    Get(api.Add, edits[1], child);
    EXPECT_EQ(api.Release(0, child), BML_OK);
    Id patch{};
    rejectedEdge = edge;
    externalTarget = d->GetInput(0);
    int rc = api.Commit(ctx, edits, 2, "conflict", &patch);
    rejectedEdge = nullptr;
    externalTarget = nullptr;
    ASSERT_EQ(rc, BML_ERROR_ROLLBACK_CONFLICT);
    EXPECT_EQ(patch, 0u);
    ASSERT_TRUE(pin->GetRealSource());
    auto reader = BML::Context(ctx).Behavior();
    auto snap = reader.Inspect(host.Host().ObjectRefs().Issue(root));
    ASSERT_TRUE(snap);
    auto source = snap->FindFirst("B")->Pin("data").RealSource();
    EXPECT_EQ(source.Get<int>().Code(), BML_ERROR_ACCESS_DENIED);
    EXPECT_EQ(source.Set(74).Code(), BML_ERROR_ACCESS_DENIED);
    EXPECT_EQ(pin->GetRealSource()->GetValue(&n), CK_OK);
    EXPECT_EQ(n, 42);
    ASSERT_EQ(edge->SetOutBehaviorIO(c->GetInput(0)), CK_OK);
    BML::GraphRuntime::Drain();
    Advance();
    EXPECT_EQ(root->GetLocalParameterCount(), 0);
}

TEST_F(BehaviorEdit, ReplaceRejectsAnEditRootOwnedByThePreviousPatch) {
    Id sub{}, input{};
    ASSERT_EQ(api.CreateGraph("Child", &sub), BML_OK);
    ASSERT_EQ(api.AddGraphPort(0, sub, 0, BML_BEHAVIOR_IN, "In", {}, nullptr, &input), BML_OK);
    auto edit = Draft(root), child = Get(api.Add, edit, sub);
    EXPECT_EQ(api.Release(0, input), BML_OK);
    EXPECT_EQ(api.Release(0, sub), BML_OK);
    auto patch = Install(edit);
    auto live = Get(api.Resolve, patch, child);
    ASSERT_TRUE(Live(live));
    auto snap = Get(api.InspectChild, Find(Inspect(root), "Child"));
    auto replacement = Get(api.BeginEdit, snap);
    auto loc = Local(replacement, 31);
    auto rc = api.Replace(ctx, patch, &replacement, 1);
    EXPECT_EQ(rc, BML_ERROR_BUSY);
    EXPECT_TRUE(Live(patch));
    EXPECT_TRUE(Live(live));
    EXPECT_EQ(root->GetSubBehaviorCount(), 1);
    Id rejected{};
    EXPECT_NE(api.Resolve(ctx, patch, loc, &rejected), BML_OK);
    auto *other = Make("Independent");
    auto independent = Draft(other);
    auto data = Local(independent, 7);
    ASSERT_EQ(api.Replace(ctx, patch, &independent, 1), BML_OK);
    EXPECT_FALSE(Live(live));
    EXPECT_TRUE(Live(patch));
    EXPECT_EQ(Read(Get(api.Resolve, patch, data)), 7);
    EXPECT_EQ(api.ClosePatch(ctx, patch), BML_OK);
    EXPECT_EQ(other->GetLocalParameterCount(), 0);
}

TEST_F(BehaviorEdit, ReplacementValidatesAllRootsBeforeChangingEitherGraph) {
    auto service = BML::Context(ctx).Behavior();
    auto inspect = [&](CKBehavior *node) {
        return service.Inspect(host.Host().ObjectRefs().Issue(node));
    };
    BML::Graph outer("Outer"), inner("Inner");
    inner.AddInput("In");
    auto nested = outer.Add(inner);
    outer.Flow(outer.AddInput("In"), nested.In(0));
    auto mainView = inspect(root);
    ASSERT_TRUE(mainView);
    auto original = mainView->Edit();
    auto symbol = original.Add(outer);
    auto patch = service.Commit(original);
    ASSERT_TRUE(patch);
    auto old = patch->Resolve(symbol);
    ASSERT_TRUE(old);

    auto tree = inspect(root);
    ASSERT_TRUE(tree);
    auto first = tree->FindUnique("Outer");
    ASSERT_TRUE(first);
    auto branch = first->Inspect();
    ASSERT_TRUE(branch);
    auto second = branch->FindUnique("Inner");
    ASSERT_TRUE(second);
    auto leaf = second->Inspect();
    ASSERT_TRUE(leaf);
    auto dependent = leaf->Edit();
    dependent.AddLocal("WouldDisappear", 42);

    auto *peer = Make("Independent");
    auto peerView = inspect(peer);
    ASSERT_TRUE(peerView);
    auto independent = peerView->Edit();
    auto data = independent.AddLocal("Data", 17, BML::Access::ReadWrite);
    EXPECT_EQ(patch->Replace({independent, dependent}).Code(), BML_ERROR_BUSY);
    EXPECT_TRUE(old->IsValid());
    EXPECT_EQ(peer->GetLocalParameterCount(), 0);
    EXPECT_FALSE(patch->Resolve(data));

    // A rejected batch leaves the independent draft available for resubmission.
    ASSERT_TRUE(patch->Replace(independent));
    EXPECT_FALSE(old->IsValid());
    EXPECT_EQ(root->GetSubBehaviorCount(), 0);
    auto live = patch->Resolve(data);
    ASSERT_TRUE(live);
    EXPECT_EQ(live->Get<int>().ValueOr(0), 17);
    EXPECT_TRUE(patch->Close());
    EXPECT_EQ(peer->GetLocalParameterCount(), 0);
}

TEST_F(BehaviorEdit, BoundObjectPinKeepsDeclaredTypeSeparateFromItsEntitySource) {
    auto *obj = host.CK()->CreateObject(CKCID_3DOBJECT);
    auto id = obj->GetID();
    auto *src = root->CreateLocalParameter("Entity", CKPGUID_3DENTITY);
    auto *pin = root->CreateInputParameter("Object", CKPGUID_OBJECT);
    ASSERT_EQ(src->SetValue(&id, sizeof id), CK_OK);
    ASSERT_EQ(pin->SetDirectSource(src), CK_OK);
    ASSERT_EQ(pin->GetGUID(), CKPGUID_OBJECT);
    auto service = BML::Context(ctx).Behavior();
    auto view = service.Inspect(host.Host().ObjectRefs().Issue(root));
    ASSERT_TRUE(view);
    auto input = view->Pin(0);
    auto type = BML_BehaviorEntityType();
    EXPECT_TRUE(input.RealSource().Get<BML_ObjectRef>(type));
    EXPECT_TRUE(input.Ref()->Get<BML_ObjectRef>());
    EXPECT_EQ(input.Ref()->Get<BML_ObjectRef>(type).Code(), BML_ERROR_TYPE_MISMATCH);
}

TEST_F(BehaviorEdit, OutOfOrderCloseOnAppendedPortDefersUntilDownstreamLinkCloses) {
    auto *a = Make("A", root), *b = Make("B", root);
    ASSERT_TRUE(a && b);
    auto v1 = Inspect(root), e1 = Get(api.BeginEdit, v1);
    auto appendedOut = Get(api.AddGraphPort, e1, Find(v1, "A"), BML_BEHAVIOR_OUT, "Extra", BML_BehaviorGuid{}, nullptr);
    auto appendedRootIn = Get(api.AddGraphPort, e1, Id(0), BML_BEHAVIOR_IN, "ExtraEntry", BML_BehaviorGuid{}, nullptr);
    auto p1 = Install(e1);
    ASSERT_EQ(a->GetOutputCount(), 2);
    ASSERT_EQ(root->GetInputCount(), 2);
    (void)appendedOut;
    (void)appendedRootIn;

    auto v2 = Inspect(root), e2 = Get(api.BeginEdit, v2);
    Get(api.Flow, e2, Slot(Find(v2, "A"), BML_BEHAVIOR_OUT, 1), Slot(Find(v2, "B"), BML_BEHAVIOR_IN, 0), 0, 0);
    Get(api.Flow, e2, Slot(v2, BML_BEHAVIOR_IN, 1), Slot(Find(v2, "A"), BML_BEHAVIOR_IN, 0), 0, 0);
    auto p2 = Install(e2);
    ASSERT_EQ(root->GetSubBehaviorLinkCount(), 2);

    // Closing p1 while p2's links still reference p1's appended ports must not
    // destroy the CKBehaviorIOs or leave half-null links in CK2.
    EXPECT_EQ(api.ClosePatch(ctx, p1), BML_ERROR_ROLLBACK_CONFLICT);
    EXPECT_EQ(a->GetOutputCount(), 2);
    EXPECT_EQ(root->GetInputCount(), 2);
    Id physical{};
    ASSERT_EQ(api.Inspect(ctx, host.Host().ObjectRefs().Issue(root), BML_BEHAVIOR_PHYSICAL, &physical),
              BML_OK);
    Keep(physical);
    EXPECT_EQ(Count(physical, BML_BEHAVIOR_LINKS), 2u);

    // Once p2 closes, draining pending work cleanly retires p1's appended ports too.
    ASSERT_EQ(api.ClosePatch(ctx, p2), BML_OK);
    BML::GraphRuntime::Drain();
    Advance();
    EXPECT_EQ(root->GetSubBehaviorLinkCount(), 0);
    EXPECT_EQ(a->GetOutputCount(), 1);
    EXPECT_EQ(root->GetInputCount(), 1);
}

TEST_F(BehaviorEdit, ChildSubgraphBoundaryPinsStoreLiteralsInsideSubgraph) {
    auto *sub = Make("ChildSubgraph", root);
    ASSERT_NE(sub, nullptr);
    auto *existingPin = sub->CreateInputParameter("Existing", CKPGUID_INT);
    ASSERT_NE(existingPin, nullptr);

    auto service = BML::Context(ctx).Behavior();
    auto top = service.Inspect(host.Host().ObjectRefs().Issue(root));
    ASSERT_TRUE(top);
    auto subNode = top->FindUnique("ChildSubgraph");
    ASSERT_TRUE(subNode);
    auto subSnap = subNode->Inspect();
    ASSERT_TRUE(subSnap);

    auto edit = subSnap->Edit();
    edit.Set(subSnap->Pin(0), 19);
    auto addedPin = edit.AddPin("AddedPin", 73);
    auto patch = service.Commit(edit, "subgraph-pins");
    ASSERT_TRUE(patch) << patch.Code();
    EXPECT_EQ(root->GetLocalParameterCount(), 0);
    EXPECT_EQ(sub->GetLocalParameterCount(), 2);

    int32_t v0 = 0, v1 = 0;
    EXPECT_EQ(sub->GetInputParameterValue(0, &v0), CK_OK);
    EXPECT_EQ(sub->GetInputParameterValue(1, &v1), CK_OK);
    EXPECT_EQ(v0, 19);
    EXPECT_EQ(v1, 73);
    auto resolved = patch->Resolve(addedPin);
    ASSERT_TRUE(resolved);
    EXPECT_EQ(resolved->Get<int>().ValueOr(0), 73);

    ASSERT_TRUE(patch->Close());
    EXPECT_EQ(sub->GetInputParameterCount(), 1);
    EXPECT_EQ(sub->GetLocalParameterCount(), 0);
    EXPECT_EQ(root->GetLocalParameterCount(), 0);
}

TEST_F(BehaviorEdit, DisconnectClearsInputSetAndTargetBindAndDisableRejectsExternalMutationWhileActive) {
    auto *a = Make("A", root), *b = Make("B", root), *c = Make("C", root);
    Edge(a, b);
    auto *origLocal = root->CreateLocalParameter("Orig", CKPGUID_INT);
    int32_t origVal = 7;
    ASSERT_EQ(origLocal->SetValue(&origVal, sizeof origVal), CK_OK);
    auto *pinA = a->CreateInputParameter("Val", CKPGUID_INT);
    ASSERT_EQ(pinA->SetDirectSource(origLocal), CK_OK);
    auto *pinB = b->CreateInputParameter("UnboundVal", CKPGUID_INT);
    ASSERT_NE(pinB, nullptr);

    auto *entity = host.CK()->CreateObject(CKCID_3DOBJECT, const_cast<char *>("TargetEnt"));
    ASSERT_NE(entity, nullptr);
    auto entityRef = host.Host().ObjectRefs().Issue(entity);

    auto service = BML::Context(ctx).Behavior();
    auto snap = service.Inspect(host.Host().ObjectRefs().Issue(root));
    ASSERT_TRUE(snap);
    auto edit = snap->Edit();
    auto nodeA = snap->FindUnique("A");
    auto nodeB = snap->FindUnique("B");
    ASSERT_TRUE(nodeA && nodeB);

    // 1. Set followed by Disconnect on an InputPort must leave the pin unbound.
    edit.Disconnect(nodeA->Pin(0));
    edit.Set(nodeA->Pin(0), 99);
    edit.Disconnect(nodeA->Pin(0));
    edit.Set(nodeB->Pin(0), 123);
    edit.Disconnect(nodeB->Pin(0));

    // 2. BindTo followed by Disconnect on an added targetable block without Block::Target.
    auto entLocal = edit.AddLocal("Ent", BML::Value::As(BML_BehaviorEntityType(), entityRef));
    auto targetable = edit.Add(BML::Block({SnapshotId.d1, SnapshotId.d2}));
    edit.BindTo(entLocal, targetable.Target());
    edit.Disconnect(targetable.Target());

    int hookCalls = 0;
    edit.HookAfter(*nodeA, [&](BML::HookContext &) { ++hookCalls; });

    auto patch = service.Commit(edit, "disconnect-and-rebase");
    ASSERT_TRUE(patch) << patch.Code();
    EXPECT_EQ(pinA->GetDirectSource(), nullptr);
    EXPECT_EQ(pinB->GetDirectSource(), nullptr);
    auto liveTargetable = patch->Resolve(targetable);
    ASSERT_TRUE(liveTargetable);
    auto *nativeTargetable = BML::GraphRuntime::Native(*liveTargetable);
    ASSERT_NE(nativeTargetable, nullptr);
    ASSERT_NE(nativeTargetable->GetTargetParameter(), nullptr);
    EXPECT_EQ(nativeTargetable->GetTargetParameter()->GetDirectSource(), nullptr);

    // 3. External graph mutation while enabled must not overwrite p.baseline on SetEnabled(false).
    Edge(a, c);
    ASSERT_TRUE(patch->SetEnabled(false));
    EXPECT_EQ(pinA->GetDirectSource(), origLocal);
    EXPECT_EQ(patch->SetEnabled(true).Code(), BML_ERROR_OBJECT_INVALID);
    ASSERT_TRUE(patch->Close());
}
