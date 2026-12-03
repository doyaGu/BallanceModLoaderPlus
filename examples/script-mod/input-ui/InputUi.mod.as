[bml.mod id="example.input.ui"
         name="Input and UI Example"
         version="1.0.0"
         author="BML+"
         description="Toggles a small ImGui window with F9"
         bml="0.4.0"]
class InputUiExample {
    private bool visible = true;

    void OnLoad(const BML::Context &in ctx) {
        ctx.Log().Info("Input and UI example loaded");
        ctx.HUD().ShowMessage("Press F9 to toggle the example window.");
        ctx.Events().OnUiDraw(BML::UiDrawCallback(this.OnUiDraw));
    }

    void OnProcess(const BML::Context &in ctx) {
        if (ctx.Input().IsKeyPressed(BML::Key::F9))
            visible = !visible;
    }

    private void OnUiDraw(const BML::Context &in ctx, BML::UiFrame &inout frame) {
        if (!visible)
            return;

        ImGui::SetNextWindowPos(ImVec2(10.0f, 60.0f), ImGuiCond_Once);
        ImGui::SetNextWindowSize(ImVec2(300.0f, 0.0f), ImGuiCond_Once);
        if (ImGui::Begin("BML+ Input Example")) {
            ImGui::TextUnformatted("The script is running.");
            ImGui::TextUnformatted("Press F9 to hide this window.");
        }
        ImGui::End();
    }
}
