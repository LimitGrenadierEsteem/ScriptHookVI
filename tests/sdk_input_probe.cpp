#include <sunward/sdk/sdk.h>
#include <iostream>
using namespace sunward::sdk;
#define CHECK(x) do{if(!(x)){std::cerr<<"FAIL line "<<__LINE__<<": " #x "\n";return 1;}}while(0)
int main(){
    SunwardFrameContextV1 f{};
    CHECK(!FrameInput(f).available());
    f.size=sizeof(f);f.version=1;f.phase=SUNWARD_FRAME_BEGIN;
    f.input.size=sizeof(f.input);f.input.version=1;f.input.available=1;
    f.input_health.size=sizeof(f.input_health);f.input_health.version=1;
    f.input_health.flags=SUNWARD_INPUT_HEALTH_PUBLISHED|SUNWARD_INPUT_HEALTH_AVAILABLE|SUNWARD_INPUT_HEALTH_SOURCE_OBSERVED;
    f.input_health.source_observed_age_ms=20;
    f.flags=SUNWARD_FRAME_NEW_INPUT_SAMPLE;
    f.input.connected_pads=f.input_health.connected_pads=1;
    f.input.key_count=f.input_health.key_count=1;
    f.input.pads[0].buttons=SUNWARD_PAD_A|SUNWARD_PAD_X;
    f.input.keys[0].virtual_key=0x41;
    f.input.keys[1].virtual_key=0x42;
    FrameInput input(f);
    CHECK(input.available()&&input.new_sample()&&input.fresh(20)&&!input.fresh(19));
    CHECK(input.pad_count()==1&&input.key_count()==1&&!input.keys_may_be_truncated());
    CHECK(input.key(0x41)==InputState::held&&input.key(0x42)==InputState::not_reported);
    CHECK(input.key_fresh(0x41,20)==InputState::held);
    CHECK(input.key_fresh(0x41,19)==InputState::unknown);
    CHECK(input.buttons_fresh(0,SUNWARD_PAD_A,19)==InputState::unknown);
    CHECK(input.key(0)==InputState::unknown&&input.key(256)==InputState::unknown);
    CHECK(input.buttons(0,SUNWARD_PAD_A|SUNWARD_PAD_X)==InputState::held);
    CHECK(input.buttons(0,SUNWARD_PAD_A|SUNWARD_PAD_B)==InputState::not_reported);
    CHECK(input.buttons(1,SUNWARD_PAD_A)==InputState::unknown&&input.buttons(0,0)==InputState::unknown);
    CHECK(input.buttons(0,0x80000000u)==InputState::unknown);
    CHECK(input.pad(0)&&!input.pad(1)&&input.key_record(0)&&!input.key_record(1));
    f.input.keys[0].virtual_key=0x43;
    CHECK(input.key(0x41)==InputState::held); // owned immutable copy
    f.input.key_count=f.input_health.key_count=64;
    CHECK(FrameInput(f).keys_may_be_truncated()&&FrameInput(f).key(0x99)==InputState::unknown);
    CHECK(FrameInput(f).key(0x43)==InputState::held);
    f.input.key_count=65;CHECK(!FrameInput(f).available());
    f.input.key_count=1;CHECK(!FrameInput(f).available()); // inconsistent producer metadata
    f.input_health.key_count=1;
    f.input_health.flags&=~SUNWARD_INPUT_HEALTH_SOURCE_OBSERVED;
    CHECK(FrameInput(f).available()&&!FrameInput(f).fresh(UINT64_MAX));
    f.input.available=0;CHECK(!FrameInput(f).available());
    CHECK(FrameInput(f).key(0x43)==InputState::unknown&&!FrameInput(f).pad(0));
    Game game{Host{}};
    const auto frame=game.frame();CHECK(!frame&&frame.code==SUNWARD_NOT_READY&&frame.value.size==0);
    CHECK(!game.version()&&!game.integration()&&!game.input_health());
    std::cout<<"Input state, truncation, freshness, owned copies and value results PASS\n";return 0;
}
