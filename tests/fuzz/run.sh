#!/bin/sh
# run.sh <build folder> <seconds per target> [target...]: every target starts
# from the seeds, then makes up its own. Inputs that broke something once
# (tests/fuzz/found/<target>) are tried first, always. A new one is left in
# <build folder>/crashes.
set -u
here=$(cd "$(dirname "$0")" && pwd); build=$1; seconds=$2; shift 2
mkdir -p "$build/crashes"; python3 "$here/seeds.py" "$build/seeds"
bad=0
for t in ${*:-disc cue zip archive titles state}; do
    mkdir -p "$build/corpus/$t"
    if [ -d "$here/found/$t" ]; then
        "$build/fuzz_$t" -rss_limit_mb=3000 -timeout=20 "$here/found/$t"/* > "$build/$t.found.log" 2>&1 \
            || { echo "FAIL $t: an input fixed before breaks again"; tail -40 "$build/$t.found.log"; bad=1; continue; }
    fi
    if "$build/fuzz_$t" -max_total_time="$seconds" -rss_limit_mb=3000 -timeout=20 -max_len=100000 -print_final_stats=1 \
        -artifact_prefix="$build/crashes/$t-" "$build/corpus/$t" "$build/seeds/$t" > "$build/$t.log" 2>&1; then
        echo "ok   $t: $(sed -n 's/^stat::number_of_executed_units: *//p' "$build/$t.log") files, nothing broken"
    else
        echo "FAIL $t"; grep -E "ERROR|runtime error|not true|SUMMARY|#[0-9]+ .*emuji|Test unit written" "$build/$t.log" | head -20; bad=1
    fi
done
exit $bad
