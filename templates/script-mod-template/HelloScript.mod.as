[bml.mod id="example.hello.script"
         name="Hello Script"
         version="1.0.0"
         author="Your Name"
         description="Minimal BML+ script mod"
         bml="0.4.0"]
class HelloScript {
    void OnLoad(const BML::Context &in ctx) {
        ctx.Log().Info("Hello Script loaded");
        ctx.HUD().ShowMessage("Hello from your first script mod!");
    }
}
