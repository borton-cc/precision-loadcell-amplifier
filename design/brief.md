# Precision Load-Cell Amplifier: design brief

Version 2 · project `precision-loadcell-amplifier` · 2026-12-02

**Goal.** Read a 4-wire 350 Ω strain-gauge load cell (0–2 mV/V) with ±0.1 % FS accuracy near motor noise, and report the filtered, calibrated weight over UART and I2C (slave).

## Check these parts first
Is each one exactly the part you mean? (form, mounting, size)

- **U1 ADS1232IPWR**: bare IC, TSSOP-24 SMD (ADS1232IPWR, TSSOP-24)
- **U2 STM32G030F6P6**: bare IC, TSSOP-20 SMD (STM32G030F6P6, TSSOP-20)
- **U3 LM317 DPAK**: bare IC, TO-252 (DPAK) SMD (LM317AG-TN3-R, TO-252-2(DPAK), SMD)
- **U4 LP2985A-50DBVR**: bare IC, SOT-23-5 SMD (LP2985A-50DBVR, SOT-23-5, SMD)
- **U5 HT7533-1**: bare IC, SOT-89-3 SMD (HT7533-1, SOT-89-3, SMD)
- **D1 SMAJ26CA**: bidirectional TVS, SMA (SMAJ26CA, DO-214AC(SMA), SMD)
- **D2 SS14**: Schottky 40 V 1 A, SMA (SS14, SMA(DO-214AC), SMD)
- **J1 2-pos 5.08mm screw terminal**: THT screw terminal, 2 pins, 5.08 mm pitch (Phoenix MKDS 1,5 compatible)
- **J2 5-pos 5.08mm screw terminal**: THT screw terminal, 5 pins, 5.08 mm pitch (Phoenix MKDS 1,5 compatible)

## Blocks
- Power in: 12–24 V screw terminal -> 200 mA PTC -> SMAJ26CA TVS -> SS14 reverse diode
- Pre-regulator: LM317 (DPAK) set to 6.9 V (220 Ω / 1 kΩ); takes the 24 V drop and heat, kept away from the ADC
- Analog rail: LP2985A-5.0 low-noise LDO (30 µVrms, 10 nF bypass) -> +5VA = ADC AVDD and bridge excitation
- Digital rail: HT7533 -> +3V3 for MCU and ADC DVDD
- Bridge: EXC+ = +5VA, EXC- = GND at the terminal; REFP/REFN Kelvin-sensed from the terminal pins -> ratiometric, so excitation drift and noise cancel
- Input filter: 1 kΩ 0.1 % per leg, 100 nF C0G differential (~800 Hz), 10 nF C0G to GND per leg (~16 kHz CM); reference gets a matched RC (100 Ω, 1 µF diff, 100 nF CM) per TI
- ADC: ADS1232 24-bit Δ-Σ, PGA gain 128 strapped, 4.9152 MHz crystal so the 10 SPS sinc4 notches sit exactly on 50/60 Hz (>100 dB); SPEED, PDWN, TEMP driven by the MCU
- MCU: STM32G030F6P6 reads ADC on SPI1 (PA5 SCLK, PA6 DRDY/DOUT), PA4 PDWN, PA0 SPEED, PA7 TEMP; USART2 PA2/PA3; I2C1 slave PA9/PA10 (4.7 k pull-ups); status LED PB0; SWD
- Digital filtering (firmware): median-of-5 spike reject -> moving average / 1st-order IIR, tare, 2-point calibration, ADC offset self-cal

## Interfaces
- J1 power: 2-pos 5.08 mm screw terminal, 12–24 V DC
- J2 load cell: 5-pos 5.08 mm screw terminal: EXC+, SIG+, SIG-, EXC-, SHIELD (shield to GND at this single point)
- J3 comms: 1x6 2.54 mm header: GND, 3V3 (ref only), UART TX, UART RX, I2C SDA, I2C SCL (3.3 V logic)
- J4 SWD: 1x5 2.54 mm header: 3V3, SWDIO, SWCLK, NRST, GND

## Spec (from spec.toml)
- power.input_v_min: 12
- power.input_v_max: 26
- power.max_current_a: 0.05
- loads.+5VA: 0.018
- loads.+3V3: 0.01
- loads.VPRE: 0.04
- analog.bridge_ohm: 350
- analog.sensitivity_mv_per_v: 2
- analog.excitation_v: 5
- analog.full_scale_mv: 10
- analog.adc_gain: 128
- analog.data_rate_sps: 10 (80 selectable)
- analog.target_accuracy_pct_fs: 0.1
- board.layers: 2
- board.width_mm: 60
- board.height_mm: 45
- fab.house: JLCPCB
- fab.assembly: SMD by JLC; screw terminals and headers hand-soldered

## BOM

| Refs | Qty | Function | Value | LCSC | Part | Package | Tier | Unit $ | Source |
| --- | --- | --- | --- | --- | --- | --- | --- | --- | --- |
| U1 | 1 | 24-bit load-cell ADC | ADS1232IPWR | C27919 | ADS1232IPWR | TSSOP-24 | ext | 2.6439 | kicad |
| U2 | 1 | MCU | STM32G030F6P6 | C724040 | STM32G030F6P6 | TSSOP-20 | ext | 1.4884 | kicad |
| U3 | 1 | 24 V pre-regulator, 6.9 V | LM317 DPAK | C75510 | LM317AG-TN3-R | TO-252-2(DPAK) | pref | 0.2271 | kicad |
| U4 | 1 | low-noise 5 V analog/excitation LDO | LP2985A-50DBVR | C109382 | LP2985A-50DBVR | SOT-23-5 | ext | 0.2798 | kicad |
| U5 | 1 | 3.3 V digital LDO | HT7533-1 | C14289 | HT7533-1 | SOT-89-3 | basic | 0.1579 | kicad |
| Y1 | 1 | ADC clock (exact 50/60 Hz notches) | 4.9152MHz 20pF | C541974 | C04915J045 | HC-49S-SMD | ext | 0.0987 | kicad |
| D1 | 1 | input surge TVS | SMAJ26CA | C19077544 | SMAJ26CA | DO-214AC(SMA) | pref | 0.0369 | kicad |
| D2 | 1 | reverse-polarity diode | SS14 | C2480 | SS14 | SMA(DO-214AC) | basic | 0.0192 | kicad |
| F1 | 1 | input PTC fuse | 200mA 30V | C69680 | nSMD020-30V | 1206 | ext | 0.0450 | kicad |
| D3 | 1 | status LED | green | C2297 | KT-0805G | 0805 | basic | 0.0164 | kicad |
| R1,R2 | 2 | signal input filter series | 1k 0.1% 25ppm | C309080 | ARG03BTC1001 | 0603 | ext | 0.0264 | kicad |
| R3,R4 | 2 | reference filter series | 100 0.1% 25ppm | C122970 | RT0603BRD07100RL | 0603 | ext | 0.0297 | kicad |
| C1,C7 | 2 | signal differential filter cap; PGA CAP pins | 100nF C0G 50V | C97946 | GRM31C5C1H104JA01L | 1206 | ext | 0.1864 | kicad |
| C2,C3,C14 | 3 | signal common-mode filter caps; LP2985 noise bypass | 10nF C0G | C85973 | GRM1885C1H103JA01D | 0603 | ext | 0.0355 | kicad |
| C4 | 1 | reference differential filter cap | 1uF X7R 50V | C28323 | CL21B105KBFNNNE | 0805 | basic | 0.0510 | kicad |
| C5,C6,C11,C16,C18,C20,C22,C23 | 8 | ref CM caps, decoupling, NRST | 100nF | C14663 | CC0603KRX7R9BB104 | 0603 | basic | 0.0141 | kicad |
| C10 | 1 | input bulk | 10uF 50V | C13585 | CL31A106KBHNNNE | 1206 | basic | 0.2882 | kicad |
| C12,C15,C17,C19,C21 | 5 | LDO outputs / AVDD / DVDD bulk | 10uF 25V | C15850 | CL21A106KAYNNNE | 0805 | basic | 0.0692 | kicad |
| C13,C24 | 2 | LP2985 input, MCU bulk | 1uF 50V | C15849 | CL10A105KB8NNNC | 0603 | basic | 0.0152 | kicad |
| R5,R11 | 2 | LM317 R1; LED resistor | 220 | C22962 | 0603WAF2200T5E | 0603 | basic | 0.0035 | kicad |
| R6 | 1 | LM317 R2 | 1k | C21190 | 0603WAF1001T5E | 0603 | basic | 0.0020 | kicad |
| R7,R8 | 2 | I2C pull-ups | 4.7k | C23162 | 0603WAF4701T5E | 0603 | basic | 0.0028 | kicad |
| J1 | 1 | power input | 2-pos 5.08mm screw terminal | – | – | – | – | – | kicad |
| J2 | 1 | load cell | 5-pos 5.08mm screw terminal | – | – | – | – | – | kicad |
| J3 | 1 | UART + I2C | 1x6 header | – | – | – | – | – | kicad |
| J4 | 1 | SWD | 1x5 header | – | – | – | – | – | kicad |
| NT1,NT2 | 2 | Kelvin sense ties for REFP/REFN at J2 (copper only, not purchased) | net tie | – | – | – | – | – | kicad |

Catalog parts per board: $6.45 (unit prices, excl. modules without an LCSC code, PCB and assembly fees).

BOM notes:
- NT1,NT2: exclude from assembly

## Checks
Always: power.pins_connected, safety.resistor_power, safety.cap_voltage, safety.led_current, signal.logic_levels, pins.unused. Selected for this circuit: power.regulator, power.decoupling, i2c.pullups.

## Decisions and assumptions
- NT1/NT2 net ties split the excitation sense (REFP/REFN) from the excitation feed right at J2, so ratiometric reference sees the bridge voltage, not the trace drop

## Open questions
- Cable length to the load cell? Long runs might want 6-wire (sense) support
- The before/after deliverable (noisy vs filtered reading with a known weight, measured accuracy) needs the built board on the bench; I can write the firmware and test procedure but cannot measure it

## Plan
1. Schematic in stages: power, ADC front end, MCU + connectors
2. Simulate the input RC filter (differential and common-mode attenuation at motor PWM frequencies)
3. JLC 2-layer setup, placement with analog/digital zoning, guard ring around the input pair, route, GND pour + stitching
4. Report, fab files, firmware with filtering + bench test procedure
