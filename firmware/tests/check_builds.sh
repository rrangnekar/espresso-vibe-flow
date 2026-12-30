#!/bin/sh
# Validates the example devices and every valid mix of features. Run from firmware/:
#   tests/check_builds.sh [path to esphome]        # JOBS=n runs n at a time (default 3)
esphome=${1:-../.venv/bin/esphome}
work=$(mktemp -d)
trap 'rm -rf "$work"; rm -f .check-$$-*.yaml' EXIT
n=0
check() {  # file, label
  {
    if "$esphome" config "$1" > /dev/null 2>&1; then echo "ok    $2"; else echo "FAIL  $2"; touch "$work/failed"; fi
  } &
  n=$((n + 1))
  [ $((n % ${JOBS:-3})) -eq 0 ] && wait
}
mix() {  # machine, then features
  file=.check-$$-$n.yaml
  machine=$1; shift
  {
    echo "substitutions: { device_name: evf-check, friendly_name: Check, fallback_ap_ssid: Check, board: esp32dev }"
    echo "packages:"
    echo "  machine: !include machines/$machine.yaml"
    echo "  core: !include core.yaml"
    for f in "$@"; do echo "  ${f%%-*}_${f#*-}: !include features/$f.yaml"; done
  } > $file
  check $file "$machine: ${*:-core only}"
}
for d in breville-bambino delonghi-ecp3630 _template bench; do check $d.yaml "$d.yaml"; done
for boiler in "" "temperature" "temperature heater" "temperature heater mode-switch"; do
  for pump in "" "scale" "scale scale-shots" "scale scale-shots history" "flow" "flow scale" "flow scale shot-weight" "flow history" "flow scale shot-weight history"; do
    for screen in "" "oled"; do mix delonghi-ecp3630 $pump $boiler $screen; done
  done
done
wait
[ ! -e "$work/failed" ]
