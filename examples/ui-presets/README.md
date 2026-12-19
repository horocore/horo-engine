# Runtime UI presets

`UiPresets.h` provides eight copy-on-create compositions for tools using
`HoroEngine::RuntimeUiCore`. Choose `MainMenu`, `PauseMenu`, `Hud`, `HealthBar`,
`Dialogue`, `Loading`, `Prompt` or `SettingsForm` in `Horo::Examples::UiPresets`.

Pass a new document ID, canvas ID and stable element IDs to `Create`. The first
element is the canvas. Subsequent IDs follow the rows in the selected preset.
Preserve those IDs when saving changes. The result is an ordinary UI document
that can be serialized and cooked independently of this example.

Each row has a semantic role and a localized accessible name in the
`ui_presets` namespace with an English fallback. Text rows use the same
message for display. The host supplies control visuals, action handlers, live
values and the localization catalog. These examples do not register a linked
template or a native control.

Run `HoroRuntimeUiDocumentTests "[presets]"` for source and cook round trips.
