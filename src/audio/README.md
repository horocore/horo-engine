# Audio

Owns audio decoding, mixing, voice lifetime and device output.

[`frontend/`](frontend/) admits and controls playback, [`mixer/`](mixer/) and [`dsp/`](dsp/) process audio, and [`backend/`](backend/) handles device output.

The product and `audio-core` profile share the target definitions in
`CoreTargets.cmake`. Run the core build or its headless tests with:

```bash
python scripts/dev.py build --module audio-core
python scripts/dev.py test --module audio-core
```

[Public headers](../../include/Horo/Audio/) · [Tests](../../tests/unit/runtime/audio/) · [Architecture](../../docs/architecture/runtime/audio-architecture.md)
