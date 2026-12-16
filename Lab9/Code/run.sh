#!/bin/bash
set -e
cd "$(dirname "$0")"
exec 9>.pose_game.lock
flock -n 9 || { echo "Lab09 is already running in this directory"; exit 1; }
if [ ! -x ./pose_game ]; then make; fi
if [ ! -s yolov8n-pose.engine ]; then bash build_engine.sh; fi
if [ ! -w /dev/demo ] || [ ! -r /dev/button ] || [ ! -r /dev/spi_demo ]; then
  make drivers
  sudo bash setup_lab9.sh
fi
exec ./pose_game --csi --evidence "$@"
