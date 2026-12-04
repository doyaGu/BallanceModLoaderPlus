"""Check the runtime-export publisher without requiring a graphical Player."""
import importlib.util
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[2]
spec = importlib.util.spec_from_file_location("script_api", ROOT / "tools/generate_script_api.py")
api = importlib.util.module_from_spec(spec)
spec.loader.exec_module(api)


class ScriptApiCodegenTest(unittest.TestCase):
    def test_real_registration_annotations_include_wrapped_cpp_literals_and_nested_namespaces(self):
        declarations = api.annotations(ROOT)
        signature = ("int Register(const CommandDefinition &in definition, CommandAction@ execute, "
                     "CommandHandle@ &out command, CommandComplete@ complete = null) const")
        self.assertEqual(declarations[("BML", "Commands", api.canonical(signature))], (0, 2))
        self.assertEqual(api.canonical("array<string>@"), api.canonical("string[]@"))
        for macro_sig in (
            "int OnStartLevel(EventCallback@ callback) const",
            "int OnStartLevel(EventCallback@ callback, EventHandle@ &out handle) const",
            "int OnConfigChanged(ConfigEventCallback@ callback) const",
        ):
            self.assertEqual(declarations[("BML", "Events", api.canonical(macro_sig))], (0,), macro_sig)
        for timer_sig in (
            "int Register(const TimerDefinition &in definition, TimerAction@ callback) const",
            "int Register(const TimerDefinition &in definition, TimerCallback@ callback, TimerHandle@ &out timer) const",
            "int Register(const TimerDefinition &in definition, TimerLoopAction@ callback) const",
            "int Register(const TimerDefinition &in definition, TimerLoopCallback@ callback, TimerHandle@ &out timer) const",
        ):
            self.assertEqual(declarations[("BML", "Timers", api.canonical(timer_sig))], (0,), timer_sig)

        # Nested-namespace Behavior and Detail @+ annotations are keyed by (namespace, class, canonical).
        self.assertEqual(
            declarations[("BML::Behavior", "Session",
                          api.canonical("BML::Behavior::Script@ CreateScript(CKBeObject@ owner, const string&in name, BML::Behavior::Edit@ body, int priority = 0) const"))],
            (2,),
        )
        self.assertEqual(
            declarations[("BML::Behavior", "Session",
                          api.canonical("BML::HookBlockRef@ CreateHook(CKBehavior@ ownerScript, BML::HookBlockCallback@ callback, const string&in name = \"\", int inputCount = 1, int outputCount = 1) const"))],
            (2,),
        )
        for run_cls in ("Call", "Task", "Instance"):
            self.assertEqual(
                declarations[("BML::Behavior", run_cls,
                              api.canonical("bool Bind(BML::Behavior::Slot@ slot, BML::Behavior::Port@ source, BML::Behavior::Relation relation = Direct)"))],
                (0, 1),
                run_cls,
            )
        self.assertEqual(
            declarations[("BML::Behavior", "EditGraph",
                          api.canonical("bool Splice(BML::Behavior::EditLink@ link, BML::Behavior::EditPort@ sink, BML::Behavior::EditPort@ source) const"))],
            (0, 1, 2),
        )
        self.assertEqual(
            declarations[("BML::Detail", "ImcProviderRef",
                          api.canonical("int _RegisterRpc(const string&in route, const string&in requestPayload, const string&in responsePayload, BML::Detail::ImcRpcHandler@ handler)"))],
            (0,),
        )
        self.assertEqual(
            declarations[("BML::Detail", "",
                          api.canonical("BML::ImcRequestRef@ CallImc(const BML::Context&in ctx, const string&in route, const string&in requestPayload, const string&in responsePayload, const ImcRecord&in request, ImcCompletion@ callback, uint timeoutMs = 5000)"))],
            (1,),
        )

    def test_missing_manifest_source_fails_loudly(self):
        with tempfile.TemporaryDirectory() as directory:
            with self.assertRaisesRegex(FileNotFoundError, "Missing AngelScript binding source"):
                api.annotations(Path(directory))

    def test_unlisted_global_registration_in_header_is_detected(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            header = root / "src/AngelScript/Bindings/Extra.h"
            header.parent.mkdir(parents=True)
            header.write_text('engine->RegisterGlobalFunction("void F()", fn, conv);', encoding="utf-8")
            with patch.object(api, "BINDING_SOURCES", ()):
                with self.assertRaisesRegex(ValueError, "Extra.h.*missing from BINDING_SOURCES"):
                    api.annotations(root)

    def test_unmatched_auto_handle_annotation_fails_prepare(self):
        checked_in = (ROOT / "docs/api/bml-script-mod-api.as").read_text(encoding="utf-8")
        # Drop a single @+ method from the export and confirm 100% coverage fails loudly.
        dropped = "\n".join(
            line for line in checked_in.splitlines()
            if "bool Splice(BML::Behavior::EditLink@" not in line
        )
        with self.assertRaisesRegex(ValueError, r"Unmatched @\+ annotations \(2 of"):
            api.prepare(dropped.replace("@+", "@"), ROOT)

    def test_publishing_replaces_only_the_owned_editor_section_and_is_idempotent(self):
        source = "engine before\nnamespace BML {\nold\n} // namespace BML\nengine after\n"
        first = api.combine(source, "namespace BML {\nnew\n}\n", "imgui")
        self.assertEqual(api.combine(first, "namespace BML {\nnew\n}\n", "imgui"), first)
        self.assertTrue(first.startswith("engine before\n"))
        self.assertIn("engine after\n", first)
        self.assertTrue(first.endswith("imgui\n"))
        self.assertNotIn("old", first)

    def test_publishing_accepts_an_engine_only_baseline_and_preserves_bml_and_imgui(self):
        bml = "namespace BML { class Context {} }"
        imgui = "namespace ImGui { void End(); }"
        original = api.combine(f"old engine\n{api.BEGIN}\n{api.END}\n", bml, imgui)
        baseline = (f"{api.CKAS_HEADER}\n// AngelScript version: 2.39.0\n"
                    "// Exported symbols: 1\n\ntypedef uint64 BITMAP_HANDLE;\n")
        updated = api.combine(original, bml, imgui, engine_baseline=baseline)
        self.assertIn("// AngelScript version: 2.39.0", updated)
        self.assertIn("typedef uint64 BITMAP_HANDLE;\n", updated)
        self.assertNotIn("Exported symbols:", updated)
        self.assertNotIn("old engine", updated)
        self.assertEqual(updated[updated.index(api.BEGIN):], original[original.index(api.BEGIN):])
        self.assertEqual(api.combine(updated, bml, imgui, engine_baseline=baseline), updated)
        with self.assertRaisesRegex(ValueError, "engine-only"):
            api.combine(original, bml, imgui, engine_baseline=baseline + "// Appended from ImGui.as.")

    def test_stale_compatibility_exports_are_rejected(self):
        with self.assertRaisesRegex(ValueError, "Obsolete"):
            api.prepare("namespace BML { class InputHook {} }", ROOT, require_sources=False)
        with self.assertRaisesRegex(ValueError, "Obsolete"):
            api.prepare("namespace BML { namespace CK {} }", ROOT, require_sources=False)
        with self.assertRaisesRegex(ValueError, "Obsolete"):
            api.prepare("namespace BML { namespace Hook {} }", ROOT, require_sources=False)
        with self.assertRaisesRegex(ValueError, "Obsolete"):
            api.prepare("namespace BML { void BorrowCurrentContext(); }", ROOT, require_sources=False)
        with self.assertRaisesRegex(ValueError, "Obsolete"):
            api.prepare("namespace BML { class StateBag { StateBag(); } }", ROOT, require_sources=False)
        with self.assertRaisesRegex(ValueError, "Missing"):
            api.prepare("namespace BML {}", ROOT, require_sources=False)

    def test_publisher_detects_stale_output_without_requiring_checked_in_docs(self):
        export = """namespace BML {
class Context {
    Log@ Log() const;
    Config@ Config() const;
    Input@ Input() const;
    Events@ Events() const;
    Commands@ Commands() const;
    BML::Engine::View@ Engine() const;
    BML::Physics::View@ Physics() const;
    BML::Text::View@ Text() const;
    BML::Behavior::Session@ Behavior() const;
    DataShare@ DataShare(const string &in scope = "") const;
}
class UiFrame { BML::Bui::View@ Bui() const; }
class Mods { int List(ModList@ &out mods) const; }
class Commands { int List(CommandList@ &out commands) const; }
class ModRef { int CheckDependencies(bool &out satisfied) const; }
}
"""
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            assets = root / "docs/api"
            assets.mkdir(parents=True)
            (assets / "bml-imgui-api.as").write_text("imgui declarations\n")
            editor = assets / "as.predefined"
            editor.write_text("engine before\nnamespace BML {\nold\n} // namespace BML\nengine after\n")
            source = root / "export.as"
            source.write_text(export)
            api.publish(root, source, check=False, require_sources=False)
            api.publish(root, source, check=True, require_sources=False)
            self.assertIn("engine before", editor.read_text())
            version = root / "cmake/BMLScriptVersion.cmake"
            version.parent.mkdir()
            version.write_text('set(BML_ANGELSCRIPT_VERSION "2.39.0")\n')

            with self.assertRaisesRegex(ValueError, "Expected one AngelScript version"):
                api.publish(root, source, check=True, require_sources=False)

            published = editor.read_text()
            editor.write_text("// AngelScript version: 2.38.0\n" + published)
            with self.assertRaisesRegex(ValueError, "requires AngelScript 2.39.0"):
                api.publish(root, source, check=True, require_sources=False)

            baseline = root / "engine.predefined"
            for text, error in (
                ("", "Expected one AngelScript version"),
                ("// AngelScript version: 2.38.0\n", "requires AngelScript 2.39.0"),
            ):
                with self.subTest(baseline=text):
                    baseline.write_text(api.CKAS_HEADER + "\n" + text)
                    with self.assertRaisesRegex(ValueError, error):
                        api.publish(root, source, check=False, require_sources=False,
                                    engine_baseline=baseline)
                    self.assertEqual(editor.read_text(),
                                     "// AngelScript version: 2.38.0\n" + published)

            baseline.write_text(api.CKAS_HEADER + "\n// AngelScript version: 2.39.0\n")
            api.publish(root, source, check=False, require_sources=False, engine_baseline=baseline)
            api.publish(root, source, check=True, require_sources=False)
            api.publish(root, source, check=True, require_sources=False, engine_baseline=baseline)

            (assets / "bml-script-mod-api.as").write_text("stale")
            with self.assertRaisesRegex(ValueError, "Stale script declarations"):
                api.publish(root, source, check=True, require_sources=False)

    def test_checked_in_docs_use_context_and_frame_views_with_restored_auto_handles(self):
        script_api_text = (ROOT / "docs/api/bml-script-mod-api.as").read_text(encoding="utf-8")
        predefined_text = (ROOT / "docs/api/as.predefined").read_text(encoding="utf-8")
        for text in (script_api_text, predefined_text):
            self.assertIn("namespace Bui {", text)
            self.assertIn("enum HudFlags {", text)
            self.assertIn("HUD_SPEEDRUN = 4,", text)
            self.assertIn("int ReadState(BML::HUDState&out state) const;", text)
            self.assertIn("int Mode(int&out mode) const;", text)
            self.assertIn("BML::Gameplay::View@ Gameplay() const;", text)
            self.assertIn("BML::Engine::View@ Engine() const;", text)
            self.assertIn("BML::Physics::View@ Physics() const;", text)
            self.assertIn("BML::Text::View@ Text() const;", text)
            self.assertIn("BML::Behavior::Session@ Behavior() const;", text)
            self.assertIn("BML::Bui::View@ Bui() const;", text)
            self.assertIn("BML::Behavior::Script@ CreateScript(CKBeObject@ owner, const string&in name, BML::Behavior::Edit@+ body, int priority = 0) const;", text)
            self.assertIn("bool Replace(BML::Behavior::Graph@+ graph, BML::Behavior::Edit@+ edit);", text)
            self.assertIn("int _RegisterRpc(const string&in route, const string&in requestPayload, const string&in responsePayload, BML::Detail::ImcRpcHandler@+ handler);", text)
            self.assertIn("int Self(BML::ModInfo&out info) const;", text)
            self.assertIn("int Catalog(BML::Gameplay::CatalogList@&out entries) const;", text)
            self.assertIn("class CatalogList {", text)
            self.assertIn("class CheckpointList {", text)
            self.assertIn("class ResetpointList {", text)
            self.assertIn("int RegisterBallType(const BML::Gameplay::BallTypeDefinition&in definition) const;", text)
            self.assertIn("int RegisterModul(const BML::Gameplay::ModulDefinition&in definition) const;", text)
            self.assertIn("class ModulBallDefinition {", text)
            self.assertIn("class ModulConvexDefinition {", text)
            self.assertIn("class ModulDefinition {", text)
            self.assertNotIn("namespace UI {", text)
            self.assertNotIn("namespace CK {", text)
            self.assertNotIn("namespace Hook {", text)
            self.assertNotIn("BorrowCurrentContext(", text)
            self.assertNotIn("StateBag();", text)
            self.assertNotIn("BML::UI::HUDState", text)
            self.assertNotIn("class GameplayService {", text)
            self.assertNotIn("enum HudFlag {", text)
            self.assertNotIn("class ModuleDefinition {", text)
            self.assertNotIn("const BML::ModulDefinition", text)
            self.assertNotIn("RegisterModule(", text)


if __name__ == "__main__":
    unittest.main()
