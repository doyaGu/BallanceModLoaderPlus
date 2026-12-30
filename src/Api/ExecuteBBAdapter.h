#pragma once

#include <map>
#include <memory>
#include <utility>

#include "CKAll.h"
#include "BML/BB/Objects.hpp"
#include "BML/BB/Physics.hpp"

namespace BML {
namespace NamedBlocks { struct Block; }

// The 0.3.x Create* exports return mutable, graph-owned CK nodes, including
// nodes with unbound targets. Keep that contract separate from Call/Spawn.
class ExecuteBBAdapter final {
public:
    explicit ExecuteBBAdapter(CKContext *context);
    ~ExecuteBBAdapter();

    std::pair<XObjectArray *, CKObject *> LoadObjects(const BB::LoadOptions &options, bool rename);
    void Reset();

    CKBehavior *CreateLabel(CKBehavior *parent, CK2dEntity *target, int font);
    void DestroyLabel(CKBehavior *node);
    CKBehavior *CreateText(CKBehavior *parent, CK2dEntity *target, int font, const char *text = "",
                           int align = 0, VxRect margin = {2, 2, 2, 2}, Vx2DVector offset = {0, 0},
                           Vx2DVector pindent = {0, 0}, CKMaterial *bgmat = nullptr,
                           float caretsize = .1f, CKMaterial *caretmat = nullptr, int flags = 1, uint64_t *lifetime = nullptr);
    CKBehavior *CreatePhysicalize(CKBehavior *parent, CK3dEntity *target, BB::Shape shape,
                                  const BB::PhysicsOptions &options);
    CKBehavior *CreateForce(CKBehavior *parent, CK3dEntity *target, const BB::ForceOptions &options,
                            bool impulse);
    CKBehavior *CreateWakeUp(CKBehavior *parent, CK3dEntity *target);
    CKBehavior *CreateObjectLoad(CKBehavior *parent, const BB::LoadOptions &options);
    CKBehavior *CreateSend(CKBehavior *parent, const char *message, CKBeObject *dest);
    using Callback = int(BML_CDECL *)(const CKBehaviorContext *, void *);
    CKBehavior *CreateHook(CKBehavior *parent, Callback callback, void *arg, int inputs, int outputs);

private:
    CKContext *m_Context;
    std::unique_ptr<NamedBlocks::Block> m_LastLoad;
    unsigned int m_LoadCount = 0;
    std::map<CKBehavior *, uint64_t> m_Labels;
};
} // namespace BML
