#pragma once

#include <BML/Engine.hpp>
#include <BML/Mod.hpp>

#include <map>
#include <string>

class MapScripts final : public BML::Mod::Instance {
public:
    void OnLoad(const BML::Context &ctx) override;

private:
    std::map<std::string, BML::Engine::ObjectRef<CKBehavior>> m_MapScripts;
};
