#!/bin/bash
# Convert yolov8n-pose.onnx to FP16 TensorRT engine on Jetson TX2
set -e
ONNX="${1:-yolov8n-pose.onnx}"
ENGINE="${2:-yolov8n-pose.engine}"

if [ ! -f "$ONNX" ]; then
    echo "Error: $ONNX not found"
    exit 1
fi

sudo nvpmodel -m 0
sudo jetson_clocks
/usr/src/tensorrt/bin/trtexec --onnx="$ONNX" --saveEngine="$ENGINE" --fp16 --workspace=1024
echo "Generated $ENGINE"
