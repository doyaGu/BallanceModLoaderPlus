#pragma once

#include <BML/Engine.hpp>
#include <BML/Mod.hpp>

#include <cstdio>
#include <fstream>
#include <memory>
#include <sstream>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "PerLevelSegmentState.h"
#include "SegmentGui.h"

#include "picojson.h"

constexpr int SEG_MAJOR_VER = 2;
constexpr int SEG_MINOR_VER = 1;
constexpr int SEG_PATCH_VER = 6;

class Segment final : public BML::Mod::Instance {
public:
    Segment();

    void OnLoad(const BML::Context &ctx) override;
    void OnProcess(const BML::Context &ctx) override;
    void OnGUI(const BML::Context &ctx, BML::Bui::Frame &frame) override;

    void ClearHistory() const {
        if (session_)
            session_->state.clear_history();
    }

    void Show() const {
        if (session_)
            session_->gui.set_visible(true);
    }

    void Hide() const {
        if (session_)
            session_->gui.set_visible(false);
    }

private:
    friend struct SegmentTestAccess;

    std::string m_RecordSavePath;

    struct session {
        session(const int current_level, const int sector_count)
            : state(sector_count), gui(state, current_level) {}

        session(const std::string_view current_level_name, const int sector_count)
            : state(sector_count), gui(state, current_level_name) {}

        PerLevelSegmentState state;
        SegmentGui gui;
    };

    std::unordered_map<std::string, std::shared_ptr<session>> sessions_;
    std::shared_ptr<session> session_;
    bool cheat_enabled_once_ = false;

    BML::Config::Float font_scale_;
    BML::Config::Bool show_settings_;

    enum class serialize_from_t { Current, Target };

    picojson::value
    serialize_sessions_to_pico(serialize_from_t serialize_from = serialize_from_t::Target) const;

    void save_pico_to_file(const BML::Context &ctx, const picojson::value &v);

    bool load_sessions_from_file(const BML::Context &ctx);

    static bool is_custom_map(const std::string_view filename) {
        return filename.substr(0, 11) != "3D Entities";
    }

    static int get_current_level(const BML::Context &ctx) {
        int ret = 0;
        if (auto *arr = BML::Engine::TryFind<CKDataArray>(ctx, "CurrentLevel"))
            arr->GetElementValue(0, 0, &ret);
        return ret;
    }

    static int get_current_sector(const BML::Context &ctx) {
        int next_sector = 0;
        CKDataArray *array = BML::Engine::TryFind<CKDataArray>(ctx, "IngameParameter");
        if (!array)
            return -1;
        array->GetElementValue(0, 1, &next_sector);
        return next_sector - 1;
    }

    static int get_sector_count(const BML::Context &ctx) {
        std::string name;

        int sector_count = 0;
        for (int i = 1; i <= 9; i++) {
            if (i == 9)
                name = "Sector_9";
            else {
                char buf[32];
                std::snprintf(buf, sizeof(buf), "Sector_%02d", i);
                name = buf;
            }

            if (BML::Engine::TryFind<CKGroup>(ctx, name) == nullptr)
                break;

            sector_count = i;
        }
        return sector_count;
    }
};
