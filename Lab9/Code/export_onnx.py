#!/usr/bin/env python3
"""
export_onnx.py - Export YOLOv8n-pose to ONNX (320x320, opset 12) on PC.
Usage:
    pip install ultralytics
    python3 export_onnx.py
"""
from ultralytics import YOLO


def main():
    model = YOLO("yolov8n-pose.pt")
    model.export(format="onnx", imgsz=320, opset=12, simplify=True)


if __name__ == "__main__":
    main()
