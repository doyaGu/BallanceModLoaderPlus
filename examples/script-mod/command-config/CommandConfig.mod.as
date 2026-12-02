[bml.mod id="example.command.config"
         name="Command and Config Example"
         version="1.0.0"
         author="BML+"
         description="Config, command, timer, event, and input example"
         bml="0.4.0"]
class CommandConfigExample {
    private BML::ConfigBool@ enabled;
    private BML::ConfigString@ message;

    void OnLoad(const BML::Context &in ctx) {
        @enabled = ctx.Config().Bool("Example", "Enabled", true, "Enable the example");
        @message = ctx.Config().String("Example", "Message", "Hello from BML+");

        if (ctx.Commands().Register("examplefeature", "Print or toggle the configured message",
                BML::CommandAction(this.HandleCommand)) != BML::ERROR_OK) {
            ctx.Log().Warn("Could not register /examplefeature");
        }

        if (ctx.Timers().After(1000.0, BML::TimerAction(this.HandleStartup)) != BML::ERROR_OK) {
            ctx.Log().Warn("Failed to schedule startup tip");
        }

        if (ctx.Events().OnStartLevel(BML::EventCallback(this.HandleStartLevel)) != BML::ERROR_OK) {
            ctx.Log().Warn("Failed to subscribe OnStartLevel");
        }
    }

    void OnProcess(const BML::Context &in ctx) {
        if (enabled.Get() && ctx.Input().IsKeyPressed(BML::Key::F3))
            ctx.Log().Info(message.Get());
    }

    private void HandleStartup(const BML::Context &in ctx) {
        ctx.Log().Info("Press F3 or run /examplefeature in the console");
    }

    private void HandleStartLevel(const BML::Context &in ctx) {
        ctx.HUD().ShowMessage("Loaded: " + message.Get());
    }

    private void HandleCommand(const BML::CommandCall &in call) {
        if (call.ArgumentCount > 0 && call.GetArg(0) == "toggle") {
            enabled.Set(!enabled.Get());
        }
        call.Reply(message.Get() + " (enabled=" + (enabled.Get() ? "true" : "false") + ")");
    }
}
