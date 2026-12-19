"""Contracts for CI platform grouping and closed-PR cancellation selection."""
from __future__ import annotations

import importlib
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
from textwrap import dedent

import pytest

from ci_gameplay_targets import GAMEPLAY_CHARACTER_TARGETS

ROOT = Path(__file__).resolve().parents[2]
WORKFLOW = (ROOT / ".github/workflows/ci.yml").read_text(encoding="utf-8")
SUITES = (ROOT / "tests/cmake/HoroCiSuites.cmake").read_text(encoding="utf-8")
PRESETS = json.loads((ROOT / "CMakePresets.json").read_text(encoding="utf-8"))
TERRAIN_RENDER_TARGETS = {"HoroTerrainRenderIntegrationTests", "HoroTerrainRenderIntegrationPublicHeaderConsumer"}


def workflow_job(name: str) -> str:
    match = re.search(rf"^  {re.escape(name)}:\n(.*?)(?=^  [a-z-]+:\n|\Z)", WORKFLOW, re.M | re.S)
    assert match, f"Missing workflow job: {name}"
    return match.group(1)


def workflow_step(job: str, name: str) -> str:
    match = re.search(rf"^      - name: {re.escape(name)}\n.*?(?=^      - name:|\Z)", job, re.M | re.S)
    assert match, f"Missing workflow step: {name}"
    return match.group()


def workflow_bash_script(step: str) -> str:
    run = re.search(r"^        run: \|\n((?:^ {10}.*\n|^\n)+)", step, re.M)
    assert run
    return dedent(run.group(1))


def shader_qualification_steps(shader_job: str) -> str:
    publisher = re.search(r"      - name: Publish main shader compiler checkpoint\n.*?(?=\n      - name:)",
                          shader_job, re.S)
    assert publisher is not None
    assert "uses: ./.github/actions/publish-compiler-checkpoint" in publisher.group()
    return shader_job.replace(publisher.group(), "")


def preset(kind: str, name: str) -> dict:
    return next(item for item in PRESETS[kind] if item["name"] == name)


def targets(name: str) -> set[str]:
    match = re.search(rf"set\({re.escape(name)}\s+(.*?)\n\)", SUITES, re.S)
    assert match, f"Missing CI target group: {name}"
    result = set()
    for value in match.group(1).split():
        if value.startswith("${"):
            result.update(targets(value[2:-1]))
        else:
            result.add(value)
    return result


def public_header_declarations() -> dict[str, list[str]]:
    registry = ROOT / "cmake/HoroPublicHeaderOwnership.cmake"
    declarations = registry.read_text(encoding="utf-8").split("horo_verify_public_header_inventory()", 1)[0]
    headers: dict[str, list[str]] = {}
    direct = r"horo_configure_target_header_boundary\((\w+)(?:\s+NO_PRIVATE_SOURCE_ROOT)?\s+PUBLIC_HEADERS\s+([^)]*)\)"
    for owner, paths in re.findall(direct, declarations):
        headers.setdefault(owner, []).extend(re.findall(r"Horo/[^\s]+", paths))
    for owner, path in re.findall(
        r'horo_configure_target_header_boundary_from_manifest\((\w+)\s+"\$\{CMAKE_CURRENT_LIST_DIR\}/([^"]+)"\)', declarations
    ):
        entries = (registry.parent / path).read_text(encoding="utf-8").splitlines()
        headers.setdefault(owner, []).extend(entry for entry in entries if entry)
    return headers


def cmake_conditions_at(source: str, offset: int) -> list[str]:
    conditions = []
    for line in source[:offset].splitlines():
        condition = re.match(r"\s*if\s*\((.*)", line)
        if condition:
            conditions.append(condition.group(1))
        elif re.match(r"\s*endif\s*\(", line):
            conditions.pop()
    return conditions


WINDOWS_NON_AUDIO_TARGETS = frozenset({
    "HoroRuntimeUiDocumentTests", "HoroRuntimeUiBindingTests", "HoroRuntimeUiLayoutTests",
    "HoroRuntimeUiAccessibilityTests", "HoroUiTemplateGraphTests",
    "HoroFoundationConfigurationTests", "HoroFoundationModuleDescriptorTests",
    "HoroFoundationModuleHostCompositionTests", "HoroSecurityBaselineTests", "HoroEditorSettingsStoreTests",
    "HoroFoundationPublicHeaderConsumer", "HoroSecurityCorePublicHeaderConsumer", "HoroPlatformPublicHeaderConsumer",
    # Reduced Windows builds own these allocation and native-image regressions.
    "HoroDynamicLibraryTests",
    "HoroFoundationResultTests",
    "HoroRuntimeSaveAutosaveSchedulerTests",
    "HoroRuntimeSaveCaptureSnapshotTests",
    "HoroRuntimeSaveOperationTests",
    "HoroRuntimeSaveParticipantRegistryTests",
    "HoroRuntimeSavedSceneBootstrapTests",
    "HoroPlatformCloudProviderChecks", "HoroPlatformServicesCompositionTests",
    "HoroPlatformServicesPublicHeaderConsumer", "HoroRuntimeSaveCloudRevisionMetadataTests",
    "HoroAnimationGraphValueAllocationTests",
    "HoroAnimationDocumentTests",
    "HoroBlackboardSchemaDocumentTests",
    "HoroUiStyleWorkspaceTests",
    "HoroFoundationJobSystemTests", "HoroRuntimeSceneAssetDiscoveryTests", "HoroAssetLoadResultAllocationTests",
    "HoroFoundationJsonTests", "HoroAssetIdAllocationTests", "HoroOperationIdentityAllocationTests",
    "HoroSceneSourceTests", "HoroPrefabComponentProjectionTests", "HoroColorPipelineTests",
    "HoroColorCreativeLookPackageTests", "HoroPrefabMetricsTests",
    "HoroVisualAccessibilityTests", "HoroVisualAccessibilityContractConsumer", "HoroContrastContractConsumer",
    "HoroWorkspaceLayoutPersistenceTests", "HoroWorkspaceRecoveryPublicHeaderConsumer",
    "HoroWorkspaceLiveProtocolTests", "HoroWorkspaceLiveCliTests",
    "HoroEditorNavigationDocumentTests", "HoroNavigationInspectorSessionTests",
    "HoroNavigationProjectPolicyTests", "HoroNavigationProjectSettingsTests",
    "HoroNavigationProjectSettingsPublicConsumer",
    "HoroEditorDecisionGraphModelTests",
    "HoroEditorDecisionGraphHistoryTests",
    "HoroEditorDecisionLayoutStorageTests",
    "HoroEditorDecisionSaveJournalTests",
    "HoroEditorBlackboardUsageReviewTests",
    "HoroPrefabSceneCookHostTests",
    "HoroPhysicsTriggerVolumeHostTests",
    "HoroPrefabAIGroupTests", "HoroPrefabBuiltinProjectionPublicConsumer",
    "HoroCharacterSceneProductTests", "HoroEditorPlaySessionControllerTests", "HoroProjectPhysicsCaptureBoundaryConsumer",
    "HoroPhysicsTriggerVolumeHostContractConsumer",
    "HoroPhysicsTriggerVolumeHostPublicHeaderConsumer",
    "HoroTriggerVolumeConversionPublicHeaderConsumer",
    "HoroSceneCookPublicHeaderConsumer",
    "HoroPhysicsSceneIntegrationPublicHeaderConsumer",
    "HoroPrefabCookHostPublicHeaderConsumer",
    "HoroWorldStreamingTests", "HoroWorldStreamingPublicHeaderConsumer", "HoroStreamingSourcePlannerBenchmark",
    "HoroDestructionCellTests", "HoroDestructionSaveTests", "HoroDestructionSavePublicConsumer",
    "HoroDestructionSaveIntegrationPublicHeaderConsumer", "HoroDestructionApiPublicHeaderConsumer",
    "HoroDestructionReplicationTests", "HoroDestructionReplicationPublicHeaderConsumer",
    "HoroRuntimeSceneCellPayloadTests", "HoroSceneCellPayloadPublicHeaderConsumer",
    "HoroWorldCookIntegrationTests",
    "HoroWorldCookIntegrationConsumer",
    "HoroWorldCookIntegrationPublicHeaderConsumer", "HoroWorldStreamingPublicHeaderConsumer",
    "HoroWorldArtifactCodecTests", "HoroWorldArtifactCodecConsumer",
    "HoroLightCullingTests", "HoroLightSceneExtractionTests", "HoroLightFramePoolTests",
    "HoroAITaskSchedulerTests", "HoroAITaskSchedulerPublicConsumer",
    "HoroAIFoundationQualificationTests",
    "HoroGameplayAiTests", "HoroGameplayAiContractConsumer",
    "HoroGameplayAiIntegrationPublicHeaderConsumer", "HoroGameplayAiScriptBridgePublicHeaderConsumer",
    "HoroGameplayApiPublicHeaderConsumer", "HoroGameplayModuleHostPublicHeaderConsumer",
    "HoroAITests", "HoroAICoreTests", "HoroDecisionGraphCompilerTests",
    "HoroAISightTests", "HoroAIPublicHeaderConsumer",
    "HoroAISceneModelTests", "HoroAISceneModelPublicHeaderConsumer",
    "HoroAINavigationTests", "HoroAINavigationIntegrationPublicHeaderConsumer",
    "HoroAISaveIntegrationPublicHeaderConsumer", "HoroAISceneIntegrationPublicHeaderConsumer", "HoroAISightIntegrationPublicHeaderConsumer",
    "HoroGameplayPerceptionIntegrationPublicHeaderConsumer",
    "HoroAnimationApiTests", "HoroAnimationGraphPublicHeaderConsumer",
    "HoroD3D12InitializationTests", "HoroD3D12ResourceTests",
    "HoroMaterialBindingTests", "HoroMaterialBindingPublicHeaderConsumer",
    "HoroMultiviewSceneExtractionPublicHeaderConsumer",
    "HoroReplicationStateCodecTests", "HoroAudioApiTests", "HoroAudioSceneModelTests",
    "HoroNetworkSchemaReleaseTests", "HoroNetworkSchemaReleasePublicHeaderConsumer",
    "HoroNetworkTransportPackageTests", "HoroNetworkTransportPackagePublicHeaderConsumer",
    "HoroNetworkDebuggerTests", "HoroNetworkDebuggerPublicHeaderConsumer",
    "HoroPlayTopologyTests", "HoroPlayTopologyPublicHeaderConsumer",
    "HoroTerrainAuthoringTests", "HoroTerrainAuthoringPublicHeaderConsumer",
    "HoroPCGTests", "HoroPCGTerrainAdapterTests",
    "HoroPCGSceneAdapterTests", "HoroPCGSceneAdapterPublicHeaderConsumer",
    "HoroPCGSceneOutputContractConsumer",
    "HoroPCGDocumentTests", "HoroPCGWorkspaceModelTests", "HoroPCGDocumentPublicHeaderConsumer",
    "HoroPCGSceneBakeTests", "HoroPCGSceneBakeContractConsumer", "HoroPCGSceneBakePublicHeaderConsumer",
    "HoroEditorNavigationSettingsWorkflowPublicHeaderConsumer",
    "HoroWorldBakeApplicationTests", "HoroWorldBakeApplicationPublicHeaderConsumer",
    "HoroPartitionedWorldWorkspaceTests", "HoroWorldSourceGeometryTests",
    "HoroTransformGizmoMathTests",
    "HoroEditorViewportCaptureTests",
    "HoroGameViewportPresentationTests",
    "HoroGameInspectionTests", "HoroAssetBrowserViewTests", "HoroEditorAiAuthoringWidgetsTests",
    "HoroEditorViewportNavigationTests",
    "HoroEditorInspectorRegistryTests",
    "HoroInspectorBehaviorBindingTests", "HoroInspectorBehaviorPublicHeaderConsumer",
    "HoroPCGPublicHeaderConsumer", "HoroPCGTerrainAdapterPublicHeaderConsumer",
    "HoroCliCommandRegistryTests", "HoroPlatformTests", "HoroUpdateZipPackageProducerTests",
    "HoroPlatformRequestTests", "HoroPlatformProviderAdmissionTests", "HoroPlatformServicesCompositionTests",
    "HoroPlatformFriendsPublicConsumer", "HoroPlatformServicesPublicHeaderConsumer",
    "HoroPlatformServicesExtensionPublicHeaderConsumer",
    "HoroCliOutputPublicHeaderConsumer", "HoroCliProductionOutputContract",
    "HoroCliMcpServeTests", "HoroImmutableFileStorageTests",
    "HoroVfxApiTests", "HoroVfxRenderExtractionTests",
    "HoroVfxApiPublicHeaderConsumer", "HoroRenderApiPublicHeaderConsumer",
    "HoroRenderFrontendPublicHeaderConsumer", "HoroRuntimeScenePublicHeaderConsumer", "HoroAudioSceneExtractionPublicHeaderConsumer",
    "HoroRuntimeSceneCorePublicHeaderConsumer",
    "HoroAudioSceneExtractionTests",
    "HoroCinematicModelTests", "HoroCinematicRuntimeTests", "HoroSequenceReplay",
    "HoroFractureDocumentTests", "HoroFractureDocumentPublicHeaderConsumer",
    "HoroCinematicPropertyIntegrationTests", "HoroCinematicModelPublicHeaderConsumer",
    "HoroCinematicRuntimePublicHeaderConsumer", "HoroEditorServiceRegistryPublicHeaderConsumer",
    "HoroEditorWorkspaceLayoutPublicHeaderConsumer", "HoroEditorAudioPreviewPublicHeaderConsumer",
    "HoroEditorSettingsPublicHeaderConsumer",
    "HoroEditorMicrophoneControlsPublicHeaderConsumer",
    "HoroWorkspaceCommandContractsPublicHeaderConsumer", "HoroGameplayBuildContractsPublicHeaderConsumer",
    "HoroEditorSurfaceIdentityTests", "HoroSourceFileOpenServiceTests",
    "HoroCameraCutRuntimeTests", "HoroCameraCutPublicHeaderConsumer",
    "HoroPrefabTests", "HoroPrefabSceneExpansionTests", "HoroPrefabSceneExpansionContractConsumer",
    "HoroPrefabOverrideModelPublicHeaderConsumer", "HoroPrefabAuthoringPublicHeaderConsumer",
    "HoroSceneSourceModelPublicHeaderConsumer", "HoroSceneSourcePublicHeaderConsumer",
    "HoroSceneRuntimeConversionPublicHeaderConsumer", "HoroSceneRuntimeConversionTests", "HoroSceneDocumentTests",
    "HoroEditorPrefabCreationTests", "HoroEditorPrefabAssetPreviewTests", "HoroEditorPrefabApplyTests",
    "HoroEditorPrefabDocumentSessionTests",
    "HoroEditorPrefabHierarchyModelTests", "HoroEditorPrefabHierarchyTests", "HoroEditorPrefabSourceCaptureTests",
    "HoroSceneDocumentCoreTests", "HoroEditorSceneFileWatchTests", "HoroGameplayTypeIdentityTests",
    "HoroAssetCookServiceTests", "HoroAssetsPublicHeaderConsumer",
    "HoroAssetIdentityTests", "HoroAssetSourcePublicationTests", "HoroAssetRegistryTests",
    "HoroInputTests", "HoroInputPresentationTests", "HoroAndroidInputTests", "HoroAndroidInputIntegrationPublicHeaderConsumer",
    "HoroRuntimeConsoleTests", "HoroRuntimeConsolePublicHeaderConsumer",
    "HoroRuntimeConsoleStartupPublicHeaderConsumer",
    "HoroRuntimeConsoleUiPublicHeaderConsumer",
    "HoroRuntimeConsoleDefaultsPublicHeaderConsumer", "HoroRuntimeConsoleProductTests",
    "HoroRuntimeConsoleScenePublicHeaderConsumer", "HoroRuntimeConsoleSceneTests",
    "HoroInputSdlTests", "HoroRuntimeUiInputTests",
    "HoroRuntimeUiInputDebuggerTests", "HoroRuntimeUiInputDebuggerContractConsumer",
    "HoroRuntimeUiAnimationIntegrationTests", "HoroRuntimeUiAnimationIntegrationPublicHeaderConsumer",
    "HoroRuntimeUiHitTestingTests", "HoroRuntimeUiEventDispatchTests", "HoroRuntimeUiPointerPublicHeaderConsumer",
    "HoroCharacterInputTests", "HoroCharacterInputPublicHeaderConsumer",
    "HoroInputPublicHeaderConsumer", "HoroExtensionManagerTests", "HoroReferenceExtensionQualification", "HoroMcpSessionTests",
    "HoroEditorActivityBoundaryTests", "HoroExtensionsPublicHeaderConsumer",
    "HoroProjectCodeQueryTests", "HoroProjectReadFilesTests",
    "HoroMcpProjectCodeQueryTests", "HoroSourceDocumentCodeQueryTests",
    "HoroProjectReadFilesApiPublicHeaderConsumer", "HoroPlatformProjectReadFilesPublicHeaderConsumer",
    "HoroProjectCodeQueryPublicHeaderConsumer", "HoroMcpProjectCodeQueryPublicHeaderConsumer",
    "HoroSourceDocumentCodeQueryPublicHeaderConsumer",
    "HoroCollisionPolicyTests", "HoroProjectCollisionSettingsTests", "HoroCollisionSettingsPublicConsumer",
    "HoroPublicationLockFoundationConsumer",
    "HoroProjectCollisionSettingsPublicHeaderConsumer",
    "HoroPackageLifecycleTests", "HoroPackageLifecyclePublicHeaderConsumer",
    "HoroPlatformProviderPackageTests", "HoroPackageHostSurfacePublicHeaderConsumer",
    "HoroFoundationPublicHeaderConsumer", "HoroPlatformPublicHeaderConsumer",
    "HoroPlatformServicesExtensionPublicHeaderConsumer",
    "HoroPackageApplicationTests", "HoroPackageApplicationPublicHeaderConsumer",
    "HoroCliPackageAdaptersPublicHeaderConsumer", "HoroMcpPackageAdaptersPublicHeaderConsumer",
    "HoroEditorPackageAdaptersPublicHeaderConsumer",
    "HoroMcpSessionPublicHeaderConsumer", "HoroRuntimeSaveIdentityTests", "HoroRuntimeSaveRootResolverTests",
    "HoroRuntimeSaveTelemetryTests",
    "HoroRuntimeSaveStorageQualificationTests", "HoroSaveStorageUserStateQualificationTests",
    "HoroRuntimeSaveFilesystemLockTests", "HoroRuntimeSaveSlotCommitTransactionTests",
    "HoroRuntimeSaveSlotLifecycleTests", "HoroSaveSlotLifecyclePublicHeaderConsumer",
    "HoroRuntimePublicHeaderConsumer", "HoroSaveCanonicalDataPublicHeaderConsumer", "HoroMixerDocumentTests",
    "HoroRuntimeUiTextLayoutTests", "HoroRuntimeUiTextShapingTests", "HoroRuntimeUiTextUnicodeTests",
    "HoroRuntimeUiUnicodeStartupTests", "HoroRuntimeUiUnicodeLifecycleTests", "HoroRuntimeUiPublicHeaderConsumer",
    "HoroRuntimeUiCorePublicHeaderConsumer",
    "HoroRuntimeUiOverlayLifecycleTests",
    "HoroRuntimeUiHudAssociationTests", "HoroRuntimeUiHudPublicHeaderConsumer",
    "HoroRuntimeUiSceneReconciliationTests", "HoroRuntimeUiSceneReconciliationPublicHeaderConsumer",
    "HoroGameplayRuntimeUiSdkHostConsumer", "HoroRuntimeUiCapabilityTests", "HoroRuntimeUiHotReloadTests", "HoroRuntimeUiHotReloadPublicHeaderConsumer",
    "HoroSceneIdentityPublicHeaderConsumer", "HoroSceneIdentityContractConsumer",
    "HoroRuntimeUiScreenTransitionTests", "HoroRuntimeUiScreenTransitionPublicHeaderConsumer",
    "HoroTerrainSourceArtifactTests", "HoroTerrainSourceArtifactPublicHeaderConsumer",
    "HoroTerrainPayloadManifestTests", "HoroTerrainPayloadManifestPublicHeaderConsumer",
    "HoroTerrainProducerSnapshotTests", "HoroTerrainProducerSnapshotPublicHeaderConsumer",
    "HoroRuntimeSaveEventTriggersTests", "HoroSaveEventTriggersPublicHeaderConsumer",
    "HoroRuntimeSaveRestoreTransactionTests", "HoroSaveGameplayCheckpointPublicHeaderConsumer",
    "HoroNavigationRuntimeTests", "HoroNavigationBakeServiceTests", "HoroNavigationRuntimeQualificationTests",
    "HoroNavigationBakeJobsTests", "HoroNavigationBakeJobsPublicHeaderConsumer",
    "HoroNavigationTransportReservationTests", "HoroNavigationCoordinatorPublicConsumer",
    "HoroNavigationCharacterAdapterTests", "HoroNavigationCharacterAdapterPublicConsumer",
    "HoroNavigationCharacterIntegrationPublicHeaderConsumer",
    "HoroGameplayNavigationTests", "HoroGameplayNavigationPublicConsumer",
    "HoroGameplayNavigationIntegrationPublicHeaderConsumer", "HoroGameplayApiPublicHeaderConsumer",
    "HoroGameplayRuntimePublicHeaderConsumer", "HoroGameplayModuleHostPublicHeaderConsumer",
    "HoroGameplayLuaPublicHeaderConsumer", "HoroNavigationRuntimePublicHeaderConsumer",
    # Existing module/prefab delivery owners retain exact reduced-build membership.
    "HoroScriptModuleRuntimeAdapterTests", "HoroModuleScriptHeadlessTests",
    "HoroModuleScriptProductHostTests", "HoroModuleScriptCliTests",
    "HoroScriptModuleRuntimePublicHeaderConsumer", "HoroLuaScriptModuleRuntimePublicHeaderConsumer",
    "HoroJavaScriptModuleRuntimePublicHeaderConsumer",
    "HoroPrefabPersistenceTests", "HoroEditorPlaySavePrefabTests", "HoroPrefabPersistencePublicConsumer",
    "HoroPrefabPersistencePublicHeaderConsumer", "HoroPrefabOverridesPublicHeaderConsumer", "HoroProjectVersionPublicHeaderConsumer",
    # Navigation automation discovery must have the same actual executable build closure.
    "HoroNavigationBakeApplicationTests", "HoroNavigationBakeAdapterTests", "HoroNavigationNativeCliTests",
    "HoroNavigationHostErrorTests", "HoroNavigationProjectBakeInputNativeTests", "HoroEditorNavigationBakeHostTests",
})


def test_windows_pr_impact_routes_only_the_selected_debug_scope_and_uses_the_event_base():
    native = workflow_job("test")
    checkout = workflow_step(native, "Checkout")
    impact = workflow_step(native, "Resolve Windows PR build scope")
    focused = workflow_step(native, "Build and test focused Windows PR Debug scope")
    build = workflow_step(native, "Build Debug")
    test = workflow_step(native, "Test Debug")
    assert "'2' || '1'" in checkout
    assert "github.event_name == 'pull_request' && runner.os == 'Windows'" in impact
    assert "continue-on-error: true" in impact
    assert "HORO_PR_BASE_SHA: ${{ github.event.pull_request.base.sha }}" in impact
    assert '--base "$HORO_PR_BASE_SHA"' in impact
    assert "--compare-target HoroCiWindowsChecks" in impact
    assert "--within-target HoroCiWindowsChecks" in impact
    assert "build/ci/windows-focused-tests.tsv" in impact
    assert ".github/scripts/select_pr_debug_scope.py" in impact
    assert "--reference-target HoroCiWindowsChecks" in impact
    assert not re.search(r"(?<![\w-])--(?:build|test)(?![\w-])", impact)
    assert native.index(impact) < native.index(focused) < native.index(build)
    assert "steps.pr_debug_scope.outcome == 'success' && steps.pr_debug_scope.outputs.focused == 'true'" in focused
    assert "HORO_PR_BASE_SHA: ${{ github.event.pull_request.base.sha }}" in focused
    assert '--base "$HORO_PR_BASE_SHA"' in focused
    assert "--within-target HoroCiWindowsChecks --test --test-preset ci-windows-debug" in focused
    assert "--require-all-test-executables" in focused
    assert "continue-on-error" not in focused
    assert "steps.pr_debug_scope.outcome != 'success' || steps.pr_debug_scope.outputs.focused != 'true'" in build
    assert 'run: cmake --build --preset "${{ matrix.preset }}"' in build
    assert "steps.debug_build.outcome == 'success'" in test
    assert "build/ci/pr-build-impact.json" in workflow_step(native, "Upload test reports")


@pytest.mark.parametrize("case,focus", [
    ("cli test only", True),
    ("production modules", True),
    ("test with architecture documentation", True),
    ("implementation with its regression test", True),
    ("two suites for one owner", True),
    ("header with registered consumers", True),
    ("header with its implementation", True),
    ("header with incomplete records", False),
    ("header with unregistered consumer", False),
    ("header outside contract", False),
    ("unregistered production source", False),
    ("path outside contract", False),
    ("multiple consumers", False),
    ("multiple owners", False),
    ("unknown owner", False),
    ("outside preset", False),
    ("entire preset", False),
    ("different graph boundary", False),
    ("different graph comparison", False),
    ("snapshot evidence", False),
    ("malformed registrations", False),
    ("unresolved", False),
    ("empty", False),
])
def test_windows_pr_impact_plan_selects_only_qualified_direct_suites(tmp_path, case, focus):
    target = "HoroCliCommandRegistryTests"
    path = "tests/unit/cli/CliCommandRegistryTests.cpp"
    owners = {path: [target]}
    suites = [target]
    if case == "production modules":
        owners = {
            "src/editor/fracture/FractureAssetDocument.cpp": ["HoroFractureDocument"],
            "src/runtime/pcg/terrain/TerrainInputSnapshot.cpp": ["HoroPCGTerrainAdapter"],
        }
        suites = ["HoroFractureDocumentTests", "HoroPCGTerrainAdapterTests"]
    elif case == "two suites for one owner":
        owners = {"src/editor/fracture/FractureAssetDocument.cpp": ["HoroFractureDocument"]}
        suites = ["HoroFractureDocumentRegressionTests", "HoroFractureDocumentTests"]
    elif case == "implementation with its regression test":
        owners = {
            "src/editor/fracture/FractureAssetDocument.cpp": ["HoroFractureDocument"],
            "tests/unit/editor/fracture/FractureAssetDocumentTests.cpp": ["HoroFractureDocumentTests"],
        }
        suites = ["HoroFractureDocumentTests"]
    elif case == "unregistered production source":
        owners = {"src/cli/CommandRegistry.cpp": ["HoroCliHost"]}
    elif case == "path outside contract":
        owners = {"src/cli/CommandRegistry.cpp": [target]}
    elif case.startswith("header"):
        root = "vendor" if case == "header outside contract" else "include/Horo"
        consumers = ["HoroFractureDocument", "HoroFractureDocumentTests"]
        if case == "header with unregistered consumer":
            consumers.append("HoroEditorRuntime")
        owners = {f"{root}/Fracture/FractureDocument.h": consumers}
        if case == "header with its implementation":
            owners["src/editor/fracture/FractureAssetDocument.cpp"] = ["HoroFractureDocument"]
        suites = ["HoroFractureDocumentTests"]
    if case == "multiple owners":
        owners[path].append("HoroFractureDocument")
        suites.append("HoroFractureDocumentTests")
    documentation = ["docs/architecture/editor/editor-panel-host.md"] if case == "test with architecture documentation" else []
    unresolved = case in {"unresolved", "header with incomplete records"}
    report = {
        "scope": "full-profile" if unresolved else "focused",
        "within_target": "all" if case == "different graph boundary" else "HoroCiWindowsChecks",
        "files": [] if case == "empty" else [*owners, *documentation],
        "documentation": documentation,
        "reasons": ["compiler dependency coverage could not be verified"] if unresolved else [],
        "build_targets": sorted(set(suites).union(*owners.values())),
        "executable_consumers": [*suites, "horo-engine"] if case == "multiple consumers" else suites,
        "compile_outputs": ["test.cpp.obj"],
        "owners": {} if case == "unknown owner" else owners,
        "comparison": {
            "reference_target": "all" if case == "different graph comparison" else "HoroCiWindowsChecks",
            "affected_objects": 10 if case == "entire preset" else 1,
            "reference_objects": 10, "shared_objects": 10 if case == "entire preset" else 1,
            "affected_only_objects": int(case == "outside preset"),
        },
    }
    if unresolved:
        del report["comparison"]
    if case == "snapshot evidence":
        report["graph_source"] = "configured-snapshot"
    plan = tmp_path / "impact.json"
    contracts = tmp_path / "windows-focused-tests.tsv"
    output = tmp_path / "github-output"
    plan.write_text(json.dumps(report), encoding="utf-8")
    registrations = (
        "HoroCliCommandRegistryTests\tHoroCliCommandRegistryTests\n"
        "HoroFractureDocument\tHoroFractureDocumentTests\n"
        "HoroPCGTerrainAdapter\tHoroPCGTerrainAdapterTests\n"
    )
    if case == "two suites for one owner":
        registrations += "HoroFractureDocument\tHoroFractureDocumentRegressionTests\n"
    if case == "malformed registrations":
        registrations += "HoroOtherOwner\t\n"
    contracts.write_text(registrations, encoding="utf-8")
    result = subprocess.run(
        [sys.executable, str(ROOT / ".github/scripts/select_pr_debug_scope.py"), str(plan), str(contracts),
         "--reference-target", "HoroCiWindowsChecks"],
        capture_output=True, text=True, env={**os.environ, "GITHUB_OUTPUT": str(output)},
    )
    if case == "malformed registrations":
        assert result.returncode == 1
        assert not output.exists()
        assert "complete Debug preset will run" in result.stdout
        return
    assert result.returncode == 0, result.stdout + result.stderr
    if focus:
        assert output.read_text(encoding="utf-8") == "focused=true\n"
    else:
        assert not output.exists()
        assert "complete preset" in result.stdout


@pytest.mark.parametrize("registration_file,owner,suite", [
    ("cmake/HoroEditorAnimationDocumentTests.cmake", "HoroEditorAnimationDocument", "HoroAnimationDocumentTests"),
    ("CMakeLists.txt", "HoroEditorBlackboardDocument", "HoroBlackboardSchemaDocumentTests"),
    ("cmake/HoroEditorInspectorTests.cmake", "HoroEditorNavigationInspectorSessionInternal", "HoroNavigationInspectorSessionTests"),
    ("CMakeLists.txt", "HoroEditorNavigationProjectSettings", "HoroNavigationProjectSettingsTests"),
    ("CMakeLists.txt", "HoroEditorNavigationProjectSettings", "HoroNavigationProjectSettingsPublicConsumer"),
    ("cmake/HoroPCGTests.cmake", "HoroEditorPCGWorkspaceModelInternal", "HoroPCGWorkspaceModelTests"),
])
def test_windows_pr_focus_registers_existing_editor_suites(registration_file, owner, suite):
    configuration = (ROOT / "tests" / registration_file).read_text(encoding="utf-8")
    assert suite in targets("HORO_CI_WINDOWS_TARGETS")
    assert re.search(rf"horo_register_catch_test\({suite}\b[^)]+\bWINDOWS_FOCUSED_OWNER {owner}\b[^)]*\)", configuration) or (
        f"horo_register_windows_focused_test({suite} {owner})" in configuration
        and f"add_test(NAME {suite} COMMAND {suite})" in configuration
    )


def test_linux_pr_impact_preserves_debug_qualifications_and_complete_fallback():
    native = workflow_job("test")
    checkout = workflow_step(native, "Checkout")
    impact = workflow_step(native, "Resolve Linux PR build scope")
    focused_build = workflow_step(native, "Build focused Linux PR Debug scope")
    build = workflow_step(native, "Build Debug")
    smoke = workflow_step(native, "Qualify OpenGL editor GUI composition with Mesa")
    focused_test = workflow_step(native, "Test focused Linux PR Debug scope")
    assert "runner.os == 'Windows' || runner.os == 'Linux'" in checkout
    assert "github.event_name == 'pull_request' && runner.os == 'Linux'" in impact
    assert "continue-on-error: true" in impact
    assert "HORO_PR_BASE_SHA: ${{ github.event.pull_request.base.sha }}" in impact
    assert '--base "$HORO_PR_BASE_SHA"' in impact
    for target in preset("buildPresets", "ci-linux-debug")["targets"]:
        assert f"--within-target {target}" in impact
    assert "--compare-target all" in impact
    assert 'select_pr_debug_scope.py "$report"' in impact
    assert "build/ci/linux-focused-tests.tsv --linux" in impact
    assert "steps.linux_pr_debug_scope.outcome == 'success' && steps.linux_pr_debug_scope.outputs.focused == 'true'" in focused_build
    assert "run_focused_linux_debug.py build build/ci/pr-build-impact.json" in focused_build
    assert "build/ci/linux-focused-tests.tsv" in focused_build
    assert "steps.linux_pr_debug_scope.outcome != 'success' || steps.linux_pr_debug_scope.outputs.focused != 'true'" in build
    assert 'run: cmake --build --preset "${{ matrix.preset }}"' in build
    assert "steps.debug_build.outcome == 'success' ||" in smoke
    assert ("steps.linux_debug_build.outcome == 'success' && steps.linux_pr_debug_scope.outputs.product_qualification == 'true'"
            in smoke)
    assert "xvfb-run" in smoke and "GALLIUM_DRIVER: llvmpipe" in smoke
    assert "steps.linux_debug_build.outcome == 'success'" in focused_test
    assert "run_focused_linux_debug.py test build/ci/pr-build-impact.json" in focused_test
    assert "build/ci/linux-focused-tests.tsv" in focused_test
    assert native.index(impact) < native.index(focused_build) < native.index(smoke) < native.index(focused_test)
    assert 'run: ctest --preset "${{ matrix.preset }}"' in workflow_step(native, "Test Debug")
    assert "build/ci/opengl-editor-composition.xml" in workflow_step(native, "Upload test reports")
    assert "build/ci/linux-focused-tests.tsv" in workflow_step(native, "Upload test reports")
    assert "build/ci/linux-focused-production.tsv" in workflow_step(native, "Upload test reports")
    assert preset("testPresets", "ci-linux-debug")["output"]["outputJUnitFile"] == "${sourceDir}/build/ci/ctest.xml"


def test_linux_header_evidence_publication_requires_completed_canonical_main_debug():
    native = workflow_job("test")
    main = workflow_job("test-main")
    build = workflow_step(native, "Build Debug")
    capture = workflow_step(native, "Capture main Linux Debug header evidence")
    publish = workflow_step(native, "Publish main Linux Debug header evidence")
    assert "steps: *native_steps" in main
    assert "packages: write" in main
    assert "packages: read" in native and "packages: write" not in native
    for step in (capture, publish):
        assert "github.repository == 'horocore/horo-engine'" in step
        assert "github.ref == 'refs/heads/main'" in step
        assert "github.event_name == 'push' || github.event_name == 'workflow_dispatch'" in step
        assert "runner.os == 'Linux' && matrix.preset == 'ci-linux-debug'" in step
        assert "steps.debug_build.outcome == 'success'" in step
        assert "continue-on-error: true" in step
    assert native.index(build) < native.index(capture) < native.index(publish)
    assert "steps.capture_linux_header_evidence.outcome == 'success'" in publish
    assert 'scripts/capture_header_dependencies.py -B build/ci --revision "$GITHUB_SHA"' in capture
    assert re.findall(r"--within-target (\w+)", capture) == preset("buildPresets", "ci-linux-debug")["targets"]
    assert "--prepare-generated" not in capture
    assert "linux_isolated_debug.py capture" in capture
    assert "uses: actions/upload-artifact@043fb46d1a93c77aae656e7c1c64a875d1fc6a0a" in publish
    assert "path: ${{ runner.temp }}/horo-linux-debug-header-evidence.json" in publish
    assert "name: ${{ steps.linux_header_evidence_key.outputs.key }}-${{ github.run_attempt }}" in publish
    assert "if-no-files-found: error" in publish


def test_linux_pr_header_profile_audit_is_diagnostic_and_requires_an_exact_hit():
    native = workflow_job("test")
    intent = workflow_step(native, "Resolve Linux PR build scope")
    key = workflow_step(native, "Identify Linux Debug header evidence key")
    restore = workflow_step(native, "Restore canonical Linux Debug header evidence")
    audit = workflow_step(native, "Audit Linux PR Debug header dependencies")
    focused = workflow_step(native, "Build focused Linux PR Debug scope")
    full = workflow_step(native, "Build Debug")
    assert "github.repository == 'horocore/horo-engine'" in key
    assert "runner.os == 'Linux' && matrix.preset == 'ci-linux-debug'" in key
    assert "github.event_name == 'pull_request' && github.base_ref == 'main'" in key
    assert "linux_isolated_debug.py identify" in key
    assert 'revision="$HORO_PR_BASE_SHA"' in key
    assert "linux-debug-header-evidence-v1-" in key
    assert '"$RUNNER_ARCH" "$ImageOS" "$ImageVersion" "$revision"' in key
    for step in (restore, audit):
        assert "github.event_name == 'pull_request' && steps.linux_header_evidence_key.outcome == 'success'" in step
        assert "steps.linux_header_evidence_key.outputs.key != ''" in step
        assert "continue-on-error: true" in step
    assert "steps.restore_linux_header_evidence.outcome == 'success'" in audit
    assert "steps.restore_linux_header_evidence.outputs.run-id" in audit
    assert "actions: read" in native
    assert "GITHUB_TOKEN: ${{ github.token }}" in restore
    assert "scripts/restore_header_evidence.py" in restore
    assert "actions/cache" not in restore
    assert "HORO_PR_BASE_SHA: ${{ github.event.pull_request.base.sha }}" in audit
    assert '--revision "$GITHUB_SHA" --base "$HORO_PR_BASE_SHA" --prepare-generated' in audit
    assert '--check-profile "$RUNNER_TEMP/horo-linux-debug-header-evidence.json"' in audit
    assert "build/ci/linux-focused-tests.tsv --linux-header-audit" in audit
    assert re.findall(r"--within-target (\w+)", audit) == preset("buildPresets", "ci-linux-debug")["targets"]
    assert "steps.linux_header_evidence_key.outputs.kind == 'headers'" in audit
    assert native.index(key) < native.index(restore) < native.index(intent) < native.index(audit) < native.index(focused)
    assert "GITHUB_OUTPUT" not in audit
    for extension in ("json", "log"):
        path = f"build/ci/pr-header-dependency-audit.{extension}"
        assert path in workflow_step(native, "Upload test reports")
        assert all(path not in step for step in (intent, focused, full))


@pytest.mark.skipif(sys.platform != "linux" or not shutil.which("bash"), reason="Native Linux Bash is required")
@pytest.mark.parametrize("event, kind, missing_base, revision", [
    ("push", "", False, "f" * 40),
    ("pull_request", "headers", False, "a" * 40),
    ("pull_request", "isolated", False, "a" * 40),
    ("pull_request", "", False, None),
    ("pull_request", "headers", True, None),
], ids=("main", "header-pr", "isolated-pr", "ordinary-pr", "missing-base"))
def test_linux_header_evidence_key_uses_revision_and_filters_ordinary_inputs(tmp_path, event, kind, missing_base, revision):
    step = workflow_step(workflow_job("test"), "Identify Linux Debug header evidence key")
    classifier = tmp_path / ".github/scripts/linux_isolated_debug.py"
    classifier.parent.mkdir(parents=True)
    classifier.write_text(
        'import os, sys\n'
        'assert sys.argv[1:] == ["identify", "--base", os.environ["HORO_PR_BASE_SHA"], "--revision", os.environ["GITHUB_SHA"]]\n'
        'if not sys.argv[3]: sys.exit(1)\n'
        'print(os.environ["CHANGE_KIND"])\n',
        encoding="utf-8",
    )
    output = tmp_path / "outputs.txt"
    result = subprocess.run(
        ["bash", "-eo", "pipefail", "-c", workflow_bash_script(step)], cwd=tmp_path, check=False, capture_output=True,
        env=dict(os.environ, HORO_QUALIFICATION_PYTHON=sys.executable, GITHUB_SHA="f" * 40, GITHUB_EVENT_NAME=event,
                 HORO_PR_BASE_SHA="" if missing_base else "a" * 40, RUNNER_ARCH="X64", ImageOS="ubuntu24",
                 ImageVersion="20261201.1.0", CHANGE_KIND=kind, GITHUB_OUTPUT=str(output),
                 GITHUB_STEP_SUMMARY=str(tmp_path / "summary.txt")),
        timeout=10,
    )
    assert result.returncode == (1 if missing_base else 0)
    if revision:
        prefix = f"kind={kind}\n" if kind else ""
        assert output.read_text(encoding="utf-8") == (
            f"{prefix}key=linux-debug-header-evidence-v1-X64-ubuntu24-20261201.1.0-{revision}\n"
            f"auxiliary-key=linux-native-auxiliary-evidence-v1-X64-ubuntu24-20261201.1.0-{revision}\n"
        )
    else:
        assert not output.exists()


def test_linux_isolated_scope_can_skip_the_product_graph_but_test_failures_stay_visible():
    native = workflow_job("test")
    restore = workflow_step(native, "Restore canonical Linux Debug header evidence")
    prepare = workflow_step(native, "Prepare isolated Linux PR Debug scope")
    configure = workflow_step(native, "Configure Debug")
    resolve = workflow_step(native, "Resolve Linux PR build scope")
    full_build = workflow_step(native, "Build Debug")
    run = workflow_step(native, "Build and test isolated Linux PR Debug scope")
    assert native.index(restore) < native.index(prepare) < native.index(configure) < native.index(run)
    assert "steps.restore_linux_header_evidence.outcome == 'success'" in prepare
    assert "steps.linux_header_evidence_key.outputs.kind == 'isolated'" in prepare
    assert "continue-on-error: true" in prepare
    fallback = "steps.linux_isolated_debug.outcome != 'success' || steps.linux_isolated_debug.outputs.selected != 'true'"
    assert all(fallback in step for step in (configure, resolve, full_build))
    assert "steps.linux_isolated_debug.outcome == 'success' && steps.linux_isolated_debug.outputs.selected == 'true'" in run
    assert "continue-on-error" not in run
    assert "build/ci-isolated-plan.json" in workflow_step(native, "Upload test reports")


def test_linux_auxiliary_scope_uses_only_successful_matching_receipts():
    native = workflow_job("test")
    resolve = workflow_step(native, "Resolve Linux auxiliary scope")
    assert "steps.linux_isolated_debug.outcome == 'success' && steps.linux_isolated_debug.outputs.selected == 'true'" in resolve
    assert "continue-on-error: true" in resolve
    for configure, build, identifier, preset in (
        ("Release audio checks", "Release audio checks", "release", "audio-release"),
        ("navigation without Recast Detour", "navigation without Recast Detour", "navigation", "navigation-null"),
        ("navigation qualification without Physics", "navigation qualification without Physics",
         "navigation_physics_null", "navigation-physics-null"),
        ("navigation qualification without both native providers", "navigation qualification without both native providers",
         "navigation_providers_null", "navigation-providers-null"),
        ("OpenXR native lifecycle qualification", "OpenXR lifecycle and header boundaries", "xr", "xr-openxr"),
    ):
        assert (
            f"steps.linux_auxiliary_scope.outcome != 'success' || steps.linux_auxiliary_scope.outputs.skip-{preset} != 'true'"
            in workflow_step(native, f"Configure {configure}")
        )
        assert f"steps.{identifier}_configure.outcome == 'success'" in workflow_step(native, f"Build {build}")
    assert "linux_auxiliary_scope" not in workflow_step(native, "Configure headless network with GNS")
    assert "linux_auxiliary_scope" not in workflow_step(native, "Verify OpenXR omitted target graph")
    capture = workflow_step(native, "Capture main Linux auxiliary evidence")
    assert "github.ref == 'refs/heads/main'" in capture
    assert "runner.os == 'Linux'" in capture
    assert "steps.capture_linux_header_evidence.outcome == 'success'" in capture
    publish = workflow_step(native, "Publish main Linux auxiliary evidence")
    assert "steps.capture_linux_auxiliary_evidence.outputs.ready == 'true'" in publish
    assert "steps.linux_header_evidence_key.outputs.auxiliary-key" in publish


@pytest.mark.skipif(sys.platform != "linux" or not shutil.which("bash"), reason="Native Linux Bash is required")
def test_linux_auxiliary_capture_passes_only_successful_test_presets(tmp_path):
    script = tmp_path / ".github/scripts/linux_auxiliary_scope.py"
    script.parent.mkdir(parents=True)
    script.write_text('printf "%s\\n" "$@" > invoked.txt\n', encoding="utf-8")
    step = workflow_step(workflow_job("test"), "Capture main Linux auxiliary evidence")
    subprocess.run(
        ["bash", "-eo", "pipefail", "-c", workflow_bash_script(step)], cwd=tmp_path, check=True,
        env=dict(os.environ, HORO_QUALIFICATION_PYTHON=shutil.which("bash"), GITHUB_SHA="f" * 40,
                 RUNNER_TEMP=str(tmp_path), HORO_AUDIO_TESTS="success", HORO_NAVIGATION_TESTS="failure",
                 HORO_NAVIGATION_PHYSICS_NULL_TESTS="success", HORO_NAVIGATION_PROVIDERS_NULL_TESTS="skipped",
                 HORO_XR_TESTS="failure"), timeout=10,
    )
    arguments = (tmp_path / "invoked.txt").read_text(encoding="utf-8").splitlines()
    assert arguments[:3] == ["capture", "--revision", "f" * 40]
    assert arguments[-4:] == ["--preset", "ci-audio-release", "--preset", "ci-navigation-physics-null"]


@pytest.mark.skipif(sys.platform != "linux" or not shutil.which("bash"), reason="Native Linux Bash is required")
@pytest.mark.parametrize("hit, status", [("false", 0), ("true", 2), ("true", 0)], ids=("miss", "rejected", "accepted"))
def test_linux_header_audit_shell_publishes_only_complete_reports(tmp_path, hit, status):
    audit = workflow_step(workflow_job("test"), "Audit Linux PR Debug header dependencies")
    (tmp_path / "build/ci").mkdir(parents=True)
    (tmp_path / "scripts").mkdir()
    (tmp_path / "scripts/capture_header_dependencies.py").write_text(
        'printf "%s\\n" "$@" > invoked.txt\n'
        'printf "%s\\n" "{\\"observed_compile_candidates\\":[\\"test.o\\"]}"\n'
        'if [[ "$AUDIT_STATUS" != 0 ]]; then echo "profile mismatch" >&2; exit "$AUDIT_STATUS"; fi\n',
        encoding="utf-8",
    )
    (tmp_path / ".github/scripts").mkdir(parents=True)
    (tmp_path / ".github/scripts/select_pr_debug_scope.py").write_text(
        '[[ "$3" == "--linux-header-audit" ]]\n'
        'echo "Registered header scope"\n',
        encoding="utf-8",
    )
    result = subprocess.run(
        ["bash", "-eo", "pipefail", "-c", workflow_bash_script(audit)], cwd=tmp_path, check=False, capture_output=True,
        env=dict(os.environ, HORO_QUALIFICATION_PYTHON=shutil.which("bash"), GITHUB_SHA="f" * 40,
                 HORO_PR_BASE_SHA="a" * 40, RUNNER_TEMP=str(tmp_path), HORO_HEADER_EVIDENCE_RUN="57" if hit == "true" else "",
                 GITHUB_STEP_SUMMARY=str(tmp_path / "summary.txt"), AUDIT_STATUS=str(status)), timeout=10,
    )
    assert result.returncode == (1 if status else 0)
    report = tmp_path / "build/ci/pr-header-dependency-audit.json"
    log = tmp_path / "build/ci/pr-header-dependency-audit.log"
    assert report.exists() == (hit == "true" and status == 0)
    assert not report.with_suffix(".json.pending").exists()
    if hit == "true":
        arguments = (tmp_path / "invoked.txt").read_text(encoding="utf-8").splitlines()
        assert arguments[arguments.index("--base") + 1] == "a" * 40
        assert arguments[arguments.index("--revision") + 1] == "f" * 40
        assert arguments[arguments.index("--check-profile") + 1] == str(tmp_path / "horo-linux-debug-header-evidence.json")
        if status:
            assert "profile mismatch" in log.read_text(encoding="utf-8")
        else:
            assert json.loads(report.read_text(encoding="utf-8"))["observed_compile_candidates"] == ["test.o"]
            assert "Registered header scope" in log.read_text(encoding="utf-8")
    else:
        assert not (tmp_path / "invoked.txt").exists()
        assert "exact base evidence is unavailable" in log.read_text(encoding="utf-8")


@pytest.mark.parametrize("case", [
    "audited unit files", "dynamic CMake registration", "missing shader boundary", "shared header", "unknown test file",
    "production source", "unregistered compiler owner", "multiple owners", "extra native consumer", "unexpected artifact",
    "snapshot evidence", "unresolved", "missing registrations", "duplicate registrations", "malformed registrations",
])
def test_linux_pr_accepts_only_audited_direct_test_objects(tmp_path, case):
    path = "tests/unit/cli/CliCommandRegistryTests.cpp"
    progress = "tests/unit/cli/CliProgressLifecycleTests.cpp"
    suite = "HoroCliCommandRegistryTests"
    contracts = {path: suite, progress: suite}
    reference = preset("buildPresets", "ci-linux-debug")["targets"]
    docs = ["docs/architecture/delivery/build-system.md"]
    report = {
        "scope": "focused", "within_target": None, "within_targets": list(reference),
        "files": [path, progress, *docs], "documentation": docs,
        "owners": {path: [suite], progress: [suite]},
        "build_targets": [suite], "executable_consumers": [suite], "executable_artifacts": [f"tests/{suite}"],
        "loadable_library_consumers": [],
        "compile_outputs": ["test.cpp.o", "progress.cpp.o"], "reasons": [],
        "comparison": {"reference_target": "all", "reference_objects": 100, "affected_objects": 20,
                       "shared_objects": 20, "affected_only_objects": 0},
    }
    if case == "dynamic CMake registration":
        path, suite = "tests/unit/example/AuditedFixtureTests.cpp", "HoroCmakeFixtureTests"
        contracts = {path: suite}
        report.update(files=[path, *docs], owners={path: [suite]}, build_targets=[suite],
                      executable_consumers=[suite], executable_artifacts=[f"tests/{suite}"])
    elif case == "missing shader boundary":
        report["within_targets"].pop()
    elif case in {"shared header", "unknown test file", "production source"}:
        other_path = {
            "shared header": "include/Horo/CLI/CliCommandRegistry.h", "unknown test file": "tests/unit/cli/OtherTest.cpp",
            "production source": "src/cli/CliCommandRegistry.cpp",
        }[case]
        report["files"].append(other_path)
        report["owners"][other_path] = [suite]
    elif case == "multiple owners":
        report["owners"][path].append("HoroOtherTests")
    elif case == "unregistered compiler owner":
        contracts[path] = "HoroOtherTests"
    elif case == "extra native consumer":
        report["executable_consumers"].append("horo-engine")
    elif case == "unexpected artifact":
        report["executable_artifacts"] = ["apps/horo-engine"]
    elif case == "snapshot evidence":
        report["graph_source"] = "configured-snapshot"
    elif case == "unresolved":
        report["scope"] = "full-profile"
        report["reasons"] = ["compiler dependencies unavailable"]
        del report["comparison"]
    plan = tmp_path / "impact.json"
    registrations = tmp_path / "linux-focused-tests.tsv"
    output = tmp_path / "github-output"
    plan.write_text(json.dumps(report), encoding="utf-8")
    rows = [f"{source}\t{owner}" for source, owner in contracts.items()]
    if case == "duplicate registrations":
        rows.append(f"{path}\tHoroOtherTests")
    elif case == "malformed registrations":
        rows.append("src/cli/CliCommandRegistry.cpp\tHoroCliCommandRegistryTests")
    if case != "missing registrations":
        registrations.write_text("\n".join(rows) + "\n", encoding="utf-8")
    result = subprocess.run(
        [sys.executable, str(ROOT / ".github/scripts/select_pr_debug_scope.py"), str(plan), str(registrations), "--linux"],
        capture_output=True, text=True, env={**os.environ, "GITHUB_OUTPUT": str(output)},
    )
    if case in {"missing registrations", "duplicate registrations", "malformed registrations"}:
        assert result.returncode == 1
        assert not output.exists()
        assert "complete Debug preset will run" in result.stdout
        return
    assert result.returncode == 0, result.stdout + result.stderr
    if case in {"audited unit files", "dynamic CMake registration"}:
        assert output.read_text(encoding="utf-8") == "focused=true\nproduct_qualification=false\n"
        assert f"Debug selection is {suite}" in result.stdout
    else:
        assert not output.exists()
        assert "complete preset" in result.stdout


@pytest.mark.parametrize("mode", ["source", "header audit"])
@pytest.mark.parametrize("case", [
    "production", "mixed", "wrong owner", "unregistered source", "header", "unexpected native target",
    "unexpected artifact", "loadable consumer", "missing production registry", "duplicate production source",
])
def test_linux_production_focus_requires_closed_registered_artifact_reach(tmp_path, case, mode):
    source = "src/editor/core/animation/AnimationGraphDocument.cpp"
    owner = "HoroEditorAnimationDocument"
    suite = "HoroAnimationDocumentTests"
    app = "HoroEditor"
    inputs = {source: [owner]}
    executables = {suite: f"tests/{suite}", app: "apps/HoroEditor"}
    registrations = tmp_path / "linux-focused-tests.tsv"
    test_source = "tests/unit/cli/CliCommandRegistryTests.cpp"
    cli_suite = "HoroCliCommandRegistryTests"
    registrations.write_text(f"{test_source}\t{cli_suite}\n", encoding="utf-8")
    production = tmp_path / "linux-focused-production.tsv"
    rows = [f"source\t{owner}\t{source}", f"test\t{owner}\t{suite}\ttests/{suite}",
            f"build-only\t{owner}\t{app}\tapps/HoroEditor"]
    if case == "duplicate production source":
        rows.append(rows[0])
    if case != "missing production registry":
        production.write_text("\n".join(rows) + "\n", encoding="utf-8")

    if case == "mixed":
        inputs[test_source] = [cli_suite]
        executables[cli_suite] = f"tests/{cli_suite}"
    elif case == "wrong owner":
        inputs[source] = ["HoroOtherOwner"]
    elif case == "unregistered source":
        inputs["src/editor/core/animation/Unexpected.cpp"] = [owner]
    elif case == "header":
        inputs["src/editor/core/animation/Private.h"] = [owner]
    elif case == "unexpected native target":
        executables["horo-engine"] = "apps/horo-engine"
    elif case == "unexpected artifact":
        executables[app] = "apps/other-editor"

    report = {
        "scope": "focused", "within_targets": preset("buildPresets", "ci-linux-debug")["targets"],
        "files": list(inputs), "documentation": [], "owners": inputs,
        "build_targets": sorted({owner, *executables}), "executable_consumers": sorted(executables),
        "executable_artifacts": sorted(executables.values()),
        "loadable_library_consumers": ["FixtureModule"] if case == "loadable consumer" else [],
        "compile_outputs": ["src/CMakeFiles/HoroEditorAnimationDocument.dir/editor/core/animation/AnimationGraphDocument.cpp.o"],
        "comparison": {"reference_target": "all", "reference_objects": 100, "affected_objects": 20,
                       "shared_objects": 20, "affected_only_objects": 0},
    }
    plan = tmp_path / "impact.json"
    output = tmp_path / "github-output"
    flag = "--linux"
    if mode == "header audit":
        flag = "--linux-header-audit"
        report = {
            "targets": report["within_targets"], "compiler_profile_matches": True, "compiler_output_count": 100,
            "observed_compile_candidates": report["compile_outputs"],
            "header_candidate_reach": {
                "sources": list(inputs), "owners": inputs, "unmapped_compile_outputs": [],
                "executable_consumers": report["executable_consumers"],
                "executable_artifacts": report["executable_artifacts"],
                "loadable_library_consumers": report["loadable_library_consumers"],
            },
        }
    plan.write_text(json.dumps(report), encoding="utf-8")
    result = subprocess.run(
        [sys.executable, str(ROOT / ".github/scripts/select_pr_debug_scope.py"), str(plan), str(registrations), flag],
        capture_output=True, text=True, env={**os.environ, "GITHUB_OUTPUT": str(output)},
    )
    if case in {"production", "mixed"}:
        assert result.returncode == 0, result.stdout + result.stderr
        if mode == "header audit":
            assert not output.exists()
            assert "Registered Linux Debug header candidates reach" in result.stdout
        else:
            assert output.read_text(encoding="utf-8") == "focused=true\nproduct_qualification=true\n"
            assert "fixed Linux qualification targets" in result.stdout
    else:
        assert result.returncode == int(case == "duplicate production source"), result.stdout + result.stderr
        assert not output.exists()
        if mode == "header audit" and result.returncode == 0:
            assert "no closed Linux Debug focus registration" in result.stdout
        else:
            assert "complete" in result.stdout and "preset" in result.stdout


@pytest.mark.skipif(sys.platform != "linux" or not all(shutil.which(tool) for tool in ("cmake", "ninja", "c++")),
                    reason="requires native Linux CMake, Ninja, and a C++ compiler")
@pytest.mark.parametrize("selection", ["member", "nonmember", "implicit multi-source"])
def test_linux_focus_registry_is_generated_from_catch_target_sources(tmp_path, selection):
    helpers = (ROOT / "tests/cmake").as_posix()
    (tmp_path / "CMakeLists.txt").write_text(f'''
cmake_minimum_required(VERSION 3.25)
project(FocusRegistryFixture LANGUAGES CXX)
enable_testing()
add_library(FixtureCatch INTERFACE)
add_library(Catch2::Catch2WithMain ALIAS FixtureCatch)
function(catch_discover_tests target)
    add_test(NAME "${{target}}" COMMAND "${{target}}")
endfunction()
include("{helpers}/HoroCiSuites.cmake")
include("{helpers}/HoroRegisterCatchTest.cmake")
add_subdirectory(tests)
horo_generate_linux_focused_test_registry()
''', encoding="utf-8")
    directive = {
        "member": "LINUX_FOCUSED_SOURCES unit/Explicit.cpp",
        "nonmember": "LINUX_FOCUSED_SOURCES unit/Derived.cpp",
        "implicit multi-source": "LINUX_FOCUSED",
    }[selection]
    tests = tmp_path / "tests"
    (tests / "unit").mkdir(parents=True)
    for source in ("Derived.cpp", "Explicit.cpp", "Unregistered.cpp"):
        (tests / "unit" / source).write_text("int main() { return 0; }\n", encoding="utf-8")
    (tests / "CMakeLists.txt").write_text(f'''
add_executable(FixtureDerived unit/Derived.cpp)
horo_register_catch_test(FixtureDerived LINUX_FOCUSED LABELS headless)
add_executable(FixtureExplicit unit/Explicit.cpp unit/Unregistered.cpp)
horo_register_catch_test(FixtureExplicit LABELS headless {directive})
''', encoding="utf-8")
    build = tmp_path / "build"
    result = subprocess.run(["cmake", "-S", str(tmp_path), "-B", str(build), "-G", "Ninja"], capture_output=True, text=True)
    if selection == "member":
        assert result.returncode == 0, result.stdout + result.stderr
        assert (build / "linux-focused-tests.tsv").read_text(encoding="utf-8").splitlines() == [
            "tests/unit/Derived.cpp\tFixtureDerived", "tests/unit/Explicit.cpp\tFixtureExplicit",
        ]
    else:
        assert result.returncode != 0
        diagnostic = "does not compile unit/Derived.cpp" if selection == "nonmember" else "requires an explicit source list"
        assert diagnostic in " ".join(result.stderr.split())


@pytest.mark.skipif(sys.platform != "linux" or not all(shutil.which(tool) for tool in ("cmake", "ninja", "c++")),
                    reason="requires native Linux CMake, Ninja, and a C++ compiler")
@pytest.mark.parametrize("production_source", ["Feature.cpp", "Other.cpp"])
def test_linux_production_registry_emits_actual_cmake_artifacts(tmp_path, production_source):
    helpers = (ROOT / "tests/cmake").as_posix()
    (tmp_path / "CMakeLists.txt").write_text(f'''
cmake_minimum_required(VERSION 3.25)
project(ProductionRegistryFixture LANGUAGES CXX)
include("{helpers}/HoroCiSuites.cmake")
add_subdirectory(src)
add_executable(FixtureHost Main.cpp)
add_executable(FixtureSuite Main.cpp)
set_target_properties(FixtureHost PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${{CMAKE_BINARY_DIR}}/host" OUTPUT_NAME editor)
set_target_properties(FixtureSuite PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${{CMAKE_BINARY_DIR}}/checks")
horo_register_linux_focused_production(FixtureFeature SOURCES {production_source} TESTS FixtureSuite BUILD_ONLY FixtureHost)
horo_generate_linux_focused_test_registry()
''', encoding="utf-8")
    (tmp_path / "Main.cpp").write_text("int main() { return 0; }\n", encoding="utf-8")
    source = tmp_path / "src"
    source.mkdir()
    (source / "Feature.cpp").write_text("void feature() {}\n", encoding="utf-8")
    (source / "CMakeLists.txt").write_text("add_library(FixtureFeature STATIC Feature.cpp)\n", encoding="utf-8")
    build = tmp_path / "build"
    result = subprocess.run(["cmake", "-S", str(tmp_path), "-B", str(build), "-G", "Ninja"], capture_output=True, text=True)
    if production_source == "Feature.cpp":
        assert result.returncode == 0, result.stdout + result.stderr
        assert (build / "linux-focused-production.tsv").read_text(encoding="utf-8").splitlines() == [
            "source\tFixtureFeature\tsrc/Feature.cpp", "test\tFixtureFeature\tFixtureSuite\tchecks/FixtureSuite",
            "build-only\tFixtureFeature\tFixtureHost\thost/editor",
        ]
    else:
        assert result.returncode != 0
        assert "does not compile Other.cpp" in " ".join(result.stderr.split())


@pytest.mark.parametrize(("product", "missing"), [
    (True, None), (True, "HoroEditorClusteredLightingShaderCookContract"), (True, "HoroCliCommandRegistryTests"),
    (False, None), (False, "HoroCliCommandRegistryTests"),
])
def test_linux_focused_ctest_requires_runnable_suites_and_named_baseline(monkeypatch, tmp_path, product, missing):
    monkeypatch.syspath_prepend(str(ROOT / ".github/scripts"))
    runner = importlib.import_module("run_focused_linux_debug")
    assert {"HoroEditorViewportOpenGLSmoke", "HoroEditorUiPaintShaderCook", "HoroEditorClusteredLightingShaderCook"} <= set(
        runner.BASELINE_TARGETS)
    assert {"HoroEditorUiPaintShaderCookContract", "HoroEditorClusteredLightingShaderCookContract"} <= set(runner.BASELINE_TESTS)
    assert {"HoroCliProductionOutputContract", "HoroCliMcpStdioContract", "HoroExtensionAbiCConsumer",
            "HoroReferenceExtensionExamplesTest"} <= set(runner.BASELINE_TESTS)
    suite = "HoroCliCommandRegistryTests"
    direct_case = f"{suite}::admits an executable route"
    executable = str(tmp_path / "tests" / suite)
    disabled = [{"name": "DISABLED", "value": True}]
    records = [
        {"name": name, "command": ["cmake", "-P", "wrapper.cmake"], "properties": disabled if missing == name else []}
        for name in runner.BASELINE_TESTS
    ]
    records.extend([
        {"name": direct_case, "command": [executable] if missing != suite else []},
        {"name": f"{suite}::disabled", "command": [executable], "properties": disabled},
        {"name": direct_case, "command": ["other-executable"]},
    ])
    inventory = {"kind": "ctestInfo", "tests": records}
    executables = {suite: runner.LinuxExecutable(f"tests/{suite}", run_tests=True),
                   "HoroEditor": runner.LinuxExecutable("apps/HoroEditor", run_tests=False)}
    baseline = runner.BASELINE_TESTS if product else ()
    if missing:
        with pytest.raises(ValueError, match=missing):
            runner.ctest_indices(inventory, executables, tmp_path, baseline)
    else:
        suite_index = len(runner.BASELINE_TESTS) + 1
        expected = list(range(1, suite_index + 1)) if product else [suite_index]
        assert runner.ctest_indices(inventory, executables, tmp_path, baseline) == expected
        inventory["tests"].append({"name": "Editor direct check", "command": [str(tmp_path / "apps/HoroEditor")]})
        assert runner.ctest_indices(inventory, executables, tmp_path, baseline) == [*expected, len(inventory["tests"])]


@pytest.mark.parametrize("product", [False, True])
def test_linux_focused_build_requests_product_targets_only_for_production(monkeypatch, product):
    monkeypatch.syspath_prepend(str(ROOT / ".github/scripts"))
    runner = importlib.import_module("run_focused_linux_debug")
    commands = []

    def run(command):
        commands.append(command)
        return subprocess.CompletedProcess(command, 0)

    monkeypatch.setattr(runner.subprocess, "run", run)
    suite = "HoroCliCommandRegistryTests"
    targets = [suite, "HoroEditor"] if product else [suite]
    selection = runner.LinuxFocusSelection(targets, {}, product)
    assert runner.build_scope(selection) == 0
    expected = [*runner.BASELINE_TARGETS, suite] if product else [suite]
    assert commands == [["cmake", "--build", "--preset", runner.PRESET, "--parallel", "4", "--target", *expected]]


def test_windows_multiview_consumer_shares_build_and_execution_closure() -> None:
    tests_cmake = (ROOT / "tests/CMakeLists.txt").read_text(encoding="utf-8")
    consumer = "HoroMultiviewSceneExtractionPublicHeaderConsumer"
    assert consumer in targets("HORO_CI_WINDOWS_TARGETS")
    assert f"add_executable({consumer} " in tests_cmake
    assert f"add_test(NAME {consumer} COMMAND {consumer})" in tests_cmake
    registration = re.search(rf'set_tests_properties\({consumer} PROPERTIES LABELS "([^"]+)"\)', tests_cmake)
    assert registration is not None
    assert "ci-windows" in registration.group(1).split(";")


def test_windows_group_preserves_every_previously_built_target() -> None:
    assert targets("HORO_CI_WINDOWS_TARGETS") == (targets("HORO_CI_AUDIO_TARGETS") | WINDOWS_NON_AUDIO_TARGETS
        | TERRAIN_RENDER_TARGETS | GAMEPLAY_CHARACTER_TARGETS)
    for workflow in ("prefab-foundation-windows", "extension-abi-windows", "mcp-session-windows", "save-path-windows"):
        assert not (ROOT / f".github/workflows/{workflow}.yml").exists()
    assert preset("buildPresets", "ci-windows-debug")["targets"] == ["HoroCiWindowsChecks"]
    assert preset("testPresets", "ci-windows-debug")["filter"]["include"]["label"] == "^ci-windows$"


def test_platform_identity_windows_build_and_test_membership_match() -> None:
    required = {"HoroPlatformRequestTests", "HoroPlatformProviderAdmissionTests", "HoroPlatformServicesCompositionTests",
                "HoroPlatformFriendsPublicConsumer", "HoroPlatformServicesPublicHeaderConsumer",
                "HoroPlatformServicesExtensionPublicHeaderConsumer"}
    assert required <= targets("HORO_CI_WINDOWS_TARGETS")
    direct = re.search(r"set_property\(TEST\s+(.+?)\s+APPEND PROPERTY LABELS ci-windows\)", SUITES, re.S)
    assert direct is not None
    assert {"HoroPlatformProviderAdmissionTests", "HoroPlatformServicesCompositionTests",
            "HoroPlatformFriendsPublicConsumer"} <= set(direct.group(1).split())
    tests_cmake = (ROOT / "tests/CMakeLists.txt").read_text(encoding="utf-8")
    discovered = re.search(r"set\(HORO_CATCH_TEST_TARGETS\s+(.*?)\n\)", tests_cmake, re.S)
    assert discovered is not None
    assert "HoroPlatformRequestTests" in discovered.group(1).split()
    assert "unit/platform_services/PlatformProviderSessionLifecycleTests.cpp" in tests_cmake


def test_windows_checked_stl_regressions_have_headless_build_and_discovery_closure() -> None:
    tests_cmake = (ROOT / "tests/CMakeLists.txt").read_text(encoding="utf-8")
    audio_tests = (ROOT / "tests/cmake/HoroAudioCoreTests.cmake").read_text(encoding="utf-8")
    closure = targets("HORO_CI_WINDOWS_TARGETS")
    for target, dependency in (("HoroAssetIdAllocationTests", "HoroEngine::AssetIdentity"),
                              ("HoroOperationIdentityAllocationTests", "HoroEngine::Foundation"),
                              ("HoroReplicationStateCodecTests", "HoroEngine::NetworkRuntime"),
                               ("HoroAudioApiTests", "HoroEngine::AudioApi")):
        assert target in closure
        declarations = tests_cmake
        fragment = {"HoroAssetIdAllocationTests": "HoroAssetRuntimeTests",
                    "HoroAudioApiTests": "HoroAudioCoreTests"}.get(target)
        if fragment:
            assert f"include(cmake/{fragment}.cmake)" in tests_cmake
            declarations = (ROOT / f"tests/cmake/{fragment}.cmake").read_text(encoding="utf-8")
        declaration = declarations.index(f"add_executable({target}")
        assert not any(flag in condition
                       for condition in cmake_conditions_at(declarations, declaration)
                       for flag in ("HORO_BUILD_EDITOR_GUI", "HORO_ENABLE_GPU_SMOKE_TESTS",
                                    "HORO_BUILD_AUDIO_SDL3", "HORO_BUILD_NETWORK_GNS"))
        links = re.findall(rf"target_link_libraries\(\s*{re.escape(target)}\s+([^)]*)\)", declarations)
        private_dependencies = set()
        for arguments in links:
            visibility = None
            for argument in arguments.split():
                if argument in {"PRIVATE", "PUBLIC", "INTERFACE"}:
                    visibility = argument
                elif visibility == "PRIVATE":
                    private_dependencies.add(argument)
        assert dependency in private_dependencies
        registration = re.search(rf'horo_register_catch_test\({target} LABELS "([^"]+)"\)', declarations)
        assert registration is not None
        assert {"unit", "headless"} <= set(registration.group(1).split(";"))
    assert "unit/runtime/networking/ReplicationStateCodecProjectionTests.cpp" in tests_cmake
    assert "unit/runtime/audio/AudioDeviceTimingTests.cpp" in audio_tests
    assert 'if(target IN_LIST HORO_CI_WINDOWS_TARGETS)\n        list(APPEND ARG_LABELS ci-windows)' in SUITES
    assert 'add_custom_target(HoroCiWindowsChecks DEPENDS ${HORO_CI_WINDOWS_TARGETS})' in SUITES
    assert preset("testPresets", "ci-windows-debug")["filter"]["include"]["label"] == "^ci-windows$"


def test_windows_pointer_gesture_tests_and_consumers_share_build_closure() -> None:
    tests_cmake = (ROOT / "tests/CMakeLists.txt").read_text(encoding="utf-8")
    closure = targets("HORO_CI_WINDOWS_TARGETS")
    for target in ("HoroRuntimeUiAnimationIntegrationTests", "HoroRuntimeUiHitTestingTests",
                   "HoroRuntimeUiEventDispatchTests", "HoroInputSdlTests",
                   "HoroRuntimeUiPointerPublicHeaderConsumer", "HoroRuntimeUiAnimationIntegrationPublicHeaderConsumer"):
        assert target in closure, f"Pointer coverage selects {target} without building it"
        assert f"add_executable({target}" in tests_cmake
    assert "unit/runtime/ui/UiPointerInputIntegrationTests.cpp" in tests_cmake
    assert "unit/runtime/ui/UiPointerInteractionTests.cpp" in tests_cmake
    assert "unit/runtime/input/SdlTouchInputTests.cpp" in tests_cmake
    for consumer in ("HoroRuntimeUiPointerPublicHeaderConsumer", "HoroRuntimeUiAnimationIntegrationPublicHeaderConsumer"):
        match = re.search(rf"set_tests_properties\({consumer} PROPERTIES LABELS \"([^\"]+)\"\)", tests_cmake)
        assert match
        assert {"public_headers", "ci-windows"} <= set(match.group(1).split(";"))


def test_windows_light_qualification_has_build_and_discovery_closure() -> None:
    tests_cmake = (ROOT / "tests/CMakeLists.txt").read_text(encoding="utf-8")
    registration = re.search(r"set\(HORO_CATCH_TEST_TARGETS\s+(.*?)\n\)", tests_cmake, re.S)
    assert registration, "Missing native Catch registration group"
    for target in ("HoroLightCullingTests", "HoroLightSceneExtractionTests", "HoroLightFramePoolTests"):
        assert target in targets("HORO_CI_WINDOWS_TARGETS")
        assert f"add_executable({target}" in tests_cmake
        assert target in registration.group(1).split()
    assert "unit/runtime/renderer/LightFrameBufferPoolTests.cpp" in tests_cmake
    assert "unit/runtime/renderer/LightSceneExtractionTests.cpp" in tests_cmake
    assert 'if(target IN_LIST HORO_CI_WINDOWS_TARGETS)\n        list(APPEND ARG_LABELS ci-windows)' in SUITES






def test_windows_perception_qualification_has_runtime_and_header_build_closure() -> None:
    tests_cmake = (ROOT / "tests/CMakeLists.txt").read_text(encoding="utf-8")
    ownership = public_header_declarations()
    boundaries = (ROOT / "cmake/HoroTargetBoundaries.cmake").read_text(encoding="utf-8")
    closure = targets("HORO_CI_WINDOWS_TARGETS")
    for target in ("HoroAITests", "HoroAISightTests"):
        assert target in closure
        declaration = tests_cmake.index(f"add_executable({target}")
        assert all("HORO_BUILD_EDITOR_GUI" not in condition
                   for condition in cmake_conditions_at(tests_cmake, declaration))
        assert f"horo_register_catch_test({target} LABELS" in tests_cmake
    assert 'if(target IN_LIST HORO_CI_WINDOWS_TARGETS)\n        list(APPEND ARG_LABELS ci-windows)' in SUITES
    assert 'add_custom_target(HoroCiWindowsChecks DEPENDS ${HORO_CI_WINDOWS_TARGETS})' in SUITES
    direct_tests = re.search(r"set_property\(TEST\s+(.*?)\s+APPEND PROPERTY LABELS ci-windows\)", SUITES, re.S)
    assert direct_tests
    assert 'add_library("${consumer_target}" OBJECT ${generated_sources})' in boundaries
    for owner in ("HoroAI", "HoroAISceneIntegration", "HoroAISightIntegration", "HoroGameplayPerceptionIntegration"):
        consumer = f"{owner}PublicHeaderConsumer"
        assert consumer in closure
        assert consumer not in direct_tests.group(1).split()
        assert ownership[owner]
    assert preset("buildPresets", "ci-windows-debug")["targets"] == ["HoroCiWindowsChecks"]
    assert preset("testPresets", "ci-windows-debug")["filter"]["include"]["label"] == "^ci-windows$"


def test_ai_scheduler_qualification_has_build_discovery_and_single_source_ownership() -> None:
    tests_cmake = (ROOT / "tests/CMakeLists.txt").read_text(encoding="utf-8")
    for target in ("HoroAITaskSchedulerTests", "HoroAITaskSchedulerPublicConsumer"):
        assert target in targets("HORO_CI_WINDOWS_TARGETS")
        assert re.search(rf"(?m)^\s*add_executable\(\s*{re.escape(target)}\s+", tests_cmake)
        assert f"target_link_libraries({target} PRIVATE HoroEngine::AISceneIntegration)" in tests_cmake
    assert tests_cmake.count("unit/runtime/ai/AITaskSchedulerTests.cpp") == 1
    assert 'horo_register_catch_test(HoroAITaskSchedulerTests LABELS "unit;ai;headless")' in tests_cmake
    assert 'add_test(NAME HoroAITaskSchedulerPublicConsumer COMMAND HoroAITaskSchedulerPublicConsumer)' in tests_cmake
    assert 'set_tests_properties(HoroAITaskSchedulerPublicConsumer PROPERTIES LABELS "unit;ai;headless;ci-windows")' in tests_cmake


def test_ai_foundation_qualification_keeps_its_owner_header_private() -> None:
    tests_cmake = (ROOT / "tests/CMakeLists.txt").read_text(encoding="utf-8")
    assert "HoroAIFoundationQualificationTests" in targets("HORO_CI_WINDOWS_TARGETS")
    assert "add_library(HoroAISceneQualificationInternal INTERFACE)" in tests_cmake
    assert 'horo_forward_build_header("${PROJECT_SOURCE_DIR}/src/runtime/ai/integration/AISceneRuntimeDetail.h"' in tests_cmake
    assert '"${horo_ai_qualification_internal_dir}/AISceneRuntimeDetail.h")' in tests_cmake
    assert '"$<BUILD_INTERFACE:${horo_ai_qualification_internal_dir}>"' in tests_cmake
    assert "target_link_libraries(HoroAISceneQualificationInternal INTERFACE HoroEngine::AISceneIntegration)" in tests_cmake
    assert "target_link_libraries(HoroAIFoundationQualificationTests PRIVATE HoroAISceneQualificationInternal)" in tests_cmake
    for source in ("AIFoundationLifecycleQualificationTests.cpp", "AIFoundationObserverQualificationTests.cpp"):
        assert tests_cmake.count(f"unit/runtime/ai/{source}") == 1
    assert 'horo_register_catch_test(HoroAIFoundationQualificationTests LABELS "unit;ai;headless;qualification")' in tests_cmake


def test_windows_manifest_tests_and_consumer_share_the_build_closure() -> None:
    root_tests = (ROOT / "tests/CMakeLists.txt").read_text(encoding="utf-8")
    assert "include(cmake/HoroTerrainCookTests.cmake)" in root_tests
    tests_cmake = (ROOT / "tests/cmake/HoroTerrainCookTests.cmake").read_text(encoding="utf-8")
    for target in ("HoroTerrainPayloadManifestTests", "HoroTerrainPayloadManifestPublicHeaderConsumer"):
        assert target in targets("HORO_CI_WINDOWS_TARGETS")
        assert f"add_executable({target} " in tests_cmake
    assert 'horo_register_catch_test(HoroTerrainPayloadManifestTests LABELS "unit;terrain;assets;headless")' in tests_cmake
    assert 'if(target IN_LIST HORO_CI_WINDOWS_TARGETS)\n        list(APPEND ARG_LABELS ci-windows)' in SUITES
    assert 'add_test(NAME HoroTerrainPayloadManifestPublicHeaderConsumer COMMAND HoroTerrainPayloadManifestPublicHeaderConsumer)' in tests_cmake
    assert 'set_tests_properties(HoroTerrainPayloadManifestPublicHeaderConsumer PROPERTIES LABELS "unit;terrain;assets;headless;ci-windows")' in tests_cmake
    assert 'add_custom_target(HoroCiWindowsChecks DEPENDS ${HORO_CI_WINDOWS_TARGETS})' in SUITES


def test_windows_character_input_tests_and_public_consumer_share_build_closure() -> None:
    tests_cmake = (ROOT / "tests/CMakeLists.txt").read_text(encoding="utf-8")
    ownership = (ROOT / "cmake/HoroPublicHeaderOwnership.cmake").read_text(encoding="utf-8")
    assert {"HoroCharacterInputTests", "HoroCharacterInputPublicHeaderConsumer"} <= targets("HORO_CI_WINDOWS_TARGETS")
    assert "add_executable(HoroCharacterInputTests " in tests_cmake
    assert 'horo_register_catch_test(HoroCharacterInputTests LABELS "unit;character;input;headless")' in tests_cmake
    assert "horo_configure_target_header_boundary(HoroCharacterInput PUBLIC_HEADERS" in ownership
    assert "Horo/CharacterInput/DesiredMotionAdapter.h" in ownership


def test_windows_producer_snapshot_selection_has_an_executable_build_closure() -> None:
    tests_cmake = (ROOT / "tests/CMakeLists.txt").read_text(encoding="utf-8")
    selected_targets = {
        "HoroTerrainProducerSnapshotTests": (
            'horo_register_catch_test(HoroTerrainProducerSnapshotTests '
            'LABELS "unit;terrain;foliage;headless;lifecycle;ci-windows")'
        ),
        "HoroTerrainProducerSnapshotPublicHeaderConsumer": (
            'set_tests_properties(HoroTerrainProducerSnapshotPublicHeaderConsumer '
            'PROPERTIES LABELS "unit;terrain;headless;ci-windows")'
        ),
    }
    build_closure = targets("HORO_CI_WINDOWS_TARGETS")
    for executable, registration in selected_targets.items():
        assert executable in build_closure, f"Windows selects {executable} without building it"
        assert f"add_executable({executable}" in tests_cmake
        assert registration in tests_cmake
    assert 'add_custom_target(HoroCiWindowsChecks DEPENDS ${HORO_CI_WINDOWS_TARGETS})' in SUITES


def test_windows_runtime_ui_tests_and_owned_consumers_share_the_build_closure() -> None:
    tests_cmake = (ROOT / "tests/CMakeLists.txt").read_text(encoding="utf-8")
    closure = targets("HORO_CI_WINDOWS_TARGETS")
    for target in ("HoroRuntimeUiOverlayLifecycleTests", "HoroRuntimeUiPublicHeaderConsumer", "HoroRuntimeUiCorePublicHeaderConsumer",
                   "HoroRuntimeUiHudAssociationTests", "HoroRuntimeUiHudPublicHeaderConsumer"):
        assert target in closure, f"Windows selects {target} without building it"
    assert "add_executable(HoroRuntimeUiOverlayLifecycleTests" in tests_cmake
    assert "add_executable(HoroRuntimeUiHudAssociationTests" in tests_cmake
    assert "add_executable(HoroRuntimeUiHudPublicHeaderConsumer" in tests_cmake
    registration = re.search(r"set\(HORO_CATCH_TEST_TARGETS\s+(.*?)\n\)", tests_cmake, re.S)
    assert registration, "Missing native Catch registration group"
    assert "HoroRuntimeUiOverlayLifecycleTests" in registration.group(1).split()
    assert "HoroRuntimeUiHudAssociationTests" in registration.group(1).split()
    direct_windows = re.search(r"set_property\(TEST\s+(.*?)APPEND PROPERTY LABELS ci-windows\)", SUITES, re.S)
    assert direct_windows
    assert "HoroRuntimeUiHudPublicHeaderConsumer" in direct_windows.group(1).split()
    assert 'target_link_libraries(HoroRuntimeUiHudPublicHeaderConsumer PRIVATE HoroEngine::RuntimeUi)' in tests_cmake
    assert 'foreach (target IN LISTS HORO_CATCH_TEST_TARGETS)' in tests_cmake
    assert 'horo_register_catch_test(${target} LABELS "native")' in tests_cmake
    assert 'target_sources(HoroRuntimeUiCorePublicHeaderConsumer PRIVATE support/RuntimeUiOverlayPublicContract.cpp)' in tests_cmake
    assert 'if(target IN_LIST HORO_CI_WINDOWS_TARGETS)\n        list(APPEND ARG_LABELS ci-windows)' in SUITES
    assert 'add_custom_target(HoroCiWindowsChecks DEPENDS ${HORO_CI_WINDOWS_TARGETS})' in SUITES


def test_windows_screen_transition_build_and_execution_are_selected() -> None:
    tests_cmake = (ROOT / "tests/CMakeLists.txt").read_text(encoding="utf-8")
    suite = "HoroRuntimeUiScreenTransitionTests"
    consumer = "HoroRuntimeUiScreenTransitionPublicHeaderConsumer"
    for target in (suite, consumer):
        assert target in targets("HORO_CI_WINDOWS_TARGETS")
        assert f"add_executable({target}" in tests_cmake
    registration = re.search(r"set\(HORO_CATCH_TEST_TARGETS\s+(.*?)\n\)", tests_cmake, re.S)
    assert registration
    assert suite in registration.group(1).split()
    direct_selection = re.search(r"set_property\(TEST\s+(.*?)\s+APPEND PROPERTY LABELS ci-windows\)", SUITES, re.S)
    assert direct_selection
    assert consumer in direct_selection.group(1).split()
    assert f"add_test(NAME {consumer} COMMAND {consumer})" in tests_cmake


def test_windows_source_document_qualification_has_headless_execution_and_consumer_closure() -> None:
    tests_cmake = (ROOT / "tests/CMakeLists.txt").read_text(encoding="utf-8")
    registration = re.search(r"set\(HORO_CATCH_TEST_TARGETS\s+(.*?)\n\)", tests_cmake, re.S)
    assert registration, "Missing native Catch registration group"
    source = "HoroSourceFileOpenServiceTests"
    identity = "HoroEditorSurfaceIdentityTests"
    for target, owner in ((source, "EditorSourceDocuments"), (identity, "WorkspaceCommandContracts")):
        assert target in targets("HORO_CI_WINDOWS_TARGETS")
        assert target in registration.group(1).split()
        declaration = tests_cmake.index(f"add_executable({target}")
        assert all("HORO_BUILD_EDITOR_GUI" not in condition
                   for condition in cmake_conditions_at(tests_cmake, declaration))
        links = re.search(rf"target_link_libraries\({target}\s+PRIVATE\s+([^)]*)\)", tests_cmake)
        assert links and f"HoroEngine::{owner}" in links[1].split()
    assert tests_cmake.count("unit/editor/SourceDocumentSaveTests.cpp") == 1
    assert "add_library(HoroSourceDocumentPublicHeaderConsumer OBJECT support/SourceDocumentPublicContract.cpp)" in tests_cmake
    assert "target_link_libraries(HoroSourceDocumentPublicHeaderConsumer PRIVATE HoroEngine::EditorSourceDocuments)" in tests_cmake
    assert f"target_sources({source} PRIVATE $<TARGET_OBJECTS:HoroSourceDocumentPublicHeaderConsumer>)" in tests_cmake
    assert 'horo_register_catch_test(${target} LABELS "native")' in tests_cmake
    assert 'if(target IN_LIST HORO_CI_WINDOWS_TARGETS)\n        list(APPEND ARG_LABELS ci-windows)' in SUITES
    assert 'add_custom_target(HoroCiWindowsChecks DEPENDS ${HORO_CI_WINDOWS_TARGETS})' in SUITES
    assert preset("configurePresets", "ci-windows-debug")["inherits"] == "ci-headless"
    assert preset("configurePresets", "ci-headless")["cacheVariables"]["HORO_BUILD_EDITOR_GUI"] == "OFF"


def test_windows_suites_run_independently_and_remain_blocking() -> None:
    # CTest continues through cases by default. Workflow test stages must also
    # remain runnable after another stage fails, and failures must fail the job.
    for name in ("Test Debug", "Test Release audio checks", "Test navigation without Recast Detour",
                 "Test GNS connections, DNS, delivery and lifecycle"):
        match = re.search(rf"      - name: {re.escape(name)}\n(.*?)(?=\n      - name:|\Z)", WORKFLOW, re.S)
        assert match
        assert "!cancelled()" in match.group(1)
        assert "continue-on-error" not in match.group(1)
        assert "--stop-on-failure" not in match.group(1)
    assert preset("testPresets", "ci-test-base")["execution"]["noTestsAction"] == "error"
    for name in ("ci-windows-debug", "ci-audio-release", "ci-navigation-null", "ci-network-gns"):
        assert preset("testPresets", name)["output"]["outputJUnitFile"].endswith("/ctest.xml")
    for name in ("HoroAudioCallbackLockPolicyTest", "HoroPrefabSceneExpansionContractConsumer",
                 "HoroExtensionManagerTests", "HoroExtensionAbiConformanceCliSupported",
                 "HoroExtensionAbiConformanceCliIncompatible", "HoroExtensionAbiConformanceCliRequiresModule"):
        assert name in SUITES


def test_fracture_consumer_extends_the_owned_header_boundary_target() -> None:
    tests_cmake = (ROOT / "tests/CMakeLists.txt").read_text(encoding="utf-8")
    ownership = (ROOT / "cmake/HoroPublicHeaderOwnership.cmake").read_text(encoding="utf-8")
    target = "HoroFractureDocumentPublicHeaderConsumer"
    assert "horo_configure_target_header_boundary(HoroFractureDocument PUBLIC_HEADERS" in ownership
    assert tests_cmake.index("horo_add_public_header_consumer_targets()") < tests_cmake.index(f"target_sources({target}")
    assert tests_cmake.count(f"target_sources({target}") == 1
    assert f"add_executable({target}" not in tests_cmake
    assert f"add_library({target}" not in tests_cmake
    assert f"add_test(NAME {target}" not in tests_cmake
    assert target in targets("HORO_CI_WINDOWS_TARGETS")


def test_audio_keeps_both_modes_and_all_platforms() -> None:
    # Independent native qualification jobs do not change the audio matrix contract.
    audio_job = workflow_job("test")
    for platform in ("Linux / GCC", "Windows / MSVC"):
        assert f"name: {platform}" in audio_job
    macos = workflow_job("macos-build")
    assert "name: macOS / Clang" in macos
    assert "steps: *native_steps" in macos
    assert "Build Release audio checks" in audio_job
    assert "Test Release audio checks" in audio_job
    assert targets("HORO_CI_AUDIO_TARGETS") == {
        "HoroAudioRealtimeSafetyHarnessTests", "HoroAudioWatchdogTests", "HoroAudioNullTests",
        "HoroAudioDspTests", "HoroCoreAudioDspTests", "HoroAudioCommandTests", "HoroAudioMixerTests",
        "HoroAudioEditorPreviewTests", "HoroAudioComponentPreviewHostTests", "HoroAudioFrontendPublicHeaderConsumer",
        "HoroAudioSaveIntegrationPublicHeaderConsumer",
    }
    assert preset("configurePresets", "ci-native-debug")["cacheVariables"]["CMAKE_BUILD_TYPE"] == "Debug"
    assert preset("configurePresets", "ci-audio-release")["cacheVariables"]["CMAKE_BUILD_TYPE"] == "Release"
    assert preset("buildPresets", "ci-audio-release")["targets"] == ["HoroCiAudioRealtimeChecks"]
    release = preset("testPresets", "ci-audio-release")
    assert release["filter"]["include"]["label"] == "^realtime-safety$"
    assert release["execution"] == {"jobs": 1, "timeout": 90}
    for name in ("ci-linux-debug", "ci-macos-debug"):
        # Keep all native/audio targets and build the actual excluded cook required by the registered contract.
        assert preset("buildPresets", name)["targets"] == [
            "all", "HoroEditorUiPaintShaderCook", "HoroEditorClusteredLightingShaderCook",
        ]
        assert preset("testPresets", name)["filter"]["exclude"]["label"] == "gui|tooling"


def test_shader_timeout_accounts_for_signed_linux_xr_lifecycle() -> None:
    native_job = workflow_job("shaders")
    for job in (native_job, workflow_job("shaders-main")):
        assert "timeout-minutes: ${{ matrix.timeout }}" in job
    linux, windows = native_job.split("os: ubuntu-26.04", 1)[1].split("os: windows-2022", 1)
    assert "timeout: 150" in linux
    assert "timeout: 90" in windows
    assert 'if(target STREQUAL "HoroRenderVulkanTests" AND TARGET HoroScriptedOpenXRLoader)\n' \
        '        list(APPEND ARG_PROPERTIES TIMEOUT 240)' in SUITES


def test_shader_job_keeps_vulkan_native_commands_in_the_same_build() -> None:
    native_job = workflow_job("shaders")
    assert "-DHORO_BUILD_RENDER_VULKAN=ON" in native_job
    assert "-DHORO_BUILD_EDITOR_GUI=${{ runner.os == 'Linux' && 'ON' || 'OFF' }}" in native_job
    assert "-DHORO_ENABLE_GPU_SMOKE_TESTS=ON" in native_job
    assert "cmake --build build/ci" in native_job
    assert "ctest --test-dir build/ci" in native_job
    build_arguments = native_job.split("cmake --build build/ci", 1)[1].split("      - name:", 1)[0]
    for target in ("HoroRenderVulkanTests", "HoroVulkanCommandExecutionSmoke", "HoroRenderGraphTests",
                   "HoroRenderGraphWorkloadTests", "HoroRenderFrontendTests", "HoroRenderBackendRegistryTests",
                   "HoroUiRenderIntegrationTests", "HoroTerrainRenderIntegrationTests", "HoroVfxRenderFrontendIntegrationTests",
                   "HoroXROpenXRTests"):
        assert target in native_job, f"Shader job must build {target}"
        if target != "HoroVulkanCommandExecutionSmoke":
            assert target in build_arguments
    assert "-DHORO_BUILD_XR_OPENXR=ON" in native_job
    assert "--no-tests=error" in native_job
    setup = (ROOT / ".github/actions/setup-build-tools/action.yml").read_text(encoding="utf-8")
    assert "bash .github/scripts/install_linux_build_dependencies.sh" in setup
    installer = (ROOT / ".github/scripts/install_linux_build_dependencies.sh").read_text(encoding="utf-8")
    for dependency in ("vulkan-validationlayers", "mesa-vulkan-drivers", "vulkan-tools", "glslang-tools"):
        assert dependency in installer
    assert "scripts/dev.py select-lavapipe-icd" in native_job
    assert "VK_DRIVER_FILES=%s" in native_job
    assert "lvp_icd.x86_64.json" not in native_job
    assert "--output-junit" in native_job
    regression = workflow_step(native_job, "Run Vulkan native-call and lifecycle regressions")
    selection = re.search(r"-R '([^']+)'", regression)
    assert selection is not None
    selected = re.compile(selection.group(1))
    for target in ("HoroRenderVulkanTests", "HoroRenderGraphTests", "HoroRenderGraphWorkloadTests", "HoroRenderFrontendTests",
                   "HoroRenderBackendRegistryTests", "HoroUiRenderIntegrationTests", "HoroTerrainRenderIntegrationTests",
                   "HoroVfxRenderFrontendIntegrationTests", "HoroXROpenXRTests"):
        assert selected.search(f"{target}::representative case [tag]")
        assert not selected.search(f"{target}Unrelated::case")
    smoke_selection = re.search(r"--timeout 90 -R '([^']+)'", native_job)
    assert smoke_selection is not None
    smoke_selected = re.compile(smoke_selection.group(1))
    assert smoke_selected.fullmatch("HoroVulkanCommandExecutionSmoke")
    assert smoke_selected.fullmatch("HoroVulkanVfxGpuParity")
    assert not smoke_selected.fullmatch("HoroVulkanVfxGpuBudget")
    assert not selected.search("UnrelatedTests::case")
    canvas = workflow_step(native_job, "Verify packaged Vulkan canvas interfaces and scale rollback")
    assert "HORO_VULKAN_UI_PAINT_ASSET_ROOT" in canvas
    assert "--no-tests=error" in canvas
    assert "Packaged Vulkan sampled canvas binds|Application Vulkan UI package binds" in canvas
    assert "A rejected Camera canvas scale preserves" in canvas
    editor = workflow_step(native_job, "Qualify the real Vulkan GUI and WSI pair")
    assert 'HORO_VULKAN_UI_PAINT_ASSET_ROOT="$HORO_EDITOR_VULKAN_ASSET_ROOT"' in editor
    assert "HoroEditorVulkanPresentationSmoke::" in editor
    assert "continue-on-error" not in shader_qualification_steps(native_job)
    tests_cmake = (ROOT / "tests/CMakeLists.txt").read_text(encoding="utf-8")
    assert "add_test(NAME HoroVulkanCommandExecutionSmoke COMMAND HoroVulkanCommandExecutionSmoke)" in tests_cmake
    assert 'add_test(NAME HoroVulkanVfxGpuParity COMMAND HoroVulkanCommandExecutionSmoke "[vfx-parity]")' in tests_cmake
    assert 'FAIL_REGULAR_EXPRESSION "Validation Error;VUID-"' in tests_cmake


def test_network_core_workflow_keeps_the_portable_cli_profile_isolated() -> None:
    name = "ci-network-core"
    configuration = preset("configurePresets", name)
    assert configuration["inherits"] == "ci-network-base"
    assert configuration["cacheVariables"]["HORO_NETWORK_CORE_ONLY"] == "ON"
    assert configuration["cacheVariables"]["HORO_BUILD_NETWORK_GNS"] == "OFF"
    assert preset("buildPresets", name)["configurePreset"] == name
    tests = preset("testPresets", name)
    assert tests["configurePreset"] == name
    assert tests["inherits"] == "ci-test-base"
    assert tests["output"]["outputJUnitFile"].endswith("/ci-network-core/ctest.xml")
    assert preset("workflowPresets", name)["steps"] == [
        {"type": kind, "name": name} for kind in ("configure", "build", "test")
    ]
    assert "run: cmake --workflow --preset ci-network-core" in WORKFLOW
    assert "run: node --test tests/javascript/network-changes.test.js" in WORKFLOW


def test_required_checks_and_sdl_composition_are_preserved() -> None:
    assert "name: Test · ${{ matrix.name }}" in WORKFLOW
    assert "name: Linux / GCC" in WORKFLOW
    assert "name: macOS / Clang" in WORKFLOW
    assert "profile: native-tests-v1" in WORKFLOW
    assert preset("configurePresets", "ci-native-debug")["binaryDir"] == "${sourceDir}/build/ci"
    windows = preset("configurePresets", "ci-windows-debug")
    assert windows["cacheVariables"]["HORO_BUILD_INPUT_SDL3"] == "ON"
    assert windows["inherits"] == "ci-headless"
    headless = preset("configurePresets", "ci-headless")["cacheVariables"]
    assert headless["HORO_BUILD_AUDIO_SDL3"] == "OFF"
    assert headless["HORO_BUILD_EDITOR_GUI"] == "OFF"
    assert not (ROOT / ".github/workflows/ci-network-gns.yml").exists()
    assert targets("HORO_CI_NETWORK_TARGETS") == {"HoroNetworkTransportGnsTests", "HoroNetworkApiPublicHeaderConsumer"}
    assert preset("buildPresets", "ci-network-gns")["targets"] == ["HoroCiNetworkGnsChecks"]
    assert preset("testPresets", "ci-network-gns")["filter"]["include"]["label"] == "^gns$"
    network = preset("configurePresets", "ci-network-base")["cacheVariables"]
    assert network["HORO_BUILD_PHYSICS_NATIVE"] == "OFF"
    assert network["HORO_BUILD_NAVIGATION_RECAST_DETOUR"] == "OFF"
    assert preset("configurePresets", "ci-network-disabled")["cacheVariables"]["HORO_VERIFY_NETWORK_DISABLED"] == "ON"
    sonar = (ROOT / ".github/workflows/sonar.yml").read_text(encoding="utf-8")
    assert "name: SonarCloud" in sonar
    assert "ctest --preset sonar" in sonar
    assert not re.search(r"^\s+build/sonar/tests/", sonar, re.M)
    assert preset("configurePresets", "sonar")["cacheVariables"]["HORO_CI_SONAR_COVERAGE"] == "ON"


def test_closed_pr_cleanup_is_scoped_to_same_repository_runs() -> None:
    cleanup = (ROOT / ".github/workflows/cancel-closed-pr.yml").read_text(encoding="utf-8")
    assert "pull_request_target:" not in cleanup
    assert "pull_request:" in cleanup
    assert "if: github.event.pull_request.head.repo.id == github.event.repository.id" in cleanup
    assert "permissions: {}" in cleanup
    assert "types: [closed]" in cleanup
    assert "actions: write" in cleanup
    assert "actions/checkout" not in cleanup
    assert "contents: read" not in cleanup
    assert "run.id !== context.runId" in cleanup
    assert "run.created_at <= pr.closed_at" in cleanup
    assert "run.event === 'pull_request'" in cleanup
    assert "await cancelClosedPrRuns" in cleanup


def test_installed_manifest_source_suite_runs_for_sonar() -> None:
    assert "HoroConfiguredEditorUpdateBackendTests" in targets("HORO_SONAR_EDITOR_TARGETS")


def test_instrumented_render_graph_pane_runs_for_sonar() -> None:
    test_targets = (ROOT / "tests/CMakeLists.txt").read_text(encoding="utf-8")
    assert "target_sources(HoroGlobalDockPanelRenderTests PRIVATE unit/editor/RenderGraphInspectionPaneTests.cpp" in test_targets
    assert preset("configurePresets", "sonar")["inherits"] == "ci-linux-debug"
    assert preset("configurePresets", "ci-linux-debug")["inherits"] == "ci-native-debug"
    assert preset("configurePresets", "ci-native-debug")["cacheVariables"]["HORO_BUILD_EDITOR_GUI"] == "ON"


def test_windows_restore_allocation_sweep_has_mandatory_release_coverage() -> None:
    build = re.search(r"        id: mcp_release_build\n(.*?)(?=\n      - name:|\Z)", WORKFLOW, re.S)
    assert build
    assert "--target HoroMcpSessionTests HoroRuntimeSaveRestoreTransactionTests" in build.group(1)
    test = re.search(r"      - name: Test Windows Release restore allocation qualification\n(.*?)(?=\n      - name:|\Z)", WORKFLOW, re.S)
    assert test
    assert "!cancelled()" in test.group(1)
    assert "steps.mcp_release_build.outcome == 'success'" in test.group(1)
    assert "--no-tests=error --timeout 90 -R '^HoroRuntimeSaveRestoreTransactionTests::'" in test.group(1)
    assert "continue-on-error" not in test.group(1)
    assert "--output-junit build/ci-audio-release/restore-ctest.xml" in test.group(1)
    assert "            build/ci-audio-release/restore-ctest.xml" in WORKFLOW


def test_prefab_metrics_debug_selection_retains_mandatory_release_allocation_proof() -> None:
    assert "HoroPrefabMetricsTests" in targets("HORO_CI_WINDOWS_TARGETS")
    native = workflow_job("test")
    build = native.split("id: mcp_release_build", 1)[1].split("\n      - name:", 1)[0]
    assert "HoroPrefabMetricsTests" in build
    test = native.split("- name: Test Windows Release Prefab metrics allocation qualification", 1)[1]
    test = test.split("\n      - name:", 1)[0]
    for required in ("!cancelled()", "runner.os == 'Windows'", "steps.mcp_release_build.outcome == 'success'",
                     "--no-tests=error", "'^HoroPrefabMetricsTests::'", "--output-junit prefab-metrics-ctest.xml"):
        assert required in test
    assert "continue-on-error" not in test


def test_windows_material_binding_has_tests_and_owned_consumer() -> None:
    cmake = (ROOT / "tests/CMakeLists.txt").read_text(encoding="utf-8")
    for target in ("HoroMaterialBindingTests", "HoroMaterialBindingPublicHeaderConsumer"):
        assert target in targets("HORO_CI_WINDOWS_TARGETS")
        assert f"add_executable({target}" in cmake
    registry = (ROOT / "cmake/HoroPublicHeaderOwnership.cmake").read_text(encoding="utf-8")
    for header in ("MaterialBinding.h", "MaterialBindingBackend.h", "MaterialBindingErrors.h"):
        assert registry.count(f"Horo/Runtime/Render/{header}") == 1
    assert "        HoroMaterialBindingTests\n" in cmake

def test_animation_graph_has_windows_execution_and_sonar_consumer_closure() -> None:
    tests_cmake = (ROOT / "tests/CMakeLists.txt").read_text(encoding="utf-8")
    animation_tests = (ROOT / "tests/cmake/HoroAnimationCoreTests.cmake").read_text(encoding="utf-8")
    assert tests_cmake.index("include(cmake/HoroAnimationCoreTests.cmake)") < tests_cmake.index(
        "cmake_language(DEFER CALL horo_finalize_ci_suites)")
    for target in ("HoroAnimationApiTests", "HoroAnimationGraphPublicHeaderConsumer"):
        assert target in targets("HORO_CI_WINDOWS_TARGETS")
        assert f"add_executable({target}" in animation_tests
    assert 'LABELS "unit;animation;headless;public_headers;ci-windows"' in animation_tests
    for source in ("AnimationGraphTests.cpp", "AnimationGraphBindingTests.cpp", "AnimationGraphSourceTests.cpp"):
        assert f"unit/runtime/animation/{source}" in animation_tests

def test_windows_save_timeout_diagnostics_preserve_the_original_gate_and_artifacts() -> None:
    def step(name: str) -> str:
        match = re.search(rf"      - name: {re.escape(name)}\n(.*?)(?=\n      - name:|\Z)", WORKFLOW, re.S)
        assert match is not None, f"Missing workflow step: {name}"
        return match.group(1)

    provenance_name = "Record Windows Save allocation diagnostic provenance"
    artifact_name = "Upload Windows Save allocation diagnostics"
    provenance, artifact, debug = step(provenance_name), step(artifact_name), step("Test Debug")
    assert WORKFLOW.index(provenance_name) < WORKFLOW.index("- name: Test Debug")
    assert WORKFLOW.index(artifact_name) > WORKFLOW.index("- name: Test Debug")
    for content in (provenance, artifact):
        assert "runner.os == 'Windows'" in content
        assert "steps.debug_build.outcome == 'success'" in content
    assert "always()" in artifact
    assert "source = (git rev-parse HEAD)" in provenance
    assert "$env:GITHUB_RUN_ID" in provenance
    assert "$env:GITHUB_RUN_ATTEMPT" in provenance
    assert "missing = $true" in provenance
    assert "symbolMatch = 'unverified;" in provenance
    assert "stackCapture = 'not performed;" in provenance
    assert 'run: ctest --preset "${{ matrix.preset }}"' in debug
    assert not any(option in debug for option in ("--timeout", "--repeat", "continue-on-error"))
    windows = preset("testPresets", "ci-windows-debug")
    assert preset("configurePresets", windows["configurePreset"])["binaryDir"] == "${sourceDir}/build/ci"
    assert windows["execution"] == {"jobs": 4, "timeout": 90}
    assert windows["output"]["outputJUnitFile"] == "${sourceDir}/build/ci/ctest.xml"
    assert "build/ci/ctest.xml" in artifact
    assert "build/ci/Testing/Temporary/LastTest.log" in artifact
    for extension in ("exe", "pdb"):
        assert f"build/ci/tests/HoroRuntimeSaveSlotLifecycleTests.{extension}" in provenance
        assert f"build/ci/tests/HoroRuntimeSaveSlotLifecycleTests.{extension}" in artifact
    assert "${{ runner.temp }}/save-allocation-diagnostics/provenance.json" in artifact
    assert "save-allocation-Windows-${{ github.sha }}-${{ github.run_attempt }}" in artifact
    assert "actions/upload-artifact@043fb46d1a93c77aae656e7c1c64a875d1fc6a0a" in artifact


def test_terrain_render_qualification_has_build_discovery_and_compile_consumer_closure() -> None:
    tests_cmake = (ROOT / "tests/CMakeLists.txt").read_text(encoding="utf-8")
    test_target = "HoroTerrainRenderIntegrationTests"
    consumer = "HoroTerrainRenderIntegrationPublicHeaderConsumer"
    assert TERRAIN_RENDER_TARGETS <= targets("HORO_CI_WINDOWS_TARGETS")
    assert f"add_executable({test_target}" in tests_cmake
    assert f'horo_register_catch_test({test_target} LABELS "unit;terrain;renderer;headless;lifecycle")' in tests_cmake
    assert f"target_sources({consumer} PRIVATE support/TerrainRenderIntegrationPublicHeaderConsumer.cpp)" in tests_cmake
    boundaries = (ROOT / "cmake/HoroTargetBoundaries.cmake").read_text(encoding="utf-8")
    assert 'add_library("${consumer_target}" OBJECT ${generated_sources})' in boundaries
    ownership = (ROOT / "cmake/HoroPublicHeaderOwnership.cmake").read_text(encoding="utf-8")
    assert "horo_configure_target_header_boundary(HoroTerrainRenderIntegration PUBLIC_HEADERS" in ownership
    direct_tests = re.search(r"set_property\(TEST\s+(.*?)\s+APPEND PROPERTY LABELS ci-windows\)", SUITES, re.S)
    assert direct_tests is not None
    assert consumer not in direct_tests.group(1).split()
    assert 'if(target IN_LIST HORO_CI_WINDOWS_TARGETS)\n        list(APPEND ARG_LABELS ci-windows)' in SUITES


def test_vfx_extraction_has_execution_and_owned_compile_consumer_closure() -> None:
    tests_cmake = (ROOT / "tests/CMakeLists.txt").read_text(encoding="utf-8")
    closure = targets("HORO_CI_WINDOWS_TARGETS")
    assert "HoroVfxRenderExtractionTests" in closure
    assert 'horo_register_catch_test(HoroVfxRenderExtractionTests LABELS "unit;vfx;renderer;headless")' in tests_cmake
    assert "unit/runtime/vfx/VfxRenderExtractionTests.cpp" in tests_cmake
    for consumer in ("HoroVfxApiPublicHeaderConsumer", "HoroRenderApiPublicHeaderConsumer",
                     "HoroRenderFrontendPublicHeaderConsumer", "HoroRuntimeScenePublicHeaderConsumer"):
        assert consumer in closure
    boundaries = (ROOT / "cmake/HoroTargetBoundaries.cmake").read_text(encoding="utf-8")
    assert 'add_library("${consumer_target}" OBJECT ${generated_sources})' in boundaries
    assert "support/VfxWorldPublicHeaderConsumer.cpp" in tests_cmake
    assert "support/RenderGraphWorkloadPublicHeaderConsumer.cpp" in tests_cmake


def test_windows_trigger_migration_builds_real_runtime_and_cook_oracles() -> None:
    tests_cmake = (ROOT / "tests/CMakeLists.txt").read_text(encoding="utf-8")
    closure = targets("HORO_CI_WINDOWS_TARGETS")
    assert {"HoroPhysicsTests", "HoroPhysicsTriggerVolumeHostTests", "HoroRuntimeSceneCellPayloadTests",
            "HoroWorldCookIntegrationTests", "HoroSceneRuntimeConversionTests",
            "HoroPhysicsTriggerVolumeHostContractConsumer", "HoroTriggerVolumeConversionPublicHeaderConsumer"} <= closure
    for source in ("unit/runtime/physics/PhysicsTriggerVolumeRuntimeTests.cpp",
                   "unit/runtime/physics/RuntimeSceneBaselinePhysicsTests.cpp",
                   "unit/application/PhysicsTriggerVolumeHostTests.cpp"):
        assert source in tests_cmake
    for consumer in ("HoroPhysicsTriggerVolumeHostContractConsumer", "HoroTriggerVolumeConversionPublicHeaderConsumer"):
        registration = re.search(rf'set_tests_properties\({consumer} PROPERTIES LABELS "([^"]+)"\)', tests_cmake)
        assert registration is not None
        assert "ci-windows" in registration.group(1).split(";")


def test_vulkan_shader_qualification_keeps_material_packing_and_native_transform_draws() -> None:
    shader_workflow = workflow_job("shaders")
    assert not (ROOT / ".github/workflows/vulkan-shader.yml").exists()
    assert "ubuntu-26.04" in shader_workflow
    assert "windows-2022" in shader_workflow
    flat_targets = {"HoroMaterialBindingPublicHeaderConsumer", "HoroMultiviewSceneExtractionPublicHeaderConsumer"}
    expected_targets = {"HoroRenderVulkanTests", "HoroMaterialBindingTests", "HoroPipelineCacheTests",
                        "HoroShaderPermutationTests", "HoroMultiviewSceneExtractionTests", "HoroXRApiTests", "HoroXRCoreTests",
                        "HoroXROpenXRTests"} | flat_targets
    build_targets = re.search(r"cmake --build build/ci --target\s+(.*?) --parallel 2", shader_workflow, re.S)
    assert build_targets is not None
    expected_targets |= {"HoroRenderGraphTests", "HoroRenderGraphWorkloadTests", "HoroRenderFrontendTests", "HoroRenderBackendRegistryTests",
                         "HoroUiRenderIntegrationTests", "HoroTerrainRenderIntegrationTests",
                         "HoroVfxRenderFrontendIntegrationTests", "HoroXROpenXRHostInterfaceConsumer",
                         "HoroGpuParticleSimulatorTests", "HoroVfxGpuSimulationTests", "HoroVfxGpuGraphTests",
                         "HoroVfxGpuVulkanReflectionTests", "HoroVfxGpuVulkanToolchainTests", "HoroVfxGpuVulkanCookTests"}
    assert set(build_targets.group(1).split()) == expected_targets
    regression = workflow_step(shader_workflow, "Run Vulkan native-call and lifecycle regressions")
    test_selection = re.search(r"ctest --test-dir build/ci .*?\s+-R '([^']+)'", regression, re.S)
    assert test_selection is not None
    selected = re.compile(test_selection.group(1))
    for target in expected_targets - flat_targets - {"HoroXROpenXRHostInterfaceConsumer"}:
        assert selected.search(f"{target}::representative case") is not None
        assert selected.search(f"Unrelated{target}::representative case") is None
    for target in flat_targets:
        assert selected.fullmatch(target) is not None
        assert selected.search(f"{target}Extra") is None
    assert "--no-tests=error" in shader_workflow
    assert "VulkanTransform.vert" in shader_workflow
    assert "VulkanTransform.frag" in shader_workflow
    assert "HORO_VULKAN_TRANSFORM_VERTEX" in shader_workflow
    assert "'[native-smoke]'" in shader_workflow
    assert "continue-on-error" not in shader_qualification_steps(shader_workflow)


def test_vulkan_editor_qualification_uses_locked_cook_and_real_matching_composition() -> None:
    job = workflow_job("shaders")
    job += (ROOT / ".github/actions/cook-vulkan-viewport/action.yml").read_text(encoding="utf-8")
    assert 'HoroEditorVulkanShaderCook" --describe-tools' in job
    assert "${archive_digest#sha256:}" in job
    assert "verify-shader-tool" in job
    assert '--relative-path "$executable_relative_path" --sha256 "$executable_digest"' in job
    assert "sha256sum --check" in job
    assert "HORO_EDITOR_VULKAN_ASSET_ROOT" in job
    assert "assets/shaders/editor/viewport.hlsl" in job
    assert "HoroEditorVulkanPresentationSmoke::" in job
    assert "xvfb-run -a ctest" in job
    assert "Vulkan translation units missing from the actual compile database" in job
    assert "Validation (Error|Warning)|VUID-" in job
    assert "catalog.tsv" in job
    assert "HoroEditorAssetRoot-Debug.txt" in job
    apps = (ROOT / "apps/CMakeLists.txt").read_text(encoding="utf-8")
    assert 'include("${CMAKE_CURRENT_SOURCE_DIR}/HoroEditor/cmake/Host.cmake")' in apps
    editor = (ROOT / "apps/HoroEditor/cmake/Host.cmake").read_text(encoding="utf-8")
    assert "HoroEditorAssetRoot-$<CONFIG>.txt" in editor


def test_debug_cache_checkpoint_precedes_auxiliary_builds_and_has_one_writer() -> None:
    native = workflow_job("test")
    first = native.index("name: Checkpoint main Debug compiler cache")
    auxiliary = native.index("name: Configure Metal shader and presentation tests")
    last = native.index("name: Checkpoint complete dependency sources")
    assert native.index("name: Build Debug") < first < auxiliary < last
    debug_checkpoint = native[first:auxiliary]
    assert "dependency-ready: 'false'" in debug_checkpoint
    dependency_checkpoint = native[last:native.index("name: Prepare Windows mixer allocation diagnostics")]
    assert "compiler-ready: 'false'" in dependency_checkpoint
    assert "steps.xr_configure.outcome == 'success'" in dependency_checkpoint
    action = (ROOT / ".github/actions/save-native-cache/action.yml").read_text(encoding="utf-8")
    assert "github.ref == 'refs/heads/main' && inputs.compiler-ready == 'true'" in action


def test_native_primary_budget_preserves_backend_and_auxiliary_boundaries() -> None:
    native = workflow_job("test")
    primary = native.split("name: Restore dependency and compiler caches", 1)[1].split("- name:", 1)[0]
    auxiliary = native.split("name: Restore auxiliary compiler variants", 1)[1].split("- name:", 1)[0]
    assert "profile: native-tests-v1" in primary
    assert "max-size: ${{ matrix.launcher == 'ccache' && '3G' || '2G' }}" in primary
    assert "profile: native-variants-v1" in auxiliary
    assert "max-size: 2G" in auxiliary
    assert "max-size: 2G" in workflow_job("shaders")
    sonar = (ROOT / ".github/workflows/sonar.yml").read_text(encoding="utf-8")
    assert "CCACHE_MAXSIZE: 2G" in sonar


def test_parallel_ctest_preserves_suite_selection_and_bounds_runner_work() -> None:
    assert preset("configurePresets", "ci-native-debug")["cacheVariables"]["HORO_CI_ISOLATE_TEST_EXECUTABLES"] == "ON"
    assert preset("configurePresets", "ci-windows-debug")["cacheVariables"]["HORO_CI_ISOLATE_TEST_EXECUTABLES"] == "ON"
    for name, workers in (("ci-linux-debug", 4), ("ci-macos-debug", 3), ("ci-windows-debug", 4)):
        assert preset("testPresets", name)["execution"]["jobs"] == workers
    assert preset("testPresets", "sonar")["execution"]["jobs"] == 4
    assert preset("testPresets", "ci-linux-debug")["filter"] == {"exclude": {"label": "gui|tooling"}}
    assert preset("testPresets", "ci-macos-debug")["filter"] == {"exclude": {"label": "gui|tooling"}}
    assert preset("testPresets", "ci-windows-debug")["filter"] == {"include": {"label": "^ci-windows$"}}
    assert preset("testPresets", "sonar")["filter"] == {"include": {"label": "^sonar-coverage$"}}


def test_windows_parallel_tests_require_native_fixture_isolation_qualification() -> None:
    native = workflow_job("test")
    marker = "- name: Verify Windows CTest fixture isolation"
    qualification = native.split(marker, 1)[1].split("\n      - name:", 1)[0]
    assert "if: runner.os == 'Windows'" in qualification
    assert "pytest==9.0.3" in qualification
    assert "tests/python/test_ci_case_isolation.py" in qualification
    assert "-k 'test_generated_suite_properties_preserve_contracts_and_control_concurrency or test_case_' -q" in qualification
    assert "timeout-minutes: 5" in qualification
    assert "continue-on-error" not in qualification
    assert native.index(marker) < native.index("- name: Configure Debug") < native.index("- name: Test Debug")


def test_pr_bursts_bound_matrix_width_without_dropping_platforms() -> None:
    assert "max-parallel: 2" in workflow_job("test")
    assert "max-parallel: 1" in workflow_job("shaders")
    android = (ROOT / ".github/workflows/android-package.yml").read_text(encoding="utf-8")
    assert "max-parallel: 1" in android
    profile_matrix = android.split("      matrix:\n        include:\n", 1)[1].split("    steps:", 1)[0]
    rows = [row.split() for row in profile_matrix.split("          - profile: ")[1:]]
    quest = "qualification-openxr-quest-development"
    assert rows == [
        ["qualification-openxr-quest-projection-development", "rendererSessionProbe:", "true", "frameProbe:", "true"],
        [quest, "rendererSessionProbe:", "true"], [quest, "sessionProbe:", "true"],
        ["qualification-debug"], ["qualification-release"], ["qualification-vulkan-development"],
        ["qualification-openxr-development"], [quest],
    ]
    assert preset("buildPresets", "ci-audio-release")["jobs"] == 2
    assert preset("testPresets", "ci-audio-release")["execution"]["jobs"] == 1


def test_linux_linker_is_explicit_and_bounded_without_changing_other_platforms() -> None:
    assert PRESETS["cmakeMinimumRequired"] == {"major": 3, "minor": 29, "patch": 0}
    linux = preset("configurePresets", "ci-linux-debug")["cacheVariables"]
    assert linux["CMAKE_LINKER_TYPE"] == "LLD"
    for kind in ("EXE", "SHARED", "MODULE"):
        assert linux[f"CMAKE_{kind}_LINKER_FLAGS"] == "-Wl,--threads=2"
    for name in ("ci-base", "ci-native-debug", "ci-macos-debug", "ci-windows-debug"):
        assert "CMAKE_LINKER_TYPE" not in preset("configurePresets", name)["cacheVariables"]


def test_metal_hardware_queue_requires_the_complete_verified_runtime_selection() -> None:
    producer = workflow_job("macos-build")
    hardware = workflow_job("macos-metal")
    assert "runs-on: macos-latest" in producer
    assert "max-parallel: 1" in producer
    assert "needs: [macos-build, macos-build-main]" in hardware
    assert "needs: test" not in hardware
    assert "name: Test · macOS / Clang" in hardware
    assert "timeout-minutes: 15" in hardware
    assert "head.repo.full_name == github.repository" in hardware
    assert "actions: read" in hardware
    assert "packages: write" not in hardware
    assert "Require the complete macOS producer to succeed" in hardware
    assert "'ubuntu-slim'" in hardware
    assert "exit 1" in hardware
    assert "metal_test_bundle.py consume" in hardware
    assert "cmake --build" not in hardware
    assert "--artifact-id" in hardware
    assert "--artifact-digest" in hardware


def test_only_canonical_main_macos_producer_publishes_shared_compiler_cache() -> None:
    producer, main = workflow_job("macos-build"), workflow_job("macos-build-main")
    assert "packages: read" in producer
    assert "packages: write" not in producer
    assert "packages: write" in main
    assert "github.ref == 'refs/heads/main'" in main
    assert "steps: *native_steps" in producer
    assert "steps: *native_steps" in main
    assert "cancel-in-progress: false" in main
    assert "concurrency:" not in producer


def test_metal_routing_has_one_runner_setting_and_preserves_fork_and_producer_guards() -> None:
    hardware = workflow_job("macos-metal")
    routing = re.search(r"^    runs-on: (.+)$", hardware, re.M).group(1)
    assert routing.startswith("${{ (needs.macos-build.result == 'success' || needs.macos-build-main.result == 'success') && (")
    assert routing.endswith("|| 'ubuntu-slim' }}")
    assert "inputs." not in routing
    assert "vars.HORO_MACOS_METAL_RUNNER != ''" in routing
    assert "github.event.pull_request.head.repo.full_name == github.repository" in routing
    assert "vars.HORO_MACOS_METAL_RUNNER || 'macos-latest'" in routing
    assert "Report native Metal device" not in hardware
    assert "metal_test_bundle.py consume" in hardware


def test_macos_sdk_runs_each_script_module_host_and_archives_its_results() -> None:
    job = workflow_job("reference-sdk-macos-x64")
    script = workflow_bash_script(workflow_step(job, "Validate script module adapters and host lifecycle"))
    local = (ROOT / "tests/cmake/RunCrossModuleQualification.cmake").read_text(encoding="utf-8")
    for suite in ("HoroScriptModuleRuntimeAdapterTests", "HoroModuleScriptHeadlessTests",
                  "HoroModuleScriptProductHostTests", "HoroModuleScriptCliTests"):
        assert suite in script and suite in local
    assert '--target "${suites[@]}"' in script
    assert 'for suite in "${suites[@]}"' in script
    assert '--no-tests=error' in script and '-R "^${suite}::"' in script
    assert '--output-junit "script-module-${suite}.xml"' in script
    upload = workflow_step(job, "Preserve SDK qualification results")
    assert "build/ci/reference-sdk-ctest.xml" in upload
    assert "build/ci/script-module-*.xml" in upload


def test_reference_sdk_qualifies_generated_projects_on_desktop_hosts() -> None:
    job = workflow_job("reference-sdk-macos-x64")
    macos = workflow_step(job, "Validate reference packages and native lifecycle")
    registry = (ROOT / "tests/CMakeLists.txt").read_text(encoding="utf-8")
    windows = re.search(r"set_property\(TEST HoroExtensionSdkExternalConsumerTest ([^)]+)\)", registry)
    assert windows and "APPEND PROPERTY LABELS ci-windows" in windows[1]
    local = (ROOT / "tests/cmake/RunCrossModuleQualification.cmake").read_text(encoding="utf-8")
    for suite in ("HoroExtensionScaffoldsTest", "HoroExtensionAuthorCiTest", "HoroExtensionAbiCConsumer"):
        assert suite in macos and suite in windows[1] and suite in local
    target = re.search(r"add_custom_target\(HoroReferenceExtensionQualification DEPENDS ([^)]+)\)", registry)
    assert target
    for dependency in ("HoroPackagedExtensionActivation", "HoroExtensionAuthorCiStage", "HoroExtensionAbiCConsumer"):
        assert dependency in target[1]


def test_reference_sdk_uses_the_author_junit_interpreter() -> None:
    job = workflow_job("reference-sdk-macos-x64")
    setup = workflow_step(job, "Setup SDK author Python")
    install = workflow_step(job, "Install SDK author dependency")
    configure = workflow_step(job, "Configure reference SDK host")
    assert job.index(setup) < job.index(install) < job.index(configure)
    assert "actions/setup-python@" in setup
    assert "python -m pip install" in install and "defusedxml==0.7.1" in install
    assert 'HORO_QUALIFICATION_PYTHON=$(command -v python)' in install
    assert '-DPython3_EXECUTABLE="$HORO_QUALIFICATION_PYTHON"' in configure
