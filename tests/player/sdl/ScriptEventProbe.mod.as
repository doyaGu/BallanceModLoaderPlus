[bml.mod id="SdlEventProbe" name="Event and dependency regression" version="1.0.0"]
[bml.require id="SdlRuntimeProbe" version="1.0.0"]
class ScriptEventProbe {
    uint commands = 0;
    bool reported = false;
    void OnLoad(const BML::Context &in ctx) {
        ctx.Events().OnAnyGameEvent(BML::AnyGameEventCallback(this.HandleGameEvent));
        ctx.Events().OnCommand(BML::CommandEventCallback(this.HandleCommandEvent));
    }
    private void HandleGameEvent(const BML::Context &in ctx, BML::GameEvent event) {
        if (event == BML::GAME_EVENT_POST_START_MENU) Mark(ctx, "bml_probe_combined_event");
    }
    private void HandleCommandEvent(const BML::Context &in ctx, const BML::CommandEvent &in event) {
        if (event.Name == "bml_probe_command" && event.IsPost && ++commands == 2)
            Mark(ctx, "bml_probe_combined_command");
    }
    void OnProcess(const BML::Context &in ctx) {
        if (reported) return;
        BML::ModRef@ provider; BML::ModRef@ owner;
        BML::ModInfo providerInfo; BML::ModInfo ownerInfo;
        if (ctx.Mods().Find("SdlRuntimeProbe", provider) != BML::ERROR_OK ||
            provider.Read(providerInfo) != BML::ERROR_OK || providerInfo.State != BML::MOD_STATE_FAILED) return;
        bool satisfied = true;
        if (ctx.Mods().Owner(owner) != BML::ERROR_OK || owner.Read(ownerInfo) != BML::ERROR_OK ||
            ctx.Mods().Self(ownerInfo) != BML::ERROR_OK ||
            ownerInfo.State != BML::MOD_STATE_LOADED || owner.CheckDependencies(satisfied) != BML::ERROR_OK ||
            satisfied || ctx.Mods().CheckDependencies(satisfied) != BML::ERROR_OK || satisfied)
            throw("instant dependency query was replaced by consumer state");
        reported = true;
        Mark(ctx, "bml_probe_dependency_failed");
    }
    void Mark(const BML::Context &in ctx, const string &in name) {
        BML::CommandDefinition definition; definition.Name = name;
        BML::CommandHandle@ command;
        if (ctx.Commands().Register(definition, BML::CommandHandler(this.Marker), command) != BML::ERROR_OK)
            throw("event marker registration failed");
    }
    int Marker(const BML::CommandCall &in call) { return 0; }
}
