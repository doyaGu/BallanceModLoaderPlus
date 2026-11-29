from __future__ import annotations

import json
from dataclasses import dataclass
from pathlib import Path
from typing import Any


# Preserve script names for the draw flags moved or renamed in Dear ImGui 1.93.
DRAW_FLAG_ALIASES = {
    "ImDrawFlags": {
        "ImDrawFlags_RoundCornersTopLeft": "ImDrawFlags_RoundTopLeft",
        "ImDrawFlags_RoundCornersTopRight": "ImDrawFlags_RoundTopRight",
        "ImDrawFlags_RoundCornersBottomLeft": "ImDrawFlags_RoundBottomLeft",
        "ImDrawFlags_RoundCornersBottomRight": "ImDrawFlags_RoundBottomRight",
        "ImDrawFlags_RoundCornersNone": "ImDrawFlags_RoundNone",
        "ImDrawFlags_RoundCornersTop": "ImDrawFlags_RoundTop",
        "ImDrawFlags_RoundCornersBottom": "ImDrawFlags_RoundBottom",
        "ImDrawFlags_RoundCornersLeft": "ImDrawFlags_RoundLeft",
        "ImDrawFlags_RoundCornersRight": "ImDrawFlags_RoundRight",
        "ImDrawFlags_RoundCornersAll": "ImDrawFlags_RoundAll",
        "ImDrawFlags_RoundCornersDefault_": "ImDrawFlags_RoundAll",
        "ImDrawFlags_RoundCornersMask_": "ImDrawFlags_RoundMask_",
    },
    "ImDrawListFlags": {
        "ImDrawListFlags_None": "ImDrawFlags_None",
        "ImDrawListFlags_AntiAliasedLines": "ImDrawFlags_AALines",
        "ImDrawListFlags_AntiAliasedLinesUseTex": "ImDrawFlags_AALines",
        "ImDrawListFlags_AntiAliasedFill": "ImDrawFlags_AAFill",
        "ImDrawListFlags_AllowVtxOffset": "ImDrawFlags_UseVtxOffset",
    },
}


@dataclass
class CImguiSource:
    definitions: dict[str, Any]
    structs_enums: dict[str, Any]
    enum_groups: dict[str, tuple[str, list[dict[str, Any]]]]


class CImguiSourceError(RuntimeError):
    pass


def load_json(path: Path) -> Any:
    with path.open("r", encoding="utf-8") as f:
        return json.load(f)


def build_enum_groups(structs_enums: dict[str, Any]) -> dict[str, tuple[str, list[dict[str, Any]]]]:
    groups: dict[str, tuple[str, list[dict[str, Any]]]] = {}
    for raw_name, values in structs_enums.get("enums", {}).items():
        type_name = raw_name[:-1] if raw_name.endswith("_") else raw_name
        groups[type_name] = (raw_name, values)
    draw_flags = groups.get("ImDrawFlags")
    if draw_flags:
        native_values = {entry["name"]: entry for entry in draw_flags[1]}
        for name, aliases in DRAW_FLAG_ALIASES.items():
            raw_name, values = groups.get(name, (f"{name}_", []))
            existing_names = {entry["name"] for entry in values}
            entries = [
                {**native_values[target], "name": alias}
                for alias, target in aliases.items()
                if target in native_values and alias not in existing_names
            ]
            groups[name] = (raw_name, values + entries)
    return groups


def load_cimgui_source(root: Path) -> CImguiSource:
    output_dir = root / "deps" / "cimgui" / "generator" / "output"
    definitions_path = output_dir / "definitions.json"
    structs_enums_path = output_dir / "structs_and_enums.json"
    missing = [path for path in (definitions_path, structs_enums_path) if not path.exists()]
    if missing:
        relative = ", ".join(str(path.relative_to(root)) for path in missing)
        raise CImguiSourceError(
            "generation requires Dear ImGui metadata files that are not present in this checkout: "
            + relative
            + ". Generate or restore the cimgui metadata before running asgen."
        )
    definitions = load_json(definitions_path)
    structs_enums = load_json(structs_enums_path)
    return CImguiSource(definitions=definitions, structs_enums=structs_enums, enum_groups=build_enum_groups(structs_enums))
