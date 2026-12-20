#!/usr/bin/env bash
# Smoke test: `<release dir>/EmuServer/emuserver -x IServer/client-examples/hello-world-secondary-iserver/hello.bin`
# must print exactly "hello world\n" and exit 0
# within TIME_LIMIT seconds. Anything else is a failure (exit status 1).
set -u

readonly TIME_LIMIT=5   # seconds allowed before SIGTERM
readonly KILL_GRACE=2   # further seconds before SIGKILL if SIGTERM is ignored

fail() {
    printf 'SMOKE TEST FAILED: %s\n' "$*" >&2
    exit 1
}

tmp=$(mktemp -d) || fail "cannot create temporary directory"
trap 'rm -rf -- "$tmp"' EXIT
trap 'exit 130' INT     # make sure the EXIT trap runs on signals too
trap 'exit 143' TERM

# stdin from /dev/null so the command cannot block waiting for CI input;
# stdout and stderr are merged so "whatever it produces" is checked and shown.
EMUSERVER=$(find . -name emuserver -print)
if [ -z "${EMUSERVER}" ]
then
    echo "No emuserver found"
    exit 1
fi
EMUOPTIONS="-dr -di -dL -dM -x -ld"
timeout -k "$KILL_GRACE" "$TIME_LIMIT" ${EMUSERVER} "${EMUOPTIONS}" IServer/client-examples/hello-world-secondary-iserver/hello.bin \
    </dev/null >"$tmp/actual" 2>&1
status=$?

# Show the command's output first, whatever happened.
cat -- "$tmp/actual"

case $status in
    0)   ;;
    124) fail "timed out after ${TIME_LIMIT}s (SIGTERM sent)" ;;
    137) fail "did not stop on SIGTERM; killed with SIGKILL" ;;
    125|126|127) fail "could not run command (status $status; 127 = not found)" ;;
    *)   fail "command exited with status $status" ;;
esac

printf 'hello world\n' >"$tmp/expected"
cmp -s -- "$tmp/expected" "$tmp/actual" \
    || fail "output differs from exactly 'hello world<newline>'"

exit 0

