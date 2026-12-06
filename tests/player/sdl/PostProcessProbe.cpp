#include <BML/BMLAll.h>
#include <BML/Behavior.hpp>
#include <BML/Bui/ImGui.hpp>
#include <BML/Engine.hpp>
#include <BML/Guids/TT_Toolbox_RT.h>
#include <BML/ImGui.hpp>
#include <BML/Time.hpp>
#include "../GameplayTimerCheck.hpp"
#include <SDL3/SDL.h>
#include <imgui_internal.h>

#include <algorithm>
#include <array>
#include <bit>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <optional>
#include <sstream>
#include <string>
#include <vector>
#ifdef BML_TEST_SCRIPT_REFLECTION
#include "ScriptApiDump.h"
#endif

namespace {
class PostProcessProbe final : public BML::Mod::Instance {
public:
    static BML::Mod::Definition Define(){return {"SdlPostProcessProbe","SDL PostProcess regression","1.0.0","BML tests","Checks the shipped loader frame ordering and input edges",BML_VERSION,{}};}
    void OnLoad(const BML::Context &context) override {
        m_Context=context;
        Require(context.Mods().Find("BML").Code() == BML_ERROR_NOT_FOUND &&
                context.Mods().Find("NewBallType").Code() == BML_ERROR_NOT_FOUND &&
                context.Mods().Self().Value().Definition.Id == "SdlPostProcessProbe",
                "Legacy built-in pseudo-mods must not be registered");
#ifdef BML_TEST_SCRIPT_REFLECTION
        if (const char *dump = std::getenv("BML_SCRIPT_API_DUMP"))
            Write(dump, DumpBmlScriptApi(context));
#endif

        if (const char *path = std::getenv("BML_POSTPROCESS_RESULT"))
            m_ResultPath = path;

        (void)context.Events().OnPostStartMenu([this] { m_MenuReady = true; });
        m_TestMapFallback = std::getenv("BML_TEST_MAP_FALLBACK") != nullptr;
        if (m_TestMapFallback) {
            (void)context.Events().OnLoadObject([this](const BML::Mod::LoadObjectEvent &event) {
                if (event.IsMap && event.Filename.ends_with("中文地图.nmo"))
                    m_MapLoaded = !event.Objects.empty();
            });
            (void)context.Events().OnStartLevel([this] { m_MapLevelStarted = true; });
            return;
        }
        (void)context.Events().OnPreCommand([this](const BML::Mod::CommandEvent &event) {
            if (event.Name != "bml_probe_command")
                return;
            CheckCommandEvent(event, BML::CommandEventPhase::Pre);
            m_CommandEvents.push_back(1);
            if (m_RemoveBeforeExecute)
                m_ProbeCommand.Unregister().Value();
            Require(!m_CommandLease.expired(), "command state retained through pre callback");
        });
        (void)context.Events().OnPostCommand([this](const BML::Mod::CommandEvent &event) {
            if (event.Name != "bml_probe_command")
                return;
            CheckCommandEvent(event, BML::CommandEventPhase::Post);
            Require(!m_CommandLease.expired(), "command state retained through post callback");
            m_CommandEvents.push_back(3);
        });
        (void)context.Events().OnConfigChanged([this](const BML::Mod::ConfigEvent &event) {
            if (event.Category != "Contract")
                return;
            Require(event.ModId == "SdlPostProcessProbe" && event.Property != 0,
                    "configuration notification owner and property");
            if (event.Key == "Count") {
                Require(event.Type == BML_CONFIG_TYPE_INTEGER, "configuration notification type");
                ++m_CountNotifications;
            } else if (event.Key == "Text") {
                Require(event.Type == BML_CONFIG_TYPE_STRING, "text notification type");
                ++m_TextNotifications;
            }
        });
        (void)context.Events().OnGUI([this](const BML::Context &, BML::Bui::Frame &frame) {
            if (m_Finished)
                return;
            try {
                Require(frame.IsValid() && frame.FrameSequence() > 0, "invalid UI draw frame");
                BML::ImGui::ContextScope scope(frame);
                Require(scope.IsActive(), "cannot borrow ImGui context in OnGUI");
                if (!m_CheckedUiContract) {
                    struct Window : BML::Bui::Window {
                        using BML::Bui::Window::Window;
                        void OnDraw() override {}
                    };
                    Window window(m_Context, "Native API contract");
                    window.Show();
                    if (window.Begin()) {
                        Require(BML::Bui::At(m_Context, {.1f, .1f}, [] { return 73; }) == 73,
                                "Bui value callback");
                        bool recovered = false;
                        try {
                            BML::Bui::At(m_Context, {.1f, .1f},
                                         [] { throw std::runtime_error("local"); });
                        } catch (const std::runtime_error &) {
                            recovered = true;
                        }
                        Require(recovered, "Bui local exception propagation");
                    }
                    window.End();
                    m_CheckedUiContract = true;
                }
                if (m_PendingHudCheck) {
                    const PendingHudCheck check = *m_PendingHudCheck;
                    m_PendingHudCheck.reset();
                    Require(HudShowsTime(check.ExpectedElapsed), check.FailureMessage);
                    if (check.HideAfter) {
                        Require(m_Context.Speedrun().SetVisible(false).Code() == BML_OK,
                                "cannot hide speedrun timer");
                    }
                    if (check.RestoreAfter) {
                        Require(m_Context.Speedrun().Reset().Code() == BML_OK &&
                                    m_Context.Speedrun().ClearVisibleOverride().Code() == BML_OK,
                                "cannot restore speedrun timer");
                        m_Context.Log().Info(
                            "SRTimer PASS Play tick, API/HUD agreement, and hidden HUD refresh");
                        m_SpeedrunHudVerified = true;
                    }
                }
            } catch (const std::exception &error) {
                Finish(false, std::string("ui-draw: ") + error.what());
            }
        });
    }
    void OnRender(const BML::Context &,const BML::Mod::RenderEvent &) override { ++m_Renders; }
    void OnUnload(const BML::Context &) override {
        (void)m_Block.Release().Code();
        Write(m_ResultPath + ".unloaded", "unloaded\n");
    }

    void OnProcess(const BML::Context &) override {
        if (m_Finished)
            return;
        ++m_Frames;
        if (m_TestMapFallback) {
            CheckMapFallback();
            return;
        }
        CKContext *context = BML::Engine::BorrowContext(m_Context).Value();
        auto *window = static_cast<SDL_Window *>(context->GetMainWindow());
        const SDL_WindowID windowId = SDL_GetWindowID(window);
        if (!windowId || SDL_GetWindowFromID(windowId) != window) {
            Finish(false, "sdl-window-not-owned-by-module-runtime");
            return;
        }
        auto *physics = context->GetManagerByGuid(CKGUID(0x6bed328b, 0x141f5148));
        auto *loader = context->GetManagerByGuid(CKGUID(0x32a40332, 0x3bf12a51));
        auto *native = static_cast<CKInputManager *>(context->GetManagerByGuid(INPUT_MANAGER_GUID));
        const auto *inputApi = []() -> const BML_InputInterface * {
            const void *rawPtr = nullptr;
            return BML_GetInterface(BML_INPUT_INTERFACE_ID, 1, &rawPtr) == BML_OK
                       ? static_cast<const BML_InputInterface *>(rawPtr)
                       : nullptr;
        }();
        BML_InputKeyboardState firstFilteredRaw{}, rawC{}, filteredC{}, repeatedC{};
        firstFilteredRaw.StructSize = sizeof(firstFilteredRaw);
        rawC.StructSize = sizeof(rawC);
        filteredC.StructSize = sizeof(filteredC);
        repeatedC.StructSize = sizeof(repeatedC);
        if (!inputApi ||
            inputApi->ReadKeyboard(m_Context.Handle(), 0, &firstFilteredRaw) != BML_OK ||
            inputApi->ReadKeyboard(m_Context.Handle(), BML_INPUT_RAW, &rawC) != BML_OK ||
            inputApi->ReadKeyboard(m_Context.Handle(), 0, &filteredC) != BML_OK ||
            firstFilteredRaw.Keys != filteredC.Keys ||
            firstFilteredRaw.Events != filteredC.Events) {
            Finish(false, "filtered-snapshot-invalidated-by-raw-read");
            return;
        }
        auto input = m_Context.Input();
        const auto raw = input.Keyboard(BML::Input::ReadFlags::Raw).Value();
        const auto filtered = input.Keyboard().Value();
        const auto mouse = input.Mouse(BML::Input::ReadFlags::Raw).Value();
        if (!physics || !loader || !native) {
            Finish(false, "missing-manager");
            return;
        }
        m_Priority = loader->GetFunctionPriority(CKMANAGER_FUNC_PostProcess);
        for (int i = 0; i < context->GetManagerCount(); ++i) {
            auto *manager = context->GetManager(i);
            if (manager != loader && (manager->GetValidFunctionsMask() & CKMANAGER_FUNC_PostProcess) &&
                manager->GetFunctionPriority(CKMANAGER_FUNC_PostProcess) <= m_Priority) {
                Finish(false, "loader-precedes-engine-manager");
                return;
            }
        }
        // CK2 resets this public profiling field before every Process. Physics
        // has no PreProcess, so a positive value proves this tick's PostProcess
        // has returned before the real BML OnProcess dispatch reaches us.
        if (physics->m_ProcessingTime > 0)
            ++m_PhysicsFrames;
        const CKDWORD tick = context->GetTimeManager()->GetMainTickCount();
        if (m_Frames > 1 && tick == m_LastTick) {
            Finish(false, "duplicate-mod-callback-in-tick");
            return;
        }
        m_LastTick = tick;
        if (!m_MenuReady) {
            if (m_Frames > 600)
                Finish(false, "menu-timeout");
            return;
        }

        try { CheckSpeedrunTimer(*context); }
        catch (const std::exception &error) {
            Finish(false, std::string("speedrun: ") + error.what());
            return;
        }

        if (inputApi->ReadKeyboard(m_Context.Handle(), BML_INPUT_RAW, &repeatedC) != BML_OK ||
            rawC.Keys != repeatedC.Keys || rawC.Events != repeatedC.Events) {
            Finish(false, "unstable-input-snapshot");
            return;
        }
        bool passed = true;
        switch (m_Phase) {
        case 0:
            try { CheckNativeServices(context); }
            catch (const std::exception &error) { Finish(false, std::string("native-services: ") + error.what()); return; }
            passed = Inject(context, true);
            break;
        case 1:
            passed = raw.IsKeyPressed(BML::Key::A) && native->IsKeyDown(CKKEY_A) &&
                     (mouse.ClickedMask & 1u) && Inject(context, false);
            break;
        case 2:
            passed = raw.IsKeyReleased(BML::Key::A) && filtered.IsKeyReleased(BML::Key::A) &&
                     native->IsKeyToggled(CKKEY_A) && native->IsMouseToggled(CK_MOUSEBUTTON_LEFT);
            break;
        case 3:
            passed = !raw.IsKeyReleased(BML::Key::A) && !native->IsKeyDown(CKKEY_A) &&
                     !native->IsMouseToggled(CK_MOUSEBUTTON_LEFT);
            m_Block = input.AcquireBlock(BML::InputMask::Keyboard | BML::InputMask::Mouse).Value();
            passed = passed && m_Block.IsValid() && Inject(context, true);
            break;
        case 4:
            passed = raw.IsKeyPressed(BML::Key::A) && !native->IsKeyDown(CKKEY_A) &&
                     (mouse.ClickedMask & 1u) &&
                     !native->IsMouseButtonDown(CK_MOUSEBUTTON_LEFT) && Inject(context, false);
            break;
        case 5:
            passed = raw.IsKeyReleased(BML::Key::A) && !filtered.IsKeyReleased(BML::Key::A) &&
                     !native->IsKeyToggled(CKKEY_A) && (mouse.ToggledMask & 1u) &&
                     !native->IsMouseToggled(CK_MOUSEBUTTON_LEFT);
            passed = passed && m_Block.Release().Code()==BML_OK;
            break;
        case 6:
            passed = !raw.IsKeyReleased(BML::Key::A) && !native->IsKeyDown(CKKEY_A) &&
                     !native->IsMouseToggled(CK_MOUSEBUTTON_LEFT);
            break;
        default:
            if (std::getenv("BML_EXPECT_SCRIPTS") && std::string_view(std::getenv("BML_EXPECT_SCRIPTS")) == "1") {
                try { if (!CheckScriptRuntime()) return; }
                catch (const std::exception &error) { Finish(false, std::string("script-runtime: ") + error.what()); return; }
            }
            if (m_Frames >= 120) {
                const bool timers = m_NoArgCalls == 1 && m_VoidCalls == 2 && !m_NoArgs.IsValid() &&
                                    !m_VoidLoop.IsValid() && m_SelfCalls == 1 &&
                                    m_RepeatCalls == 3 && !m_Self.IsValid() &&
                                    !m_Repeat.IsValid() && m_SelfLease.expired() &&
                                    m_CountNotifications == 1 && m_TextNotifications == 1;
                const bool speedrun = m_SpeedrunPhase == 7 && m_CheckedUiContract;
                Finish(m_PhysicsFrames > 0 && timers && speedrun,
                       !timers ? "timer-lifecycle" : !speedrun ? "speedrun-incomplete" :
                       m_PhysicsFrames ? "passed" : "physics-not-observed-before-mod");
            }
            return;
        }
        if (!passed) {
            Finish(false, "input-phase-" + std::to_string(m_Phase));
            return;
        }
        ++m_Phase;
    }

private:
    static void Require(bool value, const char *message) {
        if (!value)
            throw std::runtime_error(message);
    }

    static bool HudShowsTime(float elapsed) {
        const auto *window = ImGui::FindWindowByName("HUD");
        Require(window != nullptr, "HUD window missing");
        const auto ms = static_cast<int64_t>(elapsed);
        char text[32];
        std::snprintf(text, sizeof(text), "%02d:%02d:%02d.%03d",
                      static_cast<int>(ms / 3600000), static_cast<int>(ms / 60000 % 60),
                      static_cast<int>(ms / 1000 % 60), static_cast<int>(ms % 1000));
        // HUD text goes directly into its draw list. Compare the real glyph
        // sequence with the text formatted from the public timer reading.
        auto *font = ImGui::GetFontBaked();
        std::vector<ImVec4> glyphs;
        for (char ch : std::string_view(text)) {
            const auto &glyph = *font->FindGlyph(static_cast<ImWchar>(ch));
            glyphs.emplace_back(glyph.U0, glyph.V0, glyph.U1, glyph.V1);
        }
        const auto &vertices = window->DrawList->VtxBuffer;
        const int span = static_cast<int>(glyphs.size()) * 4;
        for (int start = 0; start + span <= vertices.Size; ++start) {
            bool matches = true;
            for (int i = 0; i < span; i += 4) {
                const auto &glyph = glyphs[i / 4];
                const auto &first = vertices[start + i].uv;
                const auto &opposite = vertices[start + i + 2].uv;
                if (first.x != glyph.x || first.y != glyph.y ||
                    opposite.x != glyph.z || opposite.y != glyph.w) {
                    matches = false;
                    break;
                }
            }
            if (matches)
                return true;
        }
        return false;
    }


    void CheckSpeedrunTimer(CKContext &engine) {
        auto speedrun = m_Context.Speedrun();
        auto time = m_Context.Time();
        if (m_SpeedrunPhase == 7)
            return;
        auto clock = time.Clock();
        auto timer = speedrun.Elapsed();
        Require(clock && timer, "cannot read game clock or speedrun timer");
        switch (m_SpeedrunPhase) {
        case 0:
            Require(speedrun.Reset().Code() == BML_OK && speedrun.SetVisible(true).Code() == BML_OK,
                    "cannot reset and show speedrun timer");
            // CK tick timers run before the built-in HUD processes the tick.
            m_SpeedrunStart = m_Context.Timers().AfterTicks(1, [this] {
                auto start = m_Context.Time().Clock();
                Require(start && m_Context.Speedrun().Start().Code() == BML_OK,
                        "cannot start speedrun timer before HUD update");
                m_SpeedrunPlayTick = start.Value().MainTickCount;
            }).Value();
            break;
        case 1:
            if (!m_SpeedrunPlayTick)
                return;
            Require(clock.Value().MainTickCount == *m_SpeedrunPlayTick && timer.Value() == 0.0f,
                    "Play tick was counted");
            m_PendingHudCheck =
                PendingHudCheck{timer.Value(), "HUD did not draw zero on the Play tick", false,
                                false};
            break;
        case 2:
            m_SpeedrunExpected = clock.Value().DeltaMs;
            Require(timer.Value() == m_SpeedrunExpected,
                    "first counted tick differs from the clock");
            m_PendingHudCheck =
                PendingHudCheck{timer.Value(), "first counted tick differs from the clock or HUD",
                                true, false};
            break;
        case 3:
            m_SpeedrunExpected += clock.Value().DeltaMs;
            Require(timer.Value() == m_SpeedrunExpected, "hidden timer did not count the tick");
            Require(speedrun.Pause().Code() == BML_OK && speedrun.SetVisible(true).Code() == BML_OK,
                    "cannot pause and show speedrun timer");
            break;
        case 4:
            Require(timer.Value() == m_SpeedrunExpected,
                    "paused speedrun timer changed while hidden");
            m_PendingHudCheck = PendingHudCheck{
                timer.Value(), "shown HUD kept stale time after being paused while hidden", false,
                false};
            Require(speedrun.Start().Code() == BML_OK, "cannot resume speedrun timer after HUD update");
            break;
        case 5:
            m_SpeedrunExpected += clock.Value().DeltaMs;
            Require(timer.Value() == m_SpeedrunExpected,
                    "resume after HUD update skipped the next tick");
            m_PendingHudCheck = PendingHudCheck{
                timer.Value(),
                "resume after HUD update skipped the next tick or drew the wrong time", false,
                true};
            break;
        case 6:
            if (!m_SpeedrunHudVerified)
                return;
            CheckNativeGameplayTimer(m_Context, engine);
            break;
        }
        ++m_SpeedrunPhase;
    }

    void CheckCommandEvent(const BML::Mod::CommandEvent &event, BML::CommandEventPhase phase) {
        Require(event.Phase == phase && event.InvokedAs == "bpcheck" && !event.Cheat,
                "command event identity");
        Require(event.Arguments.size() == 2 && std::string_view(event.Arguments[0]) == "one" &&
                    std::string_view(event.Arguments[1]) == "two words",
                "command event arguments after shell expansion");
    }

    int ExecuteCommand(std::string_view line, int &out) {
        auto result = m_Context.Commands().Execute(line);
        if (result) out = result.Value();
        return result.Code();
    }

    bool CheckPlanSymbolBinding() {
        using namespace BML::Behavior;
        if (m_CheckedPlanSymbols && !m_SurvivingGraph.Domain)
            return true;
        if (m_CheckedPlanSymbols) {
            auto session = Session::Open(m_Context).Value();
            Require(session.Inspect(m_SurvivingGraph, View::Live).Value()
                        .FindAll("__BML_Batch_Child").size() == 1,
                    "deleting a graph retired its graph-owned sibling edit");
            m_Context.Log().Info("Behavior installations PASS graph-owned target lifetime");
            m_SurvivingGraph = {};
            return true;
        }
        if (!m_SymbolPlan) {
            auto session = Session::Open(m_Context).Value();
            auto graph = m_SymbolEdit.Root();
            m_SymbolNode = graph.AddGraph("__BML_Installations_Native");
            m_SymbolPort = graph.AppendLocal("__BML_Installations_Value", CKPGUID_INT);
            graph.Bind(m_SymbolPort, 41);
            m_SymbolPlan = session.Plan(
                "native symbol binding", Scripts::One("Event_handler"), m_SymbolEdit).Value();
            return false;
        }

        const auto info = m_SymbolPlan.Info().Value();
        if (info.State != PlanState::Active) {
            Require(info.LastStatus.Error == Error::None, "native Behavior Plan installation");
            return false;
        }
        auto instances = m_SymbolPlan.Instances().Value();
        Require(instances.size() == 1, "native Behavior Plan instance");
        const auto &instance = instances.front();
        const auto node = instance.Resolve(m_SymbolNode).Value();
        auto value = instance.Read(m_SymbolPort).Value();
        Require(std::get<int32_t>(value.Data) == 41, "native Behavior Plan value");
        if (!m_PreviousSymbolInstance) {
            m_PreviousSymbolInstance = instance;
            m_PreviousSymbolNode = node;
            (void)m_SymbolPlan.Replace(On(Scripts::One("Event_handler"), m_SymbolEdit)).Value();
            return false;
        }

        Require(node.Slot == m_PreviousSymbolNode.Slot &&
                    node.Generation == m_PreviousSymbolNode.Generation,
                "unchanged Plan reused its native symbol");
        Require(!m_PreviousSymbolInstance.Resolve(m_SymbolNode),
                "previous Plan instance is stale after rebinding");
        instance.Set(m_SymbolPort, Value(42)).Value();
        value = instance.Read(m_SymbolPort).Value();
        Require(std::get<int32_t>(value.Data) == 42, "rebound Plan symbol can be written");
        instance.Set(m_SymbolPort, Value(41)).Value();
        CheckUnifiedGraphEdit(instance.Script());
        m_CheckedPlanSymbols = true;
        return false;
    }

    void CheckUnifiedGraphEdit(BML_ObjectRef graphRef) {
        using namespace BML::Behavior;
        auto session = Session::Open(m_Context).Value();

        Edit invalid;
        auto nested = invalid.Root().AddGraph("__BML_Apply_Rollback").Graph();
        nested.Require("__BML_Apply_Missing");
        auto graph = session.Inspect(graphRef).Value();
        auto failed = session.Apply("failed exact edit", EditOwnership::Submission,
                                    On(graph, invalid));
        Require(!failed && failed.GetStatus().Error == Error::QueryNotFound,
                "exact Apply reported its primary failure");
        auto live = session.Inspect(graphRef, View::Live).Value();
        Require(live.FindAll("__BML_Apply_Rollback").empty(),
                "failed exact Apply restored the graph");

        Edit edit;
        auto body = edit.Root();
        body.AddGraph("__BML_Apply_GraphOwned");
        auto input = body.AppendLocal("__BML_Apply_Native_Input", CKPGUID_INT);
        body.Bind(input, 12);
        graph = session.Inspect(graphRef).Value();
        auto applied = session.Apply("durable exact edit", EditOwnership::Graph,
                                     On(graph, edit)).Value();
        Require(applied.Info().Value().State == SubmissionState::Applied,
                "exact Apply published its edit");
        auto installed = applied.Find(graphRef).Value();
        Require(installed.Graph().Generation == graphRef.Generation &&
                    std::get<int32_t>(installed.Read(input).Value().Data) == 12,
                "exact Apply returned a typed installation receipt");
        Require(applied.Close().Value() == CloseState::Closed && !installed.Read(input),
                "closing invalidates native receipts");
        live = session.Inspect(graphRef, View::Live).Value();
        Require(live.FindAll("__BML_Apply_GraphOwned").size() == 1,
                "graph-owned edits survive closing their submission");

        const auto makeGraph = [&](const char *name) {
            Edit root;
            root.Root().AddGraph(name);
            auto created = session.Apply(name, EditOwnership::Graph,
                On(session.Inspect(graphRef).Value(), root)).Value();
            Require(created.Close().Value() == CloseState::Closed, "graph ownership transfer");
            return session.Inspect(graphRef).Value().FindAll(name).at(0).Object();
        };
        const auto first = makeGraph("__BML_Batch_First");
        m_SurvivingGraph = makeGraph("__BML_Batch_Second");
        Edit shared;
        shared.Root().AddGraph("__BML_Batch_Child");
        auto local = shared.Root().AppendLocal("shared", CKPGUID_INT);
        auto batch = session.Apply("graph batch", EditOwnership::Graph,
            On(session.Inspect(first).Value(), shared),
            On(session.Inspect(m_SurvivingGraph).Value(), shared)).Value();
        batch.SetInput(local, 31).Value();
        for (const auto target : {first, m_SurvivingGraph}) {
            auto receipt = batch.Find(target, local).Value();
            Require(std::get<int32_t>(receipt.Read(local).Value().Data) == 31,
                    "SetInput missed an installation of the same Edit");
        }
        m_Context.Log().Info("Behavior installations PASS repeated Edit SetInput");
        Require(batch.Close().Value() == CloseState::Closed, "batch ownership transfer");
        auto target = BML::Engine::BorrowObject<CKBehavior>(m_Context, first).Value();
        Require(target->GetCKContext()->DestroyObject(target) == CK_OK, "delete first target");

        Edit parent;
        parent.Root().AddGraph("__BML_Dependency");
        auto owner = session.Apply("dependency owner", EditOwnership::Submission,
            On(session.Inspect(m_SurvivingGraph).Value(), parent)).Value();
        Edit child;
        child.Root().Require("__BML_Dependency").Graph().AddGraph("__BML_Dependent");
        auto dependent = session.Apply("dependent", EditOwnership::Submission,
            On(session.Inspect(m_SurvivingGraph).Value(), child)).Value();
        Require(!owner.Close(), "dependent edit did not block close");
        const auto conflict = owner.Info().Value();
        Require(conflict.RestoreFailure.Error == Error::RevertConflict &&
                conflict.ApplyFailure.Error == Error::None, "close conflict diagnostic lost");
        Require(dependent.Close().Value() == CloseState::Closed, "release dependent edit");
        Require(owner.Close().Value() == CloseState::Closed, "retry close after releasing dependency");
        m_Context.Log().Info("Behavior installations PASS close conflict query and retry");
    }

    bool CheckScriptRuntime() {
        if (m_Frames < 90) return false;
        const auto marker = [&](const char *name) { return bool(m_Context.Commands().Find(name)); };
        if (!marker("bml_probe_behavior_installations") || !CheckPlanSymbolBinding()) {
            if (m_Frames < 360) return false;
            Require(false, "Behavior installation regression");
        }
        if (m_ReloadStep == 0) {
            Require(marker("bml_probe_command_contracts"), "script command validation and event fields");
            Require(marker("bml_probe_combined_event") && marker("bml_probe_individual_event") &&
                    marker("bml_probe_combined_command") && marker("bml_probe_individual_command"), "event dispatch once");
            m_ScriptPath = m_Context.Resources().Directory(BML::Directory::Game).Value() + "/ModLoader/Mods/ScriptRuntimeProbe.mod.as";
            size_t length = 0;
            auto *data = SDL_LoadFile(m_ScriptPath.c_str(), &length);
            Require(data != nullptr, "read staged script");
            m_ScriptSource.assign(static_cast<const char *>(data), length); SDL_free(data);
            auto candidate = m_ScriptSource;
            auto at = candidate.find("bool FailCandidate = false;");
            Require(at != std::string::npos, "candidate source marker");
            candidate.replace(at, std::string("bool FailCandidate = false;").size(), "bool FailCandidate = true;");
            Require(Write(m_ScriptPath, candidate), "write failing candidate");
            Require(m_Context.Commands().Execute("script reload SdlRuntimeProbe").Value() == 0,
                    "queue failing candidate");
            ++m_ReloadStep;
        } else if (m_ReloadStep == 1 && marker("bml_probe_rollback_scope")) {
            auto candidate = m_ScriptSource;
            auto at = candidate.find("bool NewRuntime = false;");
            candidate.replace(at, std::string("bool NewRuntime = false;").size(), "bool NewRuntime = true;");
            at = candidate.find("definition.DefaultValue = BML::ConfigValue(false);");
            candidate.replace(at, std::string("definition.DefaultValue = BML::ConfigValue(false);").size(), "definition.DefaultValue = BML::ConfigValue(2);");
            Require(Write(m_ScriptPath, candidate), "write valid candidate");
            Require(m_Context.Commands().Execute("script reload SdlRuntimeProbe").Value() == 0,
                    "queue valid candidate");
            ++m_ReloadStep;
        } else if (m_ReloadStep == 2 && marker("bml_probe_new_scope")) {
            Require(m_Context.Commands().Execute("bml_probe_fail_provider").Value() != 0,
                    "provider callback reports command failure");
            ++m_ReloadStep;
        } else if (m_ReloadStep == 3 && marker("bml_probe_dependency_failed")) {
            return true;
        }
        Require(m_Frames < 600, "reload, rollback or dependency query timed out");
        return false;
    }

    void CheckCommandLifetime(bool removeBeforeExecute) {
        m_RemoveBeforeExecute = removeBeforeExecute;
        m_CommandEvents.clear();
        auto retained = std::make_shared<int>(7);
        m_CommandLease = retained;
        m_ProbeCommand =
            m_Context.Commands()
                .Register({"bml_probe_command", "bpcheck", "Retained command invocation"},
                          [this, retained](const BML::Command::Call &call) {
                              Require(*retained == 7 && call.InvokedAs() == "bpcheck" &&
                                          call.Arg(0) == "one" &&
                                          call.Arg(1) == "two words",
                                      "command execute after registration removal");
                              m_CommandEvents.push_back(2);
                              if (!m_RemoveBeforeExecute)
                                  m_ProbeCommand.Unregister().Value();
                              return 7;
                          })
                .Value();
        retained.reset();
        int status = 0;
        const int expectedStatus = removeBeforeExecute ? BML_COMMAND_STATUS_FAILURE : 7;
        const std::vector<int> expectedEvents =
            removeBeforeExecute ? std::vector<int>({1, 3}) : std::vector<int>({1, 2, 3});
        Require(ExecuteCommand("bpcheck one 'two words'", status) == BML_OK &&
                    status == expectedStatus,
                "command invocation status");
        Require(m_CommandEvents == expectedEvents, "pre execute post ordering");
        Require(m_CommandLease.expired(), "command state released after post callback");
        BML::Command::Info info;
        Require(m_Context.Commands().Find("bpcheck").Code() == BML_ERROR_NOT_FOUND,
                "removed command and alias no longer resolve");
    }

    template <class Operation> double MeasureApi(Operation &&operation) {
        constexpr unsigned iterations = 10000;
        std::array<double, 7> samples{};
        uint64_t checksum = 0;
        for (unsigned i = 0; i < 100; ++i)
            checksum += operation();
        for (auto &sample : samples) {
            const auto start = std::chrono::steady_clock::now();
            for (unsigned i = 0; i < iterations; ++i)
                checksum += operation();
            const auto elapsed = std::chrono::steady_clock::now() - start;
            sample = std::chrono::duration<double, std::nano>(elapsed).count() / iterations;
        }
        m_ApiBenchmarkChecksum += checksum;
        std::sort(samples.begin(), samples.end());
        return samples[samples.size() / 2];
    }

    void BenchmarkCommonApi() {
        const char *enabled = std::getenv("BML_BENCHMARK_API");
        if (!enabled || *enabled != '1')
            return;
        auto input = m_Context.Input();
        const auto directory = MeasureApi(
            [&] { return m_Context.Resources().Directory(BML::Directory::ModRoot).Value().size(); });
        const auto keyName = MeasureApi([&] { return input.KeyName(BML::Key::A).Value().size(); });
        auto block = input.BlockScoped(BML::InputMask::Keyboard).Value();
        const auto filtered = MeasureApi([&] {
            const auto keyboard = input.Keyboard().Value();
            Require(!keyboard.IsKeyDown(BML::Key::A) && keyboard.Events.empty(),
                    "blocked benchmark keyboard");
            return keyboard.Keys.size();
        });
        const auto raw =
            MeasureApi([&] { return input.Keyboard(BML::Input::ReadFlags::Raw).Value().Keys.size(); });
        block.Release().Value();
        std::ostringstream values;
        values << ",\"api_benchmark_ns\":{\"directory\":" << directory
               << ",\"key_name\":" << keyName << ",\"keyboard_blocked\":" << filtered
               << ",\"keyboard_raw\":" << raw
               << "},\"api_benchmark_checksum\":" << m_ApiBenchmarkChecksum;
        m_ApiBenchmark = values.str();
    }

    void CheckScriptAccess(CKContext *engine) {
        auto helper = m_Context.Mods().Find("SdlScriptAccessProbe");
        BML::Command::Info info;
        Require(helper && helper.Value().Read().Value().State == BML::ModState::Loaded &&
                    m_Context.Commands().Find("bml_probe_script_access").Code() == BML_OK,
                "script access probe registration");
        auto *entity = static_cast<CK3dEntity *>(
            engine->CreateObject(CKCID_3DENTITY, const_cast<char *>("BML_ScriptAccess_借用"),
                                 CK_OBJECTCREATION_DYNAMIC));
        Require(entity != nullptr, "script access object creation");
        const CK_ID id = entity->GetID();
        entity->SetPriority(17);
        entity->SetPosition3f(1.0f, 2.0f, 3.0f);
        entity->SetScale3f(2.0f, 3.0f, 4.0f);
        entity->Show(CKSHOW);
        int status = 0;
        const int executed = ExecuteCommand("bml_probe_script_access live", status);
        engine->DestroyObject(id);
        Require(executed == BML_OK && status == 0 &&
                    m_Context.Commands().Find("bml_probe_script_access_live").Code() == BML_OK,
                "script CK values, time, input conversions and nested blocks");
        Require(ExecuteCommand("bml_probe_script_access deleted", status) == BML_OK &&
                    status == 0 &&
                    m_Context.Commands().Find("bml_probe_script_access_deleted").Code() == BML_OK,
                "script borrowed object validity after engine deletion");
    }

    void CheckCommandValidation() {
        const std::array<std::string, 6> invalid{
            std::string("\xff"), std::string("\xc3"), std::string("\xc0\xaf"),
            std::string("\xed\xa0\x80"), std::string("\xf4\x90\x80\x80"),
            std::string(1, '\0')};
        auto commands = m_Context.Commands();
        const auto execute = [](const BML::Command::Call &) { return 0; };
        for (const auto &text : invalid) {
            for (unsigned field = 0; field < 3; ++field) {
                BML::Command::Definition definition;
                definition.Name = "bml_probe_native_metadata";
                if (field == 0) definition.Description = text;
                else if (field == 1) definition.Usage = text;
                else definition.Category = text;
                Require(commands.Register(definition, execute).Code() == BML_ERROR_INVALID_PARAMETER,
                        "native invalid command metadata rejection");
                definition.Description = definition.Usage = definition.Category = "中文";
                auto registration = commands.Register(definition, execute).Value();
                registration.Unregister().Value();
            }
            Require(commands.Find(text).Code() == BML_ERROR_INVALID_PARAMETER,
                    "native invalid command lookup rejection");
        }
        for (const auto &name : {std::string(), std::string("two words"),
                                 std::string("tab\tname"),
                                 std::string(BML_COMMAND_MAX_NAME_BYTES + 1, 'x')}) {
            Require(commands.Find(name).Code() == BML_ERROR_INVALID_PARAMETER,
                    "native invalid command name rejection");
        }
        Require(commands.Find("bml_probe_missing_valid_name").Code() == BML_ERROR_NOT_FOUND,
                "native valid command lookup preserves not found");
    }

    void CheckNativeServices(CKContext *engine) {
        if (const char *expected = std::getenv("BML_EXPECT_MODS")) {
            std::istringstream ids(expected);
            for (std::string id; std::getline(ids, id, ',');) {
                if (id.empty()) continue;
                auto found = m_Context.Mods().Find(id);
                Require(found && found.Value().Read().Value().State == BML::ModState::Loaded,
                        ("Mod did not load: " + id).c_str());
            }
        }
        if (const char *scripts = std::getenv("BML_EXPECT_SCRIPTS"); scripts && *scripts == '1') {
            auto helper = m_Context.Mods().Find("SdlDependencyProbe");
            BML::Command::Info info;
            Require(helper && helper.Value().Read().Value().State == BML::ModState::Loaded &&
                        m_Context.Commands().Find("bml_probe_dependencies").Code() == BML_OK,
                    "script dependency values and invalid indices");
            CheckScriptAccess(engine);
        }

        BenchmarkCommonApi();

        CheckCommandValidation();
        CheckCommandLifetime(true);
        CheckCommandLifetime(false);

        auto config = m_Context.Config();
        auto value = config.DeclareProperty({"Contract", "Count", int32_t(42)}).Value();
        Require(value.Get<int32_t>() == 42, "numeric configuration read");
        Require(value.Set(int32_t(43)).Code() == BML_OK, "configuration write");
        auto same = config.DeclareProperty({"Contract", "Count", int32_t(7)}).Value();
        Require(same.Read().Value().Handle == value.Read().Value().Handle && same.Get<int32_t>() == 43, "idempotent declaration");
        Require(config.DeclareProperty({"Contract", "Count", std::string("wrong")}).Code() == BML_ERROR_TYPE_MISMATCH, "configuration type conflict");
        auto text = config.DeclareProperty({"Contract", "Text", std::string(128, 'x')}).Value();
        const void *raw = nullptr;
        Require(BML_GetInterface(BML_CONFIG_INTERFACE_ID, 1, &raw) == BML_OK, "config C binding");
        const auto *api = static_cast<const BML_ConfigInterface *>(raw);
        struct Visitor { BML::Config::Property Property; bool Preserved = false; } visitor{text};
        const int read = api->ReadProperty(m_Context.Handle(), text.Read().Value().Handle,
            BML::Detail::Cdecl<[](void *data, const BML_ConfigPropertyInfo *info) {
                auto &state = *static_cast<Visitor *>(data);
                const char *borrowed = info->Value->Data.String;
                if (state.Property.Set(std::string(128, 'y')).Code() != BML_OK) return BML_ERROR_FAIL;
                state.Preserved = std::string_view(borrowed) == std::string(128, 'x');
                return BML_OK;
            }>::Call, &visitor);
        Require(read == BML_OK && visitor.Preserved && text.Get<std::string>() == std::string(128, 'y'), "reentrant configuration borrow");

        auto retained = std::make_shared<int>(7); m_SelfLease = retained;
        m_Self = m_Context.Timers().EveryTicks(1,
            [this, retained] {
                ++m_SelfCalls;
                Require(m_Self.Cancel().Code() == BML_OK, "self cancellation");
            }).Value();
        m_NoArgs = m_Context.Timers().AfterTicks(1, [this] { ++m_NoArgCalls; }).Value();
        m_VoidLoop = m_Context.Timers().EveryTicks(1, [this] {
            if (++m_VoidCalls == 2) Require(m_VoidLoop.Cancel().Code() == BML_OK, "void interval cancellation");
        }).Value();
        std::function<void()> empty;
        Require(m_Context.Timers().AfterTicks(1, empty).Code() == BML_ERROR_INVALID_PARAMETER, "empty timer callback");
        BML::Timer::Definition repeat;
        repeat.Type = BML_TIMER_REPEAT; repeat.TimeBase = BML_TIMER_TIMEBASE_TICK;
        repeat.DelayTicks = 1; repeat.RepeatCount = 3;
        m_Repeat = m_Context.Timers().Register(
            repeat,
            [this](const BML::Context &, const BML::Timer::Event &event) {
                Require(event.CompletedIterations == uint64_t(m_RepeatCalls), "timer event count");
                ++m_RepeatCalls;
                return true;
            }).Value();

        Require(BML_GetInterface(BML_INPUT_INTERFACE_ID, 1, &raw) == BML_OK, "input C binding");
        const auto *input = static_cast<const BML_InputInterface *>(raw);
        struct Mouse { BML_InputMouseState State{}; uint64_t Tail = 0xdeadbeef; } mouse;
        mouse.State.StructSize = sizeof(mouse);
        Require(input->ReadMouse(m_Context.Handle(), BML_INPUT_RAW, &mouse.State) == BML_OK && mouse.Tail == 0xdeadbeef && mouse.State.StructSize == BML_INPUT_MOUSE_STATE_1_0_SIZE, "output prefix and unknown tail");
        mouse.State.StructSize = BML_INPUT_MOUSE_STATE_1_0_SIZE - 1;
        Require(input->ReadMouse(m_Context.Handle(), 0, &mouse.State) == BML_ERROR_INVALID_PARAMETER && mouse.Tail == 0xdeadbeef, "short output rejection");

        Require(BML_GetInterface("bml.gui", 1, &raw) == BML_ERROR_NOT_FOUND,
                "Removed bml.gui interface must not be registered");
        Require(BML::ImGui::BorrowContext(m_Context).Code() == BML_ERROR_FROZEN,
                "ImGui borrow must be rejected outside OnGUI");
        Require(bool(m_Context.HUD().ReadInputCapture()),
                "HUD input capture snapshot must be readable in OnProcess");
    }
    static bool Write(const std::string &path, const std::string &text) {
        SDL_IOStream *file = SDL_IOFromFile(path.c_str(), "w");
        if (!file)
            return false;
        const bool written = SDL_WriteIO(file, text.data(), text.size()) == text.size();
        return SDL_CloseIO(file) && written;
    }
    static bool Inject(CKContext *context, bool down) {
        auto *window = static_cast<SDL_Window *>(context->GetMainWindow());
        SDL_Event key{};
        key.type = down ? SDL_EVENT_KEY_DOWN : SDL_EVENT_KEY_UP;
        key.key.windowID = SDL_GetWindowID(window);
        key.key.scancode = SDL_SCANCODE_A;
        key.key.key = SDLK_A;
        key.key.down = down;
        key.key.timestamp = SDL_GetTicksNS();
        SDL_Event mouse{};
        mouse.type = down ? SDL_EVENT_MOUSE_BUTTON_DOWN : SDL_EVENT_MOUSE_BUTTON_UP;
        mouse.button.windowID = key.key.windowID;
        mouse.button.button = SDL_BUTTON_LEFT;
        mouse.button.down = down;
        mouse.button.x = 1;
        mouse.button.y = 1;
        return SDL_PushEvent(&key) && SDL_PushEvent(&mouse);
    }
    void CheckMapFallback() {
        if (m_MenuReady && !m_MapRequested) {
            m_MapRequested = true;
            auto requested = m_Context.Commands().Execute("map load \"中文地图.nmo\"");
            if (!requested || requested.Value() != 0) {
                Finish(false, "map-fallback-command");
                return;
            }
        }
        if (m_MapLoaded && m_MapLevelStarted)
            Finish(true, "map-fallback-chinese-path");
        else if (m_Frames > 600)
            Finish(false, "map-fallback-level-timeout");
    }

    void Finish(bool passed, const std::string &detail) {
        m_Finished = true;
        std::ostringstream result;
        result << "{\"passed\":" << (passed ? "true" : "false") << ",\"detail\":\"" << detail
               << "\",\"frames\":" << m_Frames << ",\"physics_frames\":" << m_PhysicsFrames
               << ",\"renders\":" << m_Renders << ",\"input_phases\":" << m_Phase
               << ",\"bml_priority\":" << m_Priority << m_ApiBenchmark << "}\n";
        if (!Write(m_ResultPath, result.str()))
            m_Context.Log().Error(std::string("Cannot write PostProcess test result: ") +
                                  SDL_GetError());
        m_Context.Log().Info(std::string("PostProcess test: ") + result.str());
        (void)m_Context.Gameplay().ExitGame();
    }

    std::string m_ApiBenchmark;
    uint64_t m_ApiBenchmarkChecksum = 0;
    std::string m_ResultPath;
    BML::Context m_Context;
    BML::Behavior::Edit m_SymbolEdit;
    BML::Behavior::Edit::Node m_SymbolNode;
    BML::Behavior::Edit::Port m_SymbolPort;
    BML::Behavior::Plan m_SymbolPlan;
    BML::Behavior::Plan::Instance m_PreviousSymbolInstance;
    BML_ObjectRef m_PreviousSymbolNode{};
    BML_ObjectRef m_SurvivingGraph{};
    bool m_CheckedPlanSymbols = false;
    BML::Input::BlockHandle m_Block;
    BML::Timer::Handle m_Self, m_Repeat, m_NoArgs, m_VoidLoop;
    BML::Timer::Handle m_SpeedrunStart;
    struct PendingHudCheck {
        float ExpectedElapsed = 0.0f;
        const char *FailureMessage = "";
        bool HideAfter = false;
        bool RestoreAfter = false;
    };
    std::optional<PendingHudCheck> m_PendingHudCheck;
    bool m_CheckedUiContract = false;
    bool m_SpeedrunHudVerified = false;
    std::optional<uint32_t> m_SpeedrunPlayTick;
    float m_SpeedrunExpected = 0.0f;
    int m_SpeedrunPhase = 0;
    std::weak_ptr<int> m_SelfLease;
    BML::Command::Handle m_ProbeCommand;
    std::weak_ptr<int> m_CommandLease;
    std::vector<int> m_CommandEvents;
    bool m_RemoveBeforeExecute = false;
    int m_CountNotifications = 0;
    int m_TextNotifications = 0;
    int m_SelfCalls = 0, m_RepeatCalls = 0, m_NoArgCalls = 0, m_VoidCalls = 0;
    CKDWORD m_LastTick = 0;
    int m_ReloadStep = 0;
    std::string m_ScriptPath, m_ScriptSource;
    int m_Frames = 0, m_PhysicsFrames = 0, m_Renders = 0, m_Phase = 0, m_Priority = 0;
    bool m_MenuReady = false, m_Finished = false;
    bool m_TestMapFallback = false, m_MapRequested = false;
    bool m_MapLoaded = false, m_MapLevelStarted = false;
};
} // namespace

BML_DEFINE_MOD(PostProcessProbe, PostProcessProbe::Define)
