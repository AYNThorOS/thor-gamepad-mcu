# Thor gamepad protocol (TGP) v1

This is the normative description of the link between the AYN Thor gamepad MCU
(GD32E230, ThorOS firmware) and the host (`thor-gamepad.ko`). The wire
constants are defined in `include/tgp_proto.h`. The driver has its own copy in
kernel style. When the two disagree, this document is correct and both copies
must be fixed.

The link is a UART at 8N1 with no flow control. It always starts at
**115200 baud** after an MCU reset. The host may raise the rate with
`SET_BAUD`.

Multi-byte fields are **little-endian**. Structures are packed. Sizes are in
bytes.

## 1. Frames

```
+------+------+-----+-----+------+-------------+--------+--------+
| 0xC5 | 0x3A | LEN | SEQ | TYPE | PAYLOAD[LEN]| CRC lo | CRC hi |
+------+------+-----+-----+------+-------------+--------+--------+
```

- **LEN** is 0..128. A receiver drops a frame whose LEN exceeds 128 when it
  sees the length byte, then resynchronises.
- **CRC** is CRC-16/MCRF4XX over LEN, SEQ, TYPE and the payload:
  - polynomial 0x1021, reflected (0x8408), init 0xFFFF, no final XOR;
  - check value 0x6F91 for `"123456789"`;
  - on Linux this is `crc_ccitt(0xffff, buf, len)`.
- **Resynchronisation:** on a bad CRC, the receiver discards the first sync
  byte and scans again for 0xC5 0x3A. The 16-bit CRC with a length check
  makes a false frame unlikely. The host parser rescans its buffer. The MCU
  decoder is byte-wise and only loses the frame that was corrupted.
- **TYPE ranges:**

  | Range | Use |
  |---|---|
  | 0x01-0x7F | host requests |
  | 0x81-0xBF | responses (request TYPE \| 0x80) |
  | 0xC0-0xFF | MCU events |

### 1.1 Sequence numbers and acknowledgement

- **Requests:** the host chooses SEQ, normally an incrementing counter. Every
  request gets exactly one response with the same SEQ and TYPE | 0x80. The
  first payload byte of every response is a **status**:

  | Status | Name | Extra payload |
  |---|---|---|
  | 0 | OK | command specific |
  | 1 | UNKNOWN_CMD | |
  | 2 | LENGTH | |
  | 3 | UNKNOWN_PARAM | u8 parameter id |
  | 4 | RANGE | u8 parameter id (0 if not a parameter) |
  | 5 | INCONSISTENT | u8 first id of the parameter group |
  | 6 | BUSY | |
  | 7 | IO | |
  | 8 | STATE | reserved |

- **Retries:** a host that times out may resend with a new SEQ. Every request
  is idempotent, so a duplicate is harmless.
- **Queueing:** the MCU holds at most **two** received requests. A third one
  arriving before the first is answered is dropped and counted in
  `rx_dropped`. The host sends one request at a time.
- **Unknown types:** frames with TYPE >= 0x80 from the host are ignored. Other
  unknown types get UNKNOWN_CMD.
- **Events:** SEQ counts the MCU's event frames (INPUT and HEALTH together),
  modulo 256. It increases only when an event is actually queued for
  transmission, so a gap seen by the host means frames were lost on the wire.

### 1.2 Timing

- The MCU answers a request within **5 ms**.
- The driver uses 100 ms timeouts and 3 attempts. During detection it uses
  50 ms and 1 attempt.
- The MCU accepts requests (and legacy 0xE9) a few milliseconds after the
  bootloader starts it: watchdog and clock setup come first (HXTAL start-up,
  about 1-2 ms), then the link. The sensors start later.

## 2. Requests

### 0x01 HELLO

| Direction | Payload |
|---|---|
| Request | `u8 host_major, u8 host_minor` (optional, informational) |
| Response | 52 bytes, below |

| Offset | Field | Notes |
|---|---|---|
| 0 | u8 status | |
| 1 | u8 proto_major, u8 proto_minor | currently 1.0 |
| 3 | u8 fw_major, fw_minor, fw_patch | from the image descriptor |
| 6 | u8 bl_major | word at 0x08002404 (bootloader info page), clamped to 99 |
| 7 | u8 flags | bit 0 SAFE_MODE, bit 1 IMAGE_CRC_OK, bit 2 HXTAL (0: running on IRC8M) |
| 8 | u32 caps | bit 0 BAUD_SWITCH, 1 FIXED_RATE, 2 RAW, 4 HEALTH (bit 3 reserved) |
| 12 | u32 image_crc | CRC-32 trailer stored in flash |
| 16 | u32 image_crc_calc | CRC-32 recomputed at boot by the CRC unit |
| 20 | u16 flash_kb, u16 sram_kb | device signature (0x1FFFF7E0) |
| 24 | u8 uid[12] | unique ID (0x1FFFF7AC) |
| 36 | u8 reset_cause | see below |
| 37 | u8 boot_failures | consecutive failed boots (see DESIGN.md) |
| 38 | u8 sensor_init[2] | sensor status byte after start; 0 = failed or not started |
| 40 | u32 fault_pc, u32 fault_lr | last recorded fault, 0 if none |
| 48 | u16 max_payload | 128 |
| 50 | u16 boot_count | boots since the last power-on, kept in reset-surviving RAM; 1 after power-on. A value that stays 1 across NRST pulses means the bootloader overwrites that RAM, and the boot-failure escalation in DESIGN.md cannot work. |

**reset_cause** bits:

| Bit | Cause |
|---|---|
| 0 | option-byte load |
| 1 | NRST pin |
| 2 | power |
| 3 | software |
| 4 | free watchdog |
| 5 | window watchdog |
| 6 | low power |
| 7 | software reset after a recorded fault |

**fault_pc** special values: 0xFFFFFFFE means a clock monitor (HXTAL failure)
NMI. 0xFFFFFFFF means the fault frame was unreadable, and fault_lr then holds
the stack pointer.

**Matched pair rule.** The running firmware *is* the bundled image when all of
these hold:

- `proto_major == 1`;
- `image_crc == image_crc_calc ==` the CRC-32 trailer of the bundled file;
- fw_major/minor/patch equal the bundled descriptor's.

Anything else is reflashed.

### 0x03 SET_PARAM

| Direction | Payload |
|---|---|
| Request | `u8 n` (1..24), then n × `{u8 id, s32 value}` (5 bytes each) |
| Response | `status [, u8 id]` |

- **Atomic:** either every value is applied or none is.
- Range errors report the offending id.
- After all values are applied, cross-field rules (§4) are checked. A
  violation reports the first id of the failing group.
- Intervals are rounded down to the 250 µs scheduler tick.
- Changes take effect within one main-loop pass:
  - an ADC change restarts the ADC (about 2 ms without trigger updates);
  - an I2C speed change waits for the bus to be idle.

### 0x04 GET_RAW

| Direction | Payload |
|---|---|
| Request | `u8 flags` (optional). Bit 0 RESET_RANGE restarts min/max tracking **after** this reply. |
| Response | 63 bytes, below |

| Offset | Field |
|---|---|
| 0 | u8 status |
| 1 | u32 timestamp_us (start of the last sensor transfer) |
| 5 | 2 × sensor `{u8 result, u8 status, u16 t, a, m, z}` |
| 25 | s16 stick[4] |
| 33 | u16 trigger[2] |
| 37 | u16 buttons |
| 39 | s16 stick_min[4], s16 stick_max[4] |
| 55 | u16 trigger_min[2], u16 trigger_max[2] |

- **Sensor `result`:** 0 ok, 1 no acknowledge, 2 sensor not initialised.
  t/a/m/z are the sensor's big-endian words converted to host order.
- **stick[4]:** lx ly rx ry after the polar-to-Cartesian conversion and the
  stick filter, but **before calibration**. These are the units of the stick
  calibration parameters.
- **trigger[2]:** the filtered ADC value in 12.4 fixed point (12-bit counts ×
  16). These are the units of the trigger calibration.
- **buttons:** debounced, not masked.
- **Ranges** cover everything seen since the last reset. An empty range reads
  as 0/0.

### 0x06 SET_BAUD

| Direction | Payload |
|---|---|
| Request | `u32 baud` |
| Response | `status`. RANGE if the rate cannot be generated within 1.5 % at the current system clock, or is outside 9600..sysclk/16. |

Sequence:

1. The MCU sends the OK response at the **old** rate.
2. Once its transmitter is idle, the MCU switches. It sends no events during
   the switch.
3. The host switches after receiving the response, then sends any valid frame
   (PING) within **200 ms**.
4. If the MCU decodes no valid frame at the new rate in that time, it falls
   back to **115200**. The host does the same after a failed PING and waits
   at least 250 ms before retrying at 115200.

At 72 MHz, 1 000 000 baud is exact (divider 72).

### 0x07 PING

| Direction | Payload |
|---|---|
| Request | any payload up to 127 bytes |
| Response | `status` + the same payload |

Request types 0x02, 0x05 and 0x08 are reserved: earlier drafts used them for
GET_PARAM, GET_HEALTH and a debug I2C pass-through.

## 3. Events

### 3.1 0xC0 INPUT (21 bytes)

Sent only while `STREAM_ENABLE = 1`.

| Offset | Field |
|---|---|
| 0 | u32 timestamp_us |
| 4 | u32 buttons |
| 8 | s16 lx, ly, rx, ry (−32767..32767, calibrated) |
| 16 | u16 lt, rt (0..32767, calibrated) |
| 20 | u8 flags |

- **buttons:** bits 0..15 in this order: UP, DOWN, LEFT, RIGHT, X, Y, A, B, L1,
  R1, SELECT, START, L3, R3, HOME, BACK. Bit 16 is L2 digital and bit 17 is R2
  digital, both with hysteresis.
- **flags:**

  | Bit | Meaning |
  |---|---|
  | 0 | left sensor fault (stick reads 0) |
  | 1 | right sensor fault |
  | 2 | FIRST: first frame after streaming was enabled |

- **Masked inputs** (INPUT_MASK) read as released or centred and never cause a
  frame.
- **timestamp_us** is the MCU microsecond clock (wraps every 71.6 min) for the
  **oldest unreported change** in the frame:
  - a button edge: the 250 µs tick it was sampled in;
  - a stick: the start of the sensor transfer;
  - a trigger: the time the change was seen.

  In fixed-rate mode it is the time the frame was built. The host maps it to
  its own clock (§6).

**Scheduling** (REPORT_MODE):

- **0, on change (default):**
  - A button or digital-trigger edge is sent at once.
  - An analog change of more than the hysteresis, or one that reaches exactly
    0 or ±32767, is sent at most once per REPORT_INTERVAL_US. An exact 0 is
    always sent, so a released stick reads centred.
  - A press and release that both fall between two frames are sent as two
    frames, so a tap is never lost.
- **1, fixed rate:** one frame every REPORT_INTERVAL_US, whatever changed.

If more than two input frames are already waiting to be sent (at 115200 baud
with short intervals), the frame is deferred rather than queued stale, and
`tx_dropped` counts it.

### 3.2 0xC1 HEALTH (39 bytes)

Sent every HEALTH_INTERVAL_MS (0 = off, otherwise at least 100).

| Offset | Field |
|---|---|
| 0 | u32 uptime_ms, u32 tx_frames, u32 rx_frames |
| 12 | u16 rx_crc_errors, rx_line_errors, rx_dropped, tx_dropped |
| 20 | u16 i2c_errors[2], u16 sensor_reinits[2] |
| 28 | u8 sensor_state[2] (0 ok, 1 starting, 2 failed) |
| 30 | u16 stick_rate, report_rate, adc_rate |
| 36 | u16 stack_free |
| 38 | u8 flags (as in HELLO) |

- **Rates** count events in the last second.
- **stack_free:** bytes of stack never touched since boot.
- **tx_dropped:** input frames deferred because more than two were already
  waiting to be sent (115200 fallback); the next frame carries the newest
  values.

## 4. Parameters

| Id | Name | Range | Default | Meaning |
|---|---|---|---|---|
| 0x01 | STREAM_ENABLE | 0..1 | 0 | send INPUT frames |
| 0x02 | REPORT_MODE | 0..1 | 0 | 0 on change, 1 fixed rate |
| 0x03 | REPORT_INTERVAL_US | 250..1000000 | 2000 | minimum spacing (on change) or period (fixed) |
| 0x04 | HEALTH_INTERVAL_MS | 0..60000 | 0 | HEALTH events, 0 off, else at least 100 |
| 0x05 | INPUT_MASK | 0..0xFFFFF | 0xFFFFF | bits 0..15 buttons, 16 LT, 17 RT, 18 left stick, 19 right stick |
| 0x10 | STICK_INTERVAL_US | 500..100000 | 2000 | sensor sample period |
| 0x11 | I2C_KHZ | 100..250 | 200 | software I2C clock |
| 0x12 | TILT_GAIN_Q8 | 64..8192 | 1536 | gain × 256 in tilt = atan(gain·M / (Z − 32768)) |
| 0x13 | STICK_FILTER_SHIFT | 0..6 | 0 | IIR y += (x − y) / 2^n, 0 = off |
| 0x14 | STICK_HYSTERESIS | 0..4096 | 48 | on-change threshold, output units |
| 0x15 | KEY_DEBOUNCE_US | 0..50000 | 5000 | per-button lockout after an edge (eager debounce) |
| 0x16 | ADC_OVERSAMPLE_LOG2 | 4..8 | 8 | hardware oversampling 2^n |
| 0x17 | ADC_SAMPLE_TIME | 0..7 | 3 | 1.5, 7.5, 13.5, 28.5, 41.5, 55.5, 71.5, 239.5 ADC clocks |
| 0x18 | TRIGGER_FILTER_SHIFT | 0..6 | 1 | IIR on the trigger ADC values |
| 0x19 | TRIGGER_HYSTERESIS | 0..4096 | 48 | on-change threshold, output units |
| 0x40+8s+k | stick s (0 left, 1 right) | | | k: 0 CENTER_X, 1 CENTER_Y, 2 MIN_X, 3 MAX_X, 4 MIN_Y, 5 MAX_Y (−32767..32767, GET_RAW stick units), 6 DEADZONE (0..16384, Q15 of the radius) |
| 0x50+4t+k | trigger t | | | k: 0 REST, 1 PRESSED (0..65535, GET_RAW trigger units), 2 PRESS_THRESHOLD (1..32767), 3 RELEASE_THRESHOLD (0..32766), both in output units |

MCU defaults for the calibration: sticks centre 0, range ±30000, deadzone 0.
Triggers rest 23680 (1480 × 16), pressed 0, press 16384, release 12288. The
driver overrides all of them at every power-on.

### Cross-field rules

These are checked per SET_PARAM, after all values in it are applied. Send a
whole group in one frame.

- **Sticks:** `CENTER − MIN >= 1024` and `MAX − CENTER >= 1024` on both axes.
- **Triggers:** `|REST − PRESSED| >= 256`. Either direction is allowed: the
  Thor's ADC value falls as the trigger is pressed.
- **Triggers:** `RELEASE_THRESHOLD < PRESS_THRESHOLD`.
- **Health:** HEALTH_INTERVAL_MS is 0 or at least 100.

### Calibration maths

Implemented in `src/stickmath.c` and covered by the host tests.

**Sticks:**

1. Each half-axis is scaled linearly so that MIN and MAX map to ∓32767.
2. The radius r of the result is taken.
3. If r <= DEADZONE the output is (0, 0).
4. Otherwise the direction is kept and the radius becomes
   `(r − DZ) · 32767 / (32767 − DZ)`, saturated at 32767. The output is
   therefore circular: the corners never exceed the unit circle.

**Triggers:** `out = (REST − raw) · 32767 / (REST − PRESSED)`, clamped to
0..32767. The digital state turns on at `out >= PRESS` and off at
`out <= RELEASE`.

## 5. Legacy subset (update path only)

Stock framing:

```
A5 D3 5A 3D | seq | type | len (u16 LE) | data[len] | XOR of seq..data
```

The firmware handles four stock commands (type 1, command code in data[0]),
in the receive interrupt so they work whatever the main loop is doing:

| Command | Behaviour |
|---|---|
| 0x06 GET_APP_SIZE | Reply: type 1, data `06 16`: the application area in KB (22), as in the stock firmware. The stock software (`librsinput.so` in AYN's TouchMapping app) sends this first and only asks for the version once it is answered. |
| 0x02 GET_VERSION | Reply: type 1, data `02` + ASCII `V<bl>.<version>`, no NUL. `<bl>` is the bootloader major as two digits. `<version>` is the descriptor text, e.g. `V02.90.001.03 2026-12-11 00:00:00`. The stock software compares the date and time in it with `apptime` in `/vendor/firmware/versioninfo.txt`, so it always sees a mismatch, sends UPGRADE_START and reflashes stock. |
| 0xE9 UPGRADE_START | Erases the bootloader info page (0x08002400) and resets. The stock bootloader then stays resident and runs its update protocol. No reply, as in the stock firmware. |
| 0x09 SET_TRANSMIT_STATE | Accepted and ignored, no reply, as in the stock firmware. |

Every other legacy frame is ignored. The firmware never sends anything
unsolicited until the host enables streaming or health events, so the stock
software is not confused by TGP frames.

Stock Android opens the link at 115200. If the MCU kept power from a ThorOS
session at a faster rate, the stock requests arrive as framing errors: after
4 line errors with no valid frame in between, the firmware goes back to
115200 and stops streaming and health events.

### Update protocol of the stock bootloader

The bootloader itself is not changed. This is the flow both drivers use:

1. Host: legacy `E9`.
2. MCU (bootloader): `EA`.
3. Host: `EB` + `u32 size (BE)` + `u32 crc (BE, 0)`.
4. MCU: `EB` or `EC`.
5. Host: the image in ≤ 256-byte frames of **type 3**. Each one is
   acknowledged with `EC` (or `EB`).
6. Host: `ED`.
7. MCU: `EE` (image marked valid).
8. Host: legacy NOP `01`. A reply may or may not come.
9. Host: pulses NRST.

A legacy GET_VERSION answered with a string starting with `B` means the
bootloader is resident. This is inferred from the stock driver; see DESIGN.md
for what is verified.

## 6. Host timestamp mapping

The driver keeps an unwrapped 64-bit MCU time and the estimate
`offset = min(host_rx_time − mcu_time)` over the stream. The estimate rises by
2^−12 (about 244 ppm) of elapsed time, so it follows crystal drift and an
outlier ages out. When the receive time lags the estimate by more than 5 ms
(an MCU clock slower than that allowance, as on the IRC8M fallback) the
estimate jumps to the current offset; a single late frame only raises it until
the next on-time one. The event time is `mcu_time + offset`, never later than
the receive time, and is passed to `input_set_timestamp()`. The estimate restarts
at every MCU power-on.

## 7. Firmware image format

The file is `thor-gamepad-mcu.bin`, the application linked at 0x08002800:

| Offset | Content |
|---|---|
| 0x000 | vector table (51 words: initial SP, reset, NMI, HardFault, …, 35 IRQs) |
| 0x0D0 | descriptor, 56 bytes: `u32 magic "TGFW"`, `u16 desc_version (1)`, `u8 proto_major, proto_minor`, `u32 image_size`, `u8 fw_major, fw_minor, fw_patch, reserved`, `char version[40]` (NUL-terminated, e.g. `90.001.00 2026-12-08 00:00:00`) |
| image_size | `u32 CRC-32` (zlib/IEEE) of bytes `0..image_size−1` |

- The file size is `image_size + 4` and at most 22 KB.
- The firmware recomputes the CRC at boot with the CRC unit and reports both
  values in HELLO.
- The `90` family number marks ThorOS builds. Stock images are `09.xxx`.

## 8. Versioning

- **proto_major** changes on any incompatible change, such as a payload layout
  or a meaning. The driver refuses to use a different major. It simply
  reflashes, since driver and firmware ship together.
- **proto_minor** changes on additions: new parameters, commands, caps bits,
  or fields appended to the end of a response. Hosts must accept responses
  longer than they know.
- **fw_major/minor/patch** and the version text identify the build. Release
  builds bump them in the Makefile. The driver keys reflashing on the image
  CRC, so even an unbumped rebuild with different code is reflashed.
