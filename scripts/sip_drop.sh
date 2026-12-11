#!/usr/bin/env bash
set -euo pipefail
TIMEOUT=2
LINGER=1
export TIMEOUT LINGER
source "$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)/sip_common.sh"
start_server
python3 "$ROOT/scripts/sip_tool.py" drop "$TCP_PORT" "$UDP_PORT"
