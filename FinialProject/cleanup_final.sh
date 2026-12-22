#!/bin/bash
# cleanup_final.sh - Unload Kernel Drivers and remove /dev nodes
sudo rm -f /dev/smart_home /dev/spi_demo
sudo rmmod smart_home_drv 2>/dev/null || true
sudo rmmod spi_demo 2>/dev/null || true
echo "Cleaned up /dev/smart_home, /dev/spi_demo and kernel modules."
