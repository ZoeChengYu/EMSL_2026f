#!/bin/bash
# setup_final.sh - 在 Jetson TX2 上編譯並載入驅動程式，再編譯 Qt 中控台
# 驅動程式的參數可以接在後面，例如：./setup_final.sh vault_pwd=1234 buzzer_active_low=1
set -e
cd "$(dirname "$0")"

echo "=== 1/4 編譯驅動程式 ==="
make -C drivers

echo "=== 2/4 載入驅動程式 ==="
# Lab9 的 demo.ko 使用相同的 LED 腳位，要先卸載
for module in demo smart_home_drv spi_demo; do
    sudo rmmod "$module" 2>/dev/null || true
done

# 先刪掉舊的裝置檔，否則會指到已經不存在的驅動程式
sudo rm -f /dev/smart_home /dev/spi_demo
sudo insmod drivers/smart_home_drv.ko "$@"
sudo insmod drivers/adc_driver/spi_demo.ko channel=0

# /dev/smart_home 會自動建立，/dev/spi_demo 要自己建立
sudo mknod -m 666 /dev/spi_demo c "$(awk '$2 == "spi_demo" { print $1 }' /proc/devices)" 0
sudo chmod 666 /dev/smart_home

echo "=== 3/4 準備 YOLO 模型 ==="
LAB9=~/Lab09_08/Code/yolov8n-pose
if [ ! -s models/yolov8n-pose.engine ] && [ -s $LAB9.engine ] && cmp -s $LAB9.onnx models/yolov8n-pose.onnx; then
    echo "直接使用這塊板子上 Lab9 轉換好的模型"
    cp $LAB9.engine models/
fi
if [ ! -s models/yolov8n-pose.engine ]; then
    echo "第一次執行要轉換模型，需要幾分鐘"
    /usr/src/tensorrt/bin/trtexec --onnx=models/yolov8n-pose.onnx \
        --saveEngine=models/yolov8n-pose.engine --fp16 --workspace=1024
fi

echo "=== 4/4 編譯 Qt 中控台 ==="
mkdir -p qt_app/build
(cd qt_app/build && cmake .. && make -j4)

if [ -z "$(fc-list :lang=zh-tw)" ]; then
    echo "注意：系統沒有中文字型，請執行 sudo apt install fonts-noto-cjk"
fi

echo
echo "完成，請依序執行："
echo "  node server/server.js            手機伺服器"
echo "  ./qt_app/build/alpha_smart_home  中控台"
echo "  ./qt_app/build/test_driver       硬體測試（請先關閉中控台）"
