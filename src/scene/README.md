# Scene source and cook

Owns authored Scene data and its conversion to cooked artifacts.

Start at [`source/`](source/) for authored Scene loading and serialization or [`cook/`](cook/) for artifact production. [Runtime Scene](../runtime/scene/README.md) owns live entities and publication.

The `scene-source` profile builds the source codec and runs its Scene and
Prefab authoring tests. It shares [the codec targets](source/Targets.cmake)
with the Editor and CLI.

```bash
python scripts/dev.py build --module scene-source
python scripts/dev.py test --module scene-source
```

[Public headers](../../include/Horo/Scene/) · [Tests](../../tests/unit/scene/) · [Architecture](../../docs/architecture/runtime/scene-runtime.md)
