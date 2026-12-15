#!/bin/bash
# Lab9 cleanup: unload all three modules and remove the nodes.
if [ "$EUID" -ne 0 ]; then echo "Run with sudo"; exit 1; fi
for m in button_dev spi_demo demo; do
    lsmod | grep -q "^$m " && rmmod $m && echo "unloaded $m"
done
rm -f /dev/demo /dev/spi_demo
for g in 254 398 389 388 481 427 428 429 430; do
    [ -d /sys/class/gpio/gpio$g ] && echo $g > /sys/class/gpio/unexport 2>/dev/null
done
echo "done"
