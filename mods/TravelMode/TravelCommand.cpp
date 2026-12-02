#include "TravelCommand.h"
#include "TravelMode.h"

#include <BML/Engine.hpp>

namespace TravelCommand {

void Register(const BML::Context &ctx, TravelMode &mod) {
    (void)ctx.Commands()
        .Register({.Name = "travel", .Description = "Switch to First-Person Camera."},
                  [&mod](const BML::Command::Call &call) {
                      const auto &context = call.Context();
                      if (!context.Gameplay().IsPlaying())
                          return;
                      auto *hudSprites = BML::Engine::TryFind<CKGroup>(context, "HUD_sprites");
                      auto *lifeBalls = BML::Engine::TryFind<CKGroup>(context, "LifeBalls");
                      if (mod.IsInTravelCam(context)) {
                          mod.ExitTravelCam(context);
                          context.HUD().ShowMessage("Exit Travel Camera");
                          if (hudSprites)
                              hudSprites->Show();
                          if (lifeBalls)
                              lifeBalls->Show();
                      } else {
                          mod.EnterTravelCam(context);
                          context.HUD().ShowMessage("Enter Travel Camera");
                          if (hudSprites)
                              hudSprites->Show(CKHIDE);
                          if (lifeBalls)
                              lifeBalls->Show(CKHIDE);
                      }
                  })
        .Value();
}

} // namespace TravelCommand
