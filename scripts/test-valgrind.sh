#!/usr/bin/env bash
set -euo pipefail
export LDM_SERVER_WRAPPER='valgrind --leak-check=full --error-exitcode=99 --log-file=build/valgrind.log'
export LDM_SKIP_LOAD=1
python3 tests/integration/test_flow.py
