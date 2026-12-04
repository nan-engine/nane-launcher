"""Exercise tag installation without a network connection or a full native build."""
import json
import os
from pathlib import Path
import subprocess
import tempfile
import unittest
from unittest.mock import patch

import packages as pkg


class PackageTests(unittest.TestCase):
    def test_selected_configs_and_tag_identity(self):
        with tempfile.TemporaryDirectory() as temp, patch.object(pkg, "HOME", Path(temp) / "catalog"):
            remote = Path(temp) / "test repo"
            remote.mkdir()
            pkg.git("init", "-q", cwd=remote)
            self.assertEqual(pkg.tags(str(remote)), {})
            scripts = remote / "scripts"
            scripts.mkdir()
            (scripts / "build_windows.cmd").write_text(
                '@echo off\nif "%1"=="Release" set "cfg=release"\nif "%1"=="ASan" set "cfg=asan"\n'
                'if "%1"=="Debug" exit /b 3\nmkdir "build\\windows-%cfg%\\bin"\n'
                'type nul > "build\\windows-%cfg%\\bin\\nane_editor.exe"\n'
                'type nul > "build\\windows-%cfg%\\bin\\nane.exe"\n'
            )
            pkg.git("add", "scripts", cwd=remote)
            identity = ("-c", "user.name=Fixture", "-c", "user.email=fixture@example.invalid")
            pkg.git(*identity, "commit", "-qm", "Fixture", cwd=remote)
            pkg.git(*identity, "tag", "-a", "v1", "-m", "Tagged fixture", cwd=remote)
            pkg.git("tag", "v2", cwd=remote)
            tags = pkg.tags(str(remote))
            self.assertEqual(set(tags), {"v1", "v2"})
            pkg.install("nane", "v1", tags["v1"], ["Release", "ASan"], lambda _: None, str(remote))
            rows = pkg.state()["installed"]
            self.assertEqual([r["label"] for r in rows], ["v1 · Release", "v1 · ASan"])
            with self.assertRaisesRegex(RuntimeError, "Build failed"):
                pkg.install("nane", "v1", tags["v1"], ["Debug"], lambda _: None, str(remote))
            self.assertEqual(pkg.state()["installed"], rows)
            with self.assertRaisesRegex(RuntimeError, "tag changed"):
                pkg.install("nane", "v1", tags["v2"], ["Release"], lambda _: None, str(remote))

    def test_global_studio_opens_without_a_project(self):
        with tempfile.TemporaryDirectory() as temp, patch.object(pkg, "HOME", Path(temp) / "catalog"):
            folder = Path(temp) / "tool"
            folder.mkdir()
            exe = folder / "nane_character_studio.exe"
            exe.touch()
            pkg.activate("nane-character", "Local", folder)
            with patch.object(subprocess, "Popen") as launch:
                pkg.open_studio("nane-character")
                launch.assert_called_once_with([str(exe)], cwd=folder, creationflags=pkg.NO_WINDOW)

    def test_launcher_lists_projects_before_engine_install(self):
        exe = os.environ.get("NANE_TEST_LAUNCHER")
        if not exe:
            self.skipTest("Run through CTest to use the compiled launcher")
        with tempfile.TemporaryDirectory() as temp:
            env = {**os.environ, "NANE_LAUNCHER_HOME": temp, "NANE_PROJECTS_ROOT": temp}
            env.pop("NANE_PROJECT_REGISTRY", None)
            result = subprocess.check_output([exe, "--list"], env=env, cwd=temp, encoding="utf-8")
            self.assertEqual(Path(json.loads(result)["registry_path"]), Path(temp) / "project_registry.json")


if __name__ == "__main__":
    unittest.main()
