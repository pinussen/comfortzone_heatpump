# Protocol 170 and asynchronous writes

The ESPHome integration is https://github.com/pinussen/esphome-comfortzone.
Its `CODE-REVIEW.md` and `PROTOKOLL-170.md` document field evidence, live tests,
manual references and unresolved semantics. This repository owns the C++ sources;
ESPHome vendors a committed snapshot with per-file hashes.

### EX50 heater output counters

The long bank 05 response includes four little-endian counters at offsets
`0010`, `0014`, `0018`, `001c`. They appear to count rising edges of
bank 01 output word `0145` bits `02`, `04`, `08`, `10` in that order.
The short energy response at `002c` does not contain them. Seven independent
captures yielded increases of 121, 37, 12 and 7. The stage word directly
showed 111, 36, 12 and 7 activations. Including intermediate power readings
raised that to 119, 36, 12 and 7. Two gaps account for the three unconfirmed
increments. These candidates measure requested switching. Mechanical relay
position, the high word on rollover and persistence after service are unverified.
Keep them separate from kWh and compressor starts.

The optional EX50 heater destination estimate compares the same word's
bit `0x20` with the hot water request and the reported heater watts. It
requires all three replies within two seconds, a coherent power snapshot
and a recognized 6 kW stage combination. When both demands are set, agreement
on the water output takes priority. Stale or conflicting signals yield
`CZMD_UNKNOWN`. `CZMD_IDLE` denotes zero heater power here, independent of
compressor activity. In seven EX50 captures 4,470 active heater observations
with nearby status and output readings agreed on the water bit. The pump's
own water heat counter also followed that bit across sustained intervals.
This is a diagnostic estimate of the selected circuit. It does not report
the physical valve position and never changes the energy allocation.

### Asynchronous requests

`begin_write(kind, value)` validates and stages one command. Call `process()` and
`poll_write()` continuously; inspect `write_result()` / `last_message`. No blocking
API callback or automatic retransmission is required. The legacy synchronous
setters remain for existing callers.

The writer waits for a CRC-valid pump reply and a quiet bus. A 15-second
bus timeout means nothing was sent. A missing matching acknowledgement within
200 ms after transmission means the outcome is unknown; do not blindly retry.

Supported asynchronous kinds: room/heating target, hot-water target, fan mode,
extra hot water, heating curve, fireplace and sensor offset. Register availability
is protocol dependent. Unsupported mappings fail without transmission. Protocol
170 sensor offsets are still unmapped. Fireplace keeps the previous header-only
ACK rule and has not been validated as a normal automation control.

For 170, field decoding uses bank/address ranges. Only complete fields in the
current CRC-valid reply from the configured pump are published. No partial-field
cache is used. `Subscribable::has_value()` distinguishes missing from zero.
Unverified mode bits are not borrowed from another protocol version.

The 59 ordinary scalar fields are defined in `registers_v170.json`.
`python3 tools/generate_registers.py` validates the schema and generates
`comfortzone_registers_v170.h` and [REGISTERS-170.md](REGISTERS-170.md).
Use `--check` to detect stale generated files. CI also checks the schema.
ESPHome vendors the schema together with the C++ sources; its offline analyzer
reads this same file. The table is read-only: write commands and validation
remain in the existing write engine. Clock/calendar validation, derived alarm
flags, history and experimental float arrays remain separate.

`divisor` and `invalid_raw` describe presentation, while C++ status subscribers
continue receiving raw integers including sensor sentinels. Evidence is marked
per field: `inherited` is the existing interpretation, `capture` is supported by
captured comparisons, and `panel` has supporting panel observations. This
migration does not promote inherited interpretations to verified meanings.

Actual compressor frequency is **01:02e9, LE16 / 10 Hz**, corrected after a
panel-observed heating -> extra hot water -> stop sequence on 2026-10-25.
The old 01:02d5 field remained at 29.3 Hz while the panel showed 30.0 Hz and
later zero. During ramp-up 01:02d9 already contained 30.0 while 01:02e9 was
29.7; stable operation alone cannot distinguish these fields.
Both the range decoder and legacy Status 06 structure now read 02e9.
Four captured frames in `tests/v170_frequency_fixtures.json` test heating,
ramp-up, hot water and zero output, plus the rebased legacy path and truncated
frequency replies. This change does not enable unverified operating-mode bits.

Heating register 00:02a6 has been written and read back at 32 C and 29.1 C.
The user confirmed that the later 29.1 C value was deliberately selected in
Home Assistant. It is not evidence of the pump reverting a setting.

Extra-hot-water buttons send the captured bit commands. The boost state
comes from the low bit of 01:0017. An ACK alone cannot set this flag.

Test with g++ and FastCRC c25258960e313a68237bf62db08770707955b82b:

```
python3 tests/run_host_tests.py --fastcrc /path/to/FastCRC
python3 tests/run_host_tests.py --fastcrc /path/to/FastCRC --protocol 160
python3 tests/run_host_tests.py --fastcrc /path/to/FastCRC --protocol 180
python3 tests/run_host_tests.py --fastcrc /path/to/FastCRC --protocol 221
```

Tests use a fake UART/clock plus ASan/UBSan. Other-protocol tests exercise register
lengths, not physical pumps or semantic accuracy. Capture replay and Python tests
live in the ESPHome repository. Tests do not contact a pump.

## Operating status and power correlation (2026-10-25)

`operating_170(now_ms)` returns a time-qualified result; callers must query it
periodically, including during bus silence. The legacy `comfortzone_status.mode`
and activity subscribers are not used for this 170 result, because they cannot
expire on their own. Ordinary scalar readbacks remain unchanged.

The complete block at bank 01:0017..001b is compared with observed profiles:

| Bytes | Interpretation | Evidence |
| --- | --- | --- |
| 28 2A 00 00 10 | House heating, when paired with positive compressor measurements | User's panel comparison, and later passive heating cycle |
| 2B/28 2E 00 00 10 | Hot water, including after boost is switched off | User's panel comparison during boost/on/off sequence |
| 28 2C 00 00 10 | Hot water | Earlier capture with zero heating request and positive hot-water request; agrees with 1.80 logic, no independent panel confirmation for this exact profile |
| 28 08 00 00 10 | Idle, only with a complete zero-power snapshot | Captured zero frequency and all measured powers zero |
| 28 AE/BE 00 00 10 | Unknown transition | Captured ramp-down sequence |
| 28 1E 00 00 16 | Unknown mode; stopped compressor if complete power snapshot is zero | User saw a flashing snowflake and later zero values; defrost is plausible but not established |

The older 1.80 mode named “heating and hot water” sets only the hot-water
production flag. The panel confirms hot-water priority for 2E. It must not be
interpreted as equal energy allocation to heating and water.

A complete power reply must contain 01:02e9..0322: actual frequency, output,
additional power, total power and input. It must follow the complete status by
at most 2 seconds to establish a pairing. Subsequent power-only replies retain
that pairing while the status remains unchanged and fresh. Changed status
invalidates the previous nonzero pairing.
Both snapshots expire after 45 seconds (normal polling is about 7 seconds;
observed gaps reach 29.24 seconds).
Unsigned timestamp subtraction supports millis wraparound. Partial replies,
CRC errors, other senders and other protocol prefixes cannot create a pair.

With a recognized active mode, positive measurements, zero additional power
and total output equal to compressor output, input goes entirely to that mode.
CoP is pump-reported output/input, not an independent efficiency measurement.
Inactive CoP is undefined. Unknown transitions, stale samples and additional
heater operation deliberately leave allocated power/CoP unknown. A fresh
complete snapshot containing zero frequency and zero powers establishes zero
allocation for both uses, without assigning an unproven operating mode.

`tests/v170_status_fixtures.json` records captured frame bytes and provenance.
The host tests cover panel transitions, captured idle/water profiles, incomplete
and corrupt replies, changed status, staleness, zero division, additional power,
and timestamp wraparound. Raw profile interpretation is intentionally narrow;
this is not a complete definition of all status bits or defrost states.

## Clock writes

Protocol 170 now maps the existing single-byte hour/minute commands at 01:0004
and 01:0005, matching observed clock readbacks and older-version write maps.
`WriteKind::HOUR` and `MINUTE` use the asynchronous engine and strict echoed
value ACK matching. Bounds, fractional inputs, and non-finite values are
rejected before narrowing conversions. An ACK does not update the clock cache;
only a later valid full clock reply advances `clock_read_sequence()` and
`clock_read_time()`. The ESPHome time-sync command uses that independent readback.
Date, seconds, automatic DST, display luminosity and sensor offset writes are
not newly mapped for 170. Existence of legacy setters is not evidence of a
working 170 register mapping.

Live attempts on 2026-10-25 did not establish write support: all three
hour/minute-sync requests stopped at the safe-bus-gap timeout before sending
the minute command. The pump remained approximately 247 seconds fast. Thus
the hour/minute write map is still inferred from older versions and tested
with synthetic ACKs, not confirmed by a live write/readback pair on 170.

## Optional zero-byte idle policy

`set_zero_byte_idle(true)` explicitly treats a zero-only suffix after a
CRC-valid pump reply as idle filler. It is disabled by default. Transmission
still requires a reply age of 40–999 ms, an empty UART and no partial frame.
Only a zero-only parser tail may be cleared. An isolated `0x40`, observed
among the idle zeros, restarts a 40 ms nonzero-free timer. Any other nonzero
byte revokes the override until a new valid pump reply, even if the parser
later shifts that byte out. This exception is an explicit hypothesis about
the local receive signal, not a proven protocol heartbeat. Requests, bad CRCs and other senders do not grant
permission. ACK matching and the no-retry rule are unchanged.

This is a site-specific assumption authorized for the EX50 investigation,
not proof that zero bytes universally mean an electrically undriven bus.

With this policy, a live hour write to 20 was acknowledged on 2026-10-25,
followed by an independent full clock readback showing hour 20. Captured
frames are in `tests/v170_clock_write_fixtures.json`. The subsequent minute
stage initially aborted because the ESPHome adapter compared FreeRTOS ticks
against decoder timestamps from `esp_timer_get_time()`, whose epoch differs.
Callers should use `clock_read_age()` and the no-argument `operating_170()`
to let the library evaluate freshness using the same timer as the decoder.

After that correction, the live synchronization at 21:03 on 2026-10-25
acknowledged hour 21 and minute 3 and confirmed both in a subsequent full
clock reply. Final offset was about +4.6 seconds (seconds are not written).
The captured minute ACK and full readback are regression-tested, and both
hour/minute evidence frames are preserved in `tests/v170_clock_write_fixtures.json`.

## 2026-10-26: freshness and traffic accounting

Complete power snapshots now expose `operating_170().input_power` independently
of operating-mode recognition. It expires after 45 seconds (updated 2026-11-14), rejects input values
above 32767 W and remains unknown before the first complete snapshot. This lets
clients avoid integrating stale total power across communication gaps, just as
for the heating/water allocations. Unknown mode still prevents allocation/COP.

`traffic_stats()` counts received R, W, r and w frames separately from CRC
failures. Read replies are split into decoded and unhandled replies; decoded
means at least one recognized field, not complete byte coverage. Other-device
and other-prefix replies remain unhandled. Noise/partial buffers are not counted
as frames, and unrecognized command bytes are outside the parser's current scope.
Regression tests cover count reconciliation, unknown addresses/sources, corrupt
frames, input expiry, invalid input values and timer wraparound.

Passive follow-up capture on 2026-10-26 added a `20 08 00 00 10` status/zero-power
pair to `tests/v170_status_fixtures.json`. No panel mode was recorded: compressor
activity is stopped, allocation is zero, and mode remains unknown. This prevents
a future decoder from inventing a mode merely from the observed zero values.
# Passive profile extension, 2026-10-28

The EX50 capture `comfortzone-status-20261027/capture.pcap`, SHA256
`a30aa686f6aa1f09272d2923d14282229f16f3e490b337215b57d463b03a9cb7`, contains
1723 complete status/power pairs within two seconds with status `20 2a 00 00 10`.
All have positive candidate heating request at `01:02d5`, zero water request
at `01:02d7`, positive actual frequency (25–43.3 Hz) and input/output power.
This supports the heating interpretation of the second status byte used by
older decoders independently of first-byte bit `08`. The interpretation is
capture-supported, not a new panel observation. `20 08 00 00 10` has 2247 paired
all-zero snapshots and is admitted as idle only with complete zero power.

Only those two `20` profiles are admitted. Other `20` profiles (including the
unobserved `20 2c`) remain unknown. Pairing/freshness, validity and additional
heater restrictions are unchanged. The meaning of first-byte bit `08` remains
unknown; it must not be labelled compressor running or hot-water enable.
The initial hypothesis that `01:00c3` mirrors that bit is contradicted by all
four combinations in fresh observations: `(20,0)=500`, `(20,1)=14`,
`(28,0)=317`, `(28,1)=13`. Neither candidate is exposed as a new writable field.


## Week capture, 2026-10-28 through 2026-11-04

The electric heater is at bank 01 address 0315, not 0317. Original
CRC-valid power snapshots show 500 W increments through 6000 W, with
0313 + 0315 == 0319 and a rising additional-energy counter. 0317 remains
zero in these samples. The 0321 input is compressor input; it must not be
labelled whole-appliance electrical consumption. Heater output is not added
to the compressor COP calculation. Raw examples are in tests/v170_week_fixtures.json.

The Monday 02:00 cycle reached 69.8 C and consumed approximately 3.67 kWh
of additional energy. First status bytes progressed 2B -> 23 -> 20 at
05:00. This is consistent with the configured 70 C/180 minute boost, but
does not yet distinguish scheduled disinfection from manual boost.

Capture-supported production profiles now include 23/2A and 30/2A for
heating, and 23/2E for water, subject to the existing fresh status/power
pair and positive-power checks. Other first/second-byte combinations remain
unknown. No generic defrost or legionella flag has been asserted.

Async writes expose whether UART transmission was attempted. A failed write
with no transmission can be rescheduled by the caller. A partial transmission
or missing ACK remains ambiguous and must not be retried automatically.

## Panel controls verified 2026-11-14

Source: comfortzone-panel-20261114-152136/data/capture.pcap. Panel observations,
readbacks and commands are preserved in tests/v170_panel_controls.json.

- HW priority: bank 00 word 000e low bits 0..1: 1 Low, 2 Normal, 3 High.
  User confirmed normal/low/high/normal/low/normal. The panel clears with a
  FFF8 masked write to 40:000e then sets 1/2/3 at 80:000e. The asynchronous
  implementation reproduces both steps, waits for each ACK and never writes
  the complete shared word. Failure after step one is a partial change; no
  automatic retry or optimistic status publication. An intermediate zero is
  unknown, not Low. A subsequent readback is authoritative.
- Fireplace: bank 01 word 0013 bit 0400. Observed 0044 -> 0c44 -> 0044,
  with set 0400 at 81:0013 and clear fbff at 41:0013. The other changed bit
  (0800) is not assigned a meaning. Compressor power/frequency fell to zero;
  this does not make the flag a generic compressor-stop or defrost indicator.
- Extra hot water: bank 01 word 0017 bit 0001. Observed five-byte status
  280c000010 -> 2b0c000010 -> 280c000010. Set 0001 at 81:0017; clear fffe
  at 41:0017. Both ACK values were 0c in this session; previous successful
  activation had 08. Match CRC/address/register/header, not a fixed status
  byte, and publish enabled/requested state only from readback.
- Freshness for each readback is 45 seconds, independently refreshed by a
  complete two-byte word in a CRC-valid reply. Split/invalid frames cannot
  refresh the state. No guessed mode is assigned to the changed upper bits.
- Panel confirms HW extra setting 70 C and HW extra time 180 min. No separate
  legionella scheduling menu found. The same boost prefix in the week capture
  does not distinguish automatic legionella operation from manual boost.
- CW heater allowed displays 1.1 C without parentheses. Semantics and address
  remain unverified; it is not exposed as a new control.

ESPHome adds Hot water priority (Low/Normal/High) and Fireplace mode active.
Existing Extra hot water setting and Hot water priority setting now receive
170 readbacks. Binary statuses expire to unknown; the priority text expires
likewise. The select displays its last confirmed option when data expires
(ESPHome select has no equivalent missing-state publication here); it is never
updated optimistically by sending a command. The text sensor indicates freshness.
These firmware changes are host-tested; new priority writes still need a live
ESP32 test. Panel observations verify the wire commands, not our new firmware.


## 2026-11-14: intermittent unknown values

The panel capture `comfortzone-panel-20261114-152136/data/capture.pcap`
contains complete CRC-valid status/power replies normally about 7 s apart.
Status gaps: median 7.02 s, p95 18.33 s, maximum 29.24 s (10 gaps >15 s).
Power gaps: median 7.01 s, p95 17.91 s, maximum 29.22 s (9 gaps >15 s).
Priority maximum gap: 28.12 s (4 gaps >15 s). Capture gaps alone cannot
separate polling pauses from missed forwarding/network packets.

The previous 15 s expiry could therefore create short unknown pulses.
All protocol-170 derived status/power and panel flag freshness now share a
45 s bound. Complete CRC-valid snapshots remain required; the 2 s status/power
pairing window and immediate invalidation on changed status are unchanged.
No missing measurement is replaced by zero. At startup or after 45 s of silence,
values remain/become unknown. Energy integration can hold the last measured
power for up to 45 s; it is an estimate over that interval, not a measured
reconstruction of missing traffic. COP remains unknown when the compressor
is stopped, and unsupported register/profile interpretations remain unknown.

Host regressions cover the observed 30 s gap, expiry at the boundary, changed
status, invalid/partial frames, and timestamp rollover. Firmware installation
and a longer post-install observation are still required for live confirmation.

## 2026-11-14: accumulated energy is not all electrical input

The 7-day capture from 2026-10-28 through 2026-11-04 contains 68,024 complete
bank-05 counter observations and no counter decreases. Matched-window
comparison with 68,013 complete power replies (99.7417% bounded coverage)
supports these meanings:

- `05:002c compressor_energy`: accumulated compressor **heat output**.
  Increase 275.48 kWh versus integrated output 273.490 kWh, but electrical
  input only 101.420 kWh. Do not use this counter as compressor electricity.
- `05:0030 add_energy`: electric-heater contribution, increasing 10.51 kWh
  versus integrated heater power 10.516 kWh. Its accuracy remains that of
  the pump's own accounting, not an independent calibrated meter.
- `05:0034 hot_water_energy`: evidence supports delivered hot-water **heat**,
  including heater contribution. Eight well-covered water-dominant half-hour
  windows increase 8.36 kWh versus integrated water heat plus heater 8.330 kWh,
  while water electricity plus heater gives only 4.187 kWh.

These counters have 0.01 kWh resolution. They are accumulated since an
unverified start/reset epoch, not daily totals. The panel values supplied on
2026-11-14 (73333.02, 6642.99, 13354.04 kWh) agree with continued accumulation.
The water candidate allocation is incomplete across the full week and does
not establish generic operating bits. Total-week water counter increase is
27.95 kWh, compared with candidate water heat + heater 26.860 kWh.

No persistent compressor electrical-input counter has been verified among
these three registers. Electrical integration cannot recover ESP32 downtime
from these heat counters or a fixed COP. No runtime decoding/HA IDs changed.

Reproducible analyzer, tested boundary/reset/CRC handling, and detailed results:
[ESPHome integration energy analysis](https://github.com/pinussen/esphome-comfortzone/blob/feature/ex50-register-controls/ENERGI-170.md).


## 2026-11-14: preserve a confirmed status/power pairing

The previous `power()` implementation unconditionally replaced `paired_` with
whether the latest status was <=2 s old. Thus a power-only poll discarded a
valid existing mode association even when that status was unchanged and fresh.
This excluded electricity from both per-use totals while total input continued.

A confirmed pairing now survives subsequent complete power observations while
status age is <=45 s. A new pairing still requires <=2 s. A changed status or
an expired status gap clears the pairing immediately; unknown profiles,
invalid measurements and the additional-heater allocation guard are unchanged.

Offline replay of the 2026-10-28/11-04 capture, integrating at message event
boundaries, yields 101.422 kWh total under both rules. Allocated energy increases
from 59.889 to 95.969 kWh (59.05% to 94.62%). The old pair-window gate accounts
for 38.579 kWh of excluded input. After retention, 5.453 kWh remains unassigned:
3.101 kWh heater-active guard, 1.038 kWh missing initial pair, 0.836 kWh unknown
profile and 0.478 kWh expired status. This replay approximates ESPHome's 1 s
right-integration; it is not an exact reconstruction of HA history.

Regression tests require an initial close pair, preserve it over a power-only
poll, reject delayed power after a changed status, and expire the association
across silence. Existing totals are not backfilled by a firmware update.

## EX50 event journal and operating diagnostics (2026-12-12)

`events_170()` exposes the confirmed 30-slot history, newest first. Check
`newest(age)` and `last_alarm()` for null. A returned pointer refers to the
library's internal storage and can change on the next call to `process()`.
The newest event and the latest alarm can be different. The dates use the
pump's wall clock, including any clock errors. The next-write index determines
order. It wrapped from 29 to 6 between two independent captures.

Bank 03 starts at 0d15 with the index, then 30 records of 14 bytes and one
trailing byte. Records contain day, month, year since 2000, hour, minute,
second, event kind and type followed by six uninterpreted bytes. The assembler
accepts CRC-checked reads from one pump to one recipient at 0d15, 0dc7, 0e79
in order within 2 s. The first two blocks are 178 bytes each. Only the first
66 bytes of the last block (66 or 178 bytes) belong to the journal. Records
12 and 25 cross block boundaries. Two identical complete reads within 180 s
are required before publication. History remains readable when stale. Call
`events_fresh()` for the live indication.

A single partial reply cannot refresh the log. When a confirmed journal
is still fresh, the same reader can also verify an **unchanged** log across
polls. The first block, both remaining blocks in either order and another
first block must match the confirmed bytes within 60 seconds. This checks
all 422 bytes and brackets the comparison with the ring index. A change of
reader, a different byte or expiry disables this path until two complete
matching reads are available again. New records always require the latter.

| Kind and type (hex) | Interpretation on the observed EX50 |
| --- | --- |
| 01 01 | High gas pressure, compared with two user-reported panel alarms |
| 01 02 | Inverter alarm, compared with one user-reported panel alarm |
| 01 12 | Probable filter reminder, consistent with the EX50 journal and the 2.50 filter test |
| 01 xx | Other alarm raised, retain the type code |
| 00 00, 02 xx, 03 xx | Other event, exact semantics unverified |

`operating_170()` exposes independent values with validity flags.

* `alarm_stop` is a suspected compressor stop. The newest confirmed entry
  must be 01 01 or 01 02. Require status 2802000010, 3802000010 or 2806000010,
  fireplace off in the same reply and paired zero compressor frequency, input
  and output. A later journal entry supersedes the evidence. This diagnostic
  cannot prove an alarm was cleared. The two existing mask fields stayed at
  zero during the observed faults.
* `heater_only` requires zero compressor frequency, input and output and
  positive electric heat. Total thermal power must match compressor output
  plus electric heat in the same complete reply. This also occurs in normal
  operation. The electric heater can cycle during an alarm stop.
* `defrost` recognizes the observed 18/1A/1C/1E status family with final byte
  16, consistent with the panel snowflake, stopped compressor and subsequent
  rise in exhaust temperature. Ramp-down is excluded. Production and power
  allocation still follow the existing conservative rules.

### Additional read-only fields

On the observed Out & In installation, 01:01f3 equals the curve contribution
plus signed 01:01f9. The latter matched twice the difference between selected
and sensed room temperature, limited above at +10 K, in 133,382 replies.
The lower limit is unknown. `flow_before_room_correction` is their difference
when both valid fields occur together. Other settings and modes may differ.

01:02b4 is the selected hot-water target. The two countdowns at 02b8/02ba
can overlap and do not predict the completion time. 02c3 is fan duty. The
02d5/02d7/02d9 requests can persist at zero actual frequency. The 02cb–02d1
refrigerant values follow the older protocol layout. In 150,087 replies
02d1 equalled floor(10 × 02cd / 02cf). Treat the inferred pressures as pump
estimates. Sensor hardware and absolute calibration are unverified. The
expansion-valve differential at 0341 tracks TE4 minus TE5. The 033d target
interpretation relies on the older layout. These fields enable no new writes.

### EX50 flags and timers

These are observations from one installation. Treat each flag as unavailable
unless its corresponding `*_known` field is true. The raw status, outputs and
power expire separately after 45 seconds.

* 01:0018 bits 02 and 04 track requests for space heating and hot water.
  They can both be set, including during defrost. Do not assign power by them.
  01:0017 bit 10 follows a cold weather threshold near freezing with hysteresis.
* 01:0013 bit 04 follows the day schedule. 01:0016 bit 20 mirrors boost.
  Bit 80 coincided with the first ten minutes of two scheduled weekly boosts.
  It cannot confirm a completed hot water cycle or a particular temperature.
* 01:0145 is an output word. The EX50 heater mask is the low byte AND 1E.
  For the observed 6 kW configuration, `ex50_stage_watts(mask)` matched
  01:0315 on 117,284 pairs less than two seconds apart, including 5,070
  nonzero pairs. It returns -1 for unseen masks. Use 01:0315 for metering.
* 01:0323 counts down from 300 s after a stop. 01:0327 counts down from
  900 s after a start. In 511 closely sampled starts the previous values
  allowed both to reach zero. Other conditions can still delay a start.
  The 3000 s run timer at 01:032f is experimental. It does not establish
  the time until defrost.

### Water demand and settings alignment

`water_compressor_request` uses byte 0017 bit 08 together with **both**
bits 04 and 08 of byte 0018. It agreed with positive 02d7 on all 125,100
status and power pairs less than two seconds apart (5,160 positive).
Check `demand_known` first. The request can persist in defrost. With water
demand and bit 08 of 0017 clear, the heater supplied power on all 572
matched samples. Two weekly boosts cleared that bit around 53 °C and it
returned near 43 °C. These observations do not establish its exact trigger.

Bank 00 water hysteresis at 0375 is 1.5 K, consistent with demand often
starting at 51.6 °C for 53.1 °C selected. The two fan adjustments at
03fd/03ff follow the normal duty at 03fb. Low reduced 87% to 60.9%.
After the filter countdown, 0421/0423 match the observed request limits
for space heating (25/82 Hz). These follow the relative 1.60 layout.

The heating block at 0320 aligns with the holiday settings, eight step
temperatures at 0355 and eight corresponding durations at 0365 of the
older layout. Two fields are **candidates**. The signed value 11 at 0330
matches one panel observation of CW heater allowed (+1.1 K). The 2018 EX50
G2 manual section 2.4 describes this as a room setpoint offset for allowing
supplementary space heat. The value 1000 at 033a fits the 1.60 circulation
pump setting (100%). Neither setting changed during these captures.
Treat these as diagnostic readbacks only. They are unsuitable for inferring
actual flow or switching equipment.

### Countdown and outputs observed on the EX50

The fireplace flag at 01:0014 bit 04 was set during one observed panel
test. The countdown at 01:02c7 was positive on all eleven corresponding
reads and decreased from 299 to 232 seconds. It returned to zero when the
operator switched the mode off. Read the remaining seconds from the pump.
Do not assume the timer is always configured for five minutes.

Use `operating_170().stage_mask_known` before reading the other two low
output bits from 01:0145. Bit 20 (`water_output`) selected the destination
credited by the thermal counters in 16,644 informative intervals. Bit 01
(`compressor_output`) agreed with compressor runtime in 87,490 intervals.
Both checks require matching endpoint flags. These signals can differ
from demand or momentary power around transitions. No electrical energy
allocation is changed. The ESPHome repository includes a replay tool
(`diagnostics_v170.py`, section `subcounter_evidence`) and the test method.

Type 12 hex is a likely filter reminder. It was observed at noon in both
June and September. The second occurrence was exactly 90 calendar days
after a type 12 reset-like entry in June. The daily countdown in 00:0419
also changed at noon. This agrees with the separate protocol 2.50 result.
The label remains provisional until checked on this panel. It does not
raise the compressor stop indication or change the old alarm masks.

### Optional EX50 compressor electricity allocation

The library keeps the status-only behaviour by default. Call
`hp.set_ex50_circuit_allocation(true)` to use the extra evidence from
the tested EX50. This is a local reporting option and never writes a
register. Call it with `false` to restore status-only reporting.

On this machine the candidate circulation command (01:02c9, tenths of a
percent) travels with the five power readings. A value of 550 matched
the hot-water output and 1000 matched space heating during production.
The third value, 300, was only seen with zero production. The command
does not establish the physical flow or speed of a motor.

* Require 00:033a = 1000, 00:033c = 300 and 00:03e8 = 550, each observed
  within 90 seconds, before using that mapping. A changed setting revokes
  the evidence until a new full power frame arrives. Missing settings or a
  missing command leave the original profile classifier in charge.
* Require positive frequency, compressor input and heat production, and
  the exact sum of compressor heat and additional heat. A contradictory
  paired production profile, a conflicting output bit within two seconds,
  or an unexpected command with the validated settings gives
  `Allocation::CONFLICT`. Both split powers and COPs are then unknown.
* Only the electrical **compressor input** is assigned to one circuit.
  Both split readings are zero for a coherent stopped compressor, even
  with additional heat. Expire the entire power snapshot after 45 seconds.
* `operating_170().allocation` distinguishes NONE, STOPPED, PROFILE,
  CIRCUIT and CONFLICT. `circuit_command` uses NO_COMMAND for missing or
  out-of-range data. Demand and production flags keep their own rules.
  A circuit indication alone never establishes a COP, alarm or operating mode.

### EX50 defrost countdown (2026-12-14)

The read-only operating result combines the status and TE3/TE7 temperatures
from one reply with the power, run timer, 0339 and 033b from another.
The two adjacent U16 LE values require a complete four-byte block. They
are interpreted together and expire with the operating data. See the
companion repository's defrost_v170.py for the interval comparisons.

During confirmed defrost, 0339 stays near 30000 / TE3 (raw tenths) before
counting down. Report remaining seconds only at 1–110 with TE7 at or above
a consistent threshold, a stopped compressor, and a fresh status pair.
The estimated endpoint is the end of the status interval. Restart can differ.
033b normally follows floor(2 × TE3 / 5). While TE7 is nonpositive it usually
reads 999. In that case the estimate uses TE3 only within 23.6–25.2 °C.
Neither number is a writable setting.

The ramp_down phase requires 3A/3C/3E, a running compressor, a zero 032f
and an initial 0339 between 118 and 127. Some short transitions are missed.
It does not set the defrost flag or change compressor allocation. Heater
watts during defrost are a subset of reported additional power.
