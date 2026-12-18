#!/bin/sh
set -eu
cd "$(dirname "$0")"
echo '在网页上选择电台串口并读取。请保持这个窗口打开，使用结束后按 Control-C 退出。'
if [ "$#" -gt 0 ]; then
    exec python3 -B local.py --port "$1" --connect
fi
exec python3 -B local.py
