#!/usr/bin/env bash
# SCP transfer CLI for the Check board <-> PC workflow.
#
# Usage:
#   export BOARD_HOST=192.168.3.126 BOARD_USER=ztl
#   export BOARD_PASS=...            # optional; omit to let pscp prompt
#   ./scp_transfer.sh pull <remote_path> <local_path>
#   ./scp_transfer.sh push <local_path> <remote_path>
#
# Paths may be files or directories (-r). On Windows Git Bash use /g/Check/...
# or G:/Check/... (pscp accepts both).

set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
# shellcheck source=transfer_lib.sh
. "${SCRIPT_DIR}/transfer_lib.sh"

usage() {
    cat <<'EOF'
Usage:
  scp_transfer.sh pull <remote_path> <local_path>   board -> PC
  scp_transfer.sh push <local_path>  <remote_path>  PC -> board

Environment:
  BOARD_HOST  board IP/hostname (default 192.168.3.126)
  BOARD_USER  ssh user          (default ztl)
  BOARD_PORT  ssh port          (default 22)
  BOARD_PASS  optional password (when unset pscp/scp prompts)
  PSCP        optional path to pscp executable
EOF
}

cmd="${1:-}"
case "${cmd}" in
    pull|get|download)
        [ "$#" -eq 3 ] || { usage >&2; exit 1; }
        scp_get "$2" "$3"
        ;;
    push|put|upload)
        [ "$#" -eq 3 ] || { usage >&2; exit 1; }
        scp_put "$2" "$3"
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
