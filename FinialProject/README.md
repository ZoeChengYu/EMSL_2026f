# 阿爾法智慧宅「夜幕守護計畫」

微算機系統實習期末專題，第 08 組，平台為 NVIDIA Jetson TX2（L4T / Linux 4.9）。

天黑時自動開燈、開鏡頭。保險室要通過「密碼、授權、AI 驗證」三關才會開門，每一次操作都記在驅動程式的黑盒子裡。

[現場展示](docs/Demo.md) · [接線圖](docs/TX2-J21.html) · [Mac 螢幕共享](docs/ScreenSharing.md) · [實測結果](docs/Verification.md) · [課程要求](../PPT_Final/FinalProject2026_v3.pdf)

最終版保留光敏電阻、四顆 LED、CSI 或 USB 相機、MG90S 伺服馬達、Qt 與手機控制。已移除 DHT11 與蜂鳴器，警報改由紅燈快閃及兩端畫面提示。舊版的溫濕度和蜂鳴器參數已停用。

## 安裝與啟動

在 TX2 使用與目前核心相符的標頭檔、Make、CMake、C++14 編譯器、Qt 5 Widgets、支援 GStreamer 的 OpenCV、Node.js 和中文字型。完整 AI 驗證需 JetPack 的 CUDA、TensorRT、trtexec 及相機支援。模型原檔在 [models](models/)，引擎由板子建立。手機服務只用 Node.js 內建模組。

**先確認轉臂周圍淨空。** 安裝腳本會卸載同名舊驅動和 Lab 9 的 demo 模組。先關閉會使用這些裝置的程式。下列步驟重現展示時的設定。

1. 進入儲存庫並編譯。所有終端機都以 `FinialProject` 為工作目錄。

   ```bash
   cd EMSL_2026f/FinialProject
   ./setup_final.sh close_on_load=0
   ls -l /dev/smart_home /dev/spi_demo
   ```

   `close_on_load=0` 避免載入時自動轉動，啟動前請確認門已關妥。不加此參數時預設會送出關門脈衝。換板或更換模型後請先備份並移開舊的 `models/yolov8n-pose.engine`，再重新編譯。

2. 第一個終端機執行 `node server/server.js` 並保留視窗。
3. 第二個終端機在 TX2 圖形桌面執行 `./qt_app/build/alpha_smart_home`。沒有螢幕時，改用 [Mac 螢幕共享](docs/ScreenSharing.md) 的 `./tools/start_vnc.sh`。一次只開一份中控台。
4. 用 `hostname -I` 查 TX2 區網位址。同一網路的手機開啟 `http://<TX2 的區網 IP>:8080/`，確認顯示「已連線」。更新網頁後請重新整理。

> 這是教學展示系統。手機 HTTP 介面沒有獨立帳號驗證，驅動裝置允許本機使用者存取，操作紀錄也會顯示輸入的密碼。請只用隔離的展示網路和示範碼，勿對外開放 8080。預設示範碼為 `2026`，可於載入時用 `vault_pwd` 參數更換。請勿使用真實帳號密碼。

## 停止

先按「上鎖」並確認轉臂回位，再關閉 Qt。回到手機伺服器終端機按 Ctrl+C，最後在 TX2 執行 `./cleanup_final.sh`。卸載會清除核心記憶體中的操作紀錄，請先完成展示。

## 接線（J21）

| 元件 | GPIO | Pin | 說明 |
|---|---|---|---|
| LED1 綠 | 254 | 22 | 系統正常 |
| LED2 黃 | 398 | 29 | 恆亮：照明；閃爍：等待手機授權 |
| LED3 藍 | 389 | 33 | 保險室已解鎖 |
| LED4 紅 | 388 | 37 | 快閃：警報；慢閃：離家警戒 |
| MCP3008 CLK / DOUT / DIN / CS | 427 / 428 / 429 / 430 | 23 / 21 / 19 / 24 | 光敏電阻接 CH0 |
| MG90S 伺服馬達訊號 | 397 | 13 | 橘線接訊號，紅線接符合額定的獨立電源，棕線接電源負極並與 TX2 共地 |

[J21 排針圖](docs/TX2-J21.html) 可下載到本機用瀏覽器開啟。表中 Pin 為實體腳號，GPIO 為 Linux 編號。

請先正常關機並斷電再換線。伺服馬達的電源不可以接 GPIO 或 3.3 V。預設載入驅動後會送出關門訊號，若測試時需要保持靜止，可加 `close_on_load=0`。開關門角度可調整 `door_closed_us` 與 `door_open_us`（預設 1000 與 2000，範圍 1000 至 2000 µs）。

警報由紅燈快閃、手機與中控台畫面提示。腳位可參考 [NVIDIA TX2 腳位表](https://github.com/NVIDIA/jetson-gpio/blob/master/lib/python/Jetson/GPIO/gpio_pin_data.py#L250-L270)。

## 更新頻率與判斷條件

- 光敏電阻每 50 ms 取樣。預設越暗數值越高，達 410 進入夜間，降至 400 或以下回到白天。設定頁可調整門檻與極性。
- Qt 每 100 ms 更新介面，燈號以 125 ms 為節拍。Qt 每輪回報後等待 120 ms，手機頁前景每輪等待 200 ms，背景等待 1 秒。
- 離家模式開啟相機，10 秒後開始偵測闖入。警報解除後會重新倒數。夜間自動啟動的鏡頭在天亮後仍會保持開啟，可在鏡頭分頁手動關閉。
- 手機授權後需有 1.5 秒內的影格、已載入的 YOLO 模型、人體、胸前指定色塊且沒有異常動態。預設識別證為藍色，可改為綠、黃或紅。展示取消時請按「取消驗證」，避免授權持續等待。

## 程式結構

```
drivers/smart_home_drv.c   LED、門、警報與黑盒子（/dev/smart_home）
drivers/adc_driver/        MCP3008 光敏電阻（/dev/spi_demo）
server/server.js           手機伺服器
server/public/index.html   手機頁面
qt_app/
  home_state.h             所有執行緒共用的狀態與互斥鎖
  rules.h                  天黑、燈號、AI 驗證的判斷規則
  actions.cpp              使用者的操作，中控台和手機共用
  hardware.cpp             呼叫兩個驅動程式
  sensor_worker.cpp        執行緒 1：感測器、燈號與警報
  network_worker.cpp       執行緒 2：手機授權與遙控
  camera_worker.cpp        執行緒 3：鏡頭、YOLO、動態與識別證顏色
  mainwindow.cpp           中控台畫面
  house_view.cpp           會跟著感測器變化的房子
```

## 解鎖流程

1. 在中控台按「保險室解鎖」輸入密碼。密碼錯誤會直接發出警報，不會通知手機。
2. 密碼正確後手機跳出授權通知。拒絕授權也會發出警報。
3. 授權後，鏡頭必須看到「胸前掛著指定顏色識別證的人」，而且沒有異常動態。
4. 三項都通過才送出解鎖的 ioctl。驅動程式確認後亮藍燈並開門。

沒有鏡頭、畫面停住或 YOLO 沒載入時，一律不會解鎖。保險室上鎖時，手機和中控台都不能單獨開門，由驅動程式把關。

## 對應評分項目

| 項目 | 內容 | 主要檔案 |
|---|---|---|
| 一、GUI | 四個快捷鍵（F1~F4）、密碼與設定輸入、燈號輸出 | `mainwindow.cpp` |
| 二、雙人協同 | 手機授權，Qt 每 0.12 秒輪詢伺服器 | `server.js`、`network_worker.cpp` |
| 三、多執行緒 | 三個背景執行緒（任務平行）、`cv::parallel_for_`（資料平行）、互斥鎖、四顆 LED | `main.cpp`、`*_worker.cpp` |
| 四、光敏電阻 | MCP3008 讀取光線，天黑自動開燈 | `spi_demo.c`、`sensor_worker.cpp` |
| 五、視覺與 AI | 天黑自動開鏡頭、YOLOv8n-Pose 找人、動態與顏色偵測 | `camera_worker.cpp` |
| 六、驅動程式 | ioctl 寫入黑盒子，`read()` 讀出顯示在「紀錄」分頁 | `smart_home_drv.c` |
| 額外硬體 | 伺服馬達開門 | `smart_home_drv.c` |

## 測試

規則測試不需要裝置。下方第二條指令僅限接妥馬達的 TX2，執行前請關閉中控台、清空轉臂周圍並保留所需紀錄。

```bash
g++ -std=c++14 qt_app/test_rules.cpp -o /tmp/test_rules && /tmp/test_rules   # 任何電腦都能執行
./qt_app/build/test_driver --servo   # 僅發送關門訊號，已在關門位置時可能看不出動作
```

單項測試前先關閉中控台並確認沒有警報進行中。省略參數會執行完整驅動測試，使用預設示範碼及測試用授權旗標，會清除紀錄及開關門。雙人與 AI 流程請另外依展示文件驗證。

板上可用 `grep . /sys/module/smart_home_drv/parameters/{servo_gpio,servo_pulses,servo_last_us}` 確認腳位、最近一次指令的脈衝數與最後一次高電位時間（µs）。後兩者是驅動程式的輸出紀錄，實際角度需現場確認。若腳位顯示 -1，執行 `sudo dmesg | grep smart_home` 查看原因。更新驅動原始碼後需要重新編譯、載入才會生效。

## 常見問題

- **手機顯示離線**：先在 TX2 執行 `curl -sS http://127.0.0.1:8080/api/status`。確認 Node 正在運行，Qt 設定的伺服器 IP 預設是 `127.0.0.1`。手機網址要使用 TX2 的區網位址。
- **共享畫面落後**：使用 `SMART_HOME_VNC=1` 啟動 Qt，詳見 [延遲測量](docs/Verification.md)。

- **鏡頭打不開**：程式會先試 CSI 再試 USB，也可以用環境變數 `CAMERA_PIPELINE` 指定 GStreamer pipeline。
- **白天被當成晚上**：在「設定」分頁調整天黑門檻，或切換「越暗數值越高」。
- **中控台沒有中文字**：執行 `sudo apt install fonts-noto-cjk`。
