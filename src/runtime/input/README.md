# Runtime input

Owns input collection, action and accessibility projections, and device state at the runtime boundary.

- [`Input.cpp`](Input.cpp) — Input service entry point.
- [`InputAccessibility.cpp`](InputAccessibility.cpp) — Accessibility transformations.
- [`sdl/`](sdl/) — SDL input adaptation.

[Public headers](../../../include/Horo/Runtime/) · [Tests](../../../tests/unit/runtime/input/) · [Architecture](../../../docs/architecture/runtime/input-architecture.md)

`python scripts/dev.py test --module input` builds and tests the portable Input
libraries and public headers. SDL, Android and Runtime UI integration have their
own targets in the full build.
