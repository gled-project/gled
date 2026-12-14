#!/bin/bash
# Runs the cases of exit_paths.C, one saturn each, and checks how each exit
# ended; see test/README.md.
#   exit_paths.sh <outdir> [<case> ...]
# The fault case aborts on purpose and leaves a core unless cores are off
# (ulimit -c 0).

CASES="terminator_control terminator foreign_exit fault"

[ -n "$1" ] || { sed -n '2,7s/^# \{0,1\}//p' "$0"; exit 1; }
[ -n "$GLEDSYS" ] || { echo "GLEDSYS not set; source build_env.sh"; exit 1; }
out=$(realpath -m "$1"); shift
mkdir -p "$out"
cases=${*:-$CASES}
macro=$(dirname "$(realpath "$0")")/exit_paths.C

fail=0
for c in $cases; do
  log=$out/$c.log
  t0=$(date +%s.%N)
  (cd "$GLEDSYS/demos/GledCore" &&
   timeout -k 10 90 saturn --noprompt --auto-exit "$macro(\"$c\")" < /dev/null > "$log" 2>&1)
  st=$?
  secs=$(printf "%.1f" $(echo "$(date +%s.%N) - $t0" | bc))
  has() { grep -a -q -F "$1" "$log"; }
  why=
  case $c in
    terminator_control|foreign_exit)
      [ $st -eq 0 ] || why="exit status $st, expected 0"
      has "Saturn::Shutdown done." || why="$why; no 'Saturn::Shutdown done.'" ;;
    terminator)
      # The Terminator exits the process with the signal's number.
      has "Terminal signal SEGV in thread 'Gled Terminator'" || why="the SIGSEGV did not reach the Gled Terminator"
      [ $st -eq 11 ] || why="$why; exit status $st, expected 11" ;;
    fault)
      [ $st -eq 134 ] || why="exit status $st, expected 134"
      has "Gled shutdown deadline: the shutdown did not end within 30 s; it is at: Saturn::Shutdown stopping MIR shooters." ||
        why="$why; no deadline line at 'stopping MIR shooters'" ;;
    *)
      why="unknown case" ;;
  esac
  if [ -z "$why" ]; then
    printf "PASS  %-20s exit=%d after %s s\n" "$c" $st "$secs"
  else
    printf "FAIL  %-20s exit=%d after %s s: %s\n" "$c" $st "$secs" "${why#; }"
    fail=$((fail + 1))
  fi
done
echo "$fail failed"
exit $fail
