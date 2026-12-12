"""Find feature-level controls that bypass the editor's shared metadata hooks."""
from __future__ import annotations

from collections import Counter
from pathlib import Path
import re

import pytest

ROOT = Path(__file__).resolve().parents[2]
EDITOR = ROOT / "src/editor"

# Keep line breaks when masking C++ comments and literals, including raw string delimiters.
_NON_CODE = re.compile(
    r'//(?:\\\n|[^\n])*|/\*.*?\*/'
    r'|R"(?P<tag>[^ ()\\\t\r\n]{0,16})\(.*?\)(?P=tag)"'
    r'|"(?:\\.|[^"\\])*"'
    r"|(?<!\w)'(?:\\.|[^'\\\n])*'",
    re.DOTALL,
)
_CONTROL = re.compile(
    r"\bImGui\s*::\s*(?P<widget>"
    r"(?:Small|Invisible|Arrow|Image|Radio|Color)?Button|Checkbox(?:Flags)?|Selectable|ListBox|"
    r"Begin(?:Combo|ListBox|Menu|TabItem)|Combo|MenuItem|CollapsingHeader|TreeNode(?:Ex)?|"
    r"InputText(?:Multiline|WithHint)?|TextLink(?:OpenURL)?|Color(?:Picker|Edit)[34]|"
    r"(?:Input|V?Slider|Drag)(?:Float[234]?|Double|Int[234]?|ScalarN?|FloatRange2|IntRange2|Angle)"
    r")\s*\("
)


def control_calls(text: str) -> list[tuple[str, int]]:
    """Match qualified widget calls outside comments and string literals."""
    masked = _NON_CODE.sub(lambda match: " " + "\n" * match[0].count("\n"), text)
    return [(match["widget"], masked.count("\n", 0, match.start()) + 1) for match in _CONTROL.finditer(masked)]


def inventory(editor: Path) -> dict[str, list[tuple[str, int]]]:
    sites = {}
    for folder in ("screens", "modals"):
        for path in sorted((editor / folder).rglob("*")):
            if path.suffix not in {".cpp", ".h", ".hpp", ".inl", ".cc", ".cxx", ".hh", ".hxx"}:
                continue
            calls = control_calls(path.read_text(encoding="utf-8"))
            if calls:
                sites[path.relative_to(editor).as_posix()] = calls
    return sites


# Existing calls pending semantic review. These are counts per widget and file, not blanket file exemptions.
LEGACY_CALLS = {
    "modals/asset_import/AssetImportModalPresentation.cpp": {"InvisibleButton": 2},
    "modals/asset_import/AssetImportModalPresentationDetails.cpp": {"TreeNodeEx": 1},
    "modals/build_release/BuildReleaseModal.cpp": {"TreeNodeEx": 1},
    "modals/save_load/SaveLoadManagerModal.cpp": {"Selectable": 1},
    "modals/settings/SettingsModalExtensions.cpp": {"Button": 2, "InputTextWithHint": 2, "InvisibleButton": 1},
    "modals/settings/SettingsModalNavigation.cpp": {"InvisibleButton": 1},
    "modals/settings/SettingsModalPluginDetails.cpp": {"Button": 3},
    "modals/settings/SettingsModalPluginList.cpp": {"InputTextWithHint": 1, "InvisibleButton": 1},
    "modals/settings/SettingsModalPluginShared.cpp": {"Button": 2},
    "screens/project_creation/ProjectCreationView.cpp": {"Checkbox": 1, "InvisibleButton": 3},
    "screens/welcome/WelcomeView.cpp": {"InvisibleButton": 1},
    "screens/workspace/EditorWorkspaceView.cpp": {"InvisibleButton": 5},
    "screens/workspace/ai/queries/EnvironmentQueryAuthoringView.cpp": {"BeginCombo": 1, "InputDouble": 2, "InputScalarN": 1, "Selectable": 1},
    "screens/workspace/ai/queries/EnvironmentQueryGameplayTestView.cpp": {"BeginCombo": 1, "InputDouble": 1, "InputScalar": 2, "InputText": 1, "Selectable": 2},
    "screens/workspace/extensions/activity/ExtensionActivityPlot.cpp": {"Button": 1},
    "screens/workspace/extensions/activity/ExtensionActivityView.cpp": {"InvisibleButton": 1},
    "screens/workspace/panels/game/GameAgentInspection.cpp": {"CollapsingHeader": 1},
    "screens/workspace/panels/global_dock/GlobalDockPaneChrome.cpp": {"InvisibleButton": 1},
    "screens/workspace/panels/global_dock/panes/asset_browser/AssetBrowserToolbar.cpp": {"InputTextWithHint": 1, "InvisibleButton": 4},
    "screens/workspace/panels/global_dock/panes/asset_browser/commands/AssetBrowserDialogs.cpp": {"BeginCombo": 1, "Selectable": 1},
    "screens/workspace/panels/global_dock/panes/asset_browser/grid/AssetBrowserGrid.cpp": {"InvisibleButton": 2},
    "screens/workspace/panels/global_dock/panes/audio/GlobalDockAudioPane.cpp": {"InvisibleButton": 1},
    "screens/workspace/panels/global_dock/panes/build_output/GlobalDockBuildOutputPane.cpp": {"InvisibleButton": 1},
    "screens/workspace/panels/global_dock/panes/console/GlobalDockConsolePane.cpp": {"InvisibleButton": 2},
    "screens/workspace/panels/global_dock/panes/performance/GlobalDockPerformancePane.cpp": {"InvisibleButton": 1},
    "screens/workspace/panels/global_dock/panes/physics/GlobalDockPhysicsPane.cpp": {"InvisibleButton": 1},
    "screens/workspace/panels/hierarchy/HierarchyPanelView.cpp": {"InputText": 1, "InputTextWithHint": 1, "InvisibleButton": 6},
    "screens/workspace/panels/input_mapping/InputMappingView.cpp": {"Selectable": 1},
    "screens/workspace/panels/inspector/InspectorPanel.cpp": {"InvisibleButton": 1},
    "screens/workspace/panels/viewport/ViewportOverlay.cpp": {"InvisibleButton": 2},
    "screens/workspace/panels/viewport/ViewportSurfacePresentation.cpp": {"InvisibleButton": 1},
    "screens/workspace/pcg/preview/PCGPreviewView.cpp": {"InvisibleButton": 1},
    "screens/workspace/terrain/viewport/TerrainViewportToolGesture.cpp": {"InvisibleButton": 1},
    "screens/workspace/ui_canvas/UiCanvasDocumentView.cpp": {"InvisibleButton": 1},
}


def additions(sites: dict[str, list[tuple[str, int]]]) -> list[str]:
    """Report all candidate lines for each increase, since call order can change."""
    findings = []
    for path, calls in sites.items():
        current = Counter(name for name, _ in calls)
        for widget, extra in (current - Counter(LEGACY_CALLS.get(path, {}))).items():
            lines = ", ".join(str(line) for name, line in calls if name == widget)
            findings.append(f"src/editor/{path} lines {lines} — {extra} additional ImGui::{widget} call(s)")
    return findings


def test_feature_controls_use_shared_metadata() -> None:
    sites = inventory(EDITOR)
    for folder in ("screens", "modals"):
        assert (EDITOR / folder).is_dir()
    for path, calls in sites.items():
        for widget, line in calls:
            print(f"src/editor/{path}:{line} ImGui::{widget}")
    issues = additions(sites)
    assert not issues, (
        "Use shared controls that publish metadata. See docs/guides/editor-control-metadata.md.\n" + "\n".join(issues)
    )


def test_control_inventory_distinguishes_code_and_text() -> None:
    source = r'''
// ImGui::Button("not code")
/* ImGui::InputFloat("also ignored") */
constexpr auto label = R"help("ImGui::RadioButton()" )help";
const auto hint = "ImGui::Checkbox(\"Debug\")";
auto thousands = 1'000;
ImGui /* UI */ :: InputTextWithHint
   (id, hint, buffer, size);
::ImGui::Button("ImGui::SliderInt(");
Ui::Button(props);
ImGui::IsItemFocused();
'''
    assert control_calls(source) == [("InputTextWithHint", 7), ("Button", 9)]


@pytest.mark.parametrize("widget", ["RadioButton", "ColorEdit3", "SliderFloat4", "BeginCombo", "InputScalarN"])
def test_new_bypass_reports_file_widget_and_line(widget: str) -> None:
    path = "screens/Panel.cpp"
    report = additions({path: control_calls(f"\nImGui::{widget}(value);")})
    assert len(report) == 1
    assert f"{path} lines 2" in report[0] and widget in report[0]


def test_an_existing_bypass_does_not_exempt_the_file() -> None:
    path, counts = next(iter(LEGACY_CALLS.items()))
    widget, total = next(iter(counts.items()))
    calls = [(widget, i + 1) for i in range(total)]
    assert not additions({path: calls})
    assert not additions({path: calls[:-1]})
    assert additions({path: calls + [(widget, total + 1)]})
