# Runtime observation (ScriptHookVI 0.5.5)

The engine checkout implements a separate script_hook_observation.rs module.
It tracks owner-thread callbacks after initialization, successful Hook ticks,
frame index gaps, nonmonotonic indices, invalid delta values and maximum
reported delta. Reentrant and non-owner callbacks are counted separately.
All observation counters are diagnostics, not a gameplay safe-point proof.

At initialization, the optional SunwardHookGetGameIntegration export is
queried. Its version, size, lowercase BLAKE3, PE machine, image base, image
size, entry RVA and ORIGIN flag are compared with the loader report.
The check establishes report consistency only, not a second hash of live
mapped memory. Failure does not enable any gameplay capability.

Runtime stdout records a build-report-match line, a first-successful-Tick
observation line and subsequent lines every 600 completed ticks. A fresh
session with the correct Hook DLL and instrumented Runtime is required.
No production adapter is registered and no synthetic snapshot is published.

## Acceptance

- Record exact DLL and Runtime paths and file identities.
- Preserve the previous game log and capture fresh Runtime stdout/stderr.
- Confirm Hook initialization and first completed Tick.
- Check integration report equality and callback ownership counters.
- Observe original objects only via independently verified lifecycle and
  safe-phase contracts. Generic allocation and ORIGIN counts alone are
  insufficient to classify a native entity or determine player ownership.

No live native object observation, native allocation attribution, player
resolution or verified native simulation phase is claimed by this release.
