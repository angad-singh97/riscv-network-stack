#!/bin/bash
# Setup script to get official FreeBSD RISC-V headers
# Run this from the f-stack-dev directory

set -e  # Exit on error

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
cd "$SCRIPT_DIR"

echo "=========================================="
echo "FreeBSD RISC-V Headers Setup"
echo "=========================================="

# Check if freebsd directory exists
if [ ! -d "freebsd" ]; then
    echo "ERROR: freebsd/ directory not found!"
    echo "Run this script from f-stack-dev directory"
    exit 1
fi

# Option 1: Clone from GitHub (recommended)
echo ""
echo "Option 1: Clone from FreeBSD GitHub (Recommended)"
echo "--------------------------------------------------"
echo "This will clone the FreeBSD source repository."
echo ""

read -p "Clone FreeBSD source? (y/n) " -n 1 -r
echo
if [[ $REPLY =~ ^[Yy]$ ]]; then
    FREEBSD_DIR="../freebsd-src"
    
    if [ ! -d "$FREEBSD_DIR" ]; then
        echo "Cloning FreeBSD source (this may take a few minutes)..."
        cd ..
        git clone --depth 1 --branch releng/14.0 \
            https://github.com/freebsd/freebsd-src.git || {
            echo "Git clone failed, trying without branch..."
            git clone --depth 1 https://github.com/freebsd/freebsd-src.git
        }
        cd "$SCRIPT_DIR"
    else
        echo "FreeBSD source already exists at $FREEBSD_DIR"
        echo "Updating..."
        cd "$FREEBSD_DIR"
        git pull || echo "Warning: git pull failed, using existing"
        cd "$SCRIPT_DIR"
    fi
    
    if [ -d "$FREEBSD_DIR/sys/riscv" ]; then
        echo ""
        echo "Copying RISC-V headers from FreeBSD source..."
        
        # Backup existing stubs
        if [ -d "freebsd/riscv" ]; then
            echo "Backing up existing stubs to freebsd/riscv.backup"
            rm -rf freebsd/riscv.backup
            mv freebsd/riscv freebsd/riscv.backup
        fi
        
        # Copy official headers
        cp -r "$FREEBSD_DIR/sys/riscv" freebsd/
        
        echo "✅ Successfully copied FreeBSD RISC-V headers!"
        echo ""
        echo "Headers are now at: freebsd/riscv/include/machine/"
        ls -la freebsd/riscv/include/machine/ | head -15
        
        exit 0
    else
        echo "ERROR: $FREEBSD_DIR/sys/riscv not found!"
        echo "FreeBSD source might not have RISC-V support in this version"
        exit 1
    fi
fi

# Option 2: Manual download instructions
echo ""
echo "Option 2: Manual Download"
echo "-------------------------"
echo "If cloning failed, you can manually download:"
echo ""
echo "1. Go to: https://github.com/freebsd/freebsd-src"
echo "2. Download or clone the repository"
echo "3. Copy sys/riscv to f-stack-dev/freebsd/riscv"
echo ""
echo "Or use the minimal stubs (already in freebsd/riscv/)"
echo ""

exit 0

