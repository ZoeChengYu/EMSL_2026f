# Lab 9 · Jetson TX2 多執行緒體感闖關遊戲

CSI 或 USB 相機 → GStreamer → TensorRT YOLOv8n-Pose → 四關判定 → GPIO 進度燈。板端完成推論與繪圖，可直接接螢幕，或經 USB SSH 在 Mac 瀏覽。

## 1. 平台與接線

實測環境為 TX2、Linux 4.9.201-tegra、OpenCV 4.1.1、GStreamer 1.14.5、OV5693 CSI。使用 JetPack 4.6 系列的 CUDA 10.2、TensorRT 8.x 和相符的核心標頭。以下 GPIO 編號適用此板的 J21，不可直接套到其他開發板。斷電接線，確認共地、訊號電壓與限流電阻。

| 功能                | J21 實體腳位   | Linux GPIO         | 接法                                                       |
| ------------------- | -------------- | ------------------ | ---------------------------------------------------------- |
| LED1 至 LED4        | 22、29、33、37 | 254、398、389、388 | 每路串限流電阻，LED 負極接 GND                             |
| 按鈕                | 18             | 481                | 上拉，按下接 GND，下降緣中斷                               |
| CLK、MISO、MOSI、CS | 23、21、19、24 | 427、428、429、430 | MCP3008 第 13、12、11、10 腳                               |
| 光敏分壓            | MCP3008 CH0    | 軟體 SPI           | 分壓點接第 1 腳。VDD 與 VREF 接 3.3 V，AGND 與 DGND 接共地 |

## 2. 上傳到 TX2

連接 USB 資料線，確認板子開機。以下假設帳號為 nvidia、USB 位址為 192.168.55.1。首次 SSH 請核對主機金鑰。已有專案時直接從 Code 的上一層執行傳輸。更新前先備份板上的同名檔案。

```bash
git clone --depth 1 --filter=blob:none --sparse https://github.com/ZoeChengYu/EMSL_2026f.git
cd EMSL_2026f
git sparse-checkout set Lab9
cd Lab9
ssh nvidia@192.168.55.1 'mkdir -p ~/Lab09_08'
scp -r Code nvidia@192.168.55.1:Lab09_08/
ssh nvidia@192.168.55.1
```

## 3. 板端依賴與建置

以下在 TX2 執行。先確認 JetPack 已裝好，若套件齊全可離線建置。缺少一般開發工具時才執行 apt 指令。

```bash
cd ~/Lab09_08/Code
uname -r
ls /lib/modules/$(uname -r)/build/Makefile /usr/local/cuda/include/cuda_runtime_api.h
ls /usr/src/tensorrt/bin/trtexec /dev/video*
pkg-config --modversion opencv4 gstreamer-app-1.0 gstreamer-video-1.0
gst-inspect-1.0 nvarguscamerasrc
# 缺少以下套件時
sudo apt update
sudo apt install build-essential pkg-config util-linux libgstreamer1.0-dev libgstreamer-plugins-base1.0-dev gstreamer1.0-tools
```

缺少 OpenCV、CUDA、TensorRT 或核心標頭時，補裝同版 L4T / JetPack 的開發套件。保留 ui.bin，中文介面不需另外裝字型。儲存庫已附 ONNX，板端不需要 PyTorch。只有重匯模型時才在已裝 ultralytics 與 ONNX 的電腦執行 python3 export_onnx.py。

```bash
g++ -std=c++14 test_game.cpp -o test_game && ./test_game
make -B
make drivers
bash build_engine.sh yolov8n-pose.onnx yolov8n-pose.engine
sudo bash setup_lab9.sh
ls -l /dev/demo /dev/spi_demo /dev/button
```

前三個驅動為 demo、spi_demo、button_dev。setup 會釋放 Lab7 的 button_irq 和 GPIO 481，請先停止舊程式。引擎需在目標板以 trtexec 建立，輸入 1×3×320×320，輸出 1×56×2100。換板、模型或 TensorRT 版本時重建。同一台板已有相符 engine 可略過轉換。

## 4. 執行方式（三選一）

每次只開一份遊戲。run.sh 會鎖定本目錄、補建缺少的執行檔及 engine，裝置不可用時重建並載入驅動。改過源碼後先 make -B。

```bash
# TX2 圖形桌面，CSI
bash run.sh --dark-high --dark-thresh 410
# TX2 圖形桌面，USB /dev/video0，需支援 640×480 原始影像 30 FPS
bash run.sh --usb
# 沒有外接螢幕時在 SSH 終端保持下列程式執行
bash run.sh --headless --dark-high --dark-thresh 410
```

無螢幕模式等 live.jpg 出現後，在 Mac 另開終端，進入本機 Lab9/Code，執行以下指令並登入。瀏覽器開啟 http://127.0.0.1:19089/ 。預覽只監聽本機，若使用不同帳號、路徑或位址，修改 preview_mac.py 的 ssh 與遠端 cd 設定。

```bash
python3 preview_mac.py
```

- 實體按鈕開始或重置。桌面可按 r 測試、q 離開。無螢幕模式在 TX2 終端按 Ctrl+C。--auto-start 可跳過首次按鍵。--smooth 可對相鄰可信關節做座標平滑。
- 遮光與放開各量幾次，取兩組 ADC 的中點作 --dark-thresh。遮光讀值增加才加 --dark-high。410 是本次測試值。過暗時檢查紅色補光提示與信心度。
- run.sh 啟用 --evidence，stage1 至 stage4 在維持達 1.2 秒時存圖，stage5 是通關，stage6 是補光提示。再次啟動前備份舊截圖。直接執行 ./pose_game --csi 可不存圖。

## 5. 驗收

相機保持單人全身入鏡，先站在約 2.5 至 3 公尺處。每關需持續 1.5 秒。下表的 mask 為十進位，低位對應 LED1。

| 關卡     | 判定                                                  | mask |
| -------- | ----------------------------------------------------- | ---- |
| 雙手舉高 | 雙腕高於肩，上舉與肘角皆至少 140°                     | 1    |
| T 字平舉 | 外展 90±20°，肘角至少 150°，腕肩落差小於軀幹長 0.3 倍 | 3    |
| 單腳站立 | 雙踝高度差至少 0.25 倍軀幹長，支撐膝至少 150°         | 7    |
| 深蹲     | 雙膝角不超過 105°，髖膝落差小於軀幹長 0.6 倍          | 15   |

確認四燈全亮後按實體鍵，應回到第一關、passed=0、mask=0。單元測試使用合成骨架，不涵蓋實體接線。

## 6. 程式與除錯

- pose_game.cpp 使用相機、主迴圈、計時、硬體、按鈕五條應用執行緒。影格與遊戲狀態各有 mutex，以 frame_sem 及 hw_sem 同步。yolo_pose.cpp 處理推論，pose_judge.hpp 計算角度，game.hpp 忽略舊回合並檢查連續觀測。超過 400 ms 沒有新結果就重算。
- 畫面空白時檢查相機種類與使用中的程序。CSI 可先執行 gst-launch-1.0 nvarguscamerasrc num-buffers=5 ! fakesink。SSH 沒有桌面時用 --headless。
- 若出現 simulated 或 ISR disabled，檢查裝置權限與 lsmod。用 head -c 16 /dev/spi_demo 抽查，勿用無限讀取。核心模組版本錯誤時核對 uname -r 和核心標頭。
- 進度接近 100% 仍未過關時先讓關節完整入鏡。畫面完成度和連續計時分開。查看終端的 hold、passed、mask。
- 完成時先停止遊戲，確認出現 Cleanly exited，再視需要執行 sudo bash cleanup_lab9.sh 卸載專案驅動。不要在其他程式使用相同 GPIO 時卸載。
