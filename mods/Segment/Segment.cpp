#include "Segment.h"

#include "CommandSeg.h"

#include <cassert>

BML_DEFINE_MOD(Segment, {
    .Id = "Segment",
    .Name = "Segment",
    .Version = std::to_string(SEG_MAJOR_VER) + "." + std::to_string(SEG_MINOR_VER) + "." +
               std::to_string(SEG_PATCH_VER),
    .Author = "Swung0x48",
    .Description = "A mod to display your gameplay performance split into each segment.",
    .MinimumLoaderVersion = BML_VERSION,
})

Segment::Segment() = default;

void Segment::OnLoad(const BML::Context &ctx) {
    auto cfg = ctx.Config();
    (void)cfg.SetCategoryComment("GUI", "GUI Settings");
    font_scale_ = cfg.Float("GUI", "FontScale", 0.7f, "The font scale");
    show_settings_ = cfg.Bool("GUI", "ShowSettings", false, "Show settings in window");

    CommandSeg::Register(ctx, *this);

    m_RecordSavePath =
        ctx.Resources().Directory(BML::Directory::Config).ValueOr("") + "/SegmentRecords.json";
    load_sessions_from_file(ctx);

    auto events = ctx.Events();
    (void)events.OnConfigChanged([this](const BML::Mod::ConfigEvent &event) {
        if (event.Category == "GUI" && event.Key == "FontScale") {
            if (session_)
                session_->gui.set_font_scale(font_scale_.Get());
        } else if (event.Category == "GUI" && event.Key == "ShowSettings") {
            if (session_)
                session_->gui.set_settings_visible(show_settings_.Get());
        }
    });

    (void)events.OnLoadObject(
        [this](const BML::Context &c, const BML::Mod::LoadObjectEvent &event) {
            if (!event.IsMap)
                return;
            const std::string filename(event.Filename);
            const int current_level = get_current_level(c);
            const int sector_count = get_sector_count(c);

            if (sessions_.find(filename) == sessions_.end()) {
                if (!is_custom_map(filename))
                    sessions_[filename] = std::make_shared<session>(current_level, sector_count);
                else {
                    std::string mutablePath = filename;
                    CKPathSplitter splitter(mutablePath.data());
                    std::string name = std::string("\"") + splitter.GetName() + "\"";
                    sessions_[filename] = std::make_shared<session>(name, sector_count);
                }
            }

            session_ = sessions_[filename];
            session_->gui.set_cursor_visible(true);
            session_->gui.set_settings_visible(show_settings_.Get());
            session_->gui.set_font_scale(font_scale_.Get());
        });

    auto finishAttempt = [this](const BML::Context &c) {
        if (!session_)
            return;
        session_->gui.set_cursor_visible(false);
        session_->state.enable_counting(false);
        if (!cheat_enabled_once_)
            session_->state.update_target_figures();
        save_pico_to_file(c, serialize_sessions_to_pico());
        cheat_enabled_once_ = false;
    };

    (void)events.OnPreExitLevel(finishAttempt);
    (void)events.OnPreResetLevel(finishAttempt);
    (void)events.OnPreEndLevel([this](const BML::Context &c) {
        if (!session_)
            return;
        session_->state.enable_counting(false);
        session_->state.change_segment(get_current_sector(c) + 1);
        if (!cheat_enabled_once_)
            session_->state.update_target_figures();
        save_pico_to_file(c, serialize_sessions_to_pico());
        cheat_enabled_once_ = false;
    });

    (void)events.OnGameOver([this] {
        if (session_)
            session_->state.enable_counting(false);
    });
    (void)events.OnCounterActive([this] {
        if (session_)
            session_->state.enable_counting(true);
    });
    (void)events.OnCounterInactive([this] {
        if (session_)
            session_->state.enable_counting(false);
    });
    (void)events.OnPauseLevel([this] {
        if (session_)
            session_->state.enable_counting(false);
    });
    (void)events.OnUnpauseLevel([this] {
        if (session_)
            session_->state.enable_counting(true);
    });
    (void)events.OnStartLevel([this](const BML::Context &c) {
        cheat_enabled_once_ = c.Gameplay().CheatEnabled().ValueOr(false);
        if (session_) {
            session_->state.reset();
            session_->gui.set_cursor_visible(true);
        }
    });
    (void)events.OnPostCheckpointReached([this](const BML::Context &c) {
        if (session_)
            session_->state.change_segment(get_current_sector(c));
    });
    (void)events.OnCheatChanged(
        [this](const BML::Context &c, const BML::Mod::CheatEvent &event) {
            if (event.Enabled) {
                cheat_enabled_once_ = true;
                c.HUD().ShowMessage("Cheat mode enabled. Segment will stop recording.");
                c.HUD().ShowMessage("Disable cheat mode to restore.");
            } else {
                c.HUD().ShowMessage("Cheat mode disabled. Segment will now start recording.");
            }
        });
    (void)events.OnUiDraw([this](const BML::Context &c, BML::Bui::Frame &frame) {
        if (!c.Gameplay().IsIngame() || !session_)
            return;
        session_->gui.update(frame);
    });
}

void Segment::OnProcess(const BML::Context &ctx) {
    if (!ctx.Gameplay().IsIngame() || !session_)
        return;

    auto engine = BML::Engine::BorrowContext(ctx);
    if (!engine)
        return;
    const float delta = engine.Value()->GetTimeManager()->GetLastDeltaTime();
    session_->state.update(delta / 1000.0f);
}

picojson::value Segment::serialize_sessions_to_pico(serialize_from_t serialize_from) const {
    picojson::array records;
    for (const auto &[path, session] : sessions_) {
        picojson::object map_obj;

        picojson::object level_obj;
        picojson::array arr;
        const auto &state = session->state;
        switch (serialize_from) {
        case serialize_from_t::Target:
            for (size_t i = 0; i < state.size(); ++i) {
                arr.emplace_back(state.segment_target(i));
            }
            break;
        case serialize_from_t::Current:
            for (size_t i = 0; i < state.size(); ++i) {
                arr.emplace_back(state.segment(i));
            }
            break;
        default:
            assert(false);
        }

        level_obj.emplace("name", session->gui.current_level_name_);
        level_obj.emplace("segments", arr);
        map_obj.emplace(path, level_obj);

        records.emplace_back(map_obj);
    }
    picojson::value v(records);
    return v;
}

void Segment::save_pico_to_file(const BML::Context &ctx, const picojson::value &v) {
    if (!BML::File::WriteText(m_RecordSavePath, v.serialize()))
        ctx.Log().Error("Failed to save Segment records");
}

bool Segment::load_sessions_from_file(const BML::Context &ctx) {
    picojson::value v;
    auto res = BML::File::ReadText(m_RecordSavePath);
    if (!res)
        return false;
    std::istringstream fs(res.Value());
    fs >> v;
    std::string err = picojson::get_last_error();
    if (!err.empty()) {
        ctx.Log().Warn("Error loading sessions from file.");
        ctx.Log().Warn(err);

        sessions_.clear();
        return false;
    }

    if (!v.is<picojson::array>()) {
        ctx.Log().Error("Outermost array in illegal form.");

        sessions_.clear();
        return false;
    }
    picojson::array records = v.get<picojson::array>();

    for (const auto &record : records) {
        if (!record.is<picojson::object>()) {
            ctx.Log().Error("Record object in illegal form.");

            sessions_.clear();
            return false;
        }
        picojson::object map_obj = record.get<picojson::object>();

        for (picojson::value::object::const_iterator i = map_obj.begin(); i != map_obj.end(); ++i) {
            if (!i->second.is<picojson::object>()) {
                ctx.Log().Error("Level object in illegal form.");

                sessions_.clear();
                return false;
            }
            picojson::object obj = i->second.get<picojson::object>();

            if (!obj.contains("name") || !obj["name"].is<std::string>()) {
                ctx.Log().Error("Level object does not have 'name' field.");

                sessions_.clear();
                return false;
            }
            std::string name = obj["name"].get<std::string>();

            if (!obj.contains("segments") || !obj["segments"].is<picojson::array>()) {
                ctx.Log().Error("Level object does not have 'segments' field.");

                sessions_.clear();
                return false;
            }
            const auto &arr = obj["segments"].get<picojson::array>();

            sessions_[i->first] = std::make_shared<session>(name, arr.size());
            auto &state = sessions_[i->first]->state;
            for (size_t j = 0; j < state.size(); ++j) {
                state.segment_target(j) = static_cast<float>(arr[j].get<double>());
            }
        }
    }

    return true;
}
