"""Accessibility tools follow the paired editor catalog contract."""
from __future__ import annotations

import json
import re

from test_ci_workflow_grouping import ROOT


def test_contrast_tool_copy_is_paired_and_covers_rendered_states() -> None:
    prefix = "workspace.accessibility_contrast."
    catalogs = [json.loads((ROOT / f"assets/localization/editor/{locale}.json").read_text(encoding="utf-8"))["messages"]
                for locale in ("en-US", "tr-TR")]
    keys = {key.removeprefix(prefix) for key in catalogs[0] if key.startswith(prefix)}
    assert keys == {key.removeprefix(prefix) for key in catalogs[1] if key.startswith(prefix)}
    folder = ROOT / "src/editor/screens/workspace/panels/accessibility"
    view = (folder / "AccessibilityContrastView.cpp").read_text(encoding="utf-8")
    # Include keys selected by ternaries and history arrays before the lookup.
    rendered = set(re.findall(r'"([a-z][a-z0-9_]*)"', view))
    assert {"invalid", "needs_composition", "pass", "fail", "custom", "theme", "large_hint",
            "controls_focus_history", "controls_history_named", "controls_history_no_focus", "controls_history_value_changed"} <= rendered
    assert rendered <= keys
    assert "title" in keys
    assert {"preview_label", "preview_off", "preview_protanopia", "preview_deuteranopia", "preview_tritanopia",
            "preview_achromatopsia", "preview_unavailable"} <= keys
    assert {"controls_start", "controls_stop", "controls_unavailable", "controls_waiting", "controls_incomplete",
            "controls_observed", "controls_missing", "controls_focus", "controls_focus_unnamed"} <= keys
    assert {"pair_primary_root", "pair_primary_window", "pair_primary_panel", "pair_primary_raised",
            "pair_muted_root", "pair_muted_panel", "pair_dim_raised", "pair_native_window",
            "pair_native_popup", "pair_native_frame", "pair_native_disabled"} <= keys
    assert all(catalog[prefix + key]["text"] for catalog in catalogs for key in keys)


def test_binding_accessibility_copy_covers_duration_editing_and_rejection() -> None:
    prefix = "workspace.input_mapping.accessibility."
    catalogs = [json.loads((ROOT / f"assets/localization/editor/{locale}.json").read_text(encoding="utf-8"))["messages"]
                for locale in ("en-US", "tr-TR")]
    keys = {key.removeprefix(prefix) for key in catalogs[0] if key.startswith(prefix)}
    assert keys == {key.removeprefix(prefix) for key in catalogs[1] if key.startswith(prefix)}
    folder = ROOT / "src/editor/screens/workspace/panels/input_mapping"
    direct_keys: set[str] = set()
    for name in ("InputMappingView.cpp", "InputMappingPresentation.cpp", "InputMappingAccessibility.cpp"):
        direct_keys |= set(re.findall(r'"accessibility\.([a-z_]+)"', (folder / name).read_text(encoding="utf-8")))
    assert direct_keys <= keys
    assert {"toggle", "sticky", "repeat", "hold_ms", "delay_ms", "interval_ms", "invalid", "stale", "apply", "cancel"} <= keys
    assert all(catalog[prefix + key]["text"] for catalog in catalogs for key in keys)


def test_gyroscope_editor_copy_is_paired_and_covers_modal_and_validation() -> None:
    prefix = "workspace.input_mapping.gyro."
    catalogs = [json.loads((ROOT / f"assets/localization/editor/{locale}.json").read_text(encoding="utf-8"))["messages"]
                for locale in ("en-US", "tr-TR")]
    keys = {key.removeprefix(prefix) for key in catalogs[0] if key.startswith(prefix)}
    assert keys == {key.removeprefix(prefix) for key in catalogs[1] if key.startswith(prefix)}
    folder = ROOT / "src/editor/screens/workspace/panels/input_mapping"
    rendered: set[str] = set()
    for filename in ("InputMappingView.cpp", "InputGyroscopeEditor.cpp"):
        rendered |= set(re.findall(r'"gyro\.([a-z_]+)"', (folder / filename).read_text(encoding="utf-8")))
    assert rendered <= keys
    assert {"add", "edit", "title", "hint", "axis", "component", "calibration", "sensitivity", "invalid", "apply_failed",
            "source", "source_platform", "source_gamepad"} <= keys
    assert all(catalog[prefix + key]["text"] for catalog in catalogs for key in keys)
