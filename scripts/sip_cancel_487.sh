#!/usr/bin/env bash
set -euo pipefail
RING_DELAY=1000
source "$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)/sip_common.sh"
start_server
python3 "$ROOT/scripts/sip_tool.py" cancel "$TCP_PORT" "$UDP_PORT"
