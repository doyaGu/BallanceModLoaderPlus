#ifndef BML_SRTIMER_H
#define BML_SRTIMER_H

#include <cstdint>

class SRTimer {
public:
    SRTimer() = default;
    ~SRTimer() = default;

    void ClearElapsed();
    void Reset();
    void Start();
    void Pause();

    void Update(float deltaTime);

    float GetTime() const;
    const char *GetFormattedTime() const;

    bool IsRunning() const;
    // Only formatting clears this flag, so hidden HUD frames keep pending changes.
    bool IsDirty() const { return m_Dirty; }

private:
    // Accumulate milliseconds in double to limit frame-rate-dependent drift.
    double m_Time = 0.0;
    bool m_Running = false;
    mutable char m_FormattedTime[32] = {};
    mutable bool m_Dirty = true;

    void UpdateFormattedTime() const;
};

#endif // BML_SRTIMER_H
