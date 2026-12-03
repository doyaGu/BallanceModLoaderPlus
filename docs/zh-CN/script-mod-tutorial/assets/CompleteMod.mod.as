[bml.mod id="complete.mod" name="Complete Mod" version="1.0.0" author="Tutorial" bml="0.4.0" description="A complete tutorial mod with config, command, UI, and physics"]
class CompleteMod {
    // ---- 配置 ----
    private bool showWindow = true;
    private bool autoSpawn = false;
    private BML::ConfigBool@ showWindowProp;
    private BML::ConfigBool@ autoSpawnProp;

    // ---- 命令 ----
    private BML::CommandHandle@ commandHandle;

    // ---- 物理对象 ----
    private CK3dEntity@ ball = null;
    private bool ballPhysical = false;
    private bool forceActive = false;
    private int forceFramesLeft = 0;

    // ---- 状态 ----
    private string lastAction = "loaded";

    // ==== 生命周期 ====

    void OnLoad(const BML::Context &in ctx) {
        LoadConfig(ctx);
        RegisterCommand(ctx);
        ctx.Events().OnPreExitLevel(BML::EventCallback(this.HandleLevelCleanup));
        ctx.Events().OnPreLoadLevel(BML::EventCallback(this.HandleLevelCleanup));
        ctx.Events().OnExitGame(BML::EventCallback(this.HandleLevelCleanup));
        ctx.Events().OnStartLevel(BML::EventCallback(this.HandleStartLevel));
        ctx.Events().OnUiDraw(BML::UiDrawCallback(this.HandleUiDraw));
        ctx.Log().Info("CompleteMod loaded");
    }

    void OnUnload(const BML::Context &in ctx) {
        CleanupBall(ctx, "unload");
        if (commandHandle !is null && commandHandle.IsValid()) {
            commandHandle.Cancel();
        }
        ctx.Log().Info("CompleteMod unloaded");
    }

    private void HandleLevelCleanup(const BML::Context &in ctx) {
        CleanupBall(ctx, "game-event");
    }

    private void HandleStartLevel(const BML::Context &in ctx) {
        if (autoSpawn && ball is null) {
            SpawnBall(ctx, "auto");
        }
    }

    private void HandleUiDraw(const BML::Context &in ctx, BML::UiFrame &inout frame) {
        if (showWindow) {
            DrawWindow(ctx);
        }
    }

    void OnProcess(const BML::Context &in ctx) {
        HandleInput(ctx);
        TickForce(ctx);
    }

    // ==== 配置 ====

    private void LoadConfig(const BML::Context &in ctx) {
        auto config = ctx.Config();
        if (config is null) return;

        config.SetCategoryComment("CompleteMod", "Complete Mod settings");

        @showWindowProp = config.Bool("CompleteMod", "ShowWindow", true, "Show the status window.");
        if (showWindowProp !is null && showWindowProp.IsValid())
            showWindow = showWindowProp.Get();

        @autoSpawnProp = config.Bool("CompleteMod", "AutoSpawn", false, "Spawn ball automatically on level start.");
        if (autoSpawnProp !is null && autoSpawnProp.IsValid())
            autoSpawn = autoSpawnProp.Get();
    }

    // ==== 命令 ====

    private void RegisterCommand(const BML::Context &in ctx) {
        BML::CommandDefinition def;
        def.Name = "cmod";
        def.Alias = "cm";
        def.Description = "Complete Mod control";
        def.Usage = "cmod [spawn|despawn|push|status|window]";
        def.Category = "Tutorial";
        def.Enabled = true;

        ctx.Commands().Register(
            def,
            BML::CommandHandler(this.OnCommand),
            commandHandle,
            BML::CommandComplete(this.CompleteCommand));
    }

    private int OnCommand(const BML::CommandCall &in call) {
        BML::Context ctx;
        if (!call.BorrowContext(ctx)) return 1;

        string action = "status";
        if (call.ArgumentCount > 0) {
            call.ReadArgument(0, action);
        }

        if (action == "spawn") {
            SpawnBall(ctx, "command");
        } else if (action == "despawn") {
            CleanupBall(ctx, "command");
        } else if (action == "push") {
            PushBall(ctx);
        } else if (action == "window") {
            showWindow = !showWindow;
            if (showWindowProp !is null && showWindowProp.IsValid()) {
                showWindowProp.Set(showWindow);
            }
            SetLast(ctx, "window=" + BoolText(showWindow));
        } else {
            SetLast(ctx, "status ball=" + BoolText(ball !is null) +
                         " physical=" + BoolText(ballPhysical) +
                         " force=" + BoolText(forceActive));
        }
        return 0;
    }

    private int CompleteCommand(const BML::Context &in ctx,
                                const BML::CommandCompletionRequest &in event,
                                const BML::CommandCompletion &in completions) {
        completions.Add("spawn");
        completions.Add("despawn");
        completions.Add("push");
        completions.Add("status");
        return completions.Add("window");
    }

    // ==== ImGui 窗口 ====

    private void DrawWindow(const BML::Context &in ctx) {
        ImGui::SetNextWindowSize(ImVec2(350.0f, 180.0f), ImGuiCond_Once);

        if (ImGui::Begin("Complete Mod", showWindow)) {
            BML::Gameplay::State state;
            if (ctx.Gameplay().ReadState(state) == BML::ERROR_OK)
                ImGui::TextUnformatted("Game: inLevel=" + BoolText(state.Playing || state.Paused) +
                                       " playing=" + BoolText(state.Playing));
            ImGui::TextUnformatted("Ball: exists=" + BoolText(ball !is null) +
                                   " physical=" + BoolText(ballPhysical));
            ImGui::TextUnformatted("Force: active=" + BoolText(forceActive) +
                                   " frames=" + forceFramesLeft);
            ImGui::TextUnformatted("Last: " + lastAction);

            if (ImGui::Button("Spawn", ImVec2(80.0f, 0.0f))) {
                SpawnBall(ctx, "ui");
            }
            ImGui::SameLine();
            if (ImGui::Button("Push", ImVec2(80.0f, 0.0f))) {
                PushBall(ctx);
            }
            ImGui::SameLine();
            if (ImGui::Button("Despawn", ImVec2(80.0f, 0.0f))) {
                CleanupBall(ctx, "ui");
            }
        }
        ImGui::End();
    }

    // ==== 输入 ====

    private void HandleInput(const BML::Context &in ctx) {
        if (ctx.Input().IsKeyPressed(BML::Key::J)) {
            SpawnBall(ctx, "key");
        }
        if (ctx.Input().IsKeyPressed(BML::Key::K)) {
            CleanupBall(ctx, "key");
        }
        if (ctx.Input().IsKeyPressed(BML::Key::I)) {
            PushBall(ctx);
        }
    }

    // ==== 物理对象管理 ====

    private void SpawnBall(const BML::Context &in ctx, const string &in reason) {
        if (ball !is null) {
            CleanupBall(ctx, "respawn");
        }

        string relativePath = "3D Entities/PH/P_Ball_Wood.nmo";
        string gameDirectory;
        if (ctx.Resources().GetDirectory(BML::DIR_GAME, gameDirectory) != BML::ERROR_OK) return;
        string resourcePath = BML::Path::Combine(gameDirectory, relativePath);
        if (!BML::Path::IsFile(resourcePath)) {
            SetLast(ctx, "resource missing");
            return;
        }

        BML::ObjectLoadOptions options;
        options.File = resourcePath;
        options.Rename = true;
        options.MasterName = "CompleteMod_Ball";
        options.AddToScene = true;
        options.ReuseMeshes = true;
        options.ReuseMaterials = true;
        options.Dynamic = true;

        BML::ObjectLoadResult@ result = BML::CK::LoadObject(options);
        if (result is null || !result.Success || result.Count <= 0) {
            SetLast(ctx, "load failed");
            return;
        }

        @ball = FindFirstEntity(result);
        if (ball is null) {
            SetLast(ctx, "no entity found");
            return;
        }

        CK3dEntity@ playerBall = BorrowActiveBall(ctx);
        if (playerBall !is null && BML::CK::IsValid(playerBall)) {
            VxVector pos = BML::CK::GetPosition(playerBall);
            pos.y += 5.0f;
            BML::CK::SetPosition(ball, pos);
        } else {
            BML::CK::SetPosition(ball, VxVector(0.0f, 10.0f, 0.0f));
        }

        BML::PhysicalizeDefinition physics;
        physics.Fixed = false;
        physics.Friction = 0.6f;
        physics.Elasticity = 0.2f;
        physics.Mass = 2.0f;
        physics.EnableCollision = true;
        physics.LinearDamp = 0.6f;
        physics.RotDamp = 0.1f;
        physics.CollisionSurface = "P_Ball_Wood_Mesh";

        ballPhysical = BML::Physics::PhysicalizeBall(ball, physics,
                                                      VxVector(0.0f, 0.0f, 0.0f), 2.0f);
        BML::CK::Show(ball, CKSHOW, true);
        SetLast(ctx, "spawned by " + reason + " physical=" + BoolText(ballPhysical));
    }

    private void PushBall(const BML::Context &in ctx) {
        if (ball is null || !BML::CK::IsValid(ball)) {
            SetLast(ctx, "no ball to push");
            return;
        }

        BML::Physics::WakeUp(ball);
        bool ok = BML::Physics::Impulse(
            ball,
            VxVector(0.0f, 0.0f, 0.0f), null,
            VxVector(1.0f, 0.0f, 0.0f), null,
            1.5f);

        SetLast(ctx, "push ok=" + BoolText(ok));
    }

    private void CleanupBall(const BML::Context &in ctx, const string &in reason) {
        ClearBallForce(ctx);

        if (ball is null) return;

        if (BML::CK::IsValid(ball)) {
            if (ballPhysical) {
                BML::Physics::Unphysicalize(ball);
            }
            BML::CK::Show(ball, CKHIDE, true);
        }

        @ball = null;
        ballPhysical = false;
        SetLast(ctx, "cleaned by " + reason);
    }

    // ==== 持续力 ====

    private void TickForce(const BML::Context &in ctx) {
        if (!forceActive) return;
        forceFramesLeft--;
        if (forceFramesLeft <= 0) {
            ClearBallForce(ctx);
        }
    }

    private void ClearBallForce(const BML::Context &in ctx) {
        if (!forceActive) return;
        if (ball !is null && BML::CK::IsValid(ball)) {
            BML::Physics::ClearForce(ball);
        }
        forceActive = false;
        forceFramesLeft = 0;
    }

    // ==== 工具函数 ====

    private CK3dEntity@ BorrowActiveBall(const BML::Context &in ctx) {
        BML::Gameplay::LevelState level;
        if (ctx.Gameplay().ReadLevel(level) != BML::ERROR_OK) return null;
        return cast<CK3dEntity>(level.BorrowActiveBall());
    }

    private CK3dEntity@ FindFirstEntity(BML::ObjectLoadResult@ result) {
        for (int i = 0; i < result.Count; i++) {
            CKObject@ object = result.BorrowObject(i);
            CK3dEntity@ entity = cast<CK3dEntity>(object);
            if (entity !is null) return entity;
        }
        return null;
    }

    private void SaveBoolean(BML::ConfigProperty@ property, bool value) {
        if (property !is null && property.IsValid()) {
            property.Set(BML::ConfigValue(value));
        }
    }

    private void SetLast(const BML::Context &in ctx, const string &in text) {
        lastAction = text;
        ctx.Log().Info(text);
        ctx.HUD().ShowMessage("CompleteMod: " + text);
    }

    private string BoolText(bool value) {
        return value ? "true" : "false";
    }

}
