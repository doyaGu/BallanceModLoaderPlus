#!/usr/bin/env python3
"""Verify checked-in AngelScript API declarations match the live VM dump."""
from __future__ import annotations

import argparse
import os
from pathlib import Path
import subprocess
import sys
import tempfile


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--source-root", type=Path, required=True)
    parser.add_argument("--lifecycle-test", type=Path, required=True)
    args = parser.parse_args()

    source_root = args.source_root.resolve()
    lifecycle_test = args.lifecycle_test.resolve()
    generator = source_root / "tools/generate_script_api.py"

    with tempfile.TemporaryDirectory(prefix="bml_script_api_drift_") as temp_dir:
        dump_path = Path(temp_dir) / "bml-script-api.as"
        env = os.environ.copy()
        env["BML_TEST_DUMP_API_OUT"] = str(dump_path)
        dump_proc = subprocess.run(
            [
                str(lifecycle_test),
                "--gtest_filter=*RegistersCompilesDumpsUnregistersAndReRegistersCleanly",
            ],
            env=env,
            capture_output=True,
            text=True,
            check=False,
        )
        if dump_proc.returncode != 0 or not dump_path.is_file():
            sys.stderr.write(dump_proc.stdout)
            sys.stderr.write(dump_proc.stderr)
            return dump_proc.returncode or 1

        check_proc = subprocess.run(
            [
                sys.executable,
                str(generator),
                "--root",
                str(source_root),
                "--export",
                str(dump_path),
                "--check",
            ],
            capture_output=True,
            text=True,
            check=False,
        )
        if check_proc.returncode != 0:
            sys.stderr.write(check_proc.stdout)
            sys.stderr.write(check_proc.stderr)
            return check_proc.returncode

    return 0


if __name__ == "__main__":
    raise SystemExit(main())
