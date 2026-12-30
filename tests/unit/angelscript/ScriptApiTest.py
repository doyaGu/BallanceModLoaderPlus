"""Check the installed editor surface independently of the Player reflection test."""
from pathlib import Path
import re
import sys

api_dir = Path(sys.argv[1])
api = (api_dir / "bml-script-mod-api.as").read_text(encoding="utf-8")
predefined = (api_dir / "as.predefined").read_text(encoding="utf-8")
start = "// Appended from docs/api/bml-script-mod-api.as.\n"
end = "// Appended from docs/api/bml-imgui-api.as.\n"
assert predefined.count(start) == predefined.count(end) == 1
assert predefined.split(start)[1].split(end)[0] == api + "\n"

# The old namespaces advertised Find/SpawnIn and Events::Open without VM support.
assert not re.search(r"namespace\s+(Behavior|Events)\b|\bSpawnIn\s*\(", api)
classes = dict(re.findall(r"^class (\w+) \{\n(.*?)^\}", api, re.M | re.S))
for owner, entries in {
    "ModContext": ("Behavior", "Reference", "Resolve"),
    "BehaviorService": ("Inspect", "Commit", "Spawn", "Start", "Call"),
    "InputHook": ("AcquireBlock", "ReleaseBlock"),
    "LoadScriptEvent": ("get_Script",),
    "Patch": ("IsValid", "Replace"),
}.items():
    for name in entries:
        assert f" {name}(" in classes[owner], (owner, name)

for name in ("IsImcRpcAvailable", "CallImc", "SubscribeImc", "PublishImc",
             "GetImcSubscriberCount", "OpenImcProvider"):
    assert f" _{name}(" in classes["ModContext"], name
    assert f" {name}(const BML::ModContext&in ctx" in api.split("namespace Detail {")[1], name

for owner, name in [
    ("ModContext", "HasContext"), ("ModContext", "IsReloading"), ("StateBag", "IsReloadState"),
    *((t, "IsValid") for t in ("Logger", "Config", "ConfigProperty", "InputHook", "TimerRef")),
]:
    assert f"bool get_{name}() const" in classes[owner], (owner, name)
    assert f"bool {name}()" not in classes[owner], (owner, name)
