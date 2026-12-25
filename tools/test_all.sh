#!/usr/bin/env bash
# Runs every simulator test against freshly built firmware.
#   sudo apt-get install gcc-avr avr-libc binutils-avr simavr libsimavr-dev libelf-dev
set -euo pipefail
R="$(cd "$(dirname "$0")/.." && pwd)"
B="$R/tools/build_firmware.sh"
P="$R/projects"
OUT="$R/.cache/test-build"
mkdir -p "$OUT"
FAILED=()

run() {  # name, test.c, elf, [extra args]
  local name="$1" src="$2" elf="$3"; shift 3
  echo; echo "################ $name"
  gcc -O1 -I "$R/tools/sim" "$src" -o "$OUT/$name.bin" -lsimavr -lelf -lm
  if ! "$OUT/$name.bin" "$elf" "$@"; then FAILED+=("$name"); fi
}

T="$P/07-traffic-light-controller"
SCALE=20 "$T/tools/build_hex.sh" >/dev/null
SCALE=20 SITE=5 "$T/tools/build_hex.sh" >/dev/null
FAULT_TEST=1 "$T/tools/build_hex.sh" >/dev/null
run traffic-split    "$T/test/sim_test.c" "$T/firmware/build/traffic_controller_site01_sim_x5.elf"
run traffic-opposing "$T/test/sim_test.c" "$T/firmware/build/traffic_controller_site05_sim_x5.elf" opposing
run traffic-fault    "$T/test/sim_test.c" "$T/firmware/build/traffic_controller_site01_faulttest.elf" fault

G="$P/06-gas-smoke-detector-gsm"
"$B" "$G/firmware/gas_detector/gas_detector.ino" "$OUT/gas.hex" \
     -DTIME_SCALE_PERCENT=10 '-DALERT_PHONE_1="+9779800000000"' >/dev/null
run gas-detector "$G/test/sim_test.c" "$OUT/gas.elf"

W="$P/08-water-tank-level-controller"
"$B" "$W/firmware/water_level_controller/water_level_controller.ino" "$OUT/water.hex" \
     -DTIME_SCALE_PERCENT=10 >/dev/null
run water-level "$W/test/sim_test.c" "$OUT/water.elf"

S="$P/09-smart-street-light"
"$B" "$S/firmware/smart_street_light/smart_street_light.ino" "$OUT/street.hex" \
     -DTIME_SCALE_PERCENT=10 -DEVENING_SEC=300 >/dev/null
run street-light "$S/test/sim_test.c" "$OUT/street.elf"

M="$P/10-dc-power-energy-meter"
"$B" "$M/firmware/dc_power_meter/dc_power_meter.ino" "$OUT/meter.hex" >/dev/null
run dc-meter "$M/test/sim_test.c" "$OUT/meter.elf"

X="$P/11-wind-turbine-controller"
"$B" "$X/firmware/wind_turbine_controller/wind_turbine_controller.ino" "$OUT/turbine.hex" \
     -DTIME_SCALE_PERCENT=10 >/dev/null
run wind-turbine "$X/test/sim_test.c" "$OUT/turbine.elf"

X="$P/12-wind-vane-yaw-control"
"$B" "$X/firmware/wind_vane_yaw/wind_vane_yaw.ino" "$OUT/vane.hex" -DTIME_SCALE_PERCENT=10 >/dev/null
run wind-vane-yaw "$X/test/sim_test.c" "$OUT/vane.elf"

X="$P/13-smart-parking-system"
"$B" "$X/firmware/smart_parking/smart_parking.ino" "$OUT/parking.hex" >/dev/null
run smart-parking "$X/test/sim_test.c" "$OUT/parking.elf"

X="$P/14-railway-level-crossing"
"$B" "$X/firmware/level_crossing/level_crossing.ino" "$OUT/crossing.hex" -DTIME_SCALE_PERCENT=10 >/dev/null
run level-crossing "$X/test/sim_test.c" "$OUT/crossing.elf"

X="$P/15-vehicle-speed-detector"
"$B" "$X/firmware/speed_detector/speed_detector.ino" "$OUT/speed.hex" >/dev/null
run speed-detector "$X/test/sim_test.c" "$OUT/speed.elf"

# ---- projects 16-35
X="$P/16-power-quality-analyzer"
"$B" "$X/firmware/power_quality_analyzer/power_quality_analyzer.ino" "$OUT/pq.hex"  >/dev/null
run 16-pq "$X/test/sim_test.c" "$OUT/pq.elf"

X="$P/17-mppt-solar-charge-controller"
"$B" "$X/firmware/mppt_charge_controller/mppt_charge_controller.ino" "$OUT/mppt.hex" -DTIME_SCALE_PERCENT=5 -DBATTERY_AH=2 >/dev/null
run 17-mppt "$X/test/sim_test.c" "$OUT/mppt.elf"

X="$P/18-dc-motor-pid-autotune"
"$B" "$X/firmware/motor_pid_autotune/motor_pid_autotune.ino" "$OUT/pid.hex"  >/dev/null
run 18-pid "$X/test/sim_test.c" "$OUT/pid.elf"

X="$P/19-three-phase-spwm-vf-inverter"
"$B" "$X/firmware/spwm_vf_inverter/spwm_vf_inverter.ino" "$OUT/spwm.hex"  >/dev/null
run 19-spwm "$X/test/sim_test.c" "$OUT/spwm.elf"

X="$P/20-idmt-overcurrent-relay"
"$B" "$X/firmware/overcurrent_relay/overcurrent_relay.ino" "$OUT/idmt.hex"  >/dev/null
run 20-idmt "$X/test/sim_test.c" "$OUT/idmt.elf"

X="$P/21-ufls-rocof-relay"
"$B" "$X/firmware/ufls_rocof_relay/ufls_rocof_relay.ino" "$OUT/ufls.hex" -DTIME_SCALE_PERCENT=10 >/dev/null
run 21-ufls "$X/test/sim_test.c" "$OUT/ufls.elf"

X="$P/22-transformer-differential-relay"
"$B" "$X/firmware/transformer_diff_relay/transformer_diff_relay.ino" "$OUT/diff87.hex"  >/dev/null
run 22-diff87 "$X/test/sim_test.c" "$OUT/diff87.elf"

X="$P/23-apfc-relay"
"$B" "$X/firmware/apfc_relay/apfc_relay.ino" "$OUT/apfc.hex" -DTIME_SCALE_PERCENT=10 >/dev/null
run 23-apfc "$X/test/sim_test.c" "$OUT/apfc.elf"

X="$P/24-bms-4s-lifepo4"
"$B" "$X/firmware/bms_4s_lifepo4/bms_4s_lifepo4.ino" "$OUT/bms.hex" -DCAP_AH=0.05 -DTIME_SCALE_PERCENT=1 >/dev/null
run 24-bms "$X/test/sim_test.c" "$OUT/bms.elf"

X="$P/25-synchro-check-relay"
"$B" "$X/firmware/synchro_check/synchro_check.ino" "$OUT/synchro.hex"  >/dev/null
run 25-synchro "$X/test/sim_test.c" "$OUT/synchro.elf"

X="$P/26-motor-protection-relay"
"$B" "$X/firmware/motor_protection_relay/motor_protection_relay.ino" "$OUT/mpr-fast.hex" -DTAU_H_S=20 -DSTART_WINDOW_S=60 >/dev/null
"$B" "$X/firmware/motor_protection_relay/motor_protection_relay.ino" "$OUT/mpr-real.hex" -DSTART_WINDOW_S=60 >/dev/null
run 26-motor-protection "$X/test/sim_test.c" "$OUT/mpr-fast.elf" "$OUT/mpr-real.elf"

X="$P/27-micro-hydro-elc"
"$B" "$X/firmware/micro_hydro_elc/micro_hydro_elc.ino" "$OUT/elc.hex"  >/dev/null
run 27-elc "$X/test/sim_test.c" "$OUT/elc.elf"

X="$P/28-distance-protection-mho"
"$B" "$X/firmware/distance_relay_mho/distance_relay_mho.ino" "$OUT/mho.hex"  >/dev/null
run 28-mho "$X/test/sim_test.c" "$OUT/mho.elf"

X="$P/29-dsp-filter-lab"
"$B" "$X/firmware/dsp_filter_lab/dsp_filter_lab.ino" "$OUT/dsp.hex"  >/dev/null
run 29-dsp "$X/test/sim_test.c" "$OUT/dsp.elf"

X="$P/30-generator-avr"
"$B" "$X/firmware/generator_avr/generator_avr.ino" "$OUT/avr-gen.hex"  >/dev/null
run 30-avr-gen "$X/test/sim_test.c" "$OUT/avr-gen.elf"

X="$P/31-nilm-load-disaggregation"
"$B" "$X/firmware/nilm_baseline/nilm_baseline.ino" "$OUT/nilm.hex"  >/dev/null
run 31-nilm "$X/test/sim_test.c" "$OUT/nilm.elf"

X="$P/32-feeder-fault-locator"
"$B" "$X/firmware/feeder_fault_locator/feeder_fault_locator.ino" "$OUT/fault-locator.hex"  >/dev/null
run 32-fault-locator "$X/test/sim_test.c" "$OUT/fault-locator.elf"

X="$P/33-islanding-detection"
"$B" "$X/firmware/anti_islanding/anti_islanding.ino" "$OUT/islanding.hex"  >/dev/null
run 33-islanding "$X/test/sim_test.c" "$OUT/islanding.elf"

X="$P/34-battery-soc-soh-ekf"
"$B" "$X/firmware/battery_ekf/battery_ekf.ino" "$OUT/ekf-nmc.hex" -DSIM_X=200 -DCHEM_NMC >/dev/null
"$B" "$X/firmware/battery_ekf/battery_ekf.ino" "$OUT/ekf-lfp.hex" -DSIM_X=200 >/dev/null
run 34-battery-ekf "$X/test/sim_test.c" "$OUT/ekf-nmc.elf" "$OUT/ekf-lfp.elf"

X="$P/35-arc-fault-detection"
"$B" "$X/firmware/afdd_baseline/afdd_baseline.ino" "$OUT/afdd.hex"  >/dev/null
run 35-afdd "$X/test/sim_test.c" "$OUT/afdd.elf"


echo; echo "################ site-01 (controller, fault, countdown link + display)"
if ! "$R/sites/site-01-narayangarh-pulchowk/tools/test.sh" > "$OUT/site01.log" 2>&1 \
   || ! grep -q "SITE 1: ALL TESTS PASSED" "$OUT/site01.log"; then FAILED+=("site-01"); fi
grep -E "^\[|^  |Result|SITE 1" "$OUT/site01.log" || true

echo
if [ ${#FAILED[@]} -eq 0 ]; then
  echo "ALL SIMULATOR TESTS PASSED"
else
  echo "FAILED: ${FAILED[*]}"
  exit 1
fi
