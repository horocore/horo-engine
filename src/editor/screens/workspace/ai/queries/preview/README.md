# Environment query preview adapters

[EnvironmentQueryPreviewPhysics.h](EnvironmentQueryPreviewPhysics.h) and
[EnvironmentQueryPreviewNavigation.h](EnvironmentQueryPreviewNavigation.h) adapt
world query services for the editor preview. The [query workspace](../README.md)
owns the active document and consumes the preview results.

A Navigation Surface preview samples the cooked surface on a worker. For a
visibility test, the workspace checks the saved query and Scene again before it
captures rays on the Scene owner lane. Ranking then runs over the same sampled
points. Path tests use the immutable Navigation backend that supplied the points.
