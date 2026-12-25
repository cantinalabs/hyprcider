#!/bin/sh
# runs the tests with the runtime of the installed quickzsh or the one in QUICKZSH_RUNTIME
set -e
cd "$(dirname "$0")"
runtime=${QUICKZSH_RUNTIME:-/Applications/QuickZsh.app/Contents/Resources/runtime}
bun=${QUICKZSH_BUN:-$(command -v bun || echo /Applications/QuickZsh.app/Contents/Resources/bun)}
state=$(mktemp -d)
trap 'rm -rf "$state"' EXIT
IMPOSTER_CONFIG_DIR=$state IMPOSTER_STATE_DIR=$state "$bun" test --tsconfig-override "$runtime/tsconfig.json" ./logic.test.ts
