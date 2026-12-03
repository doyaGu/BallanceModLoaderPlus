#include "Platform/ModAbi.h"
#include "Platform/Module.h"
#include "StringUtils.h"
#include "BML/Abi.h"
#include "JsonUtils.h"
#include "PathUtils.h"

#include <array>
#include <cstdint>
#include <cstring>
#include <string_view>
#include <unordered_set>
#include <vector>

namespace BML::Platform {
namespace {
constexpr std::array<unsigned char, 8> kEmbeddedAbiMagic = {
    0x42u, 0x4Du, 0x4Cu, 0x41u, 0x42u, 0x49u, 0x00u, 0x01u};
constexpr std::uint64_t kMaxEmbeddedAbiLength = 65536u;
constexpr const char *kMissingAbiMessage =
    "Missing embedded native Mod ABI descriptor (.bmlabi); rebuild with the matching BML SDK";

bool Slice(std::string_view bytes, std::uint64_t offset, std::uint64_t size,
           std::string_view &out) noexcept {
    if (offset > bytes.size() || size > bytes.size() - offset) {
        return false;
    }
    out = bytes.substr(static_cast<std::size_t>(offset), static_cast<std::size_t>(size));
    return true;
}

unsigned char ByteAt(std::string_view bytes, std::uint64_t offset) noexcept {
    return static_cast<unsigned char>(bytes[static_cast<std::size_t>(offset)]);
}

std::uint16_t ReadU16LE(std::string_view bytes, std::uint64_t offset) noexcept {
    return static_cast<std::uint16_t>(ByteAt(bytes, offset)) |
           static_cast<std::uint16_t>(ByteAt(bytes, offset + 1) << 8);
}

std::uint32_t ReadU32LE(std::string_view bytes, std::uint64_t offset) noexcept {
    return static_cast<std::uint32_t>(ByteAt(bytes, offset)) |
           (static_cast<std::uint32_t>(ByteAt(bytes, offset + 1)) << 8) |
           (static_cast<std::uint32_t>(ByteAt(bytes, offset + 2)) << 16) |
           (static_cast<std::uint32_t>(ByteAt(bytes, offset + 3)) << 24);
}

std::uint64_t ReadU64LE(std::string_view bytes, std::uint64_t offset) noexcept {
    return static_cast<std::uint64_t>(ReadU32LE(bytes, offset)) |
           (static_cast<std::uint64_t>(ReadU32LE(bytes, offset + 4)) << 32);
}

std::uint16_t ReadU16BE(std::string_view bytes, std::uint64_t offset) noexcept {
    return static_cast<std::uint16_t>(ByteAt(bytes, offset + 1)) |
           static_cast<std::uint16_t>(ByteAt(bytes, offset) << 8);
}

std::uint32_t ReadU32BE(std::string_view bytes, std::uint64_t offset) noexcept {
    return (static_cast<std::uint32_t>(ByteAt(bytes, offset)) << 24) |
           (static_cast<std::uint32_t>(ByteAt(bytes, offset + 1)) << 16) |
           (static_cast<std::uint32_t>(ByteAt(bytes, offset + 2)) << 8) |
           static_cast<std::uint32_t>(ByteAt(bytes, offset + 3));
}

std::uint64_t ReadU64BE(std::string_view bytes, std::uint64_t offset) noexcept {
    return (static_cast<std::uint64_t>(ReadU32BE(bytes, offset)) << 32) |
           static_cast<std::uint64_t>(ReadU32BE(bytes, offset + 4));
}

std::uint16_t ReadU16(std::string_view bytes, std::uint64_t offset, bool bigEndian) noexcept {
    return bigEndian ? ReadU16BE(bytes, offset) : ReadU16LE(bytes, offset);
}

std::uint32_t ReadU32(std::string_view bytes, std::uint64_t offset, bool bigEndian) noexcept {
    return bigEndian ? ReadU32BE(bytes, offset) : ReadU32LE(bytes, offset);
}

std::uint64_t ReadU64(std::string_view bytes, std::uint64_t offset, bool bigEndian) noexcept {
    return bigEndian ? ReadU64BE(bytes, offset) : ReadU64LE(bytes, offset);
}

std::string_view ReadFixedCString(std::string_view bytes, std::uint64_t offset,
                                  std::size_t maxLen) noexcept {
    std::string_view field;
    if (!Slice(bytes, offset, maxLen, field)) {
        return {};
    }
    const auto nul = field.find('\0');
    return nul == std::string_view::npos ? field : field.substr(0, nul);
}

enum class ExtractStatus {
    Ok,
    MissingSection,
    InvalidRecord,
};

ExtractStatus ParseEmbeddedAbiRecord(std::string_view section, std::string &contents,
                                     std::string &error) {
    if (section.size() < 16) {
        error = "Invalid embedded native Mod ABI record: truncated header";
        return ExtractStatus::InvalidRecord;
    }
    if (std::memcmp(section.data(), kEmbeddedAbiMagic.data(), kEmbeddedAbiMagic.size()) != 0) {
        error = "Invalid embedded native Mod ABI record: magic mismatch";
        return ExtractStatus::InvalidRecord;
    }
    const std::uint32_t length = ReadU32LE(section, 8);
    const std::uint32_t reserved = ReadU32LE(section, 12);
    if (reserved != 0) {
        error = "Invalid embedded native Mod ABI record: non-zero reserved field";
        return ExtractStatus::InvalidRecord;
    }
    if (length == 0 || length > kMaxEmbeddedAbiLength ||
        static_cast<std::uint64_t>(length) > section.size() - 16) {
        error = "Invalid embedded native Mod ABI record: invalid payload length";
        return ExtractStatus::InvalidRecord;
    }
    contents.assign(section.data() + 16, length);
    error.clear();
    return ExtractStatus::Ok;
}

ExtractStatus ExtractFromPe(std::string_view bytes, std::string &contents, std::string &error) {
    if (bytes.size() < 64) {
        error = kMissingAbiMessage;
        return ExtractStatus::MissingSection;
    }
    const std::uint32_t peOffset = ReadU32LE(bytes, 0x3Cu);
    if (peOffset < 64 || peOffset > bytes.size() - 24 ||
        bytes[peOffset] != 'P' || bytes[peOffset + 1] != 'E' ||
        bytes[peOffset + 2] != '\0' || bytes[peOffset + 3] != '\0') {
        error = kMissingAbiMessage;
        return ExtractStatus::MissingSection;
    }
    const std::uint16_t numSections = ReadU16LE(bytes, peOffset + 6);
    const std::uint16_t optHeaderSize = ReadU16LE(bytes, peOffset + 20);
    const std::uint64_t secTableOffset = static_cast<std::uint64_t>(peOffset) + 24u + optHeaderSize;
    if (secTableOffset > bytes.size() ||
        static_cast<std::uint64_t>(numSections) * 40u > bytes.size() - secTableOffset) {
        error = kMissingAbiMessage;
        return ExtractStatus::MissingSection;
    }
    for (std::uint16_t i = 0; i < numSections; ++i) {
        const std::uint64_t off = secTableOffset + static_cast<std::uint64_t>(i) * 40u;
        if (std::memcmp(bytes.data() + off, ".bmlabi\0", 8) == 0) {
            const std::uint32_t virtualSize = ReadU32LE(bytes, off + 8);
            const std::uint32_t sizeOfRawData = ReadU32LE(bytes, off + 16);
            const std::uint32_t pointerToRawData = ReadU32LE(bytes, off + 20);
            std::string_view section;
            if (!Slice(bytes, pointerToRawData, sizeOfRawData, section)) {
                error = "Invalid embedded native Mod ABI section bounds in PE image";
                return ExtractStatus::InvalidRecord;
            }
            if (virtualSize > 0 && virtualSize < sizeOfRawData) {
                section = section.substr(0, virtualSize);
            }
            return ParseEmbeddedAbiRecord(section, contents, error);
        }
    }
    error = kMissingAbiMessage;
    return ExtractStatus::MissingSection;
}

struct ElfSectionHeader {
    std::uint32_t Name;
    std::uint32_t Type;
    std::uint32_t Link;
    std::uint64_t Offset;
    std::uint64_t Size;
};

ExtractStatus ExtractFromElf(std::string_view bytes, std::string &contents, std::string &error) {
    if (bytes.size() < 20) {
        error = kMissingAbiMessage;
        return ExtractStatus::MissingSection;
    }
    const unsigned char elfClass = ByteAt(bytes, 4);
    const unsigned char dataEnc = ByteAt(bytes, 5);
    if ((elfClass != 1 && elfClass != 2) || (dataEnc != 1 && dataEnc != 2)) {
        error = kMissingAbiMessage;
        return ExtractStatus::MissingSection;
    }
    const bool is64 = elfClass == 2;
    const bool bigEndian = dataEnc == 2;
    const std::uint64_t minHeaderSize = is64 ? 64u : 52u;
    const std::uint64_t minShEntSize = is64 ? 64u : 40u;
    if (bytes.size() < minHeaderSize) {
        error = kMissingAbiMessage;
        return ExtractStatus::MissingSection;
    }
    const std::uint64_t shoff =
        is64 ? ReadU64(bytes, 40, bigEndian) : ReadU32(bytes, 32, bigEndian);
    const std::uint16_t shentsize = ReadU16(bytes, is64 ? 58 : 46, bigEndian);
    const std::uint16_t rawShnum = ReadU16(bytes, is64 ? 60 : 48, bigEndian);
    const std::uint16_t rawShstrndx = ReadU16(bytes, is64 ? 62 : 50, bigEndian);
    if (shoff == 0 || shentsize < minShEntSize || shoff > bytes.size() ||
        shentsize > bytes.size() - shoff) {
        error = kMissingAbiMessage;
        return ExtractStatus::MissingSection;
    }

    auto readSectionHeader = [&](std::uint64_t index) -> ElfSectionHeader {
        const std::uint64_t sh = shoff + index * shentsize;
        return {
            ReadU32(bytes, sh, bigEndian),
            ReadU32(bytes, sh + 4, bigEndian),
            ReadU32(bytes, is64 ? sh + 40 : sh + 24, bigEndian),
            is64 ? ReadU64(bytes, sh + 24, bigEndian) : ReadU32(bytes, sh + 16, bigEndian),
            is64 ? ReadU64(bytes, sh + 32, bigEndian) : ReadU32(bytes, sh + 20, bigEndian),
        };
    };

    const ElfSectionHeader sec0 = readSectionHeader(0);
    const std::uint64_t shnum = rawShnum != 0 ? rawShnum : sec0.Size;
    const std::uint64_t shstrndx = rawShstrndx != 0xFFFFu ? rawShstrndx : sec0.Link;
    if (shnum == 0 || shnum > (bytes.size() - shoff) / shentsize || shstrndx >= shnum) {
        error = kMissingAbiMessage;
        return ExtractStatus::MissingSection;
    }

    const ElfSectionHeader strtabHdr = readSectionHeader(shstrndx);
    std::string_view strtab;
    if (!Slice(bytes, strtabHdr.Offset, strtabHdr.Size, strtab)) {
        error = kMissingAbiMessage;
        return ExtractStatus::MissingSection;
    }

    for (std::uint64_t i = 0; i < shnum; ++i) {
        const ElfSectionHeader sec = readSectionHeader(i);
        if (sec.Type == 8u || sec.Name >= strtab.size()) { // skip SHT_NOBITS
            continue;
        }
        const auto tail = strtab.substr(sec.Name);
        const auto nul = tail.find('\0');
        const auto name = nul == std::string_view::npos ? tail : tail.substr(0, nul);
        if (name == ".bmlabi") {
            std::string_view section;
            if (!Slice(bytes, sec.Offset, sec.Size, section)) {
                error = "Invalid embedded native Mod ABI section bounds in ELF image";
                return ExtractStatus::InvalidRecord;
            }
            return ParseEmbeddedAbiRecord(section, contents, error);
        }
    }
    error = kMissingAbiMessage;
    return ExtractStatus::MissingSection;
}

ExtractStatus ExtractFromThinMachO(std::string_view bytes, std::string &contents,
                                   std::string &error) {
    if (bytes.size() < 28) {
        error = kMissingAbiMessage;
        return ExtractStatus::MissingSection;
    }
    const std::uint32_t magicLE = ReadU32LE(bytes, 0);
    const std::uint32_t magicBE = ReadU32BE(bytes, 0);
    const bool is64 = magicLE == 0xFEEDFACFu || magicBE == 0xFEEDFACFu;
    const bool is32 = magicLE == 0xFEEDFACEu || magicBE == 0xFEEDFACEu;
    if (!is64 && !is32) {
        error = kMissingAbiMessage;
        return ExtractStatus::MissingSection;
    }
    const bool bigEndian = magicBE == 0xFEEDFACFu || magicBE == 0xFEEDFACEu;
    const std::uint64_t headerSize = is64 ? 32u : 28u;
    if (bytes.size() < headerSize) {
        error = kMissingAbiMessage;
        return ExtractStatus::MissingSection;
    }
    const std::uint32_t ncmds = ReadU32(bytes, 16, bigEndian);
    const std::uint32_t sizeofcmds = ReadU32(bytes, 20, bigEndian);
    if (sizeofcmds > bytes.size() - headerSize) {
        error = kMissingAbiMessage;
        return ExtractStatus::MissingSection;
    }
    const std::uint64_t cmdEnd = headerSize + sizeofcmds;
    std::uint64_t cmdOff = headerSize;
    for (std::uint32_t i = 0; i < ncmds && cmdOff + 8 <= cmdEnd; ++i) {
        const std::uint32_t cmd = ReadU32(bytes, cmdOff, bigEndian);
        const std::uint32_t cmdsize = ReadU32(bytes, cmdOff + 4, bigEndian);
        if (cmdsize < 8 || cmdsize > cmdEnd - cmdOff) {
            break;
        }
        if (cmd == 0x19u || cmd == 0x01u) { // LC_SEGMENT_64 / LC_SEGMENT
            const bool seg64 = cmd == 0x19u;
            const std::uint64_t segHdrSize = seg64 ? 72u : 56u;
            const std::uint64_t sectEntSize = seg64 ? 80u : 68u;
            if (cmdsize >= segHdrSize) {
                const std::uint32_t nsects =
                    ReadU32(bytes, cmdOff + (seg64 ? 64u : 48u), bigEndian);
                if (static_cast<std::uint64_t>(nsects) * sectEntSize <= cmdsize - segHdrSize) {
                    for (std::uint32_t s = 0; s < nsects; ++s) {
                        const std::uint64_t sOff =
                            cmdOff + segHdrSize + static_cast<std::uint64_t>(s) * sectEntSize;
                        if (ReadFixedCString(bytes, sOff, 16) == "__bmlabi" &&
                            ReadFixedCString(bytes, sOff + 16, 16) == "__TEXT") {
                            const std::uint64_t secSize =
                                seg64 ? ReadU64(bytes, sOff + 40, bigEndian)
                                      : ReadU32(bytes, sOff + 36, bigEndian);
                            const std::uint32_t secOffset =
                                ReadU32(bytes, sOff + (seg64 ? 48u : 40u), bigEndian);
                            std::string_view section;
                            if (!Slice(bytes, secOffset, secSize, section)) {
                                error = "Invalid embedded native Mod ABI section bounds in Mach-O image";
                                return ExtractStatus::InvalidRecord;
                            }
                            return ParseEmbeddedAbiRecord(section, contents, error);
                        }
                    }
                }
            }
        }
        cmdOff += cmdsize;
    }
    error = kMissingAbiMessage;
    return ExtractStatus::MissingSection;
}

std::uint32_t TargetMachOCpuType() noexcept {
    const std::string_view arch = BML_TARGET_ARCH;
    if (arch == "x64") return 0x01000007u;
    if (arch == "arm64") return 0x0100000Cu;
    if (arch == "x86") return 0x00000007u;
    return 0u;
}

ExtractStatus ExtractFromFatMachO(std::string_view bytes, std::string &contents,
                                  std::string &error) {
    if (bytes.size() < 8) {
        error = kMissingAbiMessage;
        return ExtractStatus::MissingSection;
    }
    const std::uint32_t magicBE = ReadU32BE(bytes, 0);
    const bool isFat64 = magicBE == 0xCAFEBABFu;
    const std::uint32_t nfat = ReadU32BE(bytes, 4);
    const std::uint64_t entrySize = isFat64 ? 32u : 20u;
    if (nfat == 0 || nfat > 16 ||
        static_cast<std::uint64_t>(nfat) * entrySize > bytes.size() - 8u) {
        error = kMissingAbiMessage;
        return ExtractStatus::MissingSection;
    }
    struct FatSlice {
        std::uint32_t cpuType;
        std::string_view bytes;
    };
    std::vector<FatSlice> slices;
    slices.reserve(nfat);
    for (std::uint32_t i = 0; i < nfat; ++i) {
        const std::uint64_t entryOff = 8u + static_cast<std::uint64_t>(i) * entrySize;
        const std::uint32_t cpuType = ReadU32BE(bytes, entryOff);
        const std::uint64_t sliceOff =
            isFat64 ? ReadU64BE(bytes, entryOff + 8) : ReadU32BE(bytes, entryOff + 8);
        const std::uint64_t sliceSize =
            isFat64 ? ReadU64BE(bytes, entryOff + 16) : ReadU32BE(bytes, entryOff + 12);
        std::string_view sliceBytes;
        if (!Slice(bytes, sliceOff, sliceSize, sliceBytes)) {
            error = "Invalid Universal Mach-O slice bounds";
            return ExtractStatus::InvalidRecord;
        }
        slices.push_back({cpuType, sliceBytes});
    }

    const std::uint32_t targetCpu = TargetMachOCpuType();
    for (const auto &slice : slices) {
        if (slice.cpuType == targetCpu) {
            return ExtractFromThinMachO(slice.bytes, contents, error);
        }
    }
    for (const auto &slice : slices) {
        const auto status = ExtractFromThinMachO(slice.bytes, contents, error);
        if (status != ExtractStatus::MissingSection) {
            return status;
        }
    }
    error = kMissingAbiMessage;
    return ExtractStatus::MissingSection;
}

ExtractStatus ExtractEmbeddedModAbiStatus(std::string_view bytes, std::string &contents,
                                          std::string &error) {
    contents.clear();
    if (bytes.size() >= 2 && bytes[0] == 'M' && bytes[1] == 'Z') {
        return ExtractFromPe(bytes, contents, error);
    }
    if (bytes.size() >= 4 && bytes[0] == '\x7f' && bytes[1] == 'E' &&
        bytes[2] == 'L' && bytes[3] == 'F') {
        return ExtractFromElf(bytes, contents, error);
    }
    if (bytes.size() >= 4) {
        const std::uint32_t magicLE = ReadU32LE(bytes, 0);
        const std::uint32_t magicBE = ReadU32BE(bytes, 0);
        if (magicLE == 0xFEEDFACFu || magicLE == 0xFEEDFACEu ||
            magicBE == 0xFEEDFACFu || magicBE == 0xFEEDFACEu) {
            return ExtractFromThinMachO(bytes, contents, error);
        }
        if (magicBE == 0xCAFEBABEu || magicBE == 0xCAFEBABFu) {
            return ExtractFromFatMachO(bytes, contents, error);
        }
    }
    error = kMissingAbiMessage;
    return ExtractStatus::MissingSection;
}
bool HasDuplicateKeys(yyjson_val *root) {
    std::vector<yyjson_val *> pending{root};
    while (!pending.empty()) {
        auto *value = pending.back();
        pending.pop_back();
        if (yyjson_is_obj(value)) {
            std::unordered_set<std::string_view> keys;
            auto iter = yyjson_obj_iter_with(value);
            while (auto *key = yyjson_obj_iter_next(&iter)) {
                if (!keys.emplace(yyjson_get_str(key), yyjson_get_len(key)).second)
                    return true;
                pending.push_back(yyjson_obj_iter_get_val(key));
            }
        } else if (yyjson_is_arr(value)) {
            auto iter = yyjson_arr_iter_with(value);
            while (auto *item = yyjson_arr_iter_next(&iter))
                pending.push_back(item);
        }
    }
    return false;
}

std::string AbiString(yyjson_val *root, const char *key) {
    auto *value = yyjson_obj_get(root, key);
    return yyjson_is_str(value) ? std::string(yyjson_get_str(value), yyjson_get_len(value)) : std::string{};
}

bool ValidConfiguration(std::string_view value) noexcept {
    return value == "Debug" || value == "Release" || value == "RelWithDebInfo" || value == "MinSizeRel";
}

bool ValidFingerprint(std::string_view value) noexcept {
    return value.size() == 64 && value.find_first_not_of("0123456789abcdef") == value.npos;
}

bool ValidExtensionCatalog(yyjson_val *catalog) noexcept {
    if (!catalog) return true;
    if (!yyjson_is_obj(catalog)) return false;
    auto iter = yyjson_obj_iter_with(catalog);
    while (auto *key = yyjson_obj_iter_next(&iter)) {
        const std::string_view name(yyjson_get_str(key), yyjson_get_len(key));
        auto *entry = yyjson_obj_iter_get_val(key);
        if ((name != "engine" && name != "imgui") || !yyjson_is_str(entry)) return false;
        const std::string_view value(yyjson_get_str(entry), yyjson_get_len(entry));
        if (value.size() <= 65 || value[64] != '-' || !ValidFingerprint(value.substr(0, 64)) ||
            !ValidConfiguration(value.substr(65))) return false;
    }
    return true;
}

bool ExtractEmbeddedModAbiFile(const std::wstring &modulePath, std::string &contents,
                               std::string &error) {
    contents.clear();
    std::string raw;
    if (!utils::ReadFileBytesW(modulePath, raw)) {
        error = "Cannot read native Mod file to inspect embedded ABI descriptor";
        return false;
    }
    return ExtractEmbeddedModAbiFromBytes(raw, contents, error);
}
} // namespace

bool ExtractEmbeddedModAbiFromBytes(std::string_view bytes, std::string &contents,
                                    std::string &error) {
    return ExtractEmbeddedModAbiStatus(bytes, contents, error) == ExtractStatus::Ok;
}

bool ValidateModAbi(const std::wstring &modulePath, std::string &error) {
    std::string contents;
    if (!ExtractEmbeddedModAbiFile(modulePath, contents, error)) {
        return false;
    }
    const auto document = utils::JsonDocument::Parse(contents, error);
    auto *root = document.Root();
    if (!yyjson_is_obj(root)) {
        error = "Invalid native Mod ABI descriptor: expected a JSON object. " + error;
        return false;
    }
    if (HasDuplicateKeys(root)) {
        error = "Duplicate key in embedded Mod ABI";
        return false;
    }
    auto *schema = yyjson_obj_get(root, "schema");
    if (!yyjson_is_uint(schema) || yyjson_get_uint(schema) != BML_ABI_SCHEMA) {
        error = "Native Mod ABI mismatch for schema: expected " + std::to_string(BML_ABI_SCHEMA) +
                ", got " + (yyjson_is_uint(schema) ? std::to_string(yyjson_get_uint(schema)) : "invalid");
        if (yyjson_is_uint(schema) && yyjson_get_uint(schema) == 1)
            error += ". Old native Mod ABI; rebuild with the current SDK";
        return false;
    }
    const auto protocol = AbiString(root, "mod_api");
    if (protocol != "bml.mod") {
        error = "Native Mod protocol mismatch: expected bml.mod, got '" + protocol + "'";
        return false;
    }
    auto *major = yyjson_obj_get(root, "mod_api_major");
    if (!yyjson_is_uint(major) || yyjson_get_uint(major) != BML_NATIVE_MOD_MAJOR) {
        error = "Native Mod ABI mismatch for mod_api_major: expected " +
                std::to_string(BML_NATIVE_MOD_MAJOR) + ", got " +
                (yyjson_is_uint(major) ? std::to_string(yyjson_get_uint(major)) : "invalid");
        return false;
    }
    const auto fingerprint = AbiString(root, "sdk_abi");
    if (!ValidFingerprint(fingerprint)) {
        error = "Missing or invalid diagnostic SDK ABI fingerprint";
        return false;
    }
    if (!ValidConfiguration(AbiString(root, "configuration")) ||
        !ValidExtensionCatalog(yyjson_obj_get(root, "extension_abis"))) {
        error = "Invalid native Mod ABI configuration or extension_abis";
        return false;
    }
    struct Field {
        const char *Name;
        const char *Expected;
    };
    const Field fields[] = {
        {"runtime", BML_RUNTIME_NAME},
        {"platform", BML_TARGET_PLATFORM},
        {"architecture", BML_TARGET_ARCH},
        {"host_linkage", BML_HOST_LINKAGE},
    };
    for (const auto &field : fields) {
        const auto actual = AbiString(root, field.Name);
        if (actual != field.Expected) {
            error = std::string("Native Mod ABI mismatch for ") + field.Name + ": expected '" +
                    field.Expected + "', got '" + actual + "'";
            return false;
        }
    }
    auto *extensions = yyjson_obj_get(root, "extensions");
    if (!extensions || !yyjson_is_obj(extensions)) {
        error = "Invalid native Mod extensions descriptor";
        return false;
    }
    yyjson_obj_iter iter = yyjson_obj_iter_with(extensions);
    while (auto *key = yyjson_obj_iter_next(&iter)) {
        auto *value = yyjson_obj_iter_get_val(key);
        const std::string name(yyjson_get_str(key), yyjson_get_len(key));
        if (!yyjson_is_str(value)) {
            error = "Invalid extension ABI: " + name;
            return false;
        }
        const std::string actual(yyjson_get_str(value), yyjson_get_len(value));
        if (actual.empty()) {
            error = "Empty native Mod extension ABI: " + name;
            return false;
        }
        std::string expected;
        if (name == "engine") {
            expected = std::string(BML_ENGINE_ABI_ID) + "-" + BML_BUILD_CONFIGURATION;
        } else if (name == "imgui") {
            expected = std::string(BML_IMGUI_ABI_ID) + "-" + BML_BUILD_CONFIGURATION;
        } else {
            error = "Unsupported native Mod ABI extension: " + name;
            return false;
        }
        if (actual != expected) {
            error = "Native Mod extension ABI mismatch for " + name + ": expected '" + expected +
                    "', got '" + actual + "'";
            return false;
        }
    }
    error.clear();
    return true;
}

std::shared_ptr<void> OpenNativeMod(const std::wstring &modulePath, std::string &error) {
    if (!ValidateModAbi(modulePath, error))
        return {};
#ifdef _WIN32
    if (!MatchesPeImage(modulePath, BML_TARGET_ARCH, false)) {
        error = "DLL format or architecture does not match " BML_TARGET_ARCH;
        return {};
    }
#endif
    auto module = Module::Open(utils::Utf16ToUtf8(modulePath), error);
    if (module && !module->Identity())
        error = "Loaded native Mod has no module identity";
    return RetainModule(module);
}
} // namespace BML::Platform
