#pragma once
#include <memory>
#include <string>
#include <string_view>

namespace BML::Platform {
// Checked before opening a module, so rejected artifacts cannot run constructors.
bool ExtractEmbeddedModAbiFromBytes(std::string_view bytes, std::string &contents, std::string &error);
bool ValidateModAbi(const std::wstring &modulePath, std::string &error);
std::shared_ptr<void> OpenNativeMod(const std::wstring &modulePath, std::string &error);
}
