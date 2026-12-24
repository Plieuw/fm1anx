#!/bin/sh
# fm1anx: every test that runs without an FM-1: the engine, SysEx and menu tests, then the firmware in fm1-base's
# host simulator (app/tests/*.txt). From the repository's root: sh tests/run_fm1_tests.sh
set -e
PY=${PYTHON:-python3}
make -s test
$PY base/tools/build.py app --host
for t in app/tests/*.txt; do
    echo "== $t"
    status=0
    out=$(app/build/host/fm1anx_host "$t" app/build/host 2>&1) || status=$?
    if [ "$status" -ne 0 ] || printf '%s\n' "$out" | grep -q "FAIL"; then
        printf '%s\n' "$out"
        echo "Host simulator failed ($status): $t" >&2
        exit 1
    fi
    printf '%s\n' "$out" | tail -n 3
done
if command -v node >/dev/null 2>&1; then node tests/test_vanix.mjs || exit 1; fi   # the installer's voice import
echo "all fm1anx tests passed"
