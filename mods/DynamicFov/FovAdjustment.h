#pragma once

#include <algorithm>
#include <cmath>

class FovAdjustment {
public:
    bool Update(int width, int height, float distance, float delta, float current, bool active, float &result) {
        if (width <= 0 || height <= 0)
            return false;
        m_Baseline = 0.75f * width / height;
        result = m_Baseline;
        if (active && delta > 0 && std::isfinite(delta) && std::isfinite(distance) && std::isfinite(current)) {
            const float speed = distance / delta * 6;
            const float target = (std::min)((0.75f + speed) * width / height, 1.57079633f);
            result = (target - current) * (std::min)(delta, 20.0f) / 1000 + current;
        }
        m_Applied = result;
        m_Adjusted = true;
        return true;
    }

    bool Restore(float current, float &result) {
        // Respect subsequent writes from another camera controller.
        const bool owned = m_Adjusted && current == m_Applied;
        m_Adjusted = false;
        if (owned)
            result = m_Baseline;
        return owned;
    }

private:
    bool m_Adjusted = false;
    float m_Baseline = 0;
    float m_Applied = 0;
};
