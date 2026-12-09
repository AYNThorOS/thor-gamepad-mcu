# Integration and on-device bring-up

ThorOS carries all of these changes since December 2026, and the firmware
runs on the device. Paths are those of the ThorOS tree.

This file lists the exact changes, then the order in which they were tested
on the device. Each step is chosen so that a failure leaves a known way back.

## 1. Integration changes

### 1.1 Device tree: `kernel/ayn/qcs8550-devicetrees/moorechip/kalamap-ayn-odin2-thor.dtsi`

- Remove `#include "joystick/kalamap-moorechip-joystick-nintendo.dtsi"`.
- Replace the existing `&joystick { moorechip,*-deadzone … trigger-*-max … }`
  block with:

  ```dts
  /*
   * ThorOS gamepad firmware (github.com/AYNThorOS/thor-gamepad-mcu). The
   * thor-gamepad driver keeps the MCU on the bundled thor-gamepad-mcu.bin and
   * owns calibration, so none of the moorechip,* tuning applies.
   */
  &joystick {
  	compatible = "ayn,thor-gamepad";
  	/delete-property/ moorechip,boot-gpio;
  	/delete-property/ moorechip,reset-gpio;
  	reset-gpios = <&tlmm 0 GPIO_ACTIVE_LOW>;
  	boot-gpios = <&tlmm 1 GPIO_ACTIVE_HIGH>;
  	ayn,layout = "nintendo";
  };
  ```

  - `/delete-property/` works here because the node is defined in the same
    overlay source (`kalamap-moorechip-common.dtsi` →
    `joystick/kalamap-moorechip-joystick.dtsi`). dtc resolves it before it
    emits the fragment.
  - The `vdd-supply`, `levelshifter-supply`, `panel` and `secondary-panel`
    properties stay as they are. `panel` and `secondary-panel` are in
    `display/display/kalama-sde-display-ayn-odin2-thor.dtsi`.
- `boot-gpios` is `GPIO_ACTIVE_HIGH`, so logical 0 is physical low. The
  driver always drives it low, which is "boot the application" (the same
  level the stock driver used).
- `reset-gpios` is `GPIO_ACTIVE_LOW`: logical 1 holds NRST low.

**Other devices:** none of them include the Thor dtsi, so they keep
`moorechip,joystick`. `moorechip-joystick.ko` stays loaded on the Thor but has
nothing to bind to.

### 1.2 Kernel module build: `kernel/ayn/common-modules/`

`Kbuild`, after the moorechip-joystick block:

```make
ifeq ($(CONFIG_JOYSTICK_THOR_GAMEPAD), y)
	obj-$(CONFIG_MSM_MOORECHIP) += thor-gamepad.o
endif
```

`config/gki_moorechip.conf`:

```
export CONFIG_JOYSTICK_THOR_GAMEPAD=y
```

`config/gki_moorechipconf.h`:

```c
#define CONFIG_JOYSTICK_THOR_GAMEPAD 1
```

`Android.mk`: a block identical to the `moorechip-joystick.ko` one, with
`LOCAL_MODULE` and `LOCAL_MODULE_KBUILD_NAME` set to `thor-gamepad.ko`.

The common-modules tree is shared by every qcs8550 target, so the module is
built for all of them and binds only on the Thor.

**Module dependencies:** `serdev`, `input`, `regulator`, `gpiolib`,
`crc-ccitt`, `crc32`, `firmware_class` and
`drm/drm_panel` + `soc/qcom/panel_event_notifier.h`.

- These are the same as `moorechip-joystick.c`, plus `crc-ccitt` and `crc32`,
  which are built into the GKI.
- The compile-only check below used the flags of the existing
  `moorechip-joystick.o`.

### 1.3 Module load lists: `device/ayn/qcs8550-common/modules/`

- Add `thor-gamepad.ko` next to `moorechip-joystick.ko` in `modules.load`
  (line 115).
- Add it next to `moorechip-joystick.ko` in `modules.load.recovery` (line 88).

Recovery gets the gamepad too. It only needs the input device, and the
firmware file must also be reachable there (see below). If it is not, the
driver logs "no bundled image" and runs whatever is on the MCU, unverified.

### 1.4 Firmware file

- Build:
  - `make TOP=<ThorOS tree>` in this repo produces
    `build/thor-gamepad-mcu.bin`.
  - It uses the tree's prebuilt AOSP clang. No GNU Arm toolchain is needed.
  - It is checked in as a prebuilt,
    `hardware/ayn/firmware/thor-gamepad-mcu.bin`, so the Android build
    neither needs this repo nor runs make.
- Copy it with `device/ayn/odin2thor/device.mk`:

  ```make
  PRODUCT_COPY_FILES += \
      hardware/ayn/firmware/thor-gamepad-mcu.bin:$(TARGET_COPY_OUT_VENDOR)/firmware/thor-gamepad-mcu.bin
  ```

- The module loads from vendor_boot before `/vendor` is mounted, so the
  driver requests the image at probe without waiting for it. ueventd serves it
  a few seconds later. A start that ran before it arrived is checked again
  then: our firmware that already reports this image keeps running, other
  builds of ours are restarted (and flashed), while stock firmware or the
  bootloader keeps the MCU off until then.
- **Keep** `mcuapp_firmware.bin` and `mcuapp_firmware.txt` in
  `vendor/ayn/odin2thor/odin2thor-vendor.mk`. They cost 22 KB and are what a
  rollback uses (§3).
- **Versioning:** every change to the firmware must bump
  `FW_MINOR`/`FW_PATCH` (and `FW_DATE`) in the Makefile.
  - The driver compares the CRC and version text of the bundled image with
    the running one, and reflashes on any difference.
  - A rebuilt image with the same version text but a different CRC is also
    reflashed, but a bumped version keeps the logs readable.

### 1.5 Android side

Done: ueventd lines, genfscon, the redesigned `IGamepad` and ThorCenter. See
[handheld/GAMEPAD.md](https://github.com/AYNThorOS/android_hardware_ayn/blob/thoros-24.0/handheld/GAMEPAD.md) in android_hardware_ayn.

## 2. Checks already done on the host

| Check | Result |
|---|---|
| `make` (clang-r584948b, `-Os -Werror`) | 0 warnings. 12796-byte image (12792 + CRC32) in a 22528-byte slot. RAM 3640/4096 B (1536 stack, 2096 bss, 8 data); the 32-byte reset-surviving record is at 0x20001000, outside the image. |
| Link-time and `fwimage.py` checks | vector table at 0x08002800 (51 entries); initial SP 0x20001000; reserved vectors zero; handlers odd and inside the image; descriptor at +0xD0; size aligned to 4 and within the slot |
| Reproducibility | Two clean builds in different directories give identical sha256. |
| `make test` (gcc, UBSan trap mode) | 101632 checks, 0 failures: CRCs, framing and resync, legacy decoder, struct layouts, stick maths, calibration, filters, debounce, parameter validation, and software I2C against a simulated open-drain bus |
| Driver compile-only (kernel 5.15 clang-r596125, flags of `moorechip-joystick.o`, plus `-Wextra -Wmissing-prototypes`) | 0 warnings |
| `checkpatch.pl --strict` | 0 errors, 0 warnings, 0 checks |

## 3. Rollback, and what to have ready before the first flash

There are two independent ways back to the stock MCU firmware. Neither needs
the new firmware's cooperation beyond its legacy 0xE9 handler, and there are
fallbacks for when that handler is dead too.

1. **DT rollback (main path).** Flash the previous build's `vendor_boot` and
   `dtbo`, which carry the merged DT. The joystick node is `moorechip,joystick`
   again, and `moorechip-joystick.ko` binds.
   - It asks GET_VERSION. The firmware answers `V<bl>.90.001.00 …`, which
     differs from `mcuapp_firmware.txt` (`09.001.01 …`).
   - It sends 0xE9. The firmware erases the info page and resets into the
     bootloader.
   - It writes `mcuapp_firmware.bin`. The stock app is back.
2. **Stock AYN OS.** Its driver follows the same version-mismatch flow.
   (Unverified: the stock kernel's exact compare is assumed to match the
   source in `moorechip-joystick.c`.)

**If the new firmware does not answer at all:**

- If its UART RX path is broken, it enters the bootloader on its own after
  30 s of bytes that never form a valid frame. The stock driver then sees a version starting with
  'B' and flashes.
- If its TX path is broken, `thor-gamepad` sends a blind 0xE9 when the MCU
  stays silent.
- If it faults at boot, the watchdog and boot-failure counter put it into
  safe mode, and safe mode still handles 0xE9.

The cases that would still need BOOT0 are listed in DESIGN.md §7. Each needs
a defect in this image that defeats every in-band recovery path. Step 3
checks the main assumption behind those paths (`boot_count`).

**Before the first flash:**

- Save the previous build's `vendor_boot.img` and `dtbo.img`, or keep the
  previous ThorOS OTA zip, on the host.
- The battery is above 50 % and the charger is connected.
- `adb -s 1f6877b1` works (USB debugging on). Rollback is a fastboot flash, so
  it works without a usable gamepad.
- Do not touch BOOT0, NRST or the SWD pads. The ROM ISP path is not needed
  and not tested.

## 4. Test order on the device

Run the steps in order and stop at the first failure. The commands are
read-only unless marked **(writes)**. Every write goes through the driver's
sysfs, never directly to the UART.

### Step 0: baseline on the current build (read-only)

```sh
adb -s 1f6877b1 shell 'dmesg | grep -i moorechip'
adb -s 1f6877b1 shell cat /sys/class/moorechip-joystick/joystick/firmware_version
adb -s 1f6877b1 shell getevent -l      # press A, B, X, Y once each; note the codes
adb -s 1f6877b1 shell sha256sum /vendor/firmware/mcuapp_firmware.bin /vendor/firmware/mcuapp_firmware.txt
```

Write down the stock version text. Step 2 has to restore it exactly.

### Step 1: first flash (stock → ThorOS firmware)

Flash the build with §1 applied. On first boot:

```sh
adb -s 1f6877b1 shell 'dmesg | grep thor-gamepad'
```

Expect, within about 10 s of the screen turning on:

1. `MCU runs "V..09.001.01 ..."`
2. `updating the MCU to 90.001.01 2026-12-08 00:00:00`
3. `MCU updated (13160 bytes)`
4. no warnings after that.

Then:

```sh
adb -s 1f6877b1 shell cat /sys/class/thor-gamepad/gamepad/state          # running
adb -s 1f6877b1 shell cat /sys/class/thor-gamepad/gamepad/firmware_info
```

`firmware_info` should show:

| Field | Expected |
|---|---|
| version | the bundled one, not "unverified" |
| `flash_kb: 32` | confirms the part variant |
| `sram_kb: 6` | confirms the part variant (GD32E230x6); the reset-surviving record needs more than 4 |
| `baud` | 1000000, or 115200 if the fallback ran (not fatal; note it) |
| `boot_failures` | 0 |
| `sensor_init` | nonzero on both sides (the sensor status byte after start; 0 means that sensor did not start) |

**If `state` is `failed` or `flashing` for more than 30 s:**

1. Collect `dmesg`.
2. Go to step 2 (rollback) without further experiments.
3. A `MCU stays in its bootloader` message after the update means the
   bootloader rejected the image (unverified bootloader detail, DESIGN.md §8).
   Rollback still works because the bootloader is resident.

### Step 2: prove the rollback right away

Flash the saved `vendor_boot` and `dtbo` (§3), then boot.

```sh
adb -s 1f6877b1 shell 'dmesg | grep -i moorechip'      # "Version mismatch. Upgrading the firmware."
adb -s 1f6877b1 shell cat /sys/class/moorechip-joystick/joystick/firmware_version
```

The version must equal the step 0 text. Check that the gamepad works as
before.

**This step is the most important one: do not skip it.** It proves the escape
hatch while nothing else depends on the new firmware.

### Step 3: forward again, then a ThorOS → ThorOS update

1. Flash the new images again. Expect the same log as step 1.
2. Bump `FW_PATCH` by one, rebuild, and install the new
   `thor-gamepad-mcu.bin`. Either reflash vendor or, on a userdebug build with
   verity off, `adb remount` and push it to `/vendor/firmware/`.
3. Reboot.
4. Expect `updating the MCU to` the new version. This time the running image is
   our own, so this exercises our 0xE9 handler, not the stock one.

Afterwards:

```sh
adb -s 1f6877b1 shell 'cat /sys/class/thor-gamepad/gamepad/firmware_info | grep -E "boot_count|reset_cause"'
```

- **`boot_count` above 1** confirms that the reset-surviving RAM record
  survives a software reset, the bootloader and its update. This is what the
  boot-failure counter and fault reporting rely on. It goes up by one per
  MCU start: each screen-on, and each driver load.
- `boot_count: 1` after every start means the record is lost. That is not
  dangerous, but safe-mode escalation will not work: record it. (90.001.00
  kept the record in the first 4 KB, which the stock bootloader zero-fills;
  90.001.01 moved it to 0x20001000.)
- `boot_failures` may read 1 right after an update: the driver's reset after
  the flash interrupts the image the bootloader just started. The next start
  after 10 s of running reads 0.
- `reset_cause` after a screen off/on (an NRST pulse) should include the pin
  reset bit. If it is 0, the bootloader clears the reset flags: escalation
  still counts faults and boots that never heard the host, but not watchdog
  resets after the link came up. Record it.

### Step 4: inputs (read-only, uses `getevent`)

```sh
adb -s 1f6877b1 shell getevent -lt          # pick the "Xbox Wireless Controller" device
adb -s 1f6877b1 shell cat /sys/class/thor-gamepad/gamepad/raw
```

| Check | Expected |
|---|---|
| Each button once | one key down and one key up. The A/B/X/Y codes match what the stock driver sent for the Nintendo layout: record `getevent -l` for the face buttons in step 0 and compare. The `raw` hex mask shows one bit per button. |
| D-pad | `ABS_HAT0X/Y` −1/+1. Left gives X −1; up gives Y −1. |
| Left stick right, then up | `ABS_X` > 0; `ABS_Y` < 0 (Linux convention). Same for the right stick (`ABS_RX/RY`). **A wrong sign or swapped axes is a firmware board-table fix**; record which. |
| Sticks at rest | exactly 0 (deadzone 5 %) |
| Sticks at the edges, all around | about ±32767 at every angle. With the default ±30000 range it should saturate before the physical edge. Write down `raw_range` after a few circles: `cat …/raw_range`. |
| **Triggers fully pressed** (pending device check) | `ABS_Z`/`ABS_RZ` reach 32767, and `BTN_TL2`/`BTN_TR2` press at about half travel. `raw` lt/rt fall from about 23680 at rest. Write down the fully-pressed `raw` values: they set the real default for `pressed`. |
| Small, slow stick movements | smooth, with no 48-count steps visible in normal use |

### Step 5: calibration and settings **(writes, through the driver's sysfs only)**

```sh
G=/sys/class/thor-gamepad/gamepad
adb -s 1f6877b1 shell "echo 1 > $G/raw_range; sleep 10; cat $G/raw_range"   # circle both sticks, press both triggers
adb -s 1f6877b1 shell cat $G/calibration
# write a calibration built from raw_range (format in android_hardware_ayn handheld/GAMEPAD.md):
adb -s 1f6877b1 shell "echo '<18 values>' > $G/calibration"
adb -s 1f6877b1 shell "echo 1000 > $G/config/report_interval_us"            # 1 kHz
adb -s 1f6877b1 shell "echo xbox > $G/layout; echo nintendo > $G/layout"
adb -s 1f6877b1 shell "echo 0x10 > $G/disable_mask; echo 0 > $G/disable_mask"
```

Each write takes effect at once. Repeat the stick edge check after
calibrating. Also try writing a calibration where max is less than min: it
must fail with `Invalid argument` and the old value must remain.

### Step 6: link and load (read-only, after 10 minutes of play)

```sh
adb -s 1f6877b1 shell cat /sys/class/thor-gamepad/gamepad/stats
```

| Field | Expected |
|---|---|
| `rx_crc_errors`, `rx_junk`, `event_seq_gaps`, `cmd_timeouts`, `recoveries`, `mcu_rx_crc_errors`, `mcu_rx_line_errors` | 0, or a handful at the baud switch at most |
| `i2c_errors` | 0 0. A steady rise means the pull-ups are marginal: lower `config/i2c_khz` to 100. |
| `sensor_reinits` | 0 0 |
| `stick_rate` | about 500 per side |
| `report_rate` | at most 500 while moving, near 0 at rest (on-change mode) |
| `stack_free` | more than 512 |

### Step 7: power

| Action | Expected |
|---|---|
| Screen off, then on (one panel, then both, then the bottom panel only) | `state` goes `off`, then `running` within about 1 s, with no reflash. Inputs work. |
| Screen off for 1 minute (system suspends) | same on wake. `dmesg` shows no `MCU stopped responding`. |
| Liveness | an hour of normal use with no `restarting it` in `dmesg` |

### Step 8: optional, only after all of the above

- Stress the update path: install a firmware with a different version and
  reboot five times in a row. It should update only once.
- Run step 2 (the rollback) one more time at the end of testing, before
  relying on the build day to day.
