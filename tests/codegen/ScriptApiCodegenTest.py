"""Check the runtime-export publisher without requiring a graphical Player."""
import importlib.util
from pathlib import Path
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
spec = importlib.util.spec_from_file_location("script_api", ROOT / "tools/generate_script_api.py")
api = importlib.util.module_from_spec(spec)
spec.loader.exec_module(api)


class ScriptApiCodegenTest(unittest.TestCase):
    def test_real_registration_annotations_include_wrapped_cpp_literals(self):
        declarations = api.annotations(ROOT)
        signature = ("int Register(const CommandDefinition &in definition, CommandAction@ execute, "
                     "CommandHandle@ &out command, CommandComplete@ complete = null) const")
        self.assertEqual(declarations[api.canonical(signature)], (0, 2))
        self.assertEqual(api.canonical("array<string>@"), api.canonical("string[]@"))
        for macro_sig in (
            "int OnStartLevel(EventCallback@ callback) const",
            "int OnStartLevel(EventCallback@ callback, EventHandle@ &out handle) const",
            "int OnConfigChanged(ConfigEventCallback@ callback) const",
            "int Register(const TimerDefinition &in definition, TimerAction@ callback) const",
            "int Register(const TimerDefinition &in definition, TimerCallback@ callback, TimerHandle@ &out timer) const",
            "int Register(const TimerDefinition &in definition, TimerLoopAction@ callback) const",
            "int Register(const TimerDefinition &in definition, TimerLoopCallback@ callback, TimerHandle@ &out timer) const",
        ):
            self.assertEqual(declarations[api.canonical(macro_sig)], (0,), macro_sig)

    def test_publishing_replaces_only_the_owned_editor_section_and_is_idempotent(self):
        source = "engine before\nnamespace BML {\nold\n} // namespace BML\nengine after\n"
        first = api.combine(source, "namespace BML {\nnew\n}\n")
        self.assertEqual(api.combine(first, "namespace BML {\nnew\n}\n"), first)
        self.assertTrue(first.startswith("engine before\n"))
        self.assertTrue(first.endswith("engine after\n"))
        self.assertNotIn("old", first)

    def test_stale_compatibility_exports_are_rejected(self):
        with self.assertRaisesRegex(ValueError, "Obsolete"):
            api.prepare("namespace BML { class InputHook {} }", ROOT)
        with self.assertRaisesRegex(ValueError, "Missing"):
            api.prepare("namespace BML {}", ROOT)

    def test_publisher_detects_stale_output_without_requiring_checked_in_docs(self):
        export = """namespace BML {
class Context {
    Log@ Log() const;
    Config@ Config() const;
    Input@ Input() const;
    Events@ Events() const;
    Commands@ Commands() const;
    DataShare@ DataShare(const string &in scope = "") const;
}
class Mods { int List(ModList@ &out mods) const; }
class Commands { int List(CommandList@ &out commands) const; }
class ModRef { int CheckDependencies(bool &out satisfied) const; }
}
"""
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            assets = root / "docs/api"
            assets.mkdir(parents=True)
            editor = assets / "as.predefined"
            editor.write_text("engine before\nnamespace BML {\nold\n} // namespace BML\nengine after\n")
            source = root / "export.as"
            source.write_text(export)
            api.publish(root, source, check=False)
            api.publish(root, source, check=True)
            self.assertIn("engine before", editor.read_text())
            (assets / "bml-script-mod-api.as").write_text("stale")
            with self.assertRaisesRegex(ValueError, "Stale script declarations"):
                api.publish(root, source, check=True)

    def test_checked_in_docs_use_bml_bui_and_hudstate(self):
        script_api_text = (ROOT / "docs/api/bml-script-mod-api.as").read_text(encoding="utf-8")
        predefined_text = (ROOT / "docs/api/as.predefined").read_text(encoding="utf-8")
        for text in (script_api_text, predefined_text):
            self.assertIn("namespace Bui {", text)
            self.assertIn("enum HudFlags {", text)
            self.assertIn("HUD_SPEEDRUN = 4,", text)
            self.assertIn("int ReadState(BML::HUDState&out state) const;", text)
            self.assertIn("int Mode(int&out mode) const;", text)
            self.assertIn("BML::Gameplay::View@ Gameplay() const;", text)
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
            self.assertNotIn("BML::UI::HUDState", text)
            self.assertNotIn("class GameplayService {", text)
            self.assertNotIn("enum HudFlag {", text)
            self.assertNotIn("class ModuleDefinition {", text)
            self.assertNotIn("const BML::ModulDefinition", text)
            self.assertNotIn("RegisterModule(", text)


if __name__ == "__main__":
    unittest.main()
