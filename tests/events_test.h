#pragma once

// Synthetic, CRC-valid EX50 replies. Exercise the UART parser as well as the
// ring assembler. No archived household log is required to run these tests.
namespace v170_test {
using Bytes = std::vector<byte>;
inline Bytes reply(byte bank, unsigned address, const Bytes &payload) {
    auto packet = pump_reply();
    packet.resize(21);
    packet[10] = 22 + payload.size();
    packet[18] = bank;
    packet[19] = address & 255;
    packet[20] = address >> 8;
    packet.insert(packet.end(), payload.begin(), payload.end());
    packet.push_back(0);
    crc(packet);
    return packet;
}

struct Fixture {
    Bus bus;
    comfortzone_heatpump hp{&bus};
    Bytes ring = Bytes(422);

    Fixture() {
        for (byte i = 0; i < 30; ++i) set(i, 0, 0);
    }
    void set(byte slot, byte kind, byte code) {
        const byte event[] = {29, 2, 24, 12, slot, 59, kind, code};
        std::memcpy(&ring[1 + 14 * slot], event, sizeof(event));
    }
    Bytes part(unsigned index, bool full = false) const {
        const auto start = ring.begin() + index * 178;
        Bytes bytes(start, index == 2 ? ring.end() : start + 178);
        if (full) bytes.resize(178, 0xa5);
        return reply(3, 0xd15 + 178 * index, bytes);
    }
    void send(const Bytes &packet) {
        test_millis += 150;
        bus.feed(packet);
        hp.process();
        assert(!bus.sending && !bus.writes);
    }
    void round(bool full = false) {
        for (unsigned i = 0; i < 3; ++i) send(part(i, full));
    }
};

inline void test_events() {
    Fixture f;
    const auto &log = f.hp.events_170();
    assert(!log.newest() && !log.last_alarm() && !f.hp.events_fresh());
    f.ring[0] = 0;
    f.set(12, 1, 0x02); // split between the first and second reply
    f.set(18, 1, 0x12);
    f.set(19, 3, 0x12);
    f.set(25, 1, 0x01); // split between the second and third
    f.set(26, 2, 0x01);
    f.set(27, 3, 0x01);
    f.ring[1 + 14 * 29 + 2] = 23; // earlier date after clock correction
    f.ring[1 + 14 * 29] = 28;
    test_millis = 0xffffff10u;
    f.round();
    assert(!log.newest());
    f.send(f.part(0)); f.send(f.part(2));
    assert(!log.newest());
    f.round(true);
    assert(log.count() == 30 && log.newest()->minute == 29 && !log.newest(30));
    assert(log.newest()->kind == 0 && log.newest(2)->kind == 3 && log.newest(3)->kind == 2);
    assert(log.newest(17)->minute == 12 && log.newest(17)->code == 2);
    assert(std::strcmp(log.newest(17)->alarm_name(), "Inverter alarm") == 0);
    assert(std::strcmp(log.newest(11)->alarm_name(), "Filter change (probable)") == 0);
    assert(!log.newest(10)->alarm_name());
    assert(log.last_alarm()->minute == 25 && log.last_alarm()->code == 1);
    assert(std::strcmp(log.last_alarm()->alarm_name(), "High gas pressure") == 0);
    assert(f.hp.events_fresh());
    f.send(f.part(0)); f.send(f.part(2)); // lost middle packet
    f.round();
    assert(f.hp.events_fresh());
    f.round();
    f.set(29, 1, 0x01); // different journal with the same cursor
    f.round();
    assert(!f.hp.events_fresh() && log.newest()->kind == 0);
    f.round();
    assert(f.hp.events_fresh() && log.newest()->kind == 1);
    f.ring[0] = 1;
    f.set(0, 1, 0x9a);
    f.round();
    assert(!f.hp.events_fresh() && log.last_alarm()->code == 1);
    f.round();
    assert(log.newest()->code == 0x9a && log.last_alarm() == log.newest());
    assert(!log.last_alarm()->alarm_name());
    test_millis += ComfortzoneEvents170::MAX_AGE_MS;
    assert(f.hp.events_fresh());
    ++test_millis;
    assert(!f.hp.events_fresh() && log.last_alarm()->code == 0x9a);
    f.round();
    assert(!f.hp.events_fresh());
    f.round();
    assert(f.hp.events_fresh());
    // An address change cannot inherit history or complete the former read.
    f.send(f.part(0));
    byte other[] = {1,2,3,4};
    f.hp.set_heatpump_addr(other);
    f.send(f.part(1)); f.send(f.part(2));
    assert(!log.count());
}

inline void test_invalid_events() {
    Fixture f;
    const auto &log = f.hp.events_170();
    f.ring[0] = 30;
    f.round(); f.round();
    assert(!log.count());
    f.ring[0] = 6;
    for (auto pos : {1, 2, 3, 4, 5, 6}) {
        const auto saved = f.ring[pos];
        f.ring[pos] = pos == 3 ? 100 : 99; // 2100 is not a leap year
        f.round(); f.round();
        assert(!log.count());
        f.ring[pos] = saved;
    }
    for (int bad = 0; bad < 10; ++bad) {
        for (int n = 0; n < 2; ++n) {
            auto mid = f.part(1);
            if (bad == 0) mid[0] ^= 1;      // different controller
            if (bad == 1) mid[6] ^= 1;      // different pump
            if (bad == 2) mid[17] = 9;      // different protocol
            if (bad == 3) mid[11] = 'R';    // request
            if (bad == 4) mid[18] = 2;      // different bank
            if (bad == 5) { mid.pop_back(); --mid[10]; }
            crc(mid);
            if (bad == 6) mid.back() ^= 1;
            f.send(f.part(0));
            if (bad == 7) test_millis += ComfortzoneEvents170::MAX_SPAN_MS;
            if (bad == 8) f.send(f.part(2));
            if (bad != 9) f.send(mid);
            f.send(f.part(2));
        }
        assert(!log.count());
    }
    f.round();
    ++f.ring[1 + 14 * 25 + 4];
    f.round();
    assert(!log.count()); // second read differed even though head stayed fixed
    f.round();
    assert(log.count() == 30 && !log.last_alarm());
    f.ring.assign(422, 0);
    f.round(); f.round();
    assert(log.count() == 30); // invalid reads do not replace history
    f.set(0, 1, 0x02);
    f.ring[0] = 1;
    f.round(); f.round();
    assert(log.count() == 1 && log.last_alarm()->code == 2 && !log.newest(1));
}

inline void test_journal_recheck() {
    using Log = ComfortzoneEvents170;
    for (unsigned scenario = 0; scenario < 11; ++scenario) {
        Fixture f;
        f.ring[0] = 4;
        f.set(3, 1, 0x02);
        test_millis = 0xffffffffu - 143000u;
        if (scenario != 10) { f.round(); f.round(); }
        const uint32_t previous = test_millis;
        test_millis += scenario == 8 ? 100000 : scenario == 9 ? 180001 : 135000;
        f.send(f.part(0));
        test_millis += 9000;
        // Different polls. A single three-response read never occurs.
        auto tail = f.part(2, true);
        if (scenario == 3) { tail[21+2] ^= 1; crc(tail); }
        if (scenario == 4) { tail[0] ^= 1; crc(tail); }
        if (scenario == 5) tail.back() ^= 1;
        if (scenario != 2) f.send(tail);
        test_millis += 9000;
        auto mid = f.part(1);
        if (scenario == 6) { mid[21+177] ^= 1; crc(mid); }
        if (scenario != 1) f.send(mid);
        test_millis += scenario == 8 ? 45000 : 9000;
        if (scenario == 7) f.set(3, 1, 1);
        f.send(f.part(0));
        // Even when every byte matches the known image, a different
        // destination, incomplete read or expiry cannot extend its age.
        if (scenario != 9) test_millis = previous + Log::MAX_AGE_MS + 1;
        assert(f.hp.events_fresh() == (scenario == 0));
        if (scenario == 10) assert(!f.hp.events_170().count());
        else assert(f.hp.events_170().last_alarm()->code == 2);
        if (scenario == 7) {
            f.round();
            assert(!f.hp.events_fresh());
            f.round();
            assert(f.hp.events_fresh() && f.hp.events_170().last_alarm()->code == 1);
        }
    }
}

inline void test_alarm_stop() {
    Fixture f;
    f.ring[0] = 1;
    f.set(0, 1, 2);
    f.round(); f.round();
    auto status = [&](byte a, byte b, byte end, byte fireplace = 0) {
        f.send(reply(1, 0x13, {0, fireplace, 0, 0, a, b, 0, 0, end}));
    };
    auto power = [&](uint16_t frequency, uint16_t compressor, uint16_t heater,
                     uint16_t total, uint16_t input) {
        Bytes bytes(0x323 - 0x2e9);
        auto put = [&](int addr, unsigned value) {
            bytes[addr-0x2e9] = value & 255;
            bytes[addr-0x2e9+1] = value >> 8;
        };
        put(0x2e9,frequency); put(0x313,compressor); put(0x315,heater);
        put(0x319,total); put(0x321,input);
        f.send(reply(1, 0x2e9, bytes));
    };
    auto state = [&]() { return f.hp.operating_170(); };
    assert(!state().heater_only_known && !state().alarm_stop_known && !state().defrost_known);
    status(0x28,0x02,0x10);
    power(0,0,0,0,0);
    assert(state().alarm_stop_known && state().alarm_stop && !state().heater_only);
    power(0,0,3500,3500,0);
    assert(state().heater_only_known && state().heater_only && state().alarm_stop);
    status(0x28,0x06,0x10,4);
    assert(state().heater_only && !state().alarm_stop); // fireplace
    status(0x38,0x02,0x10);
    assert(!state().alarm_stop_known);
    power(0,0,3500,3500,0);
    assert(state().alarm_stop);
    f.set(0, 1, 1);
    f.round();
    assert(!state().alarm_stop_known);
    f.round();
    assert(state().alarm_stop);
    status(0x38,0x06,0x10);
    power(0,0,3500,3500,0);
    assert(!state().alarm_stop);
    status(0x28,0x06,0x10);
    power(0,0,3500,3500,0);
    assert(state().alarm_stop);
    for (byte b : {0x18,0x1a,0x1c,0x1e}) {
        status(0x28,b,0x16);
        assert(state().defrost_known && state().defrost);
        assert(!state().alarm_stop && state().heater_only);
    }
    status(0x28,0x3a,0x10);
    assert(state().defrost_known && !state().defrost);
    status(0x28,0x2a,0x16);
    assert(!state().defrost_known);
    status(0x28,0xff,0x10);
    assert(!state().defrost_known);
    status(0x28,0x06,0x10);
    power(300,2376,500,2876,1090);
    assert(state().heater_only_known && !state().heater_only && !state().alarm_stop);
    power(0,0,500,123,0);
    assert(!state().heater_only_known && !state().alarm_stop_known);
    power(0,0,65535,65535,0);
    assert(!state().heater_only_known);
    power(0,0,500,500,0);
    assert(state().alarm_stop);
    f.set(1,0,0); f.ring[0] = 2;
    f.round();
    assert(!state().alarm_stop_known);
    f.round();
    assert(state().alarm_stop_known && !state().alarm_stop && state().heater_only);
    assert(f.hp.events_170().last_alarm()->code == 1);
    // Same 2806 stop pattern and heater power, but a probable filter reminder
    // cannot identify a compressor fault.
    f.set(2, 1, 0x12); f.ring[0] = 3;
    f.round(); f.round();
    assert(f.hp.events_fresh() && f.hp.events_170().last_alarm()->code == 0x12);
    assert(state().alarm_stop_known && !state().alarm_stop && state().heater_only);
    test_millis += ComfortzoneOperating170::MAX_AGE_MS + 1;
    assert(!state().heater_only_known && !state().alarm_stop_known && !state().defrost_known);
}
} // namespace v170_test
