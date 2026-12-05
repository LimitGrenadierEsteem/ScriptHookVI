#pragma once
#include "entity_handles.h"
#include <type_traits>

// Internal adapter contract. This is not a GTA ABI and is not exposed to ASI.
// Backend::try_enter_read() returns an optional-like owning scope, or empty
// when the native execution/lifetime contract cannot be established.
// The scope must protect native validation AND copying, including mutation,
// destruction, reuse, and world teardown. Readiness alone is insufficient.
// Scope::copy_current must compare the complete native identity (including
// incarnation and kind), not merely resolve the source_id or a pointer.
// Host lifecycle notifications must acquire the same source protection before
// changing the handle table (source protection -> handle-table mutex).
// No ASI callbacks, reentrant native calls or borrowed game pointers may escape
// this boundary. A successful snapshot is historical data, not a live pin.
namespace sunward::host::entities {

template<class Payload>
struct Snapshot {
    static_assert(std::is_trivially_copyable_v<Payload>);
    static_assert(std::is_nothrow_copy_assignable_v<Payload>);
    static_assert(std::is_nothrow_default_constructible_v<Payload>);
    // The adapter must additionally ensure that Payload contains only owned
    // values: trivial copyability alone does not exclude nested pointers.
    static_assert(!std::is_pointer_v<Payload>);
    Identity identity{};
    Payload payload{};
};

template<std::size_t Capacity, class Generation, class Backend, class Payload>
Result read_protected(const Handles<Capacity, Generation>& handles,
                      Backend& backend, Handle handle,
                      std::uint32_t expected_kind, Snapshot<Payload>& out) {
    if (expected_kind == 0) return Result::invalid_argument;

    // Acquire the source lifetime scope BEFORE resolving the host identity.
    // It must remain valid until the complete snapshot has been copied.
    auto scope = backend.try_enter_read();
    if (!scope) return Result::unavailable;

    Snapshot<Payload> candidate{};
    const auto resolved = handles.resolve_copy(handle, expected_kind, candidate.identity);
    if (resolved != Result::ok) return resolved;

    const auto copied = scope->copy_current(candidate.identity, candidate.payload);
    if (copied != Result::ok) return copied;

    // Transactional output: failures never modify the caller's snapshot.
    out = candidate;
    return Result::ok;
}

} // namespace sunward::host::entities
