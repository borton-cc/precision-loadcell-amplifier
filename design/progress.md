# Progress

Where this design stands, kept by Borton's assistant (and yours to edit). It reads this at the start of every chat and after the chat is compacted.

## Goal and decisions

Load-cell board (350 Ω, 2 mV/V, ±0.1 % FS) -> UART + I2C. Engineer chose: ADS1232 ratiometric, STM32G030 MCU with UART+I2C, 12–24 V in, JLC 2-layer. Linear-only power (LM317 6.9 V -> LP2985 5VA / HT7533 3V3), crystal for exact 50/60 Hz notches, matched RC on signal+ref, no TVS on SIG lines (leakage), single GND plane with zoned placement.

## Done

- brief: done (Brief v1 approved; parts chosen in the BOM.)
- schematic: done (ERC clean; TEMP→GND, PA7 NC (loadcell_temp_fix.py); AINP/AINN named; sims pass (diff 756 Hz, −28 dB@20k; CM 15.9 kHz, −16 dB@100k))
- placement: done (60x45 outline; analog left (J2 left edge, AIN RC above U1, REF RC below, U4 5VA under it), MCU+J3/J4 right, power along bottom (J1→F1/D2/D1→U3→U5). No courtyard overlaps.)
- routing: done (Rerouted from scratch: analog hand-drawn + locked (AIN pair, Kelvin REFP/REFN from NT1/NT2, EXC+ 0.5 mm, SIG pair jumps on B.Cu at J2), GND pour B.Cu + 27 stitching vias, rest autorouted. 0 unconnected.)
- fab: done (JLC files in fab/jlc-20261202 (gerbers zip, CPL, BOM). J1-J4 have no LCSC code: hand-solder or add codes.)

## Now and next

Firmware written (firmware/loadcell/main.c, not compiled yet). Bench procedure written (firmware/loadcell/BENCH_TEST.md): the engineer runs it on the built board. Next: the engineer saves the board, then re-run design_report; analyse the bench logs (CSV and `n` noise reports) when the engineer sends them.

## Open issues

- Firmware: never set PA7 as SPI MOSI (it is NC; SPI1 RX-only or bit-bang).

## The engineer's preferences

- Keep their hand edits to the schematic: fold them in, never redraw over them.
