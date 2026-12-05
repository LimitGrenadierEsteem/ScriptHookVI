#pragma once
#include <cstdint>

namespace sunward::sdk {

// Common SDK/CDK UI-independent visibility and animation.
enum class RevealStyle : unsigned { unfold = 0, fade = 1 };

// Worker-confined visibility state. Keep sampling while hidden and unfocused.
// The first foreground sample arms input without toggling, so a held key from
// another application (or from before startup) cannot accidentally hide/show.
class VisibilityToggle final {
public:
    bool update(bool game_foreground, bool key_down) noexcept {
        const bool changed = game_foreground && focused_ && key_down && !key_down_;
        focused_ = game_foreground;
        key_down_ = key_down;
        if (changed) visible_ = !visible_;
        return changed;
    }

    bool visible() const noexcept { return visible_; }

    // A new host start uses StartVisible; recovery need not reset this choice.
    void reset(bool shown = true) noexcept {
        visible_ = shown;
        focused_ = false;
        key_down_ = false;
    }

private:
    bool visible_ = true;
    bool focused_ = false;
    bool key_down_ = false;
};

// Presentation-only, worker-confined reveal state. Default duration is 200 ms.
// Integer phase avoids accumulating floating-point timing drift; easing
// is applied only when sampled. Reversing keeps the current phase continuous.
class RevealAnimation final {
public:
    static constexpr std::uint64_t duration_ms = 200;

    // Configure before reset for a new worker/session. A mid-transition change
    // retains its normalized phase; zero duration immediately reaches target.
    void configure(unsigned duration) noexcept {
        const auto next = duration <= 2000 ? duration : duration_ms;
        phase_ms_ = transition_ms_
            ? phase_ms_ * next / transition_ms_
            : (target_shown_ ? next : 0);
        transition_ms_ = next;
    }

    void reset(bool shown = false, std::uint64_t now_ms = 0) noexcept {
        phase_ms_ = shown ? transition_ms_ : 0;
        target_shown_ = shown;
        last_ms_ = now_ms;
    }

    void set_target(bool shown, std::uint64_t now_ms) noexcept {
        // Account for elapsed time in the previous direction before applying
        // new input. A reversal must not be backdated to the previous sample.
        sample(now_ms);
        target_shown_ = shown;
    }

    double sample(std::uint64_t now_ms) noexcept {
        // A duplicate or backwards clock sample cannot advance or rewind time.
        if (now_ms <= last_ms_) return progress();
        const auto elapsed = now_ms - last_ms_;
        last_ms_ = now_ms;
        const auto remaining = target_shown_ ? transition_ms_ - phase_ms_ : phase_ms_;
        const auto step = elapsed < remaining ? elapsed : remaining;
        if (target_shown_) phase_ms_ += step;
        else phase_ms_ -= step;
        return progress();
    }

    double progress() const noexcept {
        if (!transition_ms_) return target_shown_ ? 1.0 : 0.0;
        const double phase = static_cast<double>(phase_ms_) / transition_ms_;
        return phase * phase * (3.0 - 2.0 * phase); // Smoothstep, exact endpoints.
    }

    bool active() const noexcept {
        return transition_ms_ && phase_ms_ != (target_shown_ ? transition_ms_ : 0);
    }

private:
    std::uint64_t transition_ms_ = duration_ms;
    std::uint64_t phase_ms_ = 0;
    std::uint64_t last_ms_ = 0;
    bool target_shown_ = false;
};

} // namespace sunward::sdk
