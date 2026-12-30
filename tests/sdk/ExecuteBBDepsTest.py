import argparse
import re
from pathlib import Path


def fail(message: str) -> None:
    raise SystemExit(f"ExecuteBB dependency check failed: {message}")


def includes(path: Path) -> set[str]:
    return set(re.findall(
        r'^\s*#include\s+["<]([^" >]+)[">]',
        path.read_text(encoding="utf-8"),
        flags=re.MULTILINE,
    ))


def main() -> None:
    parser = argparse.ArgumentParser()
    parser.add_argument("--source-root", required=True)
    args = parser.parse_args()

    root = Path(args.source_root).resolve()
    source = root / "src"
    behavior = source / "Behavior"
    facade = source / "Api" / "ExecuteBB.cpp"
    public = root / "include" / "BML"
    helper = source / "Api" / "ScriptHelper.cpp"
    if not facade.is_file() or not helper.is_file():
        fail("ExecuteBB or ScriptHelper API facade is missing")
    if "BML/ScriptHelper.h" not in includes(helper):
        fail("ScriptHelper must build against its public declaration")
    for include in includes(helper):
        if include.startswith(("Loader/", "Api/", "BML/Behavior")) or (
            include.startswith("Behavior/") and not include.startswith("Behavior/Engine/")
        ):
            fail(f"ScriptHelper depends on managed Behavior services: {include}")
    recipes = public / "BB"
    headers = [public / "ExecuteBB.h", public / "ScriptHelper.h", public / "Behavior.h",
               public / "Behavior.hpp", public / "BehaviorDescription.hpp",
               public / "BehaviorEdit.hpp", public / "Detail/Api.hpp", recipes / "Text.h"]
    for name in ("Logics", "Physics", "Force", "Objects", "Messages", "Recipe"):
        headers.extend((recipes / f"{name}.h", recipes / f"{name}.hpp"))
    for header in headers:
        if not header.is_file():
            fail(f"{header.name} public Building Block adapter is missing")
        content = header.read_text(encoding="utf-8")
        if "BML_BEHAVIOR_INTERNAL" in content:
            fail(f"{header.name} public adapter has a private compile mode")
        for include in includes(header):
            if include.startswith(("Behavior/", "Loader/", "Api/")):
                fail(f"{header.name} includes private header {include}")
    for legacy in ("Blocks", "Blocks.h", "Specs.h", "Specs.cpp", "Forces.h", "Forces.cpp",
                   "Sessions.h", "Sessions.cpp"):
        if (behavior / legacy).exists():
            fail(f"obsolete Behavior module remains: Behavior/{legacy}")

    required = {
        "BML/ExecuteBB.h",
        "Loader/ModContext.h",
        "UI/GameFontCatalog.h",
        "Api/ExecuteBBAdapter.h",
        "Behavior/World.h",
    }
    missing = required - includes(facade)
    if missing:
        fail(
            "ExecuteBB facade no longer crosses the declared module seams: "
            + ", ".join(sorted(missing))
        )

    forbidden_calls = re.compile(
        r"ExecuteBB::(?:Create|ObjectLoad|Physicalize|Unphysicalize|"
        r"SetPhysics|UnsetPhysics|PhysicsImpulse|PhysicsWakeUp|Init|GetFont)"
    )
    for path in source.rglob("*.cpp"):
        if path == facade:
            continue
        content = path.read_text(encoding="utf-8")
        if '#include "BML/ExecuteBB.h"' in content:
            fail(f"loader implementation includes the public ExecuteBB interface: {path.relative_to(root)}")
        match = forbidden_calls.search(content)
        if match:
            fail(
                f"loader implementation calls the public ExecuteBB facade in "
                f"{path.relative_to(root)}: {match.group(0)}"
            )
    for path in behavior.rglob("*"):
        if path.suffix not in {".h", ".cpp", ".inl"}:
            continue
        for include in includes(path):
            if include.startswith(("Api/", "Loader/")) and not (
                path.name in {"Host.h", "World.cpp"} and include == "Loader/ModContext.h"
            ):
                fail(f"Behavior module depends outward in {path.relative_to(root)}: {include}")
            if include in {"BML/ExecuteBB.h", "BML/ScriptHelper.h"}:
                fail(f"Behavior runtime depends on a legacy wrapper in {path.relative_to(root)}")

    for path in (behavior / "Calls.cpp", behavior / "World.cpp", behavior / "World.h"):
        if any(name.startswith("BML/BB/") for name in includes(path)):
            fail(f"{path.name} depends directly on a concrete Building Block recipe")


if __name__ == "__main__":
    main()
