#pragma once

#include <BML/Mod.hpp>

class BMLModuls final : public BML::Mod::Instance {
public:
    void OnLoad(const BML::Context &ctx) override;
};
