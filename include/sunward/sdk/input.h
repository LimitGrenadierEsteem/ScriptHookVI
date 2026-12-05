#pragma once
#include <sunward_extensions.h>
#include <optional>

namespace sunward::sdk {
// These are observations of the copied GameInput adapter sample, never
// a query of physical keys, title actions, or a persistent controller ID.
enum class InputState { unknown, not_reported, held };

class FrameInput final {
public:
    explicit FrameInput(const SunwardFrameContextV1& frame) noexcept {
        if(frame.size<sizeof(frame)||frame.version!=1
            ||(frame.phase!=SUNWARD_FRAME_BEGIN&&frame.phase!=SUNWARD_FRAME_END)
            ||frame.input_health.size<sizeof(frame.input_health)||frame.input_health.version!=1
            ||frame.input.size<sizeof(frame.input)||frame.input.version!=1
            ||frame.input.connected_pads>4||frame.input.key_count>64)
            return;
        health_=frame.input_health;
        available_=frame.input.available!=0
            &&(health_.flags&SUNWARD_INPUT_HEALTH_PUBLISHED)
            &&(health_.flags&SUNWARD_INPUT_HEALTH_AVAILABLE)
            &&health_.connected_pads==frame.input.connected_pads
            &&health_.key_count==frame.input.key_count;
        if(!available_)return;
        snapshot_=frame.input;
        new_sample_=(frame.flags&SUNWARD_FRAME_NEW_INPUT_SAMPLE)!=0;
    }
    bool available() const noexcept {return available_;}
    bool new_sample() const noexcept {return available_&&new_sample_;}
    uint64_t age_ms() const noexcept {
        return available_&&(health_.flags&SUNWARD_INPUT_HEALTH_SOURCE_OBSERVED)?
            health_.source_observed_age_ms:SUNWARD_SESSION_AGE_UNKNOWN;
    }
    // Age is since the Hook first observed this producer timestamp, at capture.
    bool fresh(uint64_t max_age_ms) const noexcept {
        const auto age=age_ms();
        return age!=SUNWARD_SESSION_AGE_UNKNOWN&&age<=max_age_ms;
    }
    uint32_t pad_count() const noexcept {return available_?snapshot_.connected_pads:0;}
    uint32_t key_count() const noexcept {return available_?snapshot_.key_count:0;}
    bool keys_may_be_truncated() const noexcept {return available_&&snapshot_.key_count==64;}
    std::optional<SunwardInputPadV1> pad(uint32_t index) const noexcept {
        if(index>=pad_count())return std::nullopt;
        return snapshot_.pads[index];
    }
    std::optional<SunwardInputKeyV1> key_record(uint32_t index) const noexcept {
        if(index>=key_count())return std::nullopt;
        return snapshot_.keys[index];
    }
    InputState key(uint32_t virtual_key) const noexcept {
        if(!available_||!virtual_key||virtual_key>255)return InputState::unknown;
        for(uint32_t i=0;i<key_count();++i)
            if(snapshot_.keys[i].virtual_key==virtual_key)return InputState::held;
        // The producer caps key records at 64; absence is inconclusive at capacity.
        return keys_may_be_truncated()?InputState::unknown:InputState::not_reported;
    }
    // Returns unknown unless the captured source age is within the policy.
    InputState key_fresh(uint32_t virtual_key,uint64_t max_age_ms=100) const noexcept {
        return fresh(max_age_ms)?key(virtual_key):InputState::unknown;
    }
    InputState buttons_fresh(uint32_t compact_pad_index,uint32_t all_mask,
        uint64_t max_age_ms=100) const noexcept {
        return fresh(max_age_ms)?buttons(compact_pad_index,all_mask):InputState::unknown;
    }
    InputState buttons(uint32_t compact_pad_index,uint32_t all_mask) const noexcept {
        constexpr uint32_t known=SUNWARD_PAD_MENU|SUNWARD_PAD_VIEW|SUNWARD_PAD_A|SUNWARD_PAD_B|
            SUNWARD_PAD_X|SUNWARD_PAD_Y|SUNWARD_PAD_UP|SUNWARD_PAD_DOWN|SUNWARD_PAD_LEFT|SUNWARD_PAD_RIGHT|
            SUNWARD_PAD_LEFT_SHOULDER|SUNWARD_PAD_RIGHT_SHOULDER|SUNWARD_PAD_LEFT_STICK|SUNWARD_PAD_RIGHT_STICK;
        const auto value=pad(compact_pad_index);
        if(!value||!all_mask||(all_mask&~known))return InputState::unknown;
        return (value->buttons&all_mask)==all_mask?InputState::held:InputState::not_reported;
    }
private:
    SunwardInputSnapshotV1 snapshot_{};
    SunwardInputHealthV1 health_{};
    bool available_=false,new_sample_=false;
};
}
