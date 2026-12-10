# Native adapter admission — ScriptHookVI 0.5.3

The Hook validates a runtime declaration, not the original game's ABI. An executable
hash, PE/RTTI inventory, owner thread, or caller-supplied evidence digest does not
prove that any native function or object layout is safe.

## Runtime lifecycle

1. Configure the existing game integration report and initialize the Hook.
2. Register a SunwardNativeAdapterV1 on the owner thread before the first Tick.
3. Publish complete, copied gameplay snapshots only when registration succeeds.
4. Arm gameplay commands only for the registered operation mask and current world.
5. Tick, then drain at an independently established native safe point.
6. Shutdown clears the registration; a new session requires a new declaration.

The registration is immutable for the session. It carries a build BLAKE3,
a lowercase SHA-256 evidence identifier, nonzero adapter revision and declared
read/write evidence. No game pointers or retained runtime callbacks are stored.

## Admission state

V0.5.4 has a compiled profile registry with UNKNOWN, RESEARCH_ONLY and APPROVED states.
The current researched build is RESEARCH_ONLY; no production profile is approved.
SUNWARD_ADAPTER_SOURCE_NATIVE returns NOT_READY unless a compiled approved profile matches
build BLAKE3, evidence digest, revision and requested capabilities exactly or by allowed subset.
Only SOURCE_SYNTHETIC with an explicit SUNWARD_GAME_INTEGRATION_SYNTHETIC_FIXTURE
report flag is admitted for isolated testing. This is a trust contract with the
host runtime, not a security sandbox for native in-process modules.

A production profile must independently establish original entity layout,
stable incarnation, lifetime protection, local player mapping, world identity,
and a safe read phase. Write operations additionally require a verified write
ABI and execution phase. Changes to the title build invalidate prior approval.
RTTI candidates are research leads, not authorization.

## Compatibility

ASI host ABI 1 and existing gameplay table layouts are unchanged. Runtime
producers from 0.5.1/0.5.2 must adopt registration before publishing snapshots.
Unmodified runtimes can continue loading the Hook and using non-gameplay APIs.
The runtime must not claim synthetic fixture mode for a real title session.

## Diagnostics (0.5.4)

SunwardHookGetNativeAdapterStatus reports the current profile classification, approved
evidence and command masks, missing evidence masks, and registered source. It is
owner-thread-only and has no admission side effect.

SunwardHookGetGameplayLifecycleStats reports accepted snapshot publications, new
handles, retained handles, retired handles, and generation discontinuities since
session initialization. These are counts of the exposed snapshot set only; they
are not evidence of original entity allocations, frees, or native safe points.
The frame and world fields identify the last accepted snapshot; rejected publications
do not modify counters. Shutdown clears the counters.

The Scarlett runtime loader accepts the 0.4.x and 0.5.x version families with ABI 1.
It optionally queries adapter status at initialization. This does not register a
producer or enable native writes. Runtime and Hook are separate repositories.
