# Quest workspace preview

The Quest app renders a saved primitive scene in stereo. An opt-in Windows editor process supplies GUI triangles, clipping rectangles and a high-density font atlas over a USB ADB forward. Quest rasterizes the GUI and places its regions on independently movable cards. The editor owns panel state and receives controller input through ImGui. No desktop capture or OS mouse injection is involved.

## Build and connect

Build HoroEditor from this checkout. Use a JDK, Android platform 36, build tools 36.0.0 and android-ndk-r28c under the SDK directory. Supply the OpenXR SDK include directory with its sibling LICENSE and the arm64 loader matching android/openxr-loader-lock.json. The APK contains a private copy of the scene. Use a trusted USB headset and a disposable project for testing.

```powershell
./apps/quest-preview/Build.ps1 -Sdk $sdk -Scene $scenePath -OpenXrHeaders $headers -Loader $loaderPath
./apps/quest-preview/Connect.ps1 -Device $usbSerial -Editor $editorExe -Project $projectPath -InstallApk build/quest-local/HoroEditorLink.apk
```

Omit -InstallApk to reuse the current scene package. Connect starts a dedicated editor and removes its ADB forward when the editor exits. Use the same project as the packaged scene and avoid concurrent writes to the project. The Quest app accepts the Android shell peer on the local abstract socket. The editor connects to the configured loopback port only.

## Interaction

- Walk with the left stick and turn with the right. Press A to open the palette above the right grip. Tilt the right stick toward a tool, release the stick and press A to apply. B cancels. Return the stick to center before turning or scrolling again. The first opening calibrates the palette relative to the grip. Wrist rotation controls its angle thereafter.
- Press A twice with the stick centered for Add Mesh. Point at the cube, cylinder or sphere and hold the right trigger. Push the right stick vertically to set reach. Release to place or press B to cancel. The tray supports 128 temporary additions per session. These objects exist only in the headset preview and disappear on restart.
- X switches Select and Move. Y opens Add Mesh directly. In Move, hold the right trigger on a movable object. The right stick slides it horizontally and changes reach along the ray. Squeeze the right grip for fine adjustment or click the right stick to bring the grab point closer. Release the trigger to keep the change or press B during the drag to restore the entire transform. The same stick controls work during hologram placement. Camera turning resumes after the stick is centered.
- Use the right trigger on a card's upper grip to reposition it. While holding it, push the right stick vertically to change distance. Release to place the card.
- Point at content and pull the trigger to click or drag. Use the right stick vertically to scroll. Toggle the keyboard from the palette after focusing an input.
- Left and right cards include the activity rails. The bottom card contains dock tabs. Workspace shows the complete GUI layout for menus and document controls. Each card displays the active panes of its region. Inactive tabs do not have their own surface.
- Moving an object with the 3D tool changes the headset preview only. Changes made through linked GUI controls affect the Windows project. Scene state does not synchronize in either direction. Separate GPU textures such as the desktop viewport, image thumbnails and platform-native dialogs are not transported.

## Editing shortcuts

Click the left stick for help. Hold the right trigger in Move and keep steering with the right stick. Squeeze the left grip and move the left stick vertically to resize. Hold the left trigger to turn horizontally and tilt vertically. Hold both for horizontal rotation and vertical scaling together. Center the stick to resume walking.

Press X during a grab to toggle snapping for that gesture. The headset matches boxes. In the desktop Move gizmo, hold V while dragging a single object to match transformed bounding boxes. Both match face centers, edge midpoints and corners. Rings appear within 0.32 world units and lock within 0.14. Release the drag while aligned to keep the transform. This does not create a persistent joint or change parenting.

## Validation

Run `python apps/quest-preview/PanelSmoke.py <editor-exe> <disposable-project>` on Windows with the default 1000×760 workspace layout and an expanded hierarchy. The fixture should contain multiple selectable objects and no matches for zz. The test drives a separate editor process through the panel protocol and checks layout, Inspector changes, search, backspace and drag geometry.

On Quest, inspect the cube shadow and ramp edges from both eyes. Verify pointer stability between USB updates, moving cards, scrolling, typing, releasing between cards and reconnecting after standby. Measure headset frame rate separately from GUI update rate.
