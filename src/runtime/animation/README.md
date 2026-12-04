# Animation

Owns animation sources and cooked data, pose evaluation, animation graphs and scene binding.

- [`source/`](source/) — Authoring data and source validation.
- [`cook/`](cook/) — Conversion of authored animation content to cooked artifacts.
- [`cooked/`](cooked/) — Cooked artifact contracts and decoding.
- [`runtime/`](runtime/) — Pose and graph evaluation.
- [`scene/`](scene/) — Scene integration and lifetime.

The product and the `animation-core` profile share `ModelTargets.cmake`,
`RuntimeTargets.cmake`, and `CodecTargets.cmake`. Build and test the portable
targets with:

```bash
python scripts/dev.py build --module animation-core
python scripts/dev.py test --module animation-core
```

[Public headers](../../../include/Horo/Animation/) · [Tests](../../../tests/unit/runtime/animation/) · [Architecture](../../../docs/architecture/runtime/animation-architecture.md)
