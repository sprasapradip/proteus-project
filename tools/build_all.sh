#!/usr/bin/env bash
# Rebuilds every HEX file in the repo. Run from anywhere.
set -euo pipefail
R="$(cd "$(dirname "$0")/.." && pwd)"
B="$R/tools/build_firmware.sh"
P="$R/projects"

echo "== 05 LED matrix scrolling display"
"$B" "$P/05-led-matrix-scrolling-display/firmware/Parola_Scrolling/Parola_Scrolling.ino" \
     "$P/05-led-matrix-scrolling-display/firmware/build/Parola_Scrolling.hex"
# The Proteus file loads the HEX from this exact name, next to the .pdsprj.
cp "$P/05-led-matrix-scrolling-display/firmware/build/Parola_Scrolling.hex" \
   "$P/05-led-matrix-scrolling-display/proteus/Arduino_Code.ino.hex"

echo "== 06 gas / smoke detector"
G="$P/06-gas-smoke-detector-gsm/firmware"
"$B" "$G/gas_detector/gas_detector.ino" "$G/build/gas_detector.hex"
"$B" "$G/gas_detector/gas_detector.ino" "$G/build/gas_detector_sim_x10.hex" \
     -DTIME_SCALE_PERCENT=10 '-DALERT_PHONE_1="+9779800000000"'

echo "== 07 traffic light controller"
"$P/07-traffic-light-controller/tools/build_hex.sh"
SCALE=20 "$P/07-traffic-light-controller/tools/build_hex.sh"
SCALE=20 SITE=5 "$P/07-traffic-light-controller/tools/build_hex.sh"

echo "== 08 water tank level controller"
W="$P/08-water-tank-level-controller/firmware"
"$B" "$W/water_level_controller/water_level_controller.ino" "$W/build/water_level_controller.hex"
"$B" "$W/water_level_controller/water_level_controller.ino" "$W/build/water_level_controller_sim_x10.hex" \
     -DTIME_SCALE_PERCENT=10

echo "== 09 smart street light"
S="$P/09-smart-street-light/firmware"
"$B" "$S/smart_street_light/smart_street_light.ino" "$S/build/smart_street_light.hex"
"$B" "$S/smart_street_light/smart_street_light.ino" "$S/build/smart_street_light_sim_x10.hex" \
     -DTIME_SCALE_PERCENT=10

echo "== 10 DC power & energy meter"
M="$P/10-dc-power-energy-meter/firmware"
"$B" "$M/dc_power_meter/dc_power_meter.ino" "$M/build/dc_power_meter.hex"

echo "== 11 wind turbine controller"
X="$P/11-wind-turbine-controller/firmware"
"$B" "$X/wind_turbine_controller/wind_turbine_controller.ino" "$X/build/wind_turbine_controller.hex"
"$B" "$X/wind_turbine_controller/wind_turbine_controller.ino" "$X/build/wind_turbine_controller_sim_x10.hex" \
     -DTIME_SCALE_PERCENT=10

echo "== 12 wind vane + yaw control"
X="$P/12-wind-vane-yaw-control/firmware"
"$B" "$X/wind_vane_yaw/wind_vane_yaw.ino" "$X/build/wind_vane_yaw.hex"
"$B" "$X/wind_vane_yaw/wind_vane_yaw.ino" "$X/build/wind_vane_yaw_sim_x10.hex" -DTIME_SCALE_PERCENT=10

echo "== 13 smart parking"
X="$P/13-smart-parking-system/firmware"
"$B" "$X/smart_parking/smart_parking.ino" "$X/build/smart_parking.hex"

echo "== 14 railway level crossing"
X="$P/14-railway-level-crossing/firmware"
"$B" "$X/level_crossing/level_crossing.ino" "$X/build/level_crossing.hex"
"$B" "$X/level_crossing/level_crossing.ino" "$X/build/level_crossing_sim_x10.hex" -DTIME_SCALE_PERCENT=10

echo "== 15 vehicle speed detector"
X="$P/15-vehicle-speed-detector/firmware"
"$B" "$X/speed_detector/speed_detector.ino" "$X/build/speed_detector.hex"

# ---- projects 16-35: power systems, power electronics, DSP, open research

echo "== 16 power quality analyzer"
X="$P/16-power-quality-analyzer/firmware"
"$B" "$X/power_quality_analyzer/power_quality_analyzer.ino" "$X/build/power_quality_analyzer.hex"

echo "== 17 mppt solar charge controller"
X="$P/17-mppt-solar-charge-controller/firmware"
"$B" "$X/mppt_charge_controller/mppt_charge_controller.ino" "$X/build/mppt_charge_controller.hex"
"$B" "$X/mppt_charge_controller/mppt_charge_controller.ino" "$X/build/mppt_charge_controller_sim_x20.hex" -DTIME_SCALE_PERCENT=5

echo "== 18 dc motor pid autotune"
X="$P/18-dc-motor-pid-autotune/firmware"
"$B" "$X/motor_pid_autotune/motor_pid_autotune.ino" "$X/build/motor_pid_autotune.hex"

echo "== 19 three phase spwm vf inverter"
X="$P/19-three-phase-spwm-vf-inverter/firmware"
"$B" "$X/spwm_vf_inverter/spwm_vf_inverter.ino" "$X/build/spwm_vf_inverter.hex"

echo "== 20 idmt overcurrent relay"
X="$P/20-idmt-overcurrent-relay/firmware"
"$B" "$X/overcurrent_relay/overcurrent_relay.ino" "$X/build/overcurrent_relay.hex"

echo "== 21 ufls rocof relay"
X="$P/21-ufls-rocof-relay/firmware"
"$B" "$X/ufls_rocof_relay/ufls_rocof_relay.ino" "$X/build/ufls_rocof_relay.hex"
"$B" "$X/ufls_rocof_relay/ufls_rocof_relay.ino" "$X/build/ufls_rocof_relay_sim_x10.hex" -DTIME_SCALE_PERCENT=10

echo "== 22 transformer differential relay"
X="$P/22-transformer-differential-relay/firmware"
"$B" "$X/transformer_diff_relay/transformer_diff_relay.ino" "$X/build/transformer_diff_relay.hex"

echo "== 23 apfc relay"
X="$P/23-apfc-relay/firmware"
"$B" "$X/apfc_relay/apfc_relay.ino" "$X/build/apfc_relay.hex"
"$B" "$X/apfc_relay/apfc_relay.ino" "$X/build/apfc_relay_sim_x10.hex" -DTIME_SCALE_PERCENT=10

echo "== 24 bms 4s lifepo4"
X="$P/24-bms-4s-lifepo4/firmware"
"$B" "$X/bms_4s_lifepo4/bms_4s_lifepo4.ino" "$X/build/bms_4s_lifepo4.hex"

echo "== 25 synchro check relay"
X="$P/25-synchro-check-relay/firmware"
"$B" "$X/synchro_check/synchro_check.ino" "$X/build/synchro_check.hex"

echo "== 26 motor protection relay"
X="$P/26-motor-protection-relay/firmware"
"$B" "$X/motor_protection_relay/motor_protection_relay.ino" "$X/build/motor_protection_relay.hex"

echo "== 27 micro hydro elc"
X="$P/27-micro-hydro-elc/firmware"
"$B" "$X/micro_hydro_elc/micro_hydro_elc.ino" "$X/build/micro_hydro_elc.hex"

echo "== 28 distance protection mho"
X="$P/28-distance-protection-mho/firmware"
"$B" "$X/distance_relay_mho/distance_relay_mho.ino" "$X/build/distance_relay_mho.hex"

echo "== 29 dsp filter lab"
X="$P/29-dsp-filter-lab/firmware"
"$B" "$X/dsp_filter_lab/dsp_filter_lab.ino" "$X/build/dsp_filter_lab.hex"

echo "== 30 generator avr"
X="$P/30-generator-avr/firmware"
"$B" "$X/generator_avr/generator_avr.ino" "$X/build/generator_avr.hex"

echo "== 31 nilm load disaggregation"
X="$P/31-nilm-load-disaggregation/firmware"
"$B" "$X/nilm_baseline/nilm_baseline.ino" "$X/build/nilm_baseline.hex"

echo "== 32 feeder fault locator"
X="$P/32-feeder-fault-locator/firmware"
"$B" "$X/feeder_fault_locator/feeder_fault_locator.ino" "$X/build/feeder_fault_locator.hex"

echo "== 33 islanding detection"
X="$P/33-islanding-detection/firmware"
"$B" "$X/anti_islanding/anti_islanding.ino" "$X/build/anti_islanding.hex"

echo "== 34 battery soc soh ekf"
X="$P/34-battery-soc-soh-ekf/firmware"
"$B" "$X/battery_ekf/battery_ekf.ino" "$X/build/battery_ekf_lfp.hex"
"$B" "$X/battery_ekf/battery_ekf.ino" "$X/build/battery_ekf_nmc.hex" -DCHEM_NMC

echo "== 35 arc fault detection"
X="$P/35-arc-fault-detection/firmware"
"$B" "$X/afdd_baseline/afdd_baseline.ino" "$X/build/afdd_baseline.hex"

echo "== site 1 (Narayangarh Pulchowk): controller + countdown display"
"$R/sites/site-01-narayangarh-pulchowk/tools/build.sh"

echo "all firmware built"
