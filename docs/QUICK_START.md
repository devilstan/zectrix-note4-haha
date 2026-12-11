# Quick start

## 1. Install ESP-IDF

Install ESP-IDF 5.4 or later and open an ESP-IDF-enabled shell. Confirm that
the tools are available:

```bash
idf.py --version
```

## 2. Configure and build

From the standalone demo directory:

```bash
idf.py set-target esp32s3
idf.py build
```

The supplied defaults select 16 MB flash, octal PSRAM and a 3 MB factory app
partition. `set-target` creates a local `sdkconfig`; delete that generated file
before changing targets or applying revised defaults to a previously configured
copy.

## 3. Flash and monitor

```bash
idf.py -p /dev/ttyACM0 flash monitor
```

On Linux, the device may appear as `/dev/ttyACM0` or `/dev/ttyUSB0`. On macOS,
look for `/dev/cu.usbmodem*`; on Windows, use the corresponding `COM` port.

Exit the monitor with `Ctrl+]`.

## 4. First run

If the device has no saved Wi-Fi connection, scan the setup screen's Wi-Fi QR
code and confirm joining its `ZECTRIX-XXXX` network. Alternatively, connect
using the displayed SSID and password. Open `http://192.168.4.1/` if the setup
page does not appear automatically, then select the home Wi-Fi and enter its
password. Hold OK to skip setup or hold DOWN to shut down.

After the splash screen, use UP/DOWN to move and OK to select. If no key is
pressed for 15 seconds, Auto Showcase begins. Hold OK for 1.5 seconds to
return. Hold DOWN for 3 seconds from any normal screen to clear the e-paper and
shut down.

For a complete hardware check, open **Hardware Tests**, select **Run All
Tests**, and follow the on-screen English prompts. Have the following ready:

- a visible 2.4 GHz Wi-Fi access point;
- a reasonably quiet environment for the acoustic loopback;
- USB power and a connected battery for the charging test;
- an NFC-capable phone for field detection.

## Configuration

```bash
idf.py menuconfig
```

Use **Zectrix hardware showcase** to set a qualification SSID, RSSI threshold
and temporary NFC URL. Rebuild and reflash after changing configuration.

## Common problems

### The component download fails

Check network access to the ESP Component Registry, then retry `idf.py build`.
The required component and version constraint are declared in
`main/idf_component.yml`.

### The board repeatedly resets after flashing

Confirm the target is `esp32s3`, the physical board has 16 MB flash and octal
PSRAM, and the whole project—not only the app image—was flashed.

### BUSY timeout during an e-paper refresh

Confirm the board revision and display cable, then verify the EPD pin mapping
in `components/zectrix_epd/zectrix_epd.cc`. Do not start a partial refresh
before a successful full 1bpp base refresh.

### The board does not power off while connected to USB

This is expected. USB keeps the rail powered; the demo clears the panel and
enters deep sleep. Disconnect USB to validate battery-latch shutdown.

## Upload an image

Flash the complete project, including its updated partition table, before using
this feature. In the home menu select **UPLOAD IMAGE**. If the device is waiting
for Wi-Fi setup, hold OK to skip it and reach the home menu.

1. Scan the Wi-Fi QR code with the phone's camera and confirm joining the
   network. Alternatively, connect to the displayed `ZECTRIX-UP-XXXX` network
   using the password shown. A new password is generated for each session.
2. Tap the device's NFC tag to open the upload URL, or open
   `http://192.168.4.1/` in the phone browser. NFC does not join Wi-Fi
   automatically; the phone may warn that this network has no internet.
3. Select an image, check its preview and choose **上傳並顯示**. The browser
   fits it to 400 × 300 with white margins and converts it to 16 gray levels.
   Keep the page open until it confirms that saving and display have finished.
4. Hold OK on the device to stop the upload hotspot and return. The NFC tag
   retains the upload URL, replacing its prior contents. If NFC is unavailable,
   use the URL manually.

The latest image is retained across restarts; choose **SAVED IMAGE** to display
it again. The dedicated image partition uses two slots so an interrupted write
does not replace the previous valid image. Erasing flash deletes saved images.
The upload page uses local HTTP, not encrypted HTTPS; use it only in a trusted
environment and do not share the temporary hotspot password. Upload requests
are accepted only through the device hotspot, not its station connection.

## Image storage regression test

With a native C++17 compiler, run this from the repository root:

```bash
c++ -std=c++17 -I tests/image_store -I main main/image_store.cc \
    tests/image_store/image_store_test.cc -o image_store_test
./image_store_test
```

An exit status of zero means the simulated flash tests passed. They cover
interrupted writes, corruption fallback and I/O errors; they do not replace
testing on the device.
