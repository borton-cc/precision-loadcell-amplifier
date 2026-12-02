# Bench test: precision-loadcell-amplifier

Board rev 1, firmware `firmware/loadcell/main.c`. Fill in the "Measured" columns.

## Equipment
- Bench supply 0–30 V with current limit, DMM (6½ digit preferred for step 6)
- ST-Link (SWD) and a 3.3 V USB-serial adapter (115200 8N1)
- Load cell (4-wire, 350 Ω, 2 mV/V) and reference weights: 0, 25, 50, 75, 100 % of capacity
- Bridge simulator for step 6: four 350 Ω 0.1 % resistors, plus about 87 kΩ as a shunt
- Optional: a USB-I2C adapter or a second MCU for the I2C test; the motor/drive the board will live near

## 1. Before power: unpowered checks
| Check | Where | Expect | Measured |
|---|---|---|---|
| VIN to GND | J1.1–J1.2 | > 10 kΩ (no short) | |
| +5VA to GND | C15 | > 1 kΩ | |
| +3V3 to GND | C19 | > 1 kΩ | |
| Visual | U1, U2 TSSOP pins | no bridges | |

## 2. First power: 12 V, current limit 100 mA, nothing on J2
| Check | Where | Expect | Measured |
|---|---|---|---|
| Input current | supply | 10–30 mA (no bridge connected) | |
| VPRE | C16 / U3 out | 6.93 V ±4 % (1.25 × (1 + 1k/220)) | |
| +5VA | C15 | 5.00 V ±1.5 % | |
| +3V3 | C19 (U1.DVDD) | 3.30 V ±3 % | |
| Reverse polarity | −12 V on J1 | < 1 mA, no heating (SS14 blocks) | |
| Max input | 24 V, then 26 V | rails unchanged; U3 warm, not hot | |

## 3. Flash the firmware
1. Connect the ST-Link to J4: 3V3, SWDIO, SWCLK, NRST, GND. The board supplies the 3V3, so don't power it from the ST-Link.
2. Flash, then open the serial port on J3: GND, TX = J3.3, RX = J3.4.
3. Expect `# loadcell amp ...` and a settings line. The LED blinks at about 10 Hz once samples arrive.
4. With J2 open, the LED fast-blinks or readings sit near full scale. That is normal: the inputs are floating.

## 4. Load cell connection: 12 V supply
- Wire J2 as EXC+, SIG+, SIG−, EXC−, SHIELD.
- Input current should rise by about 14 mA (5 V / 350 Ω).
- Measure EXC+ to EXC− at J2: expect 5.00 V.
- The serial stream should show `ms,raw,median,filtered,weight_g` at 10 lines/s.

## 5. Calibration
1. Empty cell. Wait 10 min for warm-up, then send `t` (tare).
2. Place the 100 % weight and wait for the filtered value to settle. Send `c <grams>`, then `s`.
3. Power-cycle the board. `d` must show the same zero and scale (flash save works).

Scale check: full scale at 2 mV/V × 5 V = 10 mV is about 4.29 M counts. At gain 128 one count is 2.33 nV (±19.5 mV over 2²³).

## 6. Electronics only: bridge simulator, no mechanics
- Four 350 Ω resistors as a bridge give 0 mV/V. Send `t`.
- Put about 87 kΩ across one arm: that gives about 1.0 mV/V, about 2.1 M counts, i.e. 50 % FS.
- Measure the true SIG+ − SIG− with the DMM and compare it with the counts × 2.33 nV.
- Use this to separate electronics error from load-cell error.

## 7. Noise: before / after filtering
Send `n` after 64 samples, then repeat with the motor running next to the cable.
To capture data for a plot, log the stream for 60 s and plot the raw and filtered columns.

| Condition | Raw p-p (counts / g) | Raw rms | Filtered p-p | Filtered rms | Target |
|---|---|---|---|---|---|
| No load, quiet | | | | | filtered p-p < 0.01 % FS (≈ 430 counts) |
| No load, motor on | | | | | filtered p-p < 0.01 % FS |
| 50 % load, motor on | | | | | filtered p-p < 0.01 % FS |
| 80 SPS (`f`), motor on | | | | | shows what the 10 SPS 50/60 Hz notch buys |

- If the filtered p-p is good but the raw has occasional spikes, the median filter is doing its job.
- If the raw has steady 50/60 Hz ripple at 10 SPS, check the crystal: the frequency must be exactly 4.9152 MHz.

## 8. Accuracy: target ±0.1 % FS
Load 0 → 25 → 50 → 75 → 100 → 75 → 50 → 25 → 0 % and repeat 3 times. Record each step 5 s after the reading settles.

| Load % | Weight (g) | Reading up | Reading down | Error % FS | Pass ≤ 0.1 % |
|---|---|---|---|---|---|
| 0 | | | | | |
| 25 | | | | | |
| 50 | | | | | |
| 75 | | | | | |
| 100 | | | | | |

The difference between the up and down readings is hysteresis, which comes mostly from the cell. The spread across the 3 repeats is repeatability.

## 9. Ratiometric / supply rejection
At 50 % load, step the supply 12 → 18 → 24 V.
The reading must move < 0.01 % FS: the reference is Kelvin-sensed from the bridge, so excitation changes cancel.

## 10. Step response
- Drop a 50 % weight on the cell. The reading should settle within about 0.5 s; the step bypass resets the IIR.
- With `p 0` (bypass off), settling takes about 3 s with `k 3`. Use this to confirm the bypass is working.

## 11. I2C (slave 0x2A, J3.5 SDA / J3.6 SCL)
- Write 0x00, then read 14 bytes. Bytes 0–3 are the weight in mg, little-endian, and must match the UART reading.
- Byte 12 (status) must be 0x03: valid + calibrated.
- Write register 0x10 = 1 (tare). The weight must go to about 0.

## 12. Drift (optional)
- At 0 % and 100 % load, log for 30 min.
- Zero drift plus creep should stay < 0.05 % FS.
- Note the room temperature at the start and end.

## Result
| Item | Pass / fail | Notes |
|---|---|---|
| Rails | | |
| Calibration saved | | |
| Noise, motor on | | |
| Accuracy ±0.1 % FS | | |
| Supply rejection | | |
| I2C | | |
