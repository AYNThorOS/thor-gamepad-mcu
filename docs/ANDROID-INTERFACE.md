# Android interface: sysfs ABI, HAL and ThorCenter changes

How Android uses `thor-gamepad.ko`: the sysfs ABI, the HAL
(`hardware/ayn/handheld/Gamepad.cpp`, `IGamepad`) and ThorCenter
(`hardware/ayn/packages/ThorCenter`, package `org.thoros.center.joystick` and
the Controls pane).

**Ownership:**

| Owner | Responsibilities |
|---|---|
| Kernel driver | the device, power, updates, and the configuration of the running session. It caches every value written, so writes work at any time after probe and are re-sent at each MCU power-on. |
| HAL | persistence: save what is set, restore it once at start. Also the IGamepad API. |
| ThorCenter | UI and the calibration wizard |

## 1. Input device

The input device is unchanged for Android. It is still `"Xbox Wireless
Controller"`, vendor 0x045e, product 0x028e, version 0x1234, `BUS_VIRTUAL`, so
hardware/ayn's `Vendor_045e_Product_028e_Version_1234.kl` and `.idc` and the
existing game mappings still apply.

| Event | Source |
|---|---|
| `BTN_SOUTH/EAST/NORTH/WEST` | A/B/X/Y, swapped by `layout` exactly as the old driver did |
| `BTN_TL`, `BTN_TR`, `BTN_SELECT`, `BTN_START`, `BTN_THUMBL`, `BTN_THUMBR`, `KEY_HOME`, `KEY_BACK` | as before |
| `ABS_HAT0X/Y` (−1..1) | d-pad |
| `ABS_X/Y/RX/RY` (−32767..32767) | sticks. Calibrated, deadzoned and circular on the MCU. **fuzz 0, flat 0**, so Android adds no deadzone of its own. |
| `ABS_Z/RZ` (0..32767) | triggers. In `digital` mode they read 0 or 32767. |
| `BTN_TL2/TR2` | digital triggers, in `digital` and `both` modes |

Changes from the old driver:

- Value ranges are ±32767 instead of ±1350-style ranges.
- No M-button key codes: the Thor has no M buttons.
- Every event carries an MCU-derived timestamp (`input_set_timestamp`), so
  `MotionEvent.getEventTimeNanos()` reflects when the input changed, not when
  the frame was parsed.

## 2. sysfs ABI

Nodes are in `/sys/class/thor-gamepad/gamepad/`, which is
`/sys/devices/virtual/thor-gamepad/gamepad/`. Integers are decimal unless
marked otherwise. Writes return `-EINVAL`/`-ERANGE` for bad input. When the
MCU rejects a value the write fails, the cached value is unchanged, and the
error is `-EINVAL`.

| Node | Mode | Format | Meaning |
|---|---|---|---|
| `state` | r | `off` \| `starting` \| `flashing` \| `running` \| `failed` | Pollable (`sysfs_notify`). `raw` and `raw_range` need `running`. |
| `firmware_version` | r | e.g. `90.001.00 2026-12-08 00:00:00`, `90.001.00 unverified`, or `unknown` | Running firmware. "unverified" means it is not the bundled image (bundled file missing, or the flash limit reached). |
| `firmware_info` | r | `key: value` lines | state, bundled version and CRC, flashes, baud, protocol, bootloader major, flags, image CRCs, flash/SRAM size, UID, reset cause, boot failures, boot count, sensor init status, last fault |
| `calibration` | rw | 18 space-separated integers | Per stick (left, then right): `cx cy min_x max_x min_y max_y deadzone`. Then per trigger (left, then right): `rest pressed`. Stick values are in `raw` stick units (−32767..32767). Deadzone is 0..16384 as a fraction of full radius × 32768 (1638 = 5 %). Trigger values are in `raw` trigger units (0..65535, 12-bit ADC × 16). The driver and firmware both check, per stick axis, `c − min >= 1024` and `max − c >= 1024`, and `|rest − pressed| >= 256`. |
| `raw` | r | `lx ly rx ry lt rt 0xBBBB` | One uncalibrated sample from the MCU: sticks after conversion and filtering, triggers as filtered ADC, buttons as a hex mask (bit order below). Blocks for one round trip, about 1 ms. |
| `raw_range` | rw | `lx_min lx_max ly_min ly_max rx_min rx_max ry_min ry_max lt_min lt_max rt_min rt_max` | Extremes seen by the MCU since the last reset, at full sensor rate. Any write resets. |
| `trigger_mode` | rw | `analog` \| `digital` \| `both` | Default `both`. |
| `trigger_threshold` | rw | `press release` | Digital trigger thresholds in output units (1..32767, release < press), both triggers. Default `16384 12288`. |
| `layout` | rw | `xbox` \| `nintendo` | Default from the DT `ayn,layout` (Thor: `nintendo`). |
| `disable_mask` | rw | hex | Bits 0..15 buttons UP DOWN LEFT RIGHT X Y A B L1 R1 SELECT START L3 R3 HOME BACK; bit 16 LT, 17 RT, 18 left stick, 19 right stick. Same bit layout as the old `ignore_mask`. Disabled inputs read released or centred. |
| `stats` | r | `key: value` lines | Link counters (bytes, frames, CRC errors, sequence gaps, timeouts, recoveries, flashes), then the MCU's last HEALTH record: uptime, I2C errors and sensor reinits per side, sensor state, stick/report/ADC rates per second, stack free. |
| `config/report_mode` | rw | 0 \| 1 | 0 on change (default), 1 fixed rate |
| `config/report_interval_us` | rw | 250..1000000 | Polling period or minimum spacing, default 2000 (500 Hz). Rounded down to 250 µs. |
| `config/stick_interval_us` | rw | 500..100000 | Sensor sample period, default 2000 |
| `config/i2c_khz` | rw | 100..250 | Default 200 |
| `config/tilt_gain_q8` | rw | 64..8192 | Sensor geometry gain × 256, default 1536 |
| `config/stick_filter_shift` | rw | 0..6 | Stick IIR, 0 = off (default) |
| `config/stick_hysteresis` | rw | 0..4096 | Default 48 |
| `config/key_debounce_us` | rw | 0..50000 | Default 5000 |
| `config/adc_oversample_log2` | rw | 4..8 | Default 8 |
| `config/adc_sample_time` | rw | 0..7 | Default 3 |
| `config/trigger_filter_shift` | rw | 0..6 | Default 1 |
| `config/trigger_hysteresis` | rw | 0..4096 | Default 48 |

**Driver defaults until the HAL restores values:**

- Sticks: centre 0, range ±30000, deadzone 1638.
- Triggers: rest 23680, pressed 0.
- These are deliberately conservative. Run the wizard after the first flash.

**Blocking:** writes take the driver's device lock. During an MCU update
(about 5 s) they block until it finishes. Restore from a worker thread, not
from the binder thread that answers the app.

The removed nodes `triggers`, `digital_trigger_threshold`, `ignore_mask`,
`m0_function`, `m1_function` and the old `calibration` format have no
equivalent and are not emulated.

### ueventd (`hardware/ayn/init/ueventd.ayn.rc`)

`calibration`, `trigger_mode`, `trigger_threshold`, `layout`, `disable_mask`,
`raw_range` and `config/*` are 0660 system:system. ueventd globs attribute
names, and `config/*` resolves inside the device's directory. The
`moorechip-joystick` lines are gone: ThorOS only targets the Thor.

### SELinux

- `genfs_contexts` labels `/devices/virtual/thor-gamepad/gamepad` as
  `vendor_sysfs_joystick`, which the HAL may read and write.
- The HAL no longer reads AYN's factory calibration in
  `/mnt/vendor/persist/odin/joys`, so it has no access to it any more.
- The HAL keeps its own calibration in `/mnt/vendor/persist/handheld`
  (`vendor_persist_handheld_file`), created by its init script.

## 3. HAL (`Gamepad.cpp`) and IGamepad

`vendor.ayn.hardware.handheld` V1 was never released, so `IGamepad` was
redesigned in place for this driver and its frozen API dump and hash
regenerated. The stock driver's calls (M buttons, the 0..255 threshold, the
20-field calibration string) are gone.

| Method | Node |
|---|---|
| `get/setLayout` | `layout` |
| `get/setTriggerMode` | `trigger_mode` |
| `get/setTriggerThresholds` | `trigger_threshold`, `{press, release}` |
| `get/setIgnoreMask` | `disable_mask` (written as `0x…`) |
| `getFirmwareVersion` | `firmware_version` |
| `getRawAxes` | `raw`, returned as `[buttons, lx, ly, rx, ry, lt, rt]` |
| `getRawRange`, `resetRawRange` | `raw_range` |
| `get/setCalibration` | `calibration`, 18 integers |
| `isCalibrated` | whether a calibration of this MCU is applied (before the restore: whether one is saved) |
| `getParameterNames`, `get/setParameter` | `config/*` |
| `getFirmwareInfo`, `getStats` | `firmware_info`, `stats` |

Errors:

- `EX_ILLEGAL_ARGUMENT`: the driver answered `EINVAL` or `ERANGE`.
- `EX_UNSUPPORTED_OPERATION`: no driver.
- `EX_ILLEGAL_STATE`: any other failure, such as `raw` while the MCU is off.

### Persistence

- The HAL's settings store (`/data/vendor/handheld/settings.conf`) keeps the
  preferences, which a factory reset clears:
  - `gamepad.layout`, `gamepad.triggers` (the trigger mode) and
    `gamepad.ignore_mask`, which keep their meaning;
  - `gamepad.v2.trigger_threshold` and `gamepad.v2.param.<name>`.
- The calibration describes the hardware, so it is kept apart, in
  `/mnt/vendor/persist/handheld/gamepad.conf`, which survives factory resets
  and clean installs (not an EDL flash of `persist`):
  - `calibration`: the 18 integers;
  - `uid`: the `firmware_info` uid of the MCU it was measured on. A
    calibration of another MCU (a replaced controller board) is not applied.
  - A `gamepad.v2.calibration` left in the settings store by an older build is
    moved there at the first start.
  - The MCU flash is not used: what the stock bootloader erases on an update
    is unknown, and the MCU stores nothing by design.
- At the first start the stock driver's keys are dropped:
  `gamepad.calibration`, `gamepad.digital_trigger_threshold` and the M-button
  functions. A bare-hex `gamepad.ignore_mask` is rewritten as `0x…`.
- Restore runs on a worker thread once `/sys/class/thor-gamepad/gamepad`
  exists (it waits up to 30 s for the driver's probe, then up to 15 s for the
  MCU's uid), in this order:
  1. `layout`
  2. `trigger_mode`
  3. `disable_mask`
  4. `config/*`
  5. `trigger_threshold`
  6. `calibration`
- A stored preference the driver rejects is logged and deleted from the store.
  A rejected calibration is only logged: the measurement is kept.
- The MCU does not need to be running: the driver caches.

### Factory calibration

AYN's `/mnt/vendor/persist/odin/joys` is not used.

- Its values are in the stock firmware's post-curve units, with a different
  stick model, and cannot be converted.
- The file is left untouched: a rollback to stock firmware still uses it.
- Until the user calibrates, the driver defaults apply. They work but are
  conservative on range.
- The Controls pane says so in the calibration row until `isCalibrated()`.
- The setup wizard's device step (Thor Center `SetupCalibrationActivity`,
  `org.lineageos.settings.device.SUW_SETTINGS`) offers the calibration when
  `isCalibrated()` is false, and skips itself otherwise. Skipped, a
  notification after setup reminds the user at every boot until it is done.

**Not handled:** stock `joys` files can carry `left_xy_convert=1.0`, which
made the stock firmware swap the left stick's axes on some units. This Thor
has no such line. A unit that needs it would show the swap in the wizard's
live view.

## 4. ThorCenter

### Calibration wizard

The phases are unchanged. They sample `getRawAxes()` at about 60 Hz, and the
range phases also use the MCU's own extremes (`getRawRange()`, taken at the
full sensor rate after a `resetRawRange()` at the start of the phase).

| Phase | Result |
|---|---|
| Center | rough centre, once every axis is steady (σ < 400) |
| RangeLeft, RangeRight | min/max per axis. Each direction must reach 8192 from the centre. Each end is pulled 3 % towards the centre. |
| DeadzoneLeft, DeadzoneRight | Three pull-and-release cycles. The centre is the average of all resting samples. The deadzone is 1.5 × the worst resting offset, as a share of the radius, clamped to 2–15 % (655..4915). |
| TriggerRest | rest, once steady (σ < 160) |
| TriggerPress | pressed = the extreme farthest from rest (it falls on the Thor), at least 4096 away. Rest is pulled in 10 % of the travel, pressed 3 %. |
| Test | Previews the firmware's mapping (`stick_calibrate`, `trigger_calibrate`) next to the raw values. Save calls `setCalibration()`. |

The sign of the raw values is the output's (X right, Y down). The firmware
does not flip them.

### Controls pane

- **Removed:** M-button mapping (the Thor has none).
- **Trigger threshold:** the four press points (¼, ½, ¾, 90 %) in output units.
  The release point is 10 % of full scale below the press point.
- **Polling rate:** `report_interval_us` 4000/2000/1000 (250/500/1000 Hz).
- **Calibration row:** says "Not calibrated yet" until a calibration is saved.
- **Controller diagnostics:** `getFirmwareInfo()` and `getStats()`.
- **Unchanged:** layout, trigger mode and ignore input.
- The firmware version is shown as reported. The family `90.` means ThorOS
  firmware.
- Not exposed: the fixed-rate `report_mode` and the other `config/*`
  tunables. Set them with `adb` (they are not persisted that way).
