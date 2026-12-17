#include "HUD/SRTimer.h"

#include <cstdio>

void SRTimer::ClearElapsed() {
    m_Time = 0.0;
    m_Dirty = true;
}

void SRTimer::Reset() {
    ClearElapsed();
    Pause();
}

void SRTimer::Start() {
    m_Running = true;
}

void SRTimer::Pause() {
    m_Running = false;
}

void SRTimer::Update(float deltaTimeMs) {
    if (m_Running) {
        m_Time += deltaTimeMs;
        m_Dirty = true;
    }
}

float SRTimer::GetTime() const {
    return static_cast<float>(m_Time);
}

bool SRTimer::IsRunning() const {
    return m_Running;
}

const char *SRTimer::GetFormattedTime() const {
    UpdateFormattedTime();
    return m_FormattedTime;
}

void SRTimer::UpdateFormattedTime() const {
    if (!m_Dirty) return;

    int64_t totalMs = static_cast<int64_t>(m_Time);

    int h = (int)(totalMs / 3600000);
    totalMs %= 3600000;
    int m = (int)(totalMs / 60000);
    totalMs %= 60000;
    int s = (int)(totalMs / 1000);
    int ms = (int)(totalMs % 1000);

    sprintf_s(m_FormattedTime, sizeof(m_FormattedTime), "  %02d:%02d:%02d.%03d", h, m, s, ms);
    m_Dirty = false;
}
