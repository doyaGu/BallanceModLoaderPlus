# Behavior integration tests with reference CK2

These nine cases run the production Behavior service against the Win32
reference CK2 and VxMath libraries from NeMo2. They use the headless host
from `tests/unit/behavior`, a statically registered CK prototype and the
public C++ SDK through the C interface table.

- `values`, `value-conflict`, `value-overlap` exercise a native Pout diamond.
  CK writes propagate normally. A patch changes only the specified storage.
  Closing it respects external writes, preserves later destinations and
  supports a retry once a conflict is resolved.
- `slot-set`, `slot-bind`, `slot-value-only` exercise an EDITED callback that
  reorders inputs. Reordering or changing a source invalidates the captured
  port. Changing just the value of the same source keeps the port valid.
- `pin-type`, `pin-type-shared`, `pin-type-foreign` exercise a prototype
  whose Settings callback changes the input type. Detached instances and
  graph nodes must use the resulting type and preserve foreign sources.

Build NeMo2 for Win32 Release first. Run these commands from an x86 Visual
Studio developer shell with Ninja on PATH, adjusting the checkout and build
directories to match the local installation.

```powershell
cmake -S tests/ck2 -B build/behavior-ck2 -G Ninja -DCMAKE_BUILD_TYPE=Release `
  -DCK2_SOURCE_DIR=C:/path/to/NeMo2/Source/CK2 `
  -DCK2_BUILD_DIR=C:/path/to/NeMo2/build/windows-x86-runtime
cmake --build build/behavior-ck2 --parallel 4
ctest --test-dir build/behavior-ck2 -C Release --output-on-failure
```

`VXMATH_SOURCE_DIR` defaults to the sibling `VxMath` directory. The reference
build must contain `lib/Release` and `bin/Release`. Retail Player acceptance
is documented in [the Player test guide](../player/README.md).
