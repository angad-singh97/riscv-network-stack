#!/bin/bash
# COMPAS PMD Build and Test Script

set -e

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
DPDK_ROOT="$(cd "$SCRIPT_DIR/../../.." && pwd)"

echo "========================================="
echo "COMPAS PMD Build and Test Script"
echo "========================================="
echo "DPDK Root: $DPDK_ROOT"
echo ""

# Function to print colored output
print_status() {
    local color=$1
    local message=$2
    case $color in
        green)  echo -e "\033[0;32m✓ $message\033[0m" ;;
        red)    echo -e "\033[0;31m✗ $message\033[0m" ;;
        yellow) echo -e "\033[0;33m⚠ $message\033[0m" ;;
        blue)   echo -e "\033[0;34m→ $message\033[0m" ;;
    esac
}

# Step 1: Check files exist
print_status blue "Checking source files..."
FILES=(
    "drivers/net/compas/compas_ethdev.c"
    "drivers/net/compas/compas_hw.h"
    "drivers/net/compas/meson.build"
    "drivers/net/compas/version.map"
)

for file in "${FILES[@]}"; do
    if [ -f "$DPDK_ROOT/$file" ]; then
        print_status green "Found: $file"
    else
        print_status red "Missing: $file"
        exit 1
    fi
done
echo ""

# Step 2: Check if compas is in drivers/net/meson.build
print_status blue "Checking drivers/net/meson.build..."
if grep -q "'compas'" "$DPDK_ROOT/drivers/net/meson.build"; then
    print_status green "COMPAS driver registered in meson.build"
else
    print_status red "COMPAS driver NOT found in drivers/net/meson.build"
    print_status yellow "Add 'compas' to the drivers array"
    exit 1
fi
echo ""

# Step 3: Clean old build
print_status blue "Cleaning old build..."
if [ -d "$DPDK_ROOT/build" ]; then
    rm -rf "$DPDK_ROOT/build"
    print_status green "Removed old build directory"
fi
echo ""

# Step 4: Configure with meson
print_status blue "Configuring DPDK with meson..."
cd "$DPDK_ROOT"
if meson build; then
    print_status green "Meson configuration successful"
else
    print_status red "Meson configuration failed"
    exit 1
fi
echo ""

# Step 5: Build with ninja
print_status blue "Building DPDK with ninja..."
if ninja -C build; then
    print_status green "Build successful"
else
    print_status red "Build failed"
    exit 1
fi
echo ""

# Step 6: Check if PMD was built
print_status blue "Checking if COMPAS PMD was built..."
PMD_LIB="$DPDK_ROOT/build/drivers/librte_net_compas.so"
if [ -f "$PMD_LIB" ]; then
    print_status green "COMPAS PMD library found: $PMD_LIB"
    ls -lh "$PMD_LIB"
else
    print_status red "COMPAS PMD library not found"
    exit 1
fi
echo ""

# Step 7: Check symbols
print_status blue "Checking exported symbols..."
if nm "$PMD_LIB" | grep -q "compas"; then
    print_status green "COMPAS symbols found in library"
    echo "Sample symbols:"
    nm "$PMD_LIB" | grep compas | head -5
else
    print_status yellow "No COMPAS symbols found (may be stripped)"
fi
echo ""

# Step 8: Check testpmd
print_status blue "Checking testpmd..."
TESTPMD="$DPDK_ROOT/build/app/dpdk-testpmd"
if [ -f "$TESTPMD" ]; then
    print_status green "testpmd binary found: $TESTPMD"
    ls -lh "$TESTPMD"
else
    print_status red "testpmd binary not found"
    exit 1
fi
echo ""

# Step 9: Optional debug build
read -p "Build with debug symbols? (y/N): " -n 1 -r
echo
if [[ $REPLY =~ ^[Yy]$ ]]; then
    print_status blue "Configuring debug build..."
    rm -rf "$DPDK_ROOT/build-debug"
    meson build-debug -Dc_args="-DCOMPAS_DEBUG -g -O0"
    ninja -C build-debug
    print_status green "Debug build complete"
    echo "Debug PMD: $DPDK_ROOT/build-debug/drivers/librte_net_compas.so"
    echo "Debug testpmd: $DPDK_ROOT/build-debug/app/dpdk-testpmd"
fi
echo ""

# Summary
print_status green "========================================="
print_status green "Build Complete!"
print_status green "========================================="
echo ""
echo "Next steps:"
echo "1. Test with testpmd:"
echo "   sudo $TESTPMD --vdev=net_compas0,mmio_addr=0x40010000 -- -i"
echo ""
echo "2. Check device info:"
echo "   testpmd> show port info 0"
echo ""
echo "3. Start forwarding:"
echo "   testpmd> set fwd io"
echo "   testpmd> start"
echo "   testpmd> show port stats 0"
echo ""
print_status yellow "Note: Requires root access for /dev/mem"



