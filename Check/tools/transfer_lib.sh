#!/usr/bin/env bash
# Shared transfer functions for the Check board <-> PC workflows.
#
# Two methods are provided:
#   1) SCP  : pscp (PuTTY) or OpenSSH scp.  Run on the PC side.
#   2) HTTP : temporary python3 http.server on the board + curl on the PC.
#
# SCP functions:
#   scp_get <remote_path> <local_path>   board -> local (file or directory)
#   scp_put <local_path>  <remote_path>  local -> board (file or directory)
#
# HTTP server functions (run on the board):
#   http_serve_fg    <dir> [port] [bind_ip]          foreground server (Ctrl-C to stop)
#   http_serve_start <dir> [port] [bind_ip]          background server + pidfile in /tmp
#   http_serve_stop  [port]                          stop background server
#
# HTTP client function (run on PC or board):
#   http_pull <url> <local_file> [expected_bytes]    download with curl, optional size check
#
# Environment variables (SCP):
#   BOARD_HOST (default 192.168.3.126)
#   BOARD_USER (default ztl)
#   BOARD_PORT (default 22)
#   BOARD_PASS (optional; if empty, pscp/scp prompts for password)
#   PSCP       (optional explicit pscp path; auto-detected otherwise)
#
# Notes:
#   - Do not hard-code BOARD_PASS in files; export it in the current shell only.
#   - HTTP is unencrypted; only use it on a trusted LAN, serve a small temp
#     directory, and stop the server when finished. Verify md5 after transfer.

set -uo pipefail

: "${BOARD_HOST:=192.168.3.126}"
: "${BOARD_USER:=ztl}"
: "${BOARD_PORT:=22}"

_t_log() { printf '[%s] %s\n' "$(date +%H:%M:%S)" "$*" >&2; }
_t_err() { printf '[%s] ERROR: %s\n' "$(date +%H:%M:%S)" "$*" >&2; }

# ---------------------------------------------------------------------------
# SCP
# ---------------------------------------------------------------------------

# Print the pscp/scp executable path. Prefer pscp (batch password support),
# then fall back to OpenSSH scp.
transfer_scp_bin() {
    if [ -n "${PSCP:-}" ] && [ -x "${PSCP}" ]; then
        printf '%s\n' "${PSCP}"
        return 0
    fi
    if command -v pscp >/dev/null 2>&1; then
        command -v pscp
        return 0
    fi
    local cand
    for cand in \
        "/g/Program Files/PuTTY/pscp.exe" \
        "/g/Program Files/PuTTY/pscp" \
        "/c/Program Files/PuTTY/pscp.exe" \
        "/c/Program Files/PuTTY/pscp"; do
        if [ -x "${cand}" ]; then
            printf '%s\n' "${cand}"
            return 0
        fi
    done
    if command -v scp >/dev/null 2>&1; then
        command -v scp
        return 0
    fi
    _t_err "pscp/scp not found; install PuTTY pscp or set PSCP=/path/to/pscp"
    return 1
}

# Build common scp argument array into global array _SCP_OPTS.
_scp_build_opts() {
    local bin="$1"
    local name
    name="$(basename "${bin}" | tr 'A-Z' 'a-z')"
    _SCP_OPTS=(-r -P "${BOARD_PORT}")
    case "${name}" in
        pscp*)
            if [ -n "${BOARD_PASS:-}" ]; then
                _SCP_OPTS+=(-batch -pw "${BOARD_PASS}")
            fi
            ;;
    esac
}

# scp_get <remote_path> <local_path>
scp_get() {
    local remote="${1:?remote_path required}"
    local local_path="${2:?local_path required}"
    local bin
    bin="$(transfer_scp_bin)" || return 1
    local _SCP_OPTS=()
    _scp_build_opts "${bin}"
    _t_log "SCP get: ${BOARD_USER}@${BOARD_HOST}:${remote} -> ${local_path}"
    "${bin}" "${_SCP_OPTS[@]}" "${BOARD_USER}@${BOARD_HOST}:${remote}" "${local_path}"
}

# scp_put <local_path> <remote_path>
scp_put() {
    local local_path="${1:?local_path required}"
    local remote="${2:?remote_path required}"
    local bin
    bin="$(transfer_scp_bin)" || return 1
    local _SCP_OPTS=()
    _scp_build_opts "${bin}"
    _t_log "SCP put: ${local_path} -> ${BOARD_USER}@${BOARD_HOST}:${remote}"
    "${bin}" "${_SCP_OPTS[@]}" "${local_path}" "${BOARD_USER}@${BOARD_HOST}:${remote}"
}

# ---------------------------------------------------------------------------
# HTTP
# ---------------------------------------------------------------------------

http_local_ip() {
    local bind="${1:-0.0.0.0}"
    local ip=""
    if [ "${bind}" != "0.0.0.0" ] && [ "${bind}" != "::" ]; then
        printf '%s\n' "${bind}"
        return 0
    fi
    if command -v ip >/dev/null 2>&1; then
        ip="$(ip -4 -o addr show scope global 2>/dev/null | awk '{sub(/\/.*/,"",$4); print $4; exit}')"
    fi
    if [ -z "${ip}" ] && command -v hostname >/dev/null 2>&1; then
        ip="$(hostname -I 2>/dev/null | awk '{print $1}')"
    fi
    printf '%s\n' "${ip:-127.0.0.1}"
}

# http_serve_fg <dir> [port] [bind_ip]
http_serve_fg() {
    local dir="${1:?directory required}"
    local port="${2:-8899}"
    local bind="${3:-0.0.0.0}"
    if [ ! -d "${dir}" ]; then
        _t_err "not a directory: ${dir}"
        return 1
    fi
    local ip
    ip="$(http_local_ip "${bind}")"
    _t_log "HTTP serving ${dir} at http://${ip}:${port}/ (Ctrl-C to stop)"
    exec python3 -u -m http.server "${port}" --bind "${bind}" --directory "${dir}"
}

# http_serve_start <dir> [port] [bind_ip]
# Starts python3 http.server in background, stores pid/log in /tmp.
http_serve_start() {
    local dir="${1:?directory required}"
    local port="${2:-8899}"
    local bind="${3:-0.0.0.0}"
    local pidfile="/tmp/check_http_serve_${port}.pid"
    local logfile="/tmp/check_http_serve_${port}.log"
    if [ ! -d "${dir}" ]; then
        _t_err "not a directory: ${dir}"
        return 1
    fi
    if [ -f "${pidfile}" ] && kill -0 "$(cat "${pidfile}")" 2>/dev/null; then
        _t_log "HTTP already running: pid=$(cat "${pidfile}") port=${port}"
        return 0
    fi
    if command -v python3 >/dev/null 2>&1; then
        nohup python3 -u -m http.server "${port}" --bind "${bind}" --directory "${dir}" \
            >"${logfile}" 2>&1 </dev/null &
    else
        _t_err "python3 not found on this machine"
        return 1
    fi
    local pid=$!
    echo "${pid}" > "${pidfile}"
    sleep 0.4
    if ! kill -0 "${pid}" 2>/dev/null; then
        _t_err "HTTP server failed to start; see ${logfile}"
        return 1
    fi
    local ip
    ip="$(http_local_ip "${bind}")"
    _t_log "HTTP started pid=${pid} url=http://${ip}:${port}/ dir=${dir}"
    _t_log "pidfile=${pidfile} log=${logfile}"
}

# http_serve_stop [port]
http_serve_stop() {
    local port="${1:-8899}"
    local pidfile="/tmp/check_http_serve_${port}.pid"
    if [ ! -f "${pidfile}" ]; then
        _t_log "HTTP server not running (no ${pidfile})"
        return 0
    fi
    local pid
    pid="$(cat "${pidfile}" 2>/dev/null || true)"
    if [ -n "${pid}" ] && kill -0 "${pid}" 2>/dev/null; then
        kill "${pid}" 2>/dev/null || true
        sleep 0.3
        kill -9 "${pid}" 2>/dev/null || true
        _t_log "HTTP stopped pid=${pid} port=${port}"
    else
        _t_log "HTTP pid ${pid:-?} not alive; removing stale pidfile"
    fi
    rm -f "${pidfile}"
}

# http_pull <url> <local_file> [expected_bytes]
http_pull() {
    local url="${1:?url required}"
    local local_path="${2:?local_file required}"
    local expected="${3:-}"
    local dir
    dir="$(dirname "${local_path}")"
    mkdir -p "${dir}" || return 1
    if ! command -v curl >/dev/null 2>&1; then
        _t_err "curl not found"
        return 1
    fi
    # --noproxy '*' avoids local HTTP_PROXY intercepting LAN transfers.
    _t_log "HTTP pull: ${url} -> ${local_path}"
    if ! curl --noproxy '*' -fL --retry 3 --retry-delay 2 --connect-timeout 10 \
        -o "${local_path}" "${url}"; then
        _t_err "curl failed for ${url}"
        return 1
    fi
    if [ -n "${expected}" ]; then
        local actual
        actual="$(stat -c%s "${local_path}" 2>/dev/null || wc -c < "${local_path}")"
        if [ "${actual}" != "${expected}" ]; then
            _t_err "size mismatch: got ${actual}, expected ${expected}"
            return 1
        fi
        _t_log "size OK: ${actual} bytes"
    fi
}
