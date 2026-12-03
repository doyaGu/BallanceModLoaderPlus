#ifndef BML_SCENE_HPP
#define BML_SCENE_HPP

#include "BML/Context.hpp"
#include "BML/Scene.h"
#include "BML/Types.hpp"

#include <new>
#include <string>
#include <string_view>

namespace BML::Scene {

using ObjectRef = BML_ObjectRef;
using Vec3 = BML_Vec3;
using EntityTransform = BML_SceneEntityTransform;

// The C++ shape of BML_SceneObjectInfo. Name is the text that fit in the C
// buffer; NameTruncated reports whether the object's full name was longer. Id is
// the CK_ID and ClassId is the CK_CLASSID.
struct ObjectInfo {
    int Id = 0;
    std::string Name;
    int ClassId = 0;
    bool Visible = false;
    bool Dynamic = false;
    bool NameTruncated = false;
};

namespace Detail {

inline const BML_SceneInterface *Api() noexcept {
    constexpr size_t kMinSize = offsetof(BML_SceneInterface, FindObjectOfClass) +
                                sizeof(((BML_SceneInterface *)0)->FindObjectOfClass);
    return BML::Detail::Bind<BML_SceneInterface>(
        BML_SCENE_INTERFACE_ID, BML_SCENE_INTERFACE_MAJOR, kMinSize,
        +[](const BML_SceneInterface *table) {
            return BML_IFACE_HAS(table, BML_SceneInterface, ReadObject) &&
                   BML_IFACE_HAS(table, BML_SceneInterface, ReadEntityTransform) &&
                   BML_IFACE_HAS(table, BML_SceneInterface, FindObject) &&
                   BML_IFACE_HAS(table, BML_SceneInterface, FindObjectOfClass);
        });
}

} // namespace Detail

// Game-thread scene query and object manipulation view.
class BML_DETAIL_MODULE_LOCAL View final {
public:
    explicit View(const BML::Context &context) noexcept
        : m_Context(context), m_Api(Detail::Api()) {}

    [[nodiscard]] bool IsValid() const noexcept { return m_Api && m_Context.IsValid(); }

    [[nodiscard]] Result<ObjectInfo> ReadObject(BML_ObjectRef object) const try {
        if (!m_Api || !BML_IFACE_HAS(m_Api, BML_SceneInterface, ReadObject))
            return Result<ObjectInfo>::Failure(BML_ERROR_UNAVAILABLE);
        BML_SceneObjectInfo info{};
        const int code = m_Api->ReadObject(object, &info);
        if (code != BML_OK)
            return Result<ObjectInfo>::Failure(code);
        return Result<ObjectInfo>::Success(ObjectInfo{
            info.Id,
            std::string(info.Name),
            info.ClassId,
            info.Visible != 0,
            info.Dynamic != 0,
            info.NameLength >= static_cast<int>(BML_SCENE_NAME_CAPACITY),
        });
    } catch (const std::bad_alloc &) {
        return Result<ObjectInfo>::Failure(BML_ERROR_OUT_OF_MEMORY);
    } catch (...) {
        return Result<ObjectInfo>::Failure(BML_ERROR_FAIL);
    }

    [[nodiscard]] Result<EntityTransform> ReadEntityTransform(BML_ObjectRef object) const noexcept {
        if (!m_Api || !BML_IFACE_HAS(m_Api, BML_SceneInterface, ReadEntityTransform))
            return Result<EntityTransform>::Failure(BML_ERROR_UNAVAILABLE);
        EntityTransform transform{};
        const int code = m_Api->ReadEntityTransform(object, &transform);
        return code == BML_OK ? Result<EntityTransform>::Success(transform)
                              : Result<EntityTransform>::Failure(code);
    }

    // Returns BML_OK with a null BML_ObjectRef (Domain == 0) when absent.
    [[nodiscard]] Result<BML_ObjectRef> FindObject(std::string_view name) const try {
        if (!m_Api || !BML_IFACE_HAS(m_Api, BML_SceneInterface, FindObject))
            return Result<BML_ObjectRef>::Failure(BML_ERROR_UNAVAILABLE);
        if (!BML::Detail::IsText(name))
            return Result<BML_ObjectRef>::Failure(BML_ERROR_INVALID_PARAMETER);
        const std::string text(name);
        BML_ObjectRef out{};
        const int code = m_Api->FindObject(text.c_str(), &out);
        return code == BML_OK ? Result<BML_ObjectRef>::Success(out)
                              : Result<BML_ObjectRef>::Failure(code);
    } catch (const std::bad_alloc &) {
        return Result<BML_ObjectRef>::Failure(BML_ERROR_OUT_OF_MEMORY);
    } catch (...) {
        return Result<BML_ObjectRef>::Failure(BML_ERROR_FAIL);
    }

    [[nodiscard]] Result<BML_ObjectRef> FindObject(std::string_view name, int classId) const try {
        if (!m_Api || !BML_IFACE_HAS(m_Api, BML_SceneInterface, FindObjectOfClass))
            return Result<BML_ObjectRef>::Failure(BML_ERROR_UNAVAILABLE);
        if (!BML::Detail::IsText(name))
            return Result<BML_ObjectRef>::Failure(BML_ERROR_INVALID_PARAMETER);
        const std::string text(name);
        BML_ObjectRef out{};
        const int code = m_Api->FindObjectOfClass(text.c_str(), classId, &out);
        return code == BML_OK ? Result<BML_ObjectRef>::Success(out)
                              : Result<BML_ObjectRef>::Failure(code);
    } catch (const std::bad_alloc &) {
        return Result<BML_ObjectRef>::Failure(BML_ERROR_OUT_OF_MEMORY);
    } catch (...) {
        return Result<BML_ObjectRef>::Failure(BML_ERROR_FAIL);
    }

    [[nodiscard]] Result<void> SetIC(BML_ObjectRef object, bool hierarchy = false) const noexcept {
        return BML::Detail::ToResult(
            (m_Api && BML_IFACE_HAS(m_Api, BML_SceneInterface, SetIC))
                ? m_Api->SetIC(m_Context.Handle(), object, hierarchy ? 1u : 0u)
                : BML_ERROR_UNAVAILABLE);
    }

    [[nodiscard]] Result<void> RestoreIC(BML_ObjectRef object,
                                         bool hierarchy = false) const noexcept {
        return BML::Detail::ToResult(
            (m_Api && BML_IFACE_HAS(m_Api, BML_SceneInterface, RestoreIC))
                ? m_Api->RestoreIC(m_Context.Handle(), object, hierarchy ? 1u : 0u)
                : BML_ERROR_UNAVAILABLE);
    }

    [[nodiscard]] Result<void> Show(BML_ObjectRef object, BML::ShowOption option,
                                    bool hierarchy = false) const noexcept {
        return BML::Detail::ToResult(
            (m_Api && BML_IFACE_HAS(m_Api, BML_SceneInterface, Show))
                ? m_Api->Show(m_Context.Handle(), object, static_cast<uint32_t>(option),
                              hierarchy ? 1u : 0u)
                : BML_ERROR_UNAVAILABLE);
    }

    [[nodiscard]] Result<void> SkipNextRender() const noexcept {
        return BML::Detail::ToResult(
            (m_Api && BML_IFACE_HAS(m_Api, BML_SceneInterface, SkipNextRender))
                ? m_Api->SkipNextRender(m_Context.Handle())
                : BML_ERROR_UNAVAILABLE);
    }

    [[nodiscard]] Result<void> SetWidescreenAdjustment(bool enabled) const noexcept {
        return BML::Detail::ToResult(
            (m_Api && BML_IFACE_HAS(m_Api, BML_SceneInterface, SetWidescreenAdjustment))
                ? m_Api->SetWidescreenAdjustment(m_Context.Handle(), enabled ? 1u : 0u)
                : BML_ERROR_UNAVAILABLE);
    }

private:
    BML::Context m_Context;
    const BML_SceneInterface *m_Api = nullptr;
};

} // namespace BML::Scene

inline BML::Scene::View BML::Mod::Context::Scene() const noexcept {
    return BML::Scene::View(*this);
}

#endif // BML_SCENE_HPP
