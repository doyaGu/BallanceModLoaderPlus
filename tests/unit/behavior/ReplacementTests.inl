// Cross-root replacements must preserve the identities used by the active patch.
TEST_F(BehaviorEdit, RejectedChildInputReplacementPreservesParentInstallation) {
    auto *a = Make("A", root);
    auto *pin = a->CreateInputParameter("P", CKPGUID_INT);
    int32_t n = 5;
    auto *source = root->CreateLocalParameter("Source", CKPGUID_INT);
    ASSERT_EQ(source->SetValue(&n, sizeof n), CK_OK);
    ASSERT_EQ(pin->SetDirectSource(source), CK_OK);
    auto g = Inspect(root);
    auto e = Get(api.BeginEdit, g);
    auto p = Slot(Find(g, "A"), BML_BEHAVIOR_PIN);
    ASSERT_EQ(api.Disconnect(ctx, e, p), BML_OK);
    n = 20;
    BML_BehaviorValue v{BML_BehaviorIntType(), &n, sizeof n};
    ASSERT_EQ(api.Set(ctx, e, p, &v), BML_OK);
    auto sentinel = Local(e, 77);
    auto patch = Install(e);
    auto was = Get(api.Resolve, patch, sentinel);
    ASSERT_EQ(Read(was), 77);
    int value = 0;
    ASSERT_EQ(a->GetInputParameterValue(0, &value), CK_OK);
    ASSERT_EQ(value, 20);
    auto sub = Get(api.InspectChild, Find(Inspect(root), "A"));
    auto next = Get(api.BeginEdit, sub);
    auto dest = Slot(sub, BML_BEHAVIOR_PIN);
    ASSERT_EQ(api.Disconnect(ctx, next, dest), BML_OK);
    n = 30;
    ASSERT_EQ(api.Set(ctx, next, dest, &v), BML_OK);
    auto rc = api.Replace(ctx, patch, &next, 1);
    EXPECT_EQ(rc, BML_ERROR_BUSY);

    EXPECT_TRUE(Live(patch));
    EXPECT_TRUE(Live(was));
    int32_t actual = -1;
    EXPECT_EQ(a->GetInputParameterValue(0, &actual), CK_OK);
    EXPECT_EQ(actual, 20);
    EXPECT_EQ(api.ClosePatch(ctx, patch), BML_OK);
    EXPECT_EQ(pin->GetDirectSource(), source);
}

TEST_F(BehaviorEdit, IndependentChildReplacementRestoresParent) {
    auto *a = Make("A", root);
    auto first = Draft(root);
    Local(first, 21);
    auto patch = Install(first);
    auto sub = Get(api.InspectChild, Find(Inspect(root), "A"));
    auto next = Get(api.BeginEdit, sub);
    auto l = Local(next, 32);
    ASSERT_EQ(api.Replace(ctx, patch, &next, 1), BML_OK);
    EXPECT_EQ(Read(Get(api.Resolve, patch, l)), 32);
    EXPECT_EQ(root->GetLocalParameterCount(), 0);
    EXPECT_EQ(a->GetLocalParameterCount(), 1);
    ASSERT_EQ(api.ClosePatch(ctx, patch), BML_OK);
    EXPECT_EQ(a->GetLocalParameterCount(), 0);
}

TEST_F(BehaviorEdit, ReplacementCanBeDisabledAndReenabled) {
    auto e1 = Draft(root);
    Local(e1, 21);
    auto patch = Install(e1);
    auto e2 = Draft(root);
    auto l = Local(e2, 32);
    ASSERT_EQ(api.Replace(ctx, patch, &e2, 1), BML_OK);
    EXPECT_EQ(Read(Get(api.Resolve, patch, l)), 32);
    EXPECT_EQ(root->GetLocalParameterCount(), 1);
    ASSERT_EQ(api.SetEnabled(ctx, patch, 0), BML_OK);
    EXPECT_EQ(root->GetLocalParameterCount(), 0);
    ASSERT_EQ(api.SetEnabled(ctx, patch, 1), BML_OK);
    EXPECT_EQ(root->GetLocalParameterCount(), 1);
    EXPECT_EQ(Read(Get(api.Resolve, patch, l)), 32);
    EXPECT_EQ(api.ClosePatch(ctx, patch), BML_OK);
}

TEST_F(BehaviorEdit, ParentAppendedOutputCannotBeUsedByChildReplacement) {
    auto *a = Make("A", root);
    auto g = Inspect(root);
    auto first = Get(api.BeginEdit, g);
    auto view = Find(g, "A");
    Get(api.AddGraphPort, first, view, BML_BEHAVIOR_OUT, "Extra", BML_BehaviorGuid{}, nullptr);
    Get(api.RefreshNode, first, view);
    auto sentinel = Local(first, 33);
    auto patch = Install(first);
    auto ref = Get(api.Resolve, patch, sentinel);
    ASSERT_EQ(a->GetOutputCount(), 2);
    auto sub = Get(api.InspectChild, Find(Inspect(root), "A"));
    auto next = Get(api.BeginEdit, sub);
    Get(api.Flow, next, Slot(sub, BML_BEHAVIOR_IN), Slot(sub, BML_BEHAVIOR_OUT, 1), 0,
        BML_BEHAVIOR_NORMAL);
    auto rc = api.Replace(ctx, patch, &next, 1);

    EXPECT_EQ(rc, BML_ERROR_BUSY);
    EXPECT_TRUE(Live(ref));
    EXPECT_EQ(a->GetOutputCount(), 2);
    EXPECT_EQ(a->GetSubBehaviorLinkCount(), 0);
    EXPECT_EQ(api.ClosePatch(ctx, patch), BML_OK);
    EXPECT_EQ(a->GetOutputCount(), 1);
}

TEST_F(BehaviorEdit, ChildAppendedOutputCannotBeUsedByParentReplacement) {
    auto *a = Make("A", root);
    auto sub = Get(api.InspectChild, Find(Inspect(root), "A"));
    auto first = Get(api.BeginEdit, sub);
    auto extra =
        Get(api.AddGraphPort, first, Id(0), BML_BEHAVIOR_OUT, "Extra", BML_BehaviorGuid{}, nullptr);
    auto patch = Install(first);
    auto ref = Get(api.Resolve, patch, extra);
    ASSERT_EQ(a->GetOutputCount(), 2);
    auto g = Inspect(root);
    auto next = Get(api.BeginEdit, g);
    Get(api.Flow, next, Slot(Find(g, "A"), BML_BEHAVIOR_OUT, 1), Slot(g, BML_BEHAVIOR_OUT), 0,
        BML_BEHAVIOR_NORMAL);
    auto rc = api.Replace(ctx, patch, &next, 1);

    EXPECT_EQ(rc, BML_ERROR_BUSY);
    EXPECT_TRUE(Live(ref));
    EXPECT_EQ(a->GetOutputCount(), 2);
    EXPECT_EQ(root->GetSubBehaviorLinkCount(), 0);
    EXPECT_EQ(api.ClosePatch(ctx, patch), BML_OK);
    EXPECT_EQ(a->GetOutputCount(), 1);
}

TEST_F(BehaviorEdit, CppReplacementRejectsParentLinkToRetiringChildOutput) {
    auto *a = Make("A", root);
    auto rootRef = host.Host().ObjectRefs().Issue(root);
    auto svc = BML::Context(ctx).Behavior();
    auto sub = svc.Inspect(rootRef)->FindUnique("A")->Inspect();
    ASSERT_TRUE(sub);
    auto first = sub->Edit();
    auto extra = first.AddOutput("Extra");
    auto patch = svc.Commit(first);
    ASSERT_TRUE(patch);
    auto prior = patch->Resolve(extra);
    ASSERT_TRUE(prior);
    auto view = svc.Inspect(rootRef);
    ASSERT_TRUE(view);
    auto next = view->Edit();
    auto link = next.Flow(view->FindUnique("A")->Out(1), view->Out(0));
    ASSERT_TRUE(link.IsValid());
    auto rc = patch->Replace(next).Code();
    EXPECT_EQ(rc, BML_ERROR_BUSY);
    EXPECT_TRUE(prior->IsValid());
    EXPECT_EQ(a->GetOutputCount(), 2);
    EXPECT_EQ(root->GetSubBehaviorLinkCount(), 0);
    EXPECT_EQ(patch->Close().Code(), BML_OK);
}

TEST_F(BehaviorEdit, CrossGraphReplacementChecksDependencyAfterIndependentEdit) {
    auto *a = Make("A", root), *peer = Make("Peer");
    auto sub = Get(api.InspectChild, Find(Inspect(root), "A"));
    auto first = Get(api.BeginEdit, sub);
    auto extra =
        Get(api.AddGraphPort, first, Id(0), BML_BEHAVIOR_OUT, "Extra", BML_BehaviorGuid{}, nullptr);
    auto patch = Install(first);
    auto ref = Get(api.Resolve, patch, extra);
    auto g = Inspect(root), dependent = Get(api.BeginEdit, g);
    Get(api.Flow, dependent, Slot(Find(g, "A"), BML_BEHAVIOR_OUT, 1), Slot(g, BML_BEHAVIOR_OUT), 0,
        BML_BEHAVIOR_NORMAL);
    auto independent = Draft(peer);
    Local(independent, 42);
    Id edits[] = {independent, dependent};
    auto rc = api.Replace(ctx, patch, edits, 2);

    EXPECT_EQ(rc, BML_ERROR_BUSY);
    EXPECT_TRUE(Live(ref));
    EXPECT_EQ(a->GetOutputCount(), 2);
    EXPECT_EQ(root->GetSubBehaviorLinkCount(), 0);
    EXPECT_EQ(peer->GetLocalParameterCount(), 0);
    EXPECT_EQ(api.ClosePatch(ctx, patch), BML_OK);
}

TEST_F(BehaviorEdit, CrossGraphReplacementChecksDependencyBeforeIndependentEdit) {
    auto *a = Make("A", root), *peer = Make("Peer");
    auto sub = Get(api.InspectChild, Find(Inspect(root), "A"));
    auto first = Get(api.BeginEdit, sub);
    auto extra =
        Get(api.AddGraphPort, first, Id(0), BML_BEHAVIOR_OUT, "Extra", BML_BehaviorGuid{}, nullptr);
    auto patch = Install(first);
    auto ref = Get(api.Resolve, patch, extra);
    auto g = Inspect(root), dependent = Get(api.BeginEdit, g);
    Get(api.Flow, dependent, Slot(Find(g, "A"), BML_BEHAVIOR_OUT, 1), Slot(g, BML_BEHAVIOR_OUT), 0,
        BML_BEHAVIOR_NORMAL);
    auto independent = Draft(peer);
    Local(independent, 42);
    Id edits[] = {dependent, independent};
    auto rc = api.Replace(ctx, patch, edits, 2);

    EXPECT_EQ(rc, BML_ERROR_BUSY);
    EXPECT_TRUE(Live(ref));
    EXPECT_EQ(a->GetOutputCount(), 2);
    EXPECT_EQ(root->GetSubBehaviorLinkCount(), 0);
    EXPECT_EQ(peer->GetLocalParameterCount(), 0);
    EXPECT_EQ(api.ClosePatch(ctx, patch), BML_OK);
}

TEST_F(BehaviorEdit, AppendedIOConflictsFollowNodeIdentityAcrossRoots) {
    for (unsigned kind : {BML_BEHAVIOR_IN, BML_BEHAVIOR_OUT}) {
        for (bool parentFirst : {false, true}) {
            SCOPED_TRACE(kind);
            SCOPED_TRACE(parentFirst);
            auto *parent = Make("Parent");
            auto *child = Make("Child", parent);
            auto graph = Inspect(parent);
            auto node = Find(graph, "Child");
            auto inner = Get(api.InspectChild, node);
            auto first = Get(api.BeginEdit, parentFirst ? graph : inner);
            auto extra = Get(api.AddGraphPort, first, parentFirst ? node : Id(0), kind, "Extra",
                             BML_BehaviorGuid{}, nullptr);
            if (parentFirst)
                Get(api.RefreshNode, first, node);
            auto patch = Install(first);
            auto current = Inspect(parent);
            auto childView = Find(current, "Child");
            auto inside = Get(api.InspectChild, childView);
            auto next = Get(api.BeginEdit, parentFirst ? inside : current);
            Get(api.AddGraphPort, next, parentFirst ? Id(0) : childView, kind, "Later",
                BML_BehaviorGuid{}, nullptr);
            if (!parentFirst)
                Get(api.RefreshNode, next, childView);
            EXPECT_EQ(api.Replace(ctx, patch, &next, 1), BML_ERROR_BUSY);
            EXPECT_TRUE(Live(patch));
            EXPECT_EQ(kind == BML_BEHAVIOR_IN ? child->GetInputCount() : child->GetOutputCount(),
                      2);
            EXPECT_EQ(api.ClosePatch(ctx, patch), BML_OK);
            EXPECT_EQ(kind == BML_BEHAVIOR_IN ? child->GetInputCount() : child->GetOutputCount(),
                      1);
        }
    }
}

TEST_F(BehaviorEdit, UnrelatedRootCanAppendTheSameIOKindDuringReplacement) {
    auto *peer = Make("Peer");
    auto first = Draft(root);
    Get(api.AddGraphPort, first, Id(0), BML_BEHAVIOR_OUT, "Original", BML_BehaviorGuid{}, nullptr);
    auto patch = Install(first);
    auto next = Draft(peer);
    auto extra =
        Get(api.AddGraphPort, next, Id(0), BML_BEHAVIOR_OUT, "Independent", BML_BehaviorGuid{}, nullptr);
    ASSERT_EQ(api.Replace(ctx, patch, &next, 1), BML_OK);
    EXPECT_EQ(root->GetOutputCount(), 1);
    EXPECT_EQ(peer->GetOutputCount(), 2);
    EXPECT_TRUE(Live(Get(api.Resolve, patch, extra)));
    ASSERT_EQ(api.SetEnabled(ctx, patch, 0), BML_OK);
    EXPECT_EQ(peer->GetOutputCount(), 1);
    ASSERT_EQ(api.SetEnabled(ctx, patch, 1), BML_OK);
    EXPECT_TRUE(Live(Get(api.Resolve, patch, extra)));
    ASSERT_EQ(api.ClosePatch(ctx, patch), BML_OK);
    EXPECT_EQ(peer->GetOutputCount(), 1);
}

TEST_F(BehaviorEdit, SameRootCanReplaceAnOutputWithAnIndependentInput) {
    auto first = Draft(root);
    Get(api.AddGraphPort, first, Id(0), BML_BEHAVIOR_OUT, "Original", BML_BehaviorGuid{}, nullptr);
    auto patch = Install(first);
    auto next = Draft(root);
    auto input =
        Get(api.AddGraphPort, next, Id(0), BML_BEHAVIOR_IN, "Independent", BML_BehaviorGuid{}, nullptr);
    ASSERT_EQ(api.Replace(ctx, patch, &next, 1), BML_OK);
    EXPECT_EQ(root->GetOutputCount(), 1);
    EXPECT_EQ(root->GetInputCount(), 2);
    EXPECT_TRUE(Live(Get(api.Resolve, patch, input)));
    ASSERT_EQ(api.ClosePatch(ctx, patch), BML_OK);
    EXPECT_EQ(root->GetInputCount(), 1);
}
