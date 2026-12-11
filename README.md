# ZECTRIX NOTE4 墨水屏參考 Demo

這是面向 ZECTRIX NOTE4 4.2 吋黑白電子紙硬體的獨立開源 ESP-IDF 參考專案，
透過英文裝置介面展示電子紙、音訊、Wi-Fi、RTC、充電、LED、按鍵、NFC 與電池監測功能。

本專案自成一體，不依賴 NOTE4 商用韌體、LVGL 或外部檔案系統；它是硬體展示與驅動
參考程式，不包含完整的 NOTE4 消費型韌體或雲端服務。

> [!IMPORTANT]
> 本專案僅適用於黑白電子紙版 ZECTRIX NOTE4，不相容於 NOTE4C。燒錄會取代裝置目前
> 的韌體，請先確認裝置型號及正確序列埠。

![腳印局部更新動畫預覽](main/assets/snow_path_footprints_preview.png)

## 專案特色

- 400 × 300 SSD2683 電子紙顯示器
- 1bpp 全螢幕更新、1bpp 局部更新，以及 4bpp／16 灰階全螢幕更新
- 顯示圖庫：燈塔、六步腳印動畫與高對比灰階山景
- Wi-Fi RF 掃描、揚聲器／麥克風聲學回環、PCF8563 RTC、充電、LED、三按鍵與 NFC 自我測試
- 裝置資訊頁：Flash、PSRAM、MAC 位址、周邊設備與電源狀態
- 內嵌比例字寬 TRMNL16 ASCII 點陣字型，不需執行時字型或檔案系統
- 長按下鍵 3 秒可清除畫面並關機
- 由 ZECTRIX Lab 以 MIT License 授權

## 建置與燒錄

需求：ESP-IDF 5.4 或更新版本，以及 ZECTRIX NOTE4 4.2 吋 ESP32-S3 黑白電子紙板。
請在專案根目錄執行：

```bash
idf.py set-target esp32s3
idf.py build
idf.py -p <序列埠> flash monitor
```

將 `<序列埠>` 替換為裝置的序列埠（例如 Windows 的 `COM5` 或 Linux 的
`/dev/ttyACM0`）。離開序列監控器請按 `Ctrl+]`。第一次設定／建置會下載官方
`espressif/esp_codec_dev` 元件；在相同建置目錄重跑 `idf.py build` 會使用增量編譯，
無須每次清除建置資料。

詳細設定與疑難排解請參閱 [docs/QUICK_START.md](docs/QUICK_START.md)。

## 按鍵操作

| 操作 | 功能 |
| --- | --- |
| 按下上鍵 | 上一個項目 |
| 按下下鍵 | 下一個項目 |
| 單擊 OK | 選取或確認 |
| 長按 OK（1.5 秒） | 返回或取消 |
| 長按下鍵（3 秒） | 清除畫面、關閉周邊設備並關機 |

主畫面閒置 15 秒後會自動開始展示。電池供電時，關機會釋放硬體電源鎖存；
USB 供電時無法切斷硬體電源，清除畫面後裝置會進入深度睡眠。

## 展示選單

```text
開機畫面
  -> 主畫面
     |-- 自動展示
     |    `-- 1bpp 全螢幕 -> 1bpp 局部 -> 4bpp 全螢幕
     |-- 顯示圖庫
     |    |-- 燈塔 / 1bpp 全螢幕
     |    |-- 腳印 / 1bpp 局部
     |    |-- 山景 / 4bpp 全螢幕
     |    `-- 執行全部場景
     |-- 硬體測試
     |    |-- 執行全部測試
     |    `-- 個別選取
     |         `-- Wi-Fi RF / 音訊 / RTC / 電源 / LED / 按鍵 / NFC
     |-- 裝置資訊
     `-- 關於與授權
```

4bpp 場景前會先執行白色 1bpp 全螢幕更新，以減少殘影。介面中的局部更新也會定期
改為全螢幕更新，以限制累積殘影。

## 圖片上傳

完整燒錄專案（包含分割表）後，在裝置選單選擇 **UPLOAD IMAGE**。使用手機相機掃描
螢幕上的 Wi-Fi QR Code 並確認連線；也可以手動連接畫面顯示的 `ZECTRIX-UP-XXXX`
熱點，並輸入本次顯示的密碼。連線後，觸碰 NFC 標籤或在手機瀏覽器開啟
`http://192.168.4.1/`。選取圖片並上傳，網頁會將圖片轉換為 400 × 300、16 階灰度，
成功後裝置會儲存並顯示圖片。長按 OK 可離開並關閉上傳熱點；重新開機後可選擇
**SAVED IMAGE** 再次顯示。

NFC 僅提供網址，不會自動連接 Wi-Fi。進入上傳模式會以該網址改寫 NFC 原有內容。
上傳網頁使用本機 HTTP，請只在可信任的環境使用，勿分享臨時熱點密碼。

## 設定

執行 `idf.py menuconfig`，再選擇 **Zectrix hardware showcase**：

- `Optional Wi-Fi SSID for RF qualification`：留空時使用一般掃描模式；設定 SSID 後，
  必須連續三次符合條件才算通過。
- `RF qualification threshold (dBm)`：RSSI 門檻，預設為 `-70`。
- `Temporary NFC demonstration URL`：NFC 示範網址，預設為 `https://www.zectrix.com`。

## 專案目錄

```text
components/zectrix_epd/       SSD2683 電子紙公開驅動程式
components/zectrix_board/     NOTE4 腳位與周邊設備介面
components/zectrix_demo_ui/   畫布、點陣字型與英文展示介面
components/zectrix_self_test/ 硬體測試實作
main/assets/                  內嵌顯示素材
tools/                        素材與字型轉換工具
docs/                         整合與驗證指南
```

EPD 公開介面請參閱 [docs/EPD_API.md](docs/EPD_API.md)；硬體腳位與測試說明請參閱
[docs/HARDWARE.md](docs/HARDWARE.md) 和 [docs/TEST_CRITERIA.md](docs/TEST_CRITERIA.md)。

## 圖片素材格式

- 1bpp：400 × 300，逐列排列、最高位元優先；`0` 為黑、`1` 為白，共 15,000 位元組。
- 4bpp：400 × 300，每位元組儲存兩個像素，左側像素放在高半位元組；`0` 為黑、
  `15` 為白，共 60,000 位元組。

重新產生素材：

```bash
python tools/prepare_1bpp.py input.png output.png output.bin
python tools/prepare_4bpp.py input.png output.png output.bin
python tools/generate_ascii_font.py --help
```

腳印動畫產生工具說明：`tools/prepare_footprint_animation.py --help`。

## 授權

Copyright (c) 2026 Zectrix Lab，採用 [MIT License](LICENSE)。
第三方授權資訊請參閱 [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md)。
歡迎參與改進，詳情請參閱 [CONTRIBUTING.md](CONTRIBUTING.md)。

## 官方連結

- [ZECTRIX NOTE4 產品頁面](https://www.zectrix.com/en/note4.html)
- [ZECTRIX 開發者 Wiki](https://wiki.zectrix.com/)
