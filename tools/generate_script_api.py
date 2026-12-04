#!/usr/bin/env python3
"""Publish BML editor declarations reflected by the AngelScript runtime.

CKAngelScript's public reflection omits native @+ ownership annotations.
Restore them from the C++ registration declarations keyed by
(namespace, class_name, canonical_signature), and fail loudly if any
registration source is missing or any @+ annotation fails to match.
"""
from __future__ import annotations

import argparse
import ast
from pathlib import Path
import re

BEGIN = "// BEGIN BML+ REGISTERED API"
END = "// END BML+ REGISTERED API"

BINDING_SOURCES = (
    "src/AngelScript/AngelScriptBindings.cpp",
    "src/AngelScript/Bindings/ScriptBindingsCore.cpp",
    "src/AngelScript/Bindings/ScriptBindingsConfig.cpp",
    "src/AngelScript/Bindings/ScriptBindingsInput.cpp",
    "src/AngelScript/Bindings/ScriptBindingsEvents.cpp",
    "src/AngelScript/Bindings/ScriptBindingsTimers.cpp",
    "src/AngelScript/Bindings/ScriptBindingsCommands.cpp",
    "src/AngelScript/Bindings/ScriptBindingsUi.cpp",
    "src/AngelScript/Bindings/ScriptBindingsGameplay.cpp",
    "src/AngelScript/Bindings/ScriptBindingsDataShare.cpp",
    "src/AngelScript/Bindings/ScriptBindingsEngine.cpp",
    "src/AngelScript/Bindings/ScriptBindingsImc.cpp",
    "src/AngelScript/ScriptBehaviorBindings.inc",
)

_NS_PREFIX_RE = re.compile(
    r"\b(?:BML::)?(?:Behavior|Detail|Gameplay|Scene|Speedrun|Time|Engine|Physics|Text|Bui|Path)::"
    r"|\bBML::"
)
_STRING_LITERAL_RE = re.compile(r'"(?:\\.|[^"\\])*"')
_STRING_GROUP_RE = re.compile(r'(?:"(?:\\.|[^"\\])*"\s*)+')
_NAMESPACE_OPEN_RE = re.compile(r'ScopedScriptNamespace\s+\w+\s*\(\s*[^,]+,\s*"([^"]*)"\s*\)')
_SET_NAMESPACE_RE = re.compile(r'SetDefaultNamespace\(\s*"([^"]*)"\s*\)')
_CONST_ARRAY_RE = re.compile(
    r'const\s+char\s*\*\s*(\w+)\s*\[\s*\]\s*=\s*\{([^}]*)\}\s*;'
)
_FOR_ARRAY_RE = re.compile(r'for\s*\(\s*const\s+char\s*\*\s*(\w+)\s*:\s*(\w+)\s*\)')
_REGISTER_METHOD_RE = re.compile(
    r'RegisterObjectMethod\s*\(\s*("(?:\\.|[^"\\])*"|\w+)\s*,\s*((?:"(?:\\.|[^"\\])*"\s*)+),'
)
_BEHAVIOR_METHOD_RE = re.compile(
    r'BML_BEHAVIOR_(?:DIRECT_)?METHOD\s*\(\s*[^,]+,\s*("(?:\\.|[^"\\])*")\s*,\s*((?:"(?:\\.|[^"\\])*"\s*)+),'
)
_REGISTER_GLOBAL_RE = re.compile(
    r'RegisterGlobalFunction\s*\(\s*((?:"(?:\\.|[^"\\])*"\s*)+),'
)
_EVENT_PAIR_RE = re.compile(
    r'^\s*BML_AS_REGISTER_EVENT_PAIR\(\s*"([^"]+)"\s*,\s*"([^"]+)"\s*,',
    re.MULTILINE,
)
_GAME_EVENT_SHORTCUT_RE = re.compile(
    r'^\s*BML_AS_REGISTER_GAME_EVENT_SHORTCUT\(\s*([A-Za-z0-9_]+)\s*\)',
    re.MULTILINE,
)


def _strip_comments_and_macros(source: str) -> str:
    """Remove C/C++ comments and #define bodies while preserving line structure."""
    # Remove block comments and line comments outside string literals.
    out: list[str] = []
    i = 0
    n = len(source)
    while i < n:
        ch = source[i]
        if ch == '"':
            j = i + 1
            while j < n:
                if source[j] == '\\':
                    j += 2
                    continue
                if source[j] == '"':
                    j += 1
                    break
                j += 1
            out.append(source[i:j])
            i = j
        elif ch == '/' and i + 1 < n and source[i + 1] == '/':
            j = source.find('\n', i)
            if j == -1:
                break
            out.append('\n')
            i = j + 1
        elif ch == '/' and i + 1 < n and source[i + 1] == '*':
            j = source.find('*/', i + 2)
            if j == -1:
                break
            out.append('\n' * source[i:j + 2].count('\n'))
            i = j + 2
        else:
            out.append(ch)
            i += 1
    cleaned = "".join(out)

    # Strip #define directives (including backslash-continued macro bodies)
    # so macro templates are not mistakenly parsed as concrete registrations.
    lines = cleaned.splitlines(keepends=True)
    result_lines: list[str] = []
    in_define = False
    for line in lines:
        if not in_define and re.match(r'^\s*#\s*define\b', line):
            in_define = line.rstrip('\r\n').endswith('\\')
            result_lines.append('\n')
            continue
        if in_define:
            in_define = line.rstrip('\r\n').endswith('\\')
            result_lines.append('\n')
            continue
        result_lines.append(line)
    return "".join(result_lines)


def _eval_cpp_string_group(group: str) -> str:
    return "".join(ast.literal_eval(tok.group(0)) for tok in _STRING_LITERAL_RE.finditer(group))


def _brace_depths(text: str) -> list[int]:
    """Return brace depth at each character offset, ignoring braces inside strings."""
    depths = [0] * (len(text) + 1)
    depth = 0
    in_string = False
    escaped = False
    for idx, ch in enumerate(text):
        depths[idx] = depth
        if in_string:
            if escaped:
                escaped = False
            elif ch == '\\':
                escaped = True
            elif ch == '"':
                in_string = False
            continue
        if ch == '"':
            in_string = True
        elif ch == '{':
            depth += 1
        elif ch == '}':
            depth = max(0, depth - 1)
    depths[len(text)] = depth
    return depths


def _active_namespace_at(text: str) -> list[str]:
    """Compute the active AngelScript namespace at every character offset."""
    ns_events: list[tuple[int, str, str]] = []
    for match in _NAMESPACE_OPEN_RE.finditer(text):
        ns_events.append((match.start(), "scoped", match.group(1)))
    for match in _SET_NAMESPACE_RE.finditer(text):
        ns_events.append((match.start(), "set", match.group(1)))
    ns_events.sort(key=lambda item: item[0])

    # Build brace-scoped namespace timeline.
    event_idx = 0
    scope_stack: list[tuple[int, str]] = []  # (brace_depth_where_declared, previous_ns)
    current_ns = ""
    depth = 0
    in_string = False
    escaped = False
    namespaces = [""] * (len(text) + 1)
    for idx, ch in enumerate(text):
        while event_idx < len(ns_events) and ns_events[event_idx][0] == idx:
            _, kind, target_ns = ns_events[event_idx]
            if kind == "scoped":
                scope_stack.append((depth, current_ns))
                current_ns = target_ns
            else:
                current_ns = target_ns
            event_idx += 1
        namespaces[idx] = current_ns
        if in_string:
            if escaped:
                escaped = False
            elif ch == '\\':
                escaped = True
            elif ch == '"':
                in_string = False
            continue
        if ch == '"':
            in_string = True
        elif ch == '{':
            depth += 1
        elif ch == '}':
            depth = max(0, depth - 1)
            while scope_stack and scope_stack[-1][0] > depth:
                _, prev_ns = scope_stack.pop()
                current_ns = prev_ns
    namespaces[len(text)] = current_ns
    return namespaces


def _collect_string_arrays(text: str) -> dict[str, tuple[str, ...]]:
    arrays: dict[str, tuple[str, ...]] = {}
    for match in _CONST_ARRAY_RE.finditer(text):
        name, body = match.groups()
        items = tuple(ast.literal_eval(tok.group(0)) for tok in _STRING_LITERAL_RE.finditer(body))
        if items:
            arrays[name] = items
    return arrays


def _active_loop_vars_at(text: str, arrays: dict[str, tuple[str, ...]], pos: int) -> dict[str, tuple[str, ...]]:
    """Find active range-for string-array bindings enclosing `pos`."""
    active: dict[str, tuple[str, ...]] = {}
    for match in _FOR_ARRAY_RE.finditer(text):
        if match.end() > pos:
            break
        var_name, array_name = match.groups()
        if array_name not in arrays:
            continue
        # Find the opening '{' of the loop body and its matching '}'.
        brace_open = text.find('{', match.end())
        if brace_open == -1 or brace_open > pos:
            continue
        depth = 0
        in_string = False
        escaped = False
        brace_close = -1
        for i in range(brace_open, len(text)):
            ch = text[i]
            if in_string:
                if escaped:
                    escaped = False
                elif ch == '\\':
                    escaped = True
                elif ch == '"':
                    in_string = False
                continue
            if ch == '"':
                in_string = True
            elif ch == '{':
                depth += 1
            elif ch == '}':
                depth -= 1
                if depth == 0:
                    brace_close = i
                    break
        if brace_open < pos < brace_close:
            active[var_name] = arrays[array_name]
    return active


def canonical(declaration: str) -> str:
    declaration = _NS_PREFIX_RE.sub("", declaration).replace("@+", "@")
    declaration = re.sub(r"\barray<([^<>]+)>", r"\1[]", declaration)
    return re.sub(r"\s+", "", declaration).rstrip(";")


def _markers_for(declaration: str) -> tuple[int, ...]:
    return tuple(
        index
        for index, match in enumerate(re.finditer("@", declaration))
        if declaration[match.end():].startswith("+")
    )


def _extract_source_annotations(source: str) -> dict[tuple[str, str, str], tuple[int, ...]]:
    cleaned = _strip_comments_and_macros(source)
    namespaces = _active_namespace_at(cleaned)
    arrays = _collect_string_arrays(cleaned)
    found: dict[tuple[str, str, str], tuple[int, ...]] = {}
    matched_spans: list[tuple[int, int]] = []

    def record(ns: str, cls: str, decl: str, span: tuple[int, int]) -> None:
        matched_spans.append(span)
        if "@+" not in decl or "(" not in decl:
            return
        markers = _markers_for(decl)
        if not markers:
            return
        key = (ns, cls, canonical(decl))
        existing = found.get(key)
        if existing is not None and existing != markers:
            raise ValueError(
                f"Conflicting @+ annotation markers for {ns}::{cls}::{decl}: "
                f"{existing} vs {markers}"
            )
        found[key] = markers

    for match in _REGISTER_METHOD_RE.finditer(cleaned):
        cls_token, decl_group = match.groups()
        decl = _eval_cpp_string_group(decl_group)
        ns = namespaces[match.start()]
        if cls_token.startswith('"'):
            classes = (ast.literal_eval(cls_token),)
        else:
            loop_vars = _active_loop_vars_at(cleaned, arrays, match.start())
            if cls_token not in loop_vars:
                if "@+" in decl:
                    raise ValueError(
                        f"Unable to resolve class variable '{cls_token}' for declaration: {decl}"
                    )
                continue
            classes = loop_vars[cls_token]
        for cls in classes:
            record(ns, cls, decl, match.span(2))

    for match in _BEHAVIOR_METHOD_RE.finditer(cleaned):
        cls_token, decl_group = match.groups()
        cls = ast.literal_eval(cls_token)
        decl = _eval_cpp_string_group(decl_group)
        ns = namespaces[match.start()]
        record(ns, cls, decl, match.span(2))

    for match in _REGISTER_GLOBAL_RE.finditer(cleaned):
        decl = _eval_cpp_string_group(match.group(1))
        ns = namespaces[match.start()]
        record(ns, "", decl, match.span(1))

    for match in _EVENT_PAIR_RE.finditer(cleaned):
        method_name, funcdef_type = match.groups()
        ns = namespaces[match.start()]
        record(ns, "Events", f"int {method_name}({funcdef_type}@+ callback) const", match.span())
        record(
            ns,
            "Events",
            f"int {method_name}({funcdef_type}@+ callback, EventHandle@ &out handle) const",
            match.span(),
        )

    for match in _GAME_EVENT_SHORTCUT_RE.finditer(cleaned):
        suffix = match.group(1)
        ns = namespaces[match.start()]
        record(ns, "Events", f"int On{suffix}(EventCallback@+ callback) const", match.span())
        record(
            ns,
            "Events",
            f"int On{suffix}(EventCallback@+ callback, EventHandle@ &out handle) const",
            match.span(),
        )

    # Verify no string literal containing @+ went unrecognized by the registration patterns.
    for group in _STRING_GROUP_RE.finditer(cleaned):
        text = _eval_cpp_string_group(group.group(0))
        if "@+" not in text or "(" not in text:
            continue
        start, end = group.span()
        if any(span_start <= start and end <= span_end for span_start, span_end in matched_spans):
            continue
        raise ValueError(f"Unrecognized @+ registration string literal: {text}")

    return found


def annotations(root: Path, *, require_sources: bool = True) -> dict[tuple[str, str, str], tuple[int, ...]]:
    found: dict[tuple[str, str, str], tuple[int, ...]] = {}
    for rel_path in BINDING_SOURCES:
        source = root / rel_path
        if not source.exists():
            if require_sources:
                raise FileNotFoundError(f"Missing AngelScript binding source in manifest: {source}")
            continue
        extracted = _extract_source_annotations(source.read_text(encoding="utf-8"))
        for key, markers in extracted.items():
            existing = found.get(key)
            if existing is not None and existing != markers:
                raise ValueError(f"Conflicting @+ annotation for {key}: {existing} vs {markers}")
            found[key] = markers

    # Guard against newly added binding units in src/AngelScript/Bindings/*.cpp omitted from BINDING_SOURCES.
    bindings_dir = root / "src/AngelScript/Bindings"
    if require_sources and bindings_dir.is_dir():
        manifest_set = {Path(rel).as_posix() for rel in BINDING_SOURCES}
        for candidate in sorted(bindings_dir.glob("*.cpp")):
            rel = candidate.relative_to(root).as_posix()
            if rel not in manifest_set and "RegisterObjectMethod" in candidate.read_text(encoding="utf-8"):
                raise ValueError(
                    f"Binding unit '{rel}' registers script methods but is missing from BINDING_SOURCES."
                )

    return found


def prepare(export: str, root: Path, *, require_sources: bool = True) -> str:
    auto_handles = annotations(root, require_sources=require_sources)
    matched_keys: set[tuple[str, str, str]] = set()
    restored: list[str] = []

    ns_stack: list[str] = []
    block_stack: list[str] = []  # "ns", "class", "other"
    current_class = ""

    for raw_line in export.splitlines():
        line = raw_line.rstrip()
        stripped = line.strip()

        ns_match = re.match(r"^namespace\s+([A-Za-z0-9_:]+)\s*\{$", stripped)
        class_match = re.match(r"^class\s+([A-Za-z0-9_]+)\s*\{$", stripped)
        enum_match = re.match(r"^enum\s+([A-Za-z0-9_]+)\s*\{$", stripped)

        if ns_match:
            ns_stack.append(ns_match.group(1))
            block_stack.append("ns")
            restored.append(line)
            continue
        if class_match:
            current_class = class_match.group(1)
            block_stack.append("class")
            restored.append(line)
            continue
        if enum_match:
            block_stack.append("other")
            restored.append(line)
            continue
        if stripped == "}":
            if block_stack:
                popped = block_stack.pop()
                if popped == "ns" and ns_stack:
                    ns_stack.pop()
                elif popped == "class":
                    current_class = ""
            restored.append(line)
            continue

        if stripped and not stripped.startswith("//") and "(" in stripped and "@" in stripped:
            current_ns = "::".join(ns_stack)
            key = (current_ns, current_class, canonical(stripped))
            indices = auto_handles.get(key)
            if indices:
                matched_keys.add(key)
                number = -1

                def annotate(_match):
                    nonlocal number
                    number += 1
                    return "@+" if number in indices else "@"

                line = re.sub("@", annotate, line)

        restored.append(line)

    body = "\n".join(restored).strip() + "\n"
    # Refuse stale exports instead of silently publishing compatibility stubs.
    for obsolete in (
        "class InputHook",
        "class Logger",
        "interface Command {",
        "interface Timer {",
        "namespace Events {",
        "namespace CK {",
        "namespace Hook {",
        "BorrowCurrentContext(",
        "StateBag();",
        "class ModContext",
        "class TimerRef",
        "class CommandRef",
        "class MenuPageRef",
        "class CommandInvocation",
        "class InputBlock ",
        "interface DataShareRequest",
        "class GameplayService",
        "class SceneService",
        "class SpeedrunService",
        "class TimeService",
        "enum HudFlag ",
        "class ModuleBallDefinition",
        "class ModuleConvexDefinition",
        "class ModuleDefinition",
    ):
        if obsolete in body:
            raise ValueError(f"Obsolete authoring declaration in runtime export: {obsolete}")
    compact = canonical(body)
    for required in (
        "class Context",
        "Log@ Log() const",
        "Config@ Config() const",
        "Input@ Input() const",
        "Events@ Events() const",
        "Commands@ Commands() const",
        "BML::Engine::View@ Engine() const",
        "BML::Physics::View@ Physics() const",
        "BML::Text::View@ Text() const",
        "BML::Behavior::Session@ Behavior() const",
        "BML::Bui::View@ Bui() const",
        "DataShare@ DataShare(const string &in scope = \"\") const",
        "int List(ModList@ &out mods) const",
        "int List(CommandList@ &out commands) const",
        "int CheckDependencies(bool &out satisfied) const",
    ):
        if canonical(required) not in compact:
            raise ValueError(f"Missing registered declaration: {required}")

    unmatched = sorted(set(auto_handles.keys()) - matched_keys)
    if unmatched:
        preview = "\n".join(f"  - {ns}::{cls or '<global>'} :: {sig}" for ns, cls, sig in unmatched[:15])
        raise ValueError(
            f"Unmatched @+ annotations ({len(unmatched)} of {len(auto_handles)}):\n{preview}"
        )

    return ("// Generated by tools/generate_script_api.py from the Player runtime export.\n"
            "// Native @+ ownership annotations are restored from BML registrations.\n"
            "// Editor reference only; do not include this file in a Mod.\n\n" + body)


def combine(current: str, api: str) -> str:
    if BEGIN in current:
        start = current.index(BEGIN)
        stop = current.index(END, start) + len(END)
    else:
        start = current.index("namespace BML {")
        stop = current.index("} // namespace BML", start) + len("} // namespace BML")
    current = current[:start] + BEGIN + "\n" + api.rstrip() + "\n" + END + current[stop:]
    current = current.replace("// Generated by tools/generate_as_predefined.py.",
                              "// CKAngelScript/ImGui editor baseline with the reflected BML+ API.")
    current = re.sub(r"^// Exported symbols:.*\n", "", current, flags=re.MULTILINE)
    return current


def publish(root: Path, export: Path, check: bool, *, require_sources: bool = True) -> None:
    api = prepare(export.read_text(encoding="utf-8"), root, require_sources=require_sources)
    path = root / "docs/api/bml-script-mod-api.as"
    combined = root / "docs/api/as.predefined"
    outputs = {path: api, combined: combine(combined.read_text(encoding="utf-8"), api)}
    for target, text in outputs.items():
        if check:
            if target.read_text(encoding="utf-8") != text:
                raise ValueError(f"Stale script declarations: {target}")
        else:
            target.write_text(text, encoding="utf-8")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--export", type=Path, required=True,
                        help="bml-script-api.as dumped by ScriptExtensionLifecycleTest (BML_TEST_DUMP_API_OUT) or RunPostProcessTest.py --dump-api")
    parser.add_argument("--root", type=Path, default=Path(__file__).resolve().parents[1])
    parser.add_argument("--check", action="store_true")
    args = parser.parse_args()
    try:
        publish(args.root.resolve(), args.export.resolve(), args.check)
    except (OSError, ValueError) as error:
        parser.exit(1, f"{error}\n")


if __name__ == "__main__":
    main()
