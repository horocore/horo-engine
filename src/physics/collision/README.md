# Collision asset cooking

This directory owns collision cook dispatch, artifact validation, and the cooked shape descriptor and cache in `HoroPhysics`. Start with `PhysicsCollisionCooker.cpp` to trace a cook request and `PhysicsCollisionArtifact.cpp` to trace loading its result.

- [`polyhedral/`](polyhedral/) contains convex hull and compound cooking and codecs.
- [`surfaces/`](surfaces/) contains triangle mesh and height field cooking and codecs.

The [public Physics API](../../../include/Horo/Physics/) defines the requests, results, and limits. The [runtime Physics tests](../../../tests/unit/runtime/physics/) cover cooking, artifact admission, and cache behavior.

## Geometry and material qualification (PHY-002.11)

With C++20 and `BUILD_TESTING=ON`, run the following in a single-configuration
build from the repository root. For multi-configuration generators, select the
same configuration when building and locating the executable.

```sh
cmake --build build/check --target HoroPhysicsCollisionTests
build/check/tests/HoroPhysicsCollisionTests
```

All cases must pass on each target under test. Record the OS, architecture,
compiler and configuration with the result. Compare repeated cooks within the
same target. A run for one target does not qualify others.

| Fixture | Pass criteria |
| --- | --- |
| Convex hull, triangle mesh, heightfield and compound | Repeat cooks preserve canonical bytes where asserted. Source-free loaders preserve subshape and material identities and reject corrupt or oversized tables. |
| Primitive scale and material codec | Reject dimension overflow, unsupported nonuniform sphere and capsule scales, non-finite coefficients and noncanonical material bytes. |
| Cached two-triangle quad | With identical digests, a different asset or subresource fails both cold and warm acquisition with `ShapeArtifactInvalid`. Eviction returns false. Residency, the original lease and material slot 5 remain intact. |
| One-slot cube reload | Evict and reload the same key. Releasing the retired lease must leave the new lease pinned. A changed cook fails with `CapacityExceeded` until the new lease drains, then succeeds. |

The cache cases exercise replacement of verified resources. Live world swaps
and packaged executable startup require separate integration checks.
