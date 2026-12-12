#pragma once
#include "events_test.h"

namespace v170_test {
inline void test_circuit_allocation() {
    using Op = ComfortzoneOperating170;
    using Route = Op::Allocation;
    Op op;
    auto enable = [](Op &s, uint32_t t) {
        s.circuit_setting(0x33a, 1000, t);
        s.circuit_setting(0x33c, 300, t);
        s.circuit_setting(0x3e8, 550, t);
    };
    auto sample = [&](uint32_t t) { return op.result(t, -1, true); };
    const byte heat[] = {0x28,0x2a,0,0,0x10};
    op.power(320,2200,0,2200,900,20,550);
    assert(sample(20).allocation == Route::NONE);
    enable(op, 30);
    assert(sample(30).allocation == Route::NONE); // no retroactive evidence
    op.power(320,2200,2500,4700,900,40,550);
    assert(std::isnan(op.result(40).water_input)); // opt-in
    auto w = sample(40);
    assert(w.water_input == 900 && w.heating_input == 0 && w.input_power == 900);
    assert(w.allocation == Route::CIRCUIT && std::isnan(w.water_cop));
    assert(w.mode == CZMD_UNKNOWN && !w.production_known);
    op.power(0,0,6000,6000,0,50,550);
    assert(sample(50).allocation == Route::STOPPED && sample(50).heater_only);
    assert(sample(50).water_input == 0 && sample(50).heating_input == 0);
    op.power(0,0,6000,5999,0,55,550);
    assert(sample(55).allocation == Route::NONE);
    op.power(320,2200,2500,4699,900,60,550);
    assert(sample(60).allocation == Route::NONE && sample(60).input_power == 900);
    op.power(320,2200,0,2200,65535,61,550);
    assert(sample(61).allocation == Route::NONE && std::isnan(sample(61).input_power));
    op.power(320,2200,0,2200,900,70,300);
    assert(sample(70).allocation == Route::CONFLICT);
    op.status(heat,80);
    op.power(320,2200,0,2200,900,90,550);
    assert(sample(90).allocation == Route::CONFLICT && std::isnan(sample(90).heating_cop));
    assert(std::isnan(sample(90).heating_input) && std::isnan(sample(90).water_input));
    op.power(320,2200,0,2200,900,100,1000);
    assert(sample(100).heating_input == 900 && sample(100).heating_cop > 0);
    op.outputs(0x3021,110); // output contradicts the purported heating circuit
    assert(sample(110).allocation == Route::CONFLICT);
    op.power(320,2200,0,2200,900,120,1000);
    assert(sample(120).allocation == Route::CONFLICT);
    op.power(320,2200,0,2200,900,130);
    assert(sample(130).allocation == Route::PROFILE);
    assert(sample(130).circuit_command == Op::NO_COMMAND);
    op.power(320,2200,500,2700,900,4000,1000);
    assert(sample(4000).heating_input == 900 && std::isnan(sample(4000).heating_cop));
    assert(sample(4000+Op::MAX_AGE_MS+1).allocation == Route::NONE);
    op.circuit_setting(0x33a,550,50000);
    op.power(320,2200,500,2700,900,50005,550);
    assert(sample(50005).allocation == Route::NONE); // equal speeds
    enable(op,50010);
    op.power(320,2200,500,2700,900,50015,550);
    assert(sample(50015).allocation == Route::CIRCUIT);
    op.circuit_setting(0x33c,350,50020);
    assert(sample(50020).allocation == Route::NONE);
    op.circuit_setting(0x33c,300,50025);
    assert(sample(50025).allocation == Route::NONE);
    op.power(320,2200,0,2200,900,140011,550);
    assert(sample(140011).allocation == Route::NONE); // two settings expired
    enable(op,0xffffff00U);
    op.power(320,2200,0,2200,900,0xfffffff0U,550);
    assert(sample(0x10).water_input == 900);
    op.outputs(0x3001,0x11);
    assert(sample(0x11).allocation == Route::CONFLICT);

    Fixture f;
    f.send(reply(0,0x33a,{0xe8,3,44,1}));
    f.send(reply(0,0x3e8,{38,2}));
    Bytes p(0x323 - 0x2c9);
    auto put = [&](int addr, unsigned value) {
        p[addr-0x2c9] = value & 255;
        p[addr-0x2c9+1] = value >> 8;
    };
    put(0x2c9,550); put(0x2e9,300); put(0x313,2376); put(0x315,500);
    put(0x319,2876); put(0x321,1131);
    f.send(reply(1,0x2c9,p));
    assert(f.hp.operating_170().allocation == Route::NONE);
    f.hp.set_ex50_circuit_allocation(true);
    assert(f.hp.operating_170().water_input == 1131);
    f.send(reply(1,0x2c9,{0xe8,3})); // isolated command must never re-route
    assert(f.hp.operating_170().water_input == 1131);
    f.send(reply(1,0x2ca,Bytes(p.begin()+1,p.end())));
    assert(f.hp.operating_170().allocation == Route::NONE); // half a command
    f.send(reply(0,0x3e8,{0xe8,3}));
    f.send(reply(1,0x2c9,p));
    assert(f.hp.operating_170().allocation == Route::NONE);
}
} // namespace v170_test
