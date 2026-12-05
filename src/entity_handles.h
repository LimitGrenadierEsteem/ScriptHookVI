#pragma once
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <mutex>
#include <type_traits>

// Internal host infrastructure, not a game ABI or an exported SDK capability.
// Records own identity values only. They never hold or resolve a game pointer.
// A future verified adapter must provide the incarnation and synchronize
// destruction/reset notifications with its own lifetime protection.
namespace sunward::host::entities {

struct Identity {
    std::uint64_t source_id = 0;
    std::uint64_t incarnation = 0; // Zero means unknown and is rejected.
    std::uint32_t kind = 0;       // Adapter-defined; zero is invalid.
};

struct Handle {
    std::uint64_t domain = 0;
    std::uint64_t generation = 0;
    std::uint32_t slot = 0;
};

enum class Result { ok, invalid_argument, not_found, conflict, full, unavailable };

namespace detail {
// Shared by all table specializations in the host image. Never reset this
// counter while a handle could exist. Zero is permanent exhaustion.
inline std::atomic<std::uint64_t> next_domain{1};
inline std::uint64_t take_domain(std::atomic<std::uint64_t>& counter) noexcept {
    auto value = counter.load(std::memory_order_relaxed);
    while (value != 0) {
        const auto next = value == (std::numeric_limits<std::uint64_t>::max)()
            ? 0 : value + 1;
        if (counter.compare_exchange_weak(value, next, std::memory_order_relaxed))
            return value;
    }
    return 0;
}
} // namespace detail

// Generation is normally uint64_t. A smaller unsigned type permits practical
// exhaustion tests without introducing a test-only mutation API.
template<std::size_t Capacity, class Generation = std::uint64_t>
class Handles {
    static_assert(Capacity > 0 && Capacity <= (std::numeric_limits<std::uint32_t>::max)());
    static_assert(std::is_unsigned_v<Generation> && !std::is_same_v<Generation, bool>);
    static_assert(std::numeric_limits<Generation>::digits <= 64);

    struct Slot {
        Identity identity{};
        Generation generation = 1;
        bool live = false;
        bool retired = false;
    };

public:
    Handles() : domain_(detail::take_domain(detail::next_domain)) {}
    Handles(const Handles&) = delete;
    Handles& operator=(const Handles&) = delete;

    // source_id must be unique within this adapter/world domain. A new
    // incarnation cannot replace a live source implicitly: destruction must
    // first erase it, or a world transition must reset the whole domain.
    Result insert(Identity identity, Handle& out) {
        if (identity.incarnation == 0 || identity.kind == 0)
            return Result::invalid_argument;
        std::lock_guard<std::mutex> lock(mutex_);
        if (domain_ == 0) return Result::unavailable;
        for (std::size_t i = 0; i < Capacity; ++i) {
            const auto& slot = slots_[i];
            if (!slot.live || slot.identity.source_id != identity.source_id)
                continue;
            if (slot.identity.incarnation != identity.incarnation ||
                slot.identity.kind != identity.kind)
                return Result::conflict;
            out = make_handle(i, slot);
            return Result::ok;
        }
        for (std::size_t i = 0; i < Capacity; ++i) {
            auto& slot = slots_[i];
            if (slot.live || slot.retired) continue;
            slot.identity = identity;
            slot.live = true;
            out = make_handle(i, slot);
            return Result::ok;
        }
        return Result::full;
    }

    // Validation and copying are one critical section. A successful result
    // certifies this copied host identity only, not current game-object life.
    Result resolve_copy(Handle handle, std::uint32_t expected_kind, Identity& out) const {
        if (expected_kind == 0) return Result::invalid_argument;
        std::lock_guard<std::mutex> lock(mutex_);
        const auto* slot = find(handle);
        if (!slot || slot->identity.kind != expected_kind)
            return Result::not_found;
        out = slot->identity;
        return Result::ok;
    }

    Result erase(Handle handle) {
        std::lock_guard<std::mutex> lock(mutex_);
        const auto* found = find(handle);
        if (!found) return Result::not_found;
        auto& slot = slots_[handle.slot];
        slot.live = false;
        slot.identity = {};
        if (slot.generation == (std::numeric_limits<Generation>::max)())
            slot.retired = true;
        else
            ++slot.generation;
        return Result::ok;
    }

    // Even if domain IDs are exhausted, old handles are invalidated and the
    // table stays unavailable. No old domain or generation is reused.
    bool reset() {
        std::lock_guard<std::mutex> lock(mutex_);
        domain_ = detail::take_domain(detail::next_domain);
        slots_ = {};
        return domain_ != 0;
    }

private:
    Handle make_handle(std::size_t index, const Slot& slot) const {
        return {domain_, static_cast<std::uint64_t>(slot.generation),
                static_cast<std::uint32_t>(index)};
    }
    const Slot* find(Handle handle) const {
        if (domain_ == 0 || handle.domain != domain_ || handle.generation == 0 ||
            handle.slot >= Capacity)
            return nullptr;
        const auto& slot = slots_[handle.slot];
        return slot.live && handle.generation == slot.generation ? &slot : nullptr;
    }

    mutable std::mutex mutex_;
    std::uint64_t domain_ = 0;
    std::array<Slot, Capacity> slots_{};
};

} // namespace sunward::host::entities
