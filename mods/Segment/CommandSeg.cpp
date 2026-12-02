#include "CommandSeg.h"
#include "Segment.h"

namespace CommandSeg {

void Register(const BML::Context &ctx, Segment &segment) {
    (void)ctx.Commands()
        .Register(
            {.Name = "segment", .Alias = "seg", .Description = "Command for segment."},
            [&segment](const BML::Command::Call &call) {
                if (!call.Context().Gameplay().IsIngame() || call.Args().empty())
                    return;
                const auto sub = call.Arg(0);
                if (sub == "clear") {
                    segment.ClearHistory();
                } else if (sub == "show") {
                    segment.Show();
                } else if (sub == "hide") {
                    segment.Hide();
                }
            },
            [](const BML::Command::CompleteContext &complete) {
                if (complete.Args().size() == 1)
                    (void)complete.AddCandidate("clear");
            })
        .Value();
}

} // namespace CommandSeg
