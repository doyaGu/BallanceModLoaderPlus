#pragma once

#include <BML/Context.hpp>
#include "LevelLifetime.h"

// Both teleport commands wait for the game's sector manager before moving the flame.
template<class Done>
void AfterSectorChange(IBML *bml, LevelLifetime &level, BML::Context owner, int sector,
                       CKBehavior *manager, CKDataArray *current, CKDataArray *points, Done done) {
    auto *ck = bml->GetCKContext();
    auto valid = level.Watch(owner, ck, manager, current, points);
    bml->AddTimerLoop(1ul, [=] {
        if (!valid())
            return false;
        if (manager->IsActive())
            return true;
        bml->AddTimer(2ul, [=] {
            if (!valid() || !ck->GetCurrentScene())
                return;
            auto activate = [&](int row) -> CK3dEntity * {
                CK_ID id = 0;
                if (row < 0 || row >= points->GetRowCount() || !points->GetElementValue(row, 1, &id))
                    return nullptr;
                auto *flame = static_cast<CK3dEntity *>(ck->GetObject(id));
                if (!flame || !flame->GetScript(0))
                    return nullptr;
                ck->GetCurrentScene()->Activate(flame->GetScript(0), true);
                return flame;
            };
            CKBOOL active = false;
            current->SetElementValue(0, 4, &active);
            activate(sector % 2);
            if (sector > points->GetRowCount()) {
                auto *mm = bml->GetMessageManager();
                mm->SendMessageSingle(mm->AddMessageType("last Checkpoint reached"),
                                      bml->GetGroupByName("All_Sound"));
                done();
                return;
            }
            auto *flame = activate(sector - 1);
            CheckedObject<CK3dEntity> ref(owner, flame);
            bml->AddTimer(2ul, [=] {
                if (!valid())
                    return;
                auto *target = ref.Get(owner, ck);
                VxMatrix matrix;
                CKBOOL enabled = true;
                current->SetElementValue(0, 4, &enabled);
                if (target && target->GetScript(0) && ck->GetCurrentScene() &&
                    points->GetElementValue(sector - 1, 0, &matrix)) {
                    target->SetWorldMatrix(matrix);
                    ck->GetCurrentScene()->Activate(target->GetScript(0), true);
                    bml->Show(target, CKSHOW, true);
                }
                done();
            });
        });
        return false;
    });
}
