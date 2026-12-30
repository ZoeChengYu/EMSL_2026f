# EMSL_2026f

微算機系統實習 · 第 08 組 · NVIDIA Jetson TX2

## 期末專案｜阿爾法智慧宅

光敏電阻控制照明，離家警戒以相機偵測動態。保險室開門需要 Qt 密碼、第二人手機授權和 YOLO 人體與胸前識別證驗證。四顆 LED 顯示狀態，MG90S 控制門，核心驅動記錄操作結果。

| 想做的事 | 入口 |
| --- | --- |
| 安裝、接線、測試與排錯 | [FinialProject](FinialProject/README.md) |
| 從 Mac 使用虛擬桌面 | [螢幕共享](FinialProject/docs/ScreenSharing.md) |
| 進行實機展示 | [操作順序](FinialProject/docs/Demo.md) · [測試紀錄](FinialProject/docs/Verification.md) |
| 核對課程要求 | [期末專題 PDF](PPT_Final/FinalProject2026_v3.pdf) |
| 查閱相關實驗 | [Lab 7](Lab7/README.md) · [Lab 8](Lab8/Code/README.md) · [Lab 9](Lab9/README.md) |

## TX2 連線

請使用受信任的展示網路。Wi-Fi 密碼在提示時輸入，請勿寫入文件或腳本。

```bash
nmcli device status
sudo nmcli device wifi rescan
nmcli device wifi list
sudo nmcli --ask device wifi connect "你的 Wi-Fi 名稱"
hostname -I
```

手機與 TX2 連上同一網路後，啟動專案並開啟 `http://<TX2 的區網 IP>:8080/`。

## Lab 7 備忘

[Lab 7 專案](Lab7/) · [下載 Lab 7 資料夾](https://downgit.github.io/#/home?url=https://github.com/ZoeChengYu/EMSL_2026f/tree/main/Lab7)

以下指令只供使用 `/dev/demo` 的實驗。執行期末專案時請使用 `FinialProject/setup_final.sh`。

```bash
# 1. 查詢 demo 驅動的主編號
grep -w demo /proc/devices

# 2. 自動取得編號並建立節點 (或手動填入上方查到的數字，例如 238)
ledmajor=$(awk '$2=="demo" {print $1}' /proc/devices)
sudo mknod /dev/demo c "$ledmajor" 0
sudo chmod 666 /dev/demo

# 3. 確認節點已成功建立
ls -l /dev/demo
```
