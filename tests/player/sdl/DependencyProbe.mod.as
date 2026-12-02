[bml.mod id="SdlDependencyProbe" name="Dependency read regression" version="1.0.0-beta.1+test.001"]
[bml.require id="SdlScriptAccessProbe" version="1.0.0-rc.2+build.001"]
[bml.optional id="test.aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa" version="1.2.3-rc.2+archive"]
class DependencyProbe {
    void OnLoad(const BML::Context &in ctx) {
        BML::ModRef@ mod;
        BML::ModInfo info;
        BML::ModDependency dependency;
        BML::ModList@ mods;
        bool satisfied = false;
        if (ctx.Mods().Find("SdlDependencyProbe", mod) != BML::ERROR_OK ||
            ctx.Mods().List(mods) != BML::ERROR_OK || mods is null || mods.Length < 3 ||
            mod.Read(info) != BML::ERROR_OK || info.Definition.Version != "1.0.0-beta.1+test.001" ||
            info.Definition.DependencyCount != 2 ||
            mod.CheckDependencies(satisfied) != BML::ERROR_OK || !satisfied ||
            info.Definition.ReadDependency(0, dependency) != BML::ERROR_OK ||
            dependency.Id != "SdlScriptAccessProbe" || dependency.MinimumVersion != "1.0.0-rc.2+build.001" ||
            dependency.Optional || info.Definition.ReadDependency(1, dependency) != BML::ERROR_OK ||
            dependency.Id != "test.aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa" ||
            dependency.MinimumVersion != "1.2.3-rc.2+archive" || !dependency.Optional ||
            info.Definition.ReadDependency(2, dependency) != BML::ERROR_NOT_FOUND) {
            ctx.Log().Error("Dependency snapshot or status contract changed");
            return;
        }
        int order = 99;
        if (!BML::IsValidModVersion("1.0.0-beta.1+test.001") ||
            BML::IsValidModVersion("1.0") ||
            !BML::CompareModVersion("1.2.0+a", "1.2.0+b", order) || order != 0 ||
            !BML::CompareModVersion("2.0.0-rc.1", "2.0.0", order) || order >= 0 ||
            !BML::CompareModVersion("2.10.0", "2.9.0", order) || order <= 0 ||
            BML::CompareModVersion("1.0.0", "bad", order) || order != 0 ||
            !BML::MeetsModVersion("2.0.0-beta.1+build.1", "2.0.0-beta.1+other") ||
            BML::MeetsModVersion("2.0.0-beta.1", "2.0.0") ||
            !BML::MeetsModVersion("0.0.0-alpha", "") ||
            BML::MeetsModVersion("0.0.0-alpha", "0.0.0")) {
            ctx.Log().Error("AngelScript SemVer helpers contract changed");
            return;
        }
        BML::CommandDefinition definition;
        definition.Name = "bml_probe_dependencies";
        definition.Description = "Marks successful script dependency validation";
        BML::CommandHandle@ command;
        ctx.Commands().Register(definition, BML::CommandHandler(this.OnCommand), command);
    }
    int OnCommand(const BML::CommandCall &in invocation) { return 0; }
}
