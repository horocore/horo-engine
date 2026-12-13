# Controlling an isolated Physics preview

Construct `PhysicsSimulationControl` on the owner thread. The process runtime
and workers must outlive the control. Open a resolved scene during
`CommitDeferredLifecycleChanges`. The world starts paused at tick zero.
Null mode reports that stepping is unavailable.

1. Copy the status from `Read`. Submit the entire status with each request.
   A change of world, tick, mode or mode revision invalidates stale commands.
2. Use `Step` from pause to admit one successful fixed update. Only the host
   calls `Advance`, with the expected world, local tick, generation and exact
   fixed quantum. A rejected input leaves the request pending. Pause cancels
   an unstarted step. Resume admits subsequent host updates.
3. Pause before replacement. At the lifecycle barrier, reset with the same
   resolved scene incarnation and structural and asset revisions. Rebuild
   can accept a new resolved scene. A failed replacement leaves the prior
   world active. Success creates a fresh paused world. Discard old selections,
   bindings and pending commands.
4. Stop at the same barrier after fixed work has drained. Repeated stop is
   safe. Destroy the control on its owner thread.

Reset re-stages the supplied source. It does not rewind a saved solver
state. The host still owns scene resolution, immutable project settings,
fixed scheduling and the desktop Play session. This preview does not run
gameplay, advance Character movement or write back document transforms.
