#!/bin/zsh
# 在 Mac 透過本機 SSH 隧道使用內建螢幕共享，連線資訊不寫入專案。
set -eu
target=${1:-}
if [[ -z "$target" ]]; then
    read -r 'target?請輸入 TX2 的 SSH 帳號與位址（例如 user@tx2.local） '
fi
if [[ -z "$target" || "$target" == -* || "$target" == *[[:space:]]* ]]; then
    echo '請輸入有效的 SSH 目的地。' >&2
    exit 1
fi
session=$(mktemp -d /tmp/tx2-vnc.XXXXXXXX)
ctl="$session/ssh"
cleanup() {
    if [[ -S "$ctl" ]]; then ssh -S "$ctl" -O exit "$target" 2>/dev/null || true; fi
    rmdir "$session" 2>/dev/null || true
}
trap cleanup EXIT
ssh -fNM -S "$ctl" -o ExitOnForwardFailure=yes -o ConnectTimeout=10 \
    -o ServerAliveInterval=20 -L 127.0.0.1:15909:127.0.0.1:5909 "$target"
open -a 'Screen Sharing' 'vnc://127.0.0.1:15909'
read -r '?展示期間請保留此視窗。結束共享時按 Enter 關閉隧道。'
