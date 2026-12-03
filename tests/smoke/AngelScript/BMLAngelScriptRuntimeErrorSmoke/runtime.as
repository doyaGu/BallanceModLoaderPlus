void BMLDetachedWorkShouldRun() {}

[bml.mod id="bml.runtime.error.smoke" name="BML AngelScript Runtime Error Smoke" version="0.0.0" author="BML" bml="0.4.0" description="Negative smoke test for script mod runtime diagnostics."]
class BMLRuntimeErrorSmokeMod {
  bool firstProcess = true;

  void OnLoad(const BML::Context &in ctx) {
    if (ctx.IsValid()) {
      ctx.Log().Info("BML runtime error smoke loaded");
      ctx.Events().OnUiDraw(BML::UiDrawCallback(this.OnUiDraw));
    }
  }

  private void OnUiDraw(const BML::Context &in ctx, BML::UiFrame &inout frame) {
    if (!firstProcess) {
      return;
    }
    firstProcess = false;

    ImGui::Begin("BML runtime error smoke leaked window", ImGuiWindowFlags_AlwaysAutoResize);
    Async::Spawn(AsyncVoidFunc(BMLDetachedWorkShouldRun));
    throw("intentional script runtime error smoke");
  }
}
