#!/bin/sh
# Smoke test: wayclassic-binderd + guest servicemanager + `service list` (32-bit Binder v7).
ID=${1:-tw442}
cd "$(dirname "$0")/.." || exit 1
R=$HOME/.local/share/wayclassic/images/$ID/run
mkdir -p "$R"
pkill -f wayclassic-binderd 2>/dev/null
AEMU_BINDER_VERBOSE=1 ./build/wayclassic-binderd "$R/binder32.sock" > /tmp/wc_binderd.log 2>&1 &
BD=$!
sleep 0.5
timeout 25 ./target/release/wayclassic shell "$ID" /system/bin/servicemanager > /tmp/wc_sm.log 2>&1 < /dev/null &
sleep 4
timeout 10 ./target/release/wayclassic shell "$ID" /system/bin/service list < /dev/null
echo "service list rc=$?"
echo "--- servicemanager ---"; cat /tmp/wc_sm.log
echo "--- binderd (tail) ---"; tail -25 /tmp/wc_binderd.log
pkill -f 'qemu-arm.*servicemanager' 2>/dev/null
kill $BD 2>/dev/null
