from __future__ import annotations

import importlib.util
import json
import os
import shutil
import subprocess
import struct
import sys
from collections.abc import Sequence
from contextlib import contextmanager, nullcontext
from pathlib import Path
from threading import Barrier, Lock, get_ident
from types import SimpleNamespace

import pytest

REPOSITORY_ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPOSITORY_ROOT / "scripts"))
SPEC = importlib.util.spec_from_file_location("horo_dev_runner", REPOSITORY_ROOT / "scripts" / "dev.py")
assert SPEC is not None
assert SPEC.loader is not None
dev = importlib.util.module_from_spec(SPEC)
sys.modules[SPEC.name] = dev
SPEC.loader.exec_module(dev)


LOCAL_ENV_FILENAME = ".env.local"


@pytest.mark.parametrize("width", [16, 32, 78])
def test_console_panel_preserves_wrapping_and_row_padding(monkeypatch, capsys, width):
    monkeypatch.setattr(dev.shutil, "get_terminal_size", lambda *_: dev.os.terminal_size((width + 4, 24)))
    console = dev._RunnerConsole()
    console.color = False
    console.panel("TEST", [
        ("Live C++", "ON / RCC++"),
        ("Theme", "OFF"),
        ("Detail", "Several words that require wrapping even in a wide panel"),
        ("Empty", ""),
    ])
    output = capsys.readouterr().out
    assert all(len(line) == width + 2 for line in output.splitlines())
    assert output.count("Live C++") == 1
    assert output.count("Empty") == 1
    assert "OFF" in output
    assert "\033" not in output


@pytest.mark.parametrize("cancellation", [KeyboardInterrupt(), SystemExit(23)])
def test_cleanup_cancellation_blocks_later_builds_and_preserves_exit(
    monkeypatch: pytest.MonkeyPatch, cancellation: BaseException,
) -> None:
    recorded: list[Path] = []

    def interrupted(*_, **__):
        raise cancellation from dev.CleanupError("cleanup unconfirmed")

    monkeypatch.setattr(dev, 'run', interrupted)
    monkeypatch.setattr(dev, 'record_cleanup_failure', recorded.append)
    if isinstance(cancellation, SystemExit):
        with pytest.raises(SystemExit) as caught:
            dev.execute_subprocess([sys.executable])
        assert caught.value is cancellation
        assert caught.value.code == 23
    else:
        assert dev.execute_subprocess([sys.executable]) == 130
    assert recorded == [dev.REPOSITORY_ROOT]


def test_sonar_property_values_stay_single_arguments_and_extra_flags_are_explicit(
    monkeypatch: pytest.MonkeyPatch, tmp_path: Path,
) -> None:
    commands: list[list[str]] = []
    compile_commands = tmp_path / "commands with spaces türkçe -Dother=value.json"
    compile_commands.write_text("[]", encoding="utf-8")
    scanner = tmp_path / "scanner"
    property_value = "fixture value -Dother=value"
    pr_key = "3410 -Dother=value"
    extra = ["-X", "-Dsonar.verbose=true"]
    monkeypatch.setattr(dev, '_resolve_sonar_token', lambda *_: property_value)
    monkeypatch.setattr(dev, '_find_sonar_scanner', lambda: scanner)

    def capture(command, **_):
        commands.append(list(command))
        return 0

    monkeypatch.setattr(dev, 'execute_subprocess', capture)
    assert dev.run_sonar(token=property_value, pr_key=pr_key,
                         compile_commands=compile_commands, extra_sonar_args=extra) == 0
    assert commands == [[str(scanner), f"-Dsonar.token={property_value}",
                         f"-Dsonar.cfamily.compile-commands={compile_commands}",
                         f"-Dsonar.pullrequest.key={pr_key}", *extra]]


@pytest.fixture(autouse=True)
def isolated_cache(monkeypatch: pytest.MonkeyPatch) -> None:
    """Ordinary runner unit tests neither create host caches nor wait for real builds."""
    monkeypatch.setattr(dev, 'heavy_build_lock', lambda _, **_options: nullcontext())
    monkeypatch.setattr(dev, 'automatic_cache', lambda _: nullcontext(None))


def write_env(path: Path, text: str) -> Path:
    path.write_text(text, encoding="utf-8")
    return path


@pytest.fixture
def subprocess_calls(monkeypatch: pytest.MonkeyPatch) -> list[list[str]]:
    """Capture commands passed through the developer runner subprocess boundary."""
    calls: list[list[str]] = []

    def capture(cmd: Sequence[str], **_: object) -> int:
        calls.append(list(cmd))
        return 0

    monkeypatch.setattr(dev, 'execute_subprocess', capture)
    return calls


def test_dotenv_parser_supports_the_declared_non_executable_grammar(tmp_path: Path) -> None:
    env_file = write_env(
        tmp_path / LOCAL_ENV_FILENAME,
        """
        # developer settings
        PLAIN=value
        DOUBLE="two words"
        SINGLE='three words'
        """,
    )

    assert dev.parse_dotenv(env_file) == {
        "PLAIN": "value",
        "DOUBLE": "two words",
        "SINGLE": "three words",
    }


@pytest.mark.parametrize(
    "line",
    [
        "export VALUE=bad",
        "NO_EQUALS",
        "VALUE=two words",
        "VALUE='unterminated",
        "VALUE=$(command)",
        "VALUE=${OTHER}",
        "VALUE=`command`",
    ],
)
def test_dotenv_parser_rejects_shell_syntax_and_malformed_lines(tmp_path: Path, line: str) -> None:
    env_file = write_env(tmp_path / LOCAL_ENV_FILENAME, line)
    with pytest.raises(dev.ConfigurationError):
        dev.parse_dotenv(env_file)


def test_persist_sonar_token_writes_only_configured_local_file(monkeypatch: pytest.MonkeyPatch, tmp_path: Path) -> None:
    env_file = tmp_path / LOCAL_ENV_FILENAME
    env_file.write_text("EXISTING=value\nHORO_SONAR_TOKEN=old\n", encoding="utf-8")
    monkeypatch.setattr(dev, 'DEFAULT_ENV_FILE', env_file)

    dev._persist_sonar_token("replacement")

    assert env_file.read_text(encoding="utf-8") == "EXISTING=value\nHORO_SONAR_TOKEN=replacement\n"


def test_editor_executable_paths_are_platform_specific(tmp_path: Path) -> None:
    assert dev.editor_executable(tmp_path, "darwin") == tmp_path / "apps/HoroEditor.app/Contents/MacOS/HoroEditor"
    assert dev.editor_executable(tmp_path, "linux") == tmp_path / "apps/HoroEditor"
    assert dev.editor_executable(tmp_path, "win32") == tmp_path / "apps/HoroEditor.exe"


def test_editor_launch_stays_local_with_obsolete_export_settings(monkeypatch, tmp_path, capsys):
    monkeypatch.setenv("HORO_DEV_OTEL_EXPORT", "ON")
    monkeypatch.setenv("HORO_OTEL_ENDPOINT", "invalid legacy endpoint")
    monkeypatch.setenv("HORO_OTEL_EXPORT_APPROVED", "1")
    env_file = write_env(tmp_path / LOCAL_ENV_FILENAME, "not executable shell configuration")
    monkeypatch.setattr(dev, "DEFAULT_ENV_FILE", env_file)
    executable = tmp_path / "HoroEditor"
    executable.touch()
    monkeypatch.setattr(dev, "editor_executable", lambda *_: executable)
    calls = []
    monkeypatch.setattr(dev, "execute_subprocess", lambda command, **kwargs: calls.append(list(command)) or 0)
    assert dev.main(["run", "editor"]) == 0
    assert "-DHORO_ENABLE_TELEMETRY=ON" in calls[0]
    assert not any("OPENTELEMETRY" in argument for argument in calls[0])
    output = capsys.readouterr().out
    assert "LOCAL" in output
    assert "Collector" not in output
    assert "OpenTelemetry" not in output


@pytest.mark.parametrize("live_ui", [False, True])
@pytest.mark.parametrize("target_platform", ["win32", "darwin"])
def test_development_theme_and_live_ui_are_explicit_launch_options(monkeypatch, tmp_path, live_ui, target_platform, capsys):
    theme = tmp_path / "theme with spaces.json"
    theme.write_text('{"colors":{"WindowBg":"#112233"}}', encoding="utf-8")
    executable = tmp_path / "HoroEditor.exe"
    executable.touch()
    calls = []
    monkeypatch.setattr(dev.sys, "platform", target_platform)
    monkeypatch.setattr(dev, "editor_executable", lambda *_: executable)
    monkeypatch.setattr(dev, "execute_subprocess", lambda command, **kwargs: calls.append((list(command), kwargs)) or 0)
    assert dev.run_editor([], tmp_path, theme_file=theme, live_ui=live_ui) == 0
    assert f"-DHORO_EDITOR_LIVE_UI={'ON' if live_ui else 'OFF'}" in calls[0][0]
    assert calls[-1][1]["env"]["HORO_THEME_OVERRIDE"] == str(theme.resolve())
    assert calls[-1][0] == [str(executable)]
    output = capsys.readouterr().out
    assert ("ON / RCC++" in output) is live_ui
    assert "ON / JSON" in output
    assert "[3/3] LAUNCH" in output
    assert "\033[" not in output


def test_live_ui_rejects_unsupported_platform_before_build(monkeypatch, capsys):
    monkeypatch.setattr(dev.sys, "platform", "linux")
    monkeypatch.setattr(dev, "_configure_and_build", lambda *_args, **_kwargs: pytest.fail("unexpected build"))
    assert dev.run_editor([], live_ui=True) == 2
    assert "macOS/AppleClang" in capsys.readouterr().err


def test_missing_development_theme_stops_before_configure(monkeypatch, tmp_path, capsys):
    monkeypatch.setattr(dev, "execute_subprocess", lambda *_args, **_kwargs: pytest.fail("unexpected build"))
    assert dev.run_editor([], theme_file=tmp_path / "missing.json") == 2
    assert "theme file not found" in capsys.readouterr().err


def test_run_parser_keeps_development_flags_out_of_editor_arguments(monkeypatch, tmp_path):
    calls = []
    monkeypatch.setattr(dev, "run_editor", lambda arguments, **kwargs: calls.append((arguments, kwargs)) or 0)
    assert dev.main(["run", "editor", "--theme-file", str(tmp_path / "theme.json"), "--live-ui", "--", "--exit-after-first-frame"]) == 0
    assert calls == [(["--exit-after-first-frame"], {"theme_file": tmp_path / "theme.json", "live_ui": True})]


@pytest.mark.parametrize("renderer", [[], ["--renderer=vulkan"], ["--renderer", "vulkan"]])
def test_native_xr_editor_selects_vulkan_before_launch(monkeypatch, tmp_path, renderer):
    executable = tmp_path / "HoroEditor"
    executable.touch()
    calls = []
    monkeypatch.setattr(dev.sys, "platform", "win32")
    monkeypatch.setattr(dev, "editor_executable", lambda directory: executable)
    monkeypatch.setattr(dev, "run", lambda command, **kwargs: calls.append(command) or 0)
    arguments = ["--xr-host-catalog", "signed catalog.json", *renderer]
    assert dev.run_editor(arguments, build_directory=tmp_path) == 0
    assert "-DHORO_BUILD_RENDER_VULKAN=ON" in calls[0]
    assert "-DHORO_BUILD_XR_OPENXR=ON" in calls[0]
    assert calls[-1] == [str(executable), *arguments, *([] if renderer else ["--renderer=vulkan"])]


@pytest.mark.parametrize("conflict", [["--renderer=opengl"], ["--renderer"], ["--xr-simulator"]])
def test_native_xr_rejects_conflicting_launch_before_build(monkeypatch, conflict):
    monkeypatch.setattr(dev.sys, "platform", "linux")
    monkeypatch.setattr(dev, "run", lambda *args, **kwargs: pytest.fail("unexpected build"))
    assert dev.run_editor(["--xr-edit", *conflict]) == 2


def test_run_editor_configures_builds_and_forwards_arguments_without_a_shell(
    monkeypatch: pytest.MonkeyPatch, tmp_path: Path, capsys: pytest.CaptureFixture[str]
) -> None:
    executable = tmp_path / "HoroEditor"
    executable.touch()
    calls: list[tuple[list[str], dict[str, object]]] = []

    def fake_run(arguments: list[str], **kwargs: object) -> int:
        calls.append((arguments, kwargs))
        return_code = 7 if arguments[0] == str(executable) else 0
        return return_code

    monkeypatch.setattr(dev, 'DEFAULT_BUILD_DIRECTORY', tmp_path)
    monkeypatch.setattr(dev, 'editor_executable', lambda *args, **kwargs: executable)
    monkeypatch.setattr(dev, 'run', fake_run)

    result = dev.run_editor(["--project", "path with spaces", "--verbose"])

    assert result == 7
    assert len(calls) == 3
    assert calls[0][0][0] == "cmake"
    assert "-S" in calls[0][0]
    assert calls[1][0][:2] == ["cmake", "--build"]
    assert calls[2][0] == [str(executable), "--project", "path with spaces", "--verbose"]
    assert all("shell" not in keyword_arguments for _, keyword_arguments in calls)
    assert "Collector" not in capsys.readouterr().out


def test_configure_failure_prevents_build_and_launch(monkeypatch: pytest.MonkeyPatch, capsys: pytest.CaptureFixture[str]) -> None:
    calls: list[list[str]] = []

    def fake_run(arguments: list[str], **_: object) -> int:
        calls.append(arguments)
        return 9

    monkeypatch.setattr(dev, 'run', fake_run)

    assert dev.run_editor([]) == 9
    assert len(calls) == 1
    output = capsys.readouterr().out
    assert "[FAIL 9] Configure" in output
    assert "[2/3] BUILD" not in output
    assert "[3/3] LAUNCH" not in output


def test_missing_cmake_returns_command_not_found_exit_code(monkeypatch: pytest.MonkeyPatch) -> None:
    def missing_command(*_args: object, **_kwargs: object) -> None:
        raise FileNotFoundError("cmake")

    monkeypatch.setattr(dev, 'run', missing_command)

    assert dev.run_editor([]) == 127


def test_keyboard_interrupt_returns_conventional_exit_code(monkeypatch: pytest.MonkeyPatch, tmp_path: Path) -> None:
    executable = tmp_path / "HoroEditor"
    executable.touch()
    invocation = 0

    def fake_run(arguments: list[str], **_: object) -> int:
        nonlocal invocation
        invocation += 1
        if invocation == 3:
            raise KeyboardInterrupt
        return 0

    monkeypatch.setattr(dev, 'DEFAULT_BUILD_DIRECTORY', tmp_path)
    monkeypatch.setattr(dev, 'editor_executable', lambda *args, **kwargs: executable)
    monkeypatch.setattr(dev, 'run', fake_run)

    assert dev.run_editor([]) == 130


def test_cli_run_supports_all_argument_variations(monkeypatch: pytest.MonkeyPatch) -> None:
    forwarded: list[list[str]] = []

    def fake_run_editor(arguments: list[str], **options: object) -> int:
        assert options == {"theme_file": None, "live_ui": False}
        forwarded.append(arguments)
        return 0

    monkeypatch.setattr(dev, 'run_editor', fake_run_editor)

    assert dev.main(["run", "editor", "--", "--project", "foo"]) == 0
    assert forwarded[-1] == ["--project", "foo"]

    assert dev.main(["run", "--", "--headless"]) == 0
    assert forwarded[-1] == ["--headless"]

    assert dev.main(["run", "--headless"]) == 0
    assert forwarded[-1] == ["--headless"]

    assert dev.main(["run", "editor"]) == 0
    assert forwarded[-1] == []


def test_doctor_report_aggregation_and_rendering() -> None:
    report = dev.DoctorReport()
    report.add("Toolchain", "C++ Compiler", dev.CheckStatus.OK, "clang 17")
    report.add("Observability", "Collector", dev.CheckStatus.WARN, "unreachable")
    report.add("Toolchain", "CMake", dev.CheckStatus.ERROR, "missing")

    assert report.has_errors is True
    assert report.has_warnings is True

    serialized = report.to_dict()
    assert serialized["has_errors"] is True
    assert len(serialized["checks"]) == 3

    rendered = report.render(use_color=False)
    assert "[✓] C++ Compiler: clang 17" in rendered
    assert "[!] Collector: unreachable" in rendered
    assert "[✗] CMake: missing" in rendered
    assert "Critical issues found" in rendered


def test_run_doctor_collects_valid_checks() -> None:
    report = dev.run_doctor()
    assert len(report.items) >= 5
    categories = {item.category for item in report.items}
    assert "Toolchain" in categories
    assert "Graphics" in categories or "Platform" in categories


def test_main_doctor_command_json_and_exit_code(capsys: pytest.CaptureFixture[str]) -> None:
    exit_code = dev.main(["doctor", "--json"])
    assert exit_code in (0, 1)
    captured = capsys.readouterr()
    parsed = json.loads(captured.out)
    assert "checks" in parsed
    assert isinstance(parsed["checks"], list)


def test_main_build_command_invokes_cmake_build(subprocess_calls: list[list[str]], tmp_path: Path) -> None:
    exit_code = dev.main(
        [
            "build",
            "HoroEditorUiComponentsRenderTests",
            "-B",
            str(tmp_path),
            "--compiler-launcher",
            "sccache",
            "--msvc-debug-information-format",
            "Embedded",
        ]
    )
    assert exit_code == 0
    assert len(subprocess_calls) == 2
    assert subprocess_calls[0][0] == "cmake"
    assert "-DCMAKE_CXX_COMPILER_LAUNCHER=sccache" in subprocess_calls[0]
    assert "-DCMAKE_MSVC_DEBUG_INFORMATION_FORMAT=Embedded" in subprocess_calls[0]
    assert subprocess_calls[1][:4] == ["cmake", "--build", str(tmp_path), "--target"]
    assert subprocess_calls[1][4] == "HoroEditorUiComponentsRenderTests"


def test_main_cache_lease_covers_configure_and_build(monkeypatch: pytest.MonkeyPatch, tmp_path: Path) -> None:
    monkeypatch.setattr(dev.sys, "platform", "linux")
    events: list[str] = []
    environment = {"CCACHE_CONFIGPATH": "ready.conf"}
    binding = dev.CacheBinding("/tools/ccache", environment, "gen-ready", "a" * 40)

    @contextmanager
    def lease(_: Path):
        events.append("acquire")
        yield binding
        events.append("release")

    def execute(command: Sequence[str], **kwargs: object) -> int:
        assert events[-1] != "release"
        assert kwargs["env"] is environment
        events.append("configure" if "-S" in command else "build")
        if "-S" in command:
            assert "-DCMAKE_CXX_COMPILER_LAUNCHER=/tools/ccache" in command
            assert "-DCMAKE_DISABLE_PRECOMPILE_HEADERS=ON" in command
        return 0

    monkeypatch.setattr(dev, 'automatic_cache', lease)
    monkeypatch.setattr(dev, 'execute_subprocess', execute)
    for key in list(dev.os.environ):
        if key.startswith(("CCACHE_", "SCCACHE_")):
            monkeypatch.delenv(key)
    assert dev.run_build(build_directory=tmp_path) == 0
    assert events == ["acquire", "configure", "build", "release"]


def test_main_cache_releases_after_failed_configure(monkeypatch: pytest.MonkeyPatch, tmp_path: Path) -> None:
    monkeypatch.setattr(dev.sys, "platform", "linux")
    events: list[str] = []

    @contextmanager
    def lease(_: Path):
        try:
            events.append("acquire")
            yield dev.CacheBinding("ccache", {}, "ready", "a" * 40)
        finally:
            events.append("release")

    monkeypatch.setattr(dev, 'automatic_cache', lease)
    monkeypatch.setattr(dev, '_uses_explicit_cache', lambda *_: False)
    monkeypatch.setattr(dev, 'execute_subprocess', lambda *_args, **_kwargs: 7)
    assert dev.run_build(build_directory=tmp_path) == 7
    assert events == ["acquire", "release"]


@pytest.mark.parametrize("arguments", [
    ["--compiler-launcher", "sccache"], ["--no-cache"],
    ["--cmake-arg=-DCMAKE_CXX_COMPILER_LAUNCHER=custom"],
    ["--cmake-arg=-DHORO_ENGINE_ENABLE_PCH=ON"],
    ["--cmake-arg=-DHORO_ENGINE_ENABLE_PCH=YES"],
    ["--cmake-arg=-DHORO_ENGINE_ENABLE_PCH=2"],
    ["--cmake-arg=-DCMAKE_DISABLE_PRECOMPILE_HEADERS=OFF"],
])
def test_explicit_cache_configuration_bypasses_discovery(
    arguments: list[str], monkeypatch: pytest.MonkeyPatch, subprocess_calls: list[list[str]], tmp_path: Path
) -> None:
    def unexpected(_: Path):
        pytest.fail("explicit cache configuration must not discover a managed cache")

    monkeypatch.setattr(dev, 'automatic_cache', unexpected)
    assert dev.main(["build", "-B", str(tmp_path), *arguments]) == 0
    assert len(subprocess_calls) == 2


def test_cache_prepare_compiles_isolated_main_with_matching_build_settings(
    monkeypatch: pytest.MonkeyPatch, tmp_path: Path
) -> None:
    monkeypatch.setattr(dev.sys, "platform", "linux")
    source, build = tmp_path / "main source", tmp_path / "main source" / "build" / "dev-cache"
    calls: list[tuple[list[str], object, object]] = []
    binding = dev.CacheBinding("ccache", {"CACHE": "main"}, "candidate", "b" * 40)

    def prepare(repo: Path, callback, **kwargs: object) -> int:
        assert repo == dev.REPOSITORY_ROOT
        return callback(source, build, binding)

    def execute(command: Sequence[str], **kwargs: object) -> int:
        calls.append((list(command), kwargs.get("cwd"), kwargs.get("env")))
        return 0

    monkeypatch.setattr(dev, 'prepare_cache', prepare)
    monkeypatch.setattr(dev, 'status', lambda _: {"ready": True})
    monkeypatch.setattr(dev, 'execute_subprocess', execute)
    assert dev.main(["cache", "prepare", "--offline", "--target", "HoroCore", "-j", "1"]) == 0
    assert len(calls) == 2
    assert calls[0][0][2] == str(source)
    assert calls[1][0][-2:] == ["--parallel", "1"]
    assert all(cwd == source and env is binding.env for _, cwd, env in calls)


def test_windows_build_uses_no_managed_checkpoint_and_prepare_rejects_it(
    monkeypatch: pytest.MonkeyPatch, subprocess_calls: list[list[str]], tmp_path: Path,
    capsys: pytest.CaptureFixture[str],
) -> None:
    monkeypatch.setattr(dev.sys, "platform", "win32")

    def unexpected(*_, **__):
        pytest.fail("Windows must not open a managed main compiler checkpoint")

    monkeypatch.setattr(dev, "automatic_cache", unexpected)
    monkeypatch.setattr(dev, "prepare_cache", unexpected)
    assert dev.main(["build", "-B", str(tmp_path)]) == 0
    assert len(subprocess_calls) == 2
    assert dev.main(["cache", "prepare", "--offline"]) == 2
    assert len(subprocess_calls) == 2
    assert "managed main checkpoints currently require macOS or Linux" in capsys.readouterr().err


def test_debug_cache_normalization_preserves_flags_and_handles_spaces(monkeypatch: pytest.MonkeyPatch, tmp_path: Path) -> None:
    monkeypatch.setattr(dev.sys, 'platform', "linux")
    build = tmp_path / "build with spaces"
    build.mkdir()
    (build / "CMakeCache.txt").write_text("CMAKE_CXX_FLAGS:STRING=-Wall -Wextra\n")
    source = tmp_path / "source with spaces"
    arguments = dev._cache_configure_arguments(["cmake", "-DCMAKE_C_FLAGS=-O1"], build, source)
    cxx = next(arg.split("=", 1)[1] for arg in arguments if arg.startswith("-DCMAKE_CXX_FLAGS="))
    assert dev.shlex.split(cxx) == ["-Wall", "-Wextra", f"-fdebug-prefix-map={source}=.", f"-fdebug-prefix-map={build}=."]
    c_flags = [arg for arg in arguments if arg.startswith("-DCMAKE_C_FLAGS=")][-1]
    assert "-O1" in c_flags
    assert dev._cache_configure_arguments(arguments, build, source)[-1] == arguments[-1]


def test_build_job_count_must_be_positive() -> None:
    with pytest.raises(SystemExit):
        dev.main(["build", "--jobs", "0"])


@pytest.mark.parametrize("argument", ["-S/other-source", "-B/other-build", "--preset=other", "-C/other.cmake", "../other"])
def test_cache_prepare_rejects_topology_overrides_before_fetch(argument: str, subprocess_calls: list[list[str]]) -> None:
    assert dev.main(["cache", "prepare", f"--cmake-arg={argument}"]) == 2
    assert subprocess_calls == []


def test_unconfirmed_process_cleanup_records_build_block(monkeypatch: pytest.MonkeyPatch) -> None:
    recorded: list[Path] = []

    def fail(*_args: object, **_kwargs: object) -> int:
        raise dev.CleanupError("unconfirmed descendants")

    monkeypatch.setattr(dev, 'run', fail)
    monkeypatch.setattr(dev, 'record_cleanup_failure', recorded.append)
    assert dev.execute_subprocess(["fixture"]) == 126
    assert recorded == [dev.REPOSITORY_ROOT]


def test_main_test_command_filters_and_invokes_ctest(subprocess_calls: list[list[str]], tmp_path: Path) -> None:
    exit_code = dev.main(["test", "SceneDocument", "-E", "Slow", "-B", str(tmp_path)])
    assert exit_code == 0
    # configure + build + ctest
    assert len(subprocess_calls) == 3
    ctest_call = subprocess_calls[2]
    assert ctest_call[0] == "ctest"
    assert "-R" in ctest_call
    assert "SceneDocument" in ctest_call
    assert "-E" in ctest_call
    assert "Slow" in ctest_call
    assert "-LE" in ctest_call
    assert "gui" in ctest_call


def test_main_test_command_forwards_windows_cache_configuration_to_cmake(
    subprocess_calls: list[list[str]], tmp_path: Path
) -> None:
    assert (
        dev.main(
            [
                "test",
                "-B",
                str(tmp_path),
                "--compiler-launcher",
                "sccache",
                "--msvc-debug-information-format",
                "Embedded",
            ]
        )
        == 0
    )
    assert "-DCMAKE_C_COMPILER_LAUNCHER=sccache" in subprocess_calls[0]
    assert "-DCMAKE_CXX_COMPILER_LAUNCHER=sccache" in subprocess_calls[0]
    assert "-DCMAKE_MSVC_DEBUG_INFORMATION_FORMAT=Embedded" in subprocess_calls[0]


def test_main_check_command_invokes_full_ci_pass(subprocess_calls: list[list[str]], tmp_path: Path) -> None:
    exit_code = dev.main(
        [
            "check",
            "-B",
            str(tmp_path),
            "--compiler-launcher",
            "sccache",
            "--msvc-debug-information-format",
            "Embedded",
        ]
    )
    assert exit_code == 0
    assert len(subprocess_calls) == 3
    assert subprocess_calls[0][0] == "cmake"
    assert "-DCMAKE_CXX_COMPILER_LAUNCHER=sccache" in subprocess_calls[0]
    assert "-DCMAKE_MSVC_DEBUG_INFORMATION_FORMAT=Embedded" in subprocess_calls[0]
    assert subprocess_calls[1][:3] == ["cmake", "--build", str(tmp_path)]
    assert subprocess_calls[2][0] == "ctest"


def test_is_formattable_filters_cpp_extensions_and_ignores_vendor() -> None:
    assert dev._is_formattable(Path("src/editor/main.cpp")) is True
    assert dev._is_formattable(Path("include/Horo/Engine.h")) is True
    assert dev._is_formattable(Path("vendor/imgui/imgui.cpp")) is False
    assert dev._is_formattable(Path("build/generated.cpp")) is False
    assert dev._is_formattable(Path("scripts/dev.py")) is False


def test_format_exclusions_apply_inside_the_repository(monkeypatch, tmp_path) -> None:
    root = tmp_path / "build" / "checkout"
    monkeypatch.setattr(dev, 'REPOSITORY_ROOT', root)
    assert dev._is_formattable(root / "src" / "main.cpp") is True
    assert dev._is_formattable(root / "build" / "generated.cpp") is False
    assert dev._is_formattable(root / "vendor" / "external.cpp") is False
    assert dev._is_formattable(tmp_path / "outside.cpp") is False


def test_main_format_command_invokes_clang_format(
    monkeypatch: pytest.MonkeyPatch, subprocess_calls: list[list[str]], tmp_path: Path
) -> None:
    test_cpp = tmp_path / "Test.cpp"
    test_cpp.write_text("int main() { return 0; }\n", encoding="utf-8")

    monkeypatch.setattr(dev.shutil, 'which', lambda cmd: "/usr/bin/clang-format" if cmd == "clang-format" else None)

    exit_code = dev.main(["format", str(test_cpp)])
    assert exit_code == 0
    assert len(subprocess_calls) == 1
    assert subprocess_calls[0][:2] == ["/usr/bin/clang-format", "-i"]
    assert str(test_cpp) in subprocess_calls[0]


def test_staged_format_refuses_to_stage_unstaged_worktree_changes(
    monkeypatch: pytest.MonkeyPatch, tmp_path: Path, capsys: pytest.CaptureFixture[str]
) -> None:
    subprocess.run(["git", "init", "-q"], cwd=tmp_path, check=True)
    subprocess.run(["git", "config", "user.email", "tests@horo.local"], cwd=tmp_path, check=True)
    subprocess.run(["git", "config", "user.name", "Horo Tests"], cwd=tmp_path, check=True)
    source = tmp_path / "Partial.cpp"
    source.write_text("int value = 0;\n", encoding="utf-8")
    subprocess.run(["git", "add", "Partial.cpp"], cwd=tmp_path, check=True)
    subprocess.run(["git", "commit", "-qm", "initial"], cwd=tmp_path, check=True)

    source.write_text("int value = 1;\n", encoding="utf-8")
    subprocess.run(["git", "add", "Partial.cpp"], cwd=tmp_path, check=True)
    staged_contents = subprocess.run(
        ["git", "show", ":Partial.cpp"], cwd=tmp_path, capture_output=True, text=True, check=True
    ).stdout
    source.write_text("int value = 2;\n", encoding="utf-8")

    format_calls: list[list[str]] = []
    monkeypatch.setattr(dev, 'REPOSITORY_ROOT', tmp_path)
    monkeypatch.setattr(dev, '_find_clang_format', lambda: "/usr/bin/clang-format")
    monkeypatch.setattr(dev, '_apply_format_chunk', lambda _binary, chunk, _check: format_calls.append(chunk) or 0)

    assert dev.run_format(staged=True) == 1
    assert format_calls == []
    assert "refusing to format partially staged files" in capsys.readouterr().err
    assert subprocess.run(
        ["git", "show", ":Partial.cpp"], cwd=tmp_path, capture_output=True, text=True, check=True
    ).stdout == staged_contents


def test_doctor_runs_gracefully_with_broken_env_file(monkeypatch: pytest.MonkeyPatch, tmp_path: Path, capsys: pytest.CaptureFixture[str]) -> None:
    broken_env = write_env(tmp_path / LOCAL_ENV_FILENAME, "INVALID-ENV-LINE\n")
    monkeypatch.setattr(dev, 'DEFAULT_ENV_FILE', broken_env)

    exit_code = dev.main(["doctor", "--json"])
    assert exit_code == 1
    captured = capsys.readouterr()
    report = json.loads(captured.out)
    assert report["has_errors"] is True
    config_check = next(c for c in report["checks"] if c["category"] == "Configuration")
    assert config_check["status"] == "ERROR"
    assert "Syntax/validation error" in config_check["message"]


def test_gui_flag_propagates_to_cmake_configure(subprocess_calls: list[list[str]], tmp_path: Path) -> None:
    exit_code = dev.main(["test", "--gui", "-B", str(tmp_path)])
    assert exit_code == 0
    assert len(subprocess_calls) == 3
    # Configure command must have HORO_ENABLE_IMGUI_UI_TESTS=ON
    cmake_cfg = subprocess_calls[0]
    assert "-DHORO_ENABLE_IMGUI_UI_TESTS=ON" in cmake_cfg


@pytest.mark.parametrize("command", ["build", "test", "check"])
def test_fetchcontent_directory_reaches_cmake_as_one_argument(
    command: str, subprocess_calls: list[list[str]], tmp_path: Path
) -> None:
    dependencies = tmp_path / "dependencies with spaces türkçe"
    assert dev.main([command, "-B", str(tmp_path), "--fetchcontent-base-dir", str(dependencies)]) == 0
    assert f"-DFETCHCONTENT_BASE_DIR={dependencies.resolve()}" in subprocess_calls[0]


@pytest.mark.parametrize("launcher,debug_format", [(None, None), ("ccache", None), ("sccache", "Embedded")])
def test_compiler_cache_options_configure_both_languages(launcher: str | None, debug_format: str | None) -> None:
    arguments = dev._compiler_cache_arguments(launcher, debug_format)
    expected = []
    if launcher:
        expected.extend([
            f"-DCMAKE_C_COMPILER_LAUNCHER={launcher}", f"-DCMAKE_CXX_COMPILER_LAUNCHER={launcher}",
        ])
    if debug_format:
        expected.append(f"-DCMAKE_MSVC_DEBUG_INFORMATION_FORMAT={debug_format}")
    assert arguments == expected


def test_fetchcontent_default_preserves_explicit_cmake_override(
    subprocess_calls: list[list[str]], tmp_path: Path
) -> None:
    override = "-DFETCHCONTENT_BASE_DIR=explicit-override"
    arguments = [override]
    assert dev.run_build(build_directory=tmp_path, fetchcontent_base_dir=tmp_path / "default", extra_cmake_args=arguments) == 0
    configure = subprocess_calls[0]
    assert configure.index(f"-DFETCHCONTENT_BASE_DIR={(tmp_path / 'default').resolve()}") < configure.index(override)
    assert arguments == [override]


def test_skip_build_preserves_ctest_filters_junit_and_failure(
    monkeypatch: pytest.MonkeyPatch, tmp_path: Path
) -> None:
    (tmp_path / "CTestTestfile.cmake").touch()
    junit = tmp_path / "results with spaces" / "ctest.xml"
    calls: list[list[str]] = []

    def fail_ctest(command: Sequence[str], **_: object) -> int:
        calls.append(list(command))
        return 8

    monkeypatch.setattr(dev, 'execute_subprocess', fail_ctest)
    assert dev.main([
        "test", "--skip-build", "-B", str(tmp_path), "-R", "Audio", "-E", "Slow", "--junit", str(junit)
    ]) == 8
    assert calls == [[
        "ctest", "--test-dir", str(tmp_path), "--output-on-failure", "--no-tests=error",
        "-LE", "gui", "-R", "Audio", "-E", "Slow", "--output-junit", str(junit),
    ]]
    assert junit.parent.is_dir()


def test_skip_build_rejects_missing_test_configuration(
    subprocess_calls: list[list[str]], tmp_path: Path, capsys: pytest.CaptureFixture[str]
) -> None:
    assert dev.main(["test", "--skip-build", "-B", str(tmp_path)]) == 2
    assert subprocess_calls == []
    assert "requires a configured test directory" in capsys.readouterr().err


def _write_configured_test_cache(directory: Path, *, source: Path = REPOSITORY_ROOT,
                                 recorded: Path | None = None, testing: str = "ON") -> None:
    (directory / "CTestTestfile.cmake").touch()
    (directory / "CMakeCache.txt").write_text(
        f"CMAKE_HOME_DIRECTORY:INTERNAL={source.as_posix()}\n"
        f"CMAKE_CACHEFILE_DIR:INTERNAL={(recorded or directory).as_posix()}\n"
        f"BUILD_TESTING:BOOL={testing}\n",
        encoding="utf-8",
    )


def test_isolated_profiles_have_unique_names_and_valid_configure_modules() -> None:
    profiles = dev._ISOLATED_BUILD_PROFILES
    assert len({profile["name"] for profile in profiles}) == len(profiles)
    assert len({profile["flag"] for profile in profiles}) == len(profiles)
    for profile in profiles:
        assert (dev._BUILD_PROFILE_MANIFEST.parent / profile["configure"]).is_file()
    assert "android-package-qualification" not in dev._MODULE_BUILDS
    assert "HORO_ANDROID_PACKAGE_QUALIFICATION" in dev._ISOLATED_BUILD_FLAGS


@pytest.mark.parametrize(("module", "profile", "target"), [
    ("editor-core", "HORO_EDITOR_CORE_ONLY", "HoroEditorCore"),
    ("editor-widgets", "HORO_EDITOR_WIDGETS_ONLY", "HoroEditorWidgets"),
    ("editor-ui-layout", "HORO_EDITOR_UI_LAYOUT_ONLY", "HoroEditorUiLayout"),
    ("extension-editor-forms", "HORO_EXTENSION_EDITOR_FORMS_ONLY", "HoroExtensionEditorForms"),
    ("extension-editor-icons", "HORO_EXTENSION_EDITOR_ICONS_ONLY", "HoroExtensionEditorIcons"),
    ("extension-host", "HORO_EXTENSION_HOST_ONLY", "HoroExtensions"),
    ("editor-settings", "HORO_EDITOR_SETTINGS_ONLY", "HoroEditorSettings"),
    ("editor-source-widget", "HORO_EDITOR_SOURCE_WIDGET_ONLY", "HoroEditorSourceDocumentViewInternal"),
    ("editor-startup-views", "HORO_EDITOR_STARTUP_VIEWS_ONLY", "HoroEditorStartupViews"),
    ("editor-workspace", "HORO_EDITOR_WORKSPACE_ONLY", "HoroEditorWorkspace"),
    ("editor-viewport", "HORO_EDITOR_VIEWPORT_ONLY", "HoroEditorViewportCore"),
    ("editor-viewport-interaction", "HORO_EDITOR_VIEWPORT_INTERACTION_ONLY", "HoroEditorViewportInteractionInternal"),
    ("editor-viewport-markers", "HORO_EDITOR_VIEWPORT_MARKERS_ONLY", "HoroEditorViewportLightMarkersInternal"),
    ("editor-inspector", "HORO_EDITOR_INSPECTOR_ONLY", "HoroEditorInspectorRegistryInternal"),
    ("editor-physics-inspector", "HORO_EDITOR_PHYSICS_INSPECTOR_ONLY", "HoroEditorPhysicsInspectorPresentationInternal"),
    ("editor-prefab-hierarchy", "HORO_EDITOR_PREFAB_HIERARCHY_ONLY", "HoroEditorPrefabHierarchy"),
    ("editor-pcg", "HORO_EDITOR_PCG_ONLY", "HoroEditorPCG"),
    ("editor-decision", "HORO_EDITOR_DECISION_ONLY", "HoroEditorDecision"),
    ("editor-environment-query", "HORO_EDITOR_ENVIRONMENT_QUERY_ONLY", "HoroEditorEnvironmentQueryAuthoringInternal"),
    ("editor-input-mapping", "HORO_EDITOR_INPUT_MAPPING_ONLY", "HoroEditorInputMappingPresentationInternal"),
    ("editor-source-interaction", "HORO_EDITOR_SOURCE_INTERACTION_ONLY", "HoroEditorSourceInteractionTools"),
    ("editor-hierarchy", "HORO_EDITOR_HIERARCHY_ONLY", "HoroEditorHierarchyProjectionInternal"),
    ("editor-dock", "HORO_EDITOR_DOCK_ONLY", "HoroEditorDock"),
    ("editor-world-composition", "HORO_EDITOR_WORLD_COMPOSITION_ONLY", "HoroEditorWorldCompositionPresentationInternal"),
    ("editor-ui-canvas", "HORO_EDITOR_UI_CANVAS_ONLY", "HoroEditorUiCanvasPresentationInternal"),
    ("ui-templates", "HORO_UI_TEMPLATES_ONLY", "HoroUiTemplateInstances"),
    ("ui-glyph-resources", "HORO_UI_GLYPH_RESOURCES_ONLY", "HoroUiGlyphResources"),
    ("ui-paint-resources", "HORO_UI_PAINT_RESOURCES_ONLY", "HoroUiPaintResources"),
    ("host-protocols", "HORO_HOST_PROTOCOLS_ONLY", "HoroHostProtocols"),
    ("render-frontend", "HORO_RENDER_FRONTEND_ONLY", "HoroRenderFrontend"),
    ("render-opengl", "HORO_RENDER_OPENGL_ONLY", "HoroRenderOpenGL"),
    ("render-vulkan", "HORO_RENDER_VULKAN_ONLY", "HoroRenderVulkan"),
    ("render-d3d12", "HORO_RENDER_D3D12_ONLY", "HoroRenderD3D12"),
    ("render-metal", "HORO_RENDER_METAL_ONLY", "HoroRenderMetal"),
    ("render-graph", "HORO_RENDER_GRAPH_ONLY", "HoroRenderGraphCore"),
    ("vfx-frame", "HORO_VFX_FRAME_ONLY", "HoroVfxFrameContracts"),
    ("input", "HORO_INPUT_ONLY", "HoroInput"),
    ("asset-runtime", "HORO_ASSET_RUNTIME_ONLY", "HoroAssetRuntime"),
    ("asset-source-tooling", "HORO_ASSET_SOURCE_TOOLING_ONLY", "HoroAssetSourceTooling"),
    ("xr-runtime", "HORO_XR_RUNTIME_ONLY", "HoroXRRuntime"),
    ("ai-core", "HORO_AI_CORE_ONLY", "HoroAI"),
    ("navigation-scene-model", "HORO_NAVIGATION_SCENE_MODEL_ONLY", "HoroNavigationSceneModel"),
    ("navigation-runtime", "HORO_NAVIGATION_RUNTIME_ONLY", "HoroNavigationRuntime"),
    ("terrain-authoring", "HORO_TERRAIN_AUTHORING_ONLY", "HoroTerrainAuthoring"),
    ("terrain-cook", "HORO_TERRAIN_COOK_ONLY", "HoroTerrainCook"),
    ("physics-collision", "HORO_PHYSICS_COLLISION_ONLY", "HoroPhysicsCollision"),
    ("project-physics-capture", "HORO_PROJECT_PHYSICS_CAPTURE_ONLY", "HoroProjectPhysicsCapture"),
    ("audio-core", "HORO_AUDIO_CORE_ONLY", "HoroAudioCore"),
    ("network-core", "HORO_NETWORK_CORE_ONLY", "HoroNetworkTransportPolicy"),
    ("project-network-settings", "HORO_PROJECT_NETWORK_SETTINGS_ONLY", "HoroProjectNetworkSettings"),
    ("animation-core", "HORO_ANIMATION_CORE_ONLY", "HoroAnimationCore"),
    ("scene-source", "HORO_SCENE_SOURCE_ONLY", "HoroSceneSource"),
])
def test_module_build_selects_an_isolated_directory_and_library(
    subprocess_calls: list[list[str]], tmp_path: Path, monkeypatch: pytest.MonkeyPatch,
    module: str, profile: str, target: str,
) -> None:
    monkeypatch.setattr(dev, "REPOSITORY_ROOT", tmp_path)
    build = tmp_path / "build" / "modules" / module
    assert dev.main(["build", "--module", module, "--no-cache", "-j", "3"]) == 0
    configure, compile_command = subprocess_calls
    assert configure[3:5] == ["-B", str(build)]
    assert f"-D{profile}=ON" in configure
    assert "-DBUILD_TESTING=OFF" in configure
    assert not any(option.startswith("-DHORO_BUILD_RENDER") for option in configure)
    assert compile_command == ["cmake", "--build", str(build), "--target", target, "--parallel", "3"]


def test_module_test_reuses_the_profile_and_build_keeps_tests_enabled(
    subprocess_calls: list[list[str]], tmp_path: Path,
) -> None:
    _write_configured_test_cache(tmp_path)
    with (tmp_path / "CMakeCache.txt").open("a", encoding="utf-8") as cache:
        cache.write("HORO_HOST_PROTOCOLS_ONLY:BOOL=ON\n")
    options = ["--module", "host-protocols", "-B", str(tmp_path), "--no-cache"]
    assert dev.main(["test", *options, "-R", "Mcp", "--cmake-arg=-DBUILD_TESTING=OFF"]) == 0
    configure, compile_command, ctest = subprocess_calls
    assert configure[-1] == "-DHORO_HOST_PROTOCOLS_ONLY=ON"
    assert configure[-3:-1] == ["-DBUILD_TESTING=OFF", "-DBUILD_TESTING=ON"]
    assert "--target" not in compile_command
    assert "--no-tests=error" in ctest
    assert ctest[-2:] == ["-R", "Mcp"]

    subprocess_calls.clear()
    assert dev.main(["build", *options]) == 0
    assert "-DBUILD_TESTING=ON" in subprocess_calls[0]
    assert subprocess_calls[1][3:5] == ["--target", "HoroHostProtocols"]


def test_module_build_rejects_another_profile_even_with_clean(
    subprocess_calls: list[list[str]], tmp_path: Path, capsys: pytest.CaptureFixture[str],
) -> None:
    _write_configured_test_cache(tmp_path)
    with pytest.raises(SystemExit) as error:
        dev.main(["build", "--module", "editor-core", "-B", str(tmp_path), "--clean"])
    assert error.value.code == 2
    assert "choose a separate -B directory" in capsys.readouterr().err
    assert subprocess_calls == []
    assert (tmp_path / "CMakeCache.txt").is_file()


def _write_module_ninja_cache(directory: Path, *, testing: str = "ON", source: Path = REPOSITORY_ROOT) -> None:
    _write_configured_test_cache(directory, testing=testing, source=source)
    (directory / "build.ninja").touch()
    (directory / "CMakeFiles").mkdir()
    (directory / "CMakeFiles/rules.ninja").touch()
    cmake, ctest = directory / "cmake", directory / "ctest"
    cmake.touch()
    ctest.touch()
    with (directory / "CMakeCache.txt").open("a", encoding="utf-8") as cache:
        cache.write(
            "CMAKE_GENERATOR:INTERNAL=Ninja\nCMAKE_BUILD_TYPE:STRING=Debug\n"
            "HORO_HOST_PROTOCOLS_ONLY:BOOL=ON\n"
            f"CMAKE_COMMAND:INTERNAL={cmake}\nCMAKE_CTEST_COMMAND:INTERNAL={ctest}\n"
        )


@pytest.mark.parametrize("configured_live_ui", [False, True])
def test_editor_run_reuses_matching_ninja_configuration(
    monkeypatch: pytest.MonkeyPatch, tmp_path: Path, configured_live_ui: bool,
) -> None:
    monkeypatch.setattr(dev.sys, "platform", "win32")
    _write_module_ninja_cache(tmp_path, testing="OFF")
    cache = tmp_path / "CMakeCache.txt"
    contents = cache.read_text(encoding="utf-8").replace("HORO_HOST_PROTOCOLS_ONLY:BOOL=ON\n", "")
    cache.write_text(
        contents + "HORO_BUILD_EDITOR_GUI:BOOL=ON\n"
        "HORO_BUILD_RENDER_OPENGL:BOOL=ON\nHORO_BUILD_RENDER_METAL:BOOL=OFF\n"
        "HORO_ENABLE_TELEMETRY:BOOL=ON\nHORO_ENABLE_IMGUI_UI_TESTS:BOOL=OFF\n"
        f"HORO_EDITOR_LIVE_UI:BOOL={'ON' if configured_live_ui else 'OFF'}\n",
        encoding="utf-8",
    )
    executable = tmp_path / "HoroEditor.exe"
    executable.touch()
    monkeypatch.setattr(dev, "editor_executable", lambda _: executable)
    calls = []
    monkeypatch.setattr(dev, "execute_subprocess", lambda command, **_: calls.append(list(command)) or 0)

    assert dev.run_editor([], tmp_path, live_ui=True) == 0
    expected_build = [str(tmp_path / "cmake") if configured_live_ui else "cmake",
                      "--build", str(tmp_path), "--target", "HoroEditor", "--parallel", "2"]
    assert calls[-2:] == [expected_build, [str(executable)]]
    if configured_live_ui:
        assert len(calls) == 2
    else:
        assert len(calls) == 3
        assert "-DHORO_EDITOR_LIVE_UI=ON" in calls[0]


def test_matching_module_build_and_test_reuse_configured_tools(
    subprocess_calls: list[list[str]], tmp_path: Path,
) -> None:
    _write_module_ninja_cache(tmp_path)
    options = ["--module", "host-protocols", "-B", str(tmp_path), "--no-cache", "-j", "3"]
    build = [str(tmp_path / "cmake"), "--build", str(tmp_path.resolve())]
    assert dev.main(["build", *options]) == 0
    assert subprocess_calls == [[*build, "--target", "HoroHostProtocols", "--parallel", "3"]]

    subprocess_calls.clear()
    assert dev.main(["test", *options, "-R", "Mcp"]) == 0
    assert subprocess_calls == [
        [*build, "--parallel", "3"],
        [str(tmp_path / "ctest"), "--test-dir", str(tmp_path.resolve()), "--output-on-failure",
         "--no-tests=error", "-LE", "gui", "-R", "Mcp"],
    ]


@pytest.mark.skipif(not shutil.which("cmake") or not shutil.which("ninja"), reason="CMake and Ninja are required")
def test_product_build_reuses_ninja_for_source_edits_and_refreshes_configure_inputs(
    monkeypatch: pytest.MonkeyPatch, tmp_path: Path,
) -> None:
    source = tmp_path / "source"
    build = tmp_path / "build"
    source.mkdir()
    monkeypatch.setattr(dev, "REPOSITORY_ROOT", source)
    (source / "CMakeLists.txt").write_text(
        'cmake_minimum_required(VERSION 3.25)\n'
        'project(ProductReuse NONE)\n'
        'include(CTest)\n'
        'include(settings.cmake)\n'
        'file(APPEND "${CMAKE_BINARY_DIR}/configure-count.txt" ".\\n")\n'
        'add_custom_command(OUTPUT widget.txt\n'
        '    COMMAND "${CMAKE_COMMAND}" -E copy "${CMAKE_SOURCE_DIR}/widget.cpp" widget.txt\n'
        '    DEPENDS "${CMAKE_SOURCE_DIR}/widget.cpp")\n'
        'add_custom_target(Widget DEPENDS widget.txt)\n',
        encoding="utf-8",
    )
    settings = source / "settings.cmake"
    settings.write_text("set(feature OFF)\n", encoding="utf-8")
    widget = source / "widget.cpp"
    widget.write_text("first\n", encoding="utf-8")
    arguments = ["build", "Widget", "-B", str(build), "--no-cache"]

    assert dev.main(arguments) == 0
    changes = build / "configure-count.txt"
    assert changes.read_text(encoding="utf-8").splitlines() == ["."]

    widget.write_text("second\n", encoding="utf-8")
    assert dev.main(arguments) == 0
    assert (build / "widget.txt").read_text(encoding="utf-8") == "second\n"
    assert changes.read_text(encoding="utf-8").splitlines() == ["."]

    settings.write_text("set(feature ON)\n", encoding="utf-8")
    assert dev.main(arguments) == 0
    assert changes.read_text(encoding="utf-8").splitlines() == [".", "."]


@pytest.mark.parametrize(("options", "setting"), [
    (["build", "--type", "Release"], "-DCMAKE_BUILD_TYPE=Release"),
    (["build", "--no-testing"], "-DBUILD_TESTING=OFF"),
    (["build", "--cmake-arg=-DNEW_FLAG=ON"], "-DNEW_FLAG=ON"),
])
def test_module_reconfigures_when_requested_settings_change(
    subprocess_calls: list[list[str]], tmp_path: Path, options: list[str], setting: str,
) -> None:
    _write_module_ninja_cache(tmp_path)
    assert dev.main([*options, "--module", "host-protocols", "-B", str(tmp_path), "--no-cache"]) == 0
    assert subprocess_calls[0][:2] == ["cmake", "-S"]
    assert setting in subprocess_calls[0]


def test_module_test_reconfigures_to_enable_tests(
    subprocess_calls: list[list[str]], tmp_path: Path,
) -> None:
    _write_module_ninja_cache(tmp_path, testing="OFF")
    assert dev.main(["test", "--module", "host-protocols", "-B", str(tmp_path), "--no-cache"]) == 0
    assert "-DBUILD_TESTING=ON" in subprocess_calls[0]


def test_module_reuse_checks_managed_compiler_cache_options(tmp_path: Path) -> None:
    _write_module_ninja_cache(tmp_path)
    with (tmp_path / "CMakeCache.txt").open("a", encoding="utf-8") as cache:
        cache.write(
            "CMAKE_CXX_COMPILER_LAUNCHER:STRING=/tools/launcher\n"
            "CMAKE_CXX_FLAGS:STRING=-fdebug-prefix-map=/work=.\n"
            "CMAKE_DISABLE_PRECOMPILE_HEADERS:BOOL=ON\n"
        )
    options = [
        "-DCMAKE_BUILD_TYPE=Debug", "-DBUILD_TESTING=ON", "-DHORO_HOST_PROTOCOLS_ONLY=ON",
        "-DCMAKE_CXX_FLAGS=-fdebug-prefix-map=/work=.", "-DCMAKE_DISABLE_PRECOMPILE_HEADERS=ON",
    ]
    assert dev._reusable_configure_cache(tmp_path, [*options, "-DCMAKE_CXX_COMPILER_LAUNCHER=/tools/launcher"])
    assert dev._reusable_configure_cache(tmp_path, [*options, "-DCMAKE_CXX_COMPILER_LAUNCHER=/tools/replacement"]) is None


def test_target_build_reuses_checkout_configuration(subprocess_calls: list[list[str]], tmp_path: Path) -> None:
    _write_configured_test_cache(tmp_path, testing="OFF")
    (tmp_path / "CTestTestfile.cmake").unlink()
    assert dev.main([
        "build", "-B", str(tmp_path), "--target", "HoroFoundation", "--target", "HoroMcpRegistry", "-j", "4",
    ]) == 0
    assert subprocess_calls == [[
        "cmake", "--build", str(tmp_path.resolve()), "--parallel", "4", "--target", "HoroFoundation", "HoroMcpRegistry",
    ]]


def test_target_build_rejects_a_relocated_cache(subprocess_calls: list[list[str]], tmp_path: Path) -> None:
    _write_configured_test_cache(tmp_path, recorded=tmp_path / "old-build")
    assert dev.main(["build", "-B", str(tmp_path), "--target", "HoroFoundation"]) == 2
    assert subprocess_calls == []


@pytest.fixture
def configured_source_build(monkeypatch, tmp_path):
    checkout = tmp_path / "source checkout"
    checkout.mkdir()
    build = tmp_path / "build"
    build.mkdir()
    monkeypatch.setattr(dev, "REPOSITORY_ROOT", checkout)
    _write_configured_test_cache(build, source=checkout)
    ninja = tmp_path / "configured ninja"
    ninja.touch()
    with (build / "CMakeCache.txt").open("a", encoding="utf-8") as cache:
        cache.write(f"CMAKE_GENERATOR:INTERNAL=Ninja\nCMAKE_MAKE_PROGRAM:FILEPATH={ninja.as_posix()}\n")
    return checkout, build, ninja


@pytest.mark.skipif(not shutil.which("cmake") or not shutil.which("ninja"), reason="CMake and Ninja are required")
def test_impact_refresh_checks_configure_globs_once_without_building(tmp_path, monkeypatch):
    source = tmp_path / "source"
    source.mkdir()
    build = tmp_path / "build"
    (source / "CMakeLists.txt").write_text(
        'cmake_minimum_required(VERSION 3.25)\n'
        'project(RefreshFixture NONE)\n'
        'file(GLOB sources CONFIGURE_DEPENDS "*.scope")\n'
        'if(sources)\n'
        '    add_custom_target(ChangedScope)\n'
        'endif()\n'
        'add_custom_target(Product ALL COMMAND "${CMAKE_COMMAND}" -E touch product-built)\n',
        encoding="utf-8",
    )
    subprocess.run(["cmake", "-S", str(source), "-B", str(build), "-G", "Ninja"], check=True, capture_output=True)
    monkeypatch.setattr(dev, "REPOSITORY_ROOT", source)
    cache = dev._configured_build_cache(build)
    run = subprocess.run
    checks = []

    def observe(argv, **kwargs):
        result = run(argv, **kwargs)
        checks.append(result.stdout)
        return result

    monkeypatch.setattr(dev.subprocess, "run", observe)
    dev._refresh_impact_ninja(build, cache)
    assert checks[-1].count("Re-checking globbed directories") == 1
    assert "Re-running CMake" not in checks[-1]
    (source / "added.scope").touch()
    dev._refresh_impact_ninja(build, cache)
    assert "Re-running CMake" in checks[-1]
    assert "ChangedScope" in (build / "build.ninja").read_text(encoding="utf-8")
    assert not (build / "product-built").exists()


@pytest.mark.parametrize("compile_only", [False, True])
def test_source_build_refreshes_graph_and_selects_compile_outputs(
    configured_source_build, subprocess_calls, monkeypatch, capsys, compile_only,
):
    checkout, build, ninja = configured_source_build
    source = checkout / "shared source.cpp"
    source.touch()
    second = checkout / "bridge.cc"
    second.touch()

    def query(argv, *, cwd, **_):
        assert subprocess_calls == [[str(ninja), "build.ninja"]]
        assert cwd == build
        assert argv == [str(ninja), "-t", "query", source.as_posix(), second.as_posix()]
        return subprocess.CompletedProcess(
            argv, 0, f"{source.as_posix()}:\n  outputs:\n    src\\CMakeFiles\\HoroZ.dir\\shared source.cpp.obj\n"
            f"{second.as_posix()}:\n  outputs:\n    src/CMakeFiles/HoroA.dir/entry.o\n    build.ninja\n", "")

    monkeypatch.setattr(dev.subprocess, "run", query)
    command = ["build", "-B", str(build), "--source", source.name, "--source", str(second), "-j", "3"]
    assert dev.main([*command, "--compile-only"] if compile_only else command) == 0
    if compile_only:
        assert subprocess_calls[-1] == [
            str(ninja), "-j", "3", "--", "src/CMakeFiles/HoroA.dir/entry.o",
            "src/CMakeFiles/HoroZ.dir/shared source.cpp.obj",
        ]
        assert "Building 2 compile outputs" in capsys.readouterr().out
    else:
        assert subprocess_calls[-1] == ["cmake", "--build", str(build), "--parallel", "3", "--target", "HoroA", "HoroZ"]
        assert "Building source targets: HoroA, HoroZ" in capsys.readouterr().out


def test_source_build_rejects_a_source_disabled_in_the_profile(
    configured_source_build, subprocess_calls, monkeypatch, capsys,
):
    checkout, build, ninja = configured_source_build
    known = checkout / "known.cpp"
    known.touch()
    (checkout / "disabled.cpp").touch()
    partial = f"{known.as_posix()}:\n  outputs:\n    src/CMakeFiles/HoroA.dir/known.cpp.o\n"
    monkeypatch.setattr(dev.subprocess, "run", lambda argv, **_: subprocess.CompletedProcess(argv, 1, partial, "unknown target"))
    assert dev.main(["build", "-B", str(build), "--source", known.name, "--source", "disabled.cpp"]) == 2
    assert subprocess_calls == [[str(ninja), "build.ninja"]]
    assert "no configured CMake compile target for disabled.cpp" in capsys.readouterr().err


def test_compile_only_requires_source_selection(subprocess_calls, capsys):
    with pytest.raises(SystemExit) as error:
        dev.main(["build", "--compile-only"])
    assert error.value.code == 2
    assert subprocess_calls == []
    assert "build --compile-only requires --source" in capsys.readouterr().err


def test_graph_source_uses_the_configured_snapshot_without_building(
    configured_source_build, subprocess_calls, monkeypatch, capsys,
):
    checkout, build, ninja = configured_source_build
    source = checkout / "a.cpp"
    source.touch()

    def query(argv, *, cwd, **_):
        assert cwd == build
        if argv == [str(ninja), "-t", "query", source.as_posix()]:
            return subprocess.CompletedProcess(argv, 0, f"{source.as_posix()}:\n  outputs:\n    src/CMakeFiles/HoroA.dir/a.cpp.o\n", "")
        assert argv == [str(ninja), "-t", "graph", "HoroA"]
        return subprocess.CompletedProcess(argv, 0, '"1" [label="src/CMakeFiles/HoroA.dir/a.cpp.o"]\n', "")

    monkeypatch.setattr(dev.subprocess, "run", query)
    assert dev.main(["graph", "-B", str(build), "--source", source.name]) == 0
    assert subprocess_calls == []
    assert "1 CMake object outputs in HoroA" in capsys.readouterr().out


@pytest.mark.parametrize("view", [None, "--timings", "--header-fanout"])
def test_graph_direct_excludes_objects_owned_by_dependencies(configured_source_build, subprocess_calls, monkeypatch, capsys, view):
    checkout, build, ninja = configured_source_build
    own = "src/CMakeFiles/HoroA.dir/a.cpp.o"
    dependency = "src/CMakeFiles/HoroDep.dir/dep.cpp.o"
    graph = f'"1" [label="{own}"]\n"2" [label="{dependency}"]\n'

    def query(argv, *, cwd, **_):
        assert argv == [str(ninja), "-t", "graph", "HoroA"]
        assert cwd == build
        return subprocess.CompletedProcess(argv, 0, graph, "")

    monkeypatch.setattr(dev.subprocess, "run", query)
    if view == "--timings":
        (build / ".ninja_log").write_text(
            f"# ninja log v5\n0\t30\t0\t{own}\tabcd\n0\t900\t0\t{dependency}\t1234\n", encoding="utf-8"
        )
    if view == "--header-fanout":
        records = (
            f"{own}: #deps 1, deps mtime 10 (VALID)", f"    {checkout / 'include/own.h'}",
            f"{dependency}: #deps 1, deps mtime 10 (VALID)", f"    {checkout / 'include/dep.h'}",
        )
        monkeypatch.setattr(dev, "_ninja_dependency_lines", lambda *_: iter(records))

    options = ["graph", "-B", str(build), "--target", "HoroA", "--direct"]
    assert dev.main(options + ([view] if view else [])) == 0
    assert subprocess_calls == []
    output = capsys.readouterr().out
    assert "HoroA (direct targets only)" in output
    assert "HoroDep" not in output
    if view == "--header-fanout":
        assert "1/1 objects" in output and "include/own.h" in output and "include/dep.h" not in output
    elif view == "--timings":
        assert "1/1 objects" in output and "0.030 s" in output
    else:
        assert "1 CMake object outputs" in output


def test_graph_source_rejects_configure_inputs_without_querying_ninja(configured_source_build, monkeypatch, capsys):
    checkout, build, _ = configured_source_build
    (checkout / "flags.cmake").touch()
    monkeypatch.setattr(dev.subprocess, "run", lambda *_args, **_kwargs: pytest.fail("unexpected Ninja query"))
    assert dev.main(["graph", "-B", str(build), "--source", "flags.cmake"]) == 2
    assert "Use --target for configuration files" in capsys.readouterr().err


@pytest.mark.parametrize("compile_only", [False, True])
def test_header_build_uses_only_current_recorded_consumers(
    configured_source_build, subprocess_calls, monkeypatch, capsys, compile_only,
):
    checkout, build, ninja = configured_source_build
    header = checkout / "public contract.hpp"
    header.touch()
    mixed = checkout / "native.cpp"
    mixed.touch()
    header_input = os.path.relpath(header, build)
    current = "src/CMakeFiles/Current.dir/current.obj"
    stale = "src/CMakeFiles/Stale.dir/older.obj"
    removed = "src/CMakeFiles/Current.dir/removed.obj"
    duplicate = "src/CMakeFiles/Other.dir/other.obj"
    pch = "src/CMakeFiles/Pch.dir/cmake_pch.hxx.pch"

    def query(argv, *, cwd, **_):
        assert cwd == build
        assert subprocess_calls == [[str(ninja), "build.ninja"]]
        if argv == [str(ninja), "-t", "query", mixed.as_posix()]:
            return subprocess.CompletedProcess(argv, 0, f"{mixed.as_posix()}:\n  outputs:\n    CMakeFiles/Mixed.dir/native.o\n", "")
        assert argv == [str(ninja), "-t", "targets", "all"]
        return subprocess.CompletedProcess(argv, 0, "\n".join(f"{path}: CXX" for path in (current, stale, duplicate, pch)), "")

    records = (
        f"{current}: #deps 1, deps mtime 10 (VALID)", f"    {header_input}", "",
        f"{stale}: #deps 1, deps mtime 10 (STALE)", f"    {header_input}", "",
        f"{removed}: #deps 1, deps mtime 10 (VALID)", f"    {header_input}", "",
        f"{duplicate}: #deps 1, deps mtime 10 (VALID)", f"    vendored/{header.name}", "",
        f"{pch}: #deps 1, deps mtime 10 (VALID)", f"    {header.as_posix()}", "",
    )
    monkeypatch.setattr(dev.subprocess, "run", query)
    monkeypatch.setattr(dev, "_ninja_dependency_lines", lambda *_: iter(records))
    command = ["build", "-B", str(build), "--source", header.name, "--source", mixed.name, "-j", "2"]
    assert dev.main([*command, "--compile-only"] if compile_only else command) == 0
    if compile_only:
        assert subprocess_calls[-1] == [str(ninja), "-j", "2", "--", "CMakeFiles/Mixed.dir/native.o", current, pch]
        assert "Building 3 compile outputs" in capsys.readouterr().out
    else:
        assert subprocess_calls[-1][-4:] == ["--target", "Current", "Mixed", "Pch"]
        assert "Building source targets: Current, Mixed, Pch" in capsys.readouterr().out


def test_source_compile_only_selects_objects_and_pch_within_target(
    configured_source_build, subprocess_calls, monkeypatch,
):
    checkout, build, ninja = configured_source_build
    header = checkout / "shared.h"
    source = checkout / "common.cpp"
    header.touch()
    source.touch()
    retained = "src/CMakeFiles/Small.dir/common.cpp.obj"
    pch = "src/CMakeFiles/Small.dir/cmake_pch.hxx.pch"
    excluded = "src/CMakeFiles/Other.dir/common.cpp.obj"

    def query(argv, **_):
        if argv == [str(ninja), "-t", "graph", "SmallTests"]:
            graph = '\n'.join(f'"{index}" [label="{path}"]' for index, path in enumerate([retained, pch]))
            return subprocess.CompletedProcess(argv, 0, graph, "")
        assert argv == [str(ninja), "-t", "query", source.as_posix()]
        return subprocess.CompletedProcess(argv, 0, f"{source.as_posix()}:\n  outputs:\n    {retained}\n    {excluded}\n", "")

    def deps(directory, tool, targets):
        assert (directory, tool, targets) == (build, ninja, sorted([retained, pch]))
        for output in (retained, pch, excluded):
            yield f"{output}: #deps 1, deps mtime 10 (VALID)"
            yield f"    {header.as_posix()}"

    monkeypatch.setattr(dev.subprocess, "run", query)
    monkeypatch.setattr(dev, "_ninja_dependency_lines", deps)
    assert dev.main(["build", "-B", str(build), "--source", header.name, "--source", source.name,
                     "--within-target", "SmallTests", "--compile-only"]) == 0
    assert subprocess_calls == [[str(ninja), "build.ninja"], [str(ninja), "-j", "2", "--", pch, retained]]


def test_source_compile_only_rejects_source_outside_target(
    configured_source_build, subprocess_calls, monkeypatch, capsys,
):
    checkout, build, ninja = configured_source_build
    source = checkout / "outside.cpp"
    source.touch()

    def query(argv, **_):
        if argv == [str(ninja), "-t", "graph", "SmallTests"]:
            return subprocess.CompletedProcess(argv, 0, '"1" [label="CMakeFiles/Small.dir/inside.obj"]', "")
        assert argv == [str(ninja), "-t", "query", source.as_posix()]
        return subprocess.CompletedProcess(
            argv, 0, f"{source.as_posix()}:\n  outputs:\n    CMakeFiles/Other.dir/outside.obj\n", "",
        )

    monkeypatch.setattr(dev.subprocess, "run", query)
    assert dev.main(["build", "-B", str(build), "--source", source.name,
                     "--within-target", "SmallTests", "--compile-only"]) == 2
    assert subprocess_calls == [[str(ninja), "build.ninja"]]
    assert "no compile outputs inside the selected target for outside.cpp" in capsys.readouterr().err


def test_graph_header_reports_missing_compiler_records(configured_source_build, monkeypatch, capsys):
    checkout, build, ninja = configured_source_build
    (checkout / "shared.h").touch()

    def targets(argv, *, cwd, **_):
        assert cwd == build
        assert argv == [str(ninja), "-t", "targets", "all"]
        return subprocess.CompletedProcess(argv, 0, "src/CMakeFiles/Some.dir/a.o: CXX\n", "")

    monkeypatch.setattr(dev.subprocess, "run", targets)
    monkeypatch.setattr(dev, "_ninja_dependency_lines", lambda *_: iter(()))
    assert dev.main(["graph", "-B", str(build), "--source", "shared.h"]) == 2
    assert "no recorded compiler consumers for shared.h. Build a consumer first or use --target" in capsys.readouterr().err


@pytest.mark.parametrize("format", [None, "--dot", "--timings", "--header-fanout"])
def test_build_graph_uses_configured_ninja_and_counts_shared_objects_once(monkeypatch, tmp_path, capsys, format):
    checkout = tmp_path / "checkout"
    if format == "--header-fanout":
        monkeypatch.setattr(dev, "REPOSITORY_ROOT", checkout)
    _write_configured_test_cache(tmp_path, source=dev.REPOSITORY_ROOT)
    ninja = tmp_path / "ninja with spaces"
    ninja.touch()
    with (tmp_path / "CMakeCache.txt").open("a", encoding="utf-8") as cache:
        cache.write(f"CMAKE_GENERATOR:INTERNAL=Ninja\nCMAKE_MAKE_PROGRAM:FILEPATH={ninja.as_posix()}\n")
    graph = """digraph ninja {
"1" [label="src/CMakeFiles/HoroCommon.dir/common.cpp.obj"]
"2" [label="src/CMakeFiles/HoroCommon.dir/common.cpp.obj"]
"3" [label="tests/CMakeFiles/HoroOne.dir/one.cpp.o"]
"4" [label="tests/CMakeFiles/HoroTwo.dir/two.cpp.obj"]
"5" -> "4" [label="tests/CMakeFiles/HoroUnrelated.dir/edge.cpp.obj"]
}
"""

    def inspect(argv, *, cwd, **options):
        assert argv == [str(ninja), "-t", "graph", "HoroOne", "HoroTwo"]
        assert cwd == tmp_path.resolve()
        assert options["capture_output"]
        return subprocess.CompletedProcess(argv, 0, graph, "")

    monkeypatch.setattr(dev.subprocess, "run", inspect)
    if format == "--timings":
        (tmp_path / ".ninja_log").write_text(
            "# ninja log v7\n"
            "1\t2\t500\tsrc/CMakeFiles/HoroCommon.dir/common.cpp.obj\ta\n"
            "2\t602\t800\ttests/CMakeFiles/HoroOne.dir/one.cpp.o\tb\n"
            "2\t902\t810\ttests/CMakeFiles/HoroUnrelated.dir/edge.cpp.obj\tc\n"
            "5\t2505\t900\tsrc/CMakeFiles/HoroCommon.dir/common.cpp.obj\td\n"
            "1\t200\t999\ttests/CMakeFiles/HoroTwo.dir/two.cpp.obj\tpartial",
            encoding="utf-8",
        )
    elif format == "--header-fanout":
        monkeypatch.setattr(dev, "_ninja_dependency_lines", lambda *_: iter([
            "src/CMakeFiles/HoroCommon.dir/common.cpp.obj: #deps 6, deps mtime 9 (VALID)\n",
            "    checkout/include/Horo/Common.h\n",
            f"    {checkout / 'include/Horo/Common.h'}\n",
            "    checkout/src/CommonLocal.hpp\n",
            "    checkout/src/CommonLocal.cpp\n",
            "    checkout/build/target-includes/HoroCommon/public/Horo/Common.h\n",
            "    checkout/third_party/dependency.hpp\n",
            "tests/CMakeFiles/HoroUnrelated.dir/edge.cpp.obj: #deps 1, deps mtime 9 (VALID)\n",
            "    checkout/include/Horo/Common.h\n",
            "tests/CMakeFiles/HoroOne.dir/one.cpp.o: #deps 1, deps mtime 9 (VALID)\n",
            "    checkout/include/Horo/Common.h\n",
            "tests/CMakeFiles/HoroTwo.dir/two.cpp.obj: #deps 1, deps mtime 9 (STALE)\n",
            "    checkout/include/Horo/Common.h\n",
        ]))
    args = ["graph", "-B", str(tmp_path), "--target", "HoroOne", "--target", "HoroTwo"]
    assert dev.main([*args, format] if format else args) == 0
    shown = capsys.readouterr().out
    if format == "--dot":
        assert shown == graph
    elif format == "--timings":
        assert shown.splitlines() == [
            "Recorded compiler job time for 2/3 objects in HoroOne, HoroTwo",
            "      time  objects  target",
            "     2.500 s       1  HoroCommon",
            "     0.600 s       1  HoroOne",
        ]
    elif format == "--header-fanout":
        assert shown.splitlines() == [
            "Recorded header dependencies for 2/3 objects in HoroOne, HoroTwo",
            " objects  checkout header",
            "       2  include/Horo/Common.h",
            "       1  src/CommonLocal.hpp",
        ]
    else:
        assert shown.splitlines() == [
            "3 CMake object outputs in HoroOne, HoroTwo",
            "     1  HoroCommon",
            "     1  HoroOne",
            "     1  HoroTwo",
        ]


def test_build_graph_rejects_other_generators_without_launching_a_process(monkeypatch, tmp_path, capsys):
    _write_configured_test_cache(tmp_path)
    with (tmp_path / "CMakeCache.txt").open("a", encoding="utf-8") as cache:
        cache.write("CMAKE_GENERATOR:INTERNAL=Unix Makefiles\n")
    monkeypatch.setattr(dev.subprocess, "run", lambda *_args, **_kwargs: pytest.fail("unexpected subprocess"))
    assert dev.main(["graph", "-B", str(tmp_path), "--target", "HoroFoundation"]) == 2
    assert "requires a Ninja build directory" in capsys.readouterr().err


def test_impact_reaches_executables_and_loadable_libraries_without_sibling_outputs():
    graph = """digraph ninja {
"one" [label="src/CMakeFiles/HoroSmall.dir/source.cpp.obj"]
"archive" [label="src/HoroSmall.lib"]
"one" -> "archive" [label=" CXX_STATIC_LIBRARY_LINKER__HoroSmall_Debug"]
"plugin" [label="CXX_MODULE_LIBRARY_LINKER__HoroPlugin_Debug", shape=ellipse]
"archive" -> "plugin" [arrowhead=none]
"dll" [label="tests/HoroPlugin.dll"]
"plugin" -> "dll"
"test" [label="tests/HoroPluginTests.exe"]
"dll" -> "test" [label=" CXX_EXECUTABLE_LINKER__HoroPluginTests_Debug"]
"unrelated" [label="CXX_EXECUTABLE_LINKER__HoroUnrelated_Debug", shape=ellipse]
}
"""
    assert dev._impact_graph_consumers(graph, ["src/CMakeFiles/HoroSmall.dir/source.cpp.obj"], "Debug") == (
        ["HoroPluginTests"], ["HoroPlugin"], ["tests/HoroPluginTests.exe"],
    )
    with pytest.raises(ValueError, match="outside the default build graph"):
        dev._impact_graph_consumers(graph, ["unknown.o"], "Debug")


@pytest.mark.parametrize("path", ["CMakeLists.txt", "cmake/Targets.cmake", "assets/fixture.json"])
def test_impact_keeps_full_profile_for_files_without_complete_dependency_evidence(tmp_path, capsys, path):
    assert dev.main(["impact", "-B", str(tmp_path), "--source", path]) == 0
    report = json.loads(capsys.readouterr().out)
    assert report["scope"] == "full-profile"
    assert report["build_targets"] == []
    assert report["reasons"] == [f"{path}: requires configured-profile validation"]


@pytest.mark.parametrize("target_scoped", [False, True])
def test_impact_header_requires_complete_fresh_records_including_primary_inputs(monkeypatch, tmp_path, target_scoped):
    build = tmp_path / "build"
    build.mkdir()
    first = "src/CMakeFiles/HoroFirst.dir/a.cpp.obj"
    second = "src/CMakeFiles/HoroSecond.dir/b.cpp.obj"
    header = Path("Shared.h")
    rules = build / "CMakeFiles/rules.ninja"
    rules.parent.mkdir()
    for path in (tmp_path / "a.cpp", tmp_path / "b.cpp", tmp_path / header, build / "build.ninja", rules):
        path.touch()
        os.utime(path, (100, 100))
    for name in (first, second):
        obj = build / name
        obj.parent.mkdir(parents=True)
        obj.touch()
        os.utime(obj, (200, 200))
    graph = f"""digraph ninja {{
"a" [label="../a.cpp"]
"b" [label="../b.cpp"]
"objA" [label="{first}"]
"objB" [label="{second}"]
"a" -> "objA" [label=" CXX_COMPILER__HoroFirst_Debug"]
"ruleB" [label="CXX_COMPILER__HoroSecond_Debug", shape=ellipse]
"b" -> "ruleB" [arrowhead=none]
"ruleB" -> "objB"
}}
"""
    records = [f"{first}: #deps 1, deps mtime 0 (VALID)\n", "    ../Shared.h\n"]
    monkeypatch.setattr(dev, "REPOSITORY_ROOT", tmp_path)
    def dependencies(_directory, _ninja, targets, _manifest=None):
        assert set(targets) == ({first, second} if target_scoped else set())
        return iter(records)

    monkeypatch.setattr(dev, "_ninja_dependency_lines", dependencies)

    def header_outputs(selected_sources=()):
        return dev._impact_header_outputs(build, Path("ninja"), graph, [header], target_scoped=target_scoped,
                                          selected_sources=selected_sources)

    with pytest.raises(ValueError, match="missing for 1 of 2"):
        header_outputs()
    assert header_outputs({second}) == {header: {first}}

    records.append(f"{second}: #deps 0, deps mtime 0 (VALID)\n")
    os.utime(tmp_path / header, (300, 300))
    assert header_outputs() == {header: {first}}

    unused = Path("Unused.h")
    (tmp_path / unused).touch()
    if target_scoped:
        scoped = dev._impact_header_outputs(build, Path("ninja"), graph, [header, unused], target_scoped=True)
        assert scoped == {header: {first}, unused: set()}
    else:
        with pytest.raises(ValueError, match="no configured consumers recorded for Unused.h"):
            dev._impact_header_outputs(build, Path("ninja"), graph, [header, unused])

    os.utime(tmp_path / "b.cpp", (300, 300))
    with pytest.raises(ValueError, match="record predates ../b.cpp"):
        header_outputs()
    assert header_outputs({second}) == {header: {first}}

    records.insert(1, "    ../RemovedHeader.h\n")
    assert header_outputs({second}) == {header: {first}}
    records.pop(1)

    os.utime(tmp_path / "b.cpp", (100, 100))
    records.append("    ../RemovedHeader.h\n")
    with pytest.raises(ValueError, match=f"freshness could not be verified for {second} at ../RemovedHeader.h"):
        header_outputs()
    assert header_outputs({second}) == {header: {first}}
    records.pop()

    os.utime(tmp_path / "a.cpp", (300, 300))
    records.append("    ../a.cpp\n")
    with pytest.raises(ValueError, match=f"record predates ../a.cpp for {second}"):
        header_outputs({first})
    records.pop()
    os.utime(tmp_path / "a.cpp", (100, 100))

    os.utime(rules, (300, 300))

    def reject_probe(directory, ninja, outputs):
        assert (directory, ninja, outputs) == (build, Path("ninja"), [second])
        return False

    monkeypatch.setattr(dev, "_ninja_objects_are_current", reject_probe)
    with pytest.raises(ValueError, match="record predates the configured Ninja graph"):
        header_outputs({first})

    monkeypatch.setattr(dev, "_ninja_objects_are_current", lambda *_: True)
    assert header_outputs() == {header: {first}}

    def unexpected_probe(*_):
        pytest.fail("objects selected for compilation need no dry run")

    monkeypatch.setattr(dev, "_ninja_objects_are_current", unexpected_probe)
    assert header_outputs({second}) == {header: {first}}

    def changed_manifest(*_):
        os.utime(rules, (400, 400))
        return True

    monkeypatch.setattr(dev, "_ninja_objects_are_current", changed_manifest)
    with pytest.raises(ValueError, match="configured Ninja graph changed"):
        header_outputs()


@pytest.mark.parametrize(("status", "stdout", "stderr", "current"), [
    (0, "ninja: no work to do.\n", "", True),
    (0, "[1/1] Building changed object\n", "", False),
    (0, "ninja: no work to do.\n", "ninja: warning: invalid log", False),
    (1, "", "ninja: error: unknown target", False),
])
def test_ninja_current_probe_uses_a_temporary_manifest(monkeypatch, tmp_path, status, stdout, stderr, current):
    seen = []

    def run(command, **options):
        assert options["cwd"] == tmp_path
        assert command[:2] == ["ninja", "-f"]
        assert command[3:] == ["-n", "__horo_compile_impact_probe__"]
        manifest = Path(command[2])
        assert manifest.read_text(encoding="utf-8") == (
            "include build.ninja\n"
            "build __horo_compile_impact_probe__: phony folder$ with$ space/test.cpp.obj other$$name.cpp.obj\n"
        )
        seen.append(manifest)
        return SimpleNamespace(returncode=status, stdout=stdout, stderr=stderr)

    monkeypatch.setattr(dev.subprocess, "run", run)
    assert dev._ninja_objects_are_current(
        tmp_path, Path("ninja"), ["folder with space/test.cpp.obj", "other$name.cpp.obj"],
    ) is current
    assert len(seen) == 1
    assert not seen[0].exists()


def test_impact_header_uses_msvc_pch_producer_record(monkeypatch, tmp_path):
    build = tmp_path / "build"
    producer = "CMakeFiles/Small.dir/cmake_pch.cxx.obj"
    pch = "CMakeFiles/Small.dir/cmake_pch.cxx.pch"
    consumer = "CMakeFiles/Small.dir/consumer.cpp.obj"
    header = Path("Shared.h")
    (build / producer).parent.mkdir(parents=True)
    for path in (tmp_path / header, build / "build.ninja", build / "CMakeFiles/rules.ninja", build / "cmake_pch.cxx",
                 build / "consumer.cpp"):
        path.touch()
        os.utime(path, (100, 100))
    for path in (build / producer, build / pch, build / consumer):
        path.touch()
        os.utime(path, (200, 200))
    graph = f"""digraph ninja {{
"source" [label="cmake_pch.cxx"]
"producer" [label="{producer}"]
"pch" [label="{pch}"]
"user-source" [label="consumer.cpp"]
"user-rule" [label="CXX_COMPILER__Small_Debug", shape=ellipse]
"user-object" [label="{consumer}"]
"source" -> "producer" [label=" CXX_COMPILER__Small_Debug"]
"producer" -> "pch" [label=" phony"]
"pch" -> "user-rule" [arrowhead=none]
"user-source" -> "user-rule" [arrowhead=none]
"user-rule" -> "user-object"
}}
"""
    records = [f"{producer}: #deps 1, deps mtime 0 (VALID)\n", "    ../Shared.h\n",
               f"{consumer}: #deps 0, deps mtime 0 (VALID)\n"]

    def dependencies(_directory, _ninja, targets, _manifest=None):
        assert set(targets) == {producer, consumer}
        return iter(records)

    monkeypatch.setattr(dev, "REPOSITORY_ROOT", tmp_path)
    monkeypatch.setattr(dev, "_ninja_dependency_lines", dependencies)
    assert dev._impact_header_outputs(build, Path("ninja"), graph, [header], target_scoped=True) == {header: {producer, consumer}}
    del records[:2]
    with pytest.raises(dev._UnverifiedCompilerCoverage, match="valid compiler dependency records are missing") as error:
        dev._impact_header_outputs(build, Path("ninja"), graph, [header], target_scoped=True)
    assert set(error.value.compile_outputs) == {producer, consumer}
    (build / pch).unlink()
    with pytest.raises(ValueError, match="configured precompiled header is missing"):
        dev._impact_header_outputs(build, Path("ninja"), graph, [header], target_scoped=True)


@pytest.mark.parametrize("output_count,select_outputs", [(0, False), (2, True), (2000, False)])
def test_ninja_dependency_reader_scopes_small_queries_and_streams_large_queries_once(
    monkeypatch, tmp_path, output_count, select_outputs
):
    outputs = [f"src/CMakeFiles/SourceWidget.dir/{index}.cpp.obj" for index in range(output_count)]
    calls = []

    @contextmanager
    def open_process(args, **options):
        calls.append(args)
        assert options["cwd"] == tmp_path
        yield SimpleNamespace(stdout=iter(["dependency record\n"]), wait=lambda: 0)

    monkeypatch.setattr(dev.subprocess, "Popen", open_process)

    assert list(dev._ninja_dependency_lines(tmp_path, Path("ninja"), outputs)) == ["dependency record\n"]
    assert calls == [["ninja", "-t", "deps", *(outputs if select_outputs else [])]]


@pytest.fixture
def impact_git(monkeypatch, tmp_path):
    def git(*args):
        return subprocess.check_output([
            "git", "-c", "user.name=Horo Impact Tests", "-c", "user.email=tests@horo.local",
            "-c", "commit.gpgsign=false", "-c", "core.hooksPath=.git/hooks", *args,
        ], cwd=tmp_path)

    git("init", "-q", "--template=")
    (tmp_path / ".gitignore").write_text("/build/\n/heavy-build.lock\n*.generated.cpp\n", encoding="utf-8")
    monkeypatch.setattr(dev, "REPOSITORY_ROOT", tmp_path)
    return git


def test_impact_excludes_only_root_compiler_caches(impact_git, tmp_path):
    shutil.copyfile(REPOSITORY_ROOT / ".gitignore", tmp_path / ".gitignore")
    impact_git("add", ".gitignore")
    impact_git("commit", "-qm", "base")
    sources = [Path("src/.ccache/example.cpp"), Path("src/.sccache/example.cpp"), Path("src/new.cpp")]
    for path in [Path(".ccache/0/0/stats"), Path(".sccache/a/b/object"), *sources]:
        target = tmp_path / path
        target.parent.mkdir(parents=True, exist_ok=True)
        target.touch()
    assert dev._impact_git_paths(None) == sorted(sources)
    assert dev._impact_git_paths("HEAD") == sorted(sources)


def test_impact_dirty_selects_local_inputs_without_sweeping_committed_changes(impact_git, tmp_path):
    git = impact_git
    src = tmp_path / "src"
    src.mkdir()
    names = ("staged.cpp", "unstaged.cpp", "deleted.cpp", "move from.cpp", "restored.cpp")
    for name in names:
        (src / name).write_text("original\n", encoding="utf-8")
    unchanged = src / "unchanged.cpp"
    unchanged.touch()
    git("add", ".")
    git("commit", "-qm", "base")
    git("update-ref", "refs/remotes/origin/main", "HEAD")
    committed = {Path(f"src/committed-{index:02}.cpp") for index in range(32)}
    for path in committed:
        (tmp_path / path).touch()
    git("add", ".")
    git("commit", "-qm", "committed branch changes")
    git("update-ref", "refs/remotes/origin/fixture", "HEAD")
    assert dev._impact_git_paths(None) == []

    (src / "staged.cpp").write_text("staged\n", encoding="utf-8")
    (src / "restored.cpp").write_text("staged\n", encoding="utf-8")
    git("add", "src/staged.cpp", "src/restored.cpp")
    (src / "unstaged.cpp").write_text("unstaged\n", encoding="utf-8")
    (src / "restored.cpp").write_text("original\n", encoding="utf-8")
    (src / "deleted.cpp").unlink()
    renamed = Path("src/moved to ü.cpp")
    git("mv", "src/move from.cpp", renamed.as_posix())
    untracked = src / "new directory" / "new ü.cpp"
    untracked.parent.mkdir()
    untracked.touch()
    (untracked.parent / "ignored.generated.cpp").touch()
    unchanged_info = unchanged.stat()
    os.utime(unchanged, ns=(unchanged_info.st_atime_ns, unchanged_info.st_mtime_ns - 1_000_000_000))

    index = tmp_path / ".git/index"
    before = index.read_bytes(), index.stat().st_mtime_ns
    local = {Path("src") / name for name in names} | {renamed, untracked.relative_to(tmp_path)}
    assert dev._impact_git_paths(None) == sorted(local)
    assert (index.read_bytes(), index.stat().st_mtime_ns) == before
    assert dev._impact_git_paths("origin/main") == sorted(committed | (local - {Path("src/restored.cpp")}))


@pytest.mark.parametrize("other_selector", [("--base", "origin/main"), ("--source", "example.cpp")])
def test_impact_dirty_rejects_a_second_selector(other_selector, capsys):
    with pytest.raises(SystemExit) as error:
        dev.main(["impact", "--module", "auto", "--dirty", *other_selector])
    assert error.value.code == 2
    assert "not allowed with argument --dirty" in capsys.readouterr().err


def test_impact_reference_compares_distinct_object_paths(monkeypatch, tmp_path):
    def graph(args, **_options):
        source = ["shared", "baseline"] if args[-1] == "HoroCi" else ["shared", "candidate"]
        return "\n".join(f'"{index}" [label="src/CMakeFiles/HoroCore.dir/{name}.cpp.obj"]'
                         for index, name in enumerate(source))

    monkeypatch.setattr(dev, "_configured_ninja", lambda *_args, **_opts: Path("ninja"))
    monkeypatch.setattr(dev.subprocess, "check_output", graph)
    assert dev._impact_reference_comparison(tmp_path, {}, ["HoroCandidate"], "HoroCi") == {
        "reference_target": "HoroCi",
        "reference_objects": 2,
        "affected_objects": 2,
        "shared_objects": 1,
        "reference_only_objects": 1,
        "affected_only_objects": 1,
    }


def test_impact_compile_graph_reports_deduplicated_external_prerequisites(monkeypatch, tmp_path, capsys):
    first = "tests/CMakeFiles/EditorTests.dir/first.cpp.obj"
    second = "tests/CMakeFiles/EditorTests.dir/second.cpp.obj"
    shared = "src/CMakeFiles/Cook.dir/asset.cpp.obj"
    native = "src/CMakeFiles/Native.dir/module.cpp.obj"

    def resolve(_directory, _cache, _paths, plan, *, compile_only, snapshot_manifest=None):
        assert not compile_only
        plan.compile_outputs = [first, second]

    def graph(args, **options):
        assert args[:3] == ["ninja", "-t", "graph"]
        assert options["cwd"] == tmp_path
        nodes = [args[-1], shared, "fixture.json"]
        if args[-1] == second:
            nodes.append(native)
        return "\n".join(f'"{index}" [label="{name}"]' for index, name in enumerate(nodes))

    monkeypatch.setattr(dev, "heavy_build_lock", lambda _, **_options: nullcontext())
    monkeypatch.setattr(dev, "_configured_build_cache", lambda _: {})
    monkeypatch.setattr(dev, "_resolve_configured_impact", resolve)
    monkeypatch.setattr(dev, "_configured_ninja", lambda *_args, **_kwargs: Path("ninja"))
    monkeypatch.setattr(dev, "_ninja_target_batches", lambda _command, outputs: ([output] for output in outputs))
    monkeypatch.setattr(dev.subprocess, "check_output", graph)
    monkeypatch.setattr(dev, "execute_subprocess", lambda *_args, **_kwargs: pytest.fail("unexpected build"))

    assert dev.main(["impact", "-B", str(tmp_path), "--source", "tests/first.cpp", "--compile-graph"]) == 0
    report = json.loads(capsys.readouterr().out)
    assert report["compile_outputs"] == [first, second]
    assert report["compile_graph"] == {
        "selected_objects": 2,
        "prerequisite_objects": 2,
        "prerequisite_objects_by_owner": {"Cook": 1, "Native": 1},
    }


def test_impact_compile_graph_for_documentation_needs_no_configured_build(monkeypatch, tmp_path, capsys):
    monkeypatch.setattr(dev, "heavy_build_lock", lambda _, **_options: nullcontext())
    assert dev.main(["impact", "-B", str(tmp_path), "--source", "docs/architecture/README.md", "--compile-graph"]) == 0
    report = json.loads(capsys.readouterr().out)
    assert report["compile_outputs"] == []
    assert report["compile_graph"] == {
        "selected_objects": 0,
        "prerequisite_objects": 0,
        "prerequisite_objects_by_owner": {},
    }


@pytest.mark.parametrize("action", ["--build", "--test", "--compile-only"])
def test_impact_execution_uses_exact_targets_under_the_same_blocking_lease(monkeypatch, tmp_path, capsys, action):
    leased = False
    calls = []
    cache_entries = {"CMAKE_COMMAND": "configured-cmake", "BUILD_TESTING": "ON"}
    (tmp_path / "CTestTestfile.cmake").touch()
    output = "src/CMakeFiles/HoroExample.dir/example.cpp.obj"

    @contextmanager
    def lease(_checkout, *, blocking):
        nonlocal leased
        assert blocking and not leased
        leased = True
        try:
            yield
        finally:
            leased = False

    def resolve(directory, cache, paths, plan, *, compile_only, snapshot_manifest=None):
        assert leased and snapshot_manifest is None
        assert compile_only == (action == "--compile-only")
        assert directory == tmp_path.resolve()
        assert cache == cache_entries
        assert paths == [Path("src/example.cpp")]
        plan.compile_outputs = [output]
        plan.build_targets = ["HoroExample", "HoroExampleTests"]

    def build(args, **_):
        assert leased
        calls.append(args)
        return 0 if action == "--test" else 7

    def test(directory, _cache, plan, *_args, **_options):
        assert leased and directory == tmp_path.resolve()
        calls.append(plan.build_targets)
        return 7

    monkeypatch.setattr(dev, "heavy_build_lock", lease)
    monkeypatch.setattr(dev, "_configured_build_cache", lambda _: cache_entries)
    monkeypatch.setattr(dev, "_configured_ninja", lambda *_args, **_options: Path("ninja"))
    monkeypatch.setattr(dev, "_resolve_configured_impact", resolve)
    monkeypatch.setattr(dev, "execute_subprocess", build)
    monkeypatch.setattr(dev, "_run_impact_tests", test)
    assert dev.main(["impact", "-B", str(tmp_path), "--source", "src/example.cpp", action, "-j", "4"]) == 7
    if action == "--compile-only":
        assert calls == [["ninja", "-j", "4", "--", output]]
        assert "Building 1 compile outputs" in capsys.readouterr().out
    else:
        expected = [["configured-cmake", "--build", str(tmp_path.resolve()), "--parallel", "4",
                     "--target", "HoroExample", "HoroExampleTests"]]
        if action == "--test":
            expected.append(["HoroExample", "HoroExampleTests"])
        assert calls == expected
        assert "Building affected targets: HoroExample, HoroExampleTests" in capsys.readouterr().out


def test_impact_module_configures_once_under_the_lease_and_keeps_stdout_json(monkeypatch, tmp_path, capsys):
    directory = tmp_path / "build" / "modules" / "host-protocols"
    leased = False
    configured = []

    @contextmanager
    def lease(checkout, *, blocking):
        nonlocal leased
        assert checkout == tmp_path and not blocking
        leased = True
        try:
            yield
        finally:
            leased = False

    def configure(command, **_kwargs):
        assert leased
        configured.append(command)
        directory.mkdir(parents=True)
        _write_module_ninja_cache(directory, source=tmp_path)
        ninja = directory / "ninja"
        ninja.touch()
        with (directory / "CMakeCache.txt").open("a", encoding="utf-8") as cache:
            cache.write(f"CMAKE_MAKE_PROGRAM:FILEPATH={ninja}\n")
        return subprocess.CompletedProcess(command, 0, stdout="configuration output\n")

    def resolve(build_directory, cache, paths, plan, *, compile_only, snapshot_manifest=None):
        assert leased and snapshot_manifest is None
        assert build_directory == directory
        assert cache["BUILD_TESTING"] == "ON"
        assert paths == [Path("src/example.cpp")]
        plan.build_targets = ["HoroExampleTests"]

    monkeypatch.setattr(dev, "REPOSITORY_ROOT", tmp_path)
    monkeypatch.setattr(dev, "heavy_build_lock", lease)
    monkeypatch.setattr(dev.subprocess, "run", configure)
    monkeypatch.setattr(dev, "_resolve_configured_impact", resolve)
    args = ["impact", "--module", "host-protocols", "--source", "src/example.cpp"]
    assert dev.main(args) == 0
    output = capsys.readouterr()
    assert json.loads(output.out)["build_targets"] == ["HoroExampleTests"]
    assert output.err == "configuration output\n"
    assert dev.main(args) == 0
    assert capsys.readouterr().err == ""
    assert configured == [dev.configure_command(directory, testing=True, isolated_profile="HORO_HOST_PROTOCOLS_ONLY")]


def test_impact_module_rejects_an_existing_build_for_a_different_profile(monkeypatch, tmp_path, capsys):
    _write_module_ninja_cache(tmp_path)
    monkeypatch.setattr(dev, "heavy_build_lock", lambda _, **_options: nullcontext())
    assert dev.main(["impact", "--module", "editor-widgets", "-B", str(tmp_path),
                     "--source", "src/example.cpp"]) == 2
    assert "not configured for editor-widgets" in capsys.readouterr().err


@pytest.fixture
def impact_module_checkout(monkeypatch, tmp_path):
    ninja = shutil.which("ninja")
    if not ninja:
        pytest.skip("Ninja is required for configured module routing")

    monkeypatch.setattr(dev, "REPOSITORY_ROOT", tmp_path)
    monkeypatch.setattr(dev, "heavy_build_lock", lambda _, **_options: nullcontext())
    source_dir = tmp_path / "src with spaces"
    source_dir.mkdir()
    shared, viewport, host, missing = (source_dir / name for name in ("shared.cpp", "viewport.cpp", "host.cpp", "missing.cpp"))
    for source in (shared, viewport, host, missing):
        source.touch()

    for module, units in (("host-protocols", (shared, host)), ("editor-viewport", (shared, viewport))):
        directory = tmp_path / "build/modules" / module
        directory.mkdir(parents=True)
        _write_module_ninja_cache(directory, source=tmp_path)
        flag, target = dev._MODULE_BUILDS[module]
        cache = directory / "CMakeCache.txt"
        contents = cache.read_text(encoding="utf-8").replace("HORO_HOST_PROTOCOLS_ONLY:BOOL=ON", f"{flag}:BOOL=ON")
        cache.write_text(f"{contents}CMAKE_MAKE_PROGRAM:FILEPATH={Path(ninja).resolve()}\n", encoding="utf-8")
        outputs = []
        rules = ["rule CXX_COMPILER__Fixture_Debug", "  command = unused", "  deps = gcc", "build build.ninja: phony"]
        for unit in units:
            output = f"src/CMakeFiles/{target}.dir/{unit.name}.obj"
            outputs.append(output)
            escaped = unit.as_posix().replace("$", "$$").replace(" ", "$ ").replace(":", "$:")
            rules.append(f"build {output}: CXX_COMPILER__Fixture_Debug {escaped}")
        rules.append(f"build all: phony {' '.join(outputs)}")
        rules.append(f"build {target}: phony {' '.join(outputs)}")
        (directory / "build.ninja").write_text("\n".join(rules) + "\n", encoding="utf-8")
    return shared, viewport, host, missing


@pytest.fixture
def impact_product_graph(impact_module_checkout, tmp_path):
    _, viewport, _, _ = impact_module_checkout
    native = viewport.with_name("product.cpp")
    native.touch()
    directory = tmp_path / "build/product"
    directory.mkdir()
    _write_module_ninja_cache(directory, source=tmp_path)
    cache = directory / "CMakeCache.txt"
    contents = cache.read_text(encoding="utf-8").replace("HORO_HOST_PROTOCOLS_ONLY:BOOL=ON\n", "")
    ninja = shutil.which("ninja")
    assert ninja is not None
    cache.write_text(f"{contents}CMAKE_MAKE_PROGRAM:FILEPATH={Path(ninja).resolve()}\n", encoding="utf-8")
    rules = ["rule CXX_COMPILER__Fixture_Debug", "  command = unused", "build build.ninja: phony"]
    outputs = []
    for source, target in ((native, "HoroProductRuntime"), (viewport, "HoroProductEditor")):
        output = f"src/CMakeFiles/{target}.dir/{source.name}.obj"
        outputs.append(output)
        escaped = source.as_posix().replace("$", "$$").replace(" ", "$ ").replace(":", "$:")
        rules.append(f"build {output}: CXX_COMPILER__Fixture_Debug {escaped}")
        rules.append(f"build {target}: phony {output}")
    rules.append(f"build all: phony {' '.join(outputs)}")
    (directory / "build.ninja").write_text("\n".join(rules) + "\n", encoding="utf-8")
    return directory, native


@pytest.fixture
def busy_impact_checkout(impact_module_checkout, monkeypatch, tmp_path):
    lock_file = tmp_path / "heavy-build.lock"

    def lease(_checkout, *, blocking=True):
        assert not blocking
        return dev._FileLock(lock_file, blocking=blocking)

    def unexpected_write(*_args, **_options):
        pytest.fail("a busy report attempted to configure or build")

    monkeypatch.setattr(dev, "heavy_build_lock", lease)
    monkeypatch.setattr(dev, "_configure_impact_module", unexpected_write)
    monkeypatch.setattr(dev, "_refresh_impact_ninja", unexpected_write)
    monkeypatch.setattr(dev, "_ninja_objects_are_current", unexpected_write)
    monkeypatch.setattr(dev, "execute_subprocess", unexpected_write)
    for directory in (tmp_path / "build/modules").iterdir():
        inventory = directory / "target-includes/forwarded-headers.txt"
        inventory.parent.mkdir()
        inventory.touch()
    with dev._FileLock(lock_file):
        yield impact_module_checkout


def test_impact_busy_report_reads_existing_graph_with_comparison_and_leaves_build_files_intact(
    busy_impact_checkout, tmp_path, capsys,
):
    _, viewport, _, _ = busy_impact_checkout
    builds = tmp_path / "build/modules"
    # Ninja may truncate this live log if a tool opens it directly.
    (builds / "editor-viewport/.ninja_deps").write_bytes(b"# ninjadeps\n" + struct.pack("=II", 4, 12) + b"partial")

    def build_files():
        return {path: (path.stat().st_mtime_ns, path.read_bytes()) for path in builds.rglob("*") if path.is_file()}

    before = build_files()
    args = ["impact", "--module", "auto", "--source", str(viewport.relative_to(tmp_path))]
    assert dev.main([*args, "--compile-graph", "--compare-target", "all"]) == 0
    captured = capsys.readouterr()
    report = json.loads(captured.out)
    assert report["scope"] == "focused"
    assert report["module"] == "editor-viewport"
    assert report["graph_source"] == "configured-snapshot"
    assert report["compile_graph"]["selected_objects"] == 1
    assert report["comparison"] == {"reference_target": "all", "reference_objects": 2, "affected_objects": 2,
                                    "shared_objects": 2, "reference_only_objects": 0, "affected_only_objects": 0}
    assert "Build lease is busy. Reading a configured graph snapshot." in captured.err
    assert build_files() == before


@pytest.mark.parametrize(("module", "file"), [
    ("host-protocols", "build.ninja"),
    ("host-protocols", "CMakeFiles/rules.ninja"),
    ("host-protocols", "CMakeCache.txt"),
    ("host-protocols", "target-includes/forwarded-headers.txt"),
    ("editor-dock", "CMakeCache.txt"),
])
def test_impact_busy_report_rejects_changes_to_unselected_candidates(
    busy_impact_checkout, monkeypatch, tmp_path, capsys, module, file,
):
    _, viewport, _, _ = busy_impact_checkout
    changing_file = tmp_path / "build/modules" / module / file
    compile_graph = dev._impact_compile_graph

    def read_then_change(*args):
        report = compile_graph(*args)
        changing_file.parent.mkdir(parents=True, exist_ok=True)
        with changing_file.open("ab") as stream:
            stream.write(b"\n")
        return report

    monkeypatch.setattr(dev, "_impact_compile_graph", read_then_change)
    args = ["impact", "--module", "auto", "--source", str(viewport.relative_to(tmp_path)), "--compile-graph"]
    assert dev.main(args) == 2
    captured = capsys.readouterr()
    assert not captured.out
    assert f"{changing_file} changed while reading the configured graph snapshot" in captured.err


def test_impact_busy_report_declines_an_unconfigured_selected_module(busy_impact_checkout, tmp_path, capsys):
    _, viewport, _, _ = busy_impact_checkout
    absent_build = tmp_path / "unconfigured module"
    assert dev.main(["impact", "--module", "editor-viewport", "-B", str(absent_build),
                     "--source", str(viewport.relative_to(tmp_path)), "--compile-graph"]) == 2
    captured = capsys.readouterr()
    assert not captured.out
    assert "no configured Ninja graph snapshot" in captured.err
    assert not absent_build.exists()


@pytest.fixture
def busy_impact_header(busy_impact_checkout, tmp_path):
    shared, viewport, _, _ = busy_impact_checkout
    header = viewport.with_suffix(".hpp")
    header.touch()
    directory = tmp_path / "build/modules/editor-viewport"
    (directory / "target-includes/forwarded-headers.txt").write_text(header.relative_to(tmp_path).as_posix(), encoding="utf-8")
    target = dev._MODULE_BUILDS["editor-viewport"][1]
    objects = Path("src/CMakeFiles") / f"{target}.dir"
    (directory / objects).mkdir(parents=True)
    selected, other = [(objects / f"{source.name}.obj").as_posix() for source in (viewport, shared)]
    for output in (selected, other):
        (directory / output).touch()
    for filename in ("build.ninja", "CMakeFiles/rules.ninja"):
        os.utime(directory / filename, (100, 100))

    # Ninja dependency log version 4. Write two records without invoking a compiler.
    paths = (selected, header.as_posix(), other, shared.as_posix())
    data = bytearray(b"# ninjadeps\n" + struct.pack("=I", 4))
    for node, path in enumerate(paths):
        name = path.encode("utf-8")
        entry = name + b"\x00" * (-len(name) % 4) + struct.pack("=i", ~node)
        data.extend(struct.pack("=I", len(entry)) + entry)
    for output, dependency in ((0, 1), (2, 3)):
        entry = struct.pack("=iqi", output, (1 << 63) - 1, dependency)
        data.extend(struct.pack("=I", (1 << 31) | len(entry)) + entry)
    (directory / ".ninja_deps").write_bytes(data)
    args = ["impact", "--module", "auto", "--source", str(header.relative_to(tmp_path)), "--compile-graph"]
    return args, directory, selected


@pytest.mark.parametrize("state", ["stable", "older", "corrupt"])
def test_impact_busy_header_report_requires_unmodified_current_dependency_evidence(busy_impact_header, capsys, state):
    args, directory, selected = busy_impact_header
    log = directory / ".ninja_deps"
    if state == "older":
        mtime = (directory / selected).stat().st_mtime_ns + 1_000_000_000
        os.utime(directory / "CMakeFiles/rules.ninja", ns=(mtime, mtime))
    if state == "corrupt":
        with log.open("ab") as stream:
            stream.write(struct.pack("=I", 12) + b"partial")
    before = log.read_bytes()
    assert dev.main(args) == (0 if state == "stable" else 2)
    captured = capsys.readouterr()
    assert log.read_bytes() == before
    if state == "stable":
        report = json.loads(captured.out)
        assert report["graph_source"] == "configured-snapshot"
        assert report["compile_outputs"] == [selected]
    else:
        assert not captured.out
        assert ("compiler record predates the configured Ninja graph" if state == "older"
                else "Ninja changed the private logs") in captured.err


@pytest.mark.parametrize("file", [".ninja_deps", ".ninja_log"])
def test_impact_busy_header_report_discards_a_snapshot_when_live_logs_change(
    busy_impact_header, monkeypatch, capsys, file,
):
    args, directory, _ = busy_impact_header
    read_graph = dev._impact_compile_graph

    def read_then_change(*args):
        report = read_graph(*args)
        with (directory / file).open("ab") as stream:
            stream.write(b"new record")
        return report

    monkeypatch.setattr(dev, "_impact_compile_graph", read_then_change)
    assert dev.main(args) == 2
    captured = capsys.readouterr()
    assert not captured.out
    assert f"{directory / file} changed while reading the configured graph snapshot" in captured.err


def test_impact_single_source_skips_graphs_without_its_filename(monkeypatch, tmp_path):
    parser = dev._impact_compile_inputs
    parsed = []

    def track_graph(graph):
        parsed.append(graph)
        return parser(graph)

    def compiler_graph(source):
        return f"""digraph ninja {{
"source" [label="{source}"]
"object" [label="src/CMakeFiles/HoroViewport.dir/{Path(source).name}.obj"]
"source" -> "object" [label=" CXX_COMPILER__Fixture_Debug"]
}}
"""

    monkeypatch.setattr(dev, "_impact_compile_inputs", track_graph)
    source = "src with spaces/Viewport.cpp"
    requested = os.path.normcase(tmp_path / source)
    absent = compiler_graph("src with spaces/Camera.cpp")
    collision = compiler_graph("other/Viewport.cpp")
    match = compiler_graph(source)

    assert dev._configured_module_source_owners(tmp_path, absent, [requested]) == {requested: set()}
    assert dev._configured_module_source_owners(tmp_path, collision, [requested]) == {requested: set()}
    assert dev._configured_module_source_owners(tmp_path, match, [requested]) == {requested: {"HoroViewport"}}
    assert parsed == [collision, match]


def test_impact_auto_routes_only_sources_inside_the_requested_target(impact_module_checkout, tmp_path, capsys):
    shared, viewport, host, _ = impact_module_checkout
    boundary = "HoroReview"
    modules = tmp_path / "build/modules"
    for module, unit in (("editor-viewport", viewport), ("host-protocols", shared)):
        owner = dev._MODULE_BUILDS[module][1]
        with (modules / module / "build.ninja").open("a", encoding="utf-8") as manifest:
            manifest.write(f"build {boundary}: phony src/CMakeFiles/{owner}.dir/{unit.name}.obj\n")

    args = ["impact", "--module", "auto", "--source", shared.relative_to(tmp_path).as_posix(), "--within-target", boundary]
    assert dev.main(args) == 0
    report = json.loads(capsys.readouterr().out)
    assert report["module"] == "host-protocols"
    assert len(report["compile_outputs"]) == 1
    assert report["compile_outputs"][0].endswith(f"/{shared.name}.obj")

    # A missing requested boundary excludes the whole profile, even when
    # another boundary already finds the source there.
    absent_from_host = "HoroViewportReview"
    with (modules / "editor-viewport" / "build.ninja").open("a", encoding="utf-8") as manifest:
        manifest.write(f"build {absent_from_host}: phony {boundary}\n")
    assert dev.main([*args, "--within-target", absent_from_host]) == 2
    assert "no configured module covers" in capsys.readouterr().err

    # A source outside the requested graph cannot fall back to another
    # source's configured test target.
    assert dev.main([*args, "--source", host.relative_to(tmp_path).as_posix()]) == 2
    assert "no configured module covers" in capsys.readouterr().err


@pytest.mark.parametrize(("jobs", "read_only", "workers"), [
    (1, False, 1), (2, False, 2), (4, False, 4), (1, True, 1), (4, True, 2),
])
def test_impact_auto_bounds_parallel_profile_checks(monkeypatch, tmp_path, jobs, read_only, workers):
    profiles = [(f"profile-{index}", tmp_path / f"profile-{index}", {}) for index in range(5)]
    first = profiles[0][1]
    snapshot = dev._ImpactSnapshot() if read_only else None
    receipt = dev._ImpactPublicHeaderInventory("cmake", b"receipt", b"valid\n")
    ninja = tmp_path / "ninja"
    caller_thread = get_ident()
    ready = Barrier(workers) if workers > 1 else None
    lock = Lock()
    checked = []
    refreshed = []
    pool_sizes = []
    executor = dev.ThreadPoolExecutor

    def profile_workers(*, max_workers):
        pool_sizes.append(max_workers)
        return executor(max_workers=max_workers)

    def wait_for_peer_checks(directory):
        if not read_only and directory == first:
            assert get_ident() == caller_thread
            return
        assert (get_ident() == caller_thread) == (workers == 1)
        with lock:
            checked.append(directory)
            waiting = len(checked) <= workers
        if ready and waiting:
            ready.wait(timeout=5)

    def refresh_graph(directory, cache):
        assert not read_only
        with lock:
            refreshed.append(directory)
        wait_for_peer_checks(directory)
        return ninja

    def current_inventory(directory, executable, cache, verified):
        assert not read_only
        assert executable == ninja
        if directory == first:
            assert refreshed == [first]
            assert verified is None
            return receipt
        assert verified is receipt
        return None

    def scan(graph):
        module, directory, executable = graph
        assert executable == ninja
        if read_only:
            wait_for_peer_checks(directory)
        return module, set(), {}

    monkeypatch.setattr(dev, "_configured_impact_module_profiles", lambda _: iter(profiles))
    monkeypatch.setattr(dev, "_configured_build_cache", lambda _: {})
    monkeypatch.setattr(dev, "_configured_ninja", lambda *_args, **_kwargs: ninja)
    monkeypatch.setattr(dev, "_current_impact_header_inventory", current_inventory)
    monkeypatch.setattr(dev, "_refresh_impact_ninja", refresh_graph)
    monkeypatch.setattr(dev, "ThreadPoolExecutor", profile_workers)

    assert [name for name, _, _ in dev._scan_impact_module_profiles(scan, snapshot, jobs)] == [
        name for name, _, _ in profiles
    ]
    assert set(checked) == {directory for _, directory, _ in (profiles if read_only else profiles[1:])}
    assert set(refreshed) == (set() if read_only else {directory for _, directory, _ in profiles})
    assert pool_sizes == ([workers] if workers > 1 else [])


@pytest.mark.skipif(not shutil.which("cmake") or not shutil.which("ninja"), reason="CMake and Ninja are required")
def test_impact_auto_reuses_current_inventory_and_refreshes_new_competitors(monkeypatch, tmp_path):
    source = tmp_path / "source tree"
    header = source / "include/Horo/Fixture/Shared.h"
    header.parent.mkdir(parents=True)
    header.write_text("#pragma once\n", encoding="utf-8")
    (source / "owners.cmake").write_text(
        "horo_configure_target_header_boundary(Shared PUBLIC_HEADERS Horo/Fixture/Shared.h)\n"
        "horo_verify_public_header_inventory()\n",
        encoding="utf-8",
    )
    primary, competitor = [name for name in dev._MODULE_BUILDS if name in {"editor-viewport", "host-protocols"}]
    primary_flag, _ = dev._MODULE_BUILDS[primary]
    competitor_flag, _ = dev._MODULE_BUILDS[competitor]
    competitor_input = source / "competing-scope.cmake"
    competitor_input.write_text("# No competing review target.\n", encoding="utf-8")
    boundaries = REPOSITORY_ROOT / "cmake/HoroTargetBoundaries.cmake"
    (source / "CMakeLists.txt").write_text(
        "cmake_minimum_required(VERSION 3.25)\n"
        "project(ImpactFreshness NONE)\n"
        "set(CMAKE_INSTALL_LIBDIR lib)\n"
        "set(HORO_ISOLATED_BUILD_MODULE TestProfile)\n"
        f'include("{boundaries.as_posix()}")\n'
        "add_library(Shared INTERFACE)\n"
        'set(registry "${PROJECT_SOURCE_DIR}/owners.cmake")\n'
        'horo_add_public_header_inventory_check("${registry}")\n'
        'include("${registry}")\n'
        "horo_write_forwarded_header_inventory()\n"
        f"if({primary_flag})\n"
        "    add_custom_target(HoroReview)\n"
        f"elseif({competitor_flag})\n"
        '    include("competing-scope.cmake")\n'
        "endif()\n",
        encoding="utf-8",
    )
    modules = source / "build/modules"
    for module in (primary, competitor, "xr-runtime"):
        flag, _ = dev._MODULE_BUILDS[module]
        subprocess.run(["cmake", "-S", str(source), "-B", str(modules / module), "-G", "Ninja", f"-D{flag}=ON"],
                       check=True, capture_output=True, text=True, timeout=30)

    monkeypatch.setattr(dev, "REPOSITORY_ROOT", source)
    refresh = dev._refresh_impact_ninja
    refreshed = []

    def record_refresh(directory, cache):
        refreshed.append(directory.name)
        return refresh(directory, cache)

    monkeypatch.setattr(dev, "_refresh_impact_ninja", record_refresh)

    def route():
        return dev._route_impact_modules([header.relative_to(source)], jobs=2, within_targets=("HoroReview",))[0]

    chosen = {primary: [header.relative_to(source)]}
    assert route() == chosen
    assert refreshed == [primary]

    refreshed.clear()
    (modules / competitor / "target-includes/public-header-inventory.cache").write_text("stale\n", encoding="utf-8")
    assert route() == chosen
    assert refreshed == [primary, competitor]

    refreshed.clear()
    competitor_input.write_text("add_custom_target(HoroReview)\n", encoding="utf-8")
    with pytest.raises(ValueError, match="multiple configured modules"):
        route()
    assert refreshed == [primary, competitor]

    competitor_input.write_text(
        'file(GLOB scopes CONFIGURE_DEPENDS "${PROJECT_SOURCE_DIR}/*.scope")\n'
        "if(scopes)\n"
        "    add_custom_target(HoroReview)\n"
        "endif()\n",
        encoding="utf-8",
    )
    assert route() == chosen
    refreshed.clear()
    (source / "competing.scope").touch()
    with pytest.raises(ValueError, match="multiple configured modules"):
        route()
    assert refreshed == [primary, competitor]

    refreshed.clear()
    header.with_name("Unowned.h").touch()
    with pytest.raises(ValueError, match="Unowned headers"):
        route()
    assert refreshed == [primary]


def test_impact_routes_a_source_group_from_configured_ninja_graphs(impact_module_checkout, monkeypatch, tmp_path, capsys):
    shared, viewport, host, missing = impact_module_checkout
    args = ["impact", "--module", "auto"]
    shared_arg = str(shared.relative_to(tmp_path))
    viewport_arg = str(viewport.relative_to(tmp_path))
    assert dev.main([*args, "--source", shared_arg, "--source", viewport_arg]) == 0
    output = capsys.readouterr()
    report = json.loads(output.out)
    assert report["scope"] == "focused"
    assert report["module"] == "editor-viewport"
    assert len(report["compile_outputs"]) == 2
    assert "Selected configured module: editor-viewport" in output.err

    mixed = [*args, "--source", viewport_arg, "--source", str(host.relative_to(tmp_path))]
    assert dev.main([*mixed, "--compile-graph"]) == 0
    multi = json.loads(capsys.readouterr().out)
    assert multi["scope"] == "focused"
    assert [plan["module"] for plan in multi["modules"]] == ["editor-viewport", "host-protocols"]
    assert [plan["compile_graph"]["selected_objects"] for plan in multi["modules"]] == [1, 1]

    assert dev.main([*args, "--source", shared_arg]) == 2
    assert "multiple configured modules cover the supplied sources: editor-viewport, host-protocols" in capsys.readouterr().err

    builds = []
    monkeypatch.setattr(dev, "_invoke_configured_build", lambda directory, *_: builds.append(directory.name) or 0)
    assert dev.main([*mixed, "--build"]) == 0
    assert builds == ["editor-viewport", "host-protocols"]
    builds.clear()
    assert dev.main([*mixed, "--source", str(missing.relative_to(tmp_path)), "--build"]) == 2
    assert "no configured module covers" in capsys.readouterr().err
    assert builds == []

    resolve = dev._resolve_configured_impact

    def stale_second(directory, cache, paths, plan, *, compile_only, snapshot_manifest=None):
        if directory.name == "host-protocols":
            plan.reasons.append("owner disappeared during graph refresh")
        else:
            resolve(directory, cache, paths, plan, compile_only=compile_only)

    monkeypatch.setattr(dev, "_resolve_configured_impact", stale_second)
    assert dev.main([*mixed, "--build"]) == 2
    assert "owner disappeared during graph refresh" in capsys.readouterr().err
    assert builds == []


@pytest.mark.parametrize("action", ["--build", "--compile-only", "--test"])
def test_impact_auto_uses_the_product_graph_for_sources_without_an_isolated_owner(
    impact_module_checkout, impact_product_graph, monkeypatch, tmp_path, capsys, action,
):
    _, viewport, _, _ = impact_module_checkout
    product, native = impact_product_graph
    module = "editor-viewport"
    module_dir = tmp_path / "build/modules" / module
    module_target = dev._MODULE_BUILDS[module][1]
    viewport_path, native_path = (path.relative_to(tmp_path).as_posix() for path in (viewport, native))
    note = Path("docs/architecture/changed.md")
    monkeypatch.setattr(dev, "_impact_git_paths", lambda _base: [Path(viewport_path), Path(native_path), note])
    args = ["impact", "--module", "auto", "-B", str(product), "--base", "origin/main"]

    assert dev.main([*args, "--compile-graph"]) == 0
    report = json.loads(capsys.readouterr().out)
    assert report["scope"] == "focused"
    assert report["files"] == [viewport_path, native_path, note.as_posix()]
    assert report["documentation"] == [note.as_posix()]
    module_plan, product_plan = report["modules"]
    assert module_plan["module"] == module
    assert product_plan["module"] is None
    calls = []
    for plan, directory, source, target in (
        (module_plan, module_dir, viewport_path, module_target),
        (product_plan, product, native_path, "HoroProductRuntime"),
    ):
        assert Path(plan["build_directory"]) == directory
        assert plan["files"] == [source]
        assert plan["owners"] == {source: [target]}
        output = f"src/CMakeFiles/{target}.dir/{Path(source).name}.obj"
        assert plan["compile_outputs"] == [output]
        assert plan["compile_graph"]["selected_objects"] == 1
        assert plan["build_targets"] == [target]
        calls.append((directory, [output if action == "--compile-only" else target], 3))

    handled = []

    def execute(directory, _tool, targets, jobs):
        handled.append((directory, targets, jobs))
        return 0

    tested = []

    def run_tests(directory, _cache, plan, _fallback_label, **_options):
        tested.append((directory, plan.build_targets))
        return 0

    monkeypatch.setattr(dev, "_compile_ninja_outputs" if action == "--compile-only" else "_invoke_configured_build", execute)
    monkeypatch.setattr(dev, "_run_impact_tests", run_tests)
    assert dev.main([*args, action, "-j", "3"]) == 0
    assert handled == calls
    assert tested == ([(directory, targets) for directory, targets, _ in calls] if action == "--test" else [])


def test_impact_dirty_routes_local_edits_to_named_module_and_mixed_graphs(
    impact_module_checkout, impact_product_graph, impact_git, monkeypatch, tmp_path, capsys,
):
    _, viewport, _, missing = impact_module_checkout
    product, native = impact_product_graph
    module = "editor-viewport"
    git = impact_git
    git("add", ".")
    git("commit", "-qm", "base")
    git("update-ref", "refs/remotes/origin/main", "HEAD")
    missing.write_text("committed outside the configured profile\n", encoding="utf-8")
    git("commit", "-qam", "branch changes")

    explicit = ["impact", "--dirty", "--module", module, "--compile-graph"]
    assert dev.main(explicit) == 0
    assert json.loads(capsys.readouterr().out)["files"] == []

    viewport_path, native_path = (path.relative_to(tmp_path).as_posix() for path in (viewport, native))
    viewport.write_text("local module edit\n", encoding="utf-8")
    git("add", viewport_path)
    assert dev.main(explicit) == 0
    report = json.loads(capsys.readouterr().out)
    assert report["scope"] == "focused"
    assert report["files"] == [viewport_path]
    assert report["compile_graph"]["selected_objects"] == 1

    native.write_text("local product edit\n", encoding="utf-8")
    mixed = ["impact", "--dirty", "--module", "auto", "-B", str(product)]
    assert dev.main([*mixed, "--compile-graph"]) == 0
    report = json.loads(capsys.readouterr().out)
    assert report["scope"] == "focused"
    assert report["files"] == sorted([viewport_path, native_path])
    assert [plan["module"] for plan in report["modules"]] == [module, None]
    assert [plan["compile_graph"]["selected_objects"] for plan in report["modules"]] == [1, 1]

    compiled = []
    monkeypatch.setattr(dev, "_compile_ninja_outputs", lambda directory, _ninja, outputs, _jobs: compiled.append(
        (directory, outputs)) or 0)
    assert dev.main([*mixed, "--compile-only"]) == 0
    assert compiled == [(Path(plan["build_directory"]), plan["compile_outputs"]) for plan in report["modules"]]


@pytest.mark.parametrize(("scenario", "diagnostic"), [
    ("deleted", "source is not a file in this checkout"),
    ("unowned", "no configured CMake compile target"),
    ("disabled", "automatic CMake regeneration is disabled"),
])
def test_impact_dirty_mixed_build_declines_unresolved_inputs(
    impact_module_checkout, impact_product_graph, impact_git, monkeypatch, capsys, scenario, diagnostic,
):
    _, viewport, _, missing = impact_module_checkout
    product, native = impact_product_graph
    impact_git("add", ".")
    impact_git("commit", "-qm", "fixture")
    viewport.write_text("local module edit\n", encoding="utf-8")
    native.write_text("local product edit\n", encoding="utf-8")
    if scenario == "deleted":
        missing.unlink()
    elif scenario == "unowned":
        missing.with_name("untracked.cpp").touch()
    else:
        with (product / "CMakeCache.txt").open("a", encoding="utf-8") as cache:
            cache.write("CMAKE_SUPPRESS_REGENERATION:BOOL=ON\n")
    monkeypatch.setattr(dev, "_invoke_configured_build", lambda *_: pytest.fail("unexpected build"))

    assert dev.main(["impact", "--dirty", "--module", "auto", "-B", str(product), "--build"]) == 2
    assert diagnostic in capsys.readouterr().err


@pytest.mark.parametrize(("source", "diagnostic"), [
    ("missing.cpp", "no configured CMake compile target"),
    ("CMakeLists.txt", "requires configured-profile validation"),
])
def test_impact_auto_product_rejects_unresolved_scope_before_building(
    impact_module_checkout, impact_product_graph, monkeypatch, tmp_path, capsys, source, diagnostic,
):
    _, viewport, _, missing = impact_module_checkout
    product, _ = impact_product_graph
    unknown = missing.relative_to(tmp_path).as_posix() if source == missing.name else source
    monkeypatch.setattr(dev, "_invoke_configured_build", lambda *_: pytest.fail("unexpected build"))
    args = ["impact", "--module", "auto", "-B", str(product), "--source", viewport.relative_to(tmp_path).as_posix(),
            "--source", unknown]
    assert dev.main([*args, "--build"]) == 2
    assert diagnostic in capsys.readouterr().err


def test_impact_auto_product_keeps_ambiguous_isolated_ownership_unresolved(
    impact_module_checkout, impact_product_graph, monkeypatch, tmp_path, capsys,
):
    shared, _, _, _ = impact_module_checkout
    product, native = impact_product_graph
    monkeypatch.setattr(dev, "_invoke_configured_build", lambda *_: pytest.fail("unexpected build"))
    args = ["impact", "--module", "auto", "-B", str(product), "--source", shared.relative_to(tmp_path).as_posix(),
            "--source", native.relative_to(tmp_path).as_posix()]
    assert dev.main([*args, "--build"]) == 2
    assert "multiple configured modules cover the supplied sources" in capsys.readouterr().err


def test_impact_auto_rejects_an_isolated_directory_as_the_product_graph(
    impact_module_checkout, monkeypatch, tmp_path, capsys,
):
    _, viewport, _, missing = impact_module_checkout
    module_dir = tmp_path / "build/modules/editor-viewport"
    monkeypatch.setattr(dev, "_invoke_configured_build", lambda *_: pytest.fail("unexpected build"))
    args = ["impact", "--module", "auto", "-B", str(module_dir), "--source", viewport.relative_to(tmp_path).as_posix(),
            "--source", missing.relative_to(tmp_path).as_posix()]
    assert dev.main([*args, "--build"]) == 2
    assert "is configured for an isolated module; choose a product build directory" in capsys.readouterr().err


def test_impact_auto_requires_product_test_configuration_before_building(
    impact_module_checkout, impact_product_graph, monkeypatch, tmp_path, capsys,
):
    _, viewport, _, _ = impact_module_checkout
    product, native = impact_product_graph
    (product / "CTestTestfile.cmake").unlink()
    monkeypatch.setattr(dev, "_invoke_configured_build", lambda *_: pytest.fail("unexpected build"))
    args = ["impact", "--module", "auto", "-B", str(product), "--source", viewport.relative_to(tmp_path).as_posix(),
            "--source", native.relative_to(tmp_path).as_posix()]
    assert dev.main([*args, "--test"]) == 2
    assert "impact --test requires a configured CTest directory with BUILD_TESTING enabled" in capsys.readouterr().err


def test_impact_dirty_snapshot_watches_the_mixed_report_build_directories(
    busy_impact_checkout, impact_product_graph, impact_git, monkeypatch, capsys,
):
    _, viewport, _, _ = busy_impact_checkout
    product, native = impact_product_graph
    impact_git("add", ".")
    impact_git("commit", "-qm", "fixture")
    viewport.write_text("local module edit\n", encoding="utf-8")
    native.write_text("local product edit\n", encoding="utf-8")
    args = ["impact", "--dirty", "--module", "auto", "-B", str(product), "--compile-graph"]
    assert dev.main(args) == 0
    report = json.loads(capsys.readouterr().out)
    assert report["graph_source"] == "configured-snapshot"
    assert [plan["module"] for plan in report["modules"]] == ["editor-viewport", None]
    compile_graph = dev._impact_compile_graph

    def read_then_change(directory, outputs):
        summary = compile_graph(directory, outputs)
        if directory == product:
            with (product / "build.ninja").open("a", encoding="utf-8") as manifest:
                manifest.write("\n")
        return summary

    monkeypatch.setattr(dev, "_impact_compile_graph", read_then_change)
    assert dev.main(args) == 2
    captured = capsys.readouterr()
    assert not captured.out
    assert f"{product / 'build.ninja'} changed while reading the configured graph snapshot" in captured.err


def test_impact_routes_a_git_diff_with_local_sources_and_architecture_notes(impact_module_checkout, monkeypatch, tmp_path, capsys):
    git_executable = shutil.which("git")
    if not git_executable:
        pytest.skip("Git is required for routing a PR diff")
    _, viewport, host, _ = impact_module_checkout

    def git(*args):
        return subprocess.check_output(
            [git_executable, "-c", "user.name=Fixture", "-c", "user.email=fixture@example.invalid",
             "-c", "commit.gpgsign=false", "-c", "core.hooksPath=", *args], cwd=tmp_path, text=True,
        ).strip()

    git("init", "-q")
    (tmp_path / ".gitignore").write_text("/build/\n", encoding="utf-8")
    git("add", ".")
    git("commit", "-qm", "Base revision")
    base = git("rev-parse", "HEAD")
    viewport.write_text("// Committed viewport change\n", encoding="utf-8")
    git("add", str(viewport))
    git("commit", "-qm", "Update viewport")
    host.write_text("// Local host change\n", encoding="utf-8")
    note = tmp_path / "docs/architecture/changed.md"
    note.parent.mkdir(parents=True)
    note.write_text("# Updated architecture\n", encoding="utf-8")

    args = ["impact", "--module", "auto", "--base"]
    assert dev.main([*args, base, "--compile-graph"]) == 0
    report = json.loads(capsys.readouterr().out)
    assert report["documentation"] == ["docs/architecture/changed.md"]
    assert {plan["module"]: plan["files"] for plan in report["modules"]} == {
        "editor-viewport": [viewport.relative_to(tmp_path).as_posix()],
        "host-protocols": [host.relative_to(tmp_path).as_posix()],
    }

    monkeypatch.setattr(dev, "_invoke_configured_build", lambda *_: pytest.fail("unexpected build"))
    header = viewport.with_suffix(".h")
    header.touch()
    assert dev.main([*args, base, "--build"]) == 2
    diagnostic = capsys.readouterr().err
    assert "no configured module stages src with spaces/viewport.h" in diagnostic
    header.unlink()

    host.write_text("", encoding="utf-8")
    assert dev.main([*args, "HEAD"]) == 0
    docs_only = json.loads(capsys.readouterr().out)
    assert docs_only == {"scope": "focused", "modules": [], "files": ["docs/architecture/changed.md"],
                         "documentation": ["docs/architecture/changed.md"]}
    assert dev.main([*args, "HEAD", "--build"]) == 0


def test_impact_prefers_the_primary_profile_for_identical_compile_owners(impact_module_checkout, monkeypatch, tmp_path, capsys):
    shared, viewport, _, _ = impact_module_checkout
    native_profile, consumer_profile = "host-protocols", "editor-viewport"
    owner = dev._MODULE_BUILDS[native_profile][1]
    consumer = dev._MODULE_BUILDS[consumer_profile][1]
    manifest = tmp_path / "build/modules" / consumer_profile / "build.ninja"
    manifest.write_text(manifest.read_text(encoding="utf-8").replace(
        f"{consumer}.dir/{shared.name}", f"{owner}.dir/{shared.name}"), encoding="utf-8")

    args = ["impact", "--module", "auto", "--source", str(shared.relative_to(tmp_path))]
    assert dev.main([*args, "--compile-graph"]) == 0
    report = json.loads(capsys.readouterr().out)
    assert report["module"] == native_profile
    assert report["owners"] == {shared.relative_to(tmp_path).as_posix(): [owner]}

    assert dev.main([*args, "--source", str(viewport.relative_to(tmp_path)), "--compile-graph"]) == 0
    report = json.loads(capsys.readouterr().out)
    assert [plan["module"] for plan in report["modules"]] == [native_profile, consumer_profile]

    resolve = dev._resolve_configured_impact

    def owner_changed_after_regeneration(directory, cache, paths, plan, *, compile_only, snapshot_manifest=None):
        resolve(directory, cache, paths, plan, compile_only=compile_only)
        plan.owners[shared.relative_to(tmp_path).as_posix()] = ["NewOwner"]

    monkeypatch.setattr(dev, "_resolve_configured_impact", owner_changed_after_regeneration)
    monkeypatch.setattr(dev, "_invoke_configured_build", lambda *_: pytest.fail("unexpected build"))
    assert dev.main([*args, "--build"]) == 2
    assert "compiler ownership changed for src with spaces/shared.cpp during graph refresh" in capsys.readouterr().err

    monkeypatch.setitem(dev._MODULE_IMPACT_OWNERS, consumer_profile, frozenset({owner, consumer}))
    assert dev.main([*args, "--build"]) == 2
    assert "multiple configured modules cover the supplied sources: editor-viewport, host-protocols" in capsys.readouterr().err


@pytest.mark.parametrize("previous_membership", ["equivalent", "absent"])
def test_impact_refreshes_competing_profiles_before_using_primary_ownership(
    impact_module_checkout, monkeypatch, tmp_path, capsys, previous_membership,
):
    shared, _, _, _ = impact_module_checkout
    primary = dev._MODULE_BUILDS["host-protocols"][1]
    consumer = dev._MODULE_BUILDS["editor-viewport"][1]
    competing = tmp_path / "build/modules/editor-viewport/build.ninja"
    current_graph = competing.read_text(encoding="utf-8")
    if previous_membership == "equivalent":
        previous_graph = current_graph.replace(f"{consumer}.dir/{shared.name}", f"{primary}.dir/{shared.name}")
    else:
        previous = shared.with_name("previous.cpp")
        previous.touch()
        previous_graph = current_graph.replace(shared.name, previous.name)
    competing.write_text(previous_graph, encoding="utf-8")

    caller_thread = get_ident()
    refresh = dev._refresh_impact_ninja

    def regenerate(directory, cache):
        assert get_ident() == caller_thread
        if directory == competing.parent:
            competing.write_text(current_graph, encoding="utf-8")
        return refresh(directory, cache)

    monkeypatch.setattr(dev, "_refresh_impact_ninja", regenerate)
    monkeypatch.setattr(dev, "_invoke_configured_build", lambda *_: pytest.fail("unexpected build"))
    assert dev.main(["impact", "--module", "auto", "--source", str(shared.relative_to(tmp_path)), "--build"]) == 2
    assert "multiple configured modules cover the supplied sources: editor-viewport, host-protocols" in capsys.readouterr().err


def test_impact_routes_a_staged_header_with_complete_compiler_records(impact_module_checkout, monkeypatch, tmp_path, capsys):
    shared, viewport, host, _ = impact_module_checkout
    header = viewport.with_suffix(".hpp")
    header.touch()
    directory = tmp_path / "build/modules/editor-viewport"
    inventory = directory / "target-includes/forwarded-headers.txt"
    inventory.parent.mkdir()
    header_input = header.relative_to(tmp_path).as_posix()
    inventory.write_text(header_input + "\n", encoding="utf-8")
    target = dev._MODULE_BUILDS["editor-viewport"][1]
    owner = f"src/CMakeFiles/{target}.dir"
    objects = directory / owner
    objects.mkdir(parents=True)
    viewport_object = f"{owner}/{viewport.name}.obj"
    shared_object = f"{owner}/{shared.name}.obj"
    for path in (viewport_object, shared_object):
        (directory / path).touch()

    records = [
        f"{viewport_object}: #deps 1, deps mtime 10 (VALID)\n", f"    {header.as_posix()}\n",
        f"{shared_object}: #deps 1, deps mtime 10 (VALID)\n", f"    {shared.as_posix()}\n",
    ]
    monkeypatch.setattr(dev, "_ninja_dependency_lines", lambda *_: iter(records))
    args = ["impact", "--module", "auto", "--source", header_input]
    assert dev.main([*args, "--compile-graph"]) == 0
    report = json.loads(capsys.readouterr().out)
    assert report["module"] == "editor-viewport"
    assert report["compile_outputs"] == [viewport_object]
    assert report["build_targets"] == [target]

    assert dev.main([*args, "--source", str(host.relative_to(tmp_path)), "--compile-graph"]) == 0
    report = json.loads(capsys.readouterr().out)
    assert [plan["module"] for plan in report["modules"]] == ["editor-viewport", "host-protocols"]

    monkeypatch.setattr(dev, "_invoke_configured_build", lambda *_: pytest.fail("unexpected build"))
    del records[2:]
    assert dev.main([*args, "--build"]) == 2
    assert "valid compiler dependency records are missing" in capsys.readouterr().err

    host_inventory = tmp_path / "build/modules/host-protocols/target-includes" / inventory.name
    host_inventory.parent.mkdir()
    host_inventory.write_text(header_input + "\n", encoding="utf-8")
    assert dev.main([*args, "--build"]) == 2
    assert "multiple configured modules cover the supplied sources: editor-viewport, host-protocols" in capsys.readouterr().err


def test_impact_auto_uses_the_requested_graph_for_shared_header_execution(
    impact_module_checkout, monkeypatch, tmp_path, capsys,
):
    _, viewport, _, _ = impact_module_checkout
    header = viewport.with_suffix(".hpp")
    header.touch()
    header_input = header.relative_to(tmp_path).as_posix()
    modules = tmp_path / "build/modules"
    for module in ("editor-viewport", "host-protocols"):
        inventory = modules / module / dev._FORWARDED_HEADER_INVENTORY
        inventory.parent.mkdir()
        inventory.write_text(header_input + "\n", encoding="utf-8")

    directory = modules / "editor-viewport"
    owner = dev._MODULE_BUILDS["editor-viewport"][1]
    selected = f"src/CMakeFiles/{owner}.dir/{viewport.name}.obj"
    scope = "HoroViewportHeaderReview"
    with (directory / "build.ninja").open("a", encoding="utf-8") as manifest:
        manifest.write(f"build {scope}: phony {selected}\n")
    (directory / selected).parent.mkdir(parents=True)
    (directory / selected).touch()
    records = [f"{selected}: #deps 1, deps mtime 10 (VALID)\n", f"    {header.as_posix()}\n"]

    def dependencies(build_directory, _ninja, targets, _manifest):
        assert build_directory == directory
        assert targets == [selected]
        return iter(records)

    compiled = []
    monkeypatch.setattr(dev, "_ninja_dependency_lines", dependencies)
    monkeypatch.setattr(dev, "_compile_ninja_outputs",
                        lambda build_directory, _ninja, outputs, _jobs: compiled.append((build_directory, outputs)) or 0)
    args = ["impact", "--module", "auto", "--source", header_input, "--compile-only"]
    assert dev.main(args) == 2
    assert "multiple configured modules" in capsys.readouterr().err
    assert dev.main([*args, "--within-target", scope]) == 0
    assert "Selected configured module: editor-viewport" in capsys.readouterr().err
    assert compiled == [(directory, [selected])]

    records.clear()
    assert dev.main([*args, "--within-target", scope]) == 2
    assert "valid compiler dependency records are missing" in capsys.readouterr().err
    assert compiled == [(directory, [selected])]

    host = modules / "host-protocols"
    host_target = dev._MODULE_BUILDS["host-protocols"][1]
    refresh = dev._refresh_impact_ninja

    def add_competing_boundary_on_refresh(build_directory, cache):
        if build_directory == host:
            with (host / "build.ninja").open("a", encoding="utf-8") as manifest:
                manifest.write(f"build {scope}: phony {host_target}\n")
        return refresh(build_directory, cache)

    monkeypatch.setattr(dev, "_refresh_impact_ninja", add_competing_boundary_on_refresh)
    assert dev.main([*args, "--within-target", scope]) == 2
    assert "multiple configured modules cover the supplied sources: editor-viewport, host-protocols" in capsys.readouterr().err
    assert compiled == [(directory, [selected])]


def test_impact_busy_auto_routes_a_shared_header_within_a_unique_boundary(busy_impact_header, tmp_path, capsys):
    args, directory, selected = busy_impact_header
    header = args[args.index("--source") + 1]
    host_inventory = tmp_path / "build/modules/host-protocols" / dev._FORWARDED_HEADER_INVENTORY
    host_inventory.write_text(header + "\n", encoding="utf-8")
    scope = "HoroViewportHeaderReview"
    with (directory / "build.ninja").open("a", encoding="utf-8") as manifest:
        manifest.write(f"build {scope}: phony {selected}\n")

    assert dev.main([*args, "--within-target", scope]) == 0
    report = json.loads(capsys.readouterr().out)
    assert report["graph_source"] == "configured-snapshot"
    assert report["module"] == "editor-viewport"
    assert report["within_target"] == scope
    assert report["compile_outputs"] == [selected]


def test_impact_auto_shared_header_uses_only_an_explicit_product_with_all_boundaries(
    impact_module_checkout, impact_product_graph, monkeypatch, tmp_path, capsys,
):
    _, viewport, _, _ = impact_module_checkout
    header = viewport.with_suffix(".hpp")
    header.touch()
    header_input = header.relative_to(tmp_path).as_posix()
    for module in ("editor-viewport", "host-protocols"):
        inventory = tmp_path / "build/modules" / module / dev._FORWARDED_HEADER_INVENTORY
        inventory.parent.mkdir()
        inventory.write_text(header_input + "\n", encoding="utf-8")

    product, native = impact_product_graph
    scope = "HoroProductRuntime"
    selected = f"src/CMakeFiles/{scope}.dir/{native.name}.obj"
    (product / selected).parent.mkdir(parents=True)
    (product / selected).touch()

    def dependencies(directory, _ninja, targets, _manifest):
        assert directory == product
        assert targets == [selected]
        return iter((f"{selected}: #deps 1, deps mtime 10 (VALID)\n", f"    {header.as_posix()}\n"))

    monkeypatch.setattr(dev, "_ninja_dependency_lines", dependencies)
    args = ["impact", "--module", "auto", "--source", header_input, "--within-target", scope]
    assert dev.main(args) == 2
    assert "with all requested targets (HoroProductRuntime)" in capsys.readouterr().err
    assert dev.main([*args, "-B", str(product), "--compile-graph"]) == 0
    report = json.loads(capsys.readouterr().out)
    assert report["module"] is None
    assert report["build_directory"] == str(product)
    assert report["within_target"] == scope
    assert report["compile_outputs"] == [selected]

    assert dev.main([*args, "-B", str(product), "--within-target", "HoroAbsentTarget"]) == 2
    assert "configured product graph lacks requested targets (HoroAbsentTarget)" in capsys.readouterr().err


def test_impact_auto_module_rejects_build_configuration_inputs(capsys):
    with pytest.raises(SystemExit) as error:
        dev.main(["impact", "--module", "auto", "--source", "CMakeLists.txt"])
    assert error.value.code == 2
    assert "requires C, C++, Objective-C or header --source inputs" in capsys.readouterr().err


def test_impact_auto_disallows_a_fallback_target_with_an_explicit_boundary(capsys):
    with pytest.raises(SystemExit) as error:
        dev.main(["impact", "--module", "auto", "--source", "shared.h", "--within-target", "HoroReview",
                  "--fallback-target", "HoroReview", "--build"])
    assert error.value.code == 2
    assert "cannot combine with --fallback-target" in capsys.readouterr().err


def test_impact_build_requires_explicit_fallback_for_unknown_scope(monkeypatch, tmp_path, capsys):
    calls = []
    monkeypatch.setattr(dev, "heavy_build_lock", lambda _, **_options: nullcontext())
    monkeypatch.setattr(dev, "_configured_build_cache", lambda _: {})
    monkeypatch.setattr(dev, "execute_subprocess", lambda args: calls.append(args) or 0)
    args = ["impact", "-B", str(tmp_path), "--source", "CMakeLists.txt", "--build"]
    assert dev.main(args) == 2
    assert not calls
    assert "supply --fallback-target" in capsys.readouterr().err
    assert dev.main([*args, "--fallback-target", "HoroCiWindowsChecks"]) == 0
    assert calls == [["cmake", "--build", str(tmp_path.resolve()), "--parallel", "2",
                      "--target", "HoroCiWindowsChecks"]]
    assert '"scope": "full-profile"' in capsys.readouterr().err


def test_impact_build_skips_empty_diffs(monkeypatch, tmp_path):
    monkeypatch.setattr(dev, "_impact_git_paths", lambda _: [])
    monkeypatch.setattr(dev, "execute_subprocess", lambda _: pytest.fail("unexpected build"))
    assert dev.main(["impact", "-B", str(tmp_path), "--build"]) == 0


def test_impact_reports_architecture_docs_without_widening_source_scope(monkeypatch, tmp_path, capsys):
    source = Path("src/example.cpp")
    docs = [Path("docs/architecture/delivery/build-system.md"), Path("docs/adr/example.md")]
    monkeypatch.setattr(dev, "heavy_build_lock", lambda _, **_options: nullcontext())
    monkeypatch.setattr(dev, "_impact_git_paths", lambda _: [source, *docs])
    monkeypatch.setattr(dev, "_configured_build_cache", lambda _: {})

    def resolve(_directory, _cache, paths, plan, *, compile_only, snapshot_manifest=None):
        assert paths == [source]
        plan.build_targets = ["HoroExample"]

    monkeypatch.setattr(dev, "_resolve_configured_impact", resolve)
    assert dev.main(["impact", "-B", str(tmp_path)]) == 0
    report = json.loads(capsys.readouterr().out)
    assert report["files"] == [path.as_posix() for path in [source, *docs]]
    assert report["documentation"] == sorted(path.as_posix() for path in docs)
    assert report["build_targets"] == ["HoroExample"]
    assert report["scope"] == "focused"

    monkeypatch.setattr(dev, "_impact_git_paths", lambda _: [source, *docs, Path("docs/licenses/notice.txt")])
    assert dev.main(["impact", "-B", str(tmp_path)]) == 0
    report = json.loads(capsys.readouterr().out)
    assert report["scope"] == "full-profile"
    assert report["reasons"] == ["docs/licenses/notice.txt: requires configured-profile validation"]


def test_impact_compiles_diff_objects_without_traversing_link_consumers(monkeypatch, tmp_path):
    paths = [Path("src/one.cpp"), Path("src/two.cpp")]
    outputs = [f"src/CMakeFiles/HoroExample.dir/{path.name}.obj" for path in paths]
    executed = []
    monkeypatch.setattr(dev, "heavy_build_lock", lambda _, **_options: nullcontext())
    monkeypatch.setattr(dev, "_impact_git_paths", lambda base: paths if base == "pr-base" else pytest.fail(base))
    monkeypatch.setattr(dev, "_configured_build_cache", lambda _: {})
    monkeypatch.setattr(dev, "_configured_ninja", lambda *_args, **_kwargs: Path("ninja"))
    monkeypatch.setattr(dev.subprocess, "run", lambda *_args, **_kwargs: subprocess.CompletedProcess([], 0))
    monkeypatch.setattr(dev.subprocess, "check_output", lambda *_args, **_kwargs: pytest.fail("unexpected graph traversal"))
    monkeypatch.setattr(dev, "_checked_checkout_source", lambda path: tmp_path / path)
    monkeypatch.setattr(dev, "_query_ninja_compile_outputs", lambda _directory, _ninja, sources, _manifest: dict(zip(sources, ([p] for p in outputs))))
    monkeypatch.setattr(dev, "execute_subprocess", lambda args, *, cwd: executed.append((args, cwd)) or 0)
    assert dev.main(["impact", "-B", str(tmp_path), "--base", "pr-base", "--compile-only", "-j", "4"]) == 0
    assert executed == [(["ninja", "-j", "4", "--", *outputs], tmp_path.resolve())]


def test_impact_compile_only_declines_unresolved_scope_before_compiling(monkeypatch, tmp_path, capsys):
    monkeypatch.setattr(dev, "heavy_build_lock", lambda _, **_options: nullcontext())
    monkeypatch.setattr(dev, "execute_subprocess", lambda *_args, **_kwargs: pytest.fail("unexpected compiler invocation"))
    args = ["impact", "-B", str(tmp_path), "--source", "CMakeLists.txt", "--compile-only"]
    assert dev.main(args) == 2
    assert "exact compile scope is unresolved" in capsys.readouterr().err


def test_impact_compile_only_fallback_requests_objects_and_skips_link_target(monkeypatch, tmp_path, capsys):
    output = "src/CMakeFiles/HoroExample.dir/example.cpp.obj"
    commands = []
    monkeypatch.setattr(dev, "heavy_build_lock", lambda _, **_options: nullcontext())
    monkeypatch.setattr(dev, "_configured_build_cache", lambda _: {})
    monkeypatch.setattr(dev, "_configured_ninja", lambda *_args, **_kwargs: Path("ninja"))
    monkeypatch.setattr(dev.subprocess, "run", lambda *_args, **_kwargs: subprocess.CompletedProcess([], 0))

    def graph(command, **_kwargs):
        assert command == ["ninja", "-t", "graph", "HoroExample"]
        return f'digraph ninja {{\n"a" [label="{output}"]\n"b" [label="src/HoroExample.lib"]\n}}\n'

    monkeypatch.setattr(dev.subprocess, "check_output", graph)
    monkeypatch.setattr(dev, "execute_subprocess", lambda args, **_kwargs: commands.append(args) or 0)
    assert dev.main(["impact", "-B", str(tmp_path), "--source", "CMakeLists.txt", "--compile-only",
                     "--within-target", "HoroExample", "--fallback-target", "HoroExample", "-j", "3"]) == 0
    result = capsys.readouterr()
    assert json.loads(result.err)["scope"] == "full-profile"
    assert "Compiling fallback target HoroExample" in result.out
    assert commands == [["ninja", "-j", "3", "--", output]]


@pytest.mark.parametrize("recorded", [False, True])
def test_impact_scoped_fallback_skips_verified_unaffected_objects(
    configured_source_build, monkeypatch, capsys, recorded,
):
    checkout, build, ninja = configured_source_build
    header = checkout / "Shared.h"
    rules = build / "CMakeFiles/rules.ninja"
    rules.parent.mkdir()
    for path in (header, build / "build.ninja", rules):
        path.touch()
        os.utime(path, (100, 100))

    nodes = []
    records = []
    outputs = {}
    for name in ("consumer", "unverified", "unaffected"):
        source = checkout / f"{name}.cpp"
        source.touch()
        os.utime(source, (100, 100))
        outputs[name] = output = f"CMakeFiles/HoroExample.dir/{name}.cpp.obj"
        obj = build / output
        obj.parent.mkdir(exist_ok=True)
        obj.touch()
        os.utime(obj, (200, 200))
        nodes.extend([
            f'"source-{name}" [label="{source.as_posix()}"]',
            f'"{name}" [label="{output}"]',
            f'"source-{name}" -> "{name}" [label=" CXX_COMPILER__HoroExample_Debug"]',
        ])
        if name != "unverified" or recorded:
            dependency = {"consumer": header, "unverified": checkout / "Retired.h"}.get(name, source)
            records.extend([
                f"{output}: #deps 1, deps mtime 0 (VALID)\n",
                f"    {dependency.as_posix()}\n",
            ])

    monkeypatch.setattr(dev, "_refresh_impact_ninja", lambda *_: ninja)
    monkeypatch.setattr(dev.subprocess, "check_output", lambda *_args, **_kwargs: "\n".join(nodes))
    monkeypatch.setattr(dev, "_ninja_dependency_lines", lambda *_: iter(records))
    commands = []
    monkeypatch.setattr(dev, "execute_subprocess", lambda args, **_kwargs: commands.append(args) or 0)
    assert dev.main(["impact", "-B", str(build), "--source", header.name, "--compile-only",
                     "--within-target", "HoroExample", "--fallback-target", "HoroExample"]) == 0
    expected = [outputs["consumer"], outputs["unverified"]]
    assert json.loads(capsys.readouterr().err)["fallback_compile_outputs"] == expected
    assert commands == [[str(ninja), "-j", "2", "--", *expected]]


def test_impact_within_target_filters_other_owners_of_a_source(monkeypatch, tmp_path, capsys):
    shared = "src/CMakeFiles/HoroShared.dir/common.cpp.obj"
    other = "src/CMakeFiles/HoroOther.dir/common.cpp.obj"
    graph = f"""digraph ninja {{
"object" [label="{shared}"]
"test" [label="tests/HoroTest.exe"]
"object" -> "test" [label=" CXX_EXECUTABLE_LINKER__HoroTest_Debug"]
}}
"""
    monkeypatch.setattr(dev, "heavy_build_lock", lambda _, **_options: nullcontext())
    monkeypatch.setattr(dev, "_configured_build_cache", lambda _: {"CMAKE_BUILD_TYPE": "Debug"})
    monkeypatch.setattr(dev, "_configured_ninja", lambda *_args, **_kwargs: Path("ninja"))
    monkeypatch.setattr(dev.subprocess, "run", lambda *_args, **_kwargs: subprocess.CompletedProcess([], 0))

    def inspect_graph(args, **_kwargs):
        assert args == ["ninja", "-t", "graph", "HoroTest"]
        return graph

    monkeypatch.setattr(dev.subprocess, "check_output", inspect_graph)
    source = Path("src/common.cpp")
    monkeypatch.setattr(dev, "_checked_checkout_source", lambda path: tmp_path / path)
    monkeypatch.setattr(dev, "_query_ninja_compile_outputs", lambda *_args: {source: [other, shared]})
    args = ["impact", "-B", str(tmp_path), "--source", "src/common.cpp", "--within-target", "HoroTest"]
    assert dev.main(args) == 0
    report = json.loads(capsys.readouterr().out)
    assert report["within_target"] == "HoroTest"
    assert report["compile_outputs"] == [shared]
    assert report["build_targets"] == ["HoroShared", "HoroTest"]

    monkeypatch.setattr(dev, "_query_ninja_compile_outputs", lambda *_args: {source: [other]})
    monkeypatch.setattr(dev, "execute_subprocess", lambda *_args, **_kwargs: pytest.fail("unexpected build"))
    assert dev.main([*args, "--test"]) == 0
    assert "No changes affect HoroTest in this build." in capsys.readouterr().out


def test_impact_within_target_rejects_a_fallback_outside_the_boundary(tmp_path, capsys):
    with pytest.raises(SystemExit) as error:
        dev.main(["impact", "-B", str(tmp_path), "--within-target", "HoroTest",
                  "--build", "--fallback-target", "HoroOther"])
    assert error.value.code == 2
    assert "--fallback-target must match --within-target" in capsys.readouterr().err


def test_impact_unions_explicit_target_graphs_and_deduplicates_shared_objects(monkeypatch, tmp_path, capsys):
    shared = "src/CMakeFiles/HoroShared.dir/common.cpp.obj"
    graph = f"""digraph ninja {{
"object" [label="{shared}"]
"left" [label="tests/HoroLeft.exe"]
"right" [label="tests/HoroRight.exe"]
"object" -> "left" [label=" CXX_EXECUTABLE_LINKER__HoroLeft_Debug"]
"object" -> "right" [label=" CXX_EXECUTABLE_LINKER__HoroRight_Debug"]
}}
"""
    monkeypatch.setattr(dev, "heavy_build_lock", lambda _, **_options: nullcontext())
    monkeypatch.setattr(dev, "_configured_build_cache", lambda _: {"CMAKE_BUILD_TYPE": "Debug"})
    monkeypatch.setattr(dev, "_refresh_impact_ninja", lambda *_: Path("ninja"))

    def inspect_graph(args, **_kwargs):
        assert args == ["ninja", "-t", "graph", "HoroLeft", "HoroRight"]
        return graph

    def header_outputs(_directory, _ninja, _graph, headers, *, target_scoped, selected_sources, snapshot_manifest=None):
        assert target_scoped and not selected_sources
        return {headers[0]: {shared}, headers[1]: set()}

    monkeypatch.setattr(dev.subprocess, "check_output", inspect_graph)
    monkeypatch.setattr(dev, "_impact_header_outputs", header_outputs)
    args = ["impact", "-B", str(tmp_path), "--source", "Shared.h", "--source", "Unused.h",
            "--within-target", "HoroLeft", "--within-target", "HoroRight", "--within-target", "HoroLeft"]
    assert dev.main(args) == 0
    report = json.loads(capsys.readouterr().out)
    assert report["within_targets"] == ["HoroLeft", "HoroRight"]
    assert report["compile_outputs"] == [shared]
    assert report["owners"] == {"Shared.h": ["HoroShared"]}
    assert report["executable_consumers"] == ["HoroLeft", "HoroRight"]

    with pytest.raises(SystemExit) as error:
        dev.main([*args, "--build", "--fallback-target", "HoroLeft"])
    assert error.value.code == 2
    assert "--fallback-target requires a single --within-target boundary" in capsys.readouterr().err


@pytest.mark.skipif(os.name != "nt", reason="Windows CreateProcess argument limit")
def test_compile_ninja_outputs_splits_large_windows_argument_lists(monkeypatch, tmp_path):
    outputs = [f"src/CMakeFiles/Target.dir/{'path with spaces/' * 24}{index}.cpp.obj" for index in range(160)]
    commands = []
    monkeypatch.setattr(dev, "execute_subprocess", lambda args, **_kwargs: commands.append(args) or 0)
    assert dev._compile_ninja_outputs(tmp_path, Path("ninja"), outputs, 6) == 0
    assert len(commands) > 1
    assert all(len(subprocess.list2cmdline(args)) <= 30_000 for args in commands)
    assert [output for args in commands for output in args[4:]] == outputs


@pytest.mark.parametrize("test_preset", [None, "ci-windows-debug"])
def test_impact_test_builds_before_discovering_and_selects_exact_executable_cases(
    monkeypatch, tmp_path, capsys, test_preset,
):
    (tmp_path / "CTestTestfile.cmake").touch()
    matching = str(tmp_path / "tests" / "HoroActual.exe")
    unrelated = str(tmp_path / "other" / "HoroActual.exe")
    inventory = {
        "kind": "ctestInfo",
        "tests": [
            {"command": [unrelated], "name": "HoroActual::same filename in another directory"},
            {"command": [matching], "name": "DifferentSuitePrefix::same executable"},
            {"command": [matching], "name": "Explicit GUI",
             "properties": [{"name": "LABELS", "value": ["gui"]}]},
            {"command": [matching], "name": "Standalone exact command"},
        ],
    }
    calls = []
    preset_args = ["--preset", test_preset] if test_preset else []

    def resolve(_directory, _cache, _paths, plan, *, compile_only, snapshot_manifest=None):
        assert not compile_only
        plan.build_targets = ["HoroActual"]
        plan.executable_artifacts = ["tests/HoroActual.exe"]

    def discover(args, **options):
        assert calls == ["build"]
        assert args[3:3 + len(preset_args)] == preset_args
        discovery_output = args[3 + len(preset_args):-1]
        if test_preset:
            assert discovery_output[0] == "--output-junit"
            assert Path(discovery_output[1]).name == "discovery.xml"
        else:
            assert not discovery_output
        assert options["cwd"] == dev.REPOSITORY_ROOT
        assert args[-1] == "--show-only=json-v1"
        return json.dumps(inventory)

    def execute(args):
        if args[0] == "configured-ctest":
            assert args[3:-4] == preset_args
            assert Path(args[-1]).read_text(encoding="ascii").strip() == "0,0,0,2,4"
            calls.append("test")
        else:
            calls.append("build")
        return 0

    monkeypatch.setattr(dev, "heavy_build_lock", lambda _, **_options: nullcontext())
    monkeypatch.setattr(dev, "_configured_build_cache", lambda _: {"BUILD_TESTING": "ON", "CMAKE_CTEST_COMMAND": "configured-ctest"})
    monkeypatch.setattr(dev, "_resolve_configured_impact", resolve)
    monkeypatch.setattr(dev, "execute_subprocess", execute)
    monkeypatch.setattr(dev.subprocess, "check_output", discover)
    args = ["impact", "-B", str(tmp_path), "--source", "src/example.cpp", "--test"]
    if test_preset:
        args.extend(["--test-preset", test_preset])
    assert dev.main(args) == 0
    assert calls == ["build", "test"]
    assert "Running 2 affected CTest cases" in capsys.readouterr().out


def test_impact_test_requires_fallback_label_before_building(monkeypatch, tmp_path, capsys):
    (tmp_path / "CTestTestfile.cmake").touch()
    calls = []
    monkeypatch.setattr(dev, "heavy_build_lock", lambda _, **_options: nullcontext())
    monkeypatch.setattr(dev, "_configured_build_cache", lambda _: {"BUILD_TESTING": "ON"})
    monkeypatch.setattr(dev, "execute_subprocess", lambda args: calls.append(args) or 0)
    args = ["impact", "-B", str(tmp_path), "--source", "CMakeLists.txt", "--test",
            "--fallback-target", "HoroCiWindowsChecks"]
    assert dev.main(args) == 2
    assert not calls
    assert "requires --fallback-label" in capsys.readouterr().err
    assert dev.main([*args, "--fallback-label", "native"]) == 0
    assert calls[0][-2:] == ["--target", "HoroCiWindowsChecks"]
    assert calls[1][-4:] == ["-L", "^native$", "-LE", "^gui$"]
    calls.clear()
    assert dev.main([*args, "--test-preset", "ci-windows-debug"]) == 0
    assert calls[0][-2:] == ["--target", "HoroCiWindowsChecks"]
    assert calls[1][-4:] == ["--preset", "ci-windows-debug", "--output-on-failure", "--no-tests=error"]


def test_impact_test_fails_when_no_direct_test_matches(monkeypatch, tmp_path):
    monkeypatch.setattr(dev.subprocess, "check_output", lambda *_args, **_opts:
                        json.dumps({"kind": "ctestInfo", "tests": [{"command": [str(tmp_path / "wrong.exe")]}]}))
    monkeypatch.setattr(dev, "execute_subprocess", lambda _: pytest.fail("unexpected test invocation"))
    plan = dev.BuildImpactPlan([], executable_artifacts=["right.exe"])
    with pytest.raises(ValueError, match="no eligible CTest cases"):
        dev._run_impact_tests(tmp_path, {}, plan, None)


@pytest.mark.parametrize("excluded", [{"name": "LABELS", "value": ["gui"]}, {"name": "DISABLED", "value": True}])
def test_impact_requires_each_affected_executable_when_running_a_focused_ci_plan(monkeypatch, tmp_path, excluded):
    inventory = {"kind": "ctestInfo", "tests": [
        {"command": [str(tmp_path / "unit.exe")]},
        {"command": [str(tmp_path / "consumer.exe")], "properties": [excluded]},
    ]}
    monkeypatch.setattr(dev.subprocess, "check_output", lambda *_args, **_opts: json.dumps(inventory))
    monkeypatch.setattr(dev, "execute_subprocess", lambda _: pytest.fail("cannot execute a partially covered test plan"))
    plan = dev.BuildImpactPlan([], executable_artifacts=["unit.exe", "consumer.exe"])
    with pytest.raises(ValueError, match="no eligible CTest cases for affected executables: consumer.exe"):
        dev._run_impact_tests(tmp_path, {}, plan, None, test_preset="ci-windows-debug", require_all_executables=True)


def test_target_build_rejects_configuration_overrides(subprocess_calls: list[list[str]], tmp_path: Path) -> None:
    _write_configured_test_cache(tmp_path)
    with pytest.raises(SystemExit) as error:
        dev.main(["build", "-B", str(tmp_path), "--target", "HoroFoundation", "--type", "Release"])
    assert error.value.code == 2
    assert subprocess_calls == []


def test_target_test_builds_only_selected_targets_without_configuring(
    subprocess_calls: list[list[str]], tmp_path: Path, monkeypatch: pytest.MonkeyPatch
) -> None:
    directory = tmp_path / "warm build"
    directory.mkdir()
    _write_configured_test_cache(directory)
    cmake = tmp_path / "configured tools" / "cmake"
    ctest = cmake.with_name("ctest")
    with (directory / "CMakeCache.txt").open("a", encoding="utf-8") as cache:
        cache.write(f"CMAKE_COMMAND:INTERNAL={cmake}\nCMAKE_CTEST_COMMAND:INTERNAL={ctest}\n")
    monkeypatch.chdir(tmp_path)
    assert dev.main([
        "test", "-B", directory.name, "--target", "HoroMcpEditorTestTests", "--target", "HoroEditorAgentTurnTests",
        "-R", "^(HoroMcpEditorTestTests|HoroEditorAgentTurnTests)::", "-E", "Slow", "-j", "4",
    ]) == 0
    assert subprocess_calls == [
        [str(cmake), "--build", str(directory.resolve()), "--parallel", "4",
         "--target", "HoroMcpEditorTestTests", "HoroEditorAgentTurnTests"],
        [str(ctest), "--test-dir", str(directory), "--output-on-failure", "--no-tests=error",
         "-LE", "gui", "-R", "^(HoroMcpEditorTestTests|HoroEditorAgentTurnTests)::", "-E", "Slow"],
    ]


def test_suite_builds_one_target_and_filters_exact_ctest_names(
    subprocess_calls: list[list[str]], tmp_path: Path
) -> None:
    _write_configured_test_cache(tmp_path)
    assert dev.main(["test", "-B", str(tmp_path), "--suite", "HoroScene.Core", "-j", "2"]) == 0
    assert subprocess_calls == [
        ["cmake", "--build", str(tmp_path.resolve()), "--parallel", "2", "--target", "HoroScene.Core"],
        ["ctest", "--test-dir", str(tmp_path.resolve()), "--output-on-failure", "--no-tests=error",
         "-LE", "gui", "-R", r"^HoroScene\.Core(::|$)"],
    ]


def test_module_suite_configures_and_builds_only_the_suite(
    subprocess_calls: list[list[str]], tmp_path: Path, monkeypatch: pytest.MonkeyPatch,
) -> None:
    monkeypatch.setattr(dev, "REPOSITORY_ROOT", tmp_path)
    directory = tmp_path / "build" / "modules" / "editor-core"
    assert dev.main([
        "test", "--module", "editor-core", "--suite", "HoroPCGSceneBakeTests",
        "--no-cache", "--type", "Release", "-j", "3",
    ]) == 0
    configure, build, ctest = subprocess_calls
    assert configure[3:5] == ["-B", str(directory)]
    assert "-DCMAKE_BUILD_TYPE=Release" in configure
    assert configure[-2:] == ["-DBUILD_TESTING=ON", "-DHORO_EDITOR_CORE_ONLY=ON"]
    assert build == ["cmake", "--build", str(directory), "--target", "HoroPCGSceneBakeTests", "--parallel", "3"]
    assert ctest == [
        "ctest", "--test-dir", str(directory), "--output-on-failure", "--no-tests=error",
        "-LE", "gui", "-R", "^HoroPCGSceneBakeTests(::|$)",
    ]


def test_module_suite_reuses_the_configured_tools(
    subprocess_calls: list[list[str]], tmp_path: Path,
) -> None:
    _write_module_ninja_cache(tmp_path)
    assert dev.main([
        "test", "--module", "host-protocols", "-B", str(tmp_path),
        "--suite", "HoroMcpSessionTests", "--no-cache",
    ]) == 0
    assert subprocess_calls == [
        [str(tmp_path / "cmake"), "--build", str(tmp_path), "--target", "HoroMcpSessionTests", "--parallel", "2"],
        [str(tmp_path / "ctest"), "--test-dir", str(tmp_path), "--output-on-failure", "--no-tests=error", "-LE", "gui",
         "-R", "^HoroMcpSessionTests(::|$)"],
    ]


@pytest.mark.parametrize("module", [None, "host-protocols"])
@pytest.mark.parametrize("second_available", [True, False])
def test_repeated_suites_build_once_and_require_each_ctest_suite(
    subprocess_calls, tmp_path, monkeypatch, capsys, module, second_available
):
    if module:
        _write_module_ninja_cache(tmp_path)
    else:
        _write_configured_test_cache(tmp_path)
    first, second = "HoroMcpSessionTests", "HoroWorkspace.ProtocolTests"
    regex = r"^(HoroMcpSessionTests|HoroWorkspace\.ProtocolTests)(::|$)"
    cmake = str(tmp_path / "cmake") if module else "cmake"
    ctest = str(tmp_path / "ctest") if module else "ctest"
    run = [ctest, "--test-dir", str(tmp_path), "--output-on-failure", "--no-tests=error",
           "-LE", "gui", "-R", regex, "-E", "Slow"]

    def discover(args, **_kwargs):
        assert args == [*run, "--show-only=json-v1"]
        properties = [] if second_available else [{"name": "DISABLED", "value": True}]
        return json.dumps({"kind": "ctestInfo", "tests": [
            {"name": first + "::One"}, {"name": second, "properties": properties},
        ]})

    monkeypatch.setattr(dev.subprocess, "check_output", discover)
    args = ["test", "-B", str(tmp_path), "--suite", first, "--suite", second, "--suite", first, "-E", "Slow"]
    if module:
        args.extend(["--module", module, "--no-cache"])
    assert dev.main(args) == (0 if second_available else 2)
    configured = [cmake, "--build", str(tmp_path)]
    parallel = ["--parallel", "2"]
    targets = ["--target", first, second]
    assert subprocess_calls == [
        [*configured, *(targets + parallel if module else parallel + targets)],
        *([run] if second_available else []),
    ]
    if not second_available:
        assert f"no CTest cases remain for {second}" in capsys.readouterr().err


@pytest.mark.parametrize("options", [["--target", "HoroMcpSessionTests"], ["--skip-build"]])
def test_module_test_rejects_commands_that_require_an_existing_configuration(
    options: list[str], subprocess_calls: list[list[str]],
) -> None:
    with pytest.raises(SystemExit) as error:
        dev.main(["test", "--module", "host-protocols", *options])
    assert error.value.code == 2
    assert subprocess_calls == []


@pytest.mark.parametrize("options", [
    ["-R", "Unrelated"], ["Unrelated"], ["--target", "Unrelated"],
    ["--skip-build"], ["--type", "Release"],
])
def test_suite_rejects_other_test_selection_and_configuration(
    options: list[str], subprocess_calls: list[list[str]], tmp_path: Path
) -> None:
    with pytest.raises(SystemExit) as error:
        dev.main(["test", "-B", str(tmp_path), "--suite", "HoroSceneCore", *options])
    assert error.value.code == 2
    assert subprocess_calls == []


@pytest.mark.parametrize("invalid", ["unconfigured", "missing-cache", "wrong-source", "moved-build", "no-tests"])
def test_target_test_rejects_ineligible_build_tree(
    invalid: str, subprocess_calls: list[list[str]], tmp_path: Path, capsys: pytest.CaptureFixture[str]
) -> None:
    if invalid == "missing-cache":
        (tmp_path / "CTestTestfile.cmake").touch()
    elif invalid != "unconfigured":
        _write_configured_test_cache(
            tmp_path,
            source=tmp_path / "other-checkout" if invalid == "wrong-source" else REPOSITORY_ROOT,
            recorded=tmp_path / "old-build" if invalid == "moved-build" else tmp_path,
            testing="OFF" if invalid == "no-tests" else "ON",
        )
    assert dev.main(["test", "-B", str(tmp_path), "--target", "HoroTest", "-R", "^HoroTest::"]) == 2
    assert subprocess_calls == []
    assert "cannot build test targets" in capsys.readouterr().err


@pytest.mark.parametrize("extra", [[], ["-R", "Bar"], ["--skip-build"], ["--target=--clean-first"]])
def test_target_test_requires_explicit_warm_selection(extra: list[str], subprocess_calls: list[list[str]]) -> None:
    with pytest.raises(SystemExit) as error:
        dev.main(["test", "--target", "Foo", *extra])
    assert error.value.code == 2
    assert subprocess_calls == []


def test_target_test_rejects_configure_options(subprocess_calls: list[list[str]], tmp_path: Path) -> None:
    _write_configured_test_cache(tmp_path)
    with pytest.raises(SystemExit) as error:
        dev.main(["test", "-B", str(tmp_path), "--target", "Foo", "-R", "Foo::", "--type", "Release"])
    assert error.value.code == 2
    assert subprocess_calls == []


def test_target_test_does_not_run_stale_binary_after_build_failure(monkeypatch, tmp_path: Path) -> None:
    _write_configured_test_cache(tmp_path)
    calls: list[list[str]] = []

    def fail_build(command: Sequence[str], **_: object) -> int:
        calls.append(list(command))
        return 9

    monkeypatch.setattr(dev, "execute_subprocess", fail_build)
    assert dev.main(["test", "-B", str(tmp_path), "--target", "HoroTest", "-R", "^HoroTest::"]) == 9
    assert len(calls) == 1
    assert calls[0][:2] == ["cmake", "--build"]


def test_main_help_command_and_empty_arguments(capsys: pytest.CaptureFixture[str]) -> None:
    assert dev.main([]) == 0
    out_empty = capsys.readouterr().out
    assert "usage:" in out_empty
    assert "doctor" in out_empty

    assert dev.main(["help"]) == 0
    out_help = capsys.readouterr().out
    assert "usage:" in out_help

    assert dev.main(["help", "doctor"]) == 0
    out_doc = capsys.readouterr().out
    assert "--json" in out_doc

    assert dev.main(["help", "nonexistent"]) == 2
    err = capsys.readouterr().err
    assert "unknown command 'nonexistent'" in err


def _gui_coff(names, bigobj=False):
    header = bytearray(56 if bigobj else 20)
    records = bytearray()
    strings = bytearray(b"\0\0\0\0")
    for name, kind in names:
        offset = len(strings)
        strings.extend(name.encode() + b"\0")
        record = bytearray(struct.pack("<II", 0, offset))
        record.extend(struct.pack("<IiHBB" if bigobj else "<IhHBB", 0, 0, kind, 2, 0))
        records.extend(record)
    struct.pack_into("<I", strings, 0, len(strings))
    if bigobj:
        header[:4] = b"\0\0\xff\xff"
    struct.pack_into("<II", header, 48 if bigobj else 8, len(header), len(names))
    return header + records + strings


@pytest.mark.parametrize("bigobj", [False, True])
def test_reads_compiler_external_symbols(tmp_path, bigobj):
    path = tmp_path / "source.obj"
    names = [("?Draw@Editor@Horo@@YAXXZ", 0x20), ("?GImGui@@3PEAUImGuiContext@@EA", 0)]
    path.write_bytes(_gui_coff(names, bigobj))
    assert list(dev._gui_live_symbols(path)) == [(name, kind, True) for name, kind in names]


def test_exports_host_functions_without_marking_executable_as_dll(tmp_path):
    obj = tmp_path / "GUI object.obj"
    clipper_constructor = "??0ImGuiListClipper@@QEAA@XZ"
    clipper_destructor = "??1ImGuiListClipper@@QEAA@XZ"
    immutable_error = "?Invalid@Errors@Horo@@3UErrorCodeDescriptor@2@B"
    mutable_data = "?Mutable@Errors@Horo@@3UErrorCodeDescriptor@2@A"
    obj.write_bytes(_gui_coff([("?Draw@Editor@Horo@@YAXXZ", 0x20), ("?ImHashStr@@YAXXZ", 0x20),
                              (clipper_constructor, 0x20), (clipper_destructor, 0x20), ("__imp_CreateWindow", 0x20),
                              (immutable_error, 0), (mutable_data, 0)]))
    database = tmp_path / "compile_commands.json"
    database.write_text(json.dumps([{"directory": str(tmp_path), "file": "Gui.cpp", "command": f'cl -DDEBUG /Fo"{obj.name}" HoroGui.dir/Gui.cpp'}]))
    output = tmp_path / "host.def"
    assert dev.main(["gui-live-bridge", "--compile-commands", str(database), "--output", str(output), "--image", "host.exe"]) == 0
    exports = output.read_text()
    assert exports.startswith("EXPORTS\n")
    assert "LIBRARY" not in exports
    assert "?Draw@Editor@Horo@@YAXXZ" in exports
    assert "?ImHashStr@@YAXXZ" in exports
    assert clipper_constructor in exports
    assert clipper_destructor in exports
    assert "?GImGui@@3PEAUImGuiContext@@EA DATA" in exports
    assert f"{immutable_error} DATA" in exports
    assert mutable_data not in exports
    assert "CreateWindow" not in exports
    flags = output.with_suffix(".rsp").read_text()
    assert not any(flag.startswith("/EH") for flag in flags.splitlines())
    assert "/DHORO_GUI_RUNTIME_COMPILATION=1" in flags
    assert "-DDEBUG" in flags


def _write_gui_bridge_database(build: Path, object_reference: Path) -> Path:
    build.mkdir(exist_ok=True)
    database = build / "compile_commands.json"
    database.write_text(json.dumps([{
        "directory": str(build), "file": "Gui.cpp",
        "command": f'cl /Fo"{object_reference}" HoroGui.dir/Gui.cpp',
    }]), encoding="utf-8")
    return database


def test_gui_bridge_only_rewrites_changed_outputs(tmp_path):
    obj = tmp_path / "Gui.obj"
    obj.write_bytes(_gui_coff([("?Draw@Editor@Horo@@YAXXZ", 0x20)]))
    database = _write_gui_bridge_database(tmp_path, Path(obj.name))
    support = tmp_path / "Controls.obj"
    support.write_bytes(_gui_coff([("?DrawControl@Ui@Horo@@YAXXZ", 0x20)]))
    entries = json.loads(database.read_text(encoding="utf-8"))
    entries.append({"directory": str(tmp_path), "file": "Controls.cpp",
                    "command": f'cl -DSUPPORT /Fo"{support.name}" HoroEditorDesignSystem.dir/Controls.cpp'})
    database.write_text(json.dumps(entries), encoding="utf-8")
    exports = tmp_path / "host.def"
    response = exports.with_suffix(".rsp")
    owners = ("HoroEditorDesignSystem",)
    dev._generate_gui_live_bridge(database, exports, "host.exe", support_targets=owners)
    assert "?DrawControl@Ui@Horo@@YAXXZ" in exports.read_text(encoding="utf-8")
    assert "-DSUPPORT" not in response.read_text(encoding="utf-8")
    for path in (exports, response):
        os.utime(path, (1_000_000_000, 1_000_000_000))
    export_time, response_time = (path.stat().st_mtime_ns for path in (exports, response))

    dev._generate_gui_live_bridge(database, exports, "host.exe", support_targets=owners)
    assert exports.stat().st_mtime_ns == export_time
    assert response.stat().st_mtime_ns == response_time

    support.write_bytes(_gui_coff([("?DrawUpdated@Editor@Horo@@YAXXZ", 0x20)]))
    dev._generate_gui_live_bridge(database, exports, "host.exe", support_targets=owners)
    assert exports.stat().st_mtime_ns != export_time
    assert "?DrawUpdated@Editor@Horo@@YAXXZ" in exports.read_text(encoding="utf-8")
    assert response.stat().st_mtime_ns == response_time


@pytest.mark.parametrize("reference", ["absolute", "relative", "symlink"])
def test_gui_bridge_rejects_objects_outside_selected_build(tmp_path, reference):
    build = tmp_path / "build"
    build.mkdir()
    outside = tmp_path / "outside.obj"
    outside.write_bytes(_gui_coff([("?Draw@Editor@Horo@@YAXXZ", 0x20)]))
    if reference == "symlink":
        object_reference = build / "link.obj"
        try:
            object_reference.symlink_to(outside)
        except OSError as error:
            if getattr(error, "winerror", None) == 1314:
                pytest.skip("creating symlinks requires a Windows privilege")
            raise
    else:
        object_reference = outside if reference == "absolute" else Path("..") / outside.name
    database = _write_gui_bridge_database(build, object_reference)
    output = build / "host.def"

    with pytest.raises(ValueError, match="within the selected build directory"):
        dev._generate_gui_live_bridge(database, output, "host.exe")
    assert not output.exists()
    assert not output.with_suffix(".rsp").exists()


@pytest.mark.parametrize(("platform", "suffix"), [("win32", ".def"), ("darwin", ".rsp")])
def test_gui_bridge_rejects_output_outside_selected_build(tmp_path, platform, suffix):
    build = tmp_path / "build"
    database = _write_gui_bridge_database(build, Path("Gui.obj"))
    (build / "Gui.obj").write_bytes(_gui_coff([("?Draw@Editor@Horo@@YAXXZ", 0x20)]))
    outside = tmp_path / f"host{suffix}"
    outside.write_text("previous output", encoding="utf-8")

    with pytest.raises(ValueError, match="within the selected build directory"):
        dev._generate_gui_live_bridge(database, outside, "host", platform)
    assert outside.read_text(encoding="utf-8") == "previous output"


def test_gui_bridge_checks_response_output_before_writing_exports(tmp_path):
    build = tmp_path / "build"
    database = _write_gui_bridge_database(build, Path("Gui.obj"))
    (build / "Gui.obj").write_bytes(_gui_coff([("?Draw@Editor@Horo@@YAXXZ", 0x20)]))
    outside = tmp_path / "outside.rsp"
    outside.write_text("previous flags", encoding="utf-8")
    output = build / "host.def"
    try:
        output.with_suffix(".rsp").symlink_to(outside)
    except OSError as error:
        if getattr(error, "winerror", None) == 1314:
            pytest.skip("creating symlinks requires a Windows privilege")
        raise

    with pytest.raises(ValueError, match="within the selected build directory"):
        dev._generate_gui_live_bridge(database, output, "host.exe")
    assert not output.exists()
    assert outside.read_text(encoding="utf-8") == "previous flags"


def test_rejects_another_targets_compile_database(tmp_path):
    database = tmp_path / "compile_commands.json"
    database.write_text("[]")
    with pytest.raises(ValueError, match="No HoroGui"):
        dev._generate_gui_live_bridge(database, tmp_path / "host.def", "host.exe")


@pytest.mark.parametrize("use_arguments", [False, True])
def test_mac_bridge_preserves_host_abi_without_reusing_object_or_pch_flags(tmp_path, use_arguments):
    import shlex

    arguments = ["/usr/bin/clang++", "-DHOST_VALUE=with spaces", "-D", 'HOST_QUOTE="quoted"',
                 "-isysroot", "/SDK with spaces", "-arch", "arm64", "-mmacosx-version-min=14.0",
                 "-std=c++20", "-stdlib=libc++", "-include-pch", "/host/pch", "-o", "HoroGui.dir/Gui.cpp.o",
                 "-c", "Gui.cpp"]
    entry = {"directory": str(tmp_path), "file": "Gui.cpp"}
    entry["arguments" if use_arguments else "command"] = arguments if use_arguments else shlex.join(arguments)
    database = tmp_path / "compile_commands.json"
    database.write_text(json.dumps([entry]))
    output = tmp_path / "host flags.rsp"
    assert dev.main(["gui-live-bridge", "--compile-commands", str(database), "--output", str(output),
                     "--image", "HoroEditor", "--platform", "darwin"]) == 0
    flags = shlex.split(output.read_text())
    assert "-DHOST_VALUE=with spaces" in flags
    assert 'HOST_QUOTE="quoted"' in flags
    assert flags[flags.index("-isysroot") + 1] == "/SDK with spaces"
    assert flags[flags.index("-arch") + 1] == "arm64"
    assert "-mmacosx-version-min=14.0" in flags
    assert "-stdlib=libc++" in flags
    assert "-DHORO_GUI_RUNTIME_COMPILATION=1" in flags
    assert "-include-pch" not in flags
    assert "-o" not in flags
    assert not output.with_suffix(".def").exists()
