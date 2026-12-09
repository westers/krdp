#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 Steve Westers
# SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
"""The boundary check must fail on planted leaks and pass on look-alikes."""
import contextlib
import importlib.util
import io
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path
from unittest import mock

SCRIPT = Path(__file__).resolve().with_name("check-platform-boundary.py")


def check(files):
    with tempfile.TemporaryDirectory() as directory:
        root = Path(directory)
        for name, text in files.items():
            path = root / name
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_text(text, encoding="utf-8")
        result = subprocess.run([sys.executable, "-I", str(SCRIPT), "--root", str(root), "--no-pending"],
                                capture_output=True, text=True)
        return result.returncode, result.stdout


class BoundaryTest(unittest.TestCase):
    def test_linux_include_in_core_fails(self):
        code, out = check({"src/A.cpp": "#include <linux/sockios.h>\n"})
        self.assertEqual(code, 1)
        self.assertIn("src/A.cpp: linux/sockios.h", out)

    def test_leak_through_a_server_header_fails(self):
        code, out = check({"server/ConsoleWorkerEndpoint.cpp": '#include "Deep.h"\n',
                           "server/Deep.h": "int f() { return SO_PEERCRED; }\n"})
        self.assertEqual(code, 1)
        self.assertIn("server/Deep.h: SO_PEERCRED", out)

    def test_including_a_platform_implementation_header_fails(self):
        code, out = check({"src/A.cpp": '#include "PipeWireCamera.h"\n',
                           "src/platform/linux/PipeWireCamera.h": "\n"})
        self.assertEqual(code, 1)
        self.assertIn("src/A.cpp: PipeWireCamera.h", out)

    def test_proc_path_literal_fails(self):
        code, _ = check({"src/A.cpp": 'const char *p = "/proc/self/fd";\n'})
        self.assertEqual(code, 1)

    def test_comments_strings_and_seam_headers_pass(self):
        code, out = check({"src/A.cpp": '#include "PlatformPrimitives.h"\n'
                                        '// SIOCOUTQ and <linux/x.h>\n/* #include <pipewire/pipewire.h> */\n'
                                        'const char *m = "SIGRTMIN+5 is taken";\n',
                           "src/platform/linux/PlatformPrimitives.h": "#include <linux/x.h>\n",
                           "server/consoleworker.cpp": "#include <linux/input.h>\n"})
        self.assertEqual(code, 0, out)

    def test_stale_pending_entry_fails(self):
        # A pending entry that matches nothing must fail, whatever the real list holds today.
        sys.dont_write_bytecode = True
        spec = importlib.util.spec_from_file_location("boundary", SCRIPT)
        module = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(module)
        module.PENDING = {"src/Gone.cpp": ["/proc/"]}
        output = io.StringIO()
        with tempfile.TemporaryDirectory() as directory:
            with mock.patch.object(sys, "argv", [str(SCRIPT), "--root", directory]), contextlib.redirect_stdout(output):
                code = module.main()
        self.assertEqual(code, 1)
        self.assertIn("STALE PENDING ENTRY", output.getvalue())


if __name__ == "__main__":
    unittest.main()
