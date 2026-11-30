from __future__ import annotations

import importlib.util
import json
import os
import subprocess
import struct
import sys
from collections.abc import Sequence
from contextlib import contextmanager, nullcontext
from pathlib import Path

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
    monkeypatch.setattr(dev, 'heavy_build_lock', lambda _: nullcontext())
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
    ("editor-workspace", "HORO_EDITOR_WORKSPACE_ONLY", "HoroEditorWorkspace"),
    ("editor-viewport", "HORO_EDITOR_VIEWPORT_ONLY", "HoroEditorViewportCore"),
    ("editor-dock", "HORO_EDITOR_DOCK_ONLY", "HoroEditorDock"),
    ("host-protocols", "HORO_HOST_PROTOCOLS_ONLY", "HoroHostProtocols"),
    ("render-graph", "HORO_RENDER_GRAPH_ONLY", "HoroRenderGraphCore"),
    ("input", "HORO_INPUT_ONLY", "HoroInput"),
    ("asset-runtime", "HORO_ASSET_RUNTIME_ONLY", "HoroAssetRuntime"),
    ("xr-runtime", "HORO_XR_RUNTIME_ONLY", "HoroXRRuntime"),
    ("ai-core", "HORO_AI_CORE_ONLY", "HoroAI"),
    ("navigation-runtime", "HORO_NAVIGATION_RUNTIME_ONLY", "HoroNavigationRuntime"),
    ("physics-collision", "HORO_PHYSICS_COLLISION_ONLY", "HoroPhysicsCollision"),
    ("audio-core", "HORO_AUDIO_CORE_ONLY", "HoroAudioCore"),
    ("network-core", "HORO_NETWORK_CORE_ONLY", "HoroNetworkTransportPolicy"),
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


def _write_module_ninja_cache(directory: Path, *, testing: str = "ON") -> None:
    _write_configured_test_cache(directory, testing=testing)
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
    assert dev._reusable_module_cache(tmp_path, [*options, "-DCMAKE_CXX_COMPILER_LAUNCHER=/tools/launcher"])
    assert dev._reusable_module_cache(tmp_path, [*options, "-DCMAKE_CXX_COMPILER_LAUNCHER=/tools/replacement"]) is None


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


@pytest.mark.parametrize("dot", [False, True])
def test_build_graph_uses_configured_ninja_and_counts_shared_objects_once(monkeypatch, tmp_path, capsys, dot):
    _write_configured_test_cache(tmp_path)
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
    args = ["graph", "-B", str(tmp_path), "--target", "HoroOne", "--target", "HoroTwo"]
    assert dev.main([*args, "--dot"] if dot else args) == 0
    shown = capsys.readouterr().out
    if dot:
        assert shown == graph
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


def test_impact_header_requires_complete_fresh_records_including_primary_inputs(monkeypatch, tmp_path):
    build = tmp_path / "build"
    build.mkdir()
    first = "src/CMakeFiles/HoroFirst.dir/a.cpp.obj"
    second = "src/CMakeFiles/HoroSecond.dir/b.cpp.obj"
    header = Path("Shared.h")
    for path in (tmp_path / "a.cpp", tmp_path / "b.cpp", tmp_path / header):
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
    monkeypatch.setattr(dev, "_ninja_dependency_lines", lambda *_: iter(records))

    with pytest.raises(ValueError, match="missing for 1 of 2"):
        dev._impact_header_outputs(build, Path("ninja"), graph, [header])

    records.append(f"{second}: #deps 0, deps mtime 0 (VALID)\n")
    os.utime(tmp_path / header, (300, 300))
    assert dev._impact_header_outputs(build, Path("ninja"), graph, [header]) == {header: {first}}

    os.utime(tmp_path / "b.cpp", (300, 300))
    with pytest.raises(ValueError, match="record predates ../b.cpp"):
        dev._impact_header_outputs(build, Path("ninja"), graph, [header])


def test_impact_diff_includes_local_inputs_and_keeps_both_paths_of_a_move(monkeypatch):
    def git(command, **_options):
        if command[1] == "rev-parse":
            return b"1234\n"
        if command[1] == "ls-files":
            return b"src/new.cpp\0"
        assert "--no-renames" in command
        if "1234...HEAD" in command:
            return b"src/changed.cpp\0"
        assert "HEAD" in command
        return b"src/old.cpp\0"

    monkeypatch.setattr(dev.subprocess, "check_output", git)
    assert dev._impact_git_paths("origin/main") == [Path(f"src/{name}.cpp") for name in ("changed", "new", "old")]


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


def test_impact_build_uses_exact_targets_under_the_same_lease(monkeypatch, tmp_path, capsys):
    leased = False
    calls = []

    @contextmanager
    def lease(_checkout):
        nonlocal leased
        assert not leased
        leased = True
        try:
            yield
        finally:
            leased = False

    def resolve(directory, cache, paths, plan, *, compile_only):
        assert leased
        assert not compile_only
        assert directory == tmp_path.resolve()
        assert cache == {"CMAKE_COMMAND": "configured-cmake"}
        assert paths == [Path("src/example.cpp")]
        plan.build_targets = ["HoroExample", "HoroExampleTests"]

    def build(args):
        assert leased
        calls.append(args)
        return 7

    monkeypatch.setattr(dev, "heavy_build_lock", lease)
    monkeypatch.setattr(dev, "_configured_build_cache", lambda _: {"CMAKE_COMMAND": "configured-cmake"})
    monkeypatch.setattr(dev, "_resolve_configured_impact", resolve)
    monkeypatch.setattr(dev, "execute_subprocess", build)
    assert dev.main(["impact", "-B", str(tmp_path), "--source", "src/example.cpp", "--build", "-j", "4"]) == 7
    assert calls == [["configured-cmake", "--build", str(tmp_path.resolve()), "--parallel", "4",
                      "--target", "HoroExample", "HoroExampleTests"]]
    assert "Building affected targets: HoroExample, HoroExampleTests" in capsys.readouterr().out


def test_impact_build_requires_explicit_fallback_for_unknown_scope(monkeypatch, tmp_path, capsys):
    calls = []
    monkeypatch.setattr(dev, "heavy_build_lock", lambda _: nullcontext())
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


def test_impact_compiles_diff_objects_without_traversing_link_consumers(monkeypatch, tmp_path):
    paths = [Path("src/one.cpp"), Path("src/two.cpp")]
    outputs = [f"src/CMakeFiles/HoroExample.dir/{path.name}.obj" for path in paths]
    executed = []
    monkeypatch.setattr(dev, "heavy_build_lock", lambda _: nullcontext())
    monkeypatch.setattr(dev, "_impact_git_paths", lambda base: paths if base == "pr-base" else pytest.fail(base))
    monkeypatch.setattr(dev, "_configured_build_cache", lambda _: {})
    monkeypatch.setattr(dev, "_configured_ninja", lambda *_args, **_kwargs: Path("ninja"))
    monkeypatch.setattr(dev.subprocess, "run", lambda *_args, **_kwargs: subprocess.CompletedProcess([], 0))
    monkeypatch.setattr(dev.subprocess, "check_output", lambda *_args, **_kwargs: pytest.fail("unexpected graph traversal"))
    monkeypatch.setattr(dev, "_checked_checkout_source", lambda path: tmp_path / path)
    monkeypatch.setattr(dev, "_query_ninja_compile_outputs", lambda _directory, _ninja, sources: dict(zip(sources, ([p] for p in outputs))))
    monkeypatch.setattr(dev, "execute_subprocess", lambda args, *, cwd: executed.append((args, cwd)) or 0)
    assert dev.main(["impact", "-B", str(tmp_path), "--base", "pr-base", "--compile-only", "-j", "4"]) == 0
    assert executed == [(["ninja", "-j", "4", "--", *outputs], tmp_path.resolve())]


def test_impact_compile_only_declines_unresolved_scope_before_compiling(monkeypatch, tmp_path, capsys):
    monkeypatch.setattr(dev, "heavy_build_lock", lambda _: nullcontext())
    monkeypatch.setattr(dev, "execute_subprocess", lambda *_args, **_kwargs: pytest.fail("unexpected compiler invocation"))
    args = ["impact", "-B", str(tmp_path), "--source", "CMakeLists.txt", "--compile-only"]
    assert dev.main(args) == 2
    assert "exact compile scope is unresolved" in capsys.readouterr().err


def test_impact_within_target_filters_other_owners_of_a_source(monkeypatch, tmp_path, capsys):
    shared = "src/CMakeFiles/HoroShared.dir/common.cpp.obj"
    other = "src/CMakeFiles/HoroOther.dir/common.cpp.obj"
    graph = f"""digraph ninja {{
"object" [label="{shared}"]
"test" [label="tests/HoroTest.exe"]
"object" -> "test" [label=" CXX_EXECUTABLE_LINKER__HoroTest_Debug"]
}}
"""
    monkeypatch.setattr(dev, "heavy_build_lock", lambda _: nullcontext())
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

    def resolve(_directory, _cache, _paths, plan, *, compile_only):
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

    monkeypatch.setattr(dev, "heavy_build_lock", lambda _: nullcontext())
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
    monkeypatch.setattr(dev, "heavy_build_lock", lambda _: nullcontext())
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
