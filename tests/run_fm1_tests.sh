#!/bin/sh
# fm1anx: every test that runs without an FM-1: the engine, SysEx and menu tests, then the firmware in fm1-base's
# host simulator (app/tests/*.txt). From the repository's root: sh tests/run_fm1_tests.sh
set -e
PY=${PYTHON:-python3}
make -s test
$PY base/tools/build.py app --host
for t in app/tests/*.txt; do
    echo "== $t"
    out=$(app/build/host/fm1anx_host "$t" app/build/host 2>&1)
    echo "$out" | tail -n 3
    if echo "$out" | grep -q "FAIL"; then echo "$out" | grep FAIL; exit 1; fi
done
echo "all fm1anx tests passed"
