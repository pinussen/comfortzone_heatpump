#pragma once
#include "events_test.h"

namespace v170_test {
inline void test_diagnostics() {
    {
        ComfortzoneOperating170 m;
        const byte defrost[] = {0x28,0x1a,0,0,0x16}, water[] = {0x28,0x2e,0,0,0x10};
        const byte idle[] = {0x28,0x08,0,0,0x10};
        m.power(0,0,500,500,0,100);
        m.outputs(0x3002,200);
        assert(m.result(200).heater_destination == CZMD_UNKNOWN);
        m.status(defrost,300);
        assert(m.result(300).heater_destination == CZMD_ROOM_HEATING);
        assert(m.result(300).heater_only && m.result(300).defrost);
        m.outputs(0x3002,8000);
        assert(m.result(8000).heater_destination == CZMD_ROOM_HEATING);
        m.outputs(0x3022,8100);
        assert(m.result(8100).heater_destination == CZMD_UNKNOWN);
        m.status(water,8200);
        assert(m.result(8200).heater_destination == CZMD_UNKNOWN);
        m.power(300,2376,500,2876,1131,8300);
        assert(m.result(8300).heater_destination == CZMD_HOT_WATER);
        assert(std::isnan(m.result(8300).water_input)); // no accounting change
        m.power(300,2376,500,2876,1131,28000);
        m.outputs(0x3022,37000);
        m.status(water,45000);
        assert(m.result(53400).heater_destination == CZMD_UNKNOWN); // expired triplet
        m.status(defrost,60000);
        m.outputs(0x3022,60001);
        m.power(0,0,500,500,0,60002);
        assert(m.result(60002).heater_destination == CZMD_UNKNOWN); // conflicting water flag
        m.outputs(0x3004,60003);
        assert(m.result(60003).heater_destination == CZMD_UNKNOWN); // 1 kW vs 500 W
        m.outputs(0x3002,60004);
        m.status(idle,60005);
        assert(m.result(60005).heater_destination == CZMD_UNKNOWN);
        m.power(0,0,0,0,0,60006);
        assert(m.result(60006).heater_destination == CZMD_UNKNOWN);
        m.outputs(0x3000,60007);
        assert(m.result(60007).heater_destination == CZMD_IDLE);
        assert(m.result(110000).heater_destination == CZMD_UNKNOWN);
    }
    Fixture f;
    const auto &s = f.hp.comfortzone_status;
    // Bank 05 long reply, four stage candidate counters preceding unrelated fields.
    Bytes counters(64);
    const byte observed[] = {0x0d,0x63,0,0, 0xba,0x30,0,0, 0xad,0x1c,0,0, 0xae,0x0c,0,0};
    std::memcpy(counters.data()+0x10, observed, sizeof(observed));
    f.send(reply(5, 0, counters));
    assert(s.heater_stage_1_starts == 25357 && s.heater_stage_2_starts == 12474);
    assert(s.heater_stage_3_starts == 7341 && s.heater_stage_4_starts == 3246);
    f.send(reply(5, 0x10, {1,0,1,0, 0xff,0xff,0xff,0xff, 0,0,0}));
    assert(s.heater_stage_1_starts == 65537 && s.heater_stage_2_starts == 12474);
    assert(s.heater_stage_3_starts == 7341);
    f.send(reply(5, 0x2c, Bytes(20))); // frequent short energy read
    assert(s.heater_stage_1_starts == 65537 && s.heater_stage_4_starts == 3246);
    Bytes heating(0x33c - 0x320);
    heating[0x10] = 11;
    heating[0x1a] = 0xe8; heating[0x1b] = 3;
    f.send(reply(0, 0x320, heating));
    assert(s.cw_heater_allowed == 11 && s.circulation_pump_setting == 1000);
    f.send(reply(0, 0x330, {0xf6,0xff}));
    assert(s.cw_heater_allowed == -10);
    f.send(reply(0, 0x330, {0xff,0x7f}));
    assert(s.cw_heater_allowed == -10);
    f.send(reply(0, 0x373, {0x13,2,15,0}));
    assert(s.hot_water_setting == 531 && s.hot_water_hysteresis == 15);
    f.send(reply(0, 0x3fb, {0x66,3,0xd4,0xfe,0x2c,1}));
    assert(s.normal_fan_speed == 870 && s.fan_low_adjustment == -300 && s.fan_boost_adjustment == 300);
    f.send(reply(0, 0x421, {250,0,0x34,3}));
    assert(s.heating_compressor_min_frequency == 250 && s.heating_compressor_max_frequency == 820);
    // 9.3°C outdoor, curve 5, 29.1°C selected, 23.9°C measured.
    // 26.3°C curve contribution + 10 K capped room correction.
    f.send(reply(1, 0x1f3, {0x6b,1,0,0,0,0,100,0}));
    assert(s.calculated_flow_set == 363 && s.flow_room_correction == 100);
    assert(s.flow_before_room_correction == 263);
    f.send(reply(1, 0x1f9, {0xfc,0xff}));
    assert(s.flow_room_correction == -4 && s.flow_before_room_correction == 263);
    f.send(reply(1, 0x1f3, {0x5b,1,0,0,0,0,0xfc})); // truncated correction
    assert(s.calculated_flow_set == 347 && s.flow_before_room_correction == 263);
    f.send(reply(1, 0x1f3, {0x5b,1,0,0,0,0,0x22,0xfc})); // invalid
    assert(s.flow_room_correction == -4 && s.flow_before_room_correction == 263);
    f.send(reply(1, 0x1f3, {0x5b,1,0,0,0,0,0xfc,0xff}));
    assert(s.flow_before_room_correction == 351);
    f.send(reply(1, 0x2b4, {0xbc,2,0,0,0x08,7,0xb0,4}));
    assert(s.hot_water_calculated_setting == 700);
    assert(s.hot_water_runtime_remaining == 1800 && s.hot_water_pause_remaining == 1200);
    // Captured EX50 panel heating frame.
    f.send(frequency_cases[0].raw);
    assert(s.hot_water_calculated_setting == 531 && s.fan_speed_duty == 609);
    assert(s.fireplace_remaining == 0);
    f.send(reply(1, 0x2c7, {0x2b, 1}));
    assert(s.fireplace_remaining == 299);
    f.send(reply(1, 0x2c7, {0xff, 0xff}));
    f.send(reply(1, 0x2c7, {0}));
    assert(s.fireplace_remaining == 299);
    f.send(reply(1, 0x2c7, {0, 0}));
    assert(s.fireplace_remaining == 0);
    assert(s.condensing_temperature == 385 && s.condensing_pressure == 235);
    assert(s.evaporator_pressure == 72 && s.pressure_ratio == 32);
    assert(s.heating_frequency_request == 292 && s.hot_water_frequency_request == 0);
    assert(s.compressor_frequency_request == 292);
    assert(s.expansion_valve_calculated_setting == 245);
    assert(s.expansion_valve_temperature_difference == 253);
    f.send(reply(1, 0x341, {0x8c,0xff}));
    assert(s.expansion_valve_temperature_difference == -116);
    // Reject invalid or partial scalar reads. Fireplace duty may be zero.
    f.send(reply(1, 0x2c3, {0xff,0xff}));
    assert(s.fan_speed_duty == 609);
    f.send(reply(1, 0x2c3, {0,0}));
    assert(s.fan_speed_duty == 0);
    f.send(reply(1, 0x2cd, {0xff,0xff,0,0,7}));
    assert(s.condensing_pressure == 235 && s.evaporator_pressure == 72 && s.pressure_ratio == 32);
    f.send(reply(1, 0x323, {44,1,0,0,132,3,0,0,0,0,0,0,184,11}));
    assert(s.compressor_off_timer == 300 && s.compressor_start_timer == 900 && s.compressor_run_timer == 3000);
    f.send(reply(1, 0x323, {0xff,0xff,0,0,0}));
    assert(s.compressor_off_timer == 300 && s.compressor_start_timer == 900);
    f.send(reply(1, 0x323, {0,0}));
    assert(s.compressor_off_timer == 0);
    auto state = [&]() { return f.hp.operating_170(); };
    assert(!state().stage_mask_known);
    for (unsigned i = 0; i <= 12; ++i) {
        byte mask = i < 8 ? i * 2 : (i + 3) * 2;
        f.send(reply(1, 0x145, {byte(mask | 0x21), 0x31}));
        assert(state().stage_mask_known && state().heater_stage_mask == mask);
        assert(state().water_output && state().compressor_output);
        assert(ComfortzoneOperating170::ex50_stage_watts(mask) == int(i * 500));
    }
    assert(ComfortzoneOperating170::ex50_stage_watts(0x12) < 0);
    f.send(reply(1, 0x145, {0xff,0xff}));
    assert(!state().stage_mask_known && !state().compressor_output && !state().water_output);
    f.send(reply(1, 0x145, {0x01,0x31}));
    assert(state().stage_mask_known && state().compressor_output && !state().water_output);
    f.send(reply(1, 0x145, {0x20,0x30}));
    assert(state().stage_mask_known && !state().compressor_output && state().water_output);
    f.send(reply(1, 0x144, {0,0x04,0x30,0x04,0x30}));
    assert(state().stage_mask_known && state().heater_stage_mask == 4);
    assert(!state().compressor_output && !state().water_output);
    f.send(reply(1, 0x13, {0x44,0,0,0,0x38,0x2a,0,0,0x10}));
    assert(state().day_period_known && state().day_period && state().cold_weather);
    assert(state().demand_known && state().heating_demand && !state().water_demand);
    assert(state().scheduled_start_known && !state().scheduled_start);
    f.send(reply(1, 0x13, {0x40,0,0,0xa0,0x2b,0x2e,0,0,0x10}));
    assert(state().scheduled_start_known && state().scheduled_start);
    assert(!state().day_period && !state().cold_weather && state().heating_demand && state().water_demand);
    assert(state().water_compressor_request);
    f.send(reply(1, 0x13, {0x40,0,0,0x20,0x23,0x0e,0,0,0x10}));
    assert(state().scheduled_start_known && !state().scheduled_start && s.extra_hot_water_setting);
    assert(state().water_demand && !state().water_compressor_request);
    f.send(reply(1, 0x17, {0x28,0x06,0,0,0x10}));
    assert(state().water_demand && !state().water_compressor_request);
    f.send(reply(1, 0x13, {0x40,0,0,0xa0,0x28,0x2c,0,0,0x10}));
    assert(!state().scheduled_start_known);
    f.send(reply(1, 0x17, {0x28,0x2c,0,0,0x10}));
    assert(!state().scheduled_start_known && !state().day_period_known);
    assert(state().demand_known && !state().heating_demand && state().water_demand);
    assert(state().water_compressor_request);
    f.send(reply(1, 0x145, {0x21,0x31}));
    test_millis += ComfortzoneOperating170::MAX_AGE_MS + 1;
    assert(!state().stage_mask_known && !state().demand_known);
    assert(!state().compressor_output && !state().water_output);
}
} // namespace v170_test
