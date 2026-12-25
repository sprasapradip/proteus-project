# Motor protection relay (ANSI 49 / 46 / 48 / 50LR / 37 / 66)

A motor protection relay for a 400 V, 11 kW induction motor (full-load current 20 A), such as a borewell pump, a rice mill or a crusher. It measures all three phase currents, splits them into positive and negative sequence, and runs the thermal model that commercial relays use. Most burnt motors in Nepal die from single phasing (a blown fuse or a loose contact on one phase), from overload, or from a pump running dry. This relay catches all three, and stops repeated starts from cooking the winding.

![wiring](images/wiring.png)

## Measurement

| Input | Scale |
|---|---|
| A0, A1, A2: phase currents, CT 30/5 A with burdens on a 2.5 V bias | FLC (20 A) = 212 mV rms at the ADC, so 8 × FLC (a DOL start) still fits |

4800 conversions/s cycle through the three channels, 32 samples per cycle each, and a sliding DFT gives each phase's phasor. Channel k is converted k ticks (k × 208 µs) after channel 0, so its phasor is rotated back by 2πk/(3N), 3.75° per channel. Without that, a perfectly balanced load would show a few percent of negative sequence. With it, the test reads 0.10 %.

**Symmetrical components** (a = 1∠120°):

  I₁ = (Ia + a·Ib + a²·Ic)/3,  I₂ = (Ia + a²·Ib + a·Ic)/3

## Elements

| ANSI | Element | Setting |
|---|---|---|
| 49 | Thermal model (IEC 60255-149) | θ' = (I_eq²/(k·FLC)² − θ)/τ, with I_eq² = I₁² + K₂·I₂², K₂ = 6, k = 1.05. Trip at θ = 100 %, alarm at 95 %. τ = 600 s running, 3τ when stopped (no fan) |
| 49 restart | Restart inhibit after a thermal trip | Until θ < 50 % |
| 46 | Negative sequence (unbalance) | I₂/I₁ > 20 % for 2 s |
| 46 | Phase loss (single phasing) | I₂/I₁ > 40 % for 1 s |
| 48 | Start too long (locked rotor at start) | Current above 1.1 × FLC for more than 10 s |
| 50LR | Running stall / jam | > 3 × FLC for 2 s after the start |
| 37 | Undercurrent (dry-running pump, broken coupling) | 0.1–0.3 × FLC for 5 s |
| 66 | Starts per hour | More than 3 starts in 60 min: next start inhibited |

**Why K₂ = 6.** Negative-sequence current induces double-frequency (100 Hz) currents in the rotor, whose resistance at that frequency is several times higher due to skin effect. So 1 A of I₂ heats the rotor like about √6 A of I₁. A 5 % voltage unbalance gives about 30 % current unbalance on an induction motor, which is why unbalance kills motors.

**Cold trip time.** Solving the thermal equation from θ = 0 gives t = τ·ln(I²/(I² − (k·FLC)²)). At 2 × FLC that's 0.322·τ: 193 s with τ = 600 s.

| Pin | Use |
|---|---|
| D7 | Trip, latched (in series with the contactor coil, normally closed contact) |
| D8 | Thermal alarm |
| D9 | Start inhibit |
| D2 | Reset button (refused while θ > 50 %) |

## Files

| File | What it is |
|---|---|
| `firmware/motor_protection_relay/motor_protection_relay.ino` | Firmware (`TAU_H_S`, `START_WINDOW_S` can be set at build time) |
| `firmware/build/motor_protection_relay.hex` | HEX, τ = 600 s, 60-minute start window |
| `test/sim_test.c` | Test with three-phase phasor currents |

## Building it in Proteus

1. `ARDUINO UNO` with the HEX, `VIRTUAL TERMINAL` at 115200.
2. Three `VSINE` sources on A0, A1, A2: offset 2.5 V, 50 Hz, amplitude 300 mV (1 × FLC), phases 0°, −120° and 120°. The relay reads 20 A each, I₂ ≈ 0.
3. **Single phasing:** set A2's amplitude to 0, and A0/A1 to 520 mV with phases 0° and 180°. It trips on 46 phase loss after about 1 s.
4. **Overload:** raise all three to 600 mV (2 × FLC). The 49 element trips after about 193 s. Build with `-DTAU_H_S=20` to see it in 6.5 s.
5. `LED`s on D7, D8, D9 and a button on D2.

## Output

Real lines from the test:

```
MPR,Ia=19.92,Ib=20.00,Ic=19.99,I1=19.97,I2=0.03,unb=0.2,theta=4.0,state=RUNNING,inhibit=0
TRIP,49 thermal,Ia=40.0,I2/I1=0.1,theta=100.1,t=6.57
TRIP,46 phase loss,Ia=34.6,I2/I1=100.0,theta=38.7,t=3.00
TRIP,46 unbalance,Ia=19.9,I2/I1=25.1,theta=15.1,t=4.02
RUNNING,start_s=3.02
```

## Tested

Currents are generated from phasors, so unbalance and phase loss are exact. The thermal element is tested on a build with τ = 20 s. Start, stall and undercurrent are tested on the real τ = 600 s build, where the thermal element can't get there first.

| Check | Result |
|---|---|
| Balanced full load | 19.94 / 19.92 / 19.98 A, I₁ 19.95 A, unbalance 0.10 % |
| 49 cold, 2 × FLC, τ 20 s | Trip after 6.58 s (formula 6.45 s) |
| Reset after a thermal trip | Refused while hot, restart inhibited, accepted below 50 % |
| Single phasing | 46 phase loss after 1.01 s |
| One phase at 40 % (I₂/I₁ = 25 %) | 46 unbalance after 2.03 s |
| Three DOL starts, 6 × FLC for 3 s | No trip, start time measured 2.9–3.0 s, 4th start inhibited |
| Running stall at 3.5 × FLC | 50LR after 2.02 s |
| Dry pump at 0.2 × FLC | 37 after 5.04 s |
| Locked rotor at 6 × FLC | 48 at 10.12 s |

All 18 checks pass.

The test caught three real bugs:
- **Stale delay timers.** A motor stop makes the three DFT windows see the step at slightly different times, so I₂/I₁ spikes for a few ms. The 46 timer started then wasn't cleared while stopped, and the next start tripped at once on "phase loss".
- **Start detection racing the DFT.** The first reading of a 6× start could fall between 0.5 and 1.5 × FLC, which classed the motor as running and let the stall element trip the start.
- **The first measuring window after reset** produced a false start.

## Ideas to continue

- RTD inputs for stator temperature, to bias the thermal model with what the winding is really at.
- Use I₂ to detect broken rotor bars: motor current signature analysis, looking at sidebands (1 ± 2s)·f.
- Ground fault (50N/51N) from the residual current.

## References

- IEC 60255-149:2013, Functional requirements for thermal electrical relays
- IEEE C37.96-2012, Guide for AC motor protection
- NEMA MG-1, derating for voltage unbalance (and why 1 % voltage unbalance is about 6–10 % current unbalance)
