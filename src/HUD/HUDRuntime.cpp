#include "HUD/HUDRuntime.h"

#include <algorithm>
#include <cstring>

#include "Loader/ModContext.h"
#include "Config/Config.h"
#include "BML/Version.h"
#include "BML/Guids/TT_Toolbox_RT.h"

std::unordered_map<CKContext *, HUDRuntime *> HUDRuntime::s_GameplayTimerOwners;

int HUDRuntime::BitIndexForElement(int elementBit) noexcept {
    switch (elementBit) {
    case HUD_TITLE: return 0;
    case HUD_FPS: return 1;
    case HUD_SR: return 2;
    default: return -1;
    }
}

const HUDRuntime::Setting *HUDRuntime::GetSettings(size_t &count) {
    static const Setting settings[] = {
        {"ShowTitle", &HUDRuntime::m_ShowTitle,
         [](HUDRuntime &hud, Property *) { hud.RefreshEffectiveVisibility(); },
         OnChange, false},
        {"ShowFPS", &HUDRuntime::m_ShowFPS,
         [](HUDRuntime &hud, Property *) { hud.RefreshEffectiveVisibility(); },
         OnChange, false},
        {"ShowSRTimer", &HUDRuntime::m_ShowSRTimer,
         [](HUDRuntime &hud, Property *) { hud.RefreshEffectiveVisibility(); },
         OnChange | OnLevelInit, false},
        {"FPSUpdateFrequency", &HUDRuntime::m_FPSUpdateFrequency,
         [](HUDRuntime &hud, Property *property) {
             hud.SetFPSUpdateFrequency(static_cast<uint32_t>(std::max(1, property->GetInteger())));
         },
         Startup | OnChange, false},
    };
    static_assert(sizeof(settings) / sizeof(settings[0]) == 4,
                  "Every built-in HUD config property must have one settings-table entry");

    count = sizeof(settings) / sizeof(settings[0]);
    return settings;
}

void HUDRuntime::InitConfig(Config &config) {
    size_t count = 0;
    const Setting *settings = GetSettings(count);
    for (size_t i = 0; i < count; ++i) {
        this->*settings[i].property = config.GetProperty("HUD", settings[i].key);
    }

    config.SetCategoryComment("HUD", "HUD Settings");

    m_ShowTitle->SetComment("Show BML Title at top");
    m_ShowTitle->SetDefaultBoolean(true);

    m_ShowFPS->SetComment("Show FPS at top-left corner");
    m_ShowFPS->SetDefaultBoolean(false);

    m_ShowSRTimer->SetComment("Show SR Timer above Time Score");
    m_ShowSRTimer->SetDefaultBoolean(false);

    m_FPSUpdateFrequency->SetComment(
        "Rendered frames between FPS updates. Also refreshes after 250 ms when a frame is rendered.");
    m_FPSUpdateFrequency->SetDefaultInteger(30);
}

void HUDRuntime::ApplyConfig() {
    ApplySettings(Startup);
    RefreshEffectiveVisibility();
}

bool HUDRuntime::OnModifyConfig(const char *category, const char *key, Property *property) {
    if (!property || std::strcmp(category ? category : "", "HUD") != 0) {
        return false;
    }

    size_t count = 0;
    const Setting *settings = GetSettings(count);
    for (size_t i = 0; i < count; ++i) {
        const Setting &setting = settings[i];
        if ((setting.when & OnChange) == 0 || this->*setting.property != property) {
            continue;
        }
        if (std::strcmp(key ? key : "", setting.key) != 0) {
            continue;
        }

        ApplySetting(setting, property);
        return true;
    }

    return false;
}

void HUDRuntime::ApplySettings(ApplyWhen when) {
    size_t count = 0;
    const Setting *settings = GetSettings(count);
    for (size_t i = 0; i < count; ++i) {
        if ((settings[i].when & static_cast<unsigned>(when)) != 0) {
            ApplySetting(settings[i], this->*settings[i].property, when == OnLevelInit);
        }
    }
}

void HUDRuntime::ApplySetting(const Setting &setting, Property *property, bool levelStarting) {
    if (!setting.apply || !property) {
        return;
    }
    if (setting.requiresIngame && !levelStarting && (!m_BML || !m_BML->IsIngame())) {
        return;
    }

    setting.apply(*this, property);
}

void HUDRuntime::OnLoad(ModContext &bml) {
    m_BML = &bml;
    m_LastCheatState = false;
    m_InLevel = bml.IsIngame();
    ClearAllOverrides();

    auto title = m_Window.AddText("title", "BML Plus " BML_VERSION, AnchorPoint::TopCenter);
    title->SetScale(1.2f);
    m_TitleElement = title;

    m_FPSCounter.Reset();
    m_FPSElement = m_Window.AddText("fps", m_FPSCounter.GetFormattedFps(), AnchorPoint::TopLeft);

    auto sr = m_Window.AddVStack("sr", AnchorPoint::BottomLeft);
    sr->SetOffsetNormalized(0.03f, -0.155f);
    sr->SetVisible(false);
    sr->AddChildNamed("label", "SR Timer");
    sr->AddChildNamed("value", "  00:00:00.000");
    m_SRElement = sr;

    m_CheatElement = m_Window.AddText(
        "cheat", "\x1b[38;2;255;200;60mCheat Mode Enabled\x1b[0m", AnchorPoint::BottomCenter);
    m_CheatElement->SetOffsetNormalized(0.0f, -0.12f);
    m_CheatElement->SetVisible(false);

    RefreshEffectiveVisibility();
    UpdateTimerDisplay();
}

void HUDRuntime::OnUnload() {
    UnbindGameplayTimer();
    ClearAllOverrides();
    m_InLevel = false;
    m_TitleElement = nullptr;
    m_FPSElement = nullptr;
    m_SRElement = nullptr;
    m_CheatElement = nullptr;
    m_BML = nullptr;
}

void HUDRuntime::OnLoadScript(CKBehavior &script) {
    if (!m_BML || !script.GetName() || std::strcmp(script.GetName(), "Gameplay_Energy") != 0)
        return;
    auto *ckContext = m_BML->GetCKContext();
    for (int index = 0; index < script.GetSubBehaviorCount(); ++index) {
        CKBehavior *timer = script.GetSubBehavior(index);
        if (!timer || timer->GetPrototypeGuid() != TT_TOOLBOX_RT_TT_TIMER)
            continue;
        CKBEHAVIORFCT function = timer->GetFunction();
        if (!function || function == &ExecuteGameplayTimer)
            return;
        UnbindGameplayTimer();
        if (!s_GameplayTimerOwners.try_emplace(ckContext, this).second)
            return;
        m_GameplayTimer = m_BML->ObjectRefs().Issue(timer);
        m_GameplayTimerFunction = function;
        timer->SetFunction(&ExecuteGameplayTimer);
        return;
    }
}

CKBehavior *HUDRuntime::GetGameplayTimer() const {
    auto *timer = m_BML ? CKBehavior::Cast(m_BML->ObjectRefs().Resolve(m_GameplayTimer)) : nullptr;
    return timer && timer->GetFunction() == &ExecuteGameplayTimer ? timer : nullptr;
}

void HUDRuntime::UnbindGameplayTimer() {
    if (auto *timer = GetGameplayTimer())
        timer->SetFunction(m_GameplayTimerFunction);
    if (m_GameplayTimerFunction && m_BML)
        s_GameplayTimerOwners.erase(m_BML->GetCKContext());
    m_GameplayTimer = {};
    m_GameplayTimerFunction = nullptr;
}

int HUDRuntime::ExecuteGameplayTimer(const CKBehaviorContext &context) {
    const auto owner = s_GameplayTimerOwners.find(context.Context);
    HUDRuntime *hud = owner != s_GameplayTimerOwners.end() ? owner->second : nullptr;
    if (!hud || hud->GetGameplayTimer() != context.Behavior) {
        auto *prototype = context.Behavior->GetPrototype();
        CKBEHAVIORFCT function = prototype ? prototype->GetFunction() : nullptr;
        return function && function != &ExecuteGameplayTimer ? function(context) : CKBR_OK;
    }

    // Observe the inputs before TT_Timer consumes them. Running on this node
    // also preserves the order if the graph invokes it twice in one CK tick.
    unsigned inputs = 0;
    for (int index = 0; index < 4; ++index) {
        if (context.Behavior->IsInputActive(index))
            inputs |= 1u << index;
    }
    const int result = hud->m_GameplayTimerFunction(context);
    hud->UpdateGameplayTimer(inputs, context.DeltaTime);
    return result;
}

void HUDRuntime::OnTick(uint32_t gameTick, float gameDeltaMilliseconds) {
    if (!GetGameplayTimer() || m_SRTimer.UsesManualClock())
        m_SRTimer.Update(gameTick, gameDeltaMilliseconds);

    UpdateCheatState(m_BML && m_BML->IsCheatEnabled());
    UpdateFPSDisplay();
    UpdateTimerDisplay();
}

void HUDRuntime::OnUiDraw() {
    m_Window.OnProcess();
    m_Window.Render();
}

void HUDRuntime::OnRenderFrame() {
    m_FPSCounter.RecordFrame(FpsCounter::Clock::now());
}

void HUDRuntime::OnMenuStart() {
    RefreshEffectiveVisibility();
}

void HUDRuntime::OnLevelStart() {
    if (!GetGameplayTimer())
        ResetSRTimer();
    m_InLevel = true;
    ApplySettings(OnLevelInit);
    RefreshEffectiveVisibility();
}

void HUDRuntime::OnLevelExit() {
    m_InLevel = false;
    RefreshEffectiveVisibility();
}

int HUDRuntime::GetConfiguredMode() const {
    int mode = 0;
    if (m_ShowTitle && m_ShowTitle->GetBoolean()) mode |= HUD_TITLE;
    if (m_ShowFPS && m_ShowFPS->GetBoolean()) mode |= HUD_FPS;
    if (m_ShowSRTimer && m_ShowSRTimer->GetBoolean()) mode |= HUD_SR;
    return mode;
}

bool HUDRuntime::ResolveEffectiveBit(int elementBit) const noexcept {
    const int idx = BitIndexForElement(elementBit);
    if (idx >= 0 && !m_Overrides[static_cast<size_t>(idx)].empty())
        return m_Overrides[static_cast<size_t>(idx)].back().Visible;

    switch (elementBit) {
    case HUD_TITLE:
        return m_ShowTitle && m_ShowTitle->GetBoolean();
    case HUD_FPS:
        return m_ShowFPS && m_ShowFPS->GetBoolean();
    case HUD_SR:
        return m_InLevel && m_ShowSRTimer && m_ShowSRTimer->GetBoolean();
    default:
        return false;
    }
}

int HUDRuntime::GetEffectiveMode() const {
    int mode = 0;
    if (ResolveEffectiveBit(HUD_TITLE)) mode |= HUD_TITLE;
    if (ResolveEffectiveBit(HUD_FPS)) mode |= HUD_FPS;
    if (ResolveEffectiveBit(HUD_SR)) mode |= HUD_SR;
    return mode;
}

void HUDRuntime::SetMode(int mode) {
    if (m_ShowTitle)
        m_ShowTitle->SetBoolean((mode & HUD_TITLE) != 0);
    if (m_ShowFPS)
        m_ShowFPS->SetBoolean((mode & HUD_FPS) != 0);
    if (m_ShowSRTimer)
        m_ShowSRTimer->SetBoolean((mode & HUD_SR) != 0);
    RefreshEffectiveVisibility();
}

bool HUDRuntime::SetElementOverride(std::string_view ownerId, int elementBit, bool visible) {
    const int idx = BitIndexForElement(elementBit);
    if (idx < 0 || ownerId.empty())
        return false;

    auto &stack = m_Overrides[static_cast<size_t>(idx)];
    stack.erase(std::remove_if(stack.begin(), stack.end(),
                               [&](const VisibilityOverride &entry) {
                                   return entry.OwnerId == ownerId;
                               }),
                stack.end());
    stack.push_back(VisibilityOverride{std::string(ownerId), visible, ++m_NextOverrideSeq});
    RefreshEffectiveVisibility();
    return true;
}

bool HUDRuntime::ClearElementOverride(std::string_view ownerId, int elementBit) {
    const int idx = BitIndexForElement(elementBit);
    if (idx < 0 || ownerId.empty())
        return false;

    auto &stack = m_Overrides[static_cast<size_t>(idx)];
    const auto prevSize = stack.size();
    stack.erase(std::remove_if(stack.begin(), stack.end(),
                               [&](const VisibilityOverride &entry) {
                                   return entry.OwnerId == ownerId;
                               }),
                stack.end());
    if (stack.size() != prevSize)
        RefreshEffectiveVisibility();
    return true;
}

void HUDRuntime::ClearOwnerOverrides(std::string_view ownerId) {
    if (ownerId.empty())
        return;

    bool changed = false;
    for (auto &stack : m_Overrides) {
        const auto prevSize = stack.size();
        stack.erase(std::remove_if(stack.begin(), stack.end(),
                                   [&](const VisibilityOverride &entry) {
                                       return entry.OwnerId == ownerId;
                                   }),
                    stack.end());
        if (stack.size() != prevSize)
            changed = true;
    }
    if (changed)
        RefreshEffectiveVisibility();
}

void HUDRuntime::ClearAllOverrides() {
    bool hadOverrides = false;
    for (auto &stack : m_Overrides) {
        if (!stack.empty()) {
            stack.clear();
            hadOverrides = true;
        }
    }
    if (hadOverrides)
        RefreshEffectiveVisibility();
}

void HUDRuntime::RefreshEffectiveVisibility() {
    const bool showTitle = ResolveEffectiveBit(HUD_TITLE);
    const bool showFps = ResolveEffectiveBit(HUD_FPS);
    const bool showSr = ResolveEffectiveBit(HUD_SR);

    if (m_TitleElement)
        m_TitleElement->SetVisible(showTitle);
    if (m_FPSElement) {
        m_FPSElement->SetVisible(showFps);
        if (showFps)
            UpdateFPSDisplay();
    }
    if (m_SRElement) {
        m_SRElement->SetVisible(showSr);
        if (showSr)
            UpdateSRTimerDisplay();
    }
}

void HUDRuntime::OnGameplayClockActivity(bool active) {
    if (!GetGameplayTimer()) {
        if (active)
            StartSRTimer();
        else
            PauseSRTimer();
    }
}

void HUDRuntime::StartSRTimer() {
    auto *manager = m_BML ? m_BML->GetTimeManager() : nullptr;
    if (!manager)
        return;
    m_SRTimer.Start(manager->GetMainTickCount());
    UpdateSRTimerFade();
}

void HUDRuntime::PauseSRTimer() {
    m_SRTimer.Pause();
    UpdateSRTimerFade();
}

void HUDRuntime::UpdateGameplayTimer(unsigned inputs, float deltaTimeMs) {
    m_SRTimer.UpdateGameplay(inputs, deltaTimeMs);
    if (inputs != 0)
        UpdateSRTimerFade();
}

void HUDRuntime::UpdateSRTimerFade() {
    if (auto container = HUDCast<HUDContainer>(m_SRElement)) {
        if (container->IsFadeEnabled())
            container->SetFadeTarget(m_SRTimer.IsRunning() ? 1.0f : 0.5f);
    }
}

void HUDRuntime::ResetSRTimer() {
    m_SRTimer.Reset();
}

float HUDRuntime::GetSRTime() const {
    return m_SRTimer.GetTime();
}

void HUDRuntime::SetFPSUpdateFrequency(uint32_t frames) {
    const uint32_t normalized = frames > 0 ? frames : 1;
    if (m_FPSCounter.GetUpdateFrequency() != normalized) {
        m_FPSCounter.SetUpdateFrequency(normalized);
    }
}

void HUDRuntime::UpdateFPSDisplay() {
    if (!m_FPSElement || !m_FPSElement->IsVisible() || !m_FPSCounter.IsDirty())
        return;
    if (auto textElement = HUDCast<HUDText>(m_FPSElement)) {
        textElement->SetText(m_FPSCounter.GetFormattedFps());
        m_FPSCounter.ClearDirty();
    }
}

void HUDRuntime::UpdateTimerDisplay() {
    if (m_SRElement && m_SRElement->IsVisible() && m_SRTimer.IsDirty())
        UpdateSRTimerDisplay();
}

void HUDRuntime::UpdateSRTimerDisplay() {
    if (auto container = HUDCast<HUDContainer>(m_SRElement)) {
        if (auto text = HUDCast<HUDText>(container->FindChild("value")))
            text->SetText(m_SRTimer.GetFormattedTime());
    }
}

void HUDRuntime::UpdateCheatState(bool cheatEnabled) {
    if (cheatEnabled == m_LastCheatState) {
        return;
    }

    m_LastCheatState = cheatEnabled;
    if (m_CheatElement) {
        m_CheatElement->SetVisible(cheatEnabled);
    }
}
