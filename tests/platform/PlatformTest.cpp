#include "PathUtils.h"
#include "StringUtils.h"
#include "CryptoUtils.h"
#include "Platform/FileError.h"
#include "Platform/Module.h"
#include "Platform/ModAbi.h"
#include <zip.h>
#include <array>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <Windows.h>
#include <chrono>
#include <thread>
#else
#include <unistd.h>
#endif

static void Require(bool condition, const char *message) {
    if (!condition) throw std::runtime_error(message);
}

namespace {
void AppendU32LE(std::string &buf, std::uint32_t v) {
    for (int i = 0; i < 4; ++i) buf.push_back(static_cast<char>((v >> (i * 8)) & 0xFFu));
}

void AppendU64LE(std::string &buf, std::uint64_t v) {
    for (int i = 0; i < 8; ++i) buf.push_back(static_cast<char>((v >> (i * 8)) & 0xFFu));
}

void AppendU32BE(std::string &buf, std::uint32_t v) {
    for (int i = 3; i >= 0; --i) buf.push_back(static_cast<char>((v >> (i * 8)) & 0xFFu));
}

void AppendU64BE(std::string &buf, std::uint64_t v) {
    for (int i = 7; i >= 0; --i) buf.push_back(static_cast<char>((v >> (i * 8)) & 0xFFu));
}

void WriteU32LE(std::string &buf, std::size_t off, std::uint32_t v) {
    for (int i = 0; i < 4; ++i) buf[off + i] = static_cast<char>((v >> (i * 8)) & 0xFFu);
}

std::string MakeAbiRecord(std::string_view json, bool badMagic = false, std::uint32_t reserved = 0,
                          std::uint32_t lengthOverride = 0) {
    std::string rec;
    const char magic[8] = {'B', 'M', 'L', 'A', 'B', static_cast<char>(badMagic ? 'X' : 'I'), 0, 1};
    rec.append(magic, 8);
    AppendU32LE(rec, lengthOverride ? lengthOverride : static_cast<std::uint32_t>(json.size()));
    AppendU32LE(rec, reserved);
    rec.append(json);
    rec.push_back('\0');
    return rec;
}

std::string MakePeImage(bool is64, std::string_view record, std::uint32_t virtualSizeOverride = 0) {
    const std::uint32_t peOff = 0x40u;
    const std::uint16_t optSize = is64 ? 240u : 224u;
    const std::uint32_t rawOff = 0x200u;
    std::string img(rawOff, '\0');
    img[0] = 'M';
    img[1] = 'Z';
    WriteU32LE(img, 0x3Cu, peOff);
    img[peOff] = 'P';
    img[peOff + 1] = 'E';
    const std::uint16_t machine = is64 ? 0x8664u : 0x014Cu;
    img[peOff + 4] = static_cast<char>(machine & 0xFFu);
    img[peOff + 5] = static_cast<char>((machine >> 8) & 0xFFu);
    const std::uint16_t numSec = record.empty() ? 0u : 1u;
    img[peOff + 6] = static_cast<char>(numSec & 0xFFu);
    img[peOff + 20] = static_cast<char>(optSize & 0xFFu);
    img[peOff + 22] = 0x00;
    img[peOff + 23] = 0x20;
    const std::uint16_t magic = is64 ? 0x020Bu : 0x010Bu;
    img[peOff + 24] = static_cast<char>(magic & 0xFFu);
    img[peOff + 25] = static_cast<char>((magic >> 8) & 0xFFu);
    if (!record.empty()) {
        const std::size_t secOff = peOff + 24u + optSize;
        std::memcpy(img.data() + secOff, ".bmlabi\0", 8);
        const std::uint32_t vsize = virtualSizeOverride ? virtualSizeOverride : static_cast<std::uint32_t>(record.size());
        WriteU32LE(img, secOff + 8, vsize);
        WriteU32LE(img, secOff + 16, static_cast<std::uint32_t>(record.size()));
        WriteU32LE(img, secOff + 20, rawOff);
        img.append(record);
    }
    return img;
}

std::string MakeElfImage(bool is64, bool bigEndian, std::string_view record, bool shnXindex = false) {
    std::string strtab(1, '\0');
    const std::uint32_t shstrName = static_cast<std::uint32_t>(strtab.size());
    strtab.append(".shstrtab");
    strtab.push_back('\0');
    const std::uint32_t abiName = static_cast<std::uint32_t>(strtab.size());
    strtab.append(".bmlabi");
    strtab.push_back('\0');

    auto append32 = [&](std::string &b, std::uint32_t v) { bigEndian ? AppendU32BE(b, v) : AppendU32LE(b, v); };
    auto append64 = [&](std::string &b, std::uint64_t v) { bigEndian ? AppendU64BE(b, v) : AppendU64LE(b, v); };
    auto write16 = [&](std::string &b, std::size_t off, std::uint16_t v) {
        if (bigEndian) {
            b[off] = static_cast<char>((v >> 8) & 0xFFu);
            b[off + 1] = static_cast<char>(v & 0xFFu);
        } else {
            b[off] = static_cast<char>(v & 0xFFu);
            b[off + 1] = static_cast<char>((v >> 8) & 0xFFu);
        }
    };
    auto write32 = [&](std::string &b, std::size_t off, std::uint32_t v) {
        for (int i = 0; i < 4; ++i) {
            b[off + i] = static_cast<char>((v >> ((bigEndian ? 3 - i : i) * 8)) & 0xFFu);
        }
    };
    auto write64 = [&](std::string &b, std::size_t off, std::uint64_t v) {
        for (int i = 0; i < 8; ++i) {
            b[off + i] = static_cast<char>((v >> ((bigEndian ? 7 - i : i) * 8)) & 0xFFu);
        }
    };

    const std::size_t hdrSize = is64 ? 64u : 52u;
    std::string img(hdrSize, '\0');
    img[0] = '\x7f'; img[1] = 'E'; img[2] = 'L'; img[3] = 'F';
    img[4] = is64 ? 2 : 1;
    img[5] = bigEndian ? 2 : 1;
    img[6] = 1;
    write16(img, 16, 3);
    write16(img, 18, is64 ? 62 : 3);
    write32(img, 20, 1);

    const std::uint64_t strOff = img.size();
    img.append(strtab);
    const std::uint64_t abiOff = img.size();
    img.append(record);
    const std::uint64_t shOff = img.size();
    const std::uint16_t shNum = record.empty() ? 2u : 3u;
    const std::uint16_t shstrIdx = 1u;

    auto writeSh = [&](std::uint32_t name, std::uint32_t type, std::uint64_t off,
                       std::uint64_t sz, std::uint32_t link = 0) {
        append32(img, name);
        append32(img, type);
        if (is64) {
            append64(img, 0); append64(img, 0);
            append64(img, off); append64(img, sz);
            append32(img, link); append32(img, 0);
            append64(img, 1); append64(img, 0);
        } else {
            append32(img, 0); append32(img, 0);
            append32(img, static_cast<std::uint32_t>(off));
            append32(img, static_cast<std::uint32_t>(sz));
            append32(img, link); append32(img, 0);
            append32(img, 1); append32(img, 0);
        }
    };
    writeSh(0, 0, 0, shnXindex ? shNum : 0u, shnXindex ? shstrIdx : 0u);
    writeSh(shstrName, 3, strOff, strtab.size());
    if (!record.empty()) {
        writeSh(abiName, 1, abiOff, record.size());
    }
    if (is64) {
        write64(img, 40, shOff);
        write16(img, 58, 64);
        write16(img, 60, shnXindex ? 0u : shNum);
        write16(img, 62, shnXindex ? 0xFFFFu : shstrIdx);
    } else {
        write32(img, 32, static_cast<std::uint32_t>(shOff));
        write16(img, 46, 40);
        write16(img, 48, shnXindex ? 0u : shNum);
        write16(img, 50, shnXindex ? 0xFFFFu : shstrIdx);
    }
    return img;
}

std::string MakeThinMachO(bool is64, bool bigEndian, std::uint32_t cpuType, std::string_view record) {
    auto append32 = [&](std::string &b, std::uint32_t v) { bigEndian ? AppendU32BE(b, v) : AppendU32LE(b, v); };
    auto append64 = [&](std::string &b, std::uint64_t v) { bigEndian ? AppendU64BE(b, v) : AppendU64LE(b, v); };
    const std::uint32_t ncmds = record.empty() ? 0u : 1u;
    const std::uint32_t segHdr = is64 ? 72u : 56u;
    const std::uint32_t sectEnt = is64 ? 80u : 68u;
    const std::uint32_t cmdsize = record.empty() ? 0u : (segHdr + sectEnt);
    const std::uint32_t hdrSize = is64 ? 32u : 28u;
    const std::uint32_t secOff = hdrSize + cmdsize;
    std::string img;
    append32(img, is64 ? 0xFEEDFACFu : 0xFEEDFACEu);
    append32(img, cpuType);
    append32(img, 0);
    append32(img, 6u);
    append32(img, ncmds);
    append32(img, cmdsize);
    append32(img, 0);
    if (is64) append32(img, 0);
    if (!record.empty()) {
        append32(img, is64 ? 0x19u : 0x01u);
        append32(img, cmdsize);
        std::string seg(16, '\0');
        std::memcpy(seg.data(), "__TEXT", 6);
        img.append(seg);
        if (is64) {
            append64(img, 0); append64(img, 0x1000);
            append64(img, 0); append64(img, secOff + record.size());
        } else {
            append32(img, 0); append32(img, 0x1000);
            append32(img, 0); append32(img, secOff + static_cast<std::uint32_t>(record.size()));
        }
        append32(img, 5); append32(img, 5);
        append32(img, 1); append32(img, 0);
        std::string sect(16, '\0');
        std::memcpy(sect.data(), "__bmlabi", 8);
        img.append(sect);
        img.append(seg);
        if (is64) {
            append64(img, 0); append64(img, record.size());
            append32(img, secOff);
            append32(img, 2); append32(img, 0); append32(img, 0);
            append32(img, 0); append32(img, 0); append32(img, 0); append32(img, 0);
        } else {
            append32(img, 0); append32(img, static_cast<std::uint32_t>(record.size()));
            append32(img, secOff);
            append32(img, 2); append32(img, 0); append32(img, 0);
            append32(img, 0); append32(img, 0); append32(img, 0);
        }
        img.append(record);
    }
    return img;
}

std::string MakeFatMachO(std::string_view record, bool fat64 = false) {
    const std::string slice1 = MakeThinMachO(true, false, 0x01000007u, record);
    const std::string slice2 = MakeThinMachO(true, false, 0x0100000Cu, record);
    const std::uint32_t entrySize = fat64 ? 32u : 20u;
    const std::uint32_t off1 = 8u + 2u * entrySize;
    const std::uint32_t off2 = off1 + static_cast<std::uint32_t>(slice1.size());
    std::string img;
    AppendU32BE(img, fat64 ? 0xCAFEBABFu : 0xCAFEBABEu);
    AppendU32BE(img, 2u);
    auto writeArch = [&](std::uint32_t cpu, std::uint64_t off, std::uint64_t sz) {
        AppendU32BE(img, cpu);
        AppendU32BE(img, 0);
        if (fat64) {
            AppendU64BE(img, off);
            AppendU64BE(img, sz);
            AppendU32BE(img, 0);
            AppendU32BE(img, 0);
        } else {
            AppendU32BE(img, static_cast<std::uint32_t>(off));
            AppendU32BE(img, static_cast<std::uint32_t>(sz));
            AppendU32BE(img, 0);
        }
    };
    writeArch(0x01000007u, off1, slice1.size());
    writeArch(0x0100000Cu, off2, slice2.size());
    img.append(slice1);
    img.append(slice2);
    return img;
}
} // namespace

#ifdef _WIN32
static HANDLE OpenConfigReader(const std::wstring &path) {
    const HANDLE handle = ::CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ,
                                       nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    Require(handle != INVALID_HANDLE_VALUE, "open config reader without delete sharing");
    return handle;
}

static void CheckConfigPublication(const std::wstring &path, const std::wstring &directory) {
    using namespace std::chrono_literals;
    HANDLE reader = OpenConfigReader(path);
    std::uint32_t error = 0;
    const bool publishedWhileBusy = utils::WriteFileBytesAtomicW(path, "blocked", error);
    ::CloseHandle(reader);
    Require(!publishedWhileBusy && (error == ERROR_ACCESS_DENIED ||
            error == ERROR_SHARING_VIOLATION || error == ERROR_LOCK_VIOLATION),
            "Win32 denied publication while the reader holds the file");
    std::string content;
    Require(utils::ReadFileBytesW(path, content) && content == "after",
            "blocked publication preserves the original config");

    reader = OpenConfigReader(path);
    std::jthread closeReader([&] {
        const auto deadline = std::chrono::steady_clock::now() + 500ms;
        while (utils::ListFilesW(directory, L"config.txt.tmp-*").empty() &&
               std::chrono::steady_clock::now() < deadline)
            std::this_thread::sleep_for(1ms);
        std::this_thread::sleep_for(25ms);
        ::CloseHandle(reader);
    });
    Require(utils::WriteFileBytesAtomicW(path, "retried", error),
            "atomic config publication recovers after a transient reader");
    Require(utils::ReadFileBytesW(path, content) && content == "retried",
            "the complete config is visible after publication");
}
#endif

int main(int argc, char **argv) {
    std::wstring root;
    try {
        Require(argc == 3, "fixture path");
        const auto marker = utils::CreateTempFileW(L"bml-platform-");
        Require(!marker.empty(), "exclusive temporary file");
        root = marker + L".dir";
        Require(utils::CreateFileTreeW(root), "create test root");
        Require(utils::DeleteFileW(marker), "remove marker");
        const auto directory = utils::CombinePathW(root, L"\u4e2d\u6587-\U0001f3ae");
        Require(utils::CreateFileTreeW(directory), "Unicode directory");
        const auto path = utils::CombinePathW(directory, L"config.txt");
        std::uint32_t error = 0;
        Require(utils::WriteFileBytesAtomicW(path, "before", error, false), "publish new config");
        Require(!utils::WriteFileBytesAtomicW(path, "clobber", error, false), "must not replace existing config");
        Require(error == BML::Platform::FileError::FileExists || error == BML::Platform::FileError::AlreadyExists, "existing-file error");
        std::string bytes;
        Require(utils::ReadFileBytesW(path, bytes) && bytes == "before", "failed publication preserves config");
        Require(utils::WriteFileBytesAtomicW(path, "after", error), "replace config");
        Require(utils::ReadFileBytesW(path, bytes) && bytes == "after", "replacement data");
#ifdef _WIN32
        CheckConfigPublication(path, directory);
#endif
        Require(utils::WriteFileBytesAtomicW(path, {}, error), "empty config");
        Require(utils::ReadFileBytesW(path, bytes) && bytes.empty(), "read empty config");
        const auto fileNames = utils::ListFilesW(directory);
        if (fileNames.size() != 1)
            for (const auto &name : fileNames)
                std::cerr << utils::Utf16ToUtf8(name) << '\n';
        Require(fileNames.size() == 1 && fileNames.front() == L"config.txt", "temporary files cleaned");
        Require(!utils::ReadFileBytesW(path + L".missing", bytes, error) && error == BML::Platform::FileError::NotFound, "missing-file classification");
        Require(!utils::WriteFileBytesAtomicW(utils::CombinePathW(root, L"absent/file"), "x", error), "missing parent write fails");
        std::wstring resolved;
        Require(utils::TryGetFinalPathInsideRootW(path, root, resolved), "physical containment");
        Require(!utils::IsPathInsideRootW(root + L"-sibling", root), "root prefix is not containment");
        Require(utils::MakeRelativePathW(path, directory) == L"config.txt", "relative file");
        Require(utils::MakeRelativePathW(directory, utils::CombinePathW(directory, L"child")) == L"..", "relative ancestor");
        Require(utils::Sha256Hex("abc") == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad", "SHA256 known vector");
        Require(utils::WriteFileBytesAtomicW(path, "abc", error), "hash fixture");
        Require(utils::Sha256FileHex(path) == utils::Sha256Hex("abc"), "SDL streaming hash");
        const auto archive = utils::CombinePathW(root, L"good.zip");
        zip_t *zip = zip_open(utils::Utf16ToUtf8(archive).c_str(), 0, 'w');
        Require(zip != nullptr, "create zip fixture");
        Require(zip_entry_open(zip, "nested/resource.txt") == 0 && zip_entry_write(zip, "hello", 5) == 0, "zip resource");
        zip_entry_close(zip);
        Require(zip_entry_open(zip, "empty/") == 0, "empty ZIP directory");
        zip_entry_close(zip); zip_close(zip);
        const auto unpack = utils::CombinePathW(root, L"unpacked");
        Require(utils::ExtractZipW(archive, unpack), "SDL zip extraction");
        Require(utils::DirectoryExistsW(utils::CombinePathW(unpack, L"empty")), "preserve empty ZIP directory");
        Require(utils::ReadFileBytesW(utils::CombinePathW(unpack, L"nested/resource.txt"), bytes) && bytes == "hello", "extracted data");
        zip = zip_open(utils::Utf16ToUtf8(archive).c_str(), 0, 'w');
        Require(zip != nullptr, "create traversal fixture");
        zip_entry_open(zip, "../escaped.txt"); zip_entry_write(zip, "bad", 3); zip_entry_close(zip); zip_close(zip);
        Require(!utils::ExtractZipW(archive, unpack), "reject traversal");
        Require(!utils::PathExistsW(utils::CombinePathW(root, L"escaped.txt")), "no traversal output");
#ifndef _WIN32
        const auto alias = utils::CombinePathW(directory, L"outside");
        Require(::symlink("/tmp", utils::Utf16ToUtf8(alias).c_str()) == 0, "symlink fixture");
        Require(!utils::TryGetFinalPathInsideRootW(alias, root, resolved), "reject symlink escape");
#endif
        std::string descriptor;
        Require(utils::ReadFileBytesUtf8(argv[2], descriptor), "host ABI descriptor");
        descriptor.insert(descriptor.rfind('}'), ",\"extensions\":{}");
        const auto modPath = utils::CombinePathW(root, L"example.bmodp");
        std::string abiError;
        std::string extracted;
        const std::string emptyRecord;
        const std::string validRecord = MakeAbiRecord(descriptor);
        Require(utils::WriteFileBytesAtomicW(modPath, MakePeImage(true, emptyRecord), error), "write missing-section PE");
        Require(!BML::Platform::ValidateModAbi(modPath, abiError), "missing embedded ABI rejected");
        Require(!BML::Platform::ExtractEmbeddedModAbiFromBytes("MZshort", extracted, abiError) && !abiError.empty(), "short MZ sets error");
        for (const auto &image : {
                 MakePeImage(false, validRecord),
                 MakePeImage(true, validRecord),
                 MakePeImage(true, validRecord + std::string(128, '\0'), static_cast<std::uint32_t>(validRecord.size())),
                 MakeElfImage(false, false, validRecord),
                 MakeElfImage(true, false, validRecord),
                 MakeElfImage(true, true, validRecord),
                 MakeElfImage(true, false, validRecord, true),
                 MakeThinMachO(false, false, 0x00000007u, validRecord),
                 MakeThinMachO(true, false, 0x0100000Cu, validRecord),
                 MakeThinMachO(true, true, 0x0100000Cu, validRecord),
                 MakeFatMachO(validRecord, false),
                 MakeFatMachO(validRecord, true),
             }) {
            Require(utils::WriteFileBytesAtomicW(modPath, image, error), "write valid ABI image");
            Require(BML::Platform::ValidateModAbi(modPath, abiError), abiError.c_str());
        }
        Require(utils::WriteFileBytesAtomicW(modPath, MakePeImage(true, validRecord, static_cast<std::uint32_t>(validRecord.size() - 4u)), error), "write VirtualSize-truncated PE");
        Require(!BML::Platform::ValidateModAbi(modPath, abiError), "VirtualSize-truncated PE rejected");

        std::string schema1 = descriptor;
        const auto schemaAt = schema1.find("\"schema\":2");
        Require(schemaAt != std::string::npos, "schema field");
        schema1.replace(schemaAt, sizeof("\"schema\":2") - 1, "\"schema\":1");
        Require(utils::WriteFileBytesAtomicW(modPath, MakeElfImage(true, false, MakeAbiRecord(schema1)), error), "write schema 1 ABI");
        Require(!BML::Platform::ValidateModAbi(modPath, abiError) && abiError.find("Old native Mod ABI") != std::string::npos, "schema 1 rejected with migration message");

        std::string wrongRuntime = descriptor;
        const auto runtimeAt = wrongRuntime.find("\"runtime\":\"");
        Require(runtimeAt != std::string::npos, "runtime descriptor");
        const auto value = runtimeAt + sizeof("\"runtime\":\"") - 1;
        wrongRuntime.replace(value, wrongRuntime.find('"', value) - value, "wrong");
        Require(utils::WriteFileBytesAtomicW(modPath, MakeElfImage(true, false, MakeAbiRecord(wrongRuntime)), error), "write wrong runtime ABI");
        Require(!BML::Platform::ValidateModAbi(modPath, abiError) && abiError.find("runtime") != std::string::npos, "wrong runtime rejected");
        Require(utils::WriteFileBytesAtomicW(modPath, MakePeImage(true, MakeAbiRecord("{")), error), "write malformed ABI");
        Require(!BML::Platform::ValidateModAbi(modPath, abiError), "malformed ABI rejected");
        Require(utils::WriteFileBytesAtomicW(modPath, MakePeImage(true, MakeAbiRecord(descriptor, true)), error), "write bad magic ABI");
        Require(!BML::Platform::ValidateModAbi(modPath, abiError), "bad magic rejected");
        Require(utils::WriteFileBytesAtomicW(modPath, MakeElfImage(true, false, MakeAbiRecord(descriptor, false, 1u)), error), "write non-zero reserved ABI");
        Require(!BML::Platform::ValidateModAbi(modPath, abiError), "non-zero reserved rejected");
        Require(utils::WriteFileBytesAtomicW(modPath, MakeThinMachO(true, false, 0x0100000Cu, MakeAbiRecord(descriptor, false, 0u, 99999u)), error), "write oversized length ABI");
        Require(!BML::Platform::ValidateModAbi(modPath, abiError), "oversized length rejected");
        for (const auto &sample : {MakePeImage(false, validRecord), MakeElfImage(true, false, validRecord), MakeFatMachO(validRecord, true)}) {
            for (std::size_t cut = 0; cut < sample.size(); cut += 17) {
                (void)BML::Platform::ExtractEmbeddedModAbiFromBytes(std::string_view(sample.data(), cut), extracted, abiError);
            }
        }
        std::string loadError;
        const auto first = BML::Platform::Module::Open(argv[1], loadError);
        const auto second = BML::Platform::Module::Open(argv[1], loadError);
        Require(first && second, loadError.c_str());
        auto entry = first->Symbol("BML_GetModInterface");
        Require(entry && first->Identity() == second->Identity(), "duplicate loads share identity");
        Require(first->Identity() == BML::Platform::ModuleFromAddress(entry), "address ownership");
        Require(reinterpret_cast<int (*)()>(entry)() == 42, "native call");
        Require(!first->Symbol("missing_symbol"), "missing symbol");
        auto reference = BML::Platform::RetainModule(first);
        Require(reference.get() == first->Identity(), "registry uses image identity");
        Require(BML::Platform::ModuleSymbol(reference, "BML_GetModInterface") == entry, "symbol lookup uses retained load handle");
        Require(utils::DeleteDirectoryW(root), "cleanup without following symlinks");
        std::cout << "SDL filesystem, module identity and crypto contracts passed\n";
        return 0;
    } catch (const std::exception &error) {
        std::cerr << error.what() << '\n';
        if (!root.empty()) utils::DeleteDirectoryW(root);
        return 1;
    }
}
