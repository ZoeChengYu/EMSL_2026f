# 從 Mac 操作無螢幕的 TX2

TX2 負責相機、推論、GPIO、Qt 與手機服務。Mac 只透過 SSH 隧道連到虛擬桌面。手機仍直接連 TX2 的 8080 埠。

## 開始

1. 按照 [安裝說明](../README.md) 載入驅動並啟動手機服務。若 Qt 已開啟，先在畫面上關門上鎖並關閉 Qt，避免兩份程式同時控制硬體。
2. TX2 需具備 TightVNC、Openbox、xauth、mcookie、xdpyinfo 與 pgrep。可在 Ubuntu 執行以下指令安裝缺少的工具。

   ```bash
   sudo apt install tightvncserver openbox xauth util-linux x11-utils procps
   ```

3. 在 TX2 的另一個終端機切到 `FinialProject` 並執行 `./tools/start_vnc.sh`。依提示設定本次專用的 VNC 密碼。請保留終端機。如需在 SSH 斷線後繼續展示，可在 tmux 工作階段執行。
4. 在 Mac 雙擊 [TX2-螢幕共享.command](../tools/TX2-螢幕共享.command)，輸入 `帳號@TX2位址`，或從 Mac 的專案目錄執行以下指令。

   ```zsh
   ./tools/TX2-螢幕共享.command user@tx2.local
   ```

   將範例換成實際帳號與主機。首次連線請先核對 SSH 主機指紋。Mac「螢幕共享」開啟後輸入第 3 步的 VNC 密碼。鍵盤快捷鍵被 macOS 攔截時可改點 Qt 按鈕。

## 連線和結束

- TX2 使用顯示器 `:9`，VNC 僅監聽 `127.0.0.1:5909`。Mac 端點是 `vnc://127.0.0.1:15909`。不需要將 VNC 埠開放給區網。
- 若 Mac 視窗中斷，先在 Mac 啟動腳本的終端機按 Enter 結束舊隧道，再執行 Mac 腳本。若 TX2 的 Qt 還在執行，不要重複啟動。
- 結束展示時先在 Qt 上鎖並確認馬達回位，再關閉 Qt。TX2 腳本會結束它啟動的虛擬桌面。Mac 腳本按 Enter 結束，手機服務和驅動另按 [停止步驟](../README.md#停止) 關閉。
- 預覽模式 `SMART_HOME_VNC=1` 每次至少間隔 300 ms，以 208 × 156 的預覽圖放大顯示，日夜場景直接切換。AI 仍處理原始相機影格。若畫面延遲，切到「設定」觀察是否改善，並核對手機和實體 LED 狀態。

## 確認服務

在 TX2 上檢查裝置、服務與日誌。手機 API 顯示 `online: true` 代表 Qt 最近 3 秒內曾回報。

```bash
ls -l /dev/smart_home /dev/spi_demo /dev/video*
ss -ltn | grep -E ':(5909|8080) '
curl -sS http://127.0.0.1:8080/api/status
```

若 `:9` 已使用，請先查明是哪個工作階段。若顯示無法載入模型，檢查 Qt 終端機是否出現 `[YoloPoseTRT] Loaded`，以及本機的 TensorRT 引擎是否對應這塊板子。
