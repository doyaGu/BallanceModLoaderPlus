#include "DebugCommands.h"
#include "DebugUtilities.h"

#include <BML/Engine.hpp>
#include <BML/ScriptHelper.h>

#include <algorithm>
#include <cfloat>
#include <climits>
#include <cstdlib>
#include <string>

namespace {
int ParseInteger(std::string_view v, int minimum = INT_MIN, int maximum = INT_MAX) {
    const std::string text(v);
    return std::clamp(std::atoi(text.c_str()), minimum, maximum);
}

float ParseFloat(std::string_view v, float minimum = -FLT_MAX, float maximum = FLT_MAX) {
    const std::string text(v);
    return std::clamp(static_cast<float>(std::atof(text.c_str())), minimum, maximum);
}
} // namespace

namespace DebugCommands {

void Register(const BML::Context &ctx, DebugUtilities &mod) {
    auto commands = ctx.Commands();

    (void)commands
        .Register(
            {.Name = "score", .Description = "Manage Ingame Score.", .Cheat = true},
            [](const BML::Command::Call &call) {
                const auto &c = call.Context();
                if (!c.Gameplay().IsIngame() || call.Args().size() < 2)
                    return;
                const int num = ParseInteger(call.Arg(1), 0);
                if (auto *energy = BML::Engine::TryFind<CKDataArray>(c, "Energy")) {
                    int score = 0;
                    energy->GetElementValue(0, 0, &score);
                    const auto op = call.Arg(0);
                    if (op == "add")
                        score += num;
                    else if (op == "sub")
                        score = (std::max)(0, score - num);
                    else if (op == "set")
                        score = num;
                    energy->SetElementValue(0, 0, &score);
                    c.HUD().ShowMessage("Ingame Score Changed to " + std::to_string(score));
                }
            },
            [](const BML::Command::CompleteContext &complete) {
                if (complete.Args().size() == 1) {
                    for (const char *op : {"add", "sub", "set"})
                        (void)complete.AddCandidate(op);
                }
            })
        .Value();

    (void)commands
        .Register({.Name = "kill", .Description = "Suicide."},
                  [&mod](const BML::Command::Call &call) {
                      if (!mod.IsInLevel())
                          return;
                      const auto &c = call.Context();
                      auto *ingame = BML::Engine::TryFind<CKBehavior>(c, "Gameplay_Ingame");
                      auto *ballMgr =
                          ingame ? ScriptHelper::FindFirstBB(ingame, "BallManager") : nullptr;
                      if (auto *deactivateBall =
                              ballMgr ? ScriptHelper::FindFirstBB(ballMgr, "Deactivate Ball")
                                      : nullptr) {
                          deactivateBall->ActivateInput(0);
                          deactivateBall->Activate();
                          c.HUD().ShowMessage("Killed Ball");
                      }
                  })
        .Value();

    (void)commands
        .Register({.Name = "spawn",
                   .Description = "Set Ball Spawn Point to Current Position.",
                   .Cheat = true},
                  [](const BML::Command::Call &call) {
                      const auto &c = call.Context();
                      auto *currentLevel = BML::Engine::TryFind<CKDataArray>(c, "CurrentLevel");
                      if (!c.Gameplay().IsIngame() || !currentLevel)
                          return;
                      CK3dEntity *camRef = BML::Engine::TryFind<CK3dEntity>(c, "Cam_OrientRef");
                      if (!camRef)
                          return;
                      VxMatrix mat = camRef->GetWorldMatrix();
                      for (int i = 0; i < 3; i++) {
                          std::swap(mat[0][i], mat[2][i]);
                          mat[0][i] = -mat[0][i];
                      }
                      currentLevel->SetElementValue(0, 3, &mat);
                      c.HUD().ShowMessage("Set Spawn Point to (" + std::to_string(mat[3][0]) +
                                          ", " + std::to_string(mat[3][1]) + ", " +
                                          std::to_string(mat[3][2]) + ")");
                  })
        .Value();

    (void)commands
        .Register({.Name = "win", .Description = "Finish this Level.", .Cheat = true},
                  [](const BML::Command::Call &call) {
                      const auto &c = call.Context();
                      if (!c.Gameplay().IsPlaying())
                          return;
                      CKMessageManager *mm =
                          BML::Engine::BorrowContext(c).Value()->GetMessageManager();
                      CKMessageType levelWin = mm->AddMessageType("Level_Finish");
                      mm->SendMessageSingle(levelWin, BML::Engine::TryFind<CKGroup>(c, "All_Gameplay"));
                      c.HUD().ShowMessage("Level Finished");
                  })
        .Value();

    (void)commands
        .Register({.Name = "sector",
                   .Description = "Start playing specified sector.",
                   .Cheat = true},
                  [&mod](const BML::Command::Call &call) {
                      if (call.Args().size() == 1) {
                          const auto &c = call.Context();
                          int sector = ParseInteger(call.Arg(0), 1, mod.GetSectorCount(c) + 1);
                          mod.SetSector(c, sector);
                      }
                  })
        .Value();

    (void)commands
        .Register({.Name = "speed", .Description = "Change Realtime Ball Speed.", .Cheat = true},
                  [&mod](const BML::Command::Call &call) {
                      if (!call.Args().empty()) {
                          float times = ParseFloat(call.Arg(0), 0, 1000);
                          mod.ChangeBallSpeed(call.Context(), times);
                      }
                  })
        .Value();
}

} // namespace DebugCommands
