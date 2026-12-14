#pragma once
#include "events_test.h"

namespace v170_test {
inline void test_defrost() {
    using Phase = ComfortzoneOperating170::DefrostPhase;
    Fixture f;
    auto read = [&]() { return f.hp.operating_170(); };
    auto status = [&](byte mode, int exhaust) {
        Bytes data(0x42 - 0x17);
        data[0] = 0x28;
        data[1] = mode;
        data[4] = mode == 0x1a ? 0x16 : 0x10;
        data[0x38 - 0x17] = 242;
        data[0x40 - 0x17] = byte(exhaust);
        data[0x41 - 0x17] = byte(uint16_t(exhaust) >> 8);
        f.send(reply(1, 0x17, data));
    };
    auto reading = [](uint16_t frequency, uint16_t timer, uint16_t threshold, uint16_t heater) {
        Bytes data(0x33d - 0x2e9);
        auto put = [&](int addr, unsigned value) {
            data[addr - 0x2e9] = byte(value);
            data[addr - 0x2e9 + 1] = byte(value >> 8);
        };
        put(0x2e9, frequency);
        put(0x313, frequency * 8);
        put(0x315, heater);
        put(0x319, frequency * 8 + heater);
        put(0x321, frequency * 3);
        put(0x339, timer);
        put(0x33b, threshold);
        return data;
    };
    auto feed = [&](const Bytes &bytes) { f.send(reply(1, 0x2e9, bytes)); };
    assert(read().defrost_phase == Phase::UNKNOWN);
    status(0x2a, -150);
    feed(reading(450, 123, 999, 0));
    assert(read().defrost_phase == Phase::INACTIVE && read().defrost_heater_w == 0);
    status(0x3a, -150);
    feed(reading(420, 123, 999, 0));
    assert(read().defrost_phase == Phase::RAMP_DOWN && !read().defrost);
    assert(read().defrost_threshold == 9.6f && std::isnan(read().defrost_remaining));
    status(0x1a, 25);
    feed(reading(0, 123, 96, 1500));
    assert(read().defrost_phase == Phase::DEFROST && read().defrost_heater_w == 1500);
    feed(reading(0, 105, 96, 1500));
    assert(std::isnan(read().defrost_remaining));
    test_millis = 0xfffff900u;
    status(0x1a, 108);
    feed(reading(0, 105, 96, 1500));
    assert(read().defrost_phase == Phase::COUNTDOWN && read().defrost_remaining == 105);
    test_millis += 3000;
    assert(read().defrost_remaining == 102 && read().defrost_threshold == 9.6f);
    f.send(reply(1, 0x339, {8,0}));
    assert(read().defrost_remaining == 102);
    auto partial = reading(0, 90, 96, 1500);
    partial.pop_back();
    feed(partial);
    assert(std::isnan(read().defrost_remaining) && std::isnan(read().defrost_threshold));
    feed(reading(0, 88, 999, 0));
    assert(std::isnan(read().defrost_remaining) && std::isnan(read().defrost_threshold));
    feed(reading(0, 80, 120, 0));
    assert(std::isnan(read().defrost_remaining));
    feed(reading(0, 7, 96, 0));
    assert(read().defrost_remaining == 7);
    test_millis += 7000;
    assert(std::isnan(read().defrost_remaining));
    status(0x2a, 130);
    assert(std::isnan(read().defrost_heater_w));
    feed(reading(320, 0, 96, 500));
    assert(read().defrost_phase == Phase::INACTIVE && read().defrost_heater_w == 0);
    test_millis += 45001;
    assert(read().defrost_phase == Phase::UNKNOWN && std::isnan(read().defrost_threshold));
    assert(std::isnan(read().defrost_heater_w));
}
}
