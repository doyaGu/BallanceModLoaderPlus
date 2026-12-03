void TraceStateHookPhase(BML::ReloadPhase expected, const string &in label) {
  BML::Context current;
  if (BML::BorrowCurrentContext(current)) {
    const bool phaseOk = current.IsReloading && current.ReloadPhase == expected;
    current.Log().Info("BML state hook phase: " + label + "=" + (phaseOk ? "valid" : "unexpected"));
  }
}

[bml.mod id="bml.state.reload.smoke" name="BML AngelScript State Reload Smoke" version="1.0.0" author="BML" bml="0.4.0" reload="auto" description="Smoke test for script hot reload state migration."]
class BMLStateReloadSmokeMod {
  int frames = 0;
  bool requestedCommand = false;
  bool requestedExit = false;
  BML::TimerHandle@ reloadTimer;
  BML::CommandHandle@ reloadCommand;
  BML::MenuPageHandle@ reloadPage;
  BML::DataShareHandle@ reloadDataShare;
  BML::DataShareHandle@ reloadWatch;
  BML::HookBlockRef@ reloadHook;

  void OnLoad(const BML::Context &in ctx) {
    if (ctx.IsValid()) {
      string phase = "unexpected";
      if (!ctx.IsReloading && ctx.ReloadPhase == BML::RELOAD_NONE) {
        phase = "initial";
      } else if (ctx.IsReloading && ctx.ReloadPhase == BML::RELOAD_ROLLBACK) {
        phase = "rollback";
      }
      ctx.Log().Info("BML state reload phase: v1 load=" + phase);
      ctx.Log().Info("BML state reload smoke v1 ready");
    }
    if (!ctx.IsReloading) {
      ctx.DataShare("BML").Remove("bml.state.reload.pending");
      ctx.DataShare("BML").Remove("bml.state.reload.watch");
    }
    InstallServices(ctx);
    InstallMenuPage(ctx);
    InstallHook(ctx);
    ctx.Events().OnUiDraw(BML::UiDrawCallback(this.OnUiDraw));
  }

  private void OnUiDraw(const BML::Context &in ctx, BML::UiFrame &inout frame) {
    DrawWindow("v1");
  }

  void OnUnload(const BML::Context &in ctx) {
    if (ctx.IsValid()) {
      string phase = "unexpected";
      if (ctx.IsReloading && ctx.ReloadPhase == BML::RELOAD_UNLOAD) {
        phase = "reload";
      } else if (!ctx.IsReloading && ctx.ReloadPhase == BML::RELOAD_NONE) {
        phase = "shutdown";
      }
      ctx.Log().Info("BML state reload phase: v1 unload=" + phase);
    }
  }

  void OnProcess(const BML::Context &in ctx) {
    if (reloadHook is null) {
      InstallHook(ctx);
    }
    ++frames;
    if (!requestedCommand) {
      requestedCommand = true;
      { int status; ctx.Commands().Execute("bml_state_reload_probe", status); }
    }
    if ((frames % 30) != 0) {
      return;
    }

    if (ctx.IsValid()) {
      ctx.Log().Info("BML state reload smoke v1 heartbeat " + frames);
    }
    if (frames >= 180 && !requestedExit) {
      requestedExit = true;
      { int status; ctx.Commands().Execute("exit", status); }
    }
  }

  void SaveState(BML::StateBag@ state) {
    TraceStateHookPhase(BML::RELOAD_SAVE_STATE, "v1 save");
    if (state is null) {
      return;
    }
    state.SetBool("saved", true);
    state.SetInt("counter", 1234);
    state.SetString("text", "from-v1");
  }

  void RestoreState(BML::StateBag@ state) {
    TraceStateHookPhase(BML::RELOAD_RESTORE_STATE, "v1 restore");
    if (state is null) {
      return;
    }
  }

  private void InstallServices(const BML::Context &in ctx) {
    BML::TimerLoopCallback@ timerCallback = BML::TimerLoopCallback(this.OnReloadTimer);
    ctx.Timers().EveryTicks(1, timerCallback, reloadTimer, "state-reload-v1");

    BML::CommandDefinition commandDefinition;
    commandDefinition.Name = "bml_state_reload_probe";
    commandDefinition.Description = "Exercise script service ownership during hot reload";
    commandDefinition.Enabled = true;
    BML::CommandHandler@ commandCallback = BML::CommandHandler(this.OnReloadCommand);
    ctx.Commands().Register(commandDefinition, commandCallback, reloadCommand);

    BML::DataShareCallback@ dataShareCallback = BML::DataShareCallback(this.OnReloadDataShare);
    ctx.DataShare("BML").RequestOnce(
        "bml.state.reload.pending", dataShareCallback, reloadDataShare);
    BML::DataShareCallback@ watchCallback = BML::DataShareCallback(this.OnReloadWatch);
    ctx.DataShare("BML").Watch(
        "bml.state.reload.watch", watchCallback, reloadWatch, false);

    const bool timerValid = reloadTimer !is null && reloadTimer.IsValid();
    const bool commandValid = reloadCommand !is null && reloadCommand.IsValid();
    const bool dataShareValid = reloadDataShare !is null && reloadDataShare.IsValid() &&
                                reloadWatch !is null && reloadWatch.IsValid();
    ctx.Log().Info("BML state reload services: v1 timer=" + (timerValid ? "valid" : "invalid") +
                " command=" + (commandValid ? "valid" : "invalid") +
                " datashare=" + (dataShareValid ? "valid" : "invalid"));
  }

  private void InstallMenuPage(const BML::Context &in ctx) {
    BML::MenuPageDefinition definition;
    definition.Id = "reload-smoke";
    definition.Label = "Reload Smoke";
    definition.ShowInDetails = false;
    BML::MenuPageDraw@ draw = BML::MenuPageDraw(this.DrawMenuPage);
    ctx.Menu().RegisterPage(definition, draw, reloadPage);
    ctx.Log().Info("BML state reload menu page: v1=" +
                (reloadPage !is null && reloadPage.IsValid() ? "valid" : "invalid"));
  }

  private void DrawMenuPage(BML::MenuPageFrame &inout frame) {
    ImGui::TextUnformatted("reload smoke v1");
  }

  private bool OnReloadTimer(const BML::Context &in ctx,
                             const BML::TimerEvent &in event) {
    ctx.Log().Info("BML state reload timer callback: v1");
    return true;
  }

  private int OnReloadCommand(const BML::CommandCall &in call) {
    BML::Context ctx;
    if (call.BorrowContext(ctx)) {
      ctx.Log().Info("BML state reload command callback: v1");
    }
    return 0;
  }

  private void OnReloadDataShare(const BML::Context &in ctx,
                                 const BML::DataShareEvent &in event) {
    ctx.Log().Info("BML state reload datashare callback: v1");
  }

  private void OnReloadWatch(const BML::Context &in ctx,
                             const BML::DataShareEvent &in event) {
    ctx.Log().Info("BML state reload datashare watch: v1");
  }

  private bool InstallHook(const BML::Context &in ctx) {
    CKBehavior@ owner = FindSmokeScript(ctx, "Menu_Init");
    if (owner is null) {
      return false;
    }
    const bool oldHookAbsent = !HasChildNamed(owner, "__BML_StateReload_Hook_v1");
    if (oldHookAbsent) {
      BML::HookBlockCallback@ callback = BML::HookBlockCallback(this.OnReloadHook);
      @reloadHook = BML::Hook::Create(
          owner, callback, "__BML_StateReload_Hook_v1", 1, 1);
    }

    const bool valid = oldHookAbsent && reloadHook !is null && reloadHook.IsValid &&
                       !reloadHook.IsInstalled;
    ctx.Log().Info("BML state reload hook: v1=" + (valid ? "valid" : "invalid"));
    return valid;
  }

  private int OnReloadHook(const BML::Context &in ctx,
                           const BML::HookBlockEvent &in event) {
    ctx.Log().Info("BML state reload hook callback: v1");
    return CKBR_OK;
  }

  private bool HasChildNamed(CKBehavior@ owner, const string &in name) {
    if (owner is null) {
      return false;
    }
    for (int index = 0; index < owner.GetSubBehaviorCount(); ++index) {
      CKBehavior@ child = owner.GetSubBehavior(index);
      if (child !is null && child.GetName() == name) {
        return true;
      }
    }
    return false;
  }

  private void DrawWindow(const string &in label) {
    ImGui::SetNextWindowPos(ImVec2(64.0f, 64.0f), ImGuiCond_Once);
    ImGui::SetNextWindowSize(ImVec2(320.0f, 0.0f), ImGuiCond_Once);
    if (ImGui::Begin("State Reload Smoke")) {
      ImGui::TextUnformatted("runtime " + label);
      ImGui::TextUnformatted("frames " + frames);
    }
    ImGui::End();
  }
}

CKBehavior@ FindSmokeScript(const BML::Context &in ctx, const string &in name) {
  BML::ObjectRef reference; CKObject@ object;
  if (ctx.Scene().FindObject(name, CKCID_BEHAVIOR, reference) != BML::ERROR_OK ||
      BML::Engine::BorrowObject(ctx, reference, CKCID_BEHAVIOR, object) != BML::ERROR_OK) return null;
  return cast<CKBehavior>(object);
}
