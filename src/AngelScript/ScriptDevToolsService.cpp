#include "ScriptDevToolsService.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <ctime>
#include <iomanip>
#include <sstream>
#include <unordered_map>
#include <unordered_set>
#include <utility>

#include "imgui.h"
#ifdef IMGUI_ENABLE_TEST_ENGINE
#include "imgui_internal.h"
#endif

#include "CKAngelScriptAdapter.h"
#include "Loader/ModDefinitionValidation.h"
#include "Loader/ModContext.h"
#include "ScriptLibraryRegistry.h"
#include "ScriptLibraryServices.h"
#include "ScriptLibraryTools.h"
#include "ScriptModHotReloadService.h"
#include "ScriptModRuntime.h"
#include "ScriptSourceSnapshotBuilder.h"
#include "Utils/PathUtils.h"
#include "Utils/StringUtils.h"

namespace BML {

namespace {

void RegisterTextTestLandmark(const char *label) {
#ifdef IMGUI_ENABLE_TEST_ENGINE
    ImGuiWindow *window = ImGui::GetCurrentWindow();
    const ImGuiID id = window->GetID(label);
    const ImRect bounds(ImGui::GetItemRectMin(), ImGui::GetItemRectMax());
    if (ImGui::ItemAdd(bounds, id)) {
        ImGuiContext &g = *GImGui;
        IMGUI_TEST_ENGINE_ITEM_INFO(id, label, g.LastItemData.StatusFlags);
    }
#else
    (void) label;
#endif
}

enum LogColumn {
    LogColumnSequence = 0,
    LogColumnTime,
    LogColumnLevel,
    LogColumnSource,
    LogColumnAttempt,
    LogColumnCode,
    LogColumnMessage,
    LogColumnCount,
};

struct LogColumnSpec {
    const char *Label;
    ImGuiTableColumnFlags Flags;
    float Width;
};

const LogColumnSpec kLogColumns[LogColumnCount] = {
    {"#", ImGuiTableColumnFlags_WidthFixed | ImGuiTableColumnFlags_DefaultSort |
              ImGuiTableColumnFlags_PreferSortDescending,
     52.0f},
    {"time", ImGuiTableColumnFlags_WidthFixed, 92.0f},
    {"level", ImGuiTableColumnFlags_WidthFixed, 64.0f},
    {"source", ImGuiTableColumnFlags_WidthFixed, 145.0f},
    {"reload", ImGuiTableColumnFlags_WidthFixed, 72.0f},
    {"event code", ImGuiTableColumnFlags_WidthFixed, 185.0f},
    {"message", ImGuiTableColumnFlags_WidthStretch, 0.0f},
};

const char *kLogSeverityFilters[] = {"", "info", "warn", "error"};

uint64_t NowMs() {
    using namespace std::chrono;
    return static_cast<uint64_t>(duration_cast<milliseconds>(system_clock::now().time_since_epoch()).count());
}

std::string FormatTimestamp(uint64_t timestampMs) {
    const std::time_t seconds = static_cast<std::time_t>(timestampMs / 1000);
    std::tm localTime{};
#if defined(_WIN32)
    localtime_s(&localTime, &seconds);
#else
    localtime_r(&seconds, &localTime);
#endif
    std::ostringstream stream;
    stream << std::put_time(&localTime, "%H:%M:%S") << '.'
           << std::setw(3) << std::setfill('0') << (timestampMs % 1000);
    return stream.str();
}

std::string SourceKindToString(ScriptModEntrySourceKind kind) {
    switch (kind) {
    case ScriptModEntrySourceKind::SingleFile:
        return "file";
    case ScriptModEntrySourceKind::ZipPackage:
        return "zip";
    case ScriptModEntrySourceKind::Directory:
    default:
        return "directory";
    }
}

std::string BaseNameUtf8(const std::string &path) {
    const size_t slash = path.find_last_of("\\/");
    return slash == std::string::npos ? path : path.substr(slash + 1);
}

bool StartsWithParentTraversal(const std::string &path) {
    return path == ".." ||
           path.rfind("..\\", 0) == 0 ||
           path.rfind("../", 0) == 0;
}

std::string ModsRootUtf8(ModContext *context) {
    if (!context)
        return {};
    const char *loaderDir = context->GetDirectoryUtf8(BML_DIR_LOADER);
    if (!loaderDir || !loaderDir[0])
        return {};
    return utils::CombinePathUtf8(loaderDir, "Mods");
}

std::string DisplayScriptPath(ModContext *context, const std::string &path) {
    if (path.empty())
        return {};
    if (path.find('\\') == std::string::npos && path.find('/') == std::string::npos)
        return path;
    if (!utils::IsAbsolutePathUtf8(path))
        return path;

    const std::string modsRoot = ModsRootUtf8(context);
    if (!modsRoot.empty()) {
        const std::string relative = utils::MakeRelativePathUtf8(path, modsRoot);
        if (!relative.empty() &&
            relative != "." &&
            !StartsWithParentTraversal(relative) &&
            !utils::IsAbsolutePathUtf8(relative)) {
            return relative;
        }
    }

    return BaseNameUtf8(path);
}

std::string ShortHash(const std::string &hash) {
    constexpr size_t kVisibleHashChars = 12;
    if (hash.size() <= kVisibleHashChars)
        return hash;
    return hash.substr(0, kVisibleHashChars);
}

std::vector<const ScriptModSnapshot *> MakeLoadOrderSnapshotView(const std::vector<ScriptModSnapshot> &snapshots) {
    std::vector<const ScriptModSnapshot *> ordered;
    ordered.reserve(snapshots.size());
    for (const ScriptModSnapshot &snapshot : snapshots)
        ordered.push_back(&snapshot);
    std::sort(ordered.begin(), ordered.end(), [](const ScriptModSnapshot *left,
                                                 const ScriptModSnapshot *right) {
        if (left->LoadOrder == right->LoadOrder)
            return left->Id < right->Id;
        return left->LoadOrder < right->LoadOrder;
    });
    return ordered;
}

std::string Hex64(unsigned long long value) {
    std::ostringstream stream;
    stream << "0x"
           << std::hex
           << std::setw(16)
           << std::setfill('0')
           << value;
    return stream.str();
}

const char *ModuleKindName(CKAS_MODULEKIND kind) {
    switch (kind) {
    case CKAS_MODULEKIND_SOURCE:
        return "source";
    case CKAS_MODULEKIND_BYTECODE:
        return "bytecode";
    case CKAS_MODULEKIND_UNKNOWN:
    default:
        return "unknown";
    }
}

void ReplaceAll(std::string &text, const std::string &from, const std::string &to) {
    if (from.empty())
        return;
    size_t pos = 0;
    while ((pos = text.find(from, pos)) != std::string::npos) {
        text.replace(pos, from.size(), to);
        pos += to.size();
    }
}

void ReplaceModsRoot(ModContext *context, std::string &text) {
    const std::string modsRoot = ModsRootUtf8(context);
    if (modsRoot.empty())
        return;
    ReplaceAll(text, modsRoot + "\\", "");
    ReplaceAll(text, modsRoot + "/", "");
    std::string slashRoot = modsRoot;
    std::replace(slashRoot.begin(), slashRoot.end(), '\\', '/');
    if (slashRoot != modsRoot)
        ReplaceAll(text, slashRoot + "/", "");
    const std::string normalizedRoot = utils::NormalizePathUtf8(modsRoot);
    if (normalizedRoot != modsRoot) {
        ReplaceAll(text, normalizedRoot + "\\", "");
        ReplaceAll(text, normalizedRoot + "/", "");
        std::string normalizedSlashRoot = normalizedRoot;
        std::replace(normalizedSlashRoot.begin(), normalizedSlashRoot.end(), '\\', '/');
        if (normalizedSlashRoot != normalizedRoot)
            ReplaceAll(text, normalizedSlashRoot + "/", "");
    }
}

std::string SanitizeDiagnosticText(ModContext *context, std::string text, const std::string &entryPath) {
    if (!entryPath.empty())
        ReplaceAll(text, entryPath, DisplayScriptPath(context, entryPath));
    ReplaceModsRoot(context, text);
    return text;
}

std::string DisplayEventFieldValue(ModContext *context, const ScriptDevEvent &event, const ScriptDevEventField &field) {
    return SanitizeDiagnosticText(context, field.Value, event.SourcePath);
}

std::string DisplayEventMessage(ModContext *context, const ScriptDevEvent &event) {
    return SanitizeDiagnosticText(context, event.Message, event.SourcePath);
}

std::string FirstDiagnosticLine(const std::string &text) {
    const size_t end = text.find_first_of("\r\n");
    return end == std::string::npos ? text : text.substr(0, end);
}

bool HasDiagnosticContent(const ScriptDiagnostic &diagnostic, const std::string &fallbackText) {
    return diagnostic.Status != CKAS_OK ||
           diagnostic.AngelScriptCode != 0 ||
           !diagnostic.Message.empty() ||
           !diagnostic.RawMessage.empty() ||
           !diagnostic.StackTrace.empty() ||
           !diagnostic.EntryPath.empty() ||
           !fallbackText.empty();
}

ScriptDiagnosticSnapshot MakeDiagnosticSnapshot(ModContext *context,
                                                const ScriptDiagnostic &diagnostic,
                                                const std::string &fallbackText) {
    ScriptDiagnosticSnapshot snapshot;
    snapshot.Present = HasDiagnosticContent(diagnostic, fallbackText);
    if (!snapshot.Present)
        return snapshot;

    snapshot.Phase = ScriptDiagnosticPhaseName(diagnostic.Phase);
    snapshot.Status = CKAngelScriptAdapter::StatusName(diagnostic.Status);
    snapshot.AngelScriptCode = diagnostic.AngelScriptCode;
    snapshot.EntryFile = DisplayScriptPath(context, diagnostic.EntryPath);
    snapshot.Summary = diagnostic.Message.empty()
                           ? SanitizeDiagnosticText(context, FirstDiagnosticLine(fallbackText), diagnostic.EntryPath)
                           : diagnostic.Message;
    snapshot.RawMessage = SanitizeDiagnosticText(context, diagnostic.RawMessage, diagnostic.EntryPath);
    snapshot.StackTrace = SanitizeDiagnosticText(context, diagnostic.StackTrace, diagnostic.EntryPath);
    snapshot.CompilerMessages.reserve(diagnostic.CompilerMessages.size());
    for (ScriptCompilerMessage message : diagnostic.CompilerMessages) {
        message.Section = DisplayScriptPath(context, message.Section);
        snapshot.CompilerMessages.push_back(std::move(message));
    }
    return snapshot;
}

std::string EffectiveReloadPolicy(const ScriptMod *mod) {
    if (!mod)
        return "manual";
    ScriptModReloadPolicy policy = ParseScriptModReloadPolicy(mod->GetDefinition().ReloadPolicy);
    if (policy == ScriptModReloadPolicy::Default) {
        policy = mod->GetEntry().SourceKind == ScriptModEntrySourceKind::ZipPackage
                     ? ScriptModReloadPolicy::Manual
                     : ScriptModReloadPolicy::Auto;
    }
    return ToString(policy);
}

int CompareText(const std::string &left, const std::string &right) {
    if (left < right)
        return -1;
    if (right < left)
        return 1;
    return 0;
}

int CompareLogs(const ScriptDevEvent &left, const ScriptDevEvent &right, int column) {
    switch (column) {
    case LogColumnSequence:
        return left.Sequence < right.Sequence ? -1 : (right.Sequence < left.Sequence ? 1 : 0);
    case LogColumnTime:
        return left.TimestampMs < right.TimestampMs ? -1 : (right.TimestampMs < left.TimestampMs ? 1 : 0);
    case LogColumnLevel:
        return static_cast<int>(left.Severity) - static_cast<int>(right.Severity);
    case LogColumnSource:
        return CompareText(ScriptDevLogSource(left), ScriptDevLogSource(right));
    case LogColumnAttempt:
        return left.ReloadAttemptId < right.ReloadAttemptId ? -1 : (right.ReloadAttemptId < left.ReloadAttemptId ? 1 : 0);
    case LogColumnCode:
        return CompareText(left.Code, right.Code);
    case LogColumnMessage:
        return CompareText(left.Message, right.Message);
    default:
        return 0;
    }
}

int LogColumnFromSortSpec(const ImGuiTableColumnSortSpecs &spec) {
    if (spec.ColumnUserID > 0) {
        const int column = static_cast<int>(spec.ColumnUserID - 1);
        if (column >= 0 && column < LogColumnCount)
            return column;
    }
    if (spec.ColumnIndex >= 0 && spec.ColumnIndex < LogColumnCount)
        return spec.ColumnIndex;
    return LogColumnSequence;
}

std::string LogSortSpecsKey(const ImGuiTableSortSpecs *sortSpecs) {
    if (!sortSpecs || sortSpecs->SpecsCount <= 0)
        return {};

    std::ostringstream stream;
    for (int i = 0; i < sortSpecs->SpecsCount; ++i) {
        const ImGuiTableColumnSortSpecs &spec = sortSpecs->Specs[i];
        if (i != 0)
            stream << ';';
        stream << LogColumnFromSortSpec(spec)
               << ':'
               << static_cast<int>(spec.SortDirection)
               << ':'
               << static_cast<int>(spec.SortOrder);
    }
    return stream.str();
}

void SortLogs(std::vector<ScriptDevEvent> &logs, const ImGuiTableSortSpecs *sortSpecs) {
    if (!sortSpecs || sortSpecs->SpecsCount <= 0)
        return;

    std::stable_sort(logs.begin(), logs.end(), [sortSpecs](const ScriptDevEvent &left, const ScriptDevEvent &right) {
        for (int i = 0; i < sortSpecs->SpecsCount; ++i) {
            const ImGuiTableColumnSortSpecs &spec = sortSpecs->Specs[i];
            int cmp = CompareLogs(left, right, LogColumnFromSortSpec(spec));
            if (cmp == 0)
                continue;
            if (spec.SortDirection == ImGuiSortDirection_Descending)
                cmp = -cmp;
            return cmp < 0;
        }
        return left.Sequence < right.Sequence;
    });
}

ImGuiTableColumnFlags LogColumnFlags(int column, const bool *visible) {
    return kLogColumns[column].Flags | (visible[column] ? 0 : ImGuiTableColumnFlags_Disabled);
}

float LogColumnDefaultWidth(int column) {
    if (kLogColumns[column].Flags & ImGuiTableColumnFlags_WidthStretch)
        return kLogColumns[column].Width;

    const ImGuiStyle &style = ImGui::GetStyle();
    const float headerWidth = ImGui::CalcTextSize(kLogColumns[column].Label).x +
                              style.CellPadding.x * 2.0f +
                              ImGui::GetFrameHeight();
    return std::max(kLogColumns[column].Width, headerWidth);
}

void SetNextItemWidthToLineEnd() {
    ImGui::SetNextItemWidth(std::max(1.0f, ImGui::GetContentRegionAvail().x));
}

void SetupLogColumns(const bool *visible) {
    for (int column = 0; column < LogColumnCount; ++column)
        ImGui::TableSetupColumn(kLogColumns[column].Label,
                                LogColumnFlags(column, visible),
                                LogColumnDefaultWidth(column),
                                static_cast<ImGuiID>(column + 1));
}

std::string LogCellText(ModContext *context, const ScriptDevEvent &event, int column) {
    switch (column) {
    case LogColumnSequence:
        return std::to_string(event.Sequence);
    case LogColumnTime:
        return FormatTimestamp(event.TimestampMs);
    case LogColumnLevel:
        return ToString(event.Severity);
    case LogColumnSource:
        return DisplayScriptPath(context, ScriptDevLogSource(event));
    case LogColumnAttempt:
        return event.ReloadAttemptId == 0 ? "" : std::to_string(event.ReloadAttemptId);
    case LogColumnCode:
        return event.Code;
    case LogColumnMessage:
        return DisplayEventMessage(context, event);
    default:
        return {};
    }
}

ImVec4 SeverityColor(ScriptDevEventSeverity severity) {
    switch (severity) {
    case ScriptDevEventSeverity::Warn:
        return ImVec4(0.92f, 0.76f, 0.34f, 1.0f);
    case ScriptDevEventSeverity::Error:
        return ImVec4(0.92f, 0.36f, 0.34f, 1.0f);
    case ScriptDevEventSeverity::Info:
    default:
        return ImVec4(0.78f, 0.82f, 0.86f, 1.0f);
    }
}

ImVec4 StateColor(const std::string &state) {
    if (state == "failed" || state == "partially_released")
        return ImVec4(0.92f, 0.36f, 0.34f, 1.0f);
    if (state == "reloading")
        return ImVec4(0.50f, 0.62f, 0.70f, 1.0f);
    if (state == "loaded")
        return ImVec4(0.48f, 0.74f, 0.48f, 1.0f);
    return ImVec4(0.72f, 0.72f, 0.72f, 1.0f);
}

ImVec4 ModListTextColor(const std::string &state) {
    if (state == "failed" || state == "partially_released")
        return ImVec4(0.92f, 0.36f, 0.34f, 1.0f);
    if (state == "reloading")
        return ImVec4(0.70f, 0.77f, 0.82f, 1.0f);
    return ImGui::GetStyleColorVec4(ImGuiCol_Text);
}

ImVec4 CompilerMessageColor(CKAS_MESSAGETYPE type) {
    switch (type) {
    case CKAS_MESSAGE_ERROR:
        return SeverityColor(ScriptDevEventSeverity::Error);
    case CKAS_MESSAGE_WARNING:
        return SeverityColor(ScriptDevEventSeverity::Warn);
    case CKAS_MESSAGE_INFORMATION:
    default:
        return SeverityColor(ScriptDevEventSeverity::Info);
    }
}

bool HasDiagnosticDetails(const ScriptDiagnosticSnapshot &diagnostic) {
    return !diagnostic.RawMessage.empty() || !diagnostic.StackTrace.empty();
}

void AppendDiagnosticLines(std::vector<std::string> &lines,
                           const std::string &label,
                           const ScriptDiagnosticSnapshot &diagnostic) {
    lines.push_back("  " + label + ":");
    if (!diagnostic.Present) {
        lines.push_back("    none");
        return;
    }

    lines.push_back("    summary=" + diagnostic.Summary);
    lines.push_back("    phase=" + diagnostic.Phase + " status=" + diagnostic.Status);
    if (diagnostic.AngelScriptCode != 0)
        lines.push_back("    asCode=" + std::to_string(diagnostic.AngelScriptCode));
    if (!diagnostic.EntryFile.empty())
        lines.push_back("    entry=" + diagnostic.EntryFile);
    if (!diagnostic.CompilerMessages.empty()) {
        lines.push_back("    compiler:");
        for (const ScriptCompilerMessage &message : diagnostic.CompilerMessages) {
            std::ostringstream stream;
            stream << "      " << ScriptCompilerMessageTypeName(message.Type);
            if (!message.Section.empty())
                stream << ' ' << message.Section;
            if (message.Row != 0 || message.Column != 0)
                stream << ':' << message.Row << ':' << message.Column;
            if (!message.Message.empty())
                stream << " - " << message.Message;
            lines.push_back(stream.str());
        }
    }
    if (HasDiagnosticDetails(diagnostic))
        lines.push_back("    raw output available in the Logs panel");
}

void AppendIndentedDiagnosticLines(std::vector<std::string> &lines,
                                   const std::string &indent,
                                   const std::string &label,
                                   const ScriptDiagnosticSnapshot &diagnostic) {
    std::vector<std::string> diagnosticLines;
    AppendDiagnosticLines(diagnosticLines, label, diagnostic);
    for (std::string &line : diagnosticLines)
        lines.push_back(indent + line);
}

void AppendRuntimeModuleLines(std::vector<std::string> &lines,
                              const std::string &indent,
                              const std::string &label,
                              const ScriptRuntimeModuleInfo &module,
                              const ScriptDiagnosticSnapshot &diagnostic) {
    lines.push_back(indent + label + ":");
    const std::string childIndent = indent + "  ";
    if (!module.ModuleLoaded) {
        lines.push_back(childIndent + "none");
        return;
    }

    const ScriptRuntimeModuleFingerprintInfo &fingerprint = module.Fingerprint;
    std::ostringstream summary;
    summary << childIndent << "name=" << module.ModuleName;
    if (fingerprint.Present) {
        summary << " kind=" << ModuleKindName(fingerprint.Kind)
                << " generation=" << fingerprint.Generation
                << " ckasApi=" << fingerprint.ApiVersion
                << " fingerprint=" << Hex64(fingerprint.CombinedHash);
    }
    lines.push_back(summary.str());

    if (!fingerprint.AngelScriptVersion.empty()) {
        lines.push_back(childIndent + "angelscript=" + fingerprint.AngelScriptVersion +
                        (fingerprint.AngelScriptOptions.empty()
                             ? std::string()
                             : " options=" + fingerprint.AngelScriptOptions));
    }
    if (fingerprint.Present) {
        lines.push_back(childIndent + "hashes source=" + Hex64(fingerprint.SourceHash) +
                        " include=" + Hex64(fingerprint.IncludeHash) +
                        " declaredImports=" + Hex64(fingerprint.DeclaredImportHash) +
                        " boundImports=" + Hex64(fingerprint.BoundImportHash));
    }
    if (diagnostic.Present)
        AppendIndentedDiagnosticLines(lines, indent, "module diagnostic", diagnostic);

    lines.push_back(childIndent + "declared imports:");
    for (const ScriptRuntimeImportInfo &item : module.DeclaredImports) {
        lines.push_back(childIndent + "  #" + std::to_string(item.Index) +
                        " from=" + (item.SourceModuleName.empty() ? "<default>" : item.SourceModuleName) +
                        " decl=\"" + item.Declaration + "\"");
    }
    if (module.DeclaredImports.empty())
        lines.push_back(childIndent + "  none");

    lines.push_back(childIndent + "bound imports:");
    for (const ScriptRuntimeBoundImportInfo &item : module.BoundImports) {
        lines.push_back(childIndent + "  " + item.ImportModuleName +
                        "#" + std::to_string(item.ImportIndex) +
                        " -> " + item.SourceModuleName +
                        " decl=\"" + item.FunctionDecl + "\"");
    }
    if (module.BoundImports.empty())
        lines.push_back(childIndent + "  none");

    lines.push_back(childIndent + "ckas include graph:");
    for (const ScriptRuntimeIncludeInfo &edge : module.IncludeEdges) {
        lines.push_back(childIndent + "  " + edge.FromSection +
                        " -> " + edge.ToSection +
                        (edge.ResolvedFromSnapshot ? " snapshot=yes" : " snapshot=no"));
    }
    if (module.IncludeEdges.empty())
        lines.push_back(childIndent + "  none");
}

void DrawDiagnosticMetaRow(const char *label, const std::string &value) {
    ImGui::TableNextRow();
    ImGui::TableNextColumn();
    ImGui::TextDisabled("%s", label);
    ImGui::TableNextColumn();
    ImGui::TextWrapped("%s", value.empty() ? "-" : value.c_str());
}

void DrawCompilerMessages(const char *id, const ScriptDiagnosticSnapshot &diagnostic) {
    if (diagnostic.CompilerMessages.empty())
        return;

    ImGui::Spacing();
    ImGui::TextDisabled("Compiler messages");
    const ImGuiStyle &style = ImGui::GetStyle();
    const ImGuiTableFlags flags = ImGuiTableFlags_RowBg |
                                  ImGuiTableFlags_BordersInnerV |
                                  ImGuiTableFlags_Resizable |
                                  ImGuiTableFlags_ScrollY;
    const float rowHeight = ImGui::GetTextLineHeightWithSpacing() + style.CellPadding.y * 2.0f;
    const float tableHeight = std::min(280.0f,
                                       std::max(118.0f,
                                                rowHeight * (static_cast<float>(diagnostic.CompilerMessages.size()) + 1.5f)));
    if (ImGui::BeginTable(id, 5, flags, ImVec2(0.0f, tableHeight))) {
        ImGui::TableSetupScrollFreeze(0, 1);
        ImGui::TableSetupColumn("level", ImGuiTableColumnFlags_WidthFixed, 70.0f);
        ImGui::TableSetupColumn("file", ImGuiTableColumnFlags_WidthFixed, 150.0f);
        ImGui::TableSetupColumn("line", ImGuiTableColumnFlags_WidthFixed, 56.0f);
        ImGui::TableSetupColumn("col", ImGuiTableColumnFlags_WidthFixed, 48.0f);
        ImGui::TableSetupColumn("message", ImGuiTableColumnFlags_WidthStretch);
        ImGui::TableHeadersRow();
        for (const ScriptCompilerMessage &message : diagnostic.CompilerMessages) {
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::TextColored(CompilerMessageColor(message.Type), "%s", ScriptCompilerMessageTypeName(message.Type));
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(message.Section.empty() ? "-" : message.Section.c_str());
            ImGui::TableNextColumn();
            if (message.Row > 0)
                ImGui::Text("%d", message.Row);
            else
                ImGui::TextUnformatted("-");
            ImGui::TableNextColumn();
            if (message.Column > 0)
                ImGui::Text("%d", message.Column);
            else
                ImGui::TextUnformatted("-");
            ImGui::TableNextColumn();
            ImGui::TextWrapped("%s", message.Message.empty() ? "-" : message.Message.c_str());
        }
        ImGui::EndTable();
    }
}

void DrawDiagnosticBlock(const char *title, const ScriptDiagnosticSnapshot &diagnostic) {
    ImGui::TextUnformatted(title);
    if (!diagnostic.Present) {
        ImGui::SameLine();
        ImGui::TextDisabled("none");
        return;
    }

    if (ImGui::BeginTable(title, 2, ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_RowBg)) {
        ImGui::TableSetupColumn("field", ImGuiTableColumnFlags_WidthFixed, 96.0f);
        ImGui::TableSetupColumn("value", ImGuiTableColumnFlags_WidthStretch);
        DrawDiagnosticMetaRow("summary", diagnostic.Summary);
        DrawDiagnosticMetaRow("phase", diagnostic.Phase);
        DrawDiagnosticMetaRow("status", diagnostic.Status);
        if (diagnostic.AngelScriptCode != 0)
            DrawDiagnosticMetaRow("as code", std::to_string(diagnostic.AngelScriptCode));
        if (!diagnostic.EntryFile.empty())
            DrawDiagnosticMetaRow("entry", diagnostic.EntryFile);
        ImGui::EndTable();
    }

    DrawCompilerMessages((std::string(title) + "##compiler").c_str(), diagnostic);

    if (HasDiagnosticDetails(diagnostic) && ImGui::CollapsingHeader((std::string("Raw output##") + title).c_str())) {
        if (!diagnostic.RawMessage.empty())
            ImGui::TextWrapped("%s", diagnostic.RawMessage.c_str());
        if (!diagnostic.StackTrace.empty()) {
            ImGui::Separator();
            ImGui::TextWrapped("%s", diagnostic.StackTrace.c_str());
        }
    }
}

} // namespace

ScriptDevToolsService::ScriptDevToolsService(ModContext *context)
    : BuiHost::Window("Script Developer Tools"),
      m_Context(context),
      m_EventStore(kEventCapacity) {
    m_Visible = false;
}

ScriptDevToolsService::~ScriptDevToolsService() {
    UnblockGameInput();
}

void ScriptDevToolsService::PublishEvent(ScriptDevEventSeverity severity,
                                         const std::string &code,
                                         const std::string &modId,
                                         const std::string &phase,
                                         const std::string &sourcePath,
                                         const std::string &message,
                                         const std::vector<ScriptDevEventField> &fields,
                                         unsigned int reloadAttemptId) {
    ScriptDevEvent event;
    event.TimestampMs = NowMs();
    event.ReloadAttemptId = reloadAttemptId;
    event.Severity = severity;
    event.Code = code;
    event.ModId = modId;
    event.Phase = phase;
    event.SourcePath = DisplayScriptPath(m_Context, sourcePath);
    event.Message = message;
    event.Fields = fields;

    std::lock_guard<std::mutex> lock(m_EventMutex);
    m_EventStore.Append(std::move(event));
}

void ScriptDevToolsService::PublishDiagnostic(ScriptDevEventSeverity severity,
                                              const std::string &code,
                                              const std::string &modId,
                                              const ScriptDiagnostic &diagnostic,
                                              unsigned int reloadAttemptId) {
    std::vector<ScriptDevEventField> fields = {
        {"status", std::to_string(static_cast<int>(diagnostic.Status))},
        {"asCode", std::to_string(diagnostic.AngelScriptCode)},
        {"hasStack", diagnostic.StackTrace.empty() ? "false" : "true"},
    };
    if (!diagnostic.RawMessage.empty())
        fields.push_back({"raw", SanitizeDiagnosticText(m_Context, diagnostic.RawMessage, diagnostic.EntryPath)});
    if (!diagnostic.StackTrace.empty())
        fields.push_back({"stack", SanitizeDiagnosticText(m_Context, diagnostic.StackTrace, diagnostic.EntryPath)});

    PublishEvent(severity,
                 code,
                 modId,
                 ScriptDiagnosticPhaseName(diagnostic.Phase),
                 diagnostic.EntryPath,
                 diagnostic.Message,
                 fields,
                 reloadAttemptId);
}

void ScriptDevToolsService::PublishLogLine(const char *level, const char *source, const std::string &message) {
    PublishEvent(ScriptDevEventSeverityFromLogLevel(level),
                 "LogLine",
                 source ? source : "",
                 "log",
                 "",
                 message,
                 {{"level", level ? level : ""}});
}

void ScriptDevToolsService::EnqueueAction(const ScriptDevAction &action) {
    const std::string target = action.ModId.empty() ? "all" : action.ModId;
    bool dropped = false;
    uint64_t droppedCount = 0;
    {
        std::lock_guard<std::mutex> lock(m_ActionMutex);
        if (m_Actions.size() >= kActionCapacity) {
            m_Actions.pop_front();
            dropped = true;
            droppedCount = ++m_DroppedActions;
        }
        m_Actions.push_back(action);
    }
    if (dropped) {
        PublishEvent(ScriptDevEventSeverity::Warn,
                     "ScriptActionDropped",
                     target,
                     "action",
                     "",
                     "Script action queue dropped the oldest pending action.",
                     {{"capacity", std::to_string(kActionCapacity)},
                      {"droppedActions", std::to_string(droppedCount)}});
    }
    PublishEvent(ScriptDevEventSeverity::Info,
                 "ScriptActionQueued",
                 target,
                 "action",
                 "",
                 "Script action queued.",
                 {{"kind", std::to_string(static_cast<int>(action.Kind))}});
}

void ScriptDevToolsService::ProcessActions() {
    std::deque<ScriptDevAction> actions;
    {
        std::lock_guard<std::mutex> lock(m_ActionMutex);
        actions.swap(m_Actions);
    }

    for (const ScriptDevAction &action : actions)
        ExecuteAction(action);
    if (!actions.empty())
        RefreshSnapshotsIfNeeded(true);
}

void ScriptDevToolsService::ExecuteAction(const ScriptDevAction &action) {
    switch (action.Kind) {
    case ScriptDevActionKind::Reload:
        ExecuteReloadAction(action);
        break;
    case ScriptDevActionKind::ReloadAll:
        ExecuteReloadAllAction(action);
        break;
    case ScriptDevActionKind::Watch:
        if (m_HotReload) {
            m_HotReload->SetAutomaticEnabled(action.WatchEnabled);
            PublishEvent(ScriptDevEventSeverity::Info,
                         "ScriptWatchChanged",
                         "",
                         "watch",
                         "",
                         action.WatchEnabled ? "Script watch enabled." : "Script watch disabled.");
        }
        break;
    case ScriptDevActionKind::ClearEvents:
        ClearEvents();
        PublishEvent(ScriptDevEventSeverity::Info, "ScriptLogsCleared", "", "logs", "", "Script logs cleared.");
        break;
    case ScriptDevActionKind::TogglePanel:
        Toggle();
        PublishEvent(ScriptDevEventSeverity::Info,
                     IsVisible() ? "ScriptPanelOpened" : "ScriptPanelClosed",
                     "",
                     "panel",
                     "",
                     IsVisible() ? "Script developer panel opened." : "Script developer panel closed.");
        break;
    }
}

void ScriptDevToolsService::ExecuteReloadAction(const ScriptDevAction &action) {
    if (!m_HotReload)
        return;
    std::string message;
    const bool queued = m_HotReload->QueueReload(action.ModId, action.ReloadOptions, message);
    if (!queued) {
        PublishEvent(ScriptDevEventSeverity::Warn,
                     action.ReloadOptions.DryRun ? "ScriptReloadDryRunRejected" : "ScriptReloadRejected",
                     action.ModId,
                     "reload",
                     "",
                     message,
                     {{"dryRun", action.ReloadOptions.DryRun ? "true" : "false"},
                      {"checkState", action.ReloadOptions.CheckStateHooks ? "true" : "false"}});
    }
}

void ScriptDevToolsService::ExecuteReloadAllAction(const ScriptDevAction &action) {
    if (!m_HotReload)
        return;

    const size_t count = m_HotReload->QueueReloadAll(action.ReloadOptions);
    PublishEvent(ScriptDevEventSeverity::Info,
                 action.ReloadOptions.DryRun ? "ScriptReloadDryRunAllQueued" : "ScriptReloadAllQueued",
                 "all",
                 "reload",
                 "",
                 action.ReloadOptions.DryRun ? "Queued script reload dry-runs." : "Queued script reloads.",
                 {{"count", std::to_string(count)},
                  {"dryRun", action.ReloadOptions.DryRun ? "true" : "false"},
                  {"checkState", action.ReloadOptions.CheckStateHooks ? "true" : "false"}});
}

void ScriptDevToolsService::ClearEvents() {
    std::lock_guard<std::mutex> lock(m_EventMutex);
    m_EventStore.Clear();
}

ScriptMod *ScriptDevToolsService::FindScriptMod(const std::string &id) const {
    if (!m_Context)
        return nullptr;
    auto *record = m_Context->GetModLoader().FindMod(id.c_str());
    return record ? record->Script : nullptr;
}

void ScriptDevToolsService::RefreshSnapshotsIfNeeded(bool force) {
    if (!m_Context)
        return;

    uint64_t observed = static_cast<uint64_t>(m_Context->GetModLoader().GetModCount());
    auto mixObserved = [&](uint64_t value) {
        observed = observed * 1315423911u + value + 0x9e3779b97f4a7c15ull;
    };
    for (int i = 0; i < m_Context->GetModLoader().GetModCount(); ++i) {
        auto *record = m_Context->GetModLoader().GetMod(i);
        auto *mod = record ? record->Script : nullptr;
        if (!mod)
            continue;
        mixObserved(mod->GetModGeneration());
        mixObserved(mod->GetRuntimeGeneration());
        mixObserved(mod->GetReloadAttemptId());
        mixObserved(mod->GetActiveTimerCount());
        mixObserved(mod->GetActiveCommandCount());
        mixObserved(mod->GetActiveDataShareRequestCount());
        mixObserved(mod->GetHostRegistrationCount());
        mixObserved(static_cast<uint64_t>(std::max(0, mod->GetActiveScriptCallCount())));
    }

    if (!force && observed == m_LastObservedGeneration)
        return;

    std::vector<ScriptModSnapshot> snapshots;
    for (int i = 0; i < m_Context->GetModLoader().GetModCount(); ++i) {
        auto *record = m_Context->GetModLoader().GetMod(i);
        auto *mod = record ? record->Script : nullptr;
        if (mod) {
            ScriptModSnapshot snapshot = BuildSnapshot(mod);
            snapshot.LoadOrder = static_cast<size_t>(i);
            snapshots.push_back(std::move(snapshot));
        }
    }
    std::sort(snapshots.begin(), snapshots.end(), [](const ScriptModSnapshot &left, const ScriptModSnapshot &right) {
        return left.Id < right.Id;
    });

    m_Snapshots = std::move(snapshots);
    m_LastObservedGeneration = observed;
    ++m_SnapshotGeneration;

    const bool selectedStillExists = std::any_of(m_Snapshots.begin(), m_Snapshots.end(), [&](const ScriptModSnapshot &snapshot) {
        return snapshot.Id == m_SelectedModId;
    });
    if (!selectedStillExists)
        m_SelectedModId = m_Snapshots.empty() ? std::string() : m_Snapshots.front().Id;
}

ScriptModSnapshot ScriptDevToolsService::BuildSnapshot(ScriptMod *mod) const {
    ScriptModSnapshot snapshot;
    if (!mod)
        return snapshot;

    const ScriptModDefinition &definition = mod->GetDefinition();
    const ScriptModEntry &entry = mod->GetEntry();
    snapshot.Id = definition.Id;
    snapshot.Name = definition.Name;
    snapshot.Version = definition.Version;
    snapshot.PartiallyReleased = mod->IsPartiallyReleased();
    snapshot.RecoveryAction = ScriptRecoveryActionName(mod->GetRecoveryAction());
    snapshot.PartialReleaseReason = mod->GetPartialReleaseReason();
    snapshot.State = mod->IsReloading()
                         ? "reloading"
                         : (snapshot.PartiallyReleased
                                ? "partially_released"
                                : (mod->IsFailed()
                                       ? "failed"
                                       : (mod->IsLoaded() ? "loaded" : "registered")));
    snapshot.ReloadPolicy = EffectiveReloadPolicy(mod);
    snapshot.SourceKind = SourceKindToString(entry.SourceKind);
    snapshot.SourcePath = entry.SourcePath.empty() ? entry.RootDirectory : entry.SourcePath;
    snapshot.EntryPath = entry.EntryPath;
    snapshot.LastDiagnostic = mod->GetLastDiagnostic();
    snapshot.LastReloadDiagnostic = mod->GetLastReloadDiagnostic();
    snapshot.LastDiagnosticInfo = MakeDiagnosticSnapshot(m_Context, mod->GetLastDiagnosticInfo(), snapshot.LastDiagnostic);
    snapshot.LastReloadDiagnosticInfo = MakeDiagnosticSnapshot(m_Context, mod->GetLastReloadDiagnosticInfo(), snapshot.LastReloadDiagnostic);
    snapshot.ModGeneration = mod->GetModGeneration();
    snapshot.RuntimeGeneration = mod->GetRuntimeGeneration();
    snapshot.ReloadAttemptId = mod->GetReloadAttemptId();
    ScriptDiagnostic runtimeModuleDiagnostic;
    if (!mod->CaptureRuntimeModuleInfo(snapshot.RuntimeModule, runtimeModuleDiagnostic))
        snapshot.RuntimeModuleDiagnostic = MakeDiagnosticSnapshot(m_Context,
                                                                  runtimeModuleDiagnostic,
                                                                  runtimeModuleDiagnostic.RawMessage);

    for (const auto &dependency : definition.Dependencies) {
        ScriptDependencySnapshot item;
        item.Id = dependency.Id;
        item.MinVersion = dependency.MinVersion;
        item.Optional = dependency.Optional;
        ModRecord *target =
            m_Context ? m_Context->GetModLoader().FindMod(dependency.Id.c_str()) : nullptr;
        item.Satisfied = dependency.Optional;
        if (!dependency.Optional && target && !IsFailedScriptMod(target)) {
            const char *text = target->GetVersion();
            const auto version = text ? ModVersion::Parse(text) : std::nullopt;
            item.Satisfied = version && MeetsModVersion(*version, dependency.MinVersion);
        }
        snapshot.Dependencies.push_back(std::move(item));
    }

    for (const ScriptLibraryUse &library : definition.SourceLibraries) {
        ScriptSourceLibrarySnapshot item;
        item.Id = library.Id;
        item.Version = library.Version;
        item.RootDirectory = library.RootDirectory;
        item.VirtualRoot = library.VirtualRoot;
        snapshot.SourceLibraries.push_back(std::move(item));
    }

    for (const ScriptSourceDependency &dependency : definition.SourceDependencies) {
        ScriptSourceDependencySnapshot item;
        item.VirtualSection = dependency.VirtualSection;
        item.PhysicalPath = dependency.PhysicalPath;
        item.ContentHash = dependency.ContentHash;
        item.LibraryOwned = dependency.LibraryOwned;
        item.LibraryId = dependency.LibraryId;
        item.LibraryVersion = dependency.LibraryVersion;
        snapshot.SourceDependencies.push_back(std::move(item));
    }

    for (const ScriptSourceIncludeEdge &edge : definition.SourceIncludeEdges) {
        ScriptSourceIncludeEdgeSnapshot item;
        item.FromSection = edge.FromSection;
        item.Include = edge.Include;
        item.ToSection = edge.ToSection;
        item.Line = edge.Line;
        item.LibraryOwned = edge.LibraryOwned;
        item.LibraryId = edge.LibraryId;
        item.LibraryVersion = edge.LibraryVersion;
        snapshot.SourceIncludeEdges.push_back(std::move(item));
    }

    mod->GetCallbackNames(snapshot.Callbacks);
    snapshot.Resources.Timers = mod->GetActiveTimerCount();
    snapshot.Resources.Commands = mod->GetActiveCommandCount();
    snapshot.Resources.DataShareRequests = mod->GetActiveDataShareRequestCount();
    snapshot.Resources.HostRegistrations = mod->GetHostRegistrationCount();
    snapshot.Resources.Callbacks = snapshot.Callbacks.size();
    snapshot.Resources.ActiveCalls = mod->GetActiveScriptCallCount();
    return snapshot;
}

std::vector<ScriptModSnapshot> ScriptDevToolsService::GetModSnapshots(bool force) {
    RefreshSnapshotsIfNeeded(force);
    return m_Snapshots;
}

std::vector<std::string> ScriptDevToolsService::GetScriptModIds() {
    RefreshSnapshotsIfNeeded(false);
    std::vector<std::string> ids;
    ids.reserve(m_Snapshots.size());
    for (const auto &snapshot : m_Snapshots)
        ids.push_back(snapshot.Id);
    return ids;
}

std::vector<ScriptDevEvent> ScriptDevToolsService::GetEventSnapshot() const {
    std::lock_guard<std::mutex> lock(m_EventMutex);
    return m_EventStore.Snapshot();
}

uint64_t ScriptDevToolsService::GetDroppedEventCount() const {
    std::lock_guard<std::mutex> lock(m_EventMutex);
    return m_EventStore.GetDroppedCount();
}

ScriptDevStatusSnapshot ScriptDevToolsService::GetStatusSnapshot() {
    RefreshSnapshotsIfNeeded(false);
    ScriptDevStatusSnapshot status;
    status.HotReloadStatus = m_HotReload ? m_HotReload->GetStatus() : "script hot reload: unavailable";
    status.ModCount = m_Snapshots.size();
    for (const auto &snapshot : m_Snapshots) {
        if (snapshot.State == "loaded")
            ++status.LoadedCount;
        else if (snapshot.State == "partially_released")
            ++status.PartiallyReleasedCount;
        else if (snapshot.State == "failed")
            ++status.FailedCount;
        else if (snapshot.State == "reloading")
            ++status.ReloadingCount;
    }
    {
        std::lock_guard<std::mutex> lock(m_EventMutex);
        status.DroppedEvents = m_EventStore.GetDroppedCount();
        status.EventCount = m_EventStore.GetCount();
    }
    {
        std::lock_guard<std::mutex> lock(m_ActionMutex);
        status.PendingActions = m_Actions.size();
        status.DroppedActions = m_DroppedActions;
    }
    return status;
}

std::string ScriptDevToolsService::FormatStatus() {
    const ScriptDevStatusSnapshot status = GetStatusSnapshot();
    std::ostringstream stream;
    stream << status.HotReloadStatus
           << " loaded=" << status.LoadedCount
           << " failed=" << status.FailedCount
           << " partiallyReleased=" << status.PartiallyReleasedCount
           << " reloading=" << status.ReloadingCount
           << " actions=" << status.PendingActions
           << " actionDropped=" << status.DroppedActions
           << " logs=" << status.EventCount
           << " dropped=" << status.DroppedEvents;
    return stream.str();
}

std::vector<std::string> ScriptDevToolsService::FormatLogs(const std::string &severity) {
    std::vector<ScriptDevEvent> events = GetEventSnapshot();
    std::vector<std::string> lines;
    lines.push_back("Recent script logs:");
    size_t emitted = 0;
    for (auto it = events.rbegin(); it != events.rend() && emitted < 25; ++it) {
        if (!ScriptDevEventSeverityMatches(*it, severity))
            continue;
        std::ostringstream stream;
        stream << '#' << it->Sequence << ' ' << FormatTimestamp(it->TimestampMs)
               << ' ' << ToString(it->Severity)
               << ' ' << it->Code;
        if (!it->ModId.empty())
            stream << " mod=" << it->ModId;
        if (!it->Phase.empty())
            stream << " phase=" << it->Phase;
        if (it->ReloadAttemptId != 0)
            stream << " reload=" << it->ReloadAttemptId;
        if (!it->SourcePath.empty())
            stream << " source=" << DisplayScriptPath(m_Context, it->SourcePath);
        stream << " - " << DisplayEventMessage(m_Context, *it);
        lines.push_back(stream.str());
        ++emitted;
    }
    if (emitted == 0)
        lines.push_back("  none");
    return lines;
}

std::vector<std::string> ScriptDevToolsService::FormatList() {
    RefreshSnapshotsIfNeeded(false);
    std::vector<std::string> lines;
    lines.push_back("Script mods:");
    for (const auto &snapshot : m_Snapshots) {
        std::ostringstream stream;
        stream << "  " << snapshot.Id << " [" << snapshot.State << "]"
               << " reload=" << snapshot.ReloadPolicy
               << " source=" << snapshot.SourceKind
               << " v" << snapshot.Version;
        lines.push_back(stream.str());
    }
    if (m_Snapshots.empty())
        lines.push_back("  none");
    return lines;
}

const ScriptModSnapshot *ScriptDevToolsService::FindSnapshot(const std::string &id) {
    RefreshSnapshotsIfNeeded(false);
    auto it = std::find_if(m_Snapshots.begin(), m_Snapshots.end(), [&](const ScriptModSnapshot &snapshot) {
        return snapshot.Id == id;
    });
    return it == m_Snapshots.end() ? nullptr : &*it;
}

std::vector<std::string> ScriptDevToolsService::FormatInfo(const std::string &id) {
    const ScriptModSnapshot *snapshot = FindSnapshot(id);
    if (!snapshot)
        return {"Script mod not found: " + id};
    return {
        "Script mod " + snapshot->Id,
        "  name=" + snapshot->Name + " version=" + snapshot->Version + " state=" + snapshot->State,
        "  reload=" + snapshot->ReloadPolicy + " source=" + snapshot->SourceKind,
        "  entry=" + DisplayScriptPath(m_Context, snapshot->EntryPath),
        "  modGeneration=" + std::to_string(snapshot->ModGeneration) +
            " runtimeGeneration=" + std::to_string(snapshot->RuntimeGeneration) +
            " reload=" + std::to_string(snapshot->ReloadAttemptId),
    };
}

std::vector<std::string> ScriptDevToolsService::FormatDiag(const std::string &id) {
    const ScriptModSnapshot *snapshot = FindSnapshot(id);
    if (!snapshot)
        return {"Script mod not found: " + id};
    std::vector<std::string> lines;
    lines.push_back("Diagnostics for " + snapshot->Id + ":");
    lines.push_back("  state=" + snapshot->State);
    lines.push_back("  entry=" + DisplayScriptPath(m_Context, snapshot->EntryPath));
    AppendDiagnosticLines(lines, "last", snapshot->LastDiagnosticInfo);
    AppendDiagnosticLines(lines, "reload", snapshot->LastReloadDiagnosticInfo);
    return lines;
}

std::vector<std::string> ScriptDevToolsService::FormatDeps(const std::string &id) {
    const ScriptModSnapshot *snapshot = FindSnapshot(id);
    if (!snapshot)
        return {"Script mod not found: " + id};
    std::vector<std::string> lines;
    lines.push_back("Dependencies for " + snapshot->Id + ":");
    lines.push_back("  runtime [bml.require]/[bml.optional]:");
    for (const auto &dependency : snapshot->Dependencies) {
        lines.push_back("    " + dependency.Id + " >= " + dependency.MinVersion +
                        (dependency.Optional ? " optional" : " required") +
                        (dependency.Satisfied ? " ok" : " missing"));
    }
    if (snapshot->Dependencies.empty())
        lines.push_back("    none");
    lines.push_back("  source libraries:");
    for (const auto &library : snapshot->SourceLibraries) {
        lines.push_back("    " + ScriptLibraryPackageKey(library.Id, library.Version) +
                        " root=" + DisplayScriptPath(m_Context, library.RootDirectory));
    }
    if (snapshot->SourceLibraries.empty())
        lines.push_back("    none");
    lines.push_back("  source include graph:");
    for (const auto &edge : snapshot->SourceIncludeEdges) {
        std::ostringstream stream;
        stream << "    " << edge.FromSection;
        if (edge.Line != 0)
            stream << ':' << edge.Line;
        stream << " -> " << edge.ToSection
               << " include=\"" << edge.Include << "\"";
        if (edge.LibraryOwned)
            stream << " lib=" << ScriptLibraryPackageKey(edge.LibraryId, edge.LibraryVersion);
        lines.push_back(stream.str());
    }
    if (snapshot->SourceIncludeEdges.empty())
        lines.push_back("    none");
    lines.push_back("  source files:");
    for (const auto &dependency : snapshot->SourceDependencies) {
        std::ostringstream stream;
        stream << "    " << dependency.VirtualSection
               << " hash=" << ShortHash(dependency.ContentHash);
        if (dependency.LibraryOwned) {
            stream << " lib=" << ScriptLibraryPackageKey(dependency.LibraryId, dependency.LibraryVersion);
        }
        stream << " path=" << DisplayScriptPath(m_Context, dependency.PhysicalPath);
        lines.push_back(stream.str());
    }
    if (snapshot->SourceDependencies.empty())
        lines.push_back("    none");
    AppendRuntimeModuleLines(lines,
                             "  ",
                             "runtime module",
                             snapshot->RuntimeModule,
                             snapshot->RuntimeModuleDiagnostic);
    return lines;
}

std::vector<std::string> ScriptDevToolsService::FormatLibs(const std::string &idFilter) {
    RefreshSnapshotsIfNeeded(false);

    std::unordered_map<std::string, std::vector<std::string>> consumers;
    for (const ScriptModSnapshot *snapshot : MakeLoadOrderSnapshotView(m_Snapshots)) {
        for (const ScriptSourceLibrarySnapshot &library : snapshot->SourceLibraries)
            consumers[ScriptLibraryPackageKey(library.Id, library.Version)].push_back(snapshot->Id);
    }

    ScriptDiagnostic registryDiagnostic;
    ScriptLibraryRegistry registry = MakeInstalledScriptLibraryRegistry(m_Context, registryDiagnostic);
    if (!registryDiagnostic.Message.empty())
        return {"Script library registry error: " + registryDiagnostic.Message};

    std::vector<std::string> lines;
    lines.push_back(idFilter.empty() ? "Script libraries:" : "Script libraries for " + idFilter + ":");
    std::unordered_set<std::string> emitted;
    for (const ScriptLibraryPackage &package : registry.GetPackages()) {
        if (!idFilter.empty() && package.Id != idFilter)
            continue;
        const std::string key = ScriptLibraryPackageKey(package.Id, package.Version);
        emitted.insert(key);
        std::ostringstream stream;
        stream << "  " << key
               << " installed=yes"
               << " consumers=" << consumers[key].size()
               << " root=" << DisplayScriptPath(m_Context, package.RootDirectory);
        lines.push_back(stream.str());
        for (const std::string &consumer : consumers[key])
            lines.push_back("    used by " + consumer);
    }

    std::vector<std::string> activeOnlyKeys;
    activeOnlyKeys.reserve(consumers.size());
    for (const auto &entry : consumers)
        activeOnlyKeys.push_back(entry.first);
    auto splitLibraryKey = [](const std::string &key) {
        const size_t at = key.find('@');
        if (at == std::string::npos)
            return std::pair<std::string, std::string>(key, std::string());
        return std::pair<std::string, std::string>(key.substr(0, at), key.substr(at + 1));
    };
    std::sort(activeOnlyKeys.begin(),
              activeOnlyKeys.end(),
              [&splitLibraryKey](const std::string &left, const std::string &right) {
                  const auto [leftId, leftVersion] = splitLibraryKey(left);
                  const auto [rightId, rightVersion] = splitLibraryKey(right);
                  if (leftId != rightId)
                      return leftId < rightId;
                  return ScriptLibraryRegistry::CompareVersionLess(leftVersion, rightVersion);
              });
    for (const std::string &key : activeOnlyKeys) {
        if (emitted.find(key) != emitted.end())
            continue;
        const size_t at = key.find('@');
        const std::string id = at == std::string::npos ? key : key.substr(0, at);
        if (!idFilter.empty() && id != idFilter)
            continue;
        const std::vector<std::string> &packageConsumers = consumers[key];
        lines.push_back("  " + key +
                        " installed=no consumers=" + std::to_string(packageConsumers.size()) +
                        " state=active-snapshot-only");
        for (const std::string &consumer : packageConsumers)
            lines.push_back("    used by " + consumer);
    }

    if (lines.size() == 1)
        lines.push_back("  none");
    return lines;
}

std::vector<std::string> ScriptDevToolsService::FormatLibCheck(const std::string &id,
                                                               const std::string &version,
                                                               bool includeHashes,
                                                               bool includeGraph,
                                                               bool compile) {
    if (!ScriptLibraryRegistry::IsValidLibraryId(id))
        return {"Invalid script library id: " + id};
    if (!ScriptLibraryRegistry::IsValidLibraryVersion(version))
        return {"Invalid script library version: " + version};

    ScriptDiagnostic registryDiagnostic;
    ScriptLibraryRegistry registry = MakeInstalledScriptLibraryRegistry(m_Context, registryDiagnostic);
    if (!registryDiagnostic.Message.empty())
        return {"Script library registry error: " + registryDiagnostic.Message};

    ScriptLibraryPackage package;
    if (!registry.FindPackage(id, version, package))
        return {"Script library package not found: " + ScriptLibraryPackageKey(id, version)};

    std::vector<std::string> lines;
    lines.push_back("Script library " + ScriptLibraryPackageKey(id, version) + ":");
    lines.push_back("  root=" + DisplayScriptPath(m_Context, package.RootDirectory));
    lines.push_back("  virtual=" + package.VirtualRoot);
    ScriptLibraryPackageCheckReport report;
    BuildScriptLibraryPackageCheckReport(registry, package, report);
    ScriptLibraryToolReportOptions reportOptions;
    reportOptions.IncludeFileHashes = includeHashes;
    reportOptions.IncludeIncludeGraph = includeGraph;
    reportOptions.Compile = compile;
    AppendScriptLibraryPackageCheckLines(report, lines, reportOptions);

    if (compile) {
        lines.push_back("  compile:");
        if (!report.Success) {
            lines.push_back("    skipped: source check failed");
        } else if (!m_Context) {
            lines.push_back("    skipped: CK context unavailable");
        } else {
            const std::vector<std::string> roots = GetScriptLibraryCompileRoots(report);
            if (roots.empty()) {
                lines.push_back("    skipped: no AngelScript source files");
            } else {
                ScriptSourceSnapshotBuilder snapshotBuilder(registry);
                size_t rootIndex = 0;
                for (const std::string &root : roots) {
                    ScriptLibraryInclude include;
                    std::string parseDiagnostic;
                    if (!ScriptLibraryRegistry::TryParseVirtualInclude(root, include, parseDiagnostic)) {
                        lines.push_back("    " + root + " error " + parseDiagnostic);
                        continue;
                    }

                    ScriptSourceSnapshot snapshot;
                    ScriptDiagnostic diagnostic;
                    if (!snapshotBuilder.BuildLibraryIncludeSnapshot(include, snapshot, diagnostic)) {
                        lines.push_back("    " + root + " error " + diagnostic.Message);
                        continue;
                    }

                    ScriptPreflightScope preflight;
                    ScriptModRuntime runtime("BML.__libcheck." + ScriptLibraryPackageKey(id, version) +
                                             "." + std::to_string(rootIndex++));
                    if (runtime.BeginPreflight(m_Context->GetCKContext(), preflight, diagnostic) &&
                        runtime.LoadModuleFromSections(m_Context->GetCKContext(), snapshot.Sections, root, diagnostic)) {
                        lines.push_back("    " + root + " ok sections=" + std::to_string(snapshot.Sections.size()));
                        ScriptRuntimeModuleInfo moduleInfo;
                        ScriptDiagnostic moduleDiagnostic;
                        if (runtime.CaptureModuleInfo(m_Context->GetCKContext(), moduleInfo, moduleDiagnostic)) {
                            AppendRuntimeModuleLines(lines,
                                                     "      ",
                                                     "module",
                                                     moduleInfo,
                                                     ScriptDiagnosticSnapshot());
                        } else {
                            const ScriptDiagnosticSnapshot diagnosticSnapshot =
                                MakeDiagnosticSnapshot(m_Context, moduleDiagnostic, moduleDiagnostic.RawMessage);
                            AppendRuntimeModuleLines(lines,
                                                     "      ",
                                                     "module",
                                                     moduleInfo,
                                                     diagnosticSnapshot);
                        }
                        ScriptDiagnostic releaseDiagnostic;
                        if (!runtime.Release(m_Context->GetCKContext(), &releaseDiagnostic))
                            lines.push_back("      unload warning: " + releaseDiagnostic.Message);
                    } else {
                        lines.push_back("    " + root + " error " + diagnostic.Message);
                        const ScriptDiagnosticSnapshot diagnosticSnapshot =
                            MakeDiagnosticSnapshot(m_Context, diagnostic, diagnostic.RawMessage);
                        AppendDiagnosticLines(lines, "compile diagnostic", diagnosticSnapshot);
                    }
                }
            }
        }
    }

    RefreshSnapshotsIfNeeded(false);
    size_t consumerCount = 0;
    for (const ScriptModSnapshot *snapshot : MakeLoadOrderSnapshotView(m_Snapshots)) {
        for (const ScriptSourceLibrarySnapshot &library : snapshot->SourceLibraries) {
            if (library.Id == id && library.Version == version) {
                if (consumerCount == 0)
                    lines.push_back("  consumers:");
                lines.push_back("    " + snapshot->Id);
                ++consumerCount;
                break;
            }
        }
    }
    if (consumerCount == 0)
        lines.push_back("  consumers: none");
    return lines;
}

std::vector<std::string> ScriptDevToolsService::FormatResources(const std::string &id) {
    const ScriptModSnapshot *snapshot = FindSnapshot(id);
    if (!snapshot)
        return {"Script mod not found: " + id};
    const ScriptResourceSnapshot &resources = snapshot->Resources;
    return {
        "Resources for " + snapshot->Id + ":",
        "  timers=" + std::to_string(resources.Timers) +
            " commands=" + std::to_string(resources.Commands) +
            " datashare=" + std::to_string(resources.DataShareRequests),
        "  callbacks=" + std::to_string(resources.Callbacks) +
            " hostRegistrations=" + std::to_string(resources.HostRegistrations),
        "  activeCalls=" + std::to_string(resources.ActiveCalls),
    };
}

std::vector<std::string> ScriptDevToolsService::HandleCommand(const std::vector<std::string> &args) {
    if (args.size() < 2 || args[1] == "status")
        return {FormatStatus()};

    const std::string &command = args[1];
    if (command == "panel") {
        ScriptDevAction action;
        action.Kind = ScriptDevActionKind::TogglePanel;
        EnqueueAction(action);
        return {"Queued script developer panel toggle."};
    }
    if (command == "logs" || command == "log") {
        if (args.size() >= 3 && args[2] == "clear") {
            ScriptDevAction action;
            action.Kind = ScriptDevActionKind::ClearEvents;
            EnqueueAction(action);
            return {"Queued script log clear."};
        }
        return FormatLogs(args.size() >= 3 ? args[2] : "");
    }
    if (command == "list")
        return FormatList();
    if (command == "libs") {
        if (args.size() > 3)
            return {"Usage: script libs [id]"};
        return FormatLibs(args.size() == 3 ? args[2] : "");
    }
    if (command == "lib") {
        if (args.size() < 5 || args[2] != "check")
            return {"Usage: script lib check <id> <version> [--hashes] [--graph] [--compile]"};
        ScriptLibraryToolReportOptions options;
        std::string diagnostic;
        if (!ParseScriptLibraryToolReportOptions(args, 5, options, diagnostic))
            return {"Usage: script lib check <id> <version> [--hashes] [--graph] [--compile]"};
        return FormatLibCheck(args[3],
                              args[4],
                              options.IncludeFileHashes,
                              options.IncludeIncludeGraph,
                              options.Compile);
    }
    if (command == "info" || command == "diag" || command == "deps" || command == "resources") {
        if (args.size() < 3)
            return {"Usage: script " + command + " <id>"};
        if (command == "info")
            return FormatInfo(args[2]);
        if (command == "diag")
            return FormatDiag(args[2]);
        if (command == "deps")
            return FormatDeps(args[2]);
        return FormatResources(args[2]);
    }
    if (command == "reload") {
        ScriptModReloadOptions options;
        std::string target = "all";
        size_t optionStart = 2;
        if (args.size() >= 3 && !args[2].empty() && args[2][0] != '-') {
            target = args[2];
            optionStart = 3;
        }
        for (size_t i = optionStart; i < args.size(); ++i) {
            if (args[i] == "--dry-run")
                options.DryRun = true;
            else if (args[i] == "--check-state")
                options.CheckStateHooks = true;
            else
                return {"Usage: script reload [id|all] [--dry-run] [--check-state]"};
        }
        if (options.CheckStateHooks && !options.DryRun)
            return {"Usage: script reload [id|all] --dry-run --check-state"};
        ScriptDevAction action;
        action.Kind = target == "all" ? ScriptDevActionKind::ReloadAll : ScriptDevActionKind::Reload;
        action.ModId = target == "all" ? "" : target;
        action.ReloadOptions = options;
        EnqueueAction(action);
        if (options.CheckStateHooks)
            return {"Queued script reload dry-run with strict state hook signature checks."};
        return {options.DryRun ? "Queued script reload dry-run request." : "Queued script reload request."};
    }
    if (command == "reload-lib") {
        if (args.size() < 4)
            return {"Usage: script reload-lib <id> <version> [--dry-run]"};
        ScriptModReloadOptions options;
        for (size_t i = 4; i < args.size(); ++i) {
            if (args[i] == "--dry-run")
                options.DryRun = true;
            else
                return {"Usage: script reload-lib <id> <version> [--dry-run]"};
        }
        std::string message;
        if (!m_HotReload || !m_HotReload->QueueReloadLibrary(args[2], args[3], options, message))
            return {message.empty() ? "Script library reload could not be queued." : message};
        return {message};
    }
    if (command == "watch" || command == "auto") {
        if (args.size() != 3 || (args[2] != "on" && args[2] != "off"))
            return {"Usage: script watch <on|off>"};
        ScriptDevAction action;
        action.Kind = ScriptDevActionKind::Watch;
        action.WatchEnabled = args[2] == "on";
        EnqueueAction(action);
        return {action.WatchEnabled ? "Queued script watch on." : "Queued script watch off."};
    }

    return {"Usage: script <status|panel|logs|list|libs|lib|info|diag|deps|resources|reload|reload-lib|watch>"};
}

std::vector<std::string> ScriptDevToolsService::CompleteCommand(const std::vector<std::string> &args) {
    if (args.size() == 2)
        return {"status", "panel", "logs", "list", "libs", "lib", "info", "diag", "deps", "resources", "reload", "reload-lib", "watch"};
    if (args.size() == 3 && (args[1] == "logs" || args[1] == "log"))
        return {"info", "warn", "error", "clear"};
    if (args.size() == 3 && args[1] == "lib")
        return {"check"};
    if (args.size() >= 5 && args[1] == "lib" && args[2] == "check")
        return {"--hashes", "--graph", "--compile"};
    if (args.size() == 3 && (args[1] == "info" || args[1] == "diag" || args[1] == "deps" ||
                             args[1] == "resources")) {
        return GetScriptModIds();
    }
    if (args.size() == 3 && args[1] == "reload" && !args[2].empty() && args[2][0] == '-')
        return {"--dry-run", "--check-state"};
    if (args.size() == 3 && args[1] == "reload") {
        std::vector<std::string> ids = {"all"};
        std::vector<std::string> modIds = GetScriptModIds();
        ids.insert(ids.end(), modIds.begin(), modIds.end());
        return ids;
    }
    if (args.size() >= 4 && args[1] == "reload")
        return {"--dry-run", "--check-state"};
    if (args.size() >= 4 && args[1] == "reload-lib")
        return {"--dry-run"};
    if (args.size() == 3 && (args[1] == "watch" || args[1] == "auto"))
        return {"on", "off"};
    return {};
}

void ScriptDevToolsService::RenderPanel() {
    Render();
}

ImGuiWindowFlags ScriptDevToolsService::GetFlags() {
    return ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoSavedSettings;
}

void ScriptDevToolsService::OnPreBegin() {
    BlockGameInput();

    const ImVec2 viewportSize = ImGui::GetMainViewport()->Size;
    const ImVec2 size(std::min(viewportSize.x * 0.88f, std::max(16.0f, viewportSize.x - 24.0f)),
                      std::min(viewportSize.y * 0.78f, std::max(16.0f, viewportSize.y - 24.0f)));
    ImGui::SetNextWindowPos(ImVec2((viewportSize.x - size.x) * 0.5f, viewportSize.y * 0.08f),
                            ImGuiCond_Appearing);
    ImGui::SetNextWindowSize(size, ImGuiCond_Appearing);
    ImGui::SetNextWindowSizeConstraints(
        ImVec2(std::min(640.0f, viewportSize.x * 0.92f), std::min(360.0f, viewportSize.y * 0.70f)),
        viewportSize);

    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 4.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 1.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 3.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(7.0f, 5.0f));
    ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0.050f, 0.052f, 0.056f, 0.985f));
    ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0.060f, 0.064f, 0.068f, 0.970f));
    ImGui::PushStyleColor(ImGuiCol_PopupBg, ImVec4(0.055f, 0.058f, 0.062f, 0.990f));
    ImGui::PushStyleColor(ImGuiCol_TitleBg, ImVec4(0.095f, 0.104f, 0.112f, 1.0f));
    ImGui::PushStyleColor(ImGuiCol_TitleBgActive, ImVec4(0.120f, 0.135f, 0.145f, 1.0f));
    ImGui::PushStyleColor(ImGuiCol_TitleBgCollapsed, ImVec4(0.095f, 0.104f, 0.112f, 1.0f));
    ImGui::PushStyleColor(ImGuiCol_Border, ImVec4(0.45f, 0.48f, 0.50f, 0.48f));
    ImGui::PushStyleColor(ImGuiCol_FrameBg, ImVec4(0.13f, 0.14f, 0.15f, 0.92f));
    ImGui::PushStyleColor(ImGuiCol_FrameBgHovered, ImVec4(0.20f, 0.22f, 0.24f, 0.96f));
    ImGui::PushStyleColor(ImGuiCol_Header, ImVec4(0.20f, 0.22f, 0.24f, 0.92f));
    ImGui::PushStyleColor(ImGuiCol_HeaderHovered, ImVec4(0.28f, 0.31f, 0.33f, 0.96f));
    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.18f, 0.20f, 0.22f, 0.94f));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.26f, 0.29f, 0.31f, 0.98f));
    ImGui::PushStyleColor(ImGuiCol_Tab, ImVec4(0.15f, 0.16f, 0.17f, 0.95f));
    ImGui::PushStyleColor(ImGuiCol_TabHovered, ImVec4(0.28f, 0.31f, 0.33f, 0.98f));
    ImGui::PushStyleColor(ImGuiCol_TabSelected, ImVec4(0.23f, 0.25f, 0.27f, 1.0f));
    ImGui::PushStyleColor(ImGuiCol_TableRowBg, ImVec4(0.070f, 0.074f, 0.078f, 0.92f));
    ImGui::PushStyleColor(ImGuiCol_TableRowBgAlt, ImVec4(0.105f, 0.110f, 0.116f, 0.92f));
}

void ScriptDevToolsService::OnPostBegin() {
    ImGui::SetWindowFontScale(0.82f);
}

void ScriptDevToolsService::OnPostEnd() {
    ImGui::PopStyleColor(18);
    ImGui::PopStyleVar(4);
}

void ScriptDevToolsService::OnShow() {
    BlockGameInput();
}

void ScriptDevToolsService::OnHide() {
    UnblockGameInput();
}

void ScriptDevToolsService::BlockGameInput() {
    if (m_InputBlockToken != 0)
        return;
    if (!m_Context || !m_Context->GetInputManager())
        return;

    m_InputBlockToken = m_Context->GetInputManager()->AcquireBlock(InputHook::INPUT_BLOCK_ALL);
}

void ScriptDevToolsService::UnblockGameInput() {
    if (m_InputBlockToken == 0)
        return;
    if (m_Context && m_Context->GetInputManager())
        m_Context->GetInputManager()->ReleaseBlock(m_InputBlockToken);
    m_InputBlockToken = 0;
}

void ScriptDevToolsService::OnDraw() {
    RefreshSnapshotsIfNeeded(false);
    if (m_SelectedModId.empty() && !m_Snapshots.empty())
        m_SelectedModId = m_Snapshots.front().Id;

    DrawStatusBar();
    ImGui::Separator();

    const ScriptModSnapshot *selected = FindSnapshot(m_SelectedModId);

    const ImGuiStyle &style = ImGui::GetStyle();
    const float footerHeight = ImGui::GetFrameHeightWithSpacing() + style.ItemSpacing.y * 2.0f;
    if (ImGui::BeginChild("script-dev-main", ImVec2(0.0f, -footerHeight), false)) {
        const float contentWidth = ImGui::GetContentRegionAvail().x;
        const float listWidth = std::min(320.0f, std::max(235.0f, contentWidth * 0.22f));
        if (ImGui::BeginChild("script-dev-mods", ImVec2(listWidth, 0.0f), true))
            DrawModList();
        ImGui::EndChild();

        ImGui::SameLine();
        if (ImGui::BeginChild("script-dev-details", ImVec2(0.0f, 0.0f), true)) {
            if (ImGui::BeginTabBar("script-dev-tabs")) {
                if (ImGui::BeginTabItem("Diag")) {
                    DrawDiagnosticsTab(selected);
                    ImGui::EndTabItem();
                }
                if (ImGui::BeginTabItem("Reload")) {
                    DrawReloadTab(selected);
                    ImGui::EndTabItem();
                }
                if (ImGui::BeginTabItem("Res")) {
                    DrawResourcesTab(selected);
                    ImGui::EndTabItem();
                }
                if (ImGui::BeginTabItem("Deps")) {
                    DrawDependenciesTab(selected);
                    ImGui::EndTabItem();
                }
                if (ImGui::BeginTabItem("Logs")) {
                    DrawLogsTab();
                    ImGui::EndTabItem();
                }
                ImGui::EndTabBar();
            }
        }
        ImGui::EndChild();
    }
    ImGui::EndChild();

    if (ImGui::BeginChild("script-dev-footer", ImVec2(0.0f, 0.0f), false, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse))
        DrawBottomBar(selected);
    ImGui::EndChild();
}

void ScriptDevToolsService::DrawStatusBar() {
    const ScriptDevStatusSnapshot status = GetStatusSnapshot();
    ImGui::TextColored(ImVec4(0.70f, 0.77f, 0.82f, 1.0f), "%s", status.HotReloadStatus.c_str());
    ImGui::Text("loaded %zu", status.LoadedCount);
    ImGui::SameLine();
    ImGui::TextColored(ImVec4(0.92f, 0.36f, 0.34f, 1.0f), "failed %zu", status.FailedCount);
    ImGui::SameLine();
    ImGui::Text("logs %llu", static_cast<unsigned long long>(status.EventCount));
    ImGui::SameLine();
    ImGui::Text("dropped %llu", static_cast<unsigned long long>(status.DroppedEvents));
    if (status.PendingActions != 0 || status.DroppedActions != 0) {
        ImGui::SameLine();
        ImGui::Text("actions %zu", status.PendingActions);
        ImGui::SameLine();
        ImGui::Text("action dropped %llu", static_cast<unsigned long long>(status.DroppedActions));
    }
}

void ScriptDevToolsService::DrawModList() {
    if (m_Snapshots.empty()) {
        ImGui::TextDisabled("No script mods.");
        return;
    }

    ImGuiListClipper clipper;
    clipper.Begin(static_cast<int>(m_Snapshots.size()));
    while (clipper.Step()) {
        for (int i = clipper.DisplayStart; i < clipper.DisplayEnd; ++i) {
            const ScriptModSnapshot &snapshot = m_Snapshots[static_cast<size_t>(i)];
            const bool selected = snapshot.Id == m_SelectedModId;
            ImGui::PushStyleColor(ImGuiCol_Text, ModListTextColor(snapshot.State));
            ImGui::PushID(i);
            if (ImGui::Selectable(snapshot.Id.c_str(), selected))
                m_SelectedModId = snapshot.Id;
            ImGui::PopID();
            ImGui::PopStyleColor();
            if (ImGui::IsItemHovered()) {
                ImGui::SetTooltip("state %s\nsource %s\nreload %s",
                                  snapshot.State.c_str(),
                                  snapshot.SourceKind.c_str(),
                                  snapshot.ReloadPolicy.c_str());
            }
        }
    }
}

void ScriptDevToolsService::DrawDiagnosticsTab(const ScriptModSnapshot *selected) {
    if (!selected) {
        ImGui::TextUnformatted("No script mod selected.");
        RegisterTextTestLandmark("No script mod selected.");
        return;
    }
    ImGui::TextUnformatted(selected->Name.c_str());
    ImGui::SameLine();
    ImGui::TextColored(StateColor(selected->State), "%s", selected->State.c_str());

    if (ImGui::BeginTable("script-dev-diagnostics-summary", 2, ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_RowBg)) {
        ImGui::TableSetupColumn("field", ImGuiTableColumnFlags_WidthFixed, 96.0f);
        ImGui::TableSetupColumn("value", ImGuiTableColumnFlags_WidthStretch);
        DrawDiagnosticMetaRow("id", selected->Id);
        DrawDiagnosticMetaRow("version", selected->Version);
        DrawDiagnosticMetaRow("entry", DisplayScriptPath(m_Context, selected->EntryPath));
        DrawDiagnosticMetaRow("reload", selected->ReloadPolicy);
        if (selected->PartiallyReleased) {
            DrawDiagnosticMetaRow("recovery", selected->RecoveryAction);
            if (!selected->PartialReleaseReason.empty())
                DrawDiagnosticMetaRow("partialRelease", selected->PartialReleaseReason);
        }
        ImGui::EndTable();
    }

    ImGui::Separator();
    DrawDiagnosticBlock("Last diagnostic", selected->LastDiagnosticInfo);
    ImGui::Separator();
    DrawDiagnosticBlock("Last reload", selected->LastReloadDiagnosticInfo);
    ImGui::Separator();
    ImGui::TextDisabled("runtime");
    ImGui::SameLine();
    ImGui::Text("mod %u", selected->ModGeneration);
    ImGui::SameLine();
    ImGui::Text("runtime %u", selected->RuntimeGeneration);
    ImGui::SameLine();
    ImGui::Text("reload %u", selected->ReloadAttemptId);
}

void ScriptDevToolsService::DrawReloadTab(const ScriptModSnapshot *selected) {
    if (!selected) {
        ImGui::TextUnformatted("No script mod selected.");
        RegisterTextTestLandmark("No script mod selected.");
        return;
    }
    ImGui::Text("policy %s", selected->ReloadPolicy.c_str());
    ImGui::Text("source %s", DisplayScriptPath(m_Context, selected->SourcePath).c_str());
    ImGui::TextWrapped("dry-run compiles and validates without calling candidate OnLoad or replacing runtime. Check State is explicit: it executes the live runtime's SaveState plus candidate migration hooks, and any side effects from those hooks are real and are not rolled back.");
}

void ScriptDevToolsService::DrawResourcesTab(const ScriptModSnapshot *selected) {
    if (!selected) {
        ImGui::TextUnformatted("No script mod selected.");
        RegisterTextTestLandmark("No script mod selected.");
        return;
    }
    const ScriptResourceSnapshot &resources = selected->Resources;
    if (ImGui::BeginTable("script-dev-resource-table", 2, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV)) {
        auto row = [](const char *name, size_t value) {
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(name);
            ImGui::TableNextColumn();
            ImGui::Text("%zu", value);
        };
        row("timers", resources.Timers);
        row("commands", resources.Commands);
        row("datashare requests", resources.DataShareRequests);
        row("callbacks", resources.Callbacks);
        row("host registrations", resources.HostRegistrations);
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        ImGui::TextUnformatted("active calls");
        ImGui::TableNextColumn();
        ImGui::Text("%d", resources.ActiveCalls);
        ImGui::EndTable();
    }
    if (!selected->Callbacks.empty()) {
        ImGui::Separator();
        for (const std::string &callback : selected->Callbacks)
            ImGui::BulletText("%s", callback.c_str());
    }
}

void ScriptDevToolsService::DrawDependenciesTab(const ScriptModSnapshot *selected) {
    if (!selected) {
        ImGui::TextUnformatted("No script mod selected.");
        RegisterTextTestLandmark("No script mod selected.");
        return;
    }
    ImGui::TextDisabled("runtime dependencies");
    if (ImGui::BeginTable("script-dev-dep-table", 4, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV)) {
        ImGui::TableSetupColumn("id", ImGuiTableColumnFlags_WidthStretch);
        ImGui::TableSetupColumn("min", ImGuiTableColumnFlags_WidthFixed, 70.0f);
        ImGui::TableSetupColumn("type", ImGuiTableColumnFlags_WidthFixed, 70.0f);
        ImGui::TableSetupColumn("state", ImGuiTableColumnFlags_WidthFixed, 70.0f);
        ImGui::TableHeadersRow();
        for (const auto &item : selected->Dependencies) {
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(item.Id.c_str());
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(item.MinVersion.c_str());
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(item.Optional ? "optional" : "required");
            ImGui::TableNextColumn();
            ImGui::TextColored(item.Satisfied ? ImVec4(0.48f, 0.74f, 0.48f, 1.0f) : ImVec4(0.92f, 0.36f, 0.34f, 1.0f),
                               "%s",
                               item.Satisfied ? "ok" : "missing");
        }
        ImGui::EndTable();
    }
    if (selected->Dependencies.empty())
        ImGui::TextDisabled("none");

    ImGui::Separator();
    ImGui::TextDisabled("source libraries");
    if (ImGui::BeginTable("script-dev-source-lib-table", 3, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_Resizable)) {
        ImGui::TableSetupColumn("id", ImGuiTableColumnFlags_WidthStretch);
        ImGui::TableSetupColumn("version", ImGuiTableColumnFlags_WidthFixed, 82.0f);
        ImGui::TableSetupColumn("root", ImGuiTableColumnFlags_WidthStretch);
        ImGui::TableHeadersRow();
        for (const auto &item : selected->SourceLibraries) {
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(item.Id.c_str());
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(item.Version.c_str());
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(DisplayScriptPath(m_Context, item.RootDirectory).c_str());
        }
        ImGui::EndTable();
    }
    if (selected->SourceLibraries.empty())
        ImGui::TextDisabled("none");

    ImGui::Separator();
    ImGui::TextDisabled("source include graph");
    if (ImGui::BeginTable("script-dev-source-include-table", 5, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_Resizable)) {
        ImGui::TableSetupColumn("from", ImGuiTableColumnFlags_WidthStretch);
        ImGui::TableSetupColumn("line", ImGuiTableColumnFlags_WidthFixed, 50.0f);
        ImGui::TableSetupColumn("to", ImGuiTableColumnFlags_WidthStretch);
        ImGui::TableSetupColumn("owner", ImGuiTableColumnFlags_WidthFixed, 140.0f);
        ImGui::TableSetupColumn("include", ImGuiTableColumnFlags_WidthStretch);
        ImGui::TableHeadersRow();
        for (const auto &item : selected->SourceIncludeEdges) {
            const std::string owner = item.LibraryOwned
                                          ? ScriptLibraryPackageKey(item.LibraryId, item.LibraryVersion)
                                          : "mod";
            const std::string line = item.Line == 0 ? std::string() : std::to_string(item.Line);
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(item.FromSection.c_str());
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(line.c_str());
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(item.ToSection.c_str());
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(owner.c_str());
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(item.Include.c_str());
        }
        ImGui::EndTable();
    }
    if (selected->SourceIncludeEdges.empty())
        ImGui::TextDisabled("none");

    ImGui::Separator();
    ImGui::TextDisabled("source files");
    if (ImGui::BeginTable("script-dev-source-file-table", 4, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_Resizable)) {
        ImGui::TableSetupColumn("section", ImGuiTableColumnFlags_WidthStretch);
        ImGui::TableSetupColumn("owner", ImGuiTableColumnFlags_WidthFixed, 140.0f);
        ImGui::TableSetupColumn("hash", ImGuiTableColumnFlags_WidthFixed, 98.0f);
        ImGui::TableSetupColumn("path", ImGuiTableColumnFlags_WidthStretch);
        ImGui::TableHeadersRow();
        for (const auto &item : selected->SourceDependencies) {
            const std::string owner = item.LibraryOwned
                                          ? ScriptLibraryPackageKey(item.LibraryId, item.LibraryVersion)
                                          : "mod";
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(item.VirtualSection.c_str());
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(owner.c_str());
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(ShortHash(item.ContentHash).c_str());
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(DisplayScriptPath(m_Context, item.PhysicalPath).c_str());
        }
        ImGui::EndTable();
    }
    if (selected->SourceDependencies.empty())
        ImGui::TextDisabled("none");
}

void ScriptDevToolsService::DrawLogsTab() {
    DrawLogFilters();
    RebuildLogCacheIfNeeded();

    const float availableHeight = ImGui::GetContentRegionAvail().y;
    const float detailHeight = std::max(115.0f, availableHeight * 0.34f);
    const float tableHeight = std::max(150.0f, availableHeight - detailHeight - ImGui::GetFrameHeightWithSpacing() - 10.0f);

    DrawLogTable(tableHeight);

    const ScriptDevEvent *selectedLog = FindSelectedLog();
    if (selectedLog && ImGui::Button("Copy Full Log"))
        CopyLogToClipboard(*selectedLog);
    if (selectedLog) {
        ImGui::SameLine();
        if (ImGui::Button("Copy Message"))
            CopyLogMessageToClipboard(*selectedLog);
    }
    DrawLogDetail(selectedLog);
}

void ScriptDevToolsService::DrawLogFilters() {
    const ImGuiStyle &style = ImGui::GetStyle();

    ImGui::TextUnformatted("Level");
    ImGui::SameLine();
    ImGui::SetNextItemWidth(96.0f);
    ImGui::Combo("##script-dev-severity", &m_EventSeverityFilter, "all\0info\0warn\0error\0");
    ImGui::SameLine();
    ImGui::TextUnformatted("Source");
    ImGui::SameLine();
    const float columnsButtonWidth = ImGui::CalcTextSize("Columns").x + style.FramePadding.x * 2.0f;
    const float sourceWidth = std::max(1.0f, ImGui::GetContentRegionAvail().x - columnsButtonWidth - style.ItemSpacing.x);
    ImGui::SetNextItemWidth(sourceWidth);
    ImGui::InputText("##script-dev-source", m_EventSourceFilter, sizeof(m_EventSourceFilter));
    ImGui::SameLine();
    DrawLogColumnsMenu();

    ImGui::TextUnformatted("Search");
    ImGui::SameLine();
    SetNextItemWidthToLineEnd();
    ImGui::InputText("##script-dev-search", m_EventSearch, sizeof(m_EventSearch));

    ImGui::Checkbox("This Mod", &m_LogSelectedModOnly);
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Only show logs whose mod id matches the selected mod.");
    ImGui::SameLine();
    ImGui::Checkbox("Reload Only", &m_LogReloadOnly);
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Only show reload lifecycle logs.");
    ImGui::SameLine();
    ImGui::Checkbox("Pause", &m_PauseEventScroll);
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Pause auto scroll.");
    ImGui::SameLine(0.0f, style.ItemSpacing.x * 2.0f);
    if (ImGui::Button(m_ShowAdvancedLogFilters ? "Hide Advanced" : "Advanced"))
        m_ShowAdvancedLogFilters = !m_ShowAdvancedLogFilters;

    if (m_ShowAdvancedLogFilters) {
        ImGui::TextUnformatted("Event");
        ImGui::SameLine();
        SetNextItemWidthToLineEnd();
        ImGui::InputText("##script-dev-code", m_EventCodeFilter, sizeof(m_EventCodeFilter));
        ImGui::TextUnformatted("Reload Id");
        ImGui::SameLine();
        SetNextItemWidthToLineEnd();
        ImGui::InputText("##script-dev-attempt", m_EventAttemptFilter, sizeof(m_EventAttemptFilter));
    }
}

void ScriptDevToolsService::RebuildLogCacheIfNeeded() {
    uint64_t eventGeneration = 0;
    {
        std::lock_guard<std::mutex> lock(m_EventMutex);
        eventGeneration = m_EventStore.GetGeneration();
    }
    const ScriptDevLogFilters filters = {kLogSeverityFilters[m_EventSeverityFilter],
                                         m_EventCodeFilter,
                                         m_EventSourceFilter,
                                         m_EventAttemptFilter,
                                         m_EventSearch,
                                         m_SelectedModId,
                                         m_LogSelectedModOnly,
                                         m_LogReloadOnly};
    if (eventGeneration != m_FilteredEventCacheGeneration ||
        m_EventSeverityFilter != m_FilteredEventSeverityFilter ||
        filters.Code != m_FilteredEventCodeFilter ||
        filters.Source != m_FilteredEventSourceFilter ||
        filters.Attempt != m_FilteredEventAttemptFilter ||
        filters.Text != m_FilteredEventSearch ||
        filters.SelectedModId != m_FilteredEventSelectedModId ||
        filters.SelectedModOnly != m_FilteredEventSelectedModOnly ||
        filters.ReloadOnly != m_FilteredEventReloadOnly) {
        m_FilteredEventCache = FilterScriptDevEvents(GetEventSnapshot(), filters, 1000);
        m_FilteredEventCacheGeneration = eventGeneration;
        m_FilteredEventSeverityFilter = m_EventSeverityFilter;
        m_FilteredEventCodeFilter = filters.Code;
        m_FilteredEventSourceFilter = filters.Source;
        m_FilteredEventAttemptFilter = filters.Attempt;
        m_FilteredEventSearch = filters.Text;
        m_FilteredEventSelectedModId = filters.SelectedModId;
        m_FilteredEventSelectedModOnly = filters.SelectedModOnly;
        m_FilteredEventReloadOnly = filters.ReloadOnly;
        ++m_FilteredEventCacheRevision;
    }
}

void ScriptDevToolsService::RebuildSortedLogCacheIfNeeded(ImGuiTableSortSpecs *sortSpecs) {
    const std::string sortKey = LogSortSpecsKey(sortSpecs);
    if (m_SortedEventSourceRevision != m_FilteredEventCacheRevision ||
        sortKey != m_SortedEventSortKey) {
        m_SortedEventCache = m_FilteredEventCache;
        SortLogs(m_SortedEventCache, sortSpecs);
        m_SortedEventSourceRevision = m_FilteredEventCacheRevision;
        m_SortedEventSortKey = sortKey;
    }
    if (sortSpecs)
        sortSpecs->SpecsDirty = false;
}

void ScriptDevToolsService::DrawLogColumnsMenu() {
    if (ImGui::Button("Columns##script-dev-log-columns-button"))
        ImGui::OpenPopup("script-dev-log-columns-popup");
    if (ImGui::BeginPopup("script-dev-log-columns-popup")) {
        for (int column = 0; column < LogColumnCount; ++column)
            ImGui::MenuItem(kLogColumns[column].Label, nullptr, &m_LogColumnVisible[column]);
        ImGui::EndPopup();
    }
}

void ScriptDevToolsService::DrawLogTable(float tableHeight) {
    if (ImGui::BeginChild("script-dev-logs-table", ImVec2(0, tableHeight), true)) {
        const ImGuiTableFlags tableFlags = ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV |
                                           ImGuiTableFlags_Resizable | ImGuiTableFlags_Reorderable |
                                           ImGuiTableFlags_Sortable | ImGuiTableFlags_SortMulti |
                                           ImGuiTableFlags_ScrollX;
        if (ImGui::BeginTable("logs", LogColumnCount, tableFlags)) {
            ImGui::TableSetupScrollFreeze(0, 1);
            SetupLogColumns(m_LogColumnVisible);
            ImGui::TableHeadersRow();

            RebuildSortedLogCacheIfNeeded(ImGui::TableGetSortSpecs());
            ImGuiListClipper clipper;
            clipper.Begin(static_cast<int>(m_SortedEventCache.size()));
            while (clipper.Step()) {
                for (int i = clipper.DisplayStart; i < clipper.DisplayEnd; ++i)
                    DrawLogRow(m_SortedEventCache[static_cast<size_t>(i)]);
            }
            ImGui::EndTable();
        }
        if (!m_PauseEventScroll && ImGui::GetScrollY() >= ImGui::GetScrollMaxY() - 8.0f)
            ImGui::SetScrollHereY(1.0f);
    }
    ImGui::EndChild();
}

void ScriptDevToolsService::DrawLogRow(const ScriptDevEvent &event) {
    ImGui::TableNextRow();
    bool selectableDrawn = false;
    const bool selected = m_SelectedEventSequence == event.Sequence;
    for (int column = 0; column < LogColumnCount; ++column) {
        if (!m_LogColumnVisible[column] || !ImGui::TableSetColumnIndex(column))
            continue;

        const std::string text = LogCellText(m_Context, event, column);
        if (!selectableDrawn) {
            const std::string label = text + "##script-dev-log-row-" + std::to_string(event.Sequence);
            if (ImGui::Selectable(label.c_str(), selected, ImGuiSelectableFlags_SpanAllColumns))
                m_SelectedEventSequence = event.Sequence;
            selectableDrawn = true;
        } else if (column == LogColumnLevel) {
            ImGui::TextColored(SeverityColor(event.Severity), "%s", text.c_str());
        } else {
            ImGui::TextUnformatted(text.c_str());
        }
    }
}

const ScriptDevEvent *ScriptDevToolsService::FindSelectedLog() const {
    for (const auto &event : m_FilteredEventCache) {
        if (event.Sequence == m_SelectedEventSequence) {
            return &event;
        }
    }
    return nullptr;
}

void ScriptDevToolsService::CopyLogToClipboard(const ScriptDevEvent &event) const {
    std::ostringstream stream;
    stream << "sequence: " << event.Sequence << '\n'
           << "time: " << FormatTimestamp(event.TimestampMs) << '\n'
           << "severity: " << ToString(event.Severity) << '\n'
           << "eventCode: " << event.Code << '\n'
           << "mod: " << event.ModId << '\n'
           << "phase: " << event.Phase << '\n'
           << "reload: " << event.ReloadAttemptId << '\n'
           << "source: " << DisplayScriptPath(m_Context, event.SourcePath) << '\n'
           << "message: " << DisplayEventMessage(m_Context, event) << '\n';
    if (!event.Fields.empty()) {
        stream << "fields:\n";
        for (const auto &field : event.Fields)
            stream << "  " << field.Key << ": " << DisplayEventFieldValue(m_Context, event, field) << '\n';
    }
    ImGui::SetClipboardText(stream.str().c_str());
}

void ScriptDevToolsService::CopyLogMessageToClipboard(const ScriptDevEvent &event) const {
    const std::string message = DisplayEventMessage(m_Context, event);
    ImGui::SetClipboardText(message.c_str());
}

void ScriptDevToolsService::DrawLogDetail(const ScriptDevEvent *selectedLog) {
    if (ImGui::BeginChild("script-dev-log-detail", ImVec2(0, 0), true)) {
        if (selectedLog) {
            ImGui::Text("#%llu  %s  %s",
                        static_cast<unsigned long long>(selectedLog->Sequence),
                        FormatTimestamp(selectedLog->TimestampMs).c_str(),
                        ToString(selectedLog->Severity));
            if (selectedLog->Code != "LogLine") {
                ImGui::SameLine();
                ImGui::TextColored(SeverityColor(selectedLog->Severity), "event %s", selectedLog->Code.c_str());
            }
            const std::string source = DisplayScriptPath(m_Context, ScriptDevLogSource(*selectedLog));
            if (!source.empty())
                ImGui::Text("source %s", source.c_str());
            if (selectedLog->ReloadAttemptId != 0)
                ImGui::Text("reload %u", selectedLog->ReloadAttemptId);
            if (!selectedLog->ModId.empty() && selectedLog->ModId != source)
                ImGui::Text("mod %s", selectedLog->ModId.c_str());
            const std::string sourcePath = DisplayScriptPath(m_Context, selectedLog->SourcePath);
            if (!sourcePath.empty() && sourcePath != source)
                ImGui::TextWrapped("file %s", sourcePath.c_str());
            ImGui::Separator();
            ImGui::TextWrapped("%s", DisplayEventMessage(m_Context, *selectedLog).c_str());
            if (!selectedLog->Fields.empty()) {
                ImGui::Separator();
                for (const auto &field : selectedLog->Fields) {
                    const std::string value = DisplayEventFieldValue(m_Context, *selectedLog, field);
                    if (field.Key == "stack") {
                        ImGui::TextUnformatted("stack");
                        ImGui::TextWrapped("%s", value.c_str());
                    } else {
                        ImGui::TextWrapped("%s: %s", field.Key.c_str(), value.c_str());
                    }
                }
            }
        } else {
            ImGui::TextUnformatted("Select a log line to inspect the full message.");
        }
    }
    ImGui::EndChild();
}

void ScriptDevToolsService::DrawBottomBar(const ScriptModSnapshot *selected) {
    ImGui::Separator();
    const bool hasSelection = selected != nullptr;
    if (!hasSelection)
        ImGui::BeginDisabled();
    if (ImGui::Button("Dry Run")) {
        ScriptDevAction action;
        action.Kind = ScriptDevActionKind::Reload;
        action.ModId = selected ? selected->Id : "";
        action.ReloadOptions.DryRun = true;
        EnqueueAction(action);
    }
    ImGui::SameLine();
    if (ImGui::Button("Check State Signatures")) {
        ScriptDevAction action;
        action.Kind = ScriptDevActionKind::Reload;
        action.ModId = selected ? selected->Id : "";
        action.ReloadOptions.DryRun = true;
        action.ReloadOptions.CheckStateHooks = true;
        EnqueueAction(action);
    }
    ImGui::SameLine();
    if (ImGui::Button("Reload")) {
        ScriptDevAction action;
        action.Kind = ScriptDevActionKind::Reload;
        action.ModId = selected ? selected->Id : "";
        EnqueueAction(action);
    }
    if (!hasSelection)
        ImGui::EndDisabled();
    ImGui::SameLine();
    if (ImGui::Button("Watch On")) {
        ScriptDevAction action;
        action.Kind = ScriptDevActionKind::Watch;
        action.WatchEnabled = true;
        EnqueueAction(action);
    }
    ImGui::SameLine();
    if (ImGui::Button("Watch Off")) {
        ScriptDevAction action;
        action.Kind = ScriptDevActionKind::Watch;
        action.WatchEnabled = false;
        EnqueueAction(action);
    }
    ImGui::SameLine();
    if (ImGui::Button("Clear Logs")) {
        ScriptDevAction action;
        action.Kind = ScriptDevActionKind::ClearEvents;
        EnqueueAction(action);
    }
    ImGui::SameLine();
    if (ImGui::Button("Close"))
        Hide();
}

} // namespace BML
