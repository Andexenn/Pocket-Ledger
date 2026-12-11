#!/usr/bin/env bash
set -euo pipefail
source "$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)/sip_common.sh"
start_server
python3 "$ROOT/scripts/sip_tool.py" tcp-sticky "$TCP_PORT" "$UDP_PORT"
