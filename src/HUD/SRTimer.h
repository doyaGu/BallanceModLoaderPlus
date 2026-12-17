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
    bool IsDirty() const { return m_Dirty; }
    void ClearDirty() { m_Dirty = false; }

private:
    // Accumulate milliseconds in double to limit frame-rate-dependent drift.
    double m_Time = 0.0;
    bool m_Running = false;
    mutable char m_FormattedTime[32] = {};
    mutable bool m_Dirty = true;

    void UpdateFormattedTime() const;
};

#endif // BML_SRTIMER_H
