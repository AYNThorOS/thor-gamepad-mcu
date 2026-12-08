# Design: ThorOS gamepad MCU firmware and driver

Status markers in this document:

- **[V]** verified here: by datasheet or manual text, host tests, a build
  check, or the stock image analysis in `thoros-review/mcu-firmware.md`.
- **[U]** unverified: needs the device. BRINGUP.md lists the tests.

## 1. Constraints

- **MCU:** GD32E230, Cortex-M23 at 72 MHz, 32 KB flash and 6 KB SRAM [V,
  device signature on the Thor: GD32E230x6]. The stock bootloader and
  application are linked for 4 KB of SRAM, and so is this image, so it also
  runs on a 4 KB part.
  - The stock bootloader zero-fills the first 4 KB of SRAM at every boot [V,
    bring-up]. The reset-surviving record therefore lives at 0x20001000,
    used only when the device signature reports the SRAM there; on a 4 KB
    part the record is lost at every reset and escalation does not work.
  - HELLO reports `flash_kb`/`sram_kb` from the device signature, so the
    variant is confirmed at first contact.
  - The pinout is taken from the stock firmware:
    - USART1 on PA2/PA3;
    - stick sensors (KTH57xx, address 0x68) on PA0/PA1 and PA4/PA5;
    - triggers on PA6/PB0 (ADC_IN6/IN8);
    - 16 buttons on the remaining PA/PB pins, including SWDIO/SWCLK.
- **Untouched:** the stock bootloader (0x08000000–0x080023FF), its info page
  (0x08002400) and its update protocol. The application is linked at
  0x08002800 and has at most 22 KB.
- **No hardware debug access:** PA13/PA14 are buttons, so SWD is gone once the
  application runs, as in the stock firmware. The only ways in are the UART
  update path and possibly BOOT0 (§7, "BOOT0 / ROM ISP").
- **Matched pair:** the driver and the firmware ship together. There is no
  compatibility with stock firmware beyond the update path.

## 2. Architecture

```
            MCU (GD32E230)                                Host (thor-gamepad.ko)
 ┌─────────────────────────────────────────┐     ┌─────────────────────────────────────┐
 │ SysTick 4 kHz ── keys: sample, debounce │     │ receive_buf (no sleep): frame parse │
 │ TIMER5 IRQ ── software I2C, both buses  │     │   ├ INPUT → input core + timestamp  │
 │   └ sensors: KTH57xx init/sample/retry  │     │   ├ HEALTH → cache                  │
 │ ADC scan + DMA0 (circular) → IIR in ISR │ UART│   └ responses → waiting command     │
 │ USART1 RX DMA4 (circular) + IDLE IRQ ───┼─────┼─► ordered workqueue (sleeping):     │
 │   ├ legacy decoder: GET_VERSION, 0xE9   │     │   power policy, detect, flash,      │
 │   └ TGP decoder → 2-slot mailbox        │     │   baud switch, config push,         │
 │ USART1 TX DMA3 from a 512-byte ring ◄───┼─────┼─  liveness / recovery               │
 │ main loop: cmd_poll, config apply,      │     │ sysfs ABI (class thor-gamepad)      │
 │   sensors_poll, input_poll, health,     │     │ system PM + panel notifiers         │
 │   watchdog feed, WFI                    │     └─────────────────────────────────────┘
 └─────────────────────────────────────────┘
```

**Interrupt priorities** (2 bits, 0 is highest):

| Priority | Sources | Why |
|---|---|---|
| 1 | USART1, DMA ch3/4 (link), TIMER5 (I2C) | link and bus timing |
| 2 | SysTick, DMA ch0 (ADC) | |

The two link interrupts share a level, so the receive path needs no locking.
`link_send()` masks interrupts only while it copies into the ring.

**Main loop.** One pass runs:

1. `cmd_poll` (one request);
2. config apply;
3. `sensors_poll`;
4. `input_poll`;
5. health events;
6. watchdog feed;
7. `WFI`.

The loop wakes at least every 250 µs (SysTick).

**Module map** (`src/`):

| File | Content |
|---|---|
| `startup.c`, `gd32e230_app.ld` | vector table, reset, image descriptor at 0xD0, memory layout and asserts |
| `system.c` | clocks, SysTick time base, watchdog, reset/fault bookkeeping, image CRC, bootloader entry |
| `link.c` | USART1 + DMA |
| `proto.c` | TGP and legacy codecs; pure C |
| `cmd.c` | legacy handlers, request dispatch, baud switch, events |
| `config.c` | parameter table and validation; pure C |
| `keys.c` | button sampling and debounce |
| `analog.c` | ADC + DMA triggers |
| `swi2c.c` | interrupt-driven dual-bus I2C master |
| `sensors.c` | KTH57xx sequencing |
| `input.c` | conversion, calibration, change detection, report scheduling |
| `stickmath.c` | integer maths; pure C |

## 3. MCU/Linux split

**Rule:** whatever must happen at sample rate, or close to the sensors, runs on
the MCU. Whatever needs policy, persistence or user interaction runs on Linux.
The MCU never stores anything: the host pushes the whole configuration at
every power-on. There is no flash wear and no state to corrupt, and a factory
reset is "power cycle".

| Function | Where | Reason |
|---|---|---|
| Sensor I/O, ADC, key sampling | MCU | only place it can be |
| Polar → Cartesian (atan/sin) | MCU | needs the raw sensor words at sample rate; sending 4 × 16-bit words per stick doubles the link load and moves integer trig into the kernel |
| Calibration: centre, ranges, radial deadzone, circular saturation | MCU | lets the MCU apply change detection to final values (no host-visible jitter at rest) and send exact 0 at rest; the frame stays at 21 bytes |
| Filtering (IIR), hysteresis, debounce | MCU | runs at 500 Hz–4 kHz input rate; on the host it would need every sample over the link |
| Report scheduling (on change / fixed) | MCU | avoids sending idle frames; minimises latency for edges |
| Digital trigger thresholds | MCU | needs the same hysteresis as the analog path, at sample rate |
| Input mask | MCU | masked inputs never generate traffic |
| Timestamps | MCU stamps, host maps | the MCU knows when the change happened; the host knows its own clock |
| Button layout (A/B, X/Y swap), trigger mode | Linux | pure presentation of keycodes; changes must not need an MCU round trip |
| Calibration storage, wizard, defaults | Linux (HAL/app) | persistence, UI |
| Power policy (screens, suspend), recovery, updates | Linux | needs system state |
| Response curves | games | linear output; Android and games apply their own |

**Configurable from Linux:**

- Every rate, filter, threshold and calibration value is a parameter (§4 of
  PROTOCOL.md), validated atomically.
- Sample rate: `stick_interval_us`, ADC oversampling and sample time.
- Report mode and interval.
- I2C clock.
- Filter strengths and hysteresis.
- Debounce.

## 4. Peripheral choices

| Need | Choice | Evidence / reasoning |
|---|---|---|
| Host link | USART1 (PA2/PA3 AF1) | The stock firmware uses it [V]. |
| Link RX | DMA ch4, circular 256 B, drained on IDLE, HT and FT interrupts | No CPU work per byte. USART1 has no receiver-timeout register on this part (the RT register is reserved on USART1 [V, UM]), so the IDLE interrupt marks frame ends. Default mapping: ch4 = USART1_RX [V, UM DMA request table]. |
| Link TX | DMA ch3 from a 512 B ring, one segment per transfer | ch3 = USART1_TX [V]. Responses keep a reserved part of the ring, so a full input stream cannot block a reply. |
| Triggers | ADC continuous scan of CH6/CH8, DMA ch0 circular, hardware oversampling | ch0 = ADC [V]. The OVSAMPCTL oversampler [V, UM 10.x] gives a 2^n sum shifted by n−4, so values are always 12.4 fixed point whatever the ratio. The default is 256× at 28.5 cycles: 12 MHz ADC clock, about 1.75 ms per pair, about 570 Hz, about 4 extra bits of resolution from averaging. No timer is needed, unlike the stock TIMER2-triggered single conversions. |
| Stick I2C | **Software I2C driven by TIMER5 interrupts**, both buses in lock-step | 32 KB GD32E230 parts have only I2C0, on PA9/PA10, PB6/PB7, PB8/PB9 or PF0/PF1. All of those pins are taken by buttons. I2C1 on PA0/PA1 (AF4) exists only on 64 KB parts, and PA4/PA5 have no I2C function on any variant [V, datasheet pin tables]. The stock firmware also bit-bangs [V]. One timer tick per half bit means no busy-waiting: about 224 ticks per sample at 200 kHz, about 560 µs bus time, CPU cost estimated at under 20 % at 500 Hz [U]. The ISR restarts the timer period, so a tick delayed by another interrupt lengthens a half bit and never shortens the next one; SDA is sampled at the end of each SCL high phase. A DMA-to-BOP waveform generator was rejected: about 1 KB of the 4 KB SRAM, plus sampling of SDA needs a second DMA stream and timing that cannot be verified without a scope. |
| Keys | GPIO inputs with pull-ups, sampled in SysTick at 4 kHz, eager debounce | EXTI cannot do it: each EXTI line selects one port, and the buttons collide on lines 7 (PA7 L1, PB7 BACK) and 8 (PA8 RIGHT, PB8 START) [V, board.h pin table]. Polling at 250 µs is cheaper and deterministic. An edge is reported on the first sample, so latency is at most 250 µs, and bounce is locked out for `key_debounce_us`. |
| Time base | SysTick 4 kHz + `time_us()` from SysTick->VAL | 1 µs resolution, no extra timer. |
| Image check | CRC unit, polynomial 0x04C11DB7, REV_I word + REV_O, final XOR | gives zlib CRC-32 [V, UM CRC chapter; host-side check in `fwimage.py`]. |
| Watchdog | FWDGT (IRC40K) | Independent of the main clock. A system reset resets it ("system reset resets the processor core and peripheral IP components except for the SW-DP controller and the Backup domain"; FWDGT is in the VDD domain [V, UM 3.3.2/4.1]), so the stock bootloader is not bitten by it during an update. |
| Clock | HXTAL 12 MHz × 6 = 72 MHz, with fallback | Same as stock [V]. On HXTAL timeout: IRC8M/2 × 18. The clock monitor (CKM) is armed and its NMI records the event and resets, which comes up on IRC8M. 2 flash wait states [V, UM FMC]. |

## 5. Memory and timing budget

| | Use | Limit |
|---|---|---|
| Flash | 12 796 B including the CRC trailer | 22 528 B |
| SRAM: stack | 1 536 B | |
| SRAM: data and bss | 2 104 B (RX 256 B, TX 512 B, mailbox 262 B, …) | |
| SRAM: total linked | 3 640 B | 4 096 B |
| SRAM: reset-surviving record | 32 B at 0x20001000, outside the image | 6 KB part |

- **Stack:** the deepest static path is main → cmd_poll → config_set, plus the
  nested USART and SysTick handlers, about 0.8 KB. `stack_free` in HEALTH
  reports the real high-water mark [U].
- **Link load at 1 Mbaud:** an INPUT frame is 28 bytes, 280 µs. At a 2 ms
  report interval that is 14 % of the link.
- **Link load at 115200** (fallback): 2.4 ms per frame, so the effective rate
  drops to about 400 Hz and `tx_dropped` counts deferrals.
- **Latency, button to host frame queued:** at most 250 µs sampling, plus up
  to one main-loop pass.
- **Latency, stick:** the sample interval (2 ms) plus transfer (0.6 ms).

## 6. Signal processing

All integer and 32-bit, because ARMv8-M Baseline has no 32×32→64 multiply.
Covered by `test/test_stickmath.c`.

- **Sticks.** The sensor gives an angle A, an in-plane magnitude M and an axial
  field Z, as in the stock code [V].
  - Tilt radius: `r = sin(atan(gain·M / |Z−32768|))`, computed as
    `n/√(n²+d²)` with both terms scaled below 2^15.
  - Position: `x = r·sin(A)`, `y = r·cos(A)`, using a 129-entry quarter-sine
    table with interpolation (error at most 2 LSB of 32767).
  - Then the optional IIR, then calibration (PROTOCOL.md §4).
  - The sign convention follows the old driver's output direction [U]; check
    it on the device.
- **Triggers:** the oversampled ADC value, an optional IIR, then
  `(rest − raw)/(rest − pressed)`. Hysteresis gives the digital state.
- **Change detection:** hysteresis per axis, but reaching exactly 0 or ±32767
  always reports, so a released stick or trigger always settles at its exact
  rest value.

## 7. Fail-safe design

The aim is that a mistake in this firmware never needs anything but the UART
to fix.

1. **Bootloader entry is in the receive interrupt.** The legacy 0xE9 is
   decoded in the USART/DMA interrupt and erases the info page right there. It
   works whatever the main loop does and needs only the link code. It is
   available a few milliseconds after reset: watchdog start, clock setup
   (bounded waits, watchdog fed between them), then the link, before the image
   check, sensors and ADC.
2. **Watchdog.** FWDGT at about 250 ms (167–333 ms over IRC40K tolerance). It
   is fed by the main loop only when SysTick has advanced, so a stuck main
   loop and a dead time base both reset.
3. **Faults.**
   - HardFault, unexpected interrupts, and the clock-failure NMI record the PC
     and LR in reset-surviving RAM and reset.
   - The record sits at 0x20001000, above the 4 KB that the stock
     bootloader zero-fills [V]. It has a magic number and a checksum all the
     same, so stray writes or a power-on read as an empty record.
   - HELLO reports the last fault.
4. **Escalation on repeated failed boots.** A failed boot is a recorded
   fault, a watchdog reset, or any reset before the previous boot heard a
   valid host frame (the record's `link_pending`). The first and last do not
   depend on the reset flags, which the stock bootloader may clear [U].
   - After **3** in a row the firmware starts in **safe mode**: no sensors, no
     ADC, no I2C. Only the link, the keys and the protocol run. HELLO flags
     it.
   - After **6** it erases the info page itself (`enter_bootloader`) before
     touching anything else, so the bootloader takes over and the driver
     reflashes.
   - The count clears after 10 s of healthy running and at power-on.
   - `boot_count` in HELLO shows whether the record survives the bootloader:
     it increases across NRST pulses [V, bring-up].
5. **Broken receive path.** If bytes (or line errors) arrive but no valid
   frame (TGP or legacy) is decoded within **30 s** of reset, the firmware
   assumes its own receive path is broken and enters the bootloader. A
   receive bug is the one failure the in-band 0xE9 cannot fix.
   - A quiet line never triggers it: no driver loaded, the level shifter
     off, or the MCU kept powered by the LED driver's shared supply while
     the screens are off.
6. **Silent MCU (host side).** When detection hears nothing for 2 s, the
   driver sends a blind 0xE9 before power cycling. Our firmware with a broken
   transmit path still hears it and hands over to the bootloader.
7. **Image CRC.**
   - `fwimage.py` appends a CRC-32. The firmware recomputes it at boot with
     the CRC unit and reports both values.
   - The driver's match rule needs both values to equal the bundled image's,
     so a corrupted or partial flash is reflashed.
   - The firmware does not refuse to run on a mismatch: the bootloader has
     already jumped to it, and running is what keeps 0xE9 reachable.
8. **Flash writes.** The application writes flash only in `enter_bootloader`:
   one page erase at the constant 0x08002400, verified blank and retried up
   to three times. It unlocks the flash controller only if it is locked. It
   never touches the bootloader, option bytes or itself.
9. **Driver limits.**
   - At most 2 flashes per driver lifetime, and the update stops cleanly on
     suspend or power-down (the bootloader stays resident).
   - Liveness: power cycle when no frame arrives for 3 s. A HEALTH frame comes
     every second.
   - A failed start is retried 5 times, 5 s apart.
   - A flash stopped by screen-off or suspend does not count.
   - The image must have an initial SP inside the 4 KB SRAM and an odd
     reset vector inside the image before it is flashed.

### Remaining ways to lose the update path

| Scenario | Likelihood | Outcome |
|---|---|---|
| Power loss or abort during an update | expected occasionally | Safe: the info page was erased first, the bootloader stays resident, the driver retries. |
| Image hangs or crashes before the link is up, **and** the record is lost (a 4 KB part, or a bootloader change that clears more SRAM) | very low: on the Thor's 6 KB part `boot_count` survives the bootloader [V] | Escalation never triggers, so the MCU reset-loops without accepting 0xE9. Needs BOOT0 (below). |
| Image hangs before the watchdog starts (`stack_paint` or `boot_check`, a few dozen instructions) | very low | Hung until a power cycle or reset. Every driver reset reaches the same point, so it is permanent. Needs BOOT0. |
| Link works both ways at 115200 but legacy 0xE9 handling is broken | very low: covered by host tests of the decoder plus the first-flash rollback test | No in-band recovery. Needs BOOT0. |
| Bootloader refuses or mis-stores our image (unknown checks, for example on the stack pointer, size or reset vector) | low | The MCU stays in the bootloader, the driver retries twice, then the stock driver can still roll back. Not a brick. |
| The stock bootloader's update protocol differs from what the stock driver does | very low, since the stock driver is the reference | Rollback with the stock driver still works. |

### BOOT0 / ROM ISP (last resort, unverified)

- The DT names TLMM GPIO1 `boot-gpio`. Both drivers hold it low. If it is
  wired to BOOT0 through the level shifter [U, needs the schematic],
  BOOT0 = 1 plus an NRST pulse starts the GD32 ROM loader.
- The datasheet lists USART1 on PA2/PA3 as an ISP port for this family in
  addition to USART0 [V, datasheet boot section; the exact package support is
  U].
- ISP is the AN3155-style protocol at 8E1. A host tool (for example
  `stm32flash`) would need the UART as a tty: a DT variant without the serdev
  child, or a small dedicated driver mode.
- This is not implemented. The driver drives the pin with
  `boot-gpios = ACTIVE_HIGH`, always 0, so there is one place to add it.

## 8. What is unverified

| Item | How it is checked (BRINGUP.md) |
|---|---|
| KTH57xx command semantics: register values copied from stock, status byte meaning, output data rate | `sensor_init`, `raw` |
| I2C pull-ups adequate at 200 kHz | `i2c_errors` in stats; lower `i2c_khz` if needed |
| AW3911 level shifter and QUP UART at 1 Mbaud | the driver falls back to 115200 automatically; `firmware_info` shows the baud |
| Bootloader update details (0xEA unprompted, ack codes) | first flash |
| Bootloader accepts any valid vector table (our initial SP 0x20001000 matches stock) | first flash |
| Stick axis signs and orientation; trigger direction and pressed value (pending device check "triggers fully pressed") | `raw`, `raw_range` |
| BOOT0 wiring | schematic only; do not experiment |
| CPU load of the software I2C | `stick_rate` holding at the configured rate in stats |
| Cortex-M23 hardware divide (clang emits UDIV/SDIV; the M23 always has a divider, only its speed is configurable) | if this were wrong the first boot would fault; the escalation path covers it |
