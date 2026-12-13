# Headless solver admission

Run `HoroPhysicsTests '[physics][query],[physics][lifecycle]'` in builds with
`BUILD_TESTING=ON`, setting `HORO_BUILD_PHYSICS_NATIVE` to ON and OFF separately.

- With the native solver, world 925 must return one hit on the first completed
  tick. Stop the runtime while retaining the world. The same ray, fixture edits,
  shape and body creation, joint creation, read and destruction must now report
  `InvalidState`. The output sentinel and publication revision must be unchanged.
  Scene unload and repeated shutdown must still release the owner.
- With the solver omitted, the Null composition must continue to report typed
  capability unavailability. Native-only cases are excluded. Both configurations
  exercise owner-thread lifecycle rejection.

This matrix uses synthetic geometry. It does not qualify packaged asset lookup
or target-specific device builds.
