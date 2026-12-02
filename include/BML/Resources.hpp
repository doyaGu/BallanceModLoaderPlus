#ifndef BML_RESOURCES_HPP
#define BML_RESOURCES_HPP

#include "BML/Context.hpp"
#include "BML/Types.hpp"

#include <cstdint>
#include <new>
#include <string>
#include <string_view>
#include <vector>

namespace BML::Resources {

// Directory, resource path, and byte/text asset reading service view.
class BML_DETAIL_MODULE_LOCAL View final {
public:
    explicit View(const BML::Context &context) noexcept : m_Context(context) {}

    [[nodiscard]] Result<std::string> Directory(BML::Directory directory) const {
        return Mod::Detail::ContextAccess::GetDirectory(m_Context,
                                                        static_cast<uint32_t>(directory));
    }

    [[nodiscard]] Result<std::string> Path(std::string_view relativePath) const {
        return Mod::Detail::ContextAccess::GetResourcePath(m_Context, relativePath);
    }

    [[nodiscard]] Result<std::vector<uint8_t>> ReadBytes(std::string_view relativePath) const {
        return Mod::Detail::ContextAccess::ReadResource(m_Context, relativePath);
    }

    // Reads raw resource bytes verbatim into std::string (empty file -> Ok(""),
    // embedded NUL bytes preserved; I/O or invalid-path errors surface as Failure).
    [[nodiscard]] Result<std::string> ReadText(std::string_view relativePath) const try {
        auto bytes = Mod::Detail::ContextAccess::ReadResource(m_Context, relativePath);
        if (!bytes)
            return Result<std::string>::Failure(bytes.Code(), bytes.Error());
        const auto &raw = bytes.Value();
        std::string text(reinterpret_cast<const char *>(raw.data()), raw.size());
        return Result<std::string>::Success(std::move(text));
    } catch (const std::bad_alloc &) {
        return Result<std::string>::Failure(BML_ERROR_OUT_OF_MEMORY);
    } catch (...) {
        return Result<std::string>::Failure(BML_ERROR_FAIL);
    }

    [[nodiscard]] Result<bool> Exists(std::string_view relativePath) const {
        return Mod::Detail::ContextAccess::ResourceExists(m_Context, relativePath);
    }

private:
    BML::Context m_Context;
};

} // namespace BML::Resources

inline BML::Resources::View BML::Mod::Context::Resources() const noexcept {
    return BML::Resources::View(*this);
}

#endif // BML_RESOURCES_HPP
