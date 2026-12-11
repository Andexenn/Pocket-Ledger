#!/usr/bin/env bash
set -euo pipefail

ROOT=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)
BIN=${BIN:-"$ROOT/build/release/pocketledger_asio"}
TCP_PORT=${TCP_PORT:-5070}
UDP_PORT=${UDP_PORT:-5071}
RING_DELAY=${RING_DELAY:-100}
TIMEOUT=${TIMEOUT:-5}
LINGER=${LINGER:-2}
CONN_IDLE=${CONN_IDLE:-3}
SERVER_LOG=$(mktemp -t pocketledger-sip.XXXXXX)
SERVER_PID=

stop_server() {
    if [[ -n "${SERVER_PID:-}" ]] && kill -0 "$SERVER_PID" 2>/dev/null; then
        kill "$SERVER_PID" 2>/dev/null || true
        wait "$SERVER_PID" 2>/dev/null || true
    fi
    rm -f "$SERVER_LOG"
}

start_server() {
    if [[ ! -x "$BIN" ]]; then
        echo "missing $BIN; build with: cmake --preset release && cmake --build --preset release" >&2
        exit 1
    fi
    "$BIN" --tcp-port "$TCP_PORT" --udp-port "$UDP_PORT" \
        --timeout "$TIMEOUT" --linger "$LINGER" --conn-idle "$CONN_IDLE" \
        --ring-delay "$RING_DELAY" --threads 2 \
        >"$SERVER_LOG" 2>&1 &
    SERVER_PID=$!
    trap stop_server EXIT
    for _ in $(seq 1 50); do
        if ! kill -0 "$SERVER_PID" 2>/dev/null; then
            echo "server exited during startup" >&2
            cat "$SERVER_LOG" >&2
            exit 1
        fi
        if python3 - "$TCP_PORT" <<'PY' >/dev/null 2>&1
import socket, sys
s = socket.create_connection(("127.0.0.1", int(sys.argv[1])), timeout=0.2)
s.close()
PY
        then
            return 0
        fi
        sleep 0.1
    done
    echo "server did not start" >&2
    cat "$SERVER_LOG" >&2
    exit 1
}
