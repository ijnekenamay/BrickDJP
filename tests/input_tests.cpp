#include "core/input/InputMapper.h"
#include "core/input/InputProcessor.h"
#include "core/input/InputTypes.h"
#include "core/input/StickFilter.h"

#include <cmath>
#include <cstdlib>
#include <vector>

namespace {

using djplayer::input::ActionEvent;
using djplayer::input::ActionEventType;
using djplayer::input::InputEvent;
using djplayer::input::InputEventType;
using djplayer::input::InputLayer;
using djplayer::input::InputMapper;
using djplayer::input::InputProcessor;
using djplayer::input::LogicalAction;
using djplayer::input::ModifierState;
using djplayer::input::PhysicalControl;
using djplayer::input::StickConfig;
using djplayer::input::StickCurve;
using djplayer::input::StickFilter;

void expect(bool condition) {
    if (!condition) {
        std::abort();
    }
}

void expectNear(float actual, float expected, float tolerance = 0.0001F) {
    expect(std::fabs(actual - expected) <= tolerance);
}

InputEvent buttonDown(std::int64_t timestamp_us,
                      PhysicalControl control) {
    return InputEvent{timestamp_us, control, InputEventType::ButtonDown, 1.0F};
}

InputEvent buttonUp(std::int64_t timestamp_us, PhysicalControl control) {
    return InputEvent{timestamp_us, control, InputEventType::ButtonUp, 0.0F};
}

InputEvent axis(std::int64_t timestamp_us,
                PhysicalControl control,
                float value) {
    return InputEvent{timestamp_us, control, InputEventType::AxisMotion, value};
}

void testLayerPriority() {
    ModifierState state;
    expect(djplayer::input::resolveLayer(state) == InputLayer::Base);

    state.shift = true;
    expect(djplayer::input::resolveLayer(state) == InputLayer::Shift);

    state.hot_cue = true;
    expect(djplayer::input::resolveLayer(state) == InputLayer::HotCue);

    state.jump = true;
    expect(djplayer::input::resolveLayer(state) == InputLayer::Jump);

    state.loop = true;
    expect(djplayer::input::resolveLayer(state) == InputLayer::Loop);
}

void testMapper() {
    const InputMapper mapper;
    const ModifierState none;

    const auto play = mapper.map(PhysicalControl::ButtonA, InputLayer::Base,
                                 none);
    expect(play.has_value());
    expect(play->action == LogicalAction::PlayPause);

    const auto tempo_up = mapper.map(PhysicalControl::DpadUp,
                                     InputLayer::Base, none);
    expect(tempo_up.has_value());
    expect(tempo_up->action == LogicalAction::TempoUp);

    ModifierState shift;
    shift.shift = true;
    const auto slip =
        mapper.map(PhysicalControl::ButtonA, InputLayer::Shift, shift);
    expect(slip.has_value());
    expect(slip->action == LogicalAction::Slip);

    ModifierState hot_cue;
    hot_cue.hot_cue = true;
    const auto cue_a =
        mapper.map(PhysicalControl::ButtonA, InputLayer::HotCue, hot_cue);
    expect(cue_a.has_value());
    expect(cue_a->action == LogicalAction::HotCueA);

    hot_cue.shift = true;
    const auto call =
        mapper.map(PhysicalControl::ButtonA, InputLayer::HotCue, hot_cue);
    expect(call.has_value());
    expect(call->action == LogicalAction::HotCueCall);
    expectNear(call->value, 0.0F);

    hot_cue.remove = true;
    const auto remove =
        mapper.map(PhysicalControl::ButtonA, InputLayer::HotCue, hot_cue);
    expect(remove.has_value());
    expect(remove->action == LogicalAction::HotCueDelete);
    expectNear(remove->value, 0.0F);

    const auto slot_h =
        mapper.map(PhysicalControl::DpadLeft, InputLayer::HotCue, hot_cue);
    expect(slot_h.has_value());
    expect(slot_h->action == LogicalAction::HotCueDelete);
    expectNear(slot_h->value, 7.0F);

    expect(!mapper.map(PhysicalControl::Start, InputLayer::Loop, none)
                .has_value());
}

void testPressRelease() {
    InputProcessor processor;
    std::vector<ActionEvent> out;

    processor.onEvent(buttonDown(0, PhysicalControl::ButtonA), out);
    expect(out.size() == 1);
    expect(out[0].action == LogicalAction::PlayPause);
    expect(out[0].type == ActionEventType::Press);

    out.clear();
    processor.onEvent(buttonUp(5'000, PhysicalControl::ButtonA), out);
    expect(out.size() == 1);
    expect(out[0].action == LogicalAction::PlayPause);
    expect(out[0].type == ActionEventType::Release);
}

void testShiftLayer() {
    InputProcessor processor;
    std::vector<ActionEvent> out;

    processor.onEvent(buttonDown(0, PhysicalControl::L1), out);
    expect(out.empty());
    expect(processor.layer() == InputLayer::Shift);

    processor.onEvent(buttonDown(1'000, PhysicalControl::ButtonA), out);
    expect(out.size() == 1);
    expect(out[0].action == LogicalAction::Slip);
    expect(out[0].type == ActionEventType::Press);

    out.clear();
    processor.onEvent(buttonUp(2'000, PhysicalControl::ButtonA), out);
    expect(out.size() == 1);
    expect(out[0].type == ActionEventType::Release);

    out.clear();
    processor.onEvent(buttonUp(2'500, PhysicalControl::L1), out);
    expect(out.empty());
    expect(processor.layer() == InputLayer::Base);
}

void testHotCueModifiers() {
    InputProcessor processor;
    std::vector<ActionEvent> out;

    processor.onEvent(buttonDown(0, PhysicalControl::R1), out);
    expect(out.empty());
    expect(processor.layer() == InputLayer::HotCue);

    processor.onEvent(buttonDown(1'000, PhysicalControl::L1), out);
    expect(out.empty());
    expect(processor.layer() == InputLayer::HotCue);

    processor.onEvent(buttonDown(2'000, PhysicalControl::ButtonA), out);
    expect(out.size() == 1);
    expect(out[0].action == LogicalAction::HotCueCall);
    expectNear(out[0].value, 0.0F);

    out.clear();
    processor.onEvent(buttonUp(3'000, PhysicalControl::ButtonA), out);
    processor.onEvent(buttonUp(3'100, PhysicalControl::L1), out);
    processor.onEvent(buttonUp(3'200, PhysicalControl::R1), out);
    expect(processor.layer() == InputLayer::Base);

    out.clear();
    processor.onEvent(buttonDown(4'000, PhysicalControl::R1), out);
    processor.onEvent(buttonDown(4'100, PhysicalControl::Select), out);
    processor.onEvent(buttonDown(4'200, PhysicalControl::DpadLeft), out);
    expect(out.size() == 1);
    expect(out[0].action == LogicalAction::HotCueDelete);
    expectNear(out[0].value, 7.0F);
}

void testLoopReloopModifier() {
    InputProcessor processor;
    std::vector<ActionEvent> out;

    processor.onEvent(buttonDown(0, PhysicalControl::L2), out);
    expect(processor.layer() == InputLayer::Loop);
    expect(out.empty());

    processor.onEvent(buttonDown(1'000, PhysicalControl::R1), out);
    expect(out.size() == 1);
    expect(out[0].action == LogicalAction::ReloopExit);
    expect(out[0].type == ActionEventType::Press);

    out.clear();
    processor.onEvent(buttonUp(2'000, PhysicalControl::R1), out);
    expect(out.size() == 1);
    expect(out[0].action == LogicalAction::ReloopExit);
    expect(out[0].type == ActionEventType::Release);
    expect(processor.layer() == InputLayer::Loop);
}

void testLongPressL3() {
    InputProcessor processor;
    std::vector<ActionEvent> out;

    processor.onEvent(buttonDown(0, PhysicalControl::L3), out);
    expect(out.empty());

    processor.tick(399'000, out);
    expect(out.empty());

    processor.tick(400'000, out);
    expect(out.size() == 1);
    expect(out[0].action == LogicalAction::ZoomGridToggle);
    expect(out[0].type == ActionEventType::Trigger);

    out.clear();
    processor.onEvent(buttonUp(500'000, PhysicalControl::L3), out);
    expect(out.empty());
}

void testShortPressL3() {
    InputProcessor processor;
    std::vector<ActionEvent> out;

    processor.onEvent(buttonDown(0, PhysicalControl::L3), out);
    processor.onEvent(buttonUp(200'000, PhysicalControl::L3), out);
    expect(out.size() == 1);
    expect(out[0].action == LogicalAction::TempoReset);
    expect(out[0].type == ActionEventType::Trigger);
}

void testMenuLongPress() {
    InputProcessor processor;
    std::vector<ActionEvent> out;

    processor.onEvent(buttonDown(0, PhysicalControl::Menu), out);
    processor.tick(450'000, out);
    expect(out.size() == 1);
    expect(out[0].action == LogicalAction::Utility);

    out.clear();
    processor.onEvent(buttonUp(600'000, PhysicalControl::Menu), out);
    expect(out.empty());
}

void testRepeat() {
    InputProcessor processor;
    std::vector<ActionEvent> out;

    processor.onEvent(buttonDown(0, PhysicalControl::DpadUp), out);
    expect(out.size() == 1);
    expect(out[0].action == LogicalAction::TempoUp);
    expect(out[0].type == ActionEventType::Press);

    out.clear();
    processor.tick(299'000, out);
    expect(out.empty());

    processor.tick(300'000, out);
    expect(out.size() == 1);
    expect(out[0].type == ActionEventType::Repeat);
    expectNear(out[0].value, 1.0F);

    out.clear();
    processor.tick(360'000, out);
    expect(out.size() == 1);
    expectNear(out[0].value, 1.0F);

    out.clear();
    processor.tick(1'500'000, out);
    expect(!out.empty());
    expect(out.back().type == ActionEventType::Repeat);
    expectNear(out.back().value, 10.0F);

    out.clear();
    processor.onEvent(buttonUp(1'600'000, PhysicalControl::DpadUp), out);
    expect(out.size() == 1);
    expect(out[0].type == ActionEventType::Release);

    out.clear();
    processor.tick(2'000'000, out);
    expect(out.empty());
}

void testAxisLayer() {
    InputProcessor processor;
    std::vector<ActionEvent> out;

    processor.onEvent(axis(0, PhysicalControl::RightStickX, 0.5F), out);
    expect(out.size() == 1);
    expect(out[0].action == LogicalAction::JogAxis);
    expect(out[0].type == ActionEventType::Axis);
    expectNear(out[0].value, 0.5F);

    out.clear();
    processor.onEvent(buttonDown(1'000, PhysicalControl::L1), out);
    processor.onEvent(axis(2'000, PhysicalControl::RightStickX, -0.25F), out);
    expect(out.size() == 1);
    expect(out[0].action == LogicalAction::OverviewScrub);
    expectNear(out[0].value, -0.25F);
}

void testReleaseAll() {
    InputProcessor processor;
    std::vector<ActionEvent> out;

    processor.onEvent(buttonDown(0, PhysicalControl::ButtonA), out);
    processor.onEvent(buttonDown(1'000, PhysicalControl::L1), out);
    out.clear();

    processor.releaseAll(2'000, out);
    expect(out.size() == 1);
    expect(out[0].action == LogicalAction::PlayPause);
    expect(out[0].type == ActionEventType::Release);
    expect(processor.layer() == InputLayer::Base);
}

void testStickFilter() {
    StickFilter filter;
    expectNear(filter.process(0.05F), 0.0F);
    expectNear(filter.process(0.55F), 0.5F);
    expectNear(filter.process(-0.55F), -0.5F);
    expectNear(filter.process(1.0F), 1.0F);

    StickConfig square;
    square.deadzone = 0.10F;
    square.curve = StickCurve::Square;
    filter.setConfig(square);
    expectNear(filter.process(0.55F), 0.25F);

    StickConfig centered;
    centered.deadzone = 0.0F;
    filter.setConfig(centered);
    filter.setCenter(0.20F);
    expectNear(filter.process(0.20F), 0.0F);
    expectNear(filter.process(0.60F), 0.5F);

    filter.calibrate(-0.20F);
    expectNear(filter.process(-0.20F), 0.0F);
}

}  // namespace

int main() {
    testLayerPriority();
    testMapper();
    testPressRelease();
    testShiftLayer();
    testHotCueModifiers();
    testLoopReloopModifier();
    testLongPressL3();
    testShortPressL3();
    testMenuLongPress();
    testRepeat();
    testAxisLayer();
    testReleaseAll();
    testStickFilter();
    return 0;
}
