#!/bin/bash
# Lab9 setup: load LED driver, ADC driver and button driver, create /dev nodes.
# Usage: sudo ./setup_lab9.sh
if [ "$EUID" -ne 0 ]; then echo "Run with sudo"; exit 1; fi
D="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"

# Lab7's button_irq.ko holds GPIO 481 -> must not be loaded together with button_dev.ko
lsmod | grep -q "^button_irq " && rmmod button_irq && echo "unloaded Lab7 button_irq"
[ -d /sys/class/gpio/gpio481 ] && echo 481 > /sys/class/gpio/unexport 2>/dev/null

echo "== LED driver (demo.ko -> /dev/demo) =="
lsmod | grep -q "^demo " || insmod "$D/led_driver/demo.ko" || exit 1
MAJ=$(awk '$2=="demo" {print $1}' /proc/devices)
[ -e /dev/demo ] || mknod /dev/demo c "$MAJ" 0
chown "${SUDO_USER:-root}" /dev/demo

echo "== ADC driver (spi_demo.ko -> /dev/spi_demo) =="
lsmod | grep -q "^spi_demo " || insmod "$D/adc_driver/spi_demo.ko" channel=0 || exit 1
MAJ=$(awk '$2=="spi_demo" {print $1}' /proc/devices)
[ -e /dev/spi_demo ] || mknod /dev/spi_demo c "$MAJ" 0
chown "${SUDO_USER:-root}" /dev/spi_demo

echo "== Button driver (button_dev.ko -> /dev/button) =="
lsmod | grep -q "^button_dev " || insmod "$D/button_driver/button_dev.ko" || exit 1
chown "${SUDO_USER:-root}" /dev/button 2>/dev/null

ls -l /dev/demo /dev/spi_demo /dev/button
