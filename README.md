# Thor gamepad MCU firmware

This is the ThorOS firmware for the gamepad microcontroller in the AYN Thor:
a GigaDevice GD32E230 (Cortex-M23, 32 KB flash, 6 KB SRAM). It was written
from scratch from the GD32E23x user manual and datasheet, the Arm
Cortex-M23/ARMv8-M documentation, and the documented behaviour of the board.
No stock firmware code is used.

It pairs with the Linux driver `thor-gamepad.c` in
[android_kernel_ayn_common-modules](https://github.com/AYNThorOS/android_kernel_ayn_common-modules),
and ThorOS ships the released image in
[android_hardware_ayn](https://github.com/AYNThorOS/android_hardware_ayn) (`firmware/`).
At every MCU power-on the driver checks the running image against the bundled
`thor-gamepad-mcu.bin` and reflashes it through the MCU's stock bootloader if
they differ. The stock bootloader (0x08000000–0x080023FF) and its update
protocol are untouched: this image replaces only the application.

## What it does

- Reads both stick sensors (KTH57xx magnetic angle sensors) over two
  software-I2C buses clocked by TIMER5.
- Converts angles to stick positions and applies calibration, a deadzone, a
  circular range, filtering and hysteresis.
- Samples both triggers with ADC hardware oversampling through DMA.
- Polls and debounces the 16 buttons.
- Sends timestamped input reports over USART1 with DMA, at 115200 baud or up
  to 1 Mbaud, using the framed, CRC-checked TGP protocol.

Rates, filters, report mode, calibration and input masks are set from Linux
at run time. Health counters and raw data are available for diagnostics.

Fail-safe measures:

- A free-running watchdog.
- A boot-failure counter that escalates to a minimal safe mode.
- An image CRC check at boot.
- The legacy update command (0xE9), handled in the receive interrupt and
  available a few milliseconds after reset.
- A fallback into the bootloader after 30 s of received bytes that never
  form a valid frame (a broken receive path).

## Documents

| File | Content |
|---|---|
| [docs/PROTOCOL.md](docs/PROTOCOL.md) | Normative wire protocol: framing, every command, event and parameter, the legacy subset, the update flow and the image format |
| [docs/DESIGN.md](docs/DESIGN.md) | Architecture, why each job runs on the MCU or in Linux, peripheral choices, memory and timing budgets, fail-safe layers, brick scenarios and BOOT0, unverified items |
| [handheld/GAMEPAD.md](https://github.com/AYNThorOS/android_hardware_ayn/blob/thoros-24.0/handheld/GAMEPAD.md) (android_hardware_ayn) | Input device, sysfs ABI, ueventd and SELinux lines, the IGamepad HAL, and the ThorCenter calibration wizard |
| [docs/BRINGUP.md](docs/BRINGUP.md) | The exact integration changes (DT, Kbuild, module lists, firmware copy), rollback, and the on-device test order |

## Layout

```
Makefile            build, image post-processing, host tests
gd32e230_app.ld     linker script: app at 0x08002800, 22 KB; stack at the bottom of RAM
include/            register definitions (CMSIS style), Cortex-M23 core, protocol structs, freestanding libc headers
src/                firmware sources (one module per peripheral or job; see DESIGN.md §2)
test/               host unit tests (plain C, no framework)
tools/fwimage.py    image checks, descriptor patch, CRC-32 trailer
```

## Building

Prerequisites:

- clang, ld.lld and the LLVM binutils. Released images are built with the
  AOSP clang of the ThorOS tree (`prebuilts/clang/host/linux-x86/clang-r584948b`),
  which reproduces them byte for byte; another clang gives a working but
  different image.
- Python 3.
- For the host tests, a host gcc.

```sh
make TOP=~/thoros   # build/thor-gamepad-mcu.bin (+ .elf, .map), with the tree's clang
make                # the same with the LLVM tools on PATH (or LLVM=<dir>)
make test       # host unit tests, with UBSan in trap mode
make clean
```

`BUILD=` builds out of tree. The build is single-threaded friendly and takes a few seconds.

**What the build checks:**

- `-Wall -Wextra -Werror` and more.
- Link-time asserts on the vector table position, stack placement and slot
  size.
- `fwimage.py` verifies:
  - the size matches the linker's `__image_size`;
  - the initial stack pointer is in RAM;
  - every vector is either reserved and zero, or an odd address inside the
    image;
  - the descriptor magic is present and the version string fits the legacy
    GET_VERSION reply.

**The output is reproducible:**

- No timestamps, build IDs or absolute paths end up in it.
- Two clean builds in different directories give byte-identical images.

**Current size:** 12796 bytes of 22528, and 3640 of the 4096 bytes of RAM
that the image links into (including the 1536-byte stack). The 32-byte
reset-surviving record sits just above, at 0x20001000.

## Releasing a new version

1. Bump `FW_MINOR` or `FW_PATCH` and set `FW_DATE` in the `Makefile`.
   - The version text is what the driver logs and what `GET_VERSION` reports.
   - The driver reflashes on any difference in version text or image CRC.
   - `FW_MAJOR` stays 90: it marks the ThorOS family and keeps the text
     distinct from stock versions (`09.x`).
2. `make test && make TOP=<ThorOS tree>`, then commit and tag the release
   (`v90.001.01`).
3. Copy `build/thor-gamepad-mcu.bin` to `firmware/thor-gamepad-mcu.bin` in
   android_hardware_ayn and update the tag and CRC in its `firmware/README.md`
   (see BRINGUP.md §1.4).

If a change touches the wire protocol, read the versioning rules in
PROTOCOL.md first. The driver and firmware ship together, but the driver
still has to talk to whatever image is running to replace it.

## License

BSD-3-Clause (see [LICENSE](LICENSE)). The reasons:

- **Shared definitions.** The protocol definitions (`include/tgp_proto.h`,
  PROTOCOL.md) are meant to be reused by the GPL-2.0 Linux driver and the
  Apache-2.0 Android HAL. A permissive license that is compatible with both
  lets code and tables move between the three without relicensing.
- **No GPL on the firmware.** A GPL license would bring source-distribution
  obligations to a binary that ships inside the vendor image, for no
  practical benefit.
- **Why not Apache-2.0.** Apache-2.0 is not compatible with GPL-2.0-only,
  which is the kernel's license.
- **Why BSD-3-Clause.** It is common for microcontroller code; GigaDevice's
  own GD32 firmware library uses it.

The Linux driver itself is GPL-2.0-only, as kernel modules must be.
