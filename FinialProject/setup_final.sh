#!/bin/bash
# setup_final.sh - Build and load Kernel Drivers + create /dev nodes on Jetson TX2
set -e

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"

echo "=== [1/4] Building Kernel Drivers ==="
make -C "${SCRIPT_DIR}/drivers"

echo "=== [2/4] Loading smart_home_drv.ko & spi_demo.ko ==="
sudo rmmod smart_home_drv 2>/dev/null || true
sudo rmmod spi_demo 2>/dev/null || true

sudo insmod "${SCRIPT_DIR}/drivers/smart_home_drv.ko"
sudo insmod "${SCRIPT_DIR}/drivers/adc_driver/spi_demo.ko" channel=0

echo "=== [3/4] Creating /dev/smart_home and /dev/spi_demo ==="
SMART_MAJOR=$(awk '$2=="smart_home" {print $1}' /proc/devices)
SPI_MAJOR=$(awk '$2=="spi_demo" {print $1}' /proc/devices)

if [ -z "$SMART_MAJOR" ] || [ -z "$SPI_MAJOR" ]; then
    echo "Error: failed to find major numbers in /proc/devices"
    exit 1
fi

sudo rm -f /dev/smart_home /dev/spi_demo
sudo mknod /dev/smart_home c "$SMART_MAJOR" 0
sudo mknod /dev/spi_demo c "$SPI_MAJOR" 0
sudo chmod 666 /dev/smart_home /dev/spi_demo

echo "=== [4/4] Building Qt Application ==="
mkdir -p "${SCRIPT_DIR}/qt_app/build"
cd "${SCRIPT_DIR}/qt_app/build"
cmake ..
make -j4

echo ""
echo "Setup complete!"
echo "  1. Start remote auth server: cd ${SCRIPT_DIR}/server && npm install && node server.js"
echo "  2. Start Qt Console:         ${SCRIPT_DIR}/qt_app/build/alpha_smart_home"
echo "  3. Or run CLI driver test:   ${SCRIPT_DIR}/qt_app/build/test_cli"
