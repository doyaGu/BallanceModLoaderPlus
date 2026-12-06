#!/bin/sh
# Removes BML+ from this Ballance folder: the files that its setup installed,
# which ModLoader/installed-files.txt lists. Ballance, and the Mods, settings
# and maps that you added, stay.
set -eu

here=$(cd "$(dirname "$0")" && pwd)
root=$(dirname "$here")
list=$here/installed-files.txt
if [ ! -f "$list" ]; then
    echo "BML+ uninstall: $list is missing; nothing to remove" >&2
    exit 1
fi

while IFS= read -r path; do
    case $path in
        */) rmdir "$root/${path%/}" 2>/dev/null || : ;;
        ?*) rm -f "$root/$path" ;;
    esac
done < "$list"
rm -f "$list"
rmdir "$here" 2>/dev/null || :

if [ -d "$here" ]; then
    echo "Removed BML+ from $root; $here keeps your Mods and settings."
else
    echo "Removed BML+ from $root."
fi
