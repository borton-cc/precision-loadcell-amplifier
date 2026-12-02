# Precision Load-Cell Amplifier

A small board that reads a 4-wire 350 Ω strain-gauge load cell (0–2 mV/V), filters the reading, and reports calibrated weight over UART and I2C. The target is ±0.1 % of full scale when the board sits near motor noise.

This project was designed with the **Borton EDA tool**: schematic, PCB layout, filter simulations, the design report, the JLCPCB fabrication files, and the first draft of the firmware.

## Specs

| | |
|---|---|
| Supply | 12–24 V DC (26 V max), about 50 mA |
| Load cell | 4-wire, 350 Ω, 2 mV/V, excited at 5 V (10 mV full scale) |
| ADC | TI ADS1232, 24-bit Δ-Σ, PGA gain 128, 10 SPS (80 SPS selectable) |
| MCU | STM32G030F6P6 |
| Outputs | UART 115200 8N1 and I2C slave at 0x2A, 3.3 V logic |
| Board | 60 × 45 mm, 2 layers, built by JLCPCB |
| Parts cost | about $6.45 per board (catalog parts only, excluding PCB, assembly and connectors) |

## How it works

- **Power.** The 12–24 V input goes through a 200 mA PTC fuse, an SMAJ26CA TVS diode and an SS14 reverse-polarity diode. An LM317 drops it to 6.9 V and takes the heat, away from the ADC. From there an LP2985A low-noise LDO makes +5VA (ADC analog supply and bridge excitation) and an HT7533 makes +3V3 for the MCU and ADC digital supply.
- **Ratiometric measurement.** The ADC reference (REFP/REFN) is Kelvin-sensed at the load-cell terminal through net ties NT1/NT2, so drift and noise on the excitation voltage cancel out of the reading.
- **Input filtering.** Each signal leg has 1 kΩ 0.1 % in series, with 100 nF C0G across the pair (differential corner about 760 Hz) and 10 nF C0G to ground per leg (common-mode corner about 16 kHz). The reference inputs get a matched RC.
- **50/60 Hz rejection.** A 4.9152 MHz crystal clocks the ADS1232, which places the 10 SPS sinc⁴ filter notches exactly on 50 Hz and 60 Hz.
- **Firmware filtering.** A median-of-5 removes spikes, then a first-order IIR smooths the result, with a step bypass so a real load change settles in about 5 samples. Tare, two-point calibration and ADC offset self-calibration are built in, and calibration is stored in flash.

## Connectors

| Ref | Type | Pins |
|---|---|---|
| J1 | 2-pos 5.08 mm screw terminal | 12–24 V power input |
| J2 | 5-pos 5.08 mm screw terminal | EXC+, SIG+, SIG−, EXC−, SHIELD (shield goes to GND at this point only) |
| J3 | 1×6 2.54 mm header | GND, 3V3 (reference only), UART TX, UART RX, I2C SDA, I2C SCL |
| J4 | 1×5 2.54 mm header (SWD) | 3V3, SWDIO, SWCLK, NRST, GND |

## Repository layout

```
precision-loadcell-amplifier.kicad_pro   project file
precision-loadcell-amplifier.kicad_sch   schematic
precision-loadcell-amplifier.kicad_pcb   PCB layout
kicad10/                                 the same project saved for KiCad 10
design/
  brief.md, brief.json, spec.toml        design brief and requirements
  bom.csv                                bill of materials with LCSC part numbers
  report.html, report.json               Borton design report (ERC/DRC, checks, simulations)
  simulations.json, sim/                 AC simulations of the input RC filter
  net-review/                            net-by-net schematic review
  progress.md                            design log kept by Borton's assistant
fab/jlc-20261202/                        JLCPCB order files: Gerbers (+ zip), BOM, CPL
firmware/loadcell/
  main.c                                 STM32G030 firmware (bare-metal CMSIS)
  BENCH_TEST.md                          bring-up and accuracy test procedure
```

Open `precision-loadcell-amplifier.kicad_pro` in Borton. To use stock KiCad 10, open `kicad10/precision-loadcell-amplifier.kicad_pro` instead.

## Ordering boards

Upload `fab/jlc-20261202/precision-loadcell-amplifier-gerbers.zip` to JLCPCB, then add the `-bom.csv` and `-cpl.csv` files from the same folder for SMT assembly. J1–J4 have no LCSC part numbers, so solder the screw terminals and headers by hand (or add part codes before ordering). NT1/NT2 are copper-only net ties and are excluded from assembly.

## Firmware

`firmware/loadcell/main.c` is a single bare-metal C file. To build it you need:

- the CMSIS device header `stm32g0xx.h` from STM32CubeG0, compiled with `-DSTM32G030xx`
- a startup file and linker script for the STM32G030F6
- an image smaller than 30 KB, since the last 2 KB flash page (0x08007800) holds the calibration data

Flash it over SWD on J4. The board powers itself, so don't supply 3V3 from the programmer. Then open the UART on J3 at 115200 8N1 and type `?` for the command list.

| Command | Action |
|---|---|
| `t` | tare |
| `c <g>` | calibrate span with a known weight in grams |
| `s` | save zero/scale/filter settings to flash |
| `o` | ADS1232 offset self-calibration |
| `f` | toggle 10 / 80 SPS |
| `k <n>` | IIR strength 0–7 (0 = off, default 3) |
| `p <cnt>` | step-bypass threshold in counts (0 = off) |
| `q` | stream on/off (CSV: `ms,raw,median,filtered,weight_g`) |
| `n` | noise report over the last 64 samples |
| `d` | show settings |

I2C registers (slave 0x2A, little-endian, pointer auto-increments):

| Address | Type | Contents |
|---|---|---|
| 0x00 | int32 | weight in mg |
| 0x04 | int32 | filtered counts |
| 0x08 | int32 | last raw counts |
| 0x0C | u8 | status: b0 valid, b1 calibrated, b2 ADC timeout, b3 80 SPS |
| 0x0D | u8 | sample counter |
| 0x10 | u8 (write) | command: 1 tare, 2 self-cal, 3 save |

## Status

- Schematic: done, ERC clean. Both input-filter simulations pass (differential −3 dB at 756 Hz and −28 dB at 20 kHz; common-mode −3 dB at 15.9 kHz).
- PCB: placed and routed with no unconnected nets. Analog parts sit on the left, the MCU and headers on the right, power along the bottom. B.Cu carries a ground pour with stitching vias.
- Fab files: generated for JLCPCB.
- The latest design report lists one DRC item: J2's silkscreen is clipped by the board edge.
- Firmware: written but not compiled yet.
- Bench testing: not done. Follow `firmware/loadcell/BENCH_TEST.md` on the first built boards to verify the rails, noise and accuracy.

Open question: if the load-cell cable is long, the board may need 6-wire (remote sense) support.
