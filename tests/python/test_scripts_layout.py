"""Public tooling CLIs and explicit offline renderer producers have no hidden modules."""
import ast
from pathlib import Path
import sys
import subprocess

import analyze
import pytest


SCRIPTS = Path(__file__).resolve().parents[2] / "scripts"


def test_scripts_tree_has_only_declared_clis_and_offline_renderer_producers():
    helpers = {
        "ninja_compile_products.py", "qualify_xr_android.py", "release_notes.py",
        "source_revision_dependencies.py", "verify_gcc_dependencies.py",
    }
    declared = sorted(helpers | {
        "analyze.py", "capture_header_dependencies.py", "dev.py", "project.py", "qualify_ai_evaluation.py", "qualify_console_artifact.py",
        "qualify_network_release.py", "qualify_save_update.py", "qualify_xr_device.py", "qualify_xr_release.py",
        "renderer/color_look_cook.py", "renderer/color_pipeline_cook.py",
        "stage_macos_editor.py",
    })
    assert sorted(p.relative_to(SCRIPTS).as_posix() for p in SCRIPTS.rglob("*.py")) == declared
    for name in declared:
        tree = ast.parse((SCRIPTS / name).read_text(encoding="utf-8"))
        if name not in helpers:
            assert any(isinstance(n, ast.FunctionDef) and n.name == "main" for n in tree.body)
        assert not any(isinstance(n, ast.Call) and isinstance(n.func, ast.Name)
                       and n.func.id == "exec" for n in ast.walk(tree))
    assert not (SCRIPTS / "hooks").exists()
    assert not list(SCRIPTS.rglob("*.sh"))


def test_unified_analysis_cli_exposes_commands_and_rejects_unverified_ports(monkeypatch, capsys):
    result = subprocess.run([sys.executable, str(SCRIPTS / "analyze.py"), "--help"],
                            cwd=SCRIPTS.parent, capture_output=True, text=True, timeout=10, check=False)
    assert result.returncode == 0, result.stderr
    for command in ("check", "doctor", "stop", "complexity"):
        assert command in result.stdout
    monkeypatch.setattr(analyze, "default_code_user_data", lambda: SCRIPTS.parent / "unused-code-user-data")
    for args in (["check", "--port", "64120"], ["check", "--files", "x.cpp", "--dirty"],
                 ["complexity", "--files", "x.cpp", "--base", "main"]):
        with pytest.raises(SystemExit) as error:
            analyze.main(args)
        assert error.value.code == 2
        assert "error:" in capsys.readouterr().err


def test_dev_setup_uses_native_build_options_without_installing(monkeypatch, tmp_path):
    import dev
    calls = []
    monkeypatch.setattr(dev, "run_build", lambda **kwargs: calls.append(kwargs) or 0)
    assert dev.main(["setup", "--dir", str(tmp_path), "--target", "HoroFoundation", "--jobs", "2", "--no-cache"]) == 0
    assert calls == [{"target": "HoroFoundation", "build_directory": tmp_path, "jobs": 2, "use_cache": False}]


def test_dev_open_pr_preserves_argument_boundaries(monkeypatch, tmp_path):
    import dev
    body = tmp_path / "body with spaces.md"
    body.write_text("reviewed body", encoding="utf-8")
    calls = []
    monkeypatch.setattr(dev, "execute_subprocess", lambda argv: calls.append(argv) or 0)
    assert dev.main(["open-pr", "title; no shell", str(body), "main", "topic", "milestone", "project space"]) == 0
    assert calls == [["gh", "pr", "create", "--title", "title; no shell", "--body-file", str(body),
                      "--base", "main", "--head", "topic", "--assignee", "@me", "--milestone", "milestone",
                      "--project", "project space"]]
