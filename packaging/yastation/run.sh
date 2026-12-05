#!/bin/sh
set -eu

DIR=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
export LD_LIBRARY_PATH="/system/vendor/quasar/libs${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"

CONFIG="${SCROBBLER_CONFIG:-/data/quasar/scrobbler/config.json}"
if [ ! -f "$CONFIG" ]; then
    CONFIG="$DIR/config.json"
    export SCROBBLER_CA_PATH="$DIR/cacert.pem"
fi

exec "$DIR/scrobbler" -config "$CONFIG"
