# First-person Character example

This headless C++20 example uses public Physics and Character contracts.
The host owns the fixed clock and submits one local forward intent per tick.
The camera reads the committed pose and applies a 0.55 m eye offset along the
controller's up vector. No input device, display or external content is needed.

Configure a build with `HORO_BUILD_EXAMPLES=ON`, `BUILD_TESTING=ON` and
`HORO_BUILD_PHYSICS_NATIVE=ON`, then run the sample from the repository root.

```sh
cmake --build build/check --target HoroCharacterFirstPersonSample
ctest --test-dir build/check -R '^HoroCharacterFirstPersonSample$' --output-on-failure
```

The room contains a floor at Y = 0 and a wall at Z = 2 m. Both are analytic
query fixtures. The material and collision IDs belong to this isolated room.
Use resolved project bindings when hosting a real Scene. The sample holds a
single static Physics publication for the entire walk. A host with moving
geometry must refresh the query context from the coordinated Physics tick.

At 60 Hz the player travels at 2 m/s and the camera reaches Z = 1 m at tick
30. Tick 52 ends at approximately 1.73333 m. The capsule radius is 0.25 m,
so the remaining gap is smaller than the 0.02 m skin. The next cast blocks
forward travel without pushing the player backward. Every tick checks floor
support, eye height and position. The example retires both worlds, verifies
that the old handle cannot read a transform, and repeats with fresh owners.

A missing native backend reports `CapabilityUnavailable` and exits with code
77, which CTest records as skipped. Other setup or motion failures return 1.
No partial world is installed into a running application.

## Optional integrations

- Input can sample a movement action before each fixed cutoff and replace the
  scripted velocity. Keep one ordered sequence per controller.
- Animation can consume the published locomotion state for a first-person rig.
  Route any root delta back through the typed motion command.
- Audio can read committed landing and surface events. Keep playback out of
  the query callbacks so a rejected tick cannot trigger a sound.
