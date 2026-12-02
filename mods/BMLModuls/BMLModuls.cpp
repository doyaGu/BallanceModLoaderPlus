#include "BMLModuls.h"

BML_DEFINE_MOD(BMLModuls, {
    .Id = "BMLModuls",
    .Name = "BML Moduls",
    .Version = BML_VERSION,
    .Author = "Gamepiaynmo",
    .Description = "Add some new moduls to the game.",
    .MinimumLoaderVersion = BML_VERSION,
})

void BMLModuls::OnLoad(const BML::Context &ctx) {
    auto gameplay = ctx.Gameplay();
    gameplay.RegisterModule({"P_Rotboard_Wood"}).Value();
    gameplay.RegisterModule({"P_Rotboard_Wood_Inv"}).Value();
    gameplay.RegisterModule({"P_Dropboard_Wood"}).Value();

    gameplay.RegisterFloorType({"Phys_Floors_F0", 0.0f, 0.3f, 1.0f, "Floor", true}).Value();
    gameplay.RegisterFloorType({"Phys_Floors_E80", 0.7f, 24.0f, 1.0f, "Floor", true}).Value();
    gameplay.RegisterFloorType({"Phys_Floors_E400", 0.7f, 120.0f, 1.0f, "Floor", true}).Value();
}
