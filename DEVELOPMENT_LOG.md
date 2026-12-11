# ZECTRIX NOTE4 二次開發紀錄

## 專案概況

- 裝置：ZECTRIX NOTE4 黑白電子紙版（ESP32-S3）
- 參考專案：[itopinion/zectrix-note4-epd-demo](https://github.com/itopinion/zectrix-note4-epd-demo)
- 韌體框架：ESP-IDF 5.4.2；此專案不是 PlatformIO 專案
- 顯示器：4.2 吋、400 x 300、SSD2683
- 本紀錄建立日期：2026-12-10

## 2026-12-11 目前環境

目前工作區是 `D:\workspace_local\zectrix-note4-haha`；以下原紀錄中的
`C:\zectrix-note4-build` 與 `C:\Users\devil` 是另一個環境的歷史路徑。

- EIM CLI 與 ESP-IDF 5.4.2 已安裝，ESP-IDF 位於 `C:\Users\cyenm\esp\v5.4.2\esp-idf`。
- EIM 設定檔位於 `C:\Users\cyenm\.espressif\tools`，工具鏈位於 `C:\Espressif\tools`。
- EIM 的解壓錯誤造成 Xtensa 與 RISC-V 編譯器缺檔，已使用雜湊驗證的官方封存檔修復。
- CMake 路徑已加入目前 Windows 使用者的 PATH；新終端機才會自動載入。
- 已在目前工作區完成建置，產物為 `build\zectrix_epd_demo.bin`，並燒錄至 COM7 裝置。
- EIM 啟動時可能出現 PowerShell Security 模組的 Proxy 警告，但此次建置成功。

在目前工作區開啟新的 PowerShell，使用：

```powershell
$env:PYTHONUTF8 = '1'
$env:CCACHE_DISABLE = '1'
eim run --esp-idf-json-path "$env:USERPROFILE\.espressif\tools" --do-not-track true "idf.py build" v5.4.2
```

使用既有終端機時，若找不到 `eim` 或 CMake，請重新開啟終端機。
燒錄前仍須重新確認裝置型號及 COM 埠。

## 已完成

1. 將公開參考 Demo 下載至目前 VS Code 工作區。
2. 安裝 Espressif EIM，完成 ESP-IDF 5.4.2 與 ESP32-S3 建置工具安裝。
3. 修復 EIM 解壓 Xtensa GCC 時缺失 `cc1` 的問題。原始不完整工具目錄保留在：
   `C:\Espressif\tools\xtensa-esp-elf\esp-14.2.0_20241119\xtensa-esp-elf.eim-incomplete`
4. 由於 Windows 工具鏈在含中文的 OneDrive 路徑遇到路徑／編碼問題，建立 ASCII 路徑建置副本：
   `C:\zectrix-note4-build`
5. 在 ASCII 路徑副本以 ESP32-S3 設定成功建置 Demo。
   - 產物：`C:\zectrix-note4-build\build\zectrix_epd_demo.bin`
   - 映像大小：1,015,408 bytes
   - Factory app 分割區：3 MiB，建置檢查顯示剩餘 68%
6. 將 Bootloader、分割表及應用程式刷入 `COM5`。
   - Windows 裝置識別：Espressif USB Serial/JTAG，USB VID/PID `303A:1001`
   - 晶片回報：ESP32-S3 rev 0.2、16 MB Flash、8 MB PSRAM
   - esptool 寫入後 SHA 驗證通過
7. 透過序列監控確認裝置重啟並載入 `zectrix_epd_demo`。
   - ESP-IDF v5.4.2 啟動正常
   - PSRAM 記憶體測試通過
   - `zectrix_board` 初始化完成，RTC 與 NFC 回報可用
   - 序列監控已關閉，COM5 已釋放

## 程式入口

- ESP-IDF 入口：`main/app_main.cc` 的 `app_main()`
- `app_main()` 建立 `DemoApp` 並呼叫 `app.Run()`。
- 主要應用程式初始化及 UI 流程位於 `DemoApp::Run()`；程式入口與展示流程都在 `main/app_main.cc`。
- `main/CMakeLists.txt` 將 `app_main.cc` 編入主應用程式。

## 重要環境設定

目前 VS Code 工作區位於 OneDrive 中文路徑：

`C:\Users\devil\OneDrive\文件\PlatformIO\Projects\zectrix-note4`

該路徑曾造成 ESP-IDF Python 設定讀取編碼問題，以及 GCC／連結器處理路徑失敗。已成功建置和刷入的副本是：

`C:\zectrix-note4-build`

兩份目錄是獨立副本，不會自動同步。後續修改若要納入建置及刷機，請以 `C:\zectrix-note4-build` 為工作目錄，或先明確同步修改內容。避免只編輯 OneDrive 副本後，誤以為已刷入版本包含該修改。

建置時曾使用 `PYTHONUTF8=1`，並停用 ccache 以繞過 Windows 中文路徑問題。透過 EIM 管理環境執行 ESP-IDF 命令；PowerShell 的執行原則曾阻止直接載入 `export.ps1`。

## 後續操作參考

以下命令應在 `C:\zectrix-note4-build` 執行，並使用 ESP-IDF 5.4.2 的 EIM 環境：

```powershell
$env:PYTHONUTF8 = '1'
$env:CCACHE_DISABLE = '1'

# 設定目標（首次設定或更換目標時）
eim run "idf.py set-target esp32s3" v5.4.2

# 建置
eim run "idf.py build" v5.4.2

# 刷入已確認的 NOTE4 序列埠；會取代裝置目前韌體
eim run "idf.py -p COM5 flash" v5.4.2

# 查看序列啟動訊息；離開監控器使用 Ctrl+]
eim run "idf.py -p COM5 monitor" v5.4.2
```

若 `eim` 命令未加入 PATH，可由 EIM CLI 完整路徑呼叫：

`C:\Users\devil\AppData\Local\Microsoft\WinGet\Packages\Espressif.EIM-CLI_Microsoft.Winget.Source_8wekyb3d8bbwe\eim-cli-windows-x64.exe`

## 尚待確認

- 尚未以目視方式確認電子紙是否顯示 Demo 首頁或展示畫面；目前已確認的是韌體啟動及 RTC／NFC 等序列日誌。
- 尚未開始客製功能開發；下一步可從 `DemoApp::Run()` 的首頁流程著手，或先決定希望新增的功能。

## 刷機注意事項

此 Demo 僅適用黑白螢幕版 ZECTRIX NOTE4，不適用 NOTE4C。執行 flash 前再次確認裝置型號及序列埠；刷機會取代裝置目前韌體。
