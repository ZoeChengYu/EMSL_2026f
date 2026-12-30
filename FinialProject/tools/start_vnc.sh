#!/bin/bash
# 在 TX2 的獨立 X 桌面啟動 Qt，只允許本機 SSH 隧道存取。
set -euo pipefail
cd "$(dirname "$0")/.."
umask 077
for tool in Xtightvnc vncpasswd xauth mcookie xdpyinfo openbox; do
    command -v "$tool" >/dev/null || { echo "缺少 $tool" >&2; exit 1; }
done
[[ -x qt_app/build/alpha_smart_home ]] || { echo "請先執行 setup_final.sh" >&2; exit 1; }
if [[ -e /tmp/.X11-unix/X9 || -e /tmp/.X9-lock ]] || pgrep -x alpha_smart_hom >/dev/null; then
    echo "桌面 :9 或中控台已在使用中，請先確認既有展示。" >&2
    exit 1
fi
session=$(mktemp -d)
export DISPLAY=:9 XAUTHORITY="$session/Xauthority"
cleanup() {
    if [[ -n ${wm_pid:-} ]]; then kill "$wm_pid" 2>/dev/null || true; fi
    if [[ -n ${vnc_pid:-} ]]; then kill "$vnc_pid" 2>/dev/null || true; fi
    wait 2>/dev/null || true
    rm -f "$session/pass" "$XAUTHORITY"
    rmdir "$session" 2>/dev/null || true
}
trap cleanup EXIT
echo "請設定本次展示專用的 VNC 密碼，請勿使用 SSH 密碼。"
vncpasswd "$session/pass"
touch "$XAUTHORITY"
xauth add :9 . "$(mcookie)"
Xtightvnc :9 -auth "$XAUTHORITY" -geometry 1440x900 -depth 24 \
    -localhost -interface 127.0.0.1 -rfbauth "$session/pass" -nolisten tcp -desktop TX2 &
vnc_pid=$!
for i in {1..50}; do
    kill -0 "$vnc_pid" || exit 1
    if xdpyinfo >/dev/null 2>&1; then break; fi
    sleep .1
done
xdpyinfo >/dev/null
openbox &
wm_pid=$!
SMART_HOME_VNC=1 ./qt_app/build/alpha_smart_home
