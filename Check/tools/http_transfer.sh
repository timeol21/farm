#!/usr/bin/env bash
# HTTP transfer CLI for the Check board <-> PC workflow.
#
# Board side (serve files from a directory):
#   ./http_transfer.sh serve <dir> [port] [bind_ip] [--daemon]
#   ./http_transfer.sh stop  [port]
#
# PC side (download to local file):
#   ./http_transfer.sh pull <url> <local_file> [expected_bytes]
#
# Example:
#   board: ./http_transfer.sh serve /tmp 8899
#   PC   : ./http_transfer.sh pull http://192.168.3.143:8899/pkg.tar G:/Check/pkg.tar
#
# Notes:
#   - HTTP has no encryption/auth. Serve only a temporary directory on a
#     trusted LAN and stop the server immediately after use.
#   - Prefer the board eth0 IP when available; check with `ip -br addr`.

set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
# shellcheck source=transfer_lib.sh
. "${SCRIPT_DIR}/transfer_lib.sh"

usage() {
    cat <<'EOF'
Usage:
  http_transfer.sh serve <dir> [port] [bind_ip] [--daemon]
  http_transfer.sh stop  [port]
  http_transfer.sh pull  <url> <local_file> [expected_bytes]

Defaults: port=8899 bind_ip=0.0.0.0
EOF
}

cmd="${1:-}"
case "${cmd}" in
    serve)
        [ "$#" -ge 2 ] || { usage >&2; exit 1; }
        dir="$2"; port="${3:-8899}"; bind="${4:-0.0.0.0}"; daemon=0
        for arg in "$@"; do
            [ "${arg}" = "--daemon" ] && daemon=1
        done
        if [ "${daemon}" = "1" ]; then
            http_serve_start "${dir}" "${port}" "${bind}"
        else
            http_serve_fg "${dir}" "${port}" "${bind}"
        fi
        ;;
    stop)
        http_serve_stop "${2:-8899}"
        ;;
    pull|get)
        [ "$#" -ge 3 ] || { usage >&2; exit 1; }
        http_pull "$2" "$3" "${4:-}"
        ;;
    -h|--help|help|"")
        usage
        [ -n "${cmd}" ] || exit 1
        ;;
    *)
        echo "unknown command: ${cmd}" >&2
        usage >&2
        exit 1
        ;;
esac
