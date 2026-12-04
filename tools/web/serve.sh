#!/usr/bin/env sh
# Serve this browser bundle over HTTP and open it in the default browser.
#
# A page fetches its .wasm and .data siblings, so it must be served from an HTTP
# origin rather than opened as a file. Arguments are passed to serve.py, for
# example: ./serve.sh --port 9000 --no-open
set -eu
HERE=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
exec "${PYTHON:-python3}" "$HERE/serve.py" "$@"
