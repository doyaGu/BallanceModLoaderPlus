#pragma once
#include <BML/BB/Objects.h>
#include <BML/BB/Recipe.hpp>

namespace BML::BB {
struct LoadOptions {
    std::string File, MasterName;
    int32_t FilterClass = 41; // CKCID_3DOBJECT
    bool AddToScene = true, ReuseMeshes = true, ReuseMaterials = true, Dynamic = true,
         Rename = false;
};

struct LoadResult {
    BML_ObjectRef MainObject{};
    std::vector<BML_ObjectRef> Objects;
};

inline TypedBehavior<LoadResult> LoadObject(const LoadOptions &o) {
    auto descriptor = BehaviorDetail::Describe([&](auto *api, auto *out) -> int {
        if (!Detail::IsText(o.File) || !Detail::IsText(o.MasterName))
            return BML_ERROR_INVALID_PARAMETER;
        BML_BBLoadOptions args{sizeof args,      o.File.c_str(), o.MasterName.c_str(),
                               o.FilterClass,    o.AddToScene,   o.ReuseMeshes,
                               o.ReuseMaterials, o.Dynamic,      o.Rename};
        return BML_BBLoadObjectEx(api, &args, out);
    });
    return TypedBehavior<LoadResult>(std::move(descriptor), [](const Outputs &outputs) {
        auto objects = outputs.Get<std::vector<BML_ObjectRef>>(0);
        if (!objects)
            return Result<LoadResult>::Failure(objects.Code());
        auto main = outputs.Get<BML_ObjectRef>(1);
        if (!main)
            return Result<LoadResult>::Failure(main.Code());
        return Result<LoadResult>::Success(LoadResult{*main, std::move(*objects)});
    });
}

inline TypedBehavior<LoadResult> LoadObject(std::string_view file, std::string_view masterName) {
    return LoadObject(LoadOptions{std::string(file), std::string(masterName)});
}

inline TypedBehavior<LoadResult> LoadObject(std::string_view file) {
    return LoadObject(file, "");
}
} // namespace BML::BB
