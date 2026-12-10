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

V0.5.3 intentionally has no admitted production title profile.
SUNWARD_ADAPTER_SOURCE_NATIVE returns NOT_READY even if all evidence bits are set.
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
