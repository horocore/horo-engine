# Navigation

Owns navigation-world lifetime, agent registration, path queries and movement intent. Hosts select providers and bind the active topology to the Scene.

- [`api/`](api/) — Backend-neutral navigation identities and contracts.
- [`backends/`](backends/) — Concrete navigation providers.
- [`runtime/`](runtime/) — World lifecycle, agent registry and query coordination.
- [`integration/`](integration/) — Scene and Character adapters.

AI consumes the navigation contract for decisions. Character and Physics own movement application and simulation.

`AuthoringTargets.cmake` and `RuntimeTargets.cmake` define the portable targets
used by products and the `navigation-runtime` profile. The profile builds
without Scene, Physics, or Recast/Detour. Its tests build the null and
deterministic providers.

```bash
python scripts/dev.py build --module navigation-runtime
python scripts/dev.py test --module navigation-runtime
```

[Public headers](../../../include/Horo/Navigation/) · [Tests](../../../tests/unit/runtime/navigation/) · [Architecture](../../../docs/architecture/runtime/navigation-and-ai-architecture.md)
