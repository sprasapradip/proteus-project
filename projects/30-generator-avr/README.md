# Generator automatic voltage regulator (AVR) with limiters

The excitation controller of a synchronous generator, the kind on a diesel set, a micro-hydro unit or a small hydro station. It holds the terminal voltage at 1.0 pu through load changes by controlling the field current, and it carries the limiters and protections that real AVRs need: soft start, V/Hz (under-frequency roll-off), an over-excitation limiter based on the field winding's thermal capability, loss-of-sensing detection, and overvoltage tripping. The test closes the loop around a generator model with a field time constant, magnetic saturation and synchronous reactance.

![wiring](images/wiring.png)

## The machine and the exciter

| | |
|---|---|
| Field supply | One-quadrant IGBT chopper from 80 V DC (PMG or battery), field 10 Ω: ceiling 8 A |
| Field current | 2.0 A at no load, about 4.3 A at full load 0.8 pf |
| Field time constant | T'do ≈ 1 s (open circuit) |
| Saturation | Fröhlich: E = 2x/(1 + x) pu, x = I_f / 2 A |
| Synchronous reactance | X_d = 0.5 pu |

## Sensing

| Input | Scale |
|---|---|
| A0, terminal voltage from a PT | 1.0 pu = 1.0 V rms on a 2.5 V bias. The offset is measured at boot with the machine stopped |
| A1, field current | Shunt amplifier, 0.5 V/A |

The two channels are sampled in turn at 3200/s each. Voltage is **true rms over each actual cycle**, between rising zero crossings interpolated to a fraction of a sample, which also gives the frequency. A fixed 20 ms window would ripple whenever the engine isn't at exactly 50 Hz, which is exactly when the AVR matters. With no zero crossings (start-up, lost PT), it falls back to a 100 ms block rms.

## Control: two cascaded loops

| Loop | Rate | Law |
|---|---|---|
| Outer, voltage | Every cycle (20 ms) | PI: e = V_set − V → field current reference. K_p = 6 A/pu, K_i = 30 A/(pu·s) |
| Inner, field current | 1 kHz | PI: e = I_f,ref − I_f → chopper duty. K_p = K_i = 2.5 /A (pole-zero cancellation of T'do = 1 s, about 50 ms closed loop) |

The inner loop is the reason a modern AVR has a field current regulator. It cancels the slow field time constant, forces the field to ceiling when the voltage drops, and gives the outer loop a fast, linear actuator. The OEL then only has to clamp one variable, the current reference.

## Limiters and protection

| Function | What it does |
|---|---|
| Soft start | When RUN (D4) goes high, V_set ramps from 0 to 1 pu over 4 s: no overshoot at build-up |
| V/Hz | Below 48 Hz, V_set = f/48. This keeps V/f, the flux, near rated in the generator and the step-up transformer, and lets an overloaded engine recover instead of stalling. Field off below 20 Hz |
| OEL | Field heating: H += ((I_f/I_cont)² − 1)·dt with I_cont = 4.7 A. At H = 33.7 the field current is held at I_cont. That one constant reproduces IEEE C50.13's field short-time capability: 209 % for 10 s, 146 % for 30 s, 125 % for 60 s, 113 % for 120 s. Released when H has fallen to half |
| Loss of sensing | V < 0.2 pu while I_f > 1.2 × its no-load value for 0.5 s: field off and alarm. Without it, a blown PT fuse makes the AVR drive the field to ceiling, and the real terminal voltage to 1.5 pu or more |
| Overvoltage | V > 1.2 pu for 1 s: field breaker trip (D7, latched) |

| Pin | Use |
|---|---|
| D3 | Chopper gate, Timer2 PWM 7.8 kHz |
| D4 | RUN (engine at speed) |
| D7 | Field breaker trip |
| D8 | A limiter is active (OEL or V/Hz) |
| D2 | Reset |

## Files

| File | What it is |
|---|---|
| `firmware/generator_avr/generator_avr.ino` | Firmware |
| `firmware/build/generator_avr.hex` | HEX |
| `test/sim_test.c` | Closed loop: field circuit, saturation, X_d, load and frequency |

## Building it in Proteus

1. `ARDUINO UNO` with the HEX, `VIRTUAL TERMINAL` at 115200.
2. A0: `VSINE`, offset 2.5 V, amplitude 1.41 V (1.0 pu), 50 Hz. A1: a `DC` source, 1.0 V (2 A of field).
3. D4 to 5 V through a switch (RUN). D3 to an `IRF540` low-side switch with a freewheel diode across a 10 Ω + 10 H field model (an `INDUCTOR` in series with a `RESISTOR`). Scope the field current.
4. Lower the A0 amplitude to 1.27 V (0.9 pu): the duty rises to drive more field. Raise it to 1.8 V (1.27 pu): the duty drops to zero, and after 1 s the field breaker output trips.
5. Proteus can't model the generator's voltage response to field current, so the closed loop is in the simulator test.

## Output

Real lines from the test:

```
RUN,soft start
AVR,t=8.0,V=1.000,Vset=1.000,f=50.00,If=2.00,Ifref=2.00,duty=25,heat=0.0,lim=-,trip=-
AVR,t=47.5,V=1.000,Vset=1.000,f=50.00,If=7.31,Ifref=7.32,duty=92,heat=21.4,lim=-,trip=-
OEL,limiting If to 4.7
OEL,released
TRIP,loss of sensing,V=0.000,If=5.94
TRIP,overvoltage,V=1.510,If=6.18
```

## Tested

The plant is stepped every millisecond. The chopper duty comes from the OCR2B register, the PT voltage is a sine at the machine's frequency on A0, and the field current goes to A1.

| Case | Result |
|---|---|
| Boot | Offset 511 at standstill (2.5 V) |
| Soft start, no load | V = 1.0011 pu, peak 1.001 pu (no overshoot), I_f = 2.00 A |
| Full load applied | Dip to 0.736 pu (0.735 before the field moves), back within 2 % after 0.56 s, then V = 1.0011 pu at I_f = 4.27 A |
| Full load rejected | Rise to 1.362 pu, no overvoltage trip, back within 2 % after 1.65 s |
| Engine slows to 42 Hz | V = 0.876 pu (set point 0.875), V/Hz flag on, flux 1.043 pu. Back to 1.0015 pu at 50 Hz |
| 1.5 pu load | OEL acts after 25.0 s (C50.13 curve: about 24 s at 155 %). Field held at 4.70 A, V sags to 0.894 pu. Released after cooling |
| PT fuse blows at full load | Field off, terminal voltage peaked at 1.100 pu, breaker not tripped. Restarts after reset |
| Chopper IGBT shorted | Field breaker trips 1.02 s after V passes 1.2 pu, field decays |

All 24 checks pass.

The load rejection case shows a real limit of a one-quadrant chopper. It can only switch the field off and let it decay with T'do; it can't push it down. The voltage rises to 1.36 pu and takes 1.65 s to return. A two-quadrant bridge (or a thyristor bridge in inverting mode) applies negative field voltage and halves that. The first gain setting (K_p 2, K_i 12) took 2.16 s to recover from a load step, and the test caught that too.

## Ideas to continue

- Reactive droop or line-drop compensation, so two generators in parallel share reactive power. It needs the stator current and its phase.
- An under-excitation limiter (UEL) and the capability curve, for a generator on the grid absorbing reactive power.
- A power system stabiliser (PSS2B) using speed deviation, which matters on a grid-connected hydro unit.
- Identify T'do and the saturation curve from an open-circuit field step, and auto-tune the loops from them (as project 18 does for a DC motor).

## References

- IEEE Std 421.5-2016, Recommended practice for excitation system models (ST and DC types, limiters)
- IEEE Std C50.13-2014, Cylindrical-rotor synchronous generators (field short-time capability)
- P. Kundur, *Power System Stability and Control*, ch. 8 (excitation systems)
