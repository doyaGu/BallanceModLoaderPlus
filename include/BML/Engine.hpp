#ifndef BML_ENGINE_HPP
#define BML_ENGINE_HPP
// Opt-in CK2/VxMath ABI. Link BML::Engine when including this header.
#include "BML/Context.hpp"
#include "BML/Engine.h"
#include "BML/Scene.hpp"
#include "BML/Types.hpp"
#include "CKAll.h"

#include <new>
#include <string>
#include <string_view>
#include <type_traits>

namespace BML::Engine {

namespace Detail {

inline const BML_EngineInterface *Api() noexcept {
    return BML::Detail::Bind<BML_EngineInterface>(
        BML_ENGINE_INTERFACE_ID, 1, BML_ENGINE_INTERFACE_1_0_SIZE,
        +[](const BML_EngineInterface *table) {
            return BML_IFACE_HAS(table, BML_EngineInterface, BorrowContext) &&
                   BML_IFACE_HAS(table, BML_EngineInterface, ReferenceObject) &&
                   BML_IFACE_HAS(table, BML_EngineInterface, BorrowObject);
        });
}

template <class> struct Class;
#define BML_ENGINE_CLASS(Type, Id)                                                                 \
    template <> struct Class<Type> {                                                               \
        static constexpr uint32_t Value = Id;                                                      \
    }
BML_ENGINE_CLASS(CKObject, CKCID_OBJECT);
BML_ENGINE_CLASS(CKBeObject, CKCID_BEOBJECT);
BML_ENGINE_CLASS(CKBehavior, CKCID_BEHAVIOR);
BML_ENGINE_CLASS(CKDataArray, CKCID_DATAARRAY);
BML_ENGINE_CLASS(CKGroup, CKCID_GROUP);
BML_ENGINE_CLASS(CKMaterial, CKCID_MATERIAL);
BML_ENGINE_CLASS(CKMesh, CKCID_MESH);
BML_ENGINE_CLASS(CKTexture, CKCID_TEXTURE);
BML_ENGINE_CLASS(CK3dEntity, CKCID_3DENTITY);
BML_ENGINE_CLASS(CK3dObject, CKCID_3DOBJECT);
BML_ENGINE_CLASS(CK2dEntity, CKCID_2DENTITY);
BML_ENGINE_CLASS(CKCamera, CKCID_CAMERA);
BML_ENGINE_CLASS(CKTargetCamera, CKCID_TARGETCAMERA);
BML_ENGINE_CLASS(CKLight, CKCID_LIGHT);
BML_ENGINE_CLASS(CKTargetLight, CKCID_TARGETLIGHT);
BML_ENGINE_CLASS(CKSound, CKCID_SOUND);
BML_ENGINE_CLASS(CKSprite, CKCID_SPRITE);
BML_ENGINE_CLASS(CKScene, CKCID_SCENE);
BML_ENGINE_CLASS(CKLevel, CKCID_LEVEL);
BML_ENGINE_CLASS(CKParameter, CKCID_PARAMETER);
BML_ENGINE_CLASS(CKParameterIn, CKCID_PARAMETERIN);
BML_ENGINE_CLASS(CKParameterOut, CKCID_PARAMETEROUT);
BML_ENGINE_CLASS(CKParameterLocal, CKCID_PARAMETERLOCAL);
#undef BML_ENGINE_CLASS

} // namespace Detail

// Typed non-owning cross-frame reference to a Virtools object backed by unforgeable BML_ObjectRef.
template <class T> class BML_DETAIL_MODULE_LOCAL ObjectRef final {
public:
    static_assert(std::is_base_of_v<CKObject, T>);

    ObjectRef() noexcept = default;
    explicit ObjectRef(BML_ObjectRef raw) noexcept : m_Raw(raw) {}
    template <class U, std::enable_if_t<std::is_convertible_v<U *, T *>, int> = 0>
    ObjectRef(ObjectRef<U> other) noexcept : m_Raw(other.Raw()) {}

    [[nodiscard]] bool IsNull() const noexcept { return m_Raw.Domain == 0; }
    [[nodiscard]] explicit operator bool() const noexcept { return !IsNull(); }
    [[nodiscard]] BML_ObjectRef Raw() const noexcept { return m_Raw; }

    [[nodiscard]] friend bool operator==(ObjectRef lhs, ObjectRef rhs) noexcept {
        return lhs.m_Raw.Domain == rhs.m_Raw.Domain && lhs.m_Raw.Slot == rhs.m_Raw.Slot &&
               lhs.m_Raw.Generation == rhs.m_Raw.Generation;
    }

private:
    BML_ObjectRef m_Raw{};
};

[[nodiscard]] inline Result<CKContext *> BorrowContext(const BML::Context &ctx) try {
    void *value = nullptr;
    const auto *api = Detail::Api();
    const int code = api ? api->BorrowContext(ctx.Handle(), &value) : BML_ERROR_UNAVAILABLE;
    return code == BML_OK ? Result<CKContext *>::Success(static_cast<CKContext *>(value))
                          : Result<CKContext *>::Failure(code);
} catch (const std::bad_alloc &) {
    return Result<CKContext *>::Failure(BML_ERROR_OUT_OF_MEMORY);
} catch (...) {
    return Result<CKContext *>::Failure(BML_ERROR_FAIL);
}

[[nodiscard]] inline Result<CKRenderContext *> BorrowRenderContext(const BML::Context &ctx) try {
    auto context = BorrowContext(ctx);
    if (!context)
        return Result<CKRenderContext *>::Failure(context.Code());
    auto *value = context.Value()->GetPlayerRenderContext();
    return value ? Result<CKRenderContext *>::Success(value)
                 : Result<CKRenderContext *>::Failure(BML_ERROR_UNAVAILABLE);
} catch (const std::bad_alloc &) {
    return Result<CKRenderContext *>::Failure(BML_ERROR_OUT_OF_MEMORY);
} catch (...) {
    return Result<CKRenderContext *>::Failure(BML_ERROR_FAIL);
}

[[nodiscard]] inline Result<BML_ObjectRef> ReferenceObject(const BML::Context &ctx,
                                                           const CKObject *object) try {
    BML_ObjectRef value{};
    const auto *api = Detail::Api();
    const int code =
        api ? api->ReferenceObject(ctx.Handle(), object, &value) : BML_ERROR_UNAVAILABLE;
    return code == BML_OK ? Result<BML_ObjectRef>::Success(value)
                          : Result<BML_ObjectRef>::Failure(code);
} catch (const std::bad_alloc &) {
    return Result<BML_ObjectRef>::Failure(BML_ERROR_OUT_OF_MEMORY);
} catch (...) {
    return Result<BML_ObjectRef>::Failure(BML_ERROR_FAIL);
}

// Resolves a raw BML_ObjectRef into a typed CK pointer. Borrowing does NOT extend the object's
// lifetime; callers must revalidate via Borrow() or ObjectRef after scene changes or deletion.
template <class T>
[[nodiscard]] Result<T *> BorrowObject(const BML::Context &ctx, BML_ObjectRef object) noexcept {
    static_assert(std::is_base_of_v<CKObject, T>);
    void *value = nullptr;
    const auto *api = Detail::Api();
    const int code = api ? api->BorrowObject(ctx.Handle(), object, Detail::Class<T>::Value, &value)
                         : BML_ERROR_UNAVAILABLE;
    return code == BML_OK ? Result<T *>::Success(static_cast<T *>(value))
                          : Result<T *>::Failure(code);
}

// Resolves a typed ObjectRef<T>. Borrowing does NOT extend object lifetime and becomes invalid
// across scene changes or object deletion, after which the pointer must be revalidated.
template <class T>
[[nodiscard]] Result<T *> Borrow(const BML::Context &ctx, ObjectRef<T> ref) noexcept {
    return BorrowObject<T>(ctx, ref.Raw());
}

[[nodiscard]] inline Result<void> SetCameraFovOverride(
    const BML::Context &ctx, ObjectRef<CKCamera> camera, float fov, float restoreFov) noexcept {
    const auto *api = Detail::Api();
    return BML::Detail::ToResult(
        BML_IFACE_HAS(api, BML_EngineInterface, SetCameraFovOverride)
            ? api->SetCameraFovOverride(ctx.Handle(), camera.Raw(), fov, restoreFov)
            : BML_ERROR_UNAVAILABLE);
}

[[nodiscard]] inline Result<void> ClearCameraFovOverride(
    const BML::Context &ctx, ObjectRef<CKCamera> camera) noexcept {
    const auto *api = Detail::Api();
    return BML::Detail::ToResult(
        BML_IFACE_HAS(api, BML_EngineInterface, ClearCameraFovOverride)
            ? api->ClearCameraFovOverride(ctx.Handle(), camera.Raw()) : BML_ERROR_UNAVAILABLE);
}

// The name uses the engine's encoding. The returned pointer is borrowed.
template <class T>
[[nodiscard]] T *FindObjectByName(CKContext &context, const char *name) {
    static_assert(std::is_base_of_v<CKObject, T>);
    if (!name)
        return nullptr;
    return static_cast<T *>(
        context.GetObjectByNameAndClass(const_cast<char *>(name), Detail::Class<T>::Value));
}

// Looks up a typed engine object by name through ctx. The returned pointer is borrowed and
// does NOT extend object lifetime; revalidate across scene changes or deletion.
template <class T>
[[nodiscard]] Result<T *> Find(const BML::Context &ctx, std::string_view name) try {
    static_assert(std::is_base_of_v<CKObject, T>);
    if (!BML::Detail::IsText(name) || name.empty())
        return Result<T *>::Failure(BML_ERROR_INVALID_PARAMETER);
    auto context = BorrowContext(ctx);
    if (!context)
        return Result<T *>::Failure(context.Code(), context.Error());
    const std::string owned(name);
    auto *found = FindObjectByName<T>(*context.Value(), owned.c_str());
    return found ? Result<T *>::Success(found) : Result<T *>::Failure(BML_ERROR_NOT_FOUND);
} catch (const std::bad_alloc &) {
    return Result<T *>::Failure(BML_ERROR_OUT_OF_MEMORY);
} catch (...) {
    return Result<T *>::Failure(BML_ERROR_FAIL);
}

template <class T>
[[nodiscard]] T *TryFind(const BML::Context &ctx, std::string_view name) noexcept {
    auto result = Find<T>(ctx, name);
    return result ? result.Value() : nullptr;
}

template <class T>
[[nodiscard]] Result<ObjectRef<T>> FindRef(const BML::Context &ctx, std::string_view name) try {
    auto found = Find<T>(ctx, name);
    if (!found)
        return Result<ObjectRef<T>>::Failure(found.Code(), found.Error());
    auto ref = ReferenceObject(ctx, found.Value());
    if (!ref)
        return Result<ObjectRef<T>>::Failure(ref.Code(), ref.Error());
    return Result<ObjectRef<T>>::Success(ObjectRef<T>(ref.Value()));
} catch (const std::bad_alloc &) {
    return Result<ObjectRef<T>>::Failure(BML_ERROR_OUT_OF_MEMORY);
} catch (...) {
    return Result<ObjectRef<T>>::Failure(BML_ERROR_FAIL);
}

[[nodiscard]] inline Result<void> SetIC(const BML::Context &ctx, CKBeObject *object,
                                        bool hierarchy = false) noexcept {
    auto ref = ReferenceObject(ctx, object);
    if (!ref)
        return BML::Detail::ToResult(ref.Code());
    return ctx.Scene().SetIC(ref.Value(), hierarchy);
}

[[nodiscard]] inline Result<void> RestoreIC(const BML::Context &ctx, CKBeObject *object,
                                            bool hierarchy = false) noexcept {
    auto ref = ReferenceObject(ctx, object);
    if (!ref)
        return BML::Detail::ToResult(ref.Code());
    return ctx.Scene().RestoreIC(ref.Value(), hierarchy);
}

[[nodiscard]] inline Result<void> SetAttributeInt(CKBeObject *object,
                                                  CKAttributeType attributeType,
                                                  int value) noexcept {
    if (!object || attributeType < 0)
        return BML::Detail::ToResult(BML_ERROR_INVALID_PARAMETER);
    CKContext *context = object->GetCKContext();
    CKAttributeManager *manager = context ? context->GetAttributeManager() : nullptr;
    if (!manager)
        return BML::Detail::ToResult(BML_ERROR_UNAVAILABLE);
    if (!manager->IsAttributeIndexValid(attributeType))
        return BML::Detail::ToResult(BML_ERROR_NOT_FOUND);
    if (manager->GetAttributeParameterGUID(attributeType) != CKPGUID_INT)
        return BML::Detail::ToResult(BML_ERROR_TYPE_MISMATCH);
    const bool added = !object->HasAttribute(attributeType);
    if (added && !object->SetAttribute(attributeType))
        return BML::Detail::ToResult(BML_ERROR_FAIL);
    CKParameterOut *param = object->GetAttributeParameter(attributeType);
    if (!param || param->GetGUID() != CKPGUID_INT ||
        param->GetDataSize() != static_cast<int>(sizeof(value))) {
        if (added)
            object->RemoveAttribute(attributeType);
        return BML::Detail::ToResult(param ? BML_ERROR_TYPE_MISMATCH : BML_ERROR_NOT_FOUND);
    }
    if (param->SetValue(&value, sizeof(value)) == CK_OK)
        return Result<void>::Success();
    if (added)
        object->RemoveAttribute(attributeType);
    return BML::Detail::ToResult(BML_ERROR_FAIL);

}

[[nodiscard]] inline Result<void> SetAttributeInt(CKContext &context,
                                                  CKBeObject *object,
                                                  std::string_view attributeName,
                                                  int value) try {
    if (!object || !BML::Detail::IsText(attributeName) || attributeName.empty())
        return BML::Detail::ToResult(BML_ERROR_INVALID_PARAMETER);
    if (object->GetCKContext() != &context)
        return BML::Detail::ToResult(BML_ERROR_INVALID_PARAMETER);
    CKAttributeManager *manager = context.GetAttributeManager();
    if (!manager)
        return BML::Detail::ToResult(BML_ERROR_UNAVAILABLE);
    const std::string owned(attributeName);
    const CKAttributeType attributeType =
        manager->GetAttributeTypeByName(const_cast<char *>(owned.c_str()));
    if (attributeType < 0)
        return BML::Detail::ToResult(BML_ERROR_NOT_FOUND);
    return SetAttributeInt(object, attributeType, value);
} catch (const std::bad_alloc &) {
    return BML::Detail::ToResult(BML_ERROR_OUT_OF_MEMORY);
} catch (...) {
    return BML::Detail::ToResult(BML_ERROR_FAIL);
}

[[nodiscard]] inline Result<void> Show(const BML::Context &ctx, CKBeObject *object,
                                       BML::ShowOption option, bool hierarchy = false) noexcept {
    auto ref = ReferenceObject(ctx, object);
    if (!ref)
        return BML::Detail::ToResult(ref.Code());
    return ctx.Scene().Show(ref.Value(), option, hierarchy);
}

} // namespace BML::Engine

#endif // BML_ENGINE_HPP
