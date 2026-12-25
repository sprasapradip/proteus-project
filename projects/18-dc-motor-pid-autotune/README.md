# DC motor speed control: PID with auto-tuning

A 100 Hz speed controller for a brushed DC motor with a quadrature encoder. It tunes itself in about 2 seconds. First an open-loop step identifies a first-order model of the motor. Then a relay-feedback test (Åström–Hägglund) finds the loop's ultimate gain and period, and the PID gains follow from a tuning rule. It's the standard lab experiment in a control systems course, done on an ordinary Arduino Uno, with the details that make it work on a real motor: speed measurement that stays accurate at low speed, feedforward, anti-windup and a bumpless start.

![wiring](images/wiring.png)

## Hardware

| Pin | Connection |
|---|---|
| D2 (INT0) | Encoder A (100 lines), 10k pull-up |
| D4 | Encoder B |
| D9 | PWM 20 kHz (Timer1, 800 steps) to the H-bridge enable / PWM input |
| D7, D8 | H-bridge IN1, IN2 (direction) |
| D0/D1 | Serial 115200 |

L298N works for motors up to 2 A. For bigger ones use a BTS7960 (IBT-2) module: tie R_EN and L_EN high, and put D9 into an AND gate with D7 / D8 for RPWM / LPWM.

## How it works

**Speed (M/T method).** The INT0 interrupt counts encoder A edges (B gives the direction) and stores the time of the last edge. Every 10 ms:

  rpm = (n / PPR) / (t_last_edge − t_previous_last_edge) × 60

This measures over a whole number of edges instead of a fixed window. At 300 rpm a 10 ms window holds only 5 edges, so counting gives ±20 % steps, while the M/T method stays within about 0.1 %. With no edge in the current period, the estimate is limited to "at most one edge since the last one", so a stopping motor reads down smoothly. After 100 ms with no edges the speed is zero.

**Controller (2 degrees of freedom).**

  u = Kff·r + Ka·dr/dt + Kp·e + I − D

- **Feedforward.** Kff·r is the voltage this speed needs and Ka·dr/dt is the extra voltage to accelerate, both from the identified model. The PID only corrects what the model gets wrong.
- **D on the measurement, filtered.** D = Kd·dy/dt through a first-order filter with Td/8, so setpoint changes don't kick it.
- **Back-calculation anti-windup.** When u saturates, the integrator bleeds by (u_sat − u)·dt/Tt, with Tt = √(Ti·Td).
- **Integrator held while the setpoint ramps** (6000 rpm/s). Without this, the start-up lag (static friction, the current rise) collects in the integral and comes out as 6.5 % overshoot at the end of the ramp. The test caught it.
- **Bumpless start.** Entering RUN resets the D filter, the previous measurement and the integral. Without it the first run after a tune gave a derivative kick that briefly reversed the motor. The test caught that too.

**Auto-tune.**

1. Stop the motor, then apply about 50 % open loop for 1.2 s, logging the speed every 10 ms. A first-order fit gives K = final speed / u and τ = time to 63 %. Then Kff = 1/K and Ka = τ/K.
2. Relay feedback: u = u₀ ± d with u₀ = Kff·r and hysteresis ε = 1 % of r. The loop settles into a limit cycle at the ultimate period Tu. After two settling cycles, four are averaged for Tu and the amplitude a. The describing function of a relay with hysteresis gives:

  Ku = 4d / (π·√(a² − ε²))

3. Gains from Ku and Tu, with Ki = Kp/Ti and Kd = Kp·Td:

| Rule (`r1`..`r3`) | Kp | Ti | Td |
|---|---|---|---|
| 1 Ziegler–Nichols | 0.6 Ku | Tu/2 | Tu/8 |
| 2 Some overshoot (default) | 0.33 Ku | Tu/2 | Tu/3 |
| 3 No overshoot | 0.2 Ku | Tu/2 | Tu/3 |

Everything is saved in EEPROM.

## Commands

| Send | Does |
|---|---|
| `s1500` / `s-800` | Speed setpoint in rpm |
| `t` | Auto-tune at the current setpoint (1500 rpm if stopped) |
| `r1` `r2` `r3` | Tuning rule for the next tune |
| `g` | Print gains |
| `x` | Stop |

Telemetry every 50 ms: `PID,t_ms,setpoint,rpm,u_pct,mode`. Paste it into a spreadsheet or the Arduino Serial Plotter.

## Files

| File | What it is |
|---|---|
| `firmware/motor_pid_autotune/motor_pid_autotune.ino` | Firmware (needs EEPROM, see `libs.txt`) |
| `firmware/build/motor_pid_autotune.hex` | HEX |
| `test/sim_test.c` | Closed-loop test with a DC motor and encoder model |

## Building it in Proteus

1. `ARDUINO UNO` with the HEX, `L298` driver, and `MOTOR-ENCODER` (Proteus has a DC motor with a built-in encoder). Set the encoder to 100 pulses per revolution, the motor to 12 V and no-load speed about 3000 rpm.
2. Encoder A to D2, B to D4. L298 ENA to D9, IN1 to D7, IN2 to D8. Use a 12 V supply for the motor.
3. `VIRTUAL TERMINAL` at 115200. Type `t` and press Enter, wait for `TUNE,done`, then `s1500`.
4. Watch D9 and encoder A on the `OSCILLOSCOPE`. During the relay test the PWM flips between u₀ ± 30 % in a steady rhythm. That limit cycle is the ultimate period.

## Tested

The test simulates the motor every 25 µs:

  L·di/dt = V − R·i − Ke·ω    J·dω/dt = Kt·i − B·ω − Tc·sgn ω − T_load

with 12 V, R = 2 Ω, L = 2 mH, Kt = Ke = 0.0382, J = 1×10⁻⁴ kg·m², Coulomb friction 5 mN·m and static friction. From these, τm = J·R/(Kt·Ke) = 0.137 s. The test generates the A/B quadrature signals from the shaft angle. Real auto-tune output:

```
TUNE,model,K=28.170,tau=0.155,Kff=0.03550,Ka=0.005502
TUNE,relay,u0=53.2,d=30.0
TUNE,done,Ku=0.55489,Tu=0.0600,a=70.5
GAINS,Kp=0.18312,Ki=6.10384,Kd=0.003662,Kff=0.03550,Ka=0.005502,rule=2
```

The identified τ = 0.155 s is the mechanical 0.137 s plus the electrical time constant and the measurement delay, as expected.

| Check | Result |
|---|---|
| Step 0 → 1500 rpm | Overshoot 1.3 %, 2 % settling 0.28 s, steady error 0.12 % |
| Load step of 22 % of stall torque | Dip 4.7 %, back within 2 % in 0.08 s, no steady error |
| Reverse to −1000 rpm | −1002 rpm |
| Stalled for 2 s, then released | Overshoot 15.6 %, settled in 0.31 s (the integral did not wind up) |
| Re-tuned with the no-overshoot rule | Overshoot 2.2 % |

All 16 checks pass. `TRACE=1` prints the true motor speed after the last step.

## Ideas for a lab or a thesis

- Compare the relay tuning with a model-based design (IMC or pole placement) using the identified K and τ.
- Add a current loop inside the speed loop (cascade). It needs a shunt amplifier on A0.
- Gain scheduling: tune at 500, 1500 and 2500 rpm and interpolate.

## References

- K. J. Åström, T. Hägglund, "Automatic tuning of simple regulators with specifications on phase and amplitude margins", Automatica, 1984.
- K. J. Åström, T. Hägglund, *Advanced PID Control*, ISA, 2006 (anti-windup, 2-DOF, derivative filtering).
- R. C. Kavanagh, "Improved digital tachometer with reduced sensitivity to sensor nonideality" (M/T speed measurement), IEEE Trans. Ind. Electron., 2000.
