#include <BML/BB/Logics.hpp>
#include <BML/Behavior.hpp>
#include <type_traits>

#define CHECK(expr)                                                                                \
    do {                                                                                           \
        if (!(expr))                                                                               \
            return __LINE__;                                                                       \
    } while (0)

extern "C" int BML_CDECL CheckBehaviorCpp(const BML_BehaviorInterface *api, BML_ModContextHandle who, BML::Guid probe) {
    const BML::Context ctx(who);
    auto b = ctx.Behavior();
    std::string name = "Number";
    auto block = BML::Block(probe).Entry("In").Pin(name, 21);
    name.clear();
    auto copy = block;
    copy.Pin(0, 11);
    CHECK(b.Validate(block));
    auto tagged = BML::Value::As(BML_BehaviorIntType(), 12);
    auto valid = BML::Block(probe).Pin(0, tagged);
    CHECK(b.Call(valid.Returns<int>(0)).ValueOr(-1) == 24);
    CHECK(b.Validate(BML::Block(probe).Pin(0,BML::Value::As(BML_BehaviorIntType(),true))).Code() == BML_ERROR_TYPE_MISMATCH);
    auto twice = block.Returns<int>("Twice");
    static_assert(std::is_same_v<decltype(b.Call(twice)), BML::Result<int>>);
    CHECK(b.Call(twice).ValueOr(-1) == 42);
    auto o = b.Call(copy);
    CHECK(o && o->IsActive("Out") && !o->IsActive("out"));
    CHECK(o->Out("out").Code() == BML_ERROR_NOT_FOUND);
    CHECK(o->Get<float>(0).ValueOr(-1) == 22.0f);
    CHECK(o->Get<bool>(0).Code() == BML_ERROR_TYPE_MISMATCH);
    BML::Outputs saved = *o;
    o = {};
    CHECK(saved.Get<int>("Twice").ValueOr(-1) == 22);
    int reads = 0;
    auto custom = block.Returns([&](const BML::Outputs &outputs) {
        ++reads;
        return outputs.Get<int>(0);
    });
    CHECK(b.Call(custom).ValueOr(-1) == 42 && reads == 1);
    BML::Behavior raw = custom;
    auto erased = b.Call(raw);
    CHECK(erased && erased->Get<int>(0).ValueOr(-1) == 42 && reads == 1);
    CHECK(b.Call(block.Returns<void>()));
    CHECK(b.Call(block.Returns([](const BML::Outputs &) -> BML::Result<int> {
               throw 42;
           })).Code() == BML_ERROR_FAIL);
    CHECK(b.WithOwner({}).Call(block).Code() == BML_ERROR_INVALID_OWNER);
    CHECK(b.Validate(block));
    CHECK(!b.Validate(BML::Block(probe).Pin("number", 1)));
    CHECK(!b.Validate(BML::Block(probe).Pin(0, 1.5f)));
    CHECK(b.Validate(BML::Block(probe).Pin(0, 2.0f)));
    CHECK(!b.Validate(BML::Block(probe).Pin(std::string_view("Number\0", 7), 12)));
    CHECK(!b.Validate(BML::Block(probe).Pin(0, true)));
    CHECK(b.Call(BML::Block(probe).Pin(0, -1).Returns([&](const BML::Outputs &o) {
               ++reads;
               return o.Get<int>(0);
           })).Code() == BML_ERROR_REQUIRES_CONTINUATION &&
          reads == 1);
    CHECK(std::abs(b.Call(BML::BB::PerSecond(1000.f)).ValueOr(-1) - 16.f) < 0.0001f);
    return 0;
}

template <class P>
concept WritableNumber = requires(P p) { p.Set(1); };
static_assert(WritableNumber<BML::InputRef> && WritableNumber<BML::LocalRef>);
static_assert(!WritableNumber<BML::OutputRef> && !WritableNumber<BML::TargetRef>);
static_assert(!std::is_convertible_v<BML::Instance, BML::InstanceRef>);

extern "C" int BML_CDECL CheckBehaviorRunsCpp(const BML_BehaviorInterface *api, BML_ModContextHandle who, BML::Guid probe,
                     void(BML_CDECL *advance)()) {
    const auto service = BML::Context(who).Behavior();
    const auto immediate = BML::Block(probe).Pin("Number", 21);
    const auto later = BML::Block(probe).Pin("Number", -1);

    using State = BML::TaskState;
    int calls = 0, reads = 0;
    BML::Task observed;
    BML::Outputs saved;
    BML::Events::Handle initial;
    auto typed = immediate.Returns([&](const BML::Outputs &o) {
        ++reads;
        return o.Get<int>("Twice");
    });
    // The first callback can run before Start returns. It can copy both tokens
    // and cancel only itself, without cancelling the task or skipping extraction.
    auto first = service.Start(
        typed,
        [&](const BML::Task &task, const BML::Outputs &o, BML::Events::Handle sub) {
            observed = task;
            saved = o;
            if (!task.IsFinished() && task.GetResult().Code() == BML_ERROR_NOT_READY &&
                sub.IsValid() && sub.NativeHandle() && sub.Cancel() && !sub.IsValid())
                ++calls;
        },
        initial);
    static_assert(std::is_same_v<decltype(first), BML::Result<BML::TypedTask<int>>>);
    CHECK(first && first->State() == State::Succeeded && reads == 1 && calls == 1);
    CHECK(!initial.IsValid() && saved.Get<int>(0).ValueOr(-1) == 42);
    CHECK(first->GetResult().ValueOr(-1) == 42 && first->GetResult().ValueOr(-1) == 42);
    auto raw = observed.GetResult();
    CHECK(raw && raw->IsActive("Out") && raw->Get<int>("Twice").ValueOr(-1) == 42);
    CHECK(first->Cancel() && first->State() == State::Succeeded && reads == 1);
    auto nothing = service.Start(immediate.Returns<void>());
    CHECK(nothing && nothing->GetResult() && nothing->GetResult());
    auto pair = service.Start(immediate.Returns([](const BML::Outputs &o) {
        return BML::Result<std::pair<int, bool>>::Success(
            {o.Get<int>(0).ValueOr(0), o.IsActive(0)});
    }));
    CHECK(pair);
    const auto aggregate = pair->GetResult();
    CHECK(aggregate && *aggregate == std::make_pair(42, true));
    auto failed = service.Start(
        immediate.Returns([](const BML::Outputs &) -> BML::Result<int> { throw 42; }));
    CHECK(failed && failed->State() == State::Failed &&
          failed->GetResult().Code() == BML_ERROR_FAIL);
    auto token = std::make_shared<int>();
    std::weak_ptr<int> lifetime = token;
    CHECK(!service.WithOwner({}).Start(
        typed, [capture = std::move(token)](const BML::Outputs &) { ++*capture; }));
    CHECK(!token && lifetime.expired());
    CHECK(reads == 1);
    auto cancelled = service.Start(
        typed, [](const BML::Task &self, const BML::Outputs &) { (void)self.Cancel(); });
    CHECK(cancelled && cancelled->Cancel());
    advance();
    CHECK(cancelled->State() == State::Cancelled &&
          cancelled->GetResult().Code() == BML_ERROR_CANCELLED);
    CHECK(reads == 1);

    int late = 0;
    auto running =
        service.Start(later.Returns<int>(0), [&](const BML::Outputs &) { ++calls; }, initial);
    CHECK(running && !running->IsFinished() && running->GetResult().Code() == BML_ERROR_NOT_READY);
    CHECK(initial.IsValid());
    auto alias = initial;
    CHECK(alias.Cancel() && !initial.IsValid());
    CHECK(running->OnOutput([&](const BML::Outputs &o) {
        if (o.IsActive(0))
            ++late;
    }));
    auto copy = *running;
    running = {};
    advance();
    CHECK(copy.State() == State::Succeeded && copy.GetResult().ValueOr(0) == -2);
    CHECK(calls == 1 && late == 1);

    BML::InstanceRef weak;
    BML::InputRef retained;
    {
        auto live = service.Spawn(immediate);
        CHECK(live && live->IsValid() && !live->In(0).IsActive());
        weak = live->Ref();
        CHECK(weak.IsValid());
        CHECK(weak.Target().Set({}).Code() == BML_ERROR_NOT_FOUND);
        auto strong = weak.Lock();
        CHECK(strong && strong->IsValid());
        retained = weak.Pin("Number");
        auto missing = weak.Pin("number");
        CHECK(!missing.IsValid() && missing.Error().Code == BML_ERROR_NOT_FOUND);
        CHECK(missing.Set(7).Code() == BML_ERROR_NOT_FOUND &&
              missing.Get<int>().Code() == BML_ERROR_NOT_FOUND);
        CHECK(retained.IsValid() && retained.Get<int>().ValueOr(-1) == 21);
        CHECK(retained.Set(11) && weak.Pin(0).Get<int>().ValueOr(-1) == 11);
        live = {};
        int count = 0;
        auto sub = weak.OnOutput([&](BML::InstanceRef self, const BML::Outputs &o) {
            if (self.IsValid() && o.Get<int>(0).ValueOr(0) == 22)
                ++count;
        });
        static_assert(std::is_same_v<decltype(sub), BML::Result<BML::Events::Handle>>);
        CHECK(sub && sub->IsValid() && sub->NativeHandle());
        CHECK(weak.Activate("In") && weak.Activate() && count == 0);
        advance();
        CHECK(count == 1 && weak.Pout("Twice").Get<int>().ValueOr(0) == 22);
        CHECK(sub->Cancel() && !sub->IsValid());
        CHECK(weak.Activate());
        advance();
        CHECK(count == 1);
    }
    CHECK(!weak.IsValid() && !weak.Lock() && !retained.IsValid() && !retained.Set(3));
    auto fresh = service.Spawn(immediate);
    CHECK(fresh && !weak.IsValid() && !retained.IsValid());
    auto second = *fresh;
    auto ref = second.Ref();
    CHECK(second.Close() && !fresh->IsValid() && !ref.IsValid() && !ref.Lock());
    auto active = service.Spawn(immediate);
    CHECK(active);
    const auto wrong = BML::Context(who ^ 0x10000000).Behavior();
    CHECK(wrong.Start(immediate, [](const BML::Outputs &) {}).Code() == BML_ERROR_INVALID_HANDLE);
    auto release = active->OnOutput([&](const BML::Outputs &) { ++late; });
    CHECK(release && release->IsValid());
    CHECK(release->Cancel());
    CHECK(!release->IsValid() && release->Cancel().Code() == BML_ERROR_INVALID_HANDLE);
    CHECK(active->Activate());
    advance();
    CHECK(late == 1);
    return 0;
}

extern "C" int BML_CDECL CheckBehaviorGraphCpp(const BML_BehaviorInterface *api, BML_ModContextHandle who, BML::Guid probe,
                      void(BML_CDECL *advance)()) {
    const auto service = BML::Context(who).Behavior();
    BML::Graph pulse("Pulse");
    auto entry = pulse.AddInput("Start");
    auto done = pulse.AddOutput("Done");
    auto value = pulse.AddPin("Value", 21);
    auto result = pulse.AddPout("Result", BML_BehaviorIntType());
    pulse.Entry("Start").OwnerPolicy(BML::OwnerPolicy::Optional);
    auto node = pulse.Add(BML::Block(probe));
    pulse.ShareTo(value, node.Pin("Number"));
    pulse.Push(node.Pout("Twice"), result);
    auto first = pulse.Flow(entry, node.In("In"));
    pulse.Flow(node.Out("Out"), done);
    const auto link = first;
    CHECK(link.IsValid() && link.From().IsValid() && link.To().IsValid() && link.Delay() == 0);
    CHECK(service.Validate(pulse));
    CHECK(service.Call(pulse.Returns<int>("Result")).ValueOr(-1) == 42);

    auto copy = pulse;
    CHECK(copy.Nodes().size() == 1 && copy.Links().size() == 2);
    copy.Set(copy.Pin("Value"), 11);
    CHECK(service.Call(copy.Returns<int>(0)).ValueOr(-1) == 22);
    CHECK(service.Call(pulse.Returns<int>(0)).ValueOr(-1) == 42);

    BML::Graph outer("Outer");
    auto child = outer.Add(copy);
    outer.Flow(outer.AddInput("Enter"), child.In("Start"));
    outer.Flow(child.Out("Done"), outer.AddOutput("Leave"));
    outer.Push(child.Pout("Result"), outer.AddPout("Total", BML_BehaviorIntType()));
    copy.Set(copy.Pin(0), 8);
    CHECK(service.Call(outer.Returns<int>("Total")).ValueOr(-1) == 22);
    CHECK(service.Call(copy.Returns<int>(0)).ValueOr(-1) == 16);

    auto rerouted = pulse;
    auto through = rerouted.Add(BML::Block(probe).Pin("Number", 1));
    const auto &alias = rerouted;
    rerouted = alias;
    CHECK(through.IsValid());
    auto oldPort = through.In(0);
    auto fresh = rerouted.Refresh(through);
    CHECK(fresh.In(0).IsValid() && !oldPort.IsValid() && !through.IsValid());
    auto links = rerouted.Links();
    CHECK(links.size() == 2);
    rerouted.Insert(links.front(), fresh);
    rerouted.Reconnect(links.back(), links.back().From(), rerouted.AddOutput("Rerouted"));
    CHECK(rerouted.Links().size() == 3);
    auto outputs = service.Call(rerouted);
    CHECK(outputs && outputs->IsActive("Rerouted") && !outputs->IsActive("Done"));

    auto wrong = pulse;
    auto rejected = wrong.Flow(entry, wrong.Nodes().front().In("In"));
    CHECK(!rejected.IsValid() && rejected.Error().Code == BML_ERROR_INVALID_HANDLE);
    wrong.Flow(wrong.In(0), wrong.Out(0), -1);
    CHECK(service.Validate(wrong).Code() == rejected.Error().Code);
    CHECK(service.Call(wrong).Code() == rejected.Error().Code);
    CHECK(service.Start(wrong).Code() == rejected.Error().Code);
    CHECK(service.Spawn(wrong).Code() == rejected.Error().Code);
    CHECK(first.IsValid() && node.IsValid() && done.IsValid());
    auto expired = [&] {
        auto transient = pulse;
        return transient.Nodes().front();
    }();
    CHECK(!expired.IsValid() && !expired.Pin(0).IsValid());

    auto edit = pulse;
    auto number = edit.Nodes().front().Pin("Number");
    edit.Disconnect(number);
    edit.BindTo(edit.AddLocal("Gain", 5, BML::Access::ReadWrite), number);
    auto live = service.Spawn(edit);
    CHECK(live && live->Local("Gain").Set(6));
    int observed = 0;
    auto sub = live->OnOutput([&](const BML::Outputs &o) {
        if (o.IsActive("Done"))
            observed = o.Get<int>("Result").ValueOr(-1);
    });
    CHECK(sub && live->Activate("Start") && observed == 0);
    advance();
    CHECK(observed == 12 && live->Pout("Result").Get<int>().ValueOr(-1) == 12);
    CHECK(live->Close() && !sub->IsValid());

    auto delayed = pulse;
    delayed.Set(delayed.Pin(0), -1);
    observed = 0;
    auto running = service.Start(delayed.Returns<int>("Result"), [&](const BML::Outputs &o) {
        if (o.IsActive("Done"))
            ++observed;
    });
    CHECK(running && !running->IsFinished() && observed == 0);
    advance();
    CHECK(running->GetResult().ValueOr(0) == -2 && observed == 1);
    return 0;
}

extern "C" int BML_CDECL CheckBehaviorEditCpp(const BML_BehaviorInterface *api, BML_ModContextHandle who,
                     BML_ObjectRef script, BML_BehaviorGuid probe) {
    const auto service = BML::Context(who).Behavior();
    auto before = service.Inspect(script);
    CHECK(before && before->Name() == "TestScript" && before->Nodes().empty());
    auto bad = before->Edit();
    auto alias = bad;
    bad.Add(BML::Block(probe));
    bad.Set(before->Pin("missing"), 3);
    CHECK(service.Commit(alias).Code() == BML_ERROR_NOT_FOUND);
    CHECK(service.Inspect(script)->Nodes().empty());

    static_assert(!std::is_copy_constructible_v<BML::Patch>);
    static_assert(std::is_nothrow_move_assignable_v<BML::Patch>);
    BML::Patch installed;
    BML::Node node;
    BML::Port gain;
    {
        auto edit = before->Edit();
        auto shared = edit;
        node = edit.Add(BML::Block(probe).Pin("Number", 7));
        gain = shared.AddLocal("Gain", 11, BML::Access::ReadWrite);
        auto wire = shared.Flow(before->In("In"), node.In("In"));
        edit.Flow(node.Out("Out"), before->Out("Out"));
        CHECK(wire.IsValid() && wire.To().IsValid() && node.IsValid() && gain.IsValid());
        auto patch = service.Commit({edit}, "Native consumer");
        CHECK(patch && patch->IsValid() && !service.Commit(shared));
        installed = std::move(*patch);
        CHECK(installed.IsValid() && !patch->IsValid());
    }
    CHECK(before->Nodes().empty() && before->Links().empty());
    auto current = service.Inspect(script);
    CHECK(current && current->Nodes().size() == 1 && current->Links().size() == 2);
    auto item = current->Nodes().front();
    auto name = item.Name();
    CHECK(current->FindUnique(name, probe) && current->FindFirst(name));
    CHECK(current->FindAll(name, probe).size() == 1);
    auto edge = current->NextLink(current->In(0), name);
    CHECK(edge && edge->From().IsValid() && edge->To().IsValid() && edge->Delay() == 0);
    auto same = *current;
    CHECK(same.Next(edge->From()) && current->PreviousLink(item.In("In")));
    CHECK(current->FindEndOfChain(item));
    CHECK(before->Next(edge->From()).Code() == BML_ERROR_INVALID_HANDLE);
    CHECK(current->Next(current->In("missing")).Code() == BML_ERROR_NOT_FOUND);
    auto live = installed.Resolve(node);
    auto local = installed.Resolve(gain);
    CHECK(live && live->IsValid() && live->Pin("Number").Get<int>().ValueOr(0) == 7);
    CHECK(local && local->Set(15) && local->Get<int>().ValueOr(0) == 15);
    auto ref = item.Ref();
    auto input = item.Pin("Number").Ref();
    CHECK(ref && ref->IsValid() && input && input->Get<int>().ValueOr(0) == 7);
    auto missing = ref->Pin("missing");
    CHECK(missing.Error().Code == BML_ERROR_NOT_FOUND &&
          missing.Set(1).Code() == BML_ERROR_NOT_FOUND);

    CHECK(installed.SetEnabled(false));
    CHECK(!live->IsValid() && !local->IsValid() && !installed.Resolve(node));
    CHECK(service.Inspect(script)->Nodes().empty());
    CHECK(installed.SetEnabled(true) && !live->IsValid());
    auto renewed = installed.Resolve(node);
    CHECK(renewed && renewed->IsValid());
    auto replacement = service.Inspect(script)->Edit();
    auto other = replacement.Add(BML::Block(probe).Pin("Number", 13));
    CHECK(installed.Replace({replacement}));
    CHECK(!renewed->IsValid() && !installed.Resolve(node));
    auto replaced = installed.Resolve(other);
    CHECK(replaced && replaced->Pin(0).Get<int>().ValueOr(0) == 13);
    CHECK(installed.Close() && installed.Close() && !installed.IsValid());
    CHECK(!replaced->IsValid());
    {
        auto temporary = service.Inspect(script)->Edit();
        temporary.Add(BML::Block(probe));
        auto automatic = service.Commit(temporary);
        CHECK(automatic && automatic->IsValid() && !service.Commit(temporary));
        CHECK(service.Inspect(script)->Nodes().size() == 1);
    }
    auto after = service.Inspect(script, BML::View::Physical);
    CHECK(after && after->Nodes().empty() && after->Links().empty());
    return 0;
}

extern "C" int BML_CDECL CheckBehaviorSceneCpp(const BML_BehaviorInterface *api, BML_ModContextHandle who,
                      BML_ObjectRef owner, int(BML_CDECL *fire)(void *), void *data) {
    static_assert(!std::is_copy_constructible_v<BML::HookContext>);
    static_assert(!std::is_copy_constructible_v<BML::Script>);
    static_assert(std::is_nothrow_move_constructible_v<BML::Script>);
    auto service = BML::Context(who).Behavior().WithOwner(owner);
    auto created = service.CreateScript(BML::Graph("Session"), -4);
    CHECK(created);
    BML::Script script = std::move(*created);
    CHECK(script.IsValid() && !created->IsValid());
    CHECK(script.Activate() && script.Deactivate() && script.Restart());
    auto snapshot = script.Inspect();
    CHECK(snapshot && snapshot->Name() == "Session");
    auto edit = snapshot->Edit();
    int calls = 0;
    BML::NodeRef saved;
    auto callback = [&, keep = std::make_unique<int>(1)](BML::HookContext &h) {
        calls += *keep;
        saved = h.Node();
        if (!saved.IsValid() || !h.IsInputActive(1) || h.IsSkipped() || h.Skip())
            return;
        if (calls == 1) {
            (void)h.ActivateAllOutputs();
            return;
        }
        (void)h.ActivateOutput(1);
        throw 7;
    };
    auto node = edit.CreateHook("User", 2, 3, std::move(callback));
    auto patch = service.Commit(edit);
    CHECK(patch && patch->Resolve(node));
    CHECK(fire(data) == 7 && calls == 1 && saved.IsValid());
    CHECK(fire(data) == 0 && calls == 2);
    CHECK(fire(data) == 0 && calls == 2);
    CHECK(patch->Close() && !saved.IsValid());
    CHECK(script.Inspect()->Nodes().empty());
    CHECK(script.Close() && script.Close() && !script.Activate());
    return 0;
}

extern "C" int BML_CDECL CheckSceneTextCpp(const BML_BehaviorInterface *api, BML_ModContextHandle who, BML_ObjectRef root,
                  BML_ObjectRef target, BML_ObjectRef mat) {
    auto service = BML::Context(who).Behavior();
    auto view = service.Inspect(root);
    CHECK(view);
    auto edit = view->Edit();
    BML::Text2DOptions options;
    options.Text = "Title";
    options.CaretMaterial = mat;
    options.Flags = 3;
    auto first = edit.CreateText2D(target, options);
    auto second = edit.CreateText2D(target, "Subtitle");
    options.Text.clear();
    auto edge = edit.Flow(first.Out("Out"), second.In("In"));
    auto notify = [](BML::HookContext &) {};
    edit.Hook(edge, notify);
    edit.HookAfter(first, notify);
    edit.HookBefore(second, notify);
    edit.Tap(first.Out(0), notify);
    auto patch = service.Commit(edit);
    CHECK(patch);
    auto live = patch->Resolve(first);
    CHECK(live && live->Pin(1).Get<std::string>().ValueOr("") == "Title");
    CHECK(service.Inspect(root)->Nodes().size() == 2);
    CHECK(patch->Close());
    CHECK(!live->IsValid());
    return 0;
}
