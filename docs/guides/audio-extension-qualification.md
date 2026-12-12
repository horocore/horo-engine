# Audio extension contract qualification

AUD-011.6 exercises approved in-process test adapters in a headless build.
Run `HoroAudioMixerTests "[qualification]"` after building the audio core
test targets. The tests use the real worker queue, mixer publication,
spatial registry and activation barrier. The package fixture emits known PCM
without opening files. No device, external module or codec library is needed.

## Shared activation retirement

One activation owns a worker package context, a prepared mixer insert and the
owner behind a spatial snapshot with acoustic capabilities. The host revokes
new admission, then leaves one of four owners alive in each run.

| Last owner | Required retirement step |
| --- | --- |
| Mixer insert | Quiesce rendering and complete detached graph shutdown. |
| Decoder | Release the retained render port, join fills and retire the stream. |
| Spatial voice | Detach the prepared HRTF voice and complete registry removal. |
| Acoustic query | Release the job lease and complete registry removal. |

Each order must report `InUse` until the last step. The test observes the
module through a weak pointer and checks paired DSP destruction before
`Retired`. A stale host reference cannot admit another stream during drainage.

## Candidate rollback

The host stages a separate spatial registry and keeps candidate streams off
the render path. It tests a wrong bank revision, an insufficient query quota,
an incompatible decoder version and denied real-time DSP approval. After
discarding the candidate the checks require immediate candidate retirement,
unchanged stream reservations, the original mixer signal and stream PCM,
and the original HRTF and acoustic generation. This exercises the host's
staging order. Each registry publishes independently, so the host must retain
the prior selection until every required family is ready.
