# Proteus projects

[![firmware](https://github.com/sprasapradip/proteus-project/actions/workflows/firmware.yml/badge.svg)](https://github.com/sprasapradip/proteus-project/actions/workflows/firmware.yml)
![Proteus 8](https://img.shields.io/badge/Proteus-8.x-0b7a75)
![Arduino Uno](https://img.shields.io/badge/Arduino-Uno%20%2F%20ATmega328P-00979D)
![Projects](https://img.shields.io/badge/projects-37-1f6feb)
![License](https://img.shields.io/badge/license-All%20rights%20reserved-d62828)

Electronics projects I've designed and simulated in Proteus. They start with my first power supply and op-amp circuits from 2023 and go up to firmware for real installations, like the traffic controller for 8 junctions. Every microcontroller project comes with its source, a ready HEX file for Proteus, wiring diagrams and an automatic simulator test.

I'm Pradip Subedi, an electrical engineering student from Nepal. Most of these projects solve problems I actually see around me: water tanks on every roof, load shedding, LPG in every kitchen, junctions with no signals, windy ridges with no grid, and growing city roads that need parking, safe rail crossings and slower traffic.

## Projects

| # | Project | What's inside | Status |
|---|---|---|---|
| 01 | [5 V regulated power supply](projects/01-5v-regulated-power-supply) | Transformer, bridge, 7805. Simulation + 2 PCB layouts with 3D view | Schematic, PCB. Capacitor values need fixing (see README) |
| 02 | [Op-amp LED flasher](projects/02-opamp-led-flasher) | LM741 astable, 9 V, PCB | Schematic, PCB |
| 03 | [SCR latch circuit](projects/03-scr-latch-circuit) | Thyristor latch with trigger and reset, metered version | Schematic, PCB |
| 04 | [8051 7-segment display](projects/04-8051-7segment-display) | 80C51 multiplexing 8 digits | Schematic. Firmware missing |
| 05 | [LED matrix scrolling display](projects/05-led-matrix-scrolling-display) | Arduino + MAX7219 chain, MD_Parola, serial message input | Runs in Proteus |
| 06 | [Gas / smoke detector with SMS](projects/06-gas-smoke-detector-gsm) | MQ-2, MQ-3, SIM900, exhaust fan, gas valve servo | Firmware v2, tested |
| 07 | [Traffic light controller, 8 sites](projects/07-traffic-light-controller) | 4-way junction, conflict monitor, pedestrian, night, emergency, field install guide. Per-junction folders in [sites/](sites) | Firmware v2, tested |
| 08 | [Water tank level controller](projects/08-water-tank-level-controller) | 4-level probes, sump dry-run, no-rise and max-run protection, LCD | New, tested |
| 09 | [Smart street light](projects/09-smart-street-light) | LDR + PIR, dusk/dawn filtering, motion boost, late-night dimming | New, tested |
| 10 | [DC power & energy meter](projects/10-dc-power-energy-meter) | V, A, W, Wh, CSV log, OV/OC/short/low-battery cut-off | New, tested |
| 11 | [Wind turbine controller](projects/11-wind-turbine-controller) | Wind speed, rpm, battery; dump-load diversion; fail-safe brake on storm / over-speed | New, tested |
| 12 | [Wind vane + yaw control](projects/12-wind-vane-yaw-control) | 16-point vane, vector-averaged direction, yaw motor with cable-twist limit | New, tested |
| 13 | [Smart parking system](projects/13-smart-parking-system) | Per-slot sensors, entry/exit barriers, live slot map, never closes on a car | New, tested |
| 14 | [Railway level crossing](projects/14-railway-level-crossing) | Both directions, two trains at once, long trains, gateman key, stuck-sensor fault | New, tested |
| 15 | [Vehicle speed detector v2](projects/15-vehicle-speed-detector) | Speed, direction, length and class, tailgating, big speed display, 85th percentile stats, EEPROM violation log, PIN-protected settings, survey report. Live browser demo for Kathmandu, Pokhara, Chitwan and Hetauda | New, tested |

### Power systems, power electronics and DSP (16–30)

Graduate-level projects. Each one comes with a closed-loop or waveform-level simulator test of its own physics, and a README covering the theory, the design decisions, the bugs the tests caught, and references.

| # | Project | What's inside | Status |
|---|---|---|---|
| 16 | [Power quality analyzer](projects/16-power-quality-analyzer) | Frequency-locked sampling, V/I rms, P/Q/S/pf, harmonics to the 15th, THD, sag/swell/interruption events | Tested |
| 17 | [MPPT solar charge controller](projects/17-mppt-solar-charge-controller) | Synchronous buck, P&O and incremental conductance, global scan for partial shading, 3-stage LiFePO4 charging | Tested |
| 18 | [DC motor PID with autotune](projects/18-dc-motor-pid-autotune) | Step identification, relay autotune (Åström–Hägglund), 2-DOF PID, feedforward, anti-windup, bumpless restart | Tested |
| 19 | [Three-phase SPWM V/f inverter](projects/19-three-phase-spwm-vf-inverter) | DDS sine PWM, third-harmonic injection, V/f with boost, ramps, DC bus and desat protection | Tested |
| 20 | [IDMT overcurrent relay](projects/20-idmt-overcurrent-relay) | IEC 60255 and IEEE curves, 50/51 and 50N/51N, thermal reset, event log | Tested |
| 21 | [UFLS + ROCOF relay](projects/21-ufls-rocof-relay) | Period timing, least-squares ROCOF, 4 shedding stages, restoration, loss of signal | Tested |
| 22 | [Transformer differential relay](projects/22-transformer-differential-relay) | 87T with dual-slope bias, 2nd and 5th harmonic restraint, high-set, CT ratio matching | Tested |
| 23 | [APFC relay](projects/23-apfc-relay) | 6 capacitor steps, FIFO switching, discharge lockout, harmonics-aware fallback | Tested |
| 24 | [4S LiFePO4 BMS](projects/24-bms-4s-lifepo4) | Cell protections, passive balancing, coulomb counting, capacity learning, SoH | Tested |
| 25 | [Synchro-check relay + auto-synchroniser](projects/25-synchro-check-relay) | Slip, angle and ΔV windows, breaker-time compensation, governor and AVR pulses, dead bus | Tested |
| 26 | [Motor protection relay](projects/26-motor-protection-relay) | Symmetrical components, IEC 60255-149 thermal model, phase loss, stall, dry pump, starts per hour | Tested |
| 27 | [Micro-hydro ELC](projects/27-micro-hydro-elc) | Triac ballast with a linearised power curve, PI on frequency, runaway dump, overload alarm | Tested |
| 28 | [Distance protection, mho](projects/28-distance-protection-mho) | 3 zones, phase-comparator mho, memory polarisation, load blinder | Tested |
| 29 | [DSP filter lab](projects/29-dsp-filter-lab) | FIR, IIR notch, Butterworth biquads, moving average in fixed point, numpy design script | Tested |
| 30 | [Generator AVR](projects/30-generator-avr) | Cascaded voltage / field current PI, soft start, V/Hz, OEL (IEEE C50.13), loss of sensing | Tested |

### Open research projects (31–35)

Working, tested baselines that are meant to be continued: a thesis topic, a final-year project or a lab assignment. Each test reproduces the method's known failure cases honestly, and each README ends with the open problems and where to start on them.

| # | Project | Baseline | Where it fails (shown by the tests) |
|---|---|---|---|
| 31 | [NILM load disaggregation](projects/31-nilm-load-disaggregation) | Event detection on P, Q, I₃ and nearest-neighbour classification, learning | Identical signatures, simultaneous events, loads under 25 W |
| 32 | [11 kV feeder fault locator](projects/32-feeder-fault-locator) | Reactance, Takagi and load-compensated methods, candidates on every branch | Distributed load, laterals, high-impedance faults |
| 33 | [Anti-islanding](projects/33-islanding-detection) | Passive relays, AFD and Sandia frequency shift | Non-detection zone of each method, THD cost |
| 34 | [Battery EKF: SoC, R0, capacity](projects/34-battery-soc-soh-ekf) | 3-state EKF with sensor offset, R0 from steps, capacity from rest points. Continues 24 | LFP flat curve and hysteresis: confidently wrong |
| 35 | [Arc-fault detection (AFDD)](projects/35-arc-fault-detection) | Shoulders + HF + randomness, IEC 62606 trip windows | Drill on a dimmer (false trip), arc behind an SMPS (missed) |

### AutoCAD Electrical drawing sets (36–37)

Complete electrical design drawing sets as AutoCAD 2018 DXF, with AutoCAD Electrical attributes, cross-references and wire numbers. Each set is generated from its design calculations. An independent checker reads the DXF back, rebuilds the wiring netlist from the geometry and fails on any error, and its `--selftest` proves it catches injected mistakes.

| # | Project | Drawing set | Engineering checked from the drawings |
|---|---|---|---|
| 36 | [Water pumping station 400 V MCC](projects/36-pumping-station-mcc-acade) | 14 sheets: SLD, star-delta / VFD / DOL power, ladder control, PLC I/O, terminal plan, panel GA, BOM, cable schedule | Star-delta phase sequence, interlocks, cross-references, contact numbers against catalogue data, wire numbers, terminals, BOM. Cable sizing, voltage drop and disconnection to IEC 60364 (81 checks) |
| 37 | [11/0.433 kV 500 kVA substation](projects/37-substation-11kv-earthing-acade) | 8 sheets: SLD, HV protection, time-current coordination, earthing layout, site GA, APFC, schedule | IEEE 80 earthing recomputed from the drawn grid (validated against IEEE 80 Annex B), relay grading over the full current range, clearances, separate LV earth (32 checks) |

<p>
  <img src="projects/36-pumping-station-mcc-acade/images/PS-MCC-05.png" width="49%" alt="MCC control ladder">
  <img src="projects/37-substation-11kv-earthing-acade/images/SS-500-04.png" width="49%" alt="substation protection coordination">
</p>

<p>
  <img src="projects/07-traffic-light-controller/images/01_junction_layout.png" width="32%" alt="traffic junction layout">
  <img src="projects/11-wind-turbine-controller/images/wiring.png" width="32%" alt="wind turbine controller wiring">
  <img src="projects/08-water-tank-level-controller/images/wiring.png" width="32%" alt="water level controller wiring">
  <img src="projects/01-5v-regulated-power-supply/images/reference-schematic.png" width="32%" alt="5 V power supply schematic">
  <img src="projects/19-three-phase-spwm-vf-inverter/images/wiring.png" width="32%" alt="three-phase inverter wiring">
  <img src="projects/30-generator-avr/images/wiring.png" width="32%" alt="generator AVR wiring">
</p>

## Repository layout

```
proteus-project/
├── projects/
│   └── NN-project-name/
│       ├── README.md          what it does, how to run it, design notes
│       ├── proteus/           .pdsprj files (and anything they load)
│       ├── firmware/
│       │   ├── <sketch>/      Arduino source (+ libs.txt if it needs libraries)
│       │   └── build/         ready HEX files for Proteus or a real board
│       ├── images/            wiring diagrams and schematics (PNG)
│       └── test/sim_test.c    simulator test
├── sites/
│   └── site-NN-city-landmark/ one real junction: layout, site firmware + HEX, Proteus,
│                              timing plan, bill of materials, commissioning checklist
├── tools/
│   ├── build_firmware.sh      sketch -> HEX, pinned Arduino core and libraries
│   ├── build_all.sh           rebuilds every HEX in the repo
│   ├── test_all.sh            runs every simulator test
│   ├── make_diagrams.py       redraws the PNG diagrams
│   ├── sim/simtest.h          small simavr helper the tests share
│   └── cad/                   DXF drawing library + DXF reader / netlist checker (projects 36-37)
└── .github/workflows/         CI: build everything and run the tests on every push
```

## Getting started

You need Proteus 8 (8.13 or newer recommended) from [Labcenter](https://www.labcenter.com/).

```bash
git clone https://github.com/sprasapradip/proteus-project.git
```

For an analog project (01 to 04), open the `.pdsprj` in its `proteus/` folder and press Run.

For an Arduino project (05 to 15), open the project's README. Either the `.pdsprj` already points at the HEX, or the README tells you which HEX to put in the Arduino's **Program File** property. The `_sim_x5` / `_sim_x10` HEX files run the long timers faster, so a demo doesn't take 20 minutes.

Projects 16 to 35 don't ship a `.pdsprj`. Each README has a "Building it in Proteus" section listing the parts (`ARDUINO UNO`, `VSINE` sources for the CT/PT signals, `VIRTUAL TERMINAL`, scope) and the values to set. Several of them need a plant that Proteus can't co-simulate with the firmware (a generator's inertia, an islanded RLC load, a battery), so their closed-loop behaviour is checked in the simulator test instead.

To flash a real board:

```bash
avrdude -p m328p -c arduino -P /dev/ttyUSB0 -b 115200 -U flash:w:projects/08-water-tank-level-controller/firmware/build/water_level_controller.hex:i
```

You can also open the `.ino` in the Arduino IDE and upload it as usual.

## Building and testing without the Arduino IDE

On Linux or WSL:

```bash
sudo apt-get install gcc-avr avr-libc binutils-avr simavr libsimavr-dev libelf-dev
tools/build_all.sh     # rebuild every HEX
tools/test_all.sh      # run every simulator test
```

The tests load the real compiled firmware into simavr (an AVR simulator), drive the inputs on a timeline (switches, sensor voltages, a PIR), and check the outputs every millisecond. From project 16 on, the tests also feed the ADC with computed waveforms (mains voltage, CT currents with harmonics, fault phasors) and close the loop through plant models (swing equation, field circuit, buck converter, battery cell, RLC island). For the traffic controller that includes checking that two crossing greens never light together. GitHub Actions runs the same two scripts on every push. The badge at the top shows the result.

The Arduino core (1.8.6) and every library are pinned to exact versions in `tools/build_firmware.sh`, so a rebuild next year produces the same firmware.

## About the 2023 files

In October 2026 I cleaned this repo up. I gave every project its own numbered folder with clear file names, and removed the Proteus autosaves, backups, per-PC workspace files and autorouter scratch files. A `.gitignore` now keeps them out. Nothing is really lost: the repo exactly as it was before the cleanup is commit [`7db3a51`](https://github.com/sprasapradip/proteus-project/tree/7db3a51), and `git checkout 7db3a51` brings it all back.

## License

Copyright (c) 2023-2026 Pradip Subedi. **All rights reserved.**

This is not open source. You can look at it here on GitHub, but you may not copy, modify, flash, install, sell or reuse any part of it (code, firmware, Proteus files, PCB layouts, diagrams or documentation) without my written permission. See [LICENSE](LICENSE) for the full terms.

Third-party libraries and models used by these projects keep their own licenses. They're listed in [THIRD-PARTY-NOTICES.md](THIRD-PARTY-NOTICES.md).

If you want to use something from here for study, a product or an installation, ask me first through GitHub. I'm usually happy to talk about it.

## Author 

Pradip Subedi ([@sprasapradip](https://github.com/sprasapradip)), electrical engineering student, Nepal.

For project work, licensing or questions, open an issue on this repo.
