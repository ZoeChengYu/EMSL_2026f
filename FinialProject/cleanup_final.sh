#!/bin/bash
# cleanup_final.sh - 卸載驅動程式並移除裝置檔
sudo rmmod smart_home_drv 2>/dev/null || true
sudo rmmod spi_demo 2>/dev/null || true
sudo rm -f /dev/spi_demo
echo "驅動程式已卸載"
