"""Offline SDK artifact, version-authority and packaging contracts."""

import json
from pathlib import Path
import re
import shutil
import subprocess
import sys

import pytest


ROOT = Path(__file__).resolve().parents[2]
ARTIFACTS = ("CompatibilityMatrix.json", "MigrationGuide.md")


def configured_values():
    """Read the production version authority without running native configure."""
    cmake = (ROOT / "CMakeLists.txt").read_text(encoding="utf-8")
    names = (
        "HORO_ENGINE_VERSION",
        "HORO_EXTENSION_ABI_MAJOR_VERSION",
        "HORO_EXTENSION_ABI_PUBLISHED_MINOR",
        "HORO_EXTENSION_ABI_MIN_HOST_MINOR",
        "HORO_EXTENSION_ABI_MAX_HOST_MAJOR_EXCLUSIVE",
    )
    values = {}
    for name in names:
        match = re.search(rf'set\({name} "?([^"\s)]+)"?\)', cmake)
        assert match, name
        values[name] = match.group(1)
    values["HORO_EXTENSION_SDK_VERSION"] = values["HORO_ENGINE_VERSION"]
    values["HORO_SOURCE_REVISION"] = "7d853ba6504a"
    values["CMAKE_EXECUTABLE_SUFFIX"] = ""
    return values


def render(source, values):
    """Mirror configure_file @ONLY substitution, leaving unknown tokens visible."""
    return re.sub(r"@([A-Z_]+)@", lambda match: values.get(match[1], match[0]), source)


@pytest.fixture
def offline_sdk(tmp_path):
    """Copy only rendered public artifacts into an unrelated author directory."""
    root = tmp_path / "offline SDK ünicode with spaces"
    share = root / "share/horo/extension-sdk"
    share.mkdir(parents=True)
    values = configured_values()
    for artifact in (*ARTIFACTS, "extension-sdk.json"):
        source = (ROOT / "sdk" / f"{artifact}.in").read_text(encoding="utf-8")
        (share / artifact).write_text(render(source, values), encoding="utf-8")
    readme = (ROOT / "sdk/ExtensionSdkREADME.md.in").read_text(encoding="utf-8")
    (root / "README.md").write_text(render(readme, values), encoding="utf-8")
    return root


def test_packaged_offline_artifacts_resolve_without_source_checkout(offline_sdk):
    metadata = json.loads(
        (offline_sdk / "share/horo/extension-sdk/extension-sdk.json").read_text(encoding="utf-8")
    )
    for key in ("compatibilityMatrix", "migrationGuide"):
        path = offline_sdk / metadata[key]
        assert path.is_file()
        assert path.resolve().is_relative_to(offline_sdk.resolve())
    matrix_path = offline_sdk / metadata["compatibilityMatrix"]
    matrix = json.loads(matrix_path.read_text(encoding="utf-8"))
    assert (matrix_path.parent / matrix["migrationGuide"]).is_file()
    for path in offline_sdk.rglob("*"):
        if path.is_file():
            content = path.read_text(encoding="utf-8")
            assert str(ROOT) not in content
            assert re.search(r"@[A-Z_]+@", content) is None
            for target in re.findall(r"\]\(([^)]+)\)", content):
                assert (path.parent / target).is_file(), target


def test_matrix_matches_sdk_version_abi_schema_and_platform_authorities(offline_sdk):
    share = offline_sdk / "share/horo/extension-sdk"
    matrix = json.loads((share / ARTIFACTS[0]).read_text(encoding="utf-8"))
    metadata = json.loads((share / "extension-sdk.json").read_text(encoding="utf-8"))
    sdk = matrix["extensionSdk"]
    assert matrix["schemaVersion"] == 1
    assert matrix["artifactEdition"] == "extension-compatibility-1"
    assert matrix["engine"]["version"] == metadata["sdk"]["version"] == sdk["version"]
    assert matrix["engine"]["sourceRevision"] == configured_values()["HORO_SOURCE_REVISION"]
    assert matrix["engine"]["releaseStatus"] == "development"
    for key in ("id", "minimum", "maximumExclusive", "published"):
        assert sdk["hostAbi"][key] == metadata["hostAbi"][key]
    header = (ROOT / "include/Horo/Extensions/ExtensionAbi.h").read_text(encoding="utf-8")
    assert f'HORO_EXTENSION_ABI_MINOR_VERSION = {sdk["hostAbi"]["published"]["minor"]}' in header
    schema = json.loads((ROOT / "sdk/schemas/extension-manifest-v1.schema.json").read_text(encoding="utf-8"))
    assert sdk["extensionManifestSchema"] == schema["properties"]["schemaVersion"]["const"]
    workflow = (ROOT / "sdk/ci/extension-author-ci.yml").read_text(encoding="utf-8")
    assert len(sdk["supportedAuthorCiPlatforms"]) == 4
    for platform in sdk["supportedAuthorCiPlatforms"]:
        assert platform in workflow


def test_gameplay_generation_is_distinct_and_matches_real_native_boundary(offline_sdk):
    matrix_path = offline_sdk / "share/horo/extension-sdk/CompatibilityMatrix.json"
    gameplay = json.loads(matrix_path.read_text(encoding="utf-8"))["gameplay"]
    assert gameplay["separateContract"] is True
    generation = gameplay["boundaryVersion"]
    assert gameplay["fingerprintGeneration"] == f"gameplay-sdk{generation}"
    cmake = (ROOT / "CMakeLists.txt").read_text(encoding="utf-8")
    header = (ROOT / "include/Horo/Gameplay/GameModule.h").read_text(encoding="utf-8")
    assert f"-gameplay-sdk{generation}-" in cmake
    assert f"GameplaySdkBoundaryVersion = {generation}" in header
    assert "not included" in gameplay["distribution"]
    guide = (offline_sdk / "share/horo/extension-sdk/MigrationGuide.md").read_text(encoding="utf-8")
    assert f"Native boundary {generation} / `gameplay-sdk{generation}`" in guide


@pytest.mark.parametrize("section", (
    "External C ABI 1.0 → 1.1",
    "External C ABI 1.1 → 1.2 → 1.3",
    "External C ABI 1.4 → 1.5 settings and modal pages",
    "Gameplay SDK8 → SDK9 (native boundary 8 → 9)",
    "Gameplay SDK9 → SDK10 (native boundary 9 → 10)",
    "Gameplay SDK10 → SDK17 (Navigation and Runtime UI layout)",
    "Gameplay SDK15/17 → SDK19 (Character, Navigation and Runtime UI union)",
    "Gameplay SDK15 / AI18 → SDK20",
    "Gameplay SDK19/20 → SDK21 (Navigation, Character, AI and Runtime UI union)",
    "Gameplay SDK21 → SDK22 (Scene borrowed-view lifetime)",
    "Gameplay SDK22 → SDK24 (Decision node and graph contracts)",
    "Gameplay SDK24 → SDK25 (Character surface and event contracts)",
    "Gameplay SDK25 → SDK26 (Prefab persistence and Scene group contracts)",
    "Gameplay SDK26 → SDK27 (Animation components and Scene activation)",
    "Gameplay SDK27 → SDK28 (Physics state and restore publication)",
    "Gameplay SDK28 → SDK29 (Scoped VFX spawn pipeline)",
    "Gameplay SDK29 → SDK30 (Custom perception provider leases)",
    "Gameplay SDK30 → SDK31 (Behavior-scoped Navigation paths)",
    "Gameplay SDK31 → SDK32 (Scene animation grants)",
    "Gameplay SDK10 → SDK15 (Character and Navigation runtime boundary 10 → 15)",
    "Retirement source API migration in this snapshot",
))
def test_each_version_specific_migration_has_action_and_rollback(section, offline_sdk):
    guide = (offline_sdk / "share/horo/extension-sdk/MigrationGuide.md").read_text(encoding="utf-8")
    content = guide.split(f"## {section}\n", 1)[1].split("\n## ", 1)[0]
    assert "rebuild" in content.lower()
    assert "rollback" in content.lower()
    assert "`" in content  # Concrete replacement/negotiation API, not latest-only advice.


def test_packaging_and_reconfigure_inventory_include_both_artifacts():
    packaging = (ROOT / "cmake/HoroExtensionSdk.cmake").read_text(encoding="utf-8")
    inventory = (ROOT / "tests/cmake/RunExtensionSdkReconfigureTest.cmake").read_text(encoding="utf-8")
    assert "foreach(artifact IN ITEMS CompatibilityMatrix.json MigrationGuide.md)" in packaging
    assert '"${source_root}/sdk/${artifact}.in"' in packaging
    assert '"${package_root}/share/horo/extension-sdk/${artifact}"' in packaging
    assert 'install(DIRECTORY "${package_root}/"' in packaging
    for artifact in ARTIFACTS:
        assert f"sdk/{artifact}.in" in inventory
        assert f"share/horo/extension-sdk/{artifact}" in inventory


def test_build_refresh_updates_provenance_without_rewriting_unchanged_outputs(tmp_path):
    cmake, git = shutil.which("cmake"), shutil.which("git")
    if not cmake or not git:
        pytest.skip("CMake and Git are required to refresh build provenance")
    source = tmp_path / "checkout with spaces"
    (source / "sdk").mkdir(parents=True)
    for artifact in ARTIFACTS:
        template = f"{artifact}.in"
        shutil.copyfile(ROOT / "sdk" / template, source / "sdk" / template)

    header = tmp_path / "build/GeneratedSourceRevision.h"
    package = tmp_path / "build/sdk"
    share = package / "share/horo/extension-sdk"
    outputs = (header, *(share / artifact for artifact in ARTIFACTS))
    flags = [f"-D{key}={value}" for key, value in configured_values().items() if key != "HORO_SOURCE_REVISION"]
    refresh = [
        cmake, f"-DHORO_SOURCE_ROOT={source}", f"-DHORO_SOURCE_REVISION_HEADER={header}",
        f"-DHORO_EXTENSION_SDK_PACKAGE_DIR={package}", *flags, "-P", str(ROOT / "cmake/RefreshSourceRevision.cmake"),
    ]

    def check_revision(revision):
        subprocess.run(refresh, check=True, capture_output=True)
        assert f'#define HORO_SOURCE_REVISION "{revision}"' in header.read_text(encoding="utf-8")
        matrix = json.loads((share / ARTIFACTS[0]).read_text(encoding="utf-8"))
        assert matrix["engine"]["sourceRevision"] == revision
        assert f"source revision **{revision}**" in (share / ARTIFACTS[1]).read_text(encoding="utf-8")

    def commit(message):
        subprocess.run(
            [git, "-c", "user.name=Fixture", "-c", "user.email=fixture@example.invalid", "-c", "commit.gpgsign=false",
             "-c", "core.hooksPath=", "commit", "--allow-empty", "-m", message],
            cwd=source, check=True, capture_output=True,
        )
        return subprocess.check_output([git, "rev-parse", "--short=12", "HEAD"], cwd=source, text=True).strip()

    check_revision("unknown")
    subprocess.run([git, "init", "-q"], cwd=source, check=True, capture_output=True)
    first = commit("Initial snapshot")
    check_revision(first)
    timestamps = tuple(path.stat().st_mtime_ns for path in outputs)
    check_revision(first)
    assert tuple(path.stat().st_mtime_ns for path in outputs) == timestamps
    second = commit("Next snapshot")
    assert second != first
    check_revision(second)


@pytest.mark.parametrize("checkout", ("regular", "linked", "reftable", "archive"))
def test_source_revision_build_tracks_head_without_dirtying_ninja(tmp_path, checkout):
    cmake, git, ninja = map(shutil.which, ("cmake", "git", "ninja"))
    if not cmake or not git or not ninja:
        pytest.skip("CMake, Git and Ninja are required for the source revision build")

    source = tmp_path / "source ü with spaces"
    source.mkdir()
    build = tmp_path / "build with spaces"
    if checkout != "archive":
        repository = tmp_path / "main repository" if checkout == "linked" else source
        repository.mkdir(exist_ok=True)
        init = [git, "-C", str(repository), "init", "-q", "-b", "main"]
        if checkout == "reftable":
            init.append("--ref-format=reftable")
        result = subprocess.run(init, capture_output=True, text=True, check=False)
        if checkout == "reftable" and "unknown option" in result.stderr:
            pytest.skip("Git does not support reftable repositories")
        result.check_returncode()
    else:
        repository = source

    def run_git(directory, *args):
        return subprocess.check_output(
            [git, "-C", str(directory), "-c", "user.name=Fixture", "-c", "user.email=fixture@example.invalid",
             "-c", "commit.gpgsign=false", "-c", "core.hooksPath=", *args], text=True,
        ).strip()

    if checkout != "archive":
        run_git(repository, "commit", "--allow-empty", "-qm", "Initial snapshot")
        if checkout == "linked":
            source.rmdir()
            run_git(repository, "worktree", "add", "-qb", "linked", str(source))

    (source / "sdk").mkdir()
    for artifact in ARTIFACTS:
        template = f"{artifact}.in"
        shutil.copyfile(ROOT / "sdk" / template, source / "sdk" / template)
    configured = "\n".join(f'set({key} "{value}")' for key, value in configured_values().items())
    (source / "CMakeLists.txt").write_text(
        'cmake_minimum_required(VERSION 3.25)\nproject(Revision NONE)\n'
        f'include("{(ROOT / "cmake/HoroSourceRevision.cmake").as_posix()}")\n'
        f'set(Python3_EXECUTABLE "{Path(sys.executable).as_posix()}")\n'
        'set(HORO_GENERATED_DIR "${CMAKE_BINARY_DIR}/generated")\n'
        'set(HORO_EXTENSION_SDK_PACKAGE_DIR "${CMAKE_BINARY_DIR}/sdk")\n'
        f'{configured}\nhoro_read_source_revision(HORO_SOURCE_REVISION "${{PROJECT_SOURCE_DIR}}")\n'
        'horo_configure_source_revision()\n', encoding="utf-8",
    )
    subprocess.run([cmake, "-S", str(source), "-B", str(build), "-G", "Ninja"], check=True, capture_output=True)
    header = build / "generated/GeneratedSourceRevision.h"
    matrix = build / "sdk/share/horo/extension-sdk/CompatibilityMatrix.json"

    def check_build(revision):
        subprocess.run([ninja, "HoroSourceRevision"], cwd=build, check=True, capture_output=True)
        assert f'#define HORO_SOURCE_REVISION "{revision}"' in header.read_text(encoding="utf-8")
        assert json.loads(matrix.read_text(encoding="utf-8"))["engine"]["sourceRevision"] == revision
        assert subprocess.check_output([ninja, "-n", "HoroSourceRevision"], cwd=build, text=True).strip() == "ninja: no work to do."

    if checkout == "archive":
        check_build("unknown")
        return

    first = run_git(source, "rev-parse", "--short=12", "HEAD")
    check_build(first)
    if checkout in {"regular", "linked"}:
        run_git(source, "pack-refs", "--all")
        timestamps = (header.stat().st_mtime_ns, matrix.stat().st_mtime_ns)
        check_build(first)
        assert (header.stat().st_mtime_ns, matrix.stat().st_mtime_ns) == timestamps
    run_git(source, "commit", "--allow-empty", "-qm", "Branch advances")
    second = run_git(source, "rev-parse", "--short=12", "HEAD")
    assert second != first
    check_build(second)
    run_git(source, "checkout", "-q", "--detach", first)
    check_build(first)
    run_git(source, "checkout", "-q", "-")
    check_build(second)


def test_unknown_provenance_is_explicit_not_a_release_attestation():
    values = configured_values()
    values["HORO_SOURCE_REVISION"] = "unknown"
    source = (ROOT / "sdk/CompatibilityMatrix.json.in").read_text(encoding="utf-8")
    matrix = json.loads(render(source, values))
    assert matrix["engine"]["sourceRevision"] == "unknown"
    guide = render((ROOT / "sdk/MigrationGuide.md.in").read_text(encoding="utf-8"), values)
    assert "provenance is unavailable, not verified compatibility" in guide
    assert "not leak-free unload" in guide
    assert "per manager, not globally bounded" in guide
    assert "not an invented transactional package-upgrade API" in guide


def test_page_transport_is_in_actual_installed_and_reconfigured_sdk():
    """New C11 transport must be available to source-free native page modules."""
    packaging = (ROOT / "cmake/HoroExtensionSdk.cmake").read_text(encoding="utf-8")
    inventory = (ROOT / "tests/cmake/RunExtensionSdkReconfigureTest.cmake").read_text(encoding="utf-8")
    metadata = (ROOT / "sdk/extension-sdk.json.in").read_text(encoding="utf-8")
    for content in (packaging, inventory, metadata):
        assert "include/Horo/Extensions/EditorPageAbi.h" in content
    consumer = (ROOT / "tests/cmake/extension_sdk_consumer/ExternalExtension.c").read_text(encoding="utf-8")
    assert '#include "Horo/Extensions/EditorPageAbi.h"' in consumer
