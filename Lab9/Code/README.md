# Lab 9：多執行緒體感闖關遊戲 (`pose_game`)

於 **NVIDIA Jetson TX2 (JetPack 4.6 / TensorRT 8.2.1 / CUDA 10.2 / OpenCV 4.1.1)** 實作單一 Process、5 條執行緒的異質平行體感闖關遊戲。

## 系統架構（單一 Process、5 條執行緒）

| 執行緒            | 職責                                                                                        | 同步與阻塞機制（逾時 ≤ 200 ms）                                       |
| :---------------- | :------------------------------------------------------------------------------------------ | :--------------------------------------------------------------------- |
| `camera_thread` | GStreamer 擷取影像 (`appsink`)                                                            | `gst_app_sink_try_pull_sample` (100 ms) + `sem_post(frame_sem)`    |
| `main`          | TensorRT GPU YOLO-Pose 推論、姿勢判定、骨架與 UI 渲染                                       | `sem_timedwait(frame_sem, 100 ms)` + `g_state_mtx`                 |
| `timer_thread`  | 20 ms 節拍累計姿勢維持時間，滿 1.5 秒過關                                                   | `clock_nanosleep` (20 ms) + `g_state_mtx` + `sem_post(hw_sem)`   |
| `hw_thread`     | 控制 4 顆 LED (`/dev/demo`)、讀取 MCP3008 光敏電阻 (`/dev/spi_demo`) 動態調整信心度門檻 | `sem_timedwait(hw_sem, 100 ms)` + `g_state_mtx`                    |
| `button_thread` | 監聽 `/dev/button` 下降緣中斷事件，重置遊戲與 LED                                         | `poll(/dev/button, 150 ms)` + `g_state_mtx` + `sem_post(hw_sem)` |

## 檔案說明

- `pose_game.cpp`：主程式（5 條執行緒、GStreamer 擷取、UI 渲染與事件同步）
- `yolo_pose.hpp` / `yolo_pose.cpp`：TensorRT 8.2.1 YOLOv8n-pose 推論封裝（Pimpl 寫法、Letterbox 前處理、Top-1 後處理）
- `pose_judge.hpp`：關節角度計算與 4 關卡動作判定（雙手舉高、T 字平舉、單腳金雞獨立、深蹲達標）
- `cjk_text.hpp`：FreeType UTF-8 中文字體渲染
- `lab9_hw.h`：LED (`/dev/demo`)、ADC (`/dev/spi_demo`) 與計時工具函式
- `led_driver/`、`adc_driver/`、`button_driver/`：Linux 核心驅動模組
- `setup_lab9.sh` / `cleanup_lab9.sh`：載入與卸載核心驅動及 `/dev` 節點
- `export_onnx.py` / `build_engine.sh`：ONNX 匯出與 TX2 TensorRT FP16 engine 轉換腳本

## TX2 環境安裝與建置步驟

1. 安裝中文字型與開發套件：

   ```bash
   sudo apt update
   sudo apt install -y fonts-noto-cjk libfreetype6-dev libgstreamer1.0-dev libgstreamer-plugins-base1.0-dev
   ```
2. 準備 TensorRT Engine（於 PC 匯出 ONNX 後複製到 TX2 轉換）：

   ```bash
   # 在 TX2 上將 yolov8n-pose.onnx 轉為 FP16 engine
   chmod +x build_engine.sh
   ./build_engine.sh yolov8n-pose.onnx yolov8n-pose.engine
   ```
3. 編譯驅動程式與主程式：

   ```bash
   make drivers
   make
   ```
4. 載入核心驅動並執行：

   ```bash
   sudo ./setup_lab9.sh
   ./pose_game yolov8n-pose.engine
   # 若使用 CSI 鏡頭：
   ./pose_game --csi yolov8n-pose.engine
   # 若光敏電阻接線為越暗 ADC 越高，可加 --dark-high：
   ./pose_game --dark-thresh 250 yolov8n-pose.engine
   ```
5. 操作說明：

   - 按下實體按鈕（GPIO 481 下降緣中斷，30 ms 去彈跳）開始／重新挑戰遊戲（亦支援鍵盤 `r` 鍵測試）。
   - 依序維持 4 個指定動作各滿 1.5 秒，每過一關點亮對應 LED，4 顆全亮代表通關。
   - 按 `q` 鍵或 `Ctrl+C` 結束程式，所有執行緒會於 ≤ 200 ms 內自行結束並由主執行緒 `pthread_join` 回收。
6. 清理驅動：

   ```bash
   sudo ./cleanup_lab9.sh
   ```
