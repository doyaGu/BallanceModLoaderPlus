#include "CustomMaps/MapMenu.h"

#include "UI/BuiInternal.h"

#include <algorithm>
#include <cstddef>
#include <cstring>
#include <utility>

#include <oniguruma.h>

#include "Hooks/InputHook.h"
#include "Loader/ModContext.h"
#include "Logging/Logger.h"

#include "StringUtils.h"

namespace {
std::uint64_t CurrentHostTick() {
    if (ModContext *context = BML_GetModContext())
        return context->GetHostTickSequence();
    return ::ImGui::GetCurrentContext() ? static_cast<std::uint64_t>(::ImGui::GetFrameCount()) : 0;
}
} // namespace

MapMenu::MapMenu(MapMenuState::MapLoader loader)
    : m_State(std::move(loader)),
      m_Routes({}, [this]() { ReleaseInput(); }) {}

MapMenu::~MapMenu() {
    Shutdown();
}

void MapMenu::Init(const std::wstring &mapsDirectory, Logger &logger) {
    m_State.BindCatalog(mapsDirectory, logger);
    if (!m_Initialized) {
        if (!m_Routes.CreatePage<MapListPage>("Custom Maps", m_State)) {
            logger.Error("Failed to initialize the custom maps page");
            return;
        }
        m_Initialized = true;
    }

    m_Active = true;
}

bool MapMenu::Open(const std::string &id) {
    if (!m_Active || m_ShuttingDown)
        return false;
    if (m_Routes.IsOpen() || !m_PendingRoute.empty())
        return true;
    if (!m_Routes.HasPage(id))
        return false;

    BuiHost::BlockKeyboardInput(this);
    m_PendingRoute = id;
    // Record the host tick of the open request so the opening key is locked
    // during this draw tick and only drives menu navigation on the next tick.
    m_OpenRequestTick = CurrentHostTick();
    return true;
}

bool MapMenu::Close() {
    if (!m_PendingRoute.empty()) {
        m_PendingRoute.clear();
        m_OpenRequestTick = 0;
        ReleaseInput();
        return true;
    }
    return m_Routes.Close();
}

void MapMenu::Shutdown() {
    if (!m_Active || m_ShuttingDown)
        return;
    m_ShuttingDown = true;
    Close();
    m_State.ResetLoad();
    m_ShuttingDown = false;
    m_Active = false;
}

void MapMenu::SetMaxDepth(int depth) {
    if (m_State.SetMaxDepth(depth) && m_Active && m_Routes.IsOpen())
        m_State.RefreshMaps();
}

bool MapMenu::Render() {
    if (!m_PendingRoute.empty() && CurrentHostTick() > m_OpenRequestTick) {
        std::string route = std::move(m_PendingRoute);
        m_PendingRoute.clear();
        m_OpenRequestTick = 0;
        m_State.RefreshMaps();
        if (!m_Routes.Open(route)) {
            ReleaseInput();
            return false;
        }
    }

    if (m_State.TakeCloseRequest())
        return Close();
    if (m_State.IsLoading())
        return true;
    return m_Routes.Render();
}

void MapMenu::ReleaseInput() {
    if (m_ShuttingDown || m_State.TakeMapLoaded())
        BuiHost::UnblockKeyboardAfterRelease(this);
    else
        BuiHost::TransitionToScriptAndUnblock("Menu_Start", this);
}

void MapListPage::OnEnter(BuiHost::PageEnterReason) {
    m_FocusFirstEntry = true;
}

void MapListPage::SyncCatalog() {
    if (m_CatalogRevision == m_State.GetCatalogRevision())
        return;

    m_CatalogRevision = m_State.GetCatalogRevision();
    ClearSearch();
    m_Count = 0;
    m_Pagination.Reset();
    m_FocusFirstEntry = true;
}

BuiHost::PageAction MapListPage::OnFrame() {
    SyncCatalog();
    BuiHost::Title("Custom Maps", 0.07f);

    MapEntry *maps = m_State.GetCurrentMaps();
    if (!maps || maps->children.empty()) {
        m_Count = 0;
        m_Pagination.Update(0, 10);
    } else {
        ImGui::PushStyleColor(ImGuiCol_FrameBg, BuiHost::GetMenuColor());

        const ImVec2 &vpSize = ImGui::GetMainViewport()->Size;
        ImGui::SetCursorScreenPos(ImVec2(vpSize.x * 0.4f, vpSize.y * 0.18f));
        ImGui::SetNextItemWidth(vpSize.x * 0.2f);
        if (ImGui::Shortcut(ImGuiMod_Ctrl | ImGuiKey_F)) {
            ImGui::SetKeyboardFocusHere();
            m_FocusFirstEntry = false;
        }

        if (ImGui::InputText("##SearchBar", m_MapSearchBuf, IM_ARRAYSIZE(m_MapSearchBuf))) {
            OnSearchMaps();
        }

        ImGui::PopStyleColor();

        if (!IsSearching() && !maps->children.empty()) {
            try {
                std::sort(maps->children.begin(), maps->children.end(), [](const MapEntry *lhs, const MapEntry *rhs) {
                    if (!lhs || !rhs) return false;
                    return *lhs < *rhs;
                });
            } catch (...) {
                if (Logger *logger = m_State.GetLogger())
                    logger->Error("Failed to sort current directory entries");
            }
        }

        m_Count = IsSearching()
            ? static_cast<int>(m_MapSearchResult.size())
            : static_cast<int>(maps->children.size());
        m_Pagination.Update(m_Count, 10);
    }

    if (m_Count > 0) {
        bool v = true;
        const int n = m_Pagination.GetFirstItem();

        if (IsSearching()) {
            BuiHost::Entries([&](std::size_t index) {
                if (n + index >= m_MapSearchResult.size())
                    return false;
                if (m_FocusFirstEntry) {
                    ImGui::SetKeyboardFocusHere();
                    m_FocusFirstEntry = false;
                }
                return OnDrawEntry(m_MapSearchResult[n + index], &v);
            }, 0.4031f, 0.23f, 0.06f, 10);
        } else {
            MapEntry *currentMaps = m_State.GetCurrentMaps();
            if (currentMaps) {
                const auto &entries = currentMaps->children;
                BuiHost::Entries([&](std::size_t index) {
                    if (n + index >= entries.size())
                        return false;
                    if (m_FocusFirstEntry) {
                        ImGui::SetKeyboardFocusHere();
                        m_FocusFirstEntry = false;
                    }
                    return OnDrawEntry(entries[n + index], &v);
                }, 0.4031f, 0.23f, 0.06f, 10);
            }
        }
    }

    if (m_Pagination.CanPrevious() && BuiHost::NavLeft(0.36f, 0.4f)) {
        m_Pagination.Previous();
        m_FocusFirstEntry = true;
    }
    if (m_Pagination.CanNext() && BuiHost::NavRight(0.6238f, 0.4f)) {
        m_Pagination.Next();
        m_FocusFirstEntry = true;
    }

    if (BuiHost::NavBack()) {
        MapEntry *current = m_State.GetCurrentMaps();
        if (current && current->parent) {
            m_State.SetCurrentMaps(current->parent);
            m_Pagination.Reset();
            ClearSearch();
            m_FocusFirstEntry = true;
        } else {
            return BuiHost::PageAction::Back();
        }
    }

    return BuiHost::PageAction::None();
}

bool MapListPage::IsSearching() const {
    return m_MapSearchBuf[0] != '\0';
}

void MapListPage::ClearSearch() {
    std::memset(m_MapSearchBuf, 0, sizeof(m_MapSearchBuf));
    m_MapSearchResult.clear();
}

void MapListPage::OnSearchMaps() {
    m_Pagination.Reset();
    m_MapSearchResult.clear();

    if (!IsSearching())
        return;

    auto *pattern = (OnigUChar *) m_MapSearchBuf;
    regex_t *reg = nullptr;
    OnigErrorInfo einfo;

    try {
        int r = onig_new(&reg, pattern, pattern + strlen((char *) pattern),
                         ONIG_OPTION_DEFAULT, ONIG_ENCODING_UTF8, ONIG_SYNTAX_ASIS, &einfo);
        if (r != ONIG_NORMAL) {
            char s[ONIG_MAX_ERROR_MESSAGE_LEN];
            onig_error_code_to_str((UChar *) s, r, &einfo);
            if (Logger *logger = m_State.GetLogger())
                logger->Error("%s", s);
            return;
        }

        // Depth-first traversal starting at current maps to search across subfolders
        auto *root = m_State.GetCurrentMaps();
        if (!root) {
            onig_free(reg);
            return;
        }

        std::vector<MapEntry *> stack;
        stack.reserve(64);
        stack.push_back(root);

        while (!stack.empty()) {
            MapEntry *node = stack.back();
            stack.pop_back();

            for (MapEntry *child : node->children) {
                if (!child) continue;

                const auto &name = child->name;
                const auto *end = (const UChar *) (name.c_str() + name.size());
                const auto *start = (const UChar *) name.c_str();
                const auto *range = end;

                r = onig_search(reg, start, end, start, range, nullptr, ONIG_OPTION_NONE);
                if (r >= 0) {
                    m_MapSearchResult.push_back(child);
                } else if (r != ONIG_MISMATCH) {
                    char s[ONIG_MAX_ERROR_MESSAGE_LEN];
                    onig_error_code_to_str((UChar *) s, r);
                    if (Logger *logger = m_State.GetLogger())
                        logger->Error("%s", s);
                }

                if (child->type == MAP_ENTRY_DIR) {
                    stack.push_back(child);
                }
            }
        }
    } catch (...) {
        if (reg)
            onig_free(reg);
        throw;
    }

    if (reg)
        onig_free(reg);

    // Sort search results: directories first, then by name
    if (!m_MapSearchResult.empty()) {
        try {
            std::sort(m_MapSearchResult.begin(), m_MapSearchResult.end(), [](const MapEntry *a, const MapEntry *b) {
                if (a->type != b->type) return a->type < b->type; // MAP_ENTRY_DIR < MAP_ENTRY_FILE
                return utils::CompareLocaleStrings(a->name, b->name) < 0;
            });
        } catch (...) {
            if (Logger *logger = m_State.GetLogger())
                logger->Error("Failed to sort search results");
        }
    }
}

bool MapListPage::OnDrawEntry(MapEntry *entry, bool *v) {
    if (!entry) return false;

    ImGui::PushFont(nullptr, ImGui::GetStyle().FontSizeBase * 0.8f);

    if (entry->type == MAP_ENTRY_FILE) {
        if (BuiHost::LevelButton(entry->name.c_str(), v))
            (void) m_State.BeginLoad(entry->path);
    } else {
        ImGui::PushStyleColor(ImGuiCol_Text, IM_COL32(255, 165, 0, 255)); // Orange Color for directory

        if (BuiHost::LevelButton(entry->name.c_str(), v)) {
            m_State.SetCurrentMaps(entry);
            // When entering a folder from search or normal list, reset to first page and clear search
            m_Pagination.Reset();
            ClearSearch();
            m_FocusFirstEntry = true;
        }

        ImGui::PopStyleColor();
    }

    ImGui::PopFont();

    if (m_State.ShouldShowTooltip() && (ImGui::IsItemHovered() || ImGui::IsItemFocused())) {
        ImGui::SetTooltip("%s", entry->name.c_str());
    }

    return true;
}
