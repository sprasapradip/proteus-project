# Three-phase SPWM inverter with V/f control

The control half of a variable frequency drive for a three-phase induction motor: sinusoidal PWM for the three legs of a 2-level inverter, a V/f law with low-speed boost, accel and decel ramps, reversal, third-harmonic injection, DC-bus regeneration handling and a hardware fault trip. A small three-phase water pump on a VFD is a common upgrade in Nepal, and this is how the inside of that drive works.

![wiring](images/wiring.png)

## Power stage

```
             +Vdc (311 V from 230 V via bridge + 470 µF)
              │          │          │
           ┌─ Q1      ┌─ Q3      ┌─ Q5          IR2104 per leg:
  IR2104 U ┤        V ┤        W ┤               IN  = PWM from the Uno
           └─ Q2      └─ Q4      └─ Q6           SD  = D8 (all three)
              │          │          │            built-in 520 ns dead time
             −Vdc ── 0.05 Ω shunt ──┘            bootstrap 1 µF + UF4007
                U          V          W  → motor
```

- Each leg: one PWM input into an IR2104 (or IR2184) half-bridge driver. The driver makes the complementary high/low signals, adds 520 ns of dead time and locks out shoot-through. SD on all three drivers comes from D8.
- IGBTs (IRGB4062 or similar) for a 230 V motor, or MOSFETs for a low-voltage test motor (24–48 V bus, which I recommend for the first build).
- The DC-link shunt feeds a fast comparator to the FAULT input (D7), and an op-amp (0.2 V/A) to A2.

## Pins

| Pin | Signal |
|---|---|
| D6 (OC0A), D9 (OC1A), D11 (OC2A) | PWM legs U, V, W |
| D8 | Driver SD, high = enabled |
| D7 | FAULT in, active low (desaturation / over-current comparator) |
| D2 | RUN switch, low = run |
| D4 | DIR switch, low = reverse |
| A0 | Speed pot, 0–60 Hz |
| A1 | DC bus, 100:1 divider (311 V → 3.11 V) |
| A2 | DC-link current, 0.2 V/A |
| A3 | Fault reset button |
| D12, D13 | Fault LED, run LED |

## How it works

**One carrier for three legs.** Timers 0, 1 and 2 all run 8-bit fast PWM with prescaler 8, so 7.81 kHz at 0.5 µs per count. GTCCR's TSM bit holds all prescalers while the timers are set up, then starts them together, so every leg switches on the same carrier and the line voltages are clean.

**Sine by DDS.** The Timer1 overflow interrupt (once per carrier period) adds an increment to a 32-bit phase accumulator. The increment is f × 2³² / f_carrier, so the frequency resolution is 1.8 µHz. The top 8 bits index a 256-entry sine table. V and W are read 85 steps (120°) behind each other. Reversal swaps the order.

**Third-harmonic injection.** Adding sin(3θ)/6 to all three legs leaves the line-to-line voltages untouched, because it's the same in each leg, but flattens each leg's peak to 0.866. So the modulation index can go to 2/√3 = 1.155 without overmodulating: 15.5 % more motor voltage from the same DC bus. Send `t` to toggle it.

**V/f.**

  m = (boost + (1 − boost)·f / 50 Hz) · m_max  for f ≤ 50 Hz,  m = m_max above

with boost = 5 % (for stator resistance at low speed) and m_max = 1.0, or 1.155 with injection. m = 1 is scaled to 128 ± 123 counts, the swing the duty limits allow, so nothing clips. Without that scaling the test saw injection give only ×1.09 and 4.5 % of 3rd harmonic leaking into the line voltage.

**Minimum pulse.** Duty is limited to 4..251, so no gate pulse is shorter than 2 µs, four times the driver's dead time. Shorter pulses never switch the transistor fully and just heat it.

**Ramps and reversal.** 10 Hz/s up and down. A direction change ramps to 0 first, then up the other way.

**Regeneration.** While decelerating, the motor feeds energy back into the DC bus. If Vdc rises above 1.15 × nominal (358 V) the decel ramp holds until it drops again, so you don't need a brake chopper for gentle stops.

**Protection.**

| Condition | Action |
|---|---|
| FAULT input low | Pin-change interrupt drops SD and the PWM in microseconds. Latched |
| DC-link current > 15 A | Trip |
| Vdc > 1.25 × nominal / < 0.7 × nominal | Trip |
| Reset | A3 button, only with RUN off and FAULT clear |

## Files

| File | What it is |
|---|---|
| `firmware/spwm_vf_inverter/spwm_vf_inverter.ino` | Firmware |
| `firmware/build/spwm_vf_inverter.hex` | HEX |
| `test/sim_test.c` | Simulator test: DFT of the three duty waveforms, protections |

## Building it in Proteus

1. `ARDUINO UNO` with the HEX. Speed pot (`POT-HG`) on A0. On A1 and A2, pots set to 3.11 V and 0.2 V.
2. RUN and DIR: `SW-SPST` to GND on D2 and D4. FAULT on D7: a button to GND. Reset on A3: a button to GND.
3. Put the `OSCILLOSCOPE` on D6, D9 and D11. The duty of each changes sinusoidally, with 120° between them.
4. To see the sine itself, put an RC low-pass on each PWM pin (10k + 100 nF, corner 160 Hz) and scope the capacitor voltages. You get three 50 Hz sines 120° apart.
5. For the full drive, Proteus has `IR2104`, `IRF540` MOSFETs and a `MOTOR-AC` / induction motor model. Use a 48 V DC bus for the first runs.
6. `VIRTUAL TERMINAL` at 115200 for the status lines. Type `t` for third-harmonic injection.

## Status output

Real lines from the test:

```
VF,t=6.00,fref=49.97,f=49.97,m=0.969,Vdc=311,I=0.98,thi=0,hold=0,state=RUN
VF,t=40.00,fref=9.97,f=49.97,m=0.969,Vdc=373,I=0.98,thi=0,hold=1,state=RUN
TRIP,gate fault input
```

`m` is shown after scaling to the duty range: 0.969 = 123/127 is full voltage.

## Tested

The test reads the three duty registers every 250 µs and runs a DFT on them. It also watches the U-leg pin and the SD pin. All 30 checks pass:

| Check | Result |
|---|---|
| Ramp after 2 s | 21.8 Hz (10 Hz/s plus start-up) |
| Output at 50 Hz | 49.97 Hz, leg amplitude 123.3 counts, balanced to 0.1 |
| Phase spacing | V lags U 119.6°, W lags V 120.9° |
| V/f at 25 Hz | 64.4 counts (64.6 expected) |
| Third-harmonic injection | Line voltage ×1.151 (1.155), 3rd harmonic in each leg 16 %, line to line 0.00 %, peak duty 251 (no clip) |
| Reversal | 49.97 Hz with V leading U by 119.4° |
| Vdc 373 V while decelerating | Frequency held at 50 Hz, then decel to 10 Hz once Vdc is normal |
| FAULT input | SD low within 250 µs, latched, reset refused while RUN is on |
| Over-current, under-voltage | Trip |

The pulse width is checked at register level (every duty 4..251). Real fast PWM double-buffers OCRx, so a new duty starts at the next period. simavr 1.6 applies it at once, which makes sliver pulses the real chip never produces, so measuring the pin width there would test the simulator, not the firmware. simavr 1.6 also can't emulate phase-correct PWM: its overflow interrupt fires about 90 times too often, which is why this design uses fast PWM and drivers with built-in dead time.

## Six-output variant (IR2110, firmware dead time)

With IR2110 drivers (separate HIN/LIN, no dead time) you need complementary signals with dead time from the micro. Use phase-correct PWM (WGM 1) and drive the low side from the B channel inverted, with OCRxB = OCRxA + dead counts. Phase-correct PWM is symmetric, so the gap appears at both edges. The pins are then U D6/D5, V D9/D10 and W D11/D3. This runs correctly on real hardware and in Proteus but not in simavr 1.6, so the version in this folder is the IR2104 one that can be tested.

## Ideas to continue

- Space vector PWM. It's equivalent to min-max injection and gives the same 15.5 % at lower switching loss in two-phase clamped variants.
- Slip compensation from the DC-link current.
- Sensorless field-oriented control. That needs phase currents and a faster MCU (STM32G4, dsPIC33).

## References

- N. Mohan, T. Undeland, W. Robbins, *Power Electronics: Converters, Applications and Design*, ch. 8 (sinusoidal PWM, third-harmonic injection).
- B. K. Bose, *Modern Power Electronics and AC Drives*, ch. 7 (V/f control, boost, regeneration).
- International Rectifier AN-978, HV floating MOS-gate driver ICs (bootstrap design for IR2104/IR2110).
