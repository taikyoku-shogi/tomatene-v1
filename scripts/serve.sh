#!/usr/bin/env bash
# Serve the engine over WebSocket and expose the evaluation monitor.
# Requires websocketd: https://github.com/joewalnes/websocketd
set -euo pipefail

PORT="${1:-8080}"
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"

if ! command -v websocketd >/dev/null 2>&1; then
	echo "websocketd is not installed. See https://github.com/joewalnes/websocketd" >&2
	exit 1
fi

if [[ ! -x "$ROOT/dist/tomatene" ]]; then
	echo "Build the engine first: make" >&2
	exit 1
fi

echo "Engine:  ws://localhost:${PORT}/"
echo "Monitor: file://${ROOT}/web/index.html?ws=ws%3A%2F%2Flocalhost%3A${PORT}%2F"
exec websocketd --port="$PORT" "$ROOT/dist/tomatene"
