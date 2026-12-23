# 阿爾法智慧宅「夜幕守護計畫」

微算機系統實習期末專題，第 08 組，平台為 NVIDIA Jetson TX2（L4T / Linux 4.9）。

天黑時自動開燈、開鏡頭。保險室要通過「密碼、授權、AI 驗證」三關才會開門，每一次操作都記在驅動程式的黑盒子裡。

## 執行

```bash
./setup_final.sh                   # 編譯並載入驅動程式、轉換 YOLO 模型、編譯中控台
node server/server.js              # 手機伺服器，不需要 npm install
./qt_app/build/alpha_smart_home    # 中控台
```

手機和 TX2 連到同一個網路，開啟 `http://<TX2 的 IP>:8080`。預設密碼是 `2026`，要更改可執行 `./setup_final.sh vault_pwd=1234`。結束後執行 `./cleanup_final.sh`。

## 接線（J21）

| 元件                          | GPIO                  | Pin               | 說明                                                         |
| ----------------------------- | --------------------- | ----------------- | ------------------------------------------------------------ |
| LED1 綠                       | 254                   | 22                | 系統正常                                                     |
| LED2 黃                       | 398                   | 29                | 恆亮：照明；閃爍：等待手機授權                               |
| LED3 藍                       | 389                   | 33                | 保險室已解鎖                                                 |
| LED4 紅                       | 388                   | 37                | 快閃：警報；慢閃：離家警戒                                   |
| MCP3008 CLK / DOUT / DIN / CS | 427 / 428 / 429 / 430 | 23 / 21 / 19 / 24 | 光敏電阻接 CH0                                               |
| DHT11 訊號                    | 396                   | 7                 | 電源接 3.3V，訊號線要有上拉電阻（模組通常已內建）            |
| 蜂鳴器訊號                    | 296                   | 16                | 使用有源蜂鳴器模組；低電位觸發的要加 `buzzer_active_low=1` |
| 伺服馬達訊號                  | 397                   | 13                | 電源用外接 5V，**負極要和 TX2 的 GND 相接**            |

伺服馬達的電源不可以接 GPIO 或 3.3V，否則可能讓 TX2 重開機或損壞。開關門角度不對時，調整 `door_closed_us` 與 `door_open_us`（預設 1000 與 2000）。

DHT11、蜂鳴器、伺服馬達沒接也能執行，畫面會顯示「沒有讀到」，其他功能不受影響。

## 程式結構

```
drivers/smart_home_drv.c   LED、門、警報、溫濕度與黑盒子（/dev/smart_home）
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

| 項目          | 內容                                                                            | 主要檔案                              |
| ------------- | ------------------------------------------------------------------------------- | ------------------------------------- |
| 一、GUI       | 四個快捷鍵（F1~F4）、密碼與設定輸入、燈號輸出                                   | `mainwindow.cpp`                    |
| 二、雙人協同  | 手機授權，Qt 每 0.3 秒輪詢伺服器                                                | `server.js`、`network_worker.cpp` |
| 三、多執行緒  | 三個背景執行緒（任務平行）、`cv::parallel_for_`（資料平行）、互斥鎖、四顆 LED | `main.cpp`、`*_worker.cpp`        |
| 四、光敏電阻  | MCP3008 讀取光線，天黑自動開燈                                                  | `spi_demo.c`、`sensor_worker.cpp` |
| 五、視覺與 AI | 天黑自動開鏡頭、YOLOv8n-Pose 找人、動態與顏色偵測                               | `camera_worker.cpp`                 |
| 六、驅動程式  | ioctl 寫入黑盒子，`read()` 讀出顯示在「紀錄」分頁                             | `smart_home_drv.c`                  |
| 額外感測器    | DHT11 溫濕度、蜂鳴器警報、伺服馬達開門                                          | `smart_home_drv.c`                  |

## 測試

```bash
g++ -std=c++14 qt_app/test_rules.cpp -o /tmp/test_rules && /tmp/test_rules   # 任何電腦都能執行
./qt_app/build/test_driver                                                   # 在 TX2 上測試實體硬體
```

## 常見問題

- **鏡頭打不開**：程式會先試 CSI 再試 USB，也可以用環境變數 `CAMERA_PIPELINE` 指定 GStreamer pipeline。
- **白天被當成晚上**：在「設定」分頁調整天黑門檻，或切換「越暗數值越高」。
- **中控台沒有中文字**：執行 `sudo apt install fonts-noto-cjk`。
