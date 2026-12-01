#!/usr/bin/env python3
"""Exercise the local PaC task contract and its real Git checkout offline."""
import os
from pathlib import Path
import subprocess
import tempfile
import unittest

import yaml

ROOT = Path(__file__).resolve().parents[2]
URL = "https://github.com/shetze/auto-apps"


def git(*args, cwd=None):
    return subprocess.check_output(["git", *args], cwd=cwd, text=True).strip()


class CloneTaskTest(unittest.TestCase):
    def setUp(self):
        self.pipeline = yaml.safe_load((ROOT / ".tekton/pr-build-validate.yaml").read_text())
        self.task = yaml.safe_load((ROOT / ".tekton/tasks/auto-apps-clone.yaml").read_text())

    def test_project_task_refs_are_local(self):
        annotations = self.pipeline["metadata"]["annotations"]
        task_paths = [value for key, value in annotations.items()
                      if key == "pipelinesascode.tekton.dev/task" or
                      key.startswith("pipelinesascode.tekton.dev/task-")]
        names = set()
        for path in task_paths:
            self.assertTrue(path.startswith(".tekton/tasks/"), path)
            task = yaml.safe_load((ROOT / path).read_text())
            self.assertEqual(task["kind"], "Task")
            names.add(task["metadata"]["name"])
        spec = self.pipeline["spec"]["pipelineSpec"]
        refs = {step["taskRef"]["name"] for step in spec["tasks"] + spec["finally"]
                if "resolver" not in step["taskRef"]}
        self.assertEqual(refs, names)
        clone = spec["tasks"][0]
        self.assertEqual(clone["name"], "clone-repo")
        self.assertEqual(clone["taskRef"]["name"], "auto-apps-clone")
        self.assertEqual({p["name"] for p in clone["params"]},
                         {p["name"] for p in self.task["spec"]["params"]})
        self.assertEqual(clone["workspaces"], [{"name": "output", "workspace": "shared-workspace"}])

    def test_checkout_exact_commit_full_history_and_tags(self):
        with tempfile.TemporaryDirectory() as tmp:
            base = Path(tmp)
            remote = base / "remote"
            remote.mkdir()
            git("init", "-q", "-b", "main", cwd=remote)
            git("config", "user.name", "CI test", cwd=remote)
            git("config", "user.email", "ci@example.invalid", cwd=remote)
            commits = []
            for i in range(3):
                (remote / "source.txt").write_text(f"version {i}\n")
                git("add", "source.txt", cwd=remote)
                git("commit", "-qm", f"version {i}", cwd=remote)
                commits.append(git("rev-parse", "HEAD", cwd=remote))
                git("tag", f"v{i}", cwd=remote)
            workspace = base / "workspace"
            workspace.mkdir()
            (workspace / "lost+found").mkdir()
            # Keep the production HTTPS-only validation while exercising real Git
            # using a local repository instead of contacting GitHub.
            config = base / "gitconfig"
            git("config", "--file", str(config), f"url.{remote}.insteadOf", URL)
            env = dict(os.environ, GIT_CONFIG_SYSTEM=str(config),
                       REPO_URL=URL, REVISION=commits[1], OUTPUT_DIR=str(workspace))
            script = self.task["spec"]["steps"][0]["script"]
            result = subprocess.run(["bash", "-c", script], env=env,
                                    capture_output=True, text=True, timeout=30)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            self.assertEqual(git("rev-parse", "HEAD", cwd=workspace), commits[1])
            self.assertEqual(git("rev-list", "--count", "HEAD", cwd=workspace), "2")
            self.assertEqual(git("rev-parse", "--is-shallow-repository", cwd=workspace), "false")
            self.assertEqual(git("tag", cwd=workspace).splitlines(), ["v0", "v1", "v2"])
            self.assertEqual((workspace / "source.txt").read_text(), "version 1\n")
            # The RPM build makes its own private local clone from this checkout.
            downstream = base / "rpm-source"
            git("clone", "--quiet", "--no-hardlinks", "--no-checkout", str(workspace), str(downstream))
            git("checkout", "--quiet", "--detach", commits[1], cwd=downstream)
            self.assertEqual(git("rev-list", "--count", "HEAD", cwd=downstream), "2")
            self.assertEqual(git("tag", cwd=downstream).splitlines(), ["v0", "v1", "v2"])
            # An existing checkout must be rejected, never cleaned destructively.
            again = subprocess.run(["bash", "-c", script], env=env, capture_output=True, text=True, timeout=30)
            self.assertNotEqual(again.returncode, 0)
            self.assertIn("not empty", again.stderr)
            self.assertEqual(git("rev-parse", "HEAD", cwd=workspace), commits[1])

    def test_reject_invalid_event_inputs(self):
        script = self.task["spec"]["steps"][0]["script"]
        with tempfile.TemporaryDirectory() as tmp:
            for url, revision in [("file:///tmp/other", "a" * 40), (URL, "main")]:
                env = dict(os.environ, REPO_URL=url, REVISION=revision, OUTPUT_DIR=tmp)
                result = subprocess.run(["bash", "-c", script], env=env,
                                        capture_output=True, text=True, timeout=30)
                self.assertNotEqual(result.returncode, 0)
                self.assertEqual(list(Path(tmp).iterdir()), [])


if __name__ == "__main__":
    unittest.main()
