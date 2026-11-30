# Networking runtime

Owns network session lifecycle, handshake and admission, inbound dispatch and replication identities.

- [`api/`](api/) — Network contract implementations.
- [`gns/`](gns/) — GameNetworkingSockets transport integration.
- [`null/`](null/) — Null transport.
- [`NetworkAdmissionController.cpp`](NetworkAdmissionController.cpp) — Runtime admission coordination.

The product and the `network-core` profile use the same `CoreTargets.cmake`
definitions for packet contracts and transport policy.

```bash
python scripts/dev.py build --module network-core
python scripts/dev.py test --module network-core
```

[Public headers](../../../include/Horo/Network/) · [Tests](../../../tests/unit/runtime/networking/) · [Architecture](../../../docs/architecture/runtime/networking-architecture.md)
