# 阿爾法智慧宅的「夜幕守護計畫」 (Alpha Smart Home Final Project)

本專案依據 `PPT_Final/FinalProject2026_v3.pdf` 規格實作，針對 **NVIDIA Jetson TX2 (Linux 4.9 L4T)** 開發，整合 Qt5 多執行緒 GUI 中控台、Node.js 遠端雙人協同授權伺服器、OpenCV/YOLO 資料平行 AI 視覺辨識、MCP3008 光敏電阻環境調光，以及具備「黑盒子」稽核紀錄的 Linux Kernel Driver。

---

## 專案目錄結構

```
FinialProject/
├── setup_final.sh              # 一鍵編譯驅動程式、建立 /dev 節點並編譯 Qt 程式
├── cleanup_final.sh            # 卸載驅動程式與移除 /dev 節點
├── drivers/
│   ├── Makefile
│   ├── smart_home_ioctl.h      # User/Kernel 共用 IOCTL 指令與結構定義
│   ├── smart_home_drv.c        # /dev/smart_home 驅動 (4 LED + Vault IOCTL + 黑盒子 Ring Buffer + read)
│   └── adc_driver/
│       ├── Makefile
│       └── spi_demo.c          # /dev/spi_demo 驅動 (GPIO 軟體 SPI 讀取 MCP3008)
├── server/
│   ├── package.json
│   ├── server.js               # Node.js Express 遠端授權與即時狀態伺服器 (Port 8080)
│   └── public/index.html       # 手機端網頁介面 (含 "Authorize" / "Deny" 按鈕)
└── qt_app/
    ├── CMakeLists.txt
    ├── main.cpp
    ├── system_state.h          # 執行緒安全共享狀態與 Mutex 定義
    ├── hw_interface.h / .cpp   # /dev/smart_home (ioctl + read) 與 /dev/spi_demo 介面 (含模擬模式)
    ├── network_worker.h / .cpp # 執行緒 1：輪詢伺服器狀態並同步遠端遙測
    ├── sensor_worker.h / .cpp  # 執行緒 2：讀取 MCP3008 光敏數值、夜間調光與 LED 閃爍控制
    ├── camera_ai_worker.h/.cpp # 執行緒 3：GStreamer Camera + 資料平行 (cv::parallel_for_) 動態/顏色/AI 偵測
    ├── mainwindow.h / .cpp     # Qt5 GUI 主畫面與安全稽核黑盒子檢視器
    └── test_cli.cpp            # 命令列驅動程式測試工具 (ioctl + read 驗證)
```

---

## 硬體接線 (Jetson TX2 J21 Header)

| 元件 | TX2 GPIO | J21 Pin | 說明 |
|---|---|---|---|
| **LED1 (綠燈)** | GPIO 254 | Pin 22 | 系統正常運作指示 (恆亮) |
| **LED2 (黃燈)** | GPIO 398 | Pin 29 | 等待遠端授權 (閃爍) / 劇院與夜間調光 |
| **LED3 (藍燈)** | GPIO 389 | Pin 33 | 雙重驗證與 AI 通過解鎖 (恆亮) |
| **LED4 (紅燈)** | GPIO 388 | Pin 37 | 密碼錯誤 / 動態闖入 / 遠端拒絕警告 (閃爍) |
| **MCP3008 CLK** | GPIO 427 | Pin 23 | 軟體 SPI 時脈 (接光敏電阻 CH0) |
| **MCP3008 MISO** | GPIO 428 | Pin 21 | 軟體 SPI 資料輸入 (MCP3008 DOUT) |
| **MCP3008 MOSI** | GPIO 429 | Pin 19 | 軟體 SPI 資料輸出 (MCP3008 DIN) |
| **MCP3008 CS** | GPIO 430 | Pin 24 | 軟體 SPI 晶片選擇 (MCP3008 CS) |
| **Camera** | USB / CSI | - | `/dev/video0` (v4l2src) 或 `nvarguscamerasrc` |

---

## 編譯與執行步驟 (Jetson TX2)

### 1. 編譯並載入 Kernel Driver 與 Qt 應用程式
```bash
cd FinialProject
chmod +x setup_final.sh cleanup_final.sh
./setup_final.sh
```

### 2. 啟動 Node.js 遠端協同授權伺服器
```bash
cd FinialProject/server
npm install
node server.js
```
手機與 TX2 連至同一區網後，瀏覽器開啟 `http://<TX2_IP>:8080` 即可看到遠端授權網頁與 **"Authorize"** 按鈕。

### 3. 啟動 Qt 中控台
```bash
./FinialProject/qt_app/build/alpha_smart_home
```
> **預設保險室密碼**：`2026`（可在 `insmod smart_home_drv.ko vault_pwd="2026"` 自訂）。
> 若於無硬體環境測試，程式會自動進入模擬模式 (`Simulation Mode`) 並維持完整 UI 與黑盒子流程。

---

## 專案項目要求對照表

| 評分項目 | 實作內容 | 對應檔案 |
|---|---|---|
| **項目一 (10%)** GUI 介面 | 5 種快捷情境鍵 (回家/劇院/離家/保險室解鎖/上鎖)、密碼與門檻輸入、門鎖/警報/4 LED 數位訊號即時輸出 | `qt_app/mainwindow.cpp` |
| **項目二 (10%)** 遠端協同 | 密碼提交後通知伺服器，手機網頁點擊 `"Authorize"`，Qt 背景執行緒持續輪詢 `/api/auth/status` 確認後發送 `ioctl` | `server/server.js`, `server/public/index.html`, `qt_app/network_worker.cpp` |
| **項目三 (15%)** GPIO & 多執行緒 | 任務平行 (Network / Sensor+LED / Camera+AI / Qt UI 執行緒) + 資料平行 (`cv::parallel_for_`) + `std::mutex` 保護共享資源與 4 顆 LED 閃爍/恆亮 | `qt_app/main.cpp`, `qt_app/sensor_worker.cpp`, `qt_app/camera_ai_worker.cpp` |
| **項目四 (15%)** 光敏/LED/MCP3008 | `/dev/spi_demo` 讀取 MCP3008 ADC (0–1023)，低於黃昏門檻自動切換夜間模式並控制 LED 調光 | `drivers/adc_driver/spi_demo.c`, `qt_app/sensor_worker.cpp` |
| **項目五 (20%)** 視覺與 AI | 光感應觸發夜間模式或保險室解鎖時自動開啟 Camera 並嵌入 Qt 畫面，支援動態偵測、特定顏色識別證偵測與 YOLOv8 ONNX / HOG 人形偵測 | `qt_app/camera_ai_worker.cpp`, `qt_app/mainwindow.cpp` |
| **項目六 (20%)** 驅動程式強化 | `smart_home_drv.c` 實作 `ioctl` 黑盒子紀錄 (時間戳記、輸入密碼、結果) 寫入 Kernel Ring Buffer，並實作 `read()` 供 Qt 顯示 System Log | `drivers/smart_home_drv.c`, `drivers/smart_home_ioctl.h`, `qt_app/hw_interface.cpp` |
