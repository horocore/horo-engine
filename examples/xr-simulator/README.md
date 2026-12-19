# XR Simulator development sample

This is a synthetic developer workflow. It does not discover OpenXR, require a
headset, or qualify a physical runtime, hand provider, renderer or GPU. The sample
has an explicit tracking origin (object 1), a Lua-driven cube (object 2), and a
light. It deliberately has no authored camera: the Game view uses an actual
consumed simulator view.

For interactive use, open a writable project copy in the desktop editor.
Choose **Window → Tools → XR Simulator**, select the tracking origin in
Hierarchy and click **Use selection as XR origin**, then **Start Play**.
After stopping, **Return to desktop Play** releases the origin. Leaving the
workspace also releases a selection made in the panel.

Build `HoroEditor` and `HoroXRSimulatorSample` in an existing configured build.
Copy this directory to a new writable project directory before recording or
editing it. In a single-configuration build, launch:

```sh
rtk proxy <build>/apps/HoroEditor --project <project-copy> --renderer opengl --xr-simulator --xr-tracking-root 1
```

Select **XR Simulator** in the workspace and start Play. The simulator's movement
control enters the real `gameplay.move` Axis2D action in `editor.workspace`. The
sample Lua behavior reads that committed action and submits canonical Scene
transform commands. Movement is applied once per fixed update; it is deliberately
a simple interaction sample, not a physical motion model.

Use the normal Play pause/resume and single-step controls from the simulator
panel. Edit head position/orientation to change the consumed Game view. Controller
pose editing and anatomical hand-joint authoring are independent from scalar
movement; the simulator invents no gestures. **Lose focus**, **Lose tracking** and
**Lose session** expose lifecycle failures. Missing evidence hides the previous
Game texture. **Reset simulator session** creates a fresh session and rebinds the
actual Input coordinator; stop and restart Play to reset the gameplay Scene.

To replay, enter `Scenarios/synthetic-movement.json` or
`Scenarios/recorded-movement.json` as the project-relative scenario and import it,
then select replay. Both use the same bounded codec and real admission path.
Sequential cold session replacements require an actual Input opportunity between
them so the outgoing source's neutral state is committed. Separate Editor clicks
naturally cross that cutoff; the headless runner explicitly drives one real
RuntimeHost frame after import while the imported simulator remains paused.
After the last step, synthetic Input becomes neutral and the consumed preview
becomes unavailable. Reset the simulator session to return to live controls.

Use `Scenarios/focus-and-session-loss.json` to exercise a delayed frame wait,
focus loss, focus recovery, and terminal session loss. The cube moves on the
two valid samples, for a total of 0.75 units along X. The Game view clears
during the failed and unfocused steps. A reset admits a fresh session after
the final loss.

Replay `Scenarios/hand-tracking.json` for two synthetic left-hand samples. The
first supplies a palm and index fingertip. The second moves the palm and omits
the fingertip to model incomplete joint tracking. The cube stays still because
neither sample supplies a movement action. To edit joint positions in live
controls, reset the simulator session and select **Author synthetic hand
joints** in the simulator panel. The button seeds hands when no joints are
present. Use **Anatomical joint selection** and **Joint position** to select
and move a joint, or edit the scenario file to change an authored radius.

To record, select **Record interaction**, change controls while Play runs, then
**Finish recording** and **Export synthetic recording** before stopping Play.
The output is under `.horo/xr-simulator/captures/` in that project. A partial
capture remains labeled partial in its artifact; cancellation exports nothing.
Project-relative imports use the retained project source capability. Exports use
exclusive staging and atomic replacement in that fixed derived namespace. No
native pose/history capture or consent grant is available.

Run the same project without the Editor, SDL or a renderer:

```sh
rtk proxy <build>/apps/HoroXRSimulatorSample <project-copy>
rtk proxy <build>/apps/HoroXRSimulatorSample <project-copy> Scenarios/synthetic-movement.json
```

The runner drives one real RuntimeHost, Scene service, shared simulator host and
Lua gameplay composition. It reports the actual cube position and writes a
synthetic capture to the same derived namespace. Live controls run for 32
opportunities. With a scenario, the runner consumes the bounded replay through
its end and commits the neutral Input cutoff. A terminal session-loss step
ends playback immediately. When this is the last authored step and all steps
were captured, a complete source produces a complete recording. A partial
source stays partial even if every available step was replayed.

With testing enabled, `HoroXRSimulatorSampleContract` runs the executable on a
temporary project copy. It checks live controls, a replay at the 256-step
scenario limit, and the shipped hand and focus/session-loss scenarios against
both the cube position and the exported capture. A malformed hand import must
leave the previous capture intact.

## World Canvas example

The [World Canvas project](../xr-world-canvas/README.md) contains a separate
Scene and Runtime UI document that you can cook with the stock CLI and open
with the Vulkan Editor.
