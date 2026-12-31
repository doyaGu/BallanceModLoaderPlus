[bml.mod id="bml.lifecycle.player.test"
         name="BML Lifecycle Player Test"
         version="1.0.0"
         author="BML+"
         description="Test-only HookBlock lifecycle probe"
         bml="0.3.15"]
class LifecyclePlayerTest {
    BML::HookBlockRef@ hook;
    BML::HookBlockRef@ previous;
    BML::ObjectRef createdBlock;
    BML::HookBlockEvent savedEvent;
    string faultMode = "None";
    int callbackCount = 0;
    bool complete = false;
    BML::Patch@ patch;
    BML::NodeRef marker;
    int hits = 0;

    void OnLoad(const BML::ModContext &in ctx) {
      ctx.LogInfo("ScriptHookRetirement loaded=true");
    }

    void OnBehaviorHook(const BML::ModContext &in ctx, BML::HookContext@ frame) {
      if (!frame.Node().IsValid()) throw("missing live hook");
      ++hits;
    }

    int OnHook(const BML::ModContext &in ctx,
               const BML::HookBlockEvent &in event) {
      ++callbackCount;
      if (faultMode != "None") {
        if (faultMode == "Uninstall" && !hook.Uninstall())
          throw("HookBlock fault uninstall failed");
        throw("expected HookBlock fault " + faultMode);
      }
      savedEvent = event;
      if (!savedEvent.IsValid || !savedEvent.ActivateOutput(0) || savedEvent.ActivateOutput(1))
        throw("HookBlock event frame");
      const bool uninstalled = hook !is null && hook.Uninstall();
      if (!uninstalled || !hook.Uninstall() || hook.IsValid || hook.IsInstalled ||
          hook.SetEnabled(true) || hook.SetAutoActivateOutputs(false) ||
          hook.BorrowBlock() !is null || hook.BorrowOwnerScript() !is null ||
          hook.BlockId != 0 || hook.Name != "")
        throw("retiring HookBlock reference");
      ctx.LogInfo("ScriptHookRetirement callback=1 uninstall=" +
                  (uninstalled ? "true" : "false"));

      // Try to schedule the retiring block again. Binding admission is already
      // closed, so no second script invocation may be admitted.
      CKBehavior@ block = event.BorrowBlock();
      if (block !is null)
        block.Activate(true, false);
      return CKBR_OK;
    }

    void OnProcess(const BML::ModContext &in ctx) {
      if (complete) return;
      if (hook is null) {
        CKBehavior@ owner = ctx.BorrowScriptByName("__BML_ScriptHook_Fixture");
        CKBehavior@ source = ctx.BorrowScriptByName("__BML_ScriptHook_Source");
        if (owner is null || source is null) return;
        if (patch is null) {
          VerifyFacadeBindings(ctx);
          VerifyContextCopies(ctx, owner);
          if (!VerifyBehaviorBindings(ctx)) throw("Behavior bindings");
          auto b = ctx.Behavior();
          BML::GraphSnapshot graph;
          BML::NodeView original;
          if (b.Inspect(ctx.Reference(owner), graph) != 0 ||
              graph.FindUnique("__BML_ScriptHook_Source", original) != 0)
            throw("inspect fixture");
          auto edit = graph.Edit();
          edit.HookAfter(original, BML::HookCallback(this.OnBehaviorHook));
          auto added = edit.CreateHook("__BML_Marker", 1, 1, BML::HookCallback(this.OnBehaviorHook));
          array<BML::Edit@> edits = {edit};
          int rc = faultMode == "None" ? b.Commit(edit, patch) : b.Commit(edits, patch);
          if (rc != 0 || patch.Resolve(added, marker) != 0 ||
              !marker.IsValid()) throw("install Behavior hooks");
          return;
        }
        if (hits == 0) return;
        if (previous is null) {
          @previous = ctx.CreateHookBlock(owner, BML::HookBlockCallback(this.OnHook));
          if (previous is null || !previous.IsValid || previous.IsInstalled ||
              !previous.SetEnabled(false) || previous.Enabled ||
              !previous.SetAutoActivateOutputs(false) || previous.AutoActivateOutputs ||
              !previous.Uninstall() || previous.IsValid)
            throw("standalone HookBlock lifetime");
          return;
        }
        if (patch.Close() != 0 || patch.IsValid() || marker.IsValid())
          throw("retire Behavior patch");
        ctx.LogInfo("Behavior script callbacks: status=pass hook=" + hits);
        BML::HookBlockCallback@ callback =
            BML::HookBlockCallback(this.OnHook);
        @hook = ctx.InsertHookBlockAfter(
            owner, source, callback, "__BML_ScriptHook_Inserted", 0, -1);
        if (hook !is null) {
          if (!hook.IsValid || !hook.IsInstalled || !hook.Enabled || !hook.AutoActivateOutputs ||
              previous.SetEnabled(true) || previous.BorrowBlock() !is null)
            throw("replacement HookBlock identity");
          if (faultMode == "Manual") hook.AutoActivateOutputs = false;
          createdBlock = ctx.Reference(hook.BorrowBlock());
          BML::ObjectRef copy;
          uint id = 0;
          if (!createdBlock.IsValid() || ctx.Resolve(createdBlock, id) != 0 ||
              id != uint(hook.BlockId) || ctx.Reference(id, copy) != 0 ||
              copy.get_Domain() != createdBlock.get_Domain() ||
              copy.get_Slot() != createdBlock.get_Slot() ||
              copy.get_Generation() != createdBlock.get_Generation())
            throw("Behavior reference round trip");
          ctx.LogInfo("ScriptHookRetirement installed=true");
        } else {
          BML::ModRef@ self = ctx.FindMod("bml.lifecycle.player.test");
          ctx.LogError("ScriptHookRetirement installed=false diagnostic=" +
                       (self !is null ? self.Diagnostic : "unavailable"));
          complete = true;
        }
        return;
      }
      if (!hook.IsValid && callbackCount == 1) {
        if (savedEvent.IsValid || savedEvent.BorrowBlock() !is null || savedEvent.ActivateOutput(0))
          throw("stale HookBlock event");
        if (createdBlock.IsValid()) return;
        if (previous.IsValid || previous.Uninstall() || hook.Uninstall())
          throw("expired HookBlock reference");
        uint staleId;
        if (ctx.Resolve(createdBlock, staleId) == 0)
          throw("stale Behavior object");
        ctx.LogInfo("ScriptHookRetirement retired=true callbacks=1");
        complete = true;
      }
    }

}

class OutputProbe {
    int calls = 0;
    bool valid = false;

    void Observe(const BML::Task@ task, const BML::Outputs &in data, BML::EventHandle@ sub) {
        ++calls;
        BML::Outputs pending;
        valid = !task.IsFinished() && task.GetResult(pending) == BML::ERROR_NOT_READY &&
                data.IsActive(0) && sub.IsValid() && sub.Cancel() == 0 && !sub.IsValid();
    }
}

void CheckContext(const BML::ModContext &in view, CKBehavior@ obj,
                  const BML::ObjectRef &in original, int expected) {
    float step;
    uint id;
    BML::ObjectRef byId;
    uint objectId = uint(BML::CK::GetId(obj));
    if (view.Behavior().Call(BML::BB::PerSecond(10.0f), step) != expected ||
        view.Resolve(original, id) != expected ||
        view.Reference(objectId, byId) != expected ||
        view.Reference(obj).IsValid() != (expected == 0))
        throw("Behavior context admission");
    if (expected == 0 && (id != objectId || view.Resolve(byId, id) != 0 || id != objectId))
        throw("object identity changed");
}

void VerifyContextCopies(const BML::ModContext &in ctx, CKBehavior@ obj) {
    BML::ModContext borrowed, copied, empty;
    if (!BML::BorrowCurrentContext(borrowed) || !borrowed.HasContext || borrowed.ModId != ctx.ModId)
        throw("borrow current context");
    copied = ctx;
    auto original = ctx.Reference(obj);
    CheckContext(ctx, obj, original, 0);
    CheckContext(copied, obj, original, 0);
    CheckContext(borrowed, obj, original, 0);
    CheckContext(empty, obj, original, BML::ERROR_INVALID_HANDLE);
    if (empty.ModId != "" || empty.BorrowLogger() !is null || empty.BorrowConfig() !is null)
        throw("empty context owner guard");
    copied = empty;
    CheckContext(copied, obj, original, BML::ERROR_INVALID_HANDLE);
    ctx.LogInfo("Behavior context copies: status=pass");
}

// Exercise both value lifetimes and the native/generic boundary in the game VM.
void VerifyFacadeBindings(const BML::ModContext &in ctx) {
    BML::CommandDefinition command;
    command.Name = "copied command name longer than a small string";
    command.Hidden = true;
    BML::CommandDefinition copy(command);
    BML::CommandDefinition assigned;
    assigned = copy;
    command.Name = "changed";
    copy.Hidden = false;
    if (!assigned.Hidden || assigned.Name != copy.Name || command.Name == assigned.Name)
        throw("command value lifetime");

    array<BML::CommandDefinition> many(32, assigned);
    many[1] = many[1];
    many[2].Name = "独立";
    many[3] = many[4] = many[2];
    many[2].Name = "";
    if (many[1].Name != assigned.Name || many[3].Name != "独立" || many[4].Name != "独立")
        throw("array element assignment");
    assigned.Name = "ab\x00" "cd";
    BML::CommandDefinition binary = assigned;
    if (binary.Name.length() != 5 || binary.Name != assigned.Name)
        throw("embedded zero in string property");

    BML::ObjectLoadOptions load;
    load.File = "PH/P_Box.nmo";
    load.Rename = false;
    BML::ObjectLoadOptions loadCopy = load;
    load.File = "";
    if (loadCopy.Rename || BML::Path::FileName(loadCopy.File) != "P_Box.nmo")
        throw("object load options");

    BML::Gameplay::LevelState level;
    level.ResetMatrix.m03 = 42.5f;
    BML::Gameplay::LevelState saved;
    saved = level;
    level.ResetMatrix.m03 = 0;
    if (saved.ResetMatrix.m03 != 42.5f || BML::UI::CalcPageCount(11, 5) != 3)
        throw("gameplay value or UI namespace");

    BML::InputHook@ input = ctx.BorrowInputManager();
    if (input is null || !input.IsValid)
        throw("input binding");
    CKKEYBOARD invalid = CKKEYBOARD(999);
    uint stamp = 123;
    if (input.IsKeyDown(invalid) || input.IsKeyDown(invalid, stamp) || stamp != 0)
        throw("key down overloads");
    stamp = 123;
    if (input.IsKeyToggled(invalid) || input.IsKeyToggled(invalid, stamp) || stamp != 0 ||
        input.GetKeyName(invalid) != "" || input.IsJoystickAttached(-1))
        throw("invalid input fallback");
    if (BML::CK::GetId(null) != 0 || BML::CK::GetName(null) != "")
        throw("null engine object");
    ctx.LogInfo("Facade bindings: status=pass");
}

bool VerifyBehaviorBindings(const BML::ModContext &in ctx) {
    auto service = ctx.Behavior();
    BML::Block probeBlock(BML::Guid(0x448e54ce, 0x75a655c5));
    probeBlock.Pin(0, 5.0f).Entry(0);
    BML::Outputs checked;
    float got;
    if (service.Call(probeBlock, checked) != 0 || checked.Get(0, got) != 0)
        throw("Behavior chained block");

    BML::PhysicsOptions options;
    options.CollisionGroup = "Hello";
    BML::LoadOptions load;
    load.File = "3D Entities\\PH\\P_Box.nmo";
    load.AddToScene = false;
    load.Rename = true;
    if (options.CollisionGroup != "Hello" || load.File != "3D Entities\\PH\\P_Box.nmo")
        throw("Behavior string fields");
    auto action = BML::BB::LoadObject(load);
    BML::LoadResult loaded;
    BML::LoadTask@ loadTask;
    if (service.Call(action, loaded) != 0 || !loaded.MainObject.IsValid() ||
        loaded.Objects.length() == 0 || service.Start(action, loadTask) != 0 ||
        loadTask.GetResult(loaded) != 0 || !loaded.MainObject.IsValid() ||
        loaded.Objects.length() == 0)
        throw("Behavior object load and task");

    auto scale = BML::BB::PerSecond(10.0f);
    BML::Behavior raw = scale;
    BML::BehaviorService empty;
    BML::Outputs output;
    float value = 0.0f;
    bool wrongType;
    if (empty.Validate(raw) == 0 || service.Validate(raw) != 0 ||
        service.Call(raw, output) != 0 || !output.IsActive(0) ||
        output.Get(0, value) != 0 || output.Get(0, wrongType) == 0 ||
        output.Get(1, value) == 0 || service.Call(scale, value) != 0)
        throw("Behavior Call and Outputs");

    OutputProbe probe;
    BML::FloatTask@ task;
    BML::EventHandle@ initial;
    if (service.Start(scale, task, BML::TaskSubscriptionObserver(probe.Observe), initial) != 0 ||
        !task.IsFinished() || task.State() != BML::Succeeded || task.GetResult(value) != 0 ||
        probe.calls != 1 || !probe.valid || initial.IsValid())
        throw("Behavior Start and observer");
    float again;
    if (task.Cancel() != 0 || task.GetResult(again) != 0 || again != value)
        throw("Behavior terminal result");

    BML::Instance@ live;
    if (service.Spawn(raw, live) != 0 || !live.IsValid())
        throw("Behavior Spawn");
    auto weak = live.Ref();
    auto input = weak.Pin(0);
    if (!input.IsValid() || input.Set(2.0f) != 0 ||
        input.Get(value) != 0 || value != 2.0f ||
        live.Close() != 0 || weak.IsValid() || input.IsValid())
        throw("Behavior Instance lifetime");

    BML::Graph pulse("Script graph");
    auto enter = pulse.AddInput("Start");
    auto leave = pulse.AddOutput("Done");
    auto node = pulse.Add(scale);
    pulse.Flow(enter, node.In(0));
    pulse.Flow(node.Out(0), leave);
    pulse.Push(node.Pout(0), pulse.AddPout("Scaled", BML::Type::Float));
    if (pulse.Nodes().length() != 1 || pulse.Links().length() != 2 ||
        service.Validate(pulse) != 0 || service.Call(pulse, output) != 0 ||
        !output.IsActive("Done") || output.Get("Scaled", value) != 0)
        throw("Behavior Graph");
    ctx.LogInfo("Behavior script calls: status=pass");
    return true;
}
