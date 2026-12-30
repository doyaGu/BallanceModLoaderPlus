#pragma once

#include "BML/Result.hpp"

namespace CustomMap {

// These four writes belong to one map dispatch. A rejected step has not
// changed its destination. A failed restore must not skip the earlier writes.
class LevelWrites {
public:
    enum Field { File, CurrentLevel, Row, Custom, Count };

    template <class Write>
    BML::Result<void> Stage(Write write) {
        if (m_Completed)
            return BML::Result<void>::Failure(BML_ERROR_BUSY);
        for (; m_Completed < Count; ++m_Completed) {
            auto result = write(static_cast<Field>(m_Completed));
            if (!result)
                return result;
        }
        return BML::Result<void>::Success();
    }

    template <class Restore>
    BML::Result<void> Rollback(Restore restore) {
        auto result = BML::Result<void>::Success();
        while (m_Completed) {
            auto field = static_cast<Field>(--m_Completed);
            try {
                auto restored = restore(field);
                if (!restored && result)
                    result = std::move(restored);
            } catch (...) {
                if (result)
                    result = BML::Result<void>::Failure(BML_ERROR_FAIL);
            }
        }
        return result;
    }

private:
    int m_Completed = 0;
};

} // namespace CustomMap
