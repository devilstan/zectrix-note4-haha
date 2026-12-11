# ZECTRIX NOTE4 墨水屏参考 Demo

[English](README.md) | 中文

这是面向 ZECTRIX NOTE4 4.2 英寸黑白墨水屏硬件的独立开源 ESP-IDF
参考工程，用于向第三方开发者展示墨水屏、音频、Wi-Fi、RTC、充电、LED、按键、
NFC 和电池检测能力。屏幕 UI 使用英文，并内置比例字宽 TRMNL16 ASCII 点阵字库。

工程只依赖本目录中的组件和 ESP-IDF Component Manager 下载的官方
`espressif/esp_codec_dev`，不依赖 NOTE4 商业固件、LVGL 或外部文件系统。
本项目是硬件能力 Demo 与驱动参考，不包含完整的 NOTE4 消费版固件或云服务。

> [!IMPORTANT]
> 本项目仅适用于黑白墨水屏版 ZECTRIX NOTE4，不适用于 NOTE4C。烧录本 Demo
> 会替换连接设备上现有的固件，执行烧录命令前请确认设备型号和准确串口。

![脚印局刷动画预览](main/assets/snow_path_footprints_preview.png)

## 项目亮点

- 400 × 300 SSD2683 黑白墨水屏
- 1bpp 全刷、1bpp 局刷与 4bpp / 16 灰阶全刷
- 灯塔、六步脚印动画和高对比度灰阶山景展示
- Wi-Fi RF、扬声器/麦克风回环、RTC、充电、电池、LED、三按键和 NFC 自检
- Flash、PSRAM、MAC 地址、外设与电源状态设备信息页
- NFC 打开网页、经临时 Wi-Fi 热点上传并保存 16 灰阶图片
- 内置 TRMNL16 ASCII 点阵字库，无运行时字体或文件系统依赖
- 长按下键 3 秒清屏、关闭外设并关机
- ZECTRIX Lab 以 MIT License 开源

## 构建和烧录

需要 ESP-IDF 5.4 或更高版本：

```bash
# 请在仓库根目录执行以下命令。
idf.py set-target esp32s3
idf.py build
idf.py -p /dev/ttyACM0 flash monitor
```

根据实际情况修改串口。退出监视器使用 `Ctrl+]`。第一次构建会下载音频编解码器
组件。详细说明见 [docs/QUICK_START.md](docs/QUICK_START.md)。

## 目录结构

```text
components/zectrix_epd/       SSD2683 墨水屏公开驱动
components/zectrix_board/     NOTE4 引脚与外设适配层
components/zectrix_demo_ui/   画布、点阵字库与英文演示 UI
components/zectrix_self_test/ 硬件自检实现
main/assets/                  内嵌显示素材
tools/                        图片、动画与字库转换工具
docs/                         集成、交互和验收文档
```

## 按键

| 操作 | 功能 |
| --- | --- |
| 按下上键 | 上一项 |
| 按下下键 | 下一项 |
| 单击 OK | 选择或确认 |
| 长按 OK 1.5 秒 | 返回或取消 |
| 长按下键 3 秒 | 白色全刷清屏、关闭外设并关机 |

电池供电时会释放 GPIO17 电源锁存；USB 供电时无法切断硬件电源，因此清屏后进入
深度睡眠。开机键与下键复用，程序要求开机后先松开按键，避免误触发关机。

## 展示内容

- 自动展示：依次轮播 1bpp 全刷灯塔、1bpp 局刷六步脚印、4bpp 十六灰阶山水画。
- 显示图库：可单独运行三个刷新场景并查看格式、数据量、耗时和返回值。
- 硬件测试：Wi-Fi RF、扬声器/麦克风声学回环、RTC、充电、电池、LED、三按键和 NFC。
- 设备信息：Flash、PSRAM、MAC、RTC/NFC 状态、电池电压及充电状态。
- 关于页面：Zectrix Lab 与 MIT License 信息。

4bpp 刷新前固定执行白色 1bpp 全刷，降低上一画面的残影。菜单局刷累计到一定次数
后自动做全刷，控制 UI 残影。

## 图片上传

完整烧录工程（含分区表）后，在设备菜单选择 **UPLOAD IMAGE**。用手机相机扫描
屏幕上的 Wi-Fi 二维码并确认加入；也可手动连接显示的 `ZECTRIX-XXXX` 热点并输入
本次密码。连接后触碰 NFC 或在手机浏览器打开
`http://192.168.4.1/`。选择图片并上传，网页会转换成 400 × 300 的 16 灰阶图，
成功后设备会保存并显示图片。长按 OK 退出并关闭上传热点；重启后可用
**SAVED IMAGE** 再次显示。

NFC 只提供网址，不会自动连接 Wi-Fi；进入上传模式会将 NFC 原有内容改写为该网址。
网页使用本地 HTTP，请仅在可信环境使用，勿分享临时热点密码。

## 量产配置

运行 `idf.py menuconfig`，进入 **Zectrix hardware showcase**：

- RF 目标 SSID 留空：扫描到任意 AP 即按展示模式通过。
- 配置目标 SSID：必须连续 3 次找到该 SSID，且 RSSI 达到门限，默认 `-70 dBm`。
- NFC URL 默认 `https://www.zectrix.com`；测试会备份 NFC 用户区，临时写入并
  回读验证，测试结束后恢复原数据。

## 开源说明

本 Demo 版权归 Zectrix Lab 所有，采用 [MIT License](LICENSE)。第三方依赖和
字库授权见 [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md)。EPD 集成接口见
[docs/EPD_API.md](docs/EPD_API.md)，硬件引脚见
[docs/HARDWARE.md](docs/HARDWARE.md)，测试判定见
[docs/TEST_CRITERIA.md](docs/TEST_CRITERIA.md)。
欢迎参与改进，提交前请阅读 [CONTRIBUTING.md](CONTRIBUTING.md)。

## 官方链接

- [ZECTRIX NOTE4 产品网页](https://www.zectrix.com/note4.html)
- [ZECTRIX 开发者 Wiki](https://wiki.zectrix.com/)
