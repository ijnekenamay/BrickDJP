#!/bin/bash
set -euo pipefail

source_dir=$1
test_dir=$(mktemp -d)
trap 'rm -rf -- "$test_dir"' EXIT
mkdir -p "$test_dir/brickdjp/scripts" "$test_dir/control" "$test_dir/bin"
cp "$source_dir/BrickDJP.sh" "$test_dir/BrickDJP.sh"
cp "$source_dir/scripts/run-brickdjp.sh" "$test_dir/brickdjp/scripts/"
chmod +x "$test_dir/brickdjp/scripts/run-brickdjp.sh"
cat > "$test_dir/control/control.txt" <<'EOF'
CFW_NAME=test
DEVICE_ARCH=testarch
get_controls() { :; }
pm_platform_helper() { :; }
pm_finish() { printf 'mock pm_finish\n'; }
EOF
cat > "$test_dir/bin/ldd" <<'EOF'
#!/bin/sh
printf 'mock dependency inspection\n'
EOF
cat > "$test_dir/bin/sleep" <<'EOF'
#!/bin/sh
exit 0
EOF
chmod +x "$test_dir/bin/ldd" "$test_dir/bin/sleep"
export BRICKDJP_CONTROL_DIR="$test_dir/control"
export PATH="$test_dir/bin:$PATH"
log="$test_dir/brickdjp/log.txt"

cat > "$test_dir/brickdjp/brickdjp" <<'EOF'
#!/bin/sh
printf 'mock application stderr\n' >&2
exit 0
EOF
chmod +x "$test_dir/brickdjp/brickdjp"
bash "$test_dir/BrickDJP.sh"
grep -q 'mock dependency inspection' "$log"
grep -q 'mock application stderr' "$log"
grep -q 'Starting application (attempt 1/4)' "$log"
grep -q 'Launcher exit status: 0' "$log"
grep -q 'mock pm_finish' "$log"

cat > "$test_dir/brickdjp/brickdjp" <<'EOF'
#!/bin/sh
printf 'mock startup failure\n' >&2
exit 42
EOF
if bash "$test_dir/BrickDJP.sh"; then
    echo 'Expected application failure' >&2
    exit 1
else
    status=$?
    [ "$status" -eq 42 ]
fi
grep -q 'mock application stderr' "$log.previous"
[ "$(grep -c 'mock startup failure' "$log")" -eq 4 ]
grep -q 'Launcher exit status: 42' "$log"
grep -q 'mock pm_finish' "$log"

rm -- "$test_dir/control/control.txt"
if bash "$test_dir/BrickDJP.sh"; then
    echo 'Expected missing control.txt failure' >&2
    exit 1
fi
grep -q 'PortMaster control.txt not found' "$log"
grep -q 'Launcher exit status: 1' "$log"

mkdir "$test_dir/missing-package"
cp "$source_dir/BrickDJP.sh" "$test_dir/missing-package/BrickDJP.sh"
if bash "$test_dir/missing-package/BrickDJP.sh"; then
    echo 'Expected missing package failure' >&2
    exit 1
fi
grep -q 'PortMaster control.txt not found' "$test_dir/missing-package/BrickDJP.log.txt"
