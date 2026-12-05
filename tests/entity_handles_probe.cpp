#include "entity_handles.h"
#include <atomic>
#include <cstdio>
#include <limits>

using namespace sunward::host::entities;
#define CHECK(condition) do { if (!(condition)) { \
    std::fprintf(stderr, "check failed at line %d: %s\n", __LINE__, #condition); \
    return 1; } } while (false)

static bool equal(Handle a, Handle b) {
    return a.domain == b.domain && a.generation == b.generation && a.slot == b.slot;
}

int main() {
    Handles<2> first;
    Handles<2> other;
    Identity out{99, 99, 99};
    CHECK(first.resolve_copy({}, 7, out) == Result::not_found);
    CHECK(out.source_id == 99 && out.incarnation == 99 && out.kind == 99);
    CHECK(first.resolve_copy({}, 0, out) == Result::invalid_argument);
    Handle original{};
    CHECK(first.insert({42, 0, 7}, original) == Result::invalid_argument);
    CHECK(first.insert({42, 1, 0}, original) == Result::invalid_argument);
    CHECK(first.insert({42, 1, 7}, original) == Result::ok);
    Handle duplicate{};
    CHECK(first.insert({42, 1, 7}, duplicate) == Result::ok);
    CHECK(equal(original, duplicate));
    CHECK(first.insert({42, 2, 7}, duplicate) == Result::conflict);
    CHECK(first.insert({42, 1, 8}, duplicate) == Result::conflict);
    CHECK(first.resolve_copy(original, 8, out) == Result::not_found);
    CHECK(out.source_id == 99);
    CHECK(first.resolve_copy(original, 7, out) == Result::ok);
    CHECK(out.source_id == 42 && out.incarnation == 1 && out.kind == 7);

    Handle second{}, overflow{}, foreign{};
    CHECK(first.insert({43, 1, 7}, second) == Result::ok);
    CHECK(first.insert({44, 1, 7}, overflow) == Result::full);
    CHECK(other.insert({42, 1, 7}, foreign) == Result::ok);
    CHECK(original.domain != foreign.domain);
    CHECK(other.resolve_copy(original, 7, out) == Result::not_found);
    CHECK(first.resolve_copy(foreign, 7, out) == Result::not_found);
    auto malformed = original;
    malformed.slot = 100;
    CHECK(first.resolve_copy(malformed, 7, out) == Result::not_found);
    malformed = original;
    ++malformed.generation;
    CHECK(first.resolve_copy(malformed, 7, out) == Result::not_found);

    CHECK(first.erase(original) == Result::ok);
    CHECK(first.erase(original) == Result::not_found);
    Handle replacement{};
    CHECK(first.insert({42, 2, 8}, replacement) == Result::ok);
    CHECK(replacement.slot == original.slot);
    CHECK(replacement.generation != original.generation);
    CHECK(first.resolve_copy(original, 7, out) == Result::not_found);
    CHECK(first.resolve_copy(replacement, 7, out) == Result::not_found);
    CHECK(first.resolve_copy(replacement, 8, out) == Result::ok);
    CHECK(out.incarnation == 2);
    CHECK(first.reset());
    CHECK(first.resolve_copy(replacement, 8, out) == Result::not_found);
    CHECK(first.resolve_copy(second, 7, out) == Result::not_found);
    Handle after_reset{};
    CHECK(first.insert({42, 2, 8}, after_reset) == Result::ok);
    CHECK(after_reset.domain != replacement.domain);

    // Every generation is issued at most once in a domain, even at overflow.
    Handles<1, std::uint8_t> narrow;
    Handle earliest{}, last{};
    for (unsigned i = 1; i <= 255; ++i) {
        CHECK(narrow.insert({1, i, 1}, last) == Result::ok);
        if (i == 1) earliest = last;
        CHECK(narrow.resolve_copy(last, 1, out) == Result::ok);
        CHECK(out.incarnation == i);
        CHECK(narrow.erase(last) == Result::ok);
        CHECK(narrow.resolve_copy(last, 1, out) == Result::not_found);
    }
    CHECK(narrow.insert({1, 256, 1}, last) == Result::full);
    CHECK(narrow.resolve_copy(earliest, 1, out) == Result::not_found);
    CHECK(narrow.reset());
    CHECK(narrow.insert({1, 256, 1}, last) == Result::ok);
    CHECK(last.domain != earliest.domain);
    CHECK(narrow.resolve_copy(earliest, 1, out) == Result::not_found);
    std::atomic<std::uint64_t> exhausted{std::numeric_limits<std::uint64_t>::max()};
    CHECK(detail::take_domain(exhausted) == std::numeric_limits<std::uint64_t>::max());
    CHECK(detail::take_domain(exhausted) == 0);
    CHECK(detail::take_domain(exhausted) == 0);

    std::puts("host entity identity handles: stale, reset, domain, type, capacity, exhaustion PASS");
    return 0;
}
