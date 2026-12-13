# XR World Canvas example

This project places a green Runtime UI panel at eye height, two metres in
front of the desktop camera and the authored XR tracking origin. The panel is
one metre wide and half a metre tall. Its Scene and UI document are separate
assets linked by a `uiCanvas` component.

Copy this directory, including `.horo`, to a writable project location. Use
the Editor distribution with Vulkan support and its packaged Vulkan viewport
and UI paint shaders. Put the binaries on your PATH and use the absolute path
to the copy in the cook and launch commands.

```sh
project="/absolute/path/to/xr-world-canvas-copy"
horo-engine prefab cook --project "$project" --target headless-null --non-interactive --output json
HoroEditor --project "$project" --renderer vulkan --cooked-root "$project/.horo/cooked/prefab/headless-null" --cook-target headless-null
```

Start Play and open the Game view to see the panel from the authored camera.
Edit `Assets/UI/world-panel.uicanvas` in the UI Canvas Editor to change the
panel, or move **World Canvas** in `Assets/Scenes/world-canvas.horo` to change
its placement. Stop Play before changing the project sources, then cook again
and relaunch with the updated cooked generation.

For headset presentation, use an already installed signed OpenXR host with the
primary stereo profile, Vulkan, and `--xr-tracking-root 1`. The headset pose
drives XR presentation, and the runtime determines the visible placement
relative to its tracking origin. This example demonstrates presentation of an
authored World Canvas. Physical headset qualification and controller
interaction require their own device setup and signed bindings.
