# Diffraction and path updates

AUD-014.3 adds an optional path set to an AUD-006 occlusion query on the
control thread. Geometry, edge selection and propagation stay in the host's
off-callback acoustic provider. The host can always select its basic occlusion
adapter and return the default `Unavailable` path state.

## Dispatch and settlement

1. Configure a batch `AudioAcousticQueryLedger` with the selected provider's
   occlusion capability. Bind exact source generations and use a dedicated
   occlusion candidate list.
2. Call `AdvanceAudioAcousticPaths` once per control tick. Dispatch only
   successful entries in `report.control.queries`. Send the quality ceilings
   to the solver. A zero path limit disables extra arrivals. Keep the
   provider and quality contract stable for the query generation.
3. Return one `AudioAcousticPathResult` per completed query on the next tick.
   Both components share the identity in `occlusion`. Preserve the direct
   occlusion estimate independently of any diffraction calculation. The
   provider and profile share one issue budget and the stricter cadence.
4. After a successful batch, read both reports in input result order. Stage
   only accepted scalar outcomes, including the ledger's smoothing interval.
   Forward extra arrivals only for a matching `Ok` path outcome. Apply
   `report.control.fallbacks` and discard expired paths on timeout, listener
   change, source retirement or provider replacement. Never reuse an earlier
   report after a rejected batch.

## Numeric contract

A ready set has one to eight arrivals. Delays range from zero to two seconds
relative to direct arrival. The unit arrival direction uses listener-local
coordinates with negative Z forward, negative X left and positive Y up.
Each path carries low, middle and high linear amplitude gains in [0, 1].
The renderer defines the crossovers. Providers must convert any energy
fractions to amplitude before returning them.

A missing solver, failed solve, malformed path or exceeded quality ceiling
retains a valid basic occlusion update and returns a typed path failure with
no arrivals. The adapter rejects the complete path set on a single bad
arrival. A rejected direct result also suppresses all paths, including on
late, duplicate, cancelled and superseded responses. A missing direct result
uses the existing AUD-006 deadline and neutral ramp policy.

The report has fixed capacity. Keep it in control storage. Rendering consumes
prepared numeric updates and performs no provider calls.
