#!/usr/bin/env python3
"""Interactive tmux integration test. No AutoSD access or elevated rights needed."""
import importlib.machinery
import os
from pathlib import Path
import shutil
import sys
import tempfile
import time
from unittest.mock import patch

script = Path(__file__).resolve().parents[1] / "tools/auto-apps-presentation"
host = importlib.machinery.SourceFileLoader("demo", str(script)).load_module()


def main():
    if not sys.stdin.isatty() or not sys.stdout.isatty() or not shutil.which("tmux"):
        sys.exit("Run in a color terminal with tmux installed (120x36 recommended)")
    with tempfile.TemporaryDirectory() as tmp:
        directory = Path(tmp)
        for name, body in {
            "journalctl": 'echo "TEST ENGINE JOURNAL"; exec sleep 60',
            "qmc": 'printf "\\033[1;34mTEST RADIO %s\\033[0m\\n" "$TERM"; sleep 4; exit 7',
        }.items():
            file = directory / name
            file.write_text("#!/bin/sh\n" + body + "\n")
            file.chmod(0o700)
        with patch.dict(os.environ, PATH=tmp + os.pathsep + os.environ["PATH"]), \
             patch.object(host, "active", return_value=True), \
             patch.object(host, "journal", return_value=[]), \
             patch.object(host, "current_motion", return_value=("Parking", 0)), \
             patch.object(host, "DRIVE_TMP", tmp):
            panes = host.DrivePanes()
            try:
                panes.start()
                panes.show("SIMULATION ONLY")
                time.sleep(1)
                if panes.poll() is not None:
                    raise RuntimeError("Simulated client exited early")
                for i, marker in enumerate(("TEST RADIO tmux-256color", "TEST ENGINE JOURNAL", "SIMULATION ONLY")):
                    text = panes.mux("capture-pane", "-p", "-t", f"drive:0.{i}")
                    if marker not in text:
                        raise RuntimeError(f"Missing {marker!r} in pane {i}: {text!r}")
                if panes.disconnected() != 7:
                    raise RuntimeError("Lost client exit status")
                time.sleep(1)
                if "DISCONNECTED" not in panes.mux("capture-pane", "-p", "-t", "drive:0.0"):
                    raise RuntimeError("Missing disconnect banner")
            finally:
                panes.close()
    print("Three-pane test passed")


if __name__ == "__main__":
    main()
