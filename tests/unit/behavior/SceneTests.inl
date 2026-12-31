#include "BML/Guids/Hooks.h"
class BehaviorScene : public BehaviorEdit {
protected:
    struct WatchHook {
        int calls{}, depth{}, released{};
        std::function<int(Id)> fn;
        BML_BehaviorHook hook{sizeof(BML_BehaviorHook),
                              [](void *user, BML_ModContextHandle, Id frame) {
                                  auto &s = *static_cast<WatchHook *>(user);
                                  EXPECT_EQ(s.released, 0);
                                  ++s.calls;
                                  ++s.depth;
                                  int rc = s.fn ? s.fn(frame) : BML_OK;
                                  --s.depth;
                                  return rc;
                              },
                              this,
                              [](void *user) {
                                  auto &s = *static_cast<WatchHook *>(user);
                                  EXPECT_EQ(s.depth, 0);
                                  EXPECT_EQ(++s.released, 1);
                              }};
    } a, b, tap;

    static void Fire(CKBehavior *bb, int in = 0) {
        ASSERT_TRUE(bb);
        for (int i = 0; i < bb->GetOutputCount(); ++i)
            bb->ActivateOutput(i, FALSE);
        bb->Activate(TRUE);
        bb->ActivateInput(in);
        bb->Execute(16.0f);
    }

    CKBehavior *ByName(const char *name) {
        for (int i = 0; i < root->GetSubBehaviorCount(); ++i) {
            auto *bb = root->GetSubBehavior(i);
            if (std::string(bb->GetName()) == name)
                return bb;
        }
        return nullptr;
    }

    void SafePoint() {
        BML::GraphRuntime::Drain();
        Advance();
    }
};

TEST_F(BehaviorScene, SharedEdgeOrderSkipTapAndRedirectRemainIndependent) {
    auto *start = Make("A", root), *end = Make("B", root), *other = Make("C", root);
    auto *edge = Edge(start, end, 5);
    auto view = Inspect(root), av = Find(view, "A"), bv = Find(view, "B"), cv = Find(view, "C");
    auto link = Get(api.NextLink, av, nullptr);
    auto one = Get(api.BeginEdit, view), two = Get(api.BeginEdit, view),
         observe = Get(api.BeginEdit, view);
    ASSERT_EQ(api.HookAfter(ctx, one, av, &a.hook), BML_OK);
    ASSERT_EQ(api.HookBefore(ctx, two, bv, &b.hook), BML_OK);
    ASSERT_EQ(api.Tap(ctx, observe, Slot(av, BML_BEHAVIOR_OUT), &tap.hook), BML_OK);
    auto p = Install(one), q = Install(two), t = Install(observe);
    ASSERT_EQ(root->GetSubBehaviorCount(), 5);
    auto *shim = edge->GetOutBehaviorIO()->GetOwner(), *watch = ByName("Tap");
    ASSERT_NE(shim, end);
    ASSERT_TRUE(watch);
    std::vector<int> order;
    Id escaped{};
    a.fn = [&](Id f) {
        escaped = f;
        order.push_back(1);
        float delta{};
        EXPECT_EQ(api.HookDeltaTime(ctx, f, &delta), BML_OK);
        if (a.calls == 1)
            EXPECT_FLOAT_EQ(delta, 16.f);
        EXPECT_EQ(api.Retain(ctx, f), BML_ERROR_INVALID_HANDLE);
        EXPECT_EQ(api.Release(ctx, f), BML_ERROR_INVALID_HANDLE);
        EXPECT_TRUE(Live(Get(api.HookNode, f)));
        EXPECT_EQ(api.ActivateOutput(ctx, f, 0), BML_ERROR_ACCESS_DENIED);
        if (a.calls == 1) {
            EXPECT_EQ(api.Skip(ctx, f), BML_OK);
            EXPECT_EQ(api.Skip(ctx, f), BML_OK);
        }
        return BML_OK;
    };
    b.fn = [&](Id f) {
        order.push_back(2);
        uint32_t skipped{};
        EXPECT_EQ(api.HookIsSkipped(ctx, f, &skipped), BML_OK);
        EXPECT_EQ(skipped, b.calls == 1);
        return BML_OK;
    };
    tap.fn = [&](Id f) {
        EXPECT_EQ(api.Skip(ctx, f), BML_ERROR_ACCESS_DENIED);
        EXPECT_EQ(api.ActivateAllOutputs(ctx, f), BML_ERROR_ACCESS_DENIED);
        return BML_OK;
    };
    // CKBehavior::Execute does not set the manager's frame delta.
    CKBehaviorContext frame{};
    frame.Behavior = shim;
    frame.DeltaTime = 16.f;
    shim->ActivateInput(0);
    ASSERT_EQ(shim->GetFunction()(frame), CKBR_OK);
    EXPECT_FALSE(shim->IsOutputActive(0));
    EXPECT_FALSE(Live(escaped));
    EXPECT_EQ(api.Skip(ctx, escaped), BML_ERROR_INVALID_HANDLE);
    auto redirect = Get(api.BeginEdit, view);
    ASSERT_EQ(api.Reconnect(ctx, redirect, link, Slot(av, BML_BEHAVIOR_OUT),
                            Slot(cv, BML_BEHAVIOR_IN), 0),
              BML_OK);
    auto r = Install(redirect);
    ASSERT_EQ(edge->GetOutBehaviorIO()->GetOwner(), shim);
    Fire(shim);
    EXPECT_TRUE(shim->IsOutputActive(0));
    EXPECT_EQ(order, (std::vector<int>{1, 2, 1, 2}));
    Fire(watch);
    EXPECT_EQ(tap.calls, 1);
    EXPECT_EQ(edge->GetInitialActivationDelay(), 5);
    auto fresh = Inspect(root);
    EXPECT_EQ(Name(Get(api.Next, Find(fresh, "A"), nullptr)), "C");
    EXPECT_EQ(api.ClosePatch(ctx, p), BML_OK);
    EXPECT_EQ(a.released, 1);
    Fire(shim);
    EXPECT_EQ(a.calls, 2);
    EXPECT_EQ(b.calls, 3);
    EXPECT_EQ(api.ClosePatch(ctx, q), BML_OK);
    EXPECT_EQ(b.released, 1);
    EXPECT_EQ(edge->GetOutBehaviorIO(), other->GetInput(0));
    Fire(watch);
    EXPECT_EQ(tap.calls, 2);
    EXPECT_EQ(api.ClosePatch(ctx, r), BML_OK);
    EXPECT_EQ(edge->GetOutBehaviorIO(), end->GetInput(0));
    EXPECT_EQ(api.ClosePatch(ctx, t), BML_OK);
    EXPECT_EQ(tap.released, 1);
    EXPECT_EQ(root->GetSubBehaviorCount(), 3);
    EXPECT_EQ(root->GetSubBehaviorLinkCount(), 1);
}

TEST_F(BehaviorScene, CustomNodeControlsOutputsAndIsolatesFailure) {
    auto e = Draft(root);
    auto n = Get(api.CreateHook, e, "Switch", 2, 3, &a.hook);
    auto input = Slot(n, BML_BEHAVIOR_IN, 1);
    Get(api.Flow, e, Slot(n, BML_BEHAVIOR_OUT, 2), Slot(Block(e), BML_BEHAVIOR_IN), 0, 0);
    auto p = Install(e);
    ASSERT_TRUE(Live(Get(api.Resolve, p, input)));
    auto *bb = ByName("Switch");
    ASSERT_TRUE(bb);
    ASSERT_EQ(bb->GetOutputCount(), 3);
    a.fn = [&](Id f) {
        EXPECT_EQ(api.Skip(ctx, f), BML_ERROR_ACCESS_DENIED);
        uint32_t active{};
        EXPECT_EQ(api.HookInputActive(ctx, f, 1, &active), BML_OK);
        EXPECT_EQ(active, 1u);
        EXPECT_EQ(api.HookInputActive(ctx, f, 2, &active), BML_ERROR_NOT_FOUND);
        EXPECT_EQ(api.ActivateOutput(ctx, f, 3), BML_ERROR_NOT_FOUND);
        if (a.calls == 1)
            return BML_OK;
        EXPECT_EQ(api.ActivateOutput(ctx, f, 0), BML_OK);
        EXPECT_EQ(api.ActivateOutput(ctx, f, 2), BML_OK);
        EXPECT_EQ(api.ActivateOutput(ctx, f, 2), BML_OK);
        if (a.calls == 2)
            return BML_OK;
        EXPECT_EQ(api.ActivateAllOutputs(ctx, f), BML_OK);
        return BML_ERROR_FAIL;
    };
    Fire(bb, 1);
    for (int i = 0; i < 3; ++i)
        EXPECT_FALSE(bb->IsOutputActive(i));
    Fire(bb, 1);
    EXPECT_TRUE(bb->IsOutputActive(0));
    EXPECT_FALSE(bb->IsOutputActive(1));
    EXPECT_TRUE(bb->IsOutputActive(2));
    Fire(bb, 1);
    for (int i = 0; i < 3; ++i)
        EXPECT_FALSE(bb->IsOutputActive(i));
    Fire(bb, 1);
    EXPECT_EQ(a.calls, 3);
    SafePoint();
    EXPECT_EQ(a.released, 1);
    ASSERT_EQ(api.ClosePatch(ctx, p), BML_OK);
    EXPECT_EQ(a.released, 1);
    EXPECT_EQ(root->GetSubBehaviorCount(), 0);
}

TEST_F(BehaviorScene, UncommittedEditOwnsAcceptedCallbacksOnly) {
    auto *start = Make("A", root);
    Edge(start, Make("B", root));
    Edge(start, Make("C", root));
    auto g = Inspect(root), node = Find(g, "A");
    Id edit{};
    ASSERT_EQ(api.BeginEdit(ctx, g, &edit), BML_OK);
    EXPECT_EQ(api.HookAfter(ctx, edit, node, &a.hook), BML_ERROR_AMBIGUOUS);
    auto invalid = a.hook;
    invalid.StructSize--;
    EXPECT_EQ(api.HookBefore(ctx, edit, node, &invalid), BML_ERROR_INVALID_PARAMETER);
    EXPECT_EQ(a.released, 0);
    auto edge = Get(api.NextLink, node, nullptr);
    EXPECT_EQ(api.Hook(ctx, edit, edge, &b.hook), BML_OK);
    EXPECT_EQ(api.Release(ctx, edit), BML_OK);
    EXPECT_EQ(b.released, 1);
    EXPECT_EQ(a.released, 0);
    EXPECT_EQ(root->GetSubBehaviorCount(), 3);
}

TEST_F(BehaviorScene, ReentryAndSelfCloseRevokeAdmissionBeforeReleasingCapture) {
    auto *edge = Edge(Make("A", root), Make("B", root));
    auto view = Inspect(root), e = Get(api.BeginEdit, view);
    auto link = Get(api.NextLink, Find(view, "A"), nullptr);
    ASSERT_EQ(api.Hook(ctx, e, link, &a.hook), BML_OK);
    auto p = Install(e);
    auto *shim = edge->GetOutBehaviorIO()->GetOwner();
    a.fn = [&](Id frame) {
        if (a.depth == 1) {
            EXPECT_EQ(api.Skip(ctx, frame), BML_OK);
            Fire(shim);
            uint32_t skipped{};
            EXPECT_EQ(api.HookIsSkipped(ctx, frame, &skipped), BML_OK);
            EXPECT_EQ(skipped, 1u);
        } else {
            uint32_t skipped{};
            EXPECT_EQ(api.HookIsSkipped(ctx, frame, &skipped), BML_OK);
            EXPECT_EQ(skipped, 0u);
            EXPECT_EQ(api.ClosePatch(ctx, p), BML_OK);
            EXPECT_FALSE(Live(p));
            Fire(shim);
        }
        EXPECT_EQ(a.released, 0);
        return BML_OK;
    };
    Fire(shim);
    EXPECT_EQ(a.calls, 2);
    EXPECT_EQ(a.released, 0);
    SafePoint();
    EXPECT_EQ(a.released, 1);
    EXPECT_EQ(root->GetSubBehaviorCount(), 2);
}

TEST_F(BehaviorGraph, SceneScriptAndDetachedInstanceHaveIndependentLifetimes) {
    auto *owner = static_cast<CKBeObject *>(
        host.CK()->CreateObject(CKCID_3DOBJECT, const_cast<char *>("Owner")));
    auto node = Add(block);
    Flow(entry, Slot(node, BML_BEHAVIOR_IN));
    Flow(Slot(node, BML_BEHAVIOR_OUT), done, 3);
    Id s{}, instance{}, view{}, edit{}, patch{};
    EXPECT_EQ(api.CreateScript(ctx, &req, 4, &s), BML_ERROR_INVALID_OWNER);
    req.Owner = host.Host().ObjectRefs().Issue(owner);
    req.HasOwner = 1;
    const auto behaviors = host.CK()->GetObjectsCountByClassID(CKCID_BEHAVIOR);
    const auto links = host.CK()->GetObjectsCountByClassID(CKCID_BEHAVIORLINK);
    ASSERT_EQ(api.Spawn(ctx, &req, &instance), BML_OK);
    EXPECT_EQ(owner->GetScriptCount(), 0);
    ASSERT_EQ(api.CreateScript(ctx, &req, 17, &s), BML_OK);
    ASSERT_EQ(owner->GetScriptCount(), 1);
    EXPECT_EQ(api.Retain(ctx, s), BML_ERROR_INVALID_HANDLE);
    auto *bb = owner->GetScript(0);
    ASSERT_TRUE(bb);
    EXPECT_STREQ(bb->GetName(), "Test");
    EXPECT_EQ(bb->GetOwner(), owner);
    EXPECT_EQ(bb->GetType(), CKBEHAVIORTYPE_SCRIPT);
    EXPECT_EQ(bb->GetParent(), nullptr);
    EXPECT_EQ(bb->GetPriority(), 17);
    EXPECT_FALSE(bb->IsActive());
    EXPECT_EQ(bb->GetSubBehaviorLinkCount(), 2);
    ASSERT_EQ(api.InspectScript(ctx, s, 0, &view), BML_OK);
    ASSERT_EQ(api.BeginEdit(ctx, view, &edit), BML_OK);
    Id added{};
    ASSERT_EQ(api.Add(ctx, edit, block, &added), BML_OK);
    ASSERT_EQ(api.Commit(ctx, &edit, 1, "script", &patch), BML_OK);
    EXPECT_EQ(bb->GetSubBehaviorCount(), 2);
    ASSERT_EQ(api.ActivateScript(ctx, s), BML_OK);
    EXPECT_TRUE(bb->IsActive());
    EXPECT_TRUE(bb->IsInputActive(0));
    ASSERT_EQ(api.DeactivateScript(ctx, s), BML_OK);
    EXPECT_FALSE(bb->IsActive());
    bb->ActivateOutput(0);
    ASSERT_EQ(api.RestartScript(ctx, s), BML_OK);
    EXPECT_FALSE(bb->IsOutputActive(0));
    EXPECT_TRUE(bb->IsActive());
    EXPECT_TRUE(bb->IsInputActive(0));
    ASSERT_EQ(api.ClosePatch(ctx, patch), BML_OK);
    EXPECT_EQ(bb->GetSubBehaviorCount(), 1);
    ASSERT_EQ(api.CloseScript(ctx, s), BML_OK);
    ASSERT_EQ(api.CloseScript(ctx, s), BML_OK);
    EXPECT_EQ(owner->GetScriptCount(), 0);
    EXPECT_EQ(api.RestartScript(ctx, s), BML_ERROR_INVALID_HANDLE);
    EXPECT_FALSE(Live(s));
    EXPECT_TRUE(Live(instance));
    size_t historical{};
    EXPECT_EQ(api.Count(ctx, view, BML_BEHAVIOR_NODES, &historical), BML_OK);
    EXPECT_EQ(historical, 1u);
    for (auto id : {patch, added, edit, view, s, instance})
        EXPECT_EQ(api.Release(ctx, id), BML_OK);
    Advance();
    EXPECT_EQ(host.CK()->GetObjectsCountByClassID(CKCID_BEHAVIOR), behaviors);
    EXPECT_EQ(host.CK()->GetObjectsCountByClassID(CKCID_BEHAVIORLINK), links);
}

TEST_F(BehaviorGraph, ScriptOwnerFailureAndLastReleaseNeverLeaveAnAttachedRoot) {
    auto *owner = static_cast<CKBeObject *>(
        host.CK()->CreateObject(CKCID_3DOBJECT, const_cast<char *>("Owner")));
    req.HasOwner = 1;
    req.Owner = host.Host().ObjectRefs().Issue(owner);
    Id id{};
    auto wrong = req;
    wrong.Description = block;
    ASSERT_EQ(api.CreateScript(ctx, &wrong, 0, &id), BML_ERROR_TYPE_MISMATCH);
    EXPECT_EQ(owner->GetScriptCount(), 0);
    ASSERT_EQ(api.CreateScript(ctx, &req, 0, &id), BML_OK);
    ASSERT_EQ(api.Release(ctx, id), BML_OK);
    ASSERT_EQ(owner->GetScriptCount(), 0);
    ASSERT_EQ(api.CreateScript(ctx, &req, 0, &id), BML_OK);
    host.CK()->DestroyObject(owner);
    Advance();
    EXPECT_FALSE(Live(id));
    EXPECT_EQ(api.ActivateScript(ctx, id), BML_ERROR_INVALID_HANDLE);
    EXPECT_EQ(api.Release(ctx, id), BML_OK);
    EXPECT_EQ(api.CreateScript(ctx, &req, 0, &id), BML_ERROR_INVALID_OWNER);
    EXPECT_EQ(id, 0u);
}

using FireHookFn = int(BML_CDECL *)(void *);
extern "C" int BML_CDECL CheckBehaviorSceneC(const BML_BehaviorInterface *, BML_ModContextHandle,
                                             BML_ObjectRef, FireHookFn, void *);
extern "C" int BML_CDECL CheckBehaviorSceneCpp(const BML_BehaviorInterface *, BML_ModContextHandle,
                                               BML_ObjectRef, FireHookFn, void *);

TEST_F(BehaviorScene, NativeClientsAttachScriptsAndInvokeCustomHooks) {
    auto *owner = static_cast<CKBeObject *>(
        host.CK()->CreateObject(CKCID_3DOBJECT, const_cast<char *>("Owner")));
    auto fire = +[](void *p) {
        auto *o = static_cast<CKBeObject *>(p);
        if (o->GetScriptCount() != 1 || o->GetScript(0)->GetSubBehaviorCount() != 1)
            return -1;
        auto *bb = o->GetScript(0)->GetSubBehavior(0);
        Fire(bb, 1);
        int mask = 0;
        for (int i = 0; i < bb->GetOutputCount(); ++i)
            if (bb->IsOutputActive(i))
                mask |= 1 << i;
        return mask;
    };
    for (auto run : {CheckBehaviorSceneC, CheckBehaviorSceneCpp}) {
        ASSERT_EQ(run(&api, ctx, host.Host().ObjectRefs().Issue(owner), fire, owner), 0)
            << "consumer line";
        ASSERT_EQ(owner->GetScriptCount(), 0);
    }
}

TEST_F(BehaviorScene, NestedCustomCallsKeepSeparateInputAndOutputSelections) {
    auto edit = Draft(root);
    Get(api.CreateHook, edit, "Reenter", 2, 3, &a.hook);
    Install(edit);
    auto *node = ByName("Reenter");
    ASSERT_TRUE(node);
    a.fn = [&](Id frame) {
        uint32_t value{};
        if (a.depth == 1) {
            EXPECT_EQ(api.ActivateOutput(ctx, frame, 0), BML_OK);
            Fire(node, 1);
            EXPECT_TRUE(node->IsOutputActive(2));
            EXPECT_EQ(api.HookInputActive(ctx, frame, 1, &value), BML_OK);
            EXPECT_EQ(value, 0u);
            EXPECT_EQ(api.HookInputActive(ctx, frame, 0, &value), BML_OK);
            EXPECT_EQ(value, 1u);
        } else {
            EXPECT_EQ(api.HookInputActive(ctx, frame, 1, &value), BML_OK);
            EXPECT_EQ(value, 1u);
            EXPECT_EQ(api.ActivateOutput(ctx, frame, 2), BML_OK);
        }
        return BML_OK;
    };
    Fire(node);
    EXPECT_EQ(a.calls, 2);
    EXPECT_TRUE(node->IsOutputActive(0));
    EXPECT_FALSE(node->IsOutputActive(2));
}

TEST_F(BehaviorScene, AFailedListenerKeepsSkipAndOtherCallbacksContinue) {
    auto *edge = Edge(Make("A", root), Make("B", root));
    auto view = Inspect(root), e = Get(api.BeginEdit, view);
    auto link = Get(api.NextLink, Find(view, "A"), nullptr);
    ASSERT_EQ(api.Hook(ctx, e, link, &a.hook), BML_OK);
    ASSERT_EQ(api.Hook(ctx, e, link, &b.hook), BML_OK);
    auto p = Install(e);
    a.fn = [&](Id f) {
        EXPECT_EQ(api.Skip(ctx, f), BML_OK);
        return BML_ERROR_FAIL;
    };
    b.fn = [&](Id f) {
        uint32_t skipped{};
        EXPECT_EQ(api.HookIsSkipped(ctx, f, &skipped), BML_OK);
        EXPECT_EQ(skipped, b.calls == 1);
        return BML_OK;
    };
    auto *node = edge->GetOutBehaviorIO()->GetOwner();
    Fire(node);
    EXPECT_FALSE(node->IsOutputActive(0));
    SafePoint();
    EXPECT_EQ(a.released, 1);
    Fire(node);
    EXPECT_TRUE(node->IsOutputActive(0));
    EXPECT_EQ(a.calls, 1);
    EXPECT_EQ(b.calls, 2);
    ASSERT_EQ(api.SetEnabled(ctx, p, 0), BML_OK);
    ASSERT_EQ(api.SetEnabled(ctx, p, 1), BML_OK);
    Fire(edge->GetOutBehaviorIO()->GetOwner());
    EXPECT_EQ(a.calls, 1);
    EXPECT_EQ(b.calls, 3);
    ASSERT_EQ(api.ClosePatch(ctx, p), BML_OK);
    EXPECT_EQ(b.released, 1);
    EXPECT_EQ(a.released, 1);
}

TEST_F(BehaviorScene, CopiesNeverInheritListenersAndKeepTheirOwnDefaultFlow) {
    auto *edge = Edge(Make("A", root), Make("B", root));
    auto v = Inspect(root), e = Get(api.BeginEdit, v), av = Find(v, "A");
    ASSERT_EQ(api.HookAfter(ctx, e, av, &a.hook), BML_OK);
    ASSERT_EQ(api.Tap(ctx, e, Slot(av, BML_BEHAVIOR_OUT), &tap.hook), BML_OK);
    Get(api.CreateHook, e, "User", 2, 3, &b.hook);
    auto p = Install(e);
    auto *original = edge->GetOutBehaviorIO()->GetOwner();
    auto copy = [&](CKBehavior *bb) { return CKBehavior::Cast(host.CK()->CopyObject(bb)); };
    auto *shim = copy(original), *custom = copy(ByName("User")), *watch = copy(ByName("Tap"));
    ASSERT_TRUE(shim && custom && watch);
    ASSERT_NE(shim, original);
    for (auto *copy : {shim, custom, watch}) {
        EXPECT_EQ(copy->GetPrototypeGuid(), HOOKS_HOOKBLOCK_GUID);
        ASSERT_EQ(copy->GetLocalParameterCount(), 3);
        EXPECT_EQ(copy->GetLocalParameter(2)->GetGUID(), CKPGUID_BOOL);
    }
    custom->ActivateOutput(2);
    Fire(shim);
    EXPECT_TRUE(shim->IsOutputActive(0));
    Fire(custom, 1);
    for (int i = 0; i < custom->GetOutputCount(); ++i)
        EXPECT_FALSE(custom->IsOutputActive(i));
    Fire(watch);
    EXPECT_EQ(a.calls + b.calls + tap.calls, 0);
    host.CK()->DestroyObject(watch);
    Fire(ByName("Tap"));
    EXPECT_EQ(tap.calls, 1);
    Fire(original);
    EXPECT_EQ(a.calls, 1);
    EXPECT_EQ(api.ClosePatch(ctx, p), BML_OK);
    Fire(shim);
    EXPECT_TRUE(shim->IsOutputActive(0));
    Fire(custom);
    EXPECT_FALSE(custom->IsOutputActive(0));
    EXPECT_EQ(a.calls + b.calls + tap.calls, 2);
    host.CK()->DestroyObject(custom);
    host.CK()->DestroyObject(shim);
}

TEST_F(BehaviorScene, FailedCommitLeavesHookInDraftAndReleasesExactlyOnceOnAbandon) {
    Id edit{};
    ASSERT_EQ(api.BeginEdit(ctx, Inspect(root), &edit), BML_OK);
    Get(api.CreateHook, edit, "Unpublished", 2, 3, &a.hook);
    Id rejection{};
    ASSERT_EQ(api.CreateBlock({RejectId.d1, RejectId.d2}, &rejection), BML_OK);
    Get(api.Add, edit, rejection);
    EXPECT_EQ(api.Release(0, rejection), BML_OK);
    Id p{};
    EXPECT_NE(api.Commit(ctx, &edit, 1, "failed", &p), BML_OK);
    EXPECT_EQ(p, 0u);
    EXPECT_EQ(root->GetSubBehaviorCount(), 0);
    EXPECT_EQ(a.calls, 0);
    EXPECT_EQ(a.released, 0);
    EXPECT_EQ(api.Release(ctx, edit), BML_OK);
    EXPECT_EQ(a.released, 1);
}

extern "C" int BML_CDECL MakeSceneTextC(const BML_BehaviorInterface *, BML_ModContextHandle,
                                        BML_BehaviorHandle, BML_ObjectRef, BML_ObjectRef,
                                        BML_BehaviorHandle *);
extern "C" int BML_CDECL CheckSceneTextCpp(const BML_BehaviorInterface *, BML_ModContextHandle,
                                           BML_ObjectRef, BML_ObjectRef, BML_ObjectRef);

TEST_F(BehaviorScene, TextFactoryCopiesTypedParametersAndRejectsStaleTargets) {
    auto *target = host.CK()->CreateObject(CKCID_2DENTITY, const_cast<char *>("Label"));
    auto *mat = host.CK()->CreateObject(CKCID_MATERIAL, const_cast<char *>("Brush"));
    ASSERT_TRUE(target && mat);
    auto &refs = host.Host().ObjectRefs();
    auto label = refs.Issue(target), brush = refs.Issue(mat);
    for (bool custom : {false, true}) {
        auto e = Draft(root);
        Id node{};
        ASSERT_EQ(MakeSceneTextC(&api, ctx, e, label, custom ? brush : BML_ObjectRef{}, &node),
                  BML_OK);
        Keep(node);
        Id p{};
        ASSERT_EQ(api.Commit(ctx, &e, 1, nullptr, &p), BML_OK);
        Keep(p);
        EXPECT_TRUE(Live(Get(api.Resolve, p, node)));
        ASSERT_EQ(root->GetSubBehaviorCount(), 1);
        auto *bb = root->GetSubBehavior(0);
        ASSERT_EQ(bb->GetPrototypeGuid(), VT_INTERFACE_2DTEXT);
        EXPECT_EQ(bb->GetTarget(), target);
        int font{}, flags{}, alignment{};
        bb->GetLocalParameterValue(0, &flags);
        bb->GetInputParameterValue(0, &font);
        bb->GetInputParameterValue(2, &alignment);
        EXPECT_EQ(font, custom ? 5 : 0);
        EXPECT_EQ(flags, custom ? 7 : 1);
        EXPECT_EQ(alignment, custom ? 2 : 0);
        float size{};
        BML_Rect margin{};
        BML_Vec2 offset{}, indent{};
        bb->GetInputParameterValue(3, &margin);
        bb->GetInputParameterValue(4, &offset);
        bb->GetInputParameterValue(5, &indent);
        bb->GetInputParameterValue(7, &size);
        EXPECT_FLOAT_EQ(margin.left, custom ? 4.f : 2.f);
        EXPECT_FLOAT_EQ(margin.bottom, custom ? 7.f : 2.f);
        EXPECT_FLOAT_EQ(offset.y, custom ? 9.f : 0.f);
        EXPECT_FLOAT_EQ(indent.x, custom ? 10.f : 0.f);
        EXPECT_FLOAT_EQ(size, custom ? .35f : .1f);
        EXPECT_EQ(bb->GetInputParameterObject(6), custom ? mat : nullptr);
        EXPECT_EQ(bb->GetInputParameterObject(8), custom ? mat : nullptr);
        Fire(bb);
        EXPECT_TRUE(bb->IsOutputActive(0));
        EXPECT_EQ(api.ClosePatch(ctx, p), BML_OK);
        EXPECT_EQ(root->GetSubBehaviorCount(), 0);
    }
    ASSERT_EQ(CheckSceneTextCpp(&api, ctx, refs.Issue(root), label, brush), 0) << "consumer line";
    EXPECT_EQ(root->GetSubBehaviorCount(), 0);
    for (auto *o : {mat, target}) {
        auto e = Draft(root);
        Id node{}, p{};
        ASSERT_EQ(MakeSceneTextC(&api, ctx, e, label, o == mat ? brush : BML_ObjectRef{}, &node),
                  BML_OK);
        Keep(node);
        host.CK()->DestroyObject(o);
        EXPECT_NE(api.Commit(ctx, &e, 1, nullptr, &p), BML_OK);
        EXPECT_EQ(p, 0u);
        EXPECT_EQ(root->GetSubBehaviorCount(), 0);
    }
}

TEST_F(BehaviorScene, SelfClosedPatchAndScriptDrainBeforeImmediateNextInspectOrCommit) {
    auto *owner = static_cast<CKBeObject *>(
        host.CK()->CreateObject(CKCID_3DOBJECT, const_cast<char *>("DeferredScriptOwner")));
    ASSERT_TRUE(owner);

    Id scriptGraph{}, scriptIn{}, scriptOut{};
    ASSERT_EQ(api.CreateGraph("TempSceneScript", &scriptGraph), BML_OK);
    ASSERT_EQ(api.AddGraphPort(0, scriptGraph, 0, BML_BEHAVIOR_IN, "In", {}, nullptr, &scriptIn),
              BML_OK);
    ASSERT_EQ(api.AddGraphPort(0, scriptGraph, 0, BML_BEHAVIOR_OUT, "Out", {}, nullptr, &scriptOut),
              BML_OK);
    BML_BehaviorRequest scriptReq{};
    scriptReq.StructSize = sizeof(scriptReq);
    scriptReq.Description = scriptGraph;
    scriptReq.HasOwner = 1;
    scriptReq.Owner = host.Host().ObjectRefs().Issue(owner);
    Id sceneScript{};
    ASSERT_EQ(api.CreateScript(ctx, &scriptReq, 0, &sceneScript), BML_OK);
    Keep(sceneScript);
    for (auto h : {scriptIn, scriptOut, scriptGraph})
        EXPECT_EQ(api.Release(0, h), BML_OK);
    ASSERT_EQ(owner->GetScriptCount(), 1);

    auto *edge = Edge(Make("A", root), Make("B", root));
    auto view = Inspect(root), e1 = Get(api.BeginEdit, view);
    Block(e1);
    Local(e1, 42);
    ASSERT_EQ(api.Hook(ctx, e1, Get(api.NextLink, Find(view, "A"), nullptr), &a.hook), BML_OK);
    auto p1 = Install(e1);
    ASSERT_EQ(root->GetSubBehaviorCount(), 4);
    ASSERT_EQ(root->GetLocalParameterCount(), 1);

    auto *shim = edge->GetOutBehaviorIO()->GetOwner();
    ASSERT_NE(shim, nullptr);
    a.fn = [&](Id) {
        EXPECT_EQ(api.ClosePatch(ctx, p1), BML_OK);
        EXPECT_EQ(api.CloseScript(ctx, sceneScript), BML_OK);
        return BML_OK;
    };
    Fire(shim);

    // Without calling SafePoint()/Drain()/Advance(), the next Inspect/Commit
    // on the main thread must opportunistically drain the deferred closes.
    Id fresh = Inspect(root);
    EXPECT_EQ(Count(fresh), 2u);
    EXPECT_EQ(root->GetSubBehaviorCount(), 2);
    EXPECT_EQ(root->GetLocalParameterCount(), 0);
    EXPECT_EQ(owner->GetScriptCount(), 0);
    EXPECT_EQ(a.released, 1);

    Id e2 = Get(api.BeginEdit, fresh);
    Id added = Local(e2, 99);
    Id p2 = Install(e2);
    EXPECT_EQ(Read(Get(api.Resolve, p2, added)), 99);
    ASSERT_EQ(api.ClosePatch(ctx, p2), BML_OK);
    EXPECT_EQ(root->GetLocalParameterCount(), 0);
}

TEST_F(BehaviorScene, CppHookPreservesResultErrorAndDisablesOnlyThrowingListener) {
    auto *edge = Edge(Make("A", root), Make("B", root));
    auto service = BML::Context(ctx).Behavior();
    auto snap = service.Inspect(host.Host().ObjectRefs().Issue(root));
    ASSERT_TRUE(snap);
    auto link = snap->NextLink(snap->FindUnique("A").Value());
    ASSERT_TRUE(link);

    int firstCalls = 0, secondCalls = 0;
    auto e1 = snap->Edit(), e2 = snap->Edit();
    e1.Hook(*link, [&](BML::HookContext &) {
        ++firstCalls;
        (void)BML::Result<int>::Failure(BML_ERROR_NOT_FOUND).Value();
    });
    e2.Hook(*link, [&](BML::HookContext &) { ++secondCalls; });
    auto p1 = service.Commit(e1, "throwing-hook");
    auto p2 = service.Commit(e2, "surviving-hook");
    ASSERT_TRUE(p1);
    ASSERT_TRUE(p2);

    auto *shim = edge->GetOutBehaviorIO()->GetOwner();
    Fire(shim);
    EXPECT_EQ(firstCalls, 1);
    EXPECT_EQ(secondCalls, 1);
    Fire(shim);
    EXPECT_EQ(firstCalls, 1);
    EXPECT_EQ(secondCalls, 2);
    EXPECT_TRUE(p1->Close());
    EXPECT_TRUE(p2->Close());
}

TEST_F(BehaviorScene, DeniedInspectDoesNotDrainPendingPatch) {
    auto *edge = Edge(Make("A", root), Make("B", root));
    auto view = Inspect(root), e = Get(api.BeginEdit, view);
    Local(e, 42);
    ASSERT_EQ(api.Hook(ctx, e, Get(api.NextLink, Find(view, "A"), nullptr), &a.hook), BML_OK);
    auto p = Install(e);
    auto *shim = edge->GetOutBehaviorIO()->GetOwner();
    a.fn = [&](Id) {
        EXPECT_EQ(api.ClosePatch(ctx, p), BML_OK);
        return BML_OK;
    };
    Fire(shim);
    ASSERT_EQ(root->GetLocalParameterCount(), 1);
    Id bad{};
    EXPECT_NE(api.Inspect(0, host.Host().ObjectRefs().Issue(root), 0, &bad), BML_OK);
    EXPECT_EQ(root->GetLocalParameterCount(), 1);
    EXPECT_EQ(a.released, 0);
    Inspect(root);
    EXPECT_EQ(root->GetLocalParameterCount(), 0);
    EXPECT_EQ(a.released, 1);
}

TEST_F(BehaviorScene, DisableConflictReleasesDelegateAfterSafePoint) {
    auto *a0 = Make("A", root), *b0 = Make("B", root), *c = Make("C", root), *d = Make("D", root);
    auto *edge = Edge(a0, b0);
    Edge(Make("X", root), Make("Y", root));
    auto g = Inspect(root), e = Get(api.BeginEdit, g), src = Find(g, "A");
    ASSERT_EQ(api.Reconnect(ctx, e, Get(api.NextLink, src, nullptr), Slot(src, BML_BEHAVIOR_OUT),
                            Slot(Find(g, "C"), BML_BEHAVIOR_IN), BML_BEHAVIOR_NORMAL),
              BML_OK);
    ASSERT_EQ(api.Hook(ctx, e, Get(api.NextLink, Find(g, "X"), nullptr), &a.hook), BML_OK);
    auto patch = Install(e);
    ASSERT_EQ(edge->SetOutBehaviorIO(d->GetInput(0)), CK_OK);
    EXPECT_EQ(api.SetEnabled(ctx, patch, 0), BML_ERROR_ROLLBACK_CONFLICT);
    SafePoint();
    EXPECT_FALSE(Live(patch));
    EXPECT_EQ(a.released, 1);
    ASSERT_EQ(edge->SetOutBehaviorIO(c->GetInput(0)), CK_OK);
    SafePoint();
    EXPECT_EQ(edge->GetOutBehaviorIO(), b0->GetInput(0));
    EXPECT_EQ(a.released, 1);
    api.ClosePatch(ctx, patch);
}

TEST_F(BehaviorScene, HookCallbackAllowsCrossGraphEditsAndScriptControlWhileBlockingSameRootScript) {
    auto *peer = Make("PeerGraph");
    auto *sub = Make("SubInRoot", root);
    auto *owner = static_cast<CKBeObject *>(
        host.CK()->CreateObject(CKCID_3DOBJECT, const_cast<char *>("CallbackScriptOwner")));
    auto *labelEntity = static_cast<CK2dEntity *>(
        host.CK()->CreateObject(CKCID_2DENTITY, const_cast<char *>("CallbackLabel")));
    ASSERT_TRUE(peer && sub && owner && labelEntity);

    auto *edge = Edge(Make("A", root), Make("B", root));
    auto view = Inspect(root), e = Get(api.BeginEdit, view);
    ASSERT_EQ(api.Hook(ctx, e, Get(api.NextLink, Find(view, "A"), nullptr), &a.hook), BML_OK);
    auto pRoot = Install(e);
    auto *shim = edge->GetOutBehaviorIO()->GetOwner();
    ASSERT_NE(shim, nullptr);

    a.fn = [&](Id) {
        // Same top-level script (root and its child subgraphs) remains locked while executing.
        Id sameEdit = Draft(root), subSnap = Get(api.InspectChild, Find(Inspect(root), "SubInRoot")),
           subEdit = Get(api.BeginEdit, subSnap), rejected{};
        Local(sameEdit, 1);
        Local(subEdit, 2);
        EXPECT_EQ(api.Commit(ctx, &sameEdit, 1, "same-root", &rejected), BML_ERROR_BUSY);
        EXPECT_EQ(api.Commit(ctx, &subEdit, 1, "same-root-child", &rejected), BML_ERROR_BUSY);
        EXPECT_EQ(api.SetEnabled(ctx, pRoot, 0), BML_ERROR_BUSY);

        // Cross-graph Behavior 2.0 Commit / SetEnabled / ClosePatch succeed synchronously.
        Id peerEdit = Draft(peer);
        Id peerLocal = Local(peerEdit, 55);
        Id peerPatch{};
        EXPECT_EQ(api.Commit(ctx, &peerEdit, 1, "peer-from-hook", &peerPatch), BML_OK);
        if (peerPatch) {
            Keep(peerPatch);
            EXPECT_EQ(Read(Get(api.Resolve, peerPatch, peerLocal)), 55);
            EXPECT_EQ(api.SetEnabled(ctx, peerPatch, 0), BML_OK);
            EXPECT_EQ(api.SetEnabled(ctx, peerPatch, 1), BML_OK);
            EXPECT_EQ(api.ClosePatch(ctx, peerPatch), BML_OK);
        }

        // Legacy unmanaged GraphRuntime::Api() edits (used by ExecuteBB / BGui::Label) succeed on
        // another script and preserve legacy "In 0" / "Out 0" port names.
        auto *gapi = BML::GraphRuntime::Api();
        auto loaderOwner = host.Host().LoaderContextHandle();
        BML::GraphOperations::Key ukey{};
        EXPECT_EQ(gapi->Open(loaderOwner, peer, &ukey), BML_OK);
        if (ukey) {
            auto noopLegacy = [](void *, BML::GraphDetail::Execution *) -> int { return BML_OK; };
            auto *legacyHook = gapi->Hook(ukey, peer, nullptr, nullptr, "HookBlock", 2, 2,
                                          {nullptr, +noopLegacy, nullptr, true});
            EXPECT_NE(legacyHook, nullptr);
            EXPECT_TRUE(BML::GraphRuntime::FinishUnmanaged(loaderOwner, ukey, legacyHook));
            if (legacyHook) {
                EXPECT_STREQ(legacyHook->GetInput(0)->GetName(), "In 0");
                EXPECT_STREQ(legacyHook->GetInput(1)->GetName(), "In 1");
                EXPECT_STREQ(legacyHook->GetOutput(0)->GetName(), "Out 0");
                EXPECT_STREQ(legacyHook->GetOutput(1)->GetName(), "Out 1");
            }
        }

        // Creating and activating/deactivating a SceneScript succeeds inside the hook callback.
        Id sg{}, sgIn{};
        EXPECT_EQ(api.CreateGraph("CallbackSceneScript", &sg), BML_OK);
        EXPECT_EQ(api.AddGraphPort(0, sg, 0, BML_BEHAVIOR_IN, "In", {}, nullptr, &sgIn), BML_OK);
        BML_BehaviorRequest sr{};
        sr.StructSize = sizeof sr;
        sr.Description = sg;
        sr.HasOwner = 1;
        sr.Owner = host.Host().ObjectRefs().Issue(owner);
        Id createdScript{};
        EXPECT_EQ(api.CreateScript(ctx, &sr, 0, &createdScript), BML_OK);
        if (createdScript) {
            EXPECT_EQ(api.ActivateScript(ctx, createdScript), BML_OK);
            EXPECT_EQ(api.DeactivateScript(ctx, createdScript), BML_OK);
            EXPECT_EQ(api.RestartScript(ctx, createdScript), BML_OK);
            EXPECT_EQ(api.CloseScript(ctx, createdScript), BML_OK);
            EXPECT_EQ(api.Release(ctx, createdScript), BML_OK);
        }
        EXPECT_EQ(api.Release(0, sgIn), BML_OK);
        EXPECT_EQ(api.Release(0, sg), BML_OK);
        return BML_OK;
    };

    Fire(shim);
    EXPECT_EQ(a.calls, 1);
    EXPECT_EQ(peer->GetLocalParameterCount(), 0);
    EXPECT_EQ(owner->GetScriptCount(), 0);
    EXPECT_EQ(api.ClosePatch(ctx, pRoot), BML_OK);
}

TEST_F(BehaviorScene, LoadWindowDuringManagedExecutionAllowsPatchingOnlyTheLoadingScript) {
    auto *loaded = Make("LoadedDuringCall");
    auto *unrelated = Make("UnrelatedScript");
    ASSERT_TRUE(loaded && unrelated);

    // Run inside a managed Behavior Call (executionDepth > 0) and open GraphRuntime::Window
    // inside the request extractor to simulate BML::BB::LoadObject -> ObjectLoadHook -> OnLoadScript.
    bool ranWindow = false;
    auto extract = +[](void *user, BML_ModContextHandle, Id, BML_BehaviorEmit, void *) -> int {
        auto &fn = *static_cast<std::function<int()> *>(user);
        return fn();
    };
    std::function<int()> callback = [&]() -> int {
        ranWindow = true;
        BML::GraphRuntime::Window window(loaded);

        Id loadedEdit = Draft(loaded);
        Id loadedLocal = Local(loadedEdit, 88);
        Id loadedPatch{};
        EXPECT_EQ(api.Commit(ctx, &loadedEdit, 1, "onloadscript-patch", &loadedPatch), BML_OK);
        if (loadedPatch) {
            Keep(loadedPatch);
            EXPECT_EQ(Read(Get(api.Resolve, loadedPatch, loadedLocal)), 88);
        }

        Id otherEdit = Draft(unrelated), rejected{};
        Local(otherEdit, 12);
        EXPECT_EQ(api.Commit(ctx, &otherEdit, 1, "outside-load-window", &rejected), BML_ERROR_BUSY);
        return BML_OK;
    };
    ASSERT_EQ(Input(7), BML_OK);
    req.Extract = extract;
    req.UserData = &callback;
    Id callOut{};
    ASSERT_EQ(api.Call(ctx, &req, &callOut), BML_OK);
    EXPECT_EQ(api.Release(ctx, callOut), BML_OK);
    EXPECT_TRUE(ranWindow);
    EXPECT_EQ(loaded->GetLocalParameterCount(), 1);
    EXPECT_EQ(unrelated->GetLocalParameterCount(), 0);
}
