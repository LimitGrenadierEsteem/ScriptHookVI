#include "protected_entity_read.h"
#include <cstdio>
#include <future>
#include <optional>
#include <thread>

using namespace sunward::host::entities;
#define CHECK(condition) do { if (!(condition)) { \
    std::fprintf(stderr, "check failed at line %d: %s\n", __LINE__, #condition); \
    return 1; } } while (false)

// Entirely synthetic, single-slot source. No game memory or native calls.
namespace {
constexpr std::uint32_t kind = 7;
struct Payload { std::uint64_t serial = 0; };
using Sample = Snapshot<Payload>;

bool equal(const Sample& a, const Sample& b) {
    return a.identity.source_id == b.identity.source_id &&
           a.identity.incarnation == b.identity.incarnation &&
           a.identity.kind == b.identity.kind &&
           a.payload.serial == b.payload.serial;
}

struct Pause {
    std::promise<void> entered;
    std::shared_future<void> resume;
};

struct FakeSource {
    std::mutex lifetime;
    Identity identity{42, 1, kind};
    Payload payload{1};
    bool live = true;
    bool ready = true;
    bool fail_after_write = false;
    Pause* pause = nullptr;
    unsigned copies = 0;

    // All source mutations and matching host lifecycle operations take this
    // same mutex. A real backend must prove its equivalent independently.
    struct ReadScope {
        FakeSource& source;
        std::unique_lock<std::mutex> lock;

        Result copy_current(const Identity& expected, Payload& out) {
            if (!lock.owns_lock()) return Result::unavailable;
            if (!source.live || source.identity.source_id != expected.source_id ||
                source.identity.incarnation != expected.incarnation ||
                source.identity.kind != expected.kind)
                return Result::not_found;
            if (source.pause) {
                source.pause->entered.set_value();
                source.pause->resume.wait();
            }
            ++source.copies;
            out = source.payload;
            return source.fail_after_write ? Result::unavailable : Result::ok;
        }
    };

    std::optional<ReadScope> try_enter_read() {
        std::unique_lock<std::mutex> lock(lifetime, std::try_to_lock);
        if (!lock.owns_lock() || !ready) return std::nullopt;
        return ReadScope{*this, std::move(lock)};
    }

    // Caller holds lifetime protection. Same source slot, new incarnation.
    void recreate_locked() {
        live = false;
        ++identity.incarnation;
        payload.serial = identity.incarnation;
        live = true;
    }
};
}

int main() {
    Handles<1> handles;
    FakeSource source;
    const Sample sentinel{{99, 99, 99}, {99}};
    Sample out = sentinel;
    Handle original{};
    {
        std::lock_guard<std::mutex> lock(source.lifetime);
        CHECK(handles.insert(source.identity, original) == Result::ok);
    }
    CHECK(read_protected(handles, source, original, 0, out) == Result::invalid_argument);
    CHECK(read_protected(handles, source, original, kind + 1, out) == Result::not_found);
    CHECK(equal(out, sentinel));
    CHECK(source.copies == 0);
    CHECK(read_protected(handles, source, original, kind, out) == Result::ok);
    CHECK(out.identity.incarnation == 1 && out.payload.serial == 1);

    // Partial native copy, or an unavailable scope, must never publish output.
    source.fail_after_write = true;
    out = sentinel;
    CHECK(read_protected(handles, source, original, kind, out) == Result::unavailable);
    CHECK(equal(out, sentinel));
    source.fail_after_write = false;
    source.ready = false;
    CHECK(read_protected(handles, source, original, kind, out) == Result::unavailable);
    CHECK(equal(out, sentinel));
    source.ready = true;
    // A competing native writer prevents the reader entering a protected phase.
    Result busy = Result::ok;
    {
        std::unique_lock<std::mutex> lock(source.lifetime);
        std::thread blocked_reader([&] {
            busy = read_protected(handles, source, original, kind, out);
        });
        blocked_reader.join();
    }
    CHECK(busy == Result::unavailable && equal(out, sentinel));

    // Delayed host invalidation: host still resolves, but source must reject
    // a destroyed object and then the replacement in the same native slot.
    {
        std::lock_guard<std::mutex> lock(source.lifetime);
        source.live = false;
    }
    Identity host_identity{};
    CHECK(handles.resolve_copy(original, kind, host_identity) == Result::ok);
    CHECK(read_protected(handles, source, original, kind, out) == Result::not_found);
    CHECK(equal(out, sentinel));
    {
        std::lock_guard<std::mutex> lock(source.lifetime);
        source.recreate_locked();
    }
    CHECK(read_protected(handles, source, original, kind, out) == Result::not_found);
    CHECK(equal(out, sentinel));
    Handle replacement{};
    {
        std::lock_guard<std::mutex> lock(source.lifetime);
        CHECK(handles.erase(original) == Result::ok);
        CHECK(handles.insert(source.identity, replacement) == Result::ok);
    }
    CHECK(original.slot == replacement.slot);
    CHECK(original.generation != replacement.generation);
    CHECK(read_protected(handles, source, original, kind, out) == Result::not_found);
    CHECK(read_protected(handles, source, replacement, kind, out) == Result::ok);
    CHECK(out.identity.incarnation == 2 && out.payload.serial == 2);

    // Deterministic two-thread test: pause inside the guarded copy, then
    // observe the writer's actual failed acquisition before resuming.
    std::promise<void> resume;
    Pause pause{std::promise<void>{}, resume.get_future().share()};
    auto entered = pause.entered.get_future();
    std::promise<bool> blocked;
    auto observed = blocked.get_future();
    source.pause = &pause;
    Sample concurrent = sentinel;
    Result read_result = Result::unavailable, erase_result = Result::unavailable;
    Result insert_result = Result::unavailable;
    Handle next{};
    std::thread reader([&] {
        read_result = read_protected(handles, source, replacement, kind, concurrent);
    });
    entered.wait();
    std::thread writer([&] {
        std::unique_lock<std::mutex> lock(source.lifetime, std::try_to_lock);
        blocked.set_value(!lock.owns_lock());
        if (!lock.owns_lock()) lock.lock();
        erase_result = handles.erase(replacement);
        source.recreate_locked();
        insert_result = handles.insert(source.identity, next);
    });
    const bool writer_was_blocked = observed.get();
    resume.set_value();
    reader.join();
    writer.join();
    source.pause = nullptr;
    CHECK(writer_was_blocked);
    CHECK(read_result == Result::ok);
    CHECK(concurrent.identity.incarnation == 2 && concurrent.payload.serial == 2);
    CHECK(erase_result == Result::ok && insert_result == Result::ok);
    CHECK(next.slot == replacement.slot && next.generation != replacement.generation);
    CHECK(read_protected(handles, source, replacement, kind, out) == Result::not_found);
    CHECK(read_protected(handles, source, next, kind, out) == Result::ok);
    CHECK(out.identity.incarnation == 3 && out.payload.serial == 3);
    // The previously returned owned snapshot has not changed.
    CHECK(concurrent.identity.incarnation == 2 && concurrent.payload.serial == 2);

    // Exercise repeated reuse; each previous handle must remain invalid.
    auto current = next;
    for (unsigned i = 0; i < 2000; ++i) {
        const auto stale = current;
        {
            std::lock_guard<std::mutex> lock(source.lifetime);
            CHECK(handles.erase(stale) == Result::ok);
            source.recreate_locked();
            CHECK(handles.insert(source.identity, current) == Result::ok);
        }
        out = sentinel;
        CHECK(read_protected(handles, source, stale, kind, out) == Result::not_found);
        CHECK(equal(out, sentinel));
        CHECK(read_protected(handles, source, current, kind, out) == Result::ok);
        CHECK(out.identity.incarnation == 4 + i && out.payload.serial == 4 + i);
    }

    // A new world may recycle both source identity and incarnation.
    const auto old_world = current;
    {
        std::lock_guard<std::mutex> lock(source.lifetime);
        CHECK(handles.reset());
        source.identity = {42, 1, kind};
        source.payload = {1};
        CHECK(handles.insert(source.identity, current) == Result::ok);
    }
    CHECK(current.domain != old_world.domain);
    out = sentinel;
    CHECK(read_protected(handles, source, old_world, kind, out) == Result::not_found);
    CHECK(equal(out, sentinel));
    CHECK(read_protected(handles, source, current, kind, out) == Result::ok);
    CHECK(out.identity.incarnation == 1 && out.payload.serial == 1);

    std::puts("synthetic protected read: delayed invalidation, contention, concurrent destruction, 2000 reuse cycles, world reset PASS");
    return 0;
}
