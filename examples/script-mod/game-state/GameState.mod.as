[bml.mod id="example.game.state"
         name="Game State Example"
         version="1.0.0"
         author="BML+"
         description="Reads level state and the active ball"
         bml="0.4.0"]
class GameStateExample {
    void OnLoad(const BML::Context &in ctx) {
        ctx.Log().Info("Game state example loaded; enter a level");
        ctx.Events().OnStartLevel(BML::EventCallback(this.HandleStartLevel));
    }

    private void HandleStartLevel(const BML::Context &in ctx) {
        BML::Gameplay::View@ gameplay = ctx.Gameplay();
        if (gameplay is null || !gameplay.IsInLevel()) {
            ctx.Log().Warn("Start-level event arrived without an active level");
            return;
        }

        BML::Gameplay::LevelState level;
        int status = gameplay.ReadLevel(level);
        if (status != BML::ERROR_OK) {
            ctx.Log().Warn("Could not read level state; status=" + status);
            return;
        }

        CKObject@ ball = level.BorrowActiveBall();
        if (ball is null) {
            ctx.Log().Warn("Level " + level.Id + " has no active ball");
            return;
        }

        string name = ctx.Engine().GetName(ball);
        ctx.Log().Info("Level " + level.Id + " active ball: " + name);
        ctx.HUD().ShowMessage("Active ball: " + name);
    }
}
