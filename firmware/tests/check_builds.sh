#!/bin/sh
# Validates the example devices and every valid mix of features. Run from firmware/:
#   tests/check_builds.sh [path to esphome]
esphome=${1:-../.venv/bin/esphome}
fail=0
check() {
  if "$esphome" config "$1" > /dev/null 2>&1; then echo "ok    $2"; else echo "FAIL  $2"; fail=1; fi
}
mix() {  # machine, then features
  file=.check-$$.yaml
  machine=$1; shift
  {
    echo "substitutions: { device_name: evf-check, friendly_name: Check, fallback_ap_ssid: Check, board: esp32dev }"
    echo "packages:"
    echo "  machine: !include machines/$machine.yaml"
    echo "  core: !include core.yaml"
    for f in "$@"; do echo "  $f: !include features/$f.yaml"; done
  } > $file
  check $file "$machine: ${*:-core only}"
  rm -f $file
}
for d in bambino-pump delonghi-ecp bench; do check $d.yaml "$d.yaml"; done
for boiler in "" "temperature" "temperature heater" "temperature heater mode-switch"; do
  for pump in "" "flow" "flow scale" "flow history" "flow scale history"; do
    for screen in "" "oled"; do mix delonghi-ecp3630 $pump $boiler $screen; done
  done
done
exit $fail
