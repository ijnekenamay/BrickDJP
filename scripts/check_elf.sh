#!/bin/bash
cd /root/brickdjp/build_zig || exit 1
echo "=== file ==="
file djplayer_target
echo "=== GLIBC versions referenced ==="
aarch64-linux-gnu-objdump -T djplayer_target | grep -o 'GLIBC_[0-9.]*' | sort -uV
echo "=== NEEDED ==="
aarch64-linux-gnu-objdump -p djplayer_target | grep NEEDED
echo "=== size ==="
ls -lh djplayer_target
