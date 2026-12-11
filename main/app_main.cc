#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <iterator>

#include "esp_flash.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_mac.h"
#include "esp_sleep.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "image_store.h"
#include "zectrix_board.h"
#include "zectrix_demo_ui.h"
#include "zectrix_epd.h"
#include "zectrix_nfc.h"
#include "zectrix_self_test.h"
#include "zectrix_wifi_setup.h"

extern "C" {
extern const uint8_t kLighthouse1bppStart[]
    asm("_binary_lighthouse_400x300_1bpp_bin_start");
extern const uint8_t kLighthouse1bppEnd[]
    asm("_binary_lighthouse_400x300_1bpp_bin_end");
extern const uint8_t kSnowPath1bppStart[]
    asm("_binary_snow_path_400x300_1bpp_bin_start");
extern const uint8_t kSnowPath1bppEnd[]
    asm("_binary_snow_path_400x300_1bpp_bin_end");
extern const uint8_t kFootprintAnimationStart[]
    asm("_binary_footprint_animation_bin_start");
extern const uint8_t kFootprintAnimationEnd[]
    asm("_binary_footprint_animation_bin_end");
extern const uint8_t kMountain4bppStart[]
    asm("_binary_mountain_400x300_4bpp_bin_start");
extern const uint8_t kMountain4bppEnd[]
    asm("_binary_mountain_400x300_4bpp_bin_end");
}

namespace {

constexpr char kTag[] = "epd_showcase";
constexpr uint8_t kFootprintMagic[] = {'Z', 'F', 'P', '1'};
constexpr size_t kAnimationHeaderSize = 8;
constexpr size_t kStepHeaderSize = 12;
constexpr TickType_t kHomeIdleTimeout = pdMS_TO_TICKS(15000);

enum class ControlResult {
    kContinue,
    kSelected,
    kBack,
    kShutdown,
};

struct SceneResult {
    esp_err_t error = ESP_OK;
    int64_t elapsed_ms = 0;
    ControlResult control = ControlResult::kContinue;
};

uint16_t ReadLe16(const uint8_t* data) {
    return static_cast<uint16_t>(data[0]) |
           static_cast<uint16_t>(data[1] << 8);
}

class DemoApp {
public:
    DemoApp() : ui_(nullptr), tests_(&board_) {
        test_states_.fill(ZectrixTestState::kWait);
    }

    void Run() {
        esp_err_t err = board_.Init();
        if (err != ESP_OK) {
            ESP_LOGE(kTag, "board initialization failed: %s", esp_err_to_name(err));
        }

        zectrix_epd_config_t config = {};
        zectrix_epd_get_default_config(&config);
        err = zectrix_epd_new(&config, &epd_);
        if (err != ESP_OK) {
            ESP_LOGE(kTag, "EPD initialization failed: %s", esp_err_to_name(err));
            return;
        }
        ui_.SetEpd(epd_);
        ESP_ERROR_CHECK(ui_.ShowSplash());
        Wait(pdMS_TO_TICKS(1500), false);

        bool wifi_connected = false;
        char setup_ssid[33] = {};
        const esp_err_t wifi_error = zectrix_wifi_setup_start(
            &wifi_connected, setup_ssid, sizeof(setup_ssid));
        if (wifi_error != ESP_OK) {
            ESP_LOGE(kTag, "Wi-Fi startup failed: %s",
                     esp_err_to_name(wifi_error));
        } else if (!wifi_connected) {
            static constexpr const char* kSetupItems[] = {
                "SSID: %s", "PASS: zectrix-setup", "URL: 192.168.4.1"};
            char ssid_line[40] = {};
            std::snprintf(ssid_line, sizeof(ssid_line), "SSID: %s", setup_ssid);
            const char* setup_items[] = {
                ssid_line, kSetupItems[1], kSetupItems[2]};
            size_t selected = 0;
            ESP_ERROR_CHECK(ui_.ShowMenu(
                "WI-FI SETUP", setup_items, std::size(setup_items), selected,
                "Hold OK Skip  Hold DOWN Off", true));
            while (!zectrix_wifi_setup_phone_connected()) {
                ZectrixButtonEvent event;
                if (board_.WaitButton(&event, pdMS_TO_TICKS(250))) {
                    if (event.button == ZectrixButton::kDown &&
                        event.action == ZectrixButtonAction::kLongPress) {
                        Shutdown();
                    }
                    if (event.button == ZectrixButton::kOk &&
                        event.action == ZectrixButtonAction::kLongPress) {
                        break;
                    }
                }
            }
        }

        while (true) {
            const ControlResult result = RunHome();
            if (result == ControlResult::kShutdown) {
                Shutdown();
            }
        }
    }

private:
    ControlResult Wait(TickType_t duration, bool any_click_returns) {
        const TickType_t start = xTaskGetTickCount();
        while (xTaskGetTickCount() - start < duration) {
            ZectrixButtonEvent event;
            const TickType_t elapsed = xTaskGetTickCount() - start;
            const TickType_t remaining = duration > elapsed ? duration - elapsed : 0;
            if (!board_.WaitButton(&event,
                                   std::min(remaining, pdMS_TO_TICKS(100)))) {
                continue;
            }
            if (event.button == ZectrixButton::kDown &&
                event.action == ZectrixButtonAction::kLongPress) {
                return ControlResult::kShutdown;
            }
            if (event.button == ZectrixButton::kOk &&
                event.action == ZectrixButtonAction::kLongPress) {
                return ControlResult::kBack;
            }
            if (any_click_returns &&
                event.action == ZectrixButtonAction::kClick) {
                return ControlResult::kBack;
            }
        }
        return ControlResult::kContinue;
    }

    ControlResult RunMenu(const char* title, const char* const* items,
                          size_t count, const char* footer,
                          size_t* selected, TickType_t idle_timeout = portMAX_DELAY) {
        ESP_ERROR_CHECK(ui_.ShowMenu(title, items, count, *selected, footer, true));
        while (true) {
            ZectrixButtonEvent event;
            if (!board_.WaitButton(&event, idle_timeout)) {
                return ControlResult::kContinue;
            }
            if (event.button == ZectrixButton::kDown &&
                event.action == ZectrixButtonAction::kLongPress) {
                return ControlResult::kShutdown;
            }
            if (event.button == ZectrixButton::kOk &&
                event.action == ZectrixButtonAction::kLongPress) {
                return ControlResult::kBack;
            }
            if (event.action != ZectrixButtonAction::kClick) {
                continue;
            }
            if (event.button == ZectrixButton::kUp) {
                *selected = (*selected + count - 1) % count;
                ESP_ERROR_CHECK(ui_.ShowMenu(title, items, count, *selected,
                                             footer, false));
            } else if (event.button == ZectrixButton::kDown) {
                *selected = (*selected + 1) % count;
                ESP_ERROR_CHECK(ui_.ShowMenu(title, items, count, *selected,
                                             footer, false));
            } else if (event.button == ZectrixButton::kOk) {
                return ControlResult::kSelected;
            }
        }
    }

    ControlResult RunHome() {
        static constexpr const char* kItems[] = {
            "AUTO SHOWCASE", "DISPLAY GALLERY", "HARDWARE TESTS",
            "DEVICE INFO", "ABOUT & LICENSE", "CLEAR WI-FI SETUP",
            "UPLOAD IMAGE", "SAVED IMAGE"};
        size_t selected = 0;
        while (true) {
            const ControlResult menu = RunMenu(
                "ZECTRIX | HARDWARE SHOWCASE", kItems, std::size(kItems),
                "UP/DOWN Move  OK Select  Hold DOWN Off", &selected,
                kHomeIdleTimeout);
            if (menu == ControlResult::kShutdown) {
                return menu;
            }
            if (menu == ControlResult::kBack) {
                continue;
            }
            if (menu == ControlResult::kContinue) {
                selected = 0;
            }
            // A timeout and selecting AUTO SHOWCASE intentionally share the
            // same first action.
            if (selected == 0) {
                const ControlResult result = RunAutoShowcase();
                if (result == ControlResult::kShutdown) return result;
            } else if (selected == 1) {
                const ControlResult result = RunDisplayGallery();
                if (result == ControlResult::kShutdown) return result;
            } else if (selected == 2) {
                const ControlResult result = RunHardwareTests();
                if (result == ControlResult::kShutdown) return result;
            } else if (selected == 3) {
                const ControlResult result = RunDeviceInfo();
                if (result == ControlResult::kShutdown) return result;
            } else if (selected == 4) {
                ESP_ERROR_CHECK(ui_.ShowAbout());
                const ControlResult result = Wait(portMAX_DELAY, false);
                if (result == ControlResult::kShutdown) return result;
            } else if (selected == 5) {
                static constexpr const char* kConfirmItems[] = {
                    "CANCEL", "CLEAR AND RESTART"};
                size_t confirm_selected = 0;
                const ControlResult confirm = RunMenu(
                    "CLEAR WI-FI SETTINGS", kConfirmItems,
                    std::size(kConfirmItems), "", &confirm_selected);
                if (confirm == ControlResult::kShutdown) return confirm;
                if (confirm == ControlResult::kSelected &&
                    confirm_selected == 1) {
                    const esp_err_t clear_error =
                        zectrix_wifi_setup_clear_credentials();
                    if (clear_error != ESP_OK) {
                        ESP_LOGE(kTag, "Could not clear Wi-Fi settings: %s",
                                 esp_err_to_name(clear_error));
                        ESP_ERROR_CHECK(ui_.ShowMenu(
                            "WI-FI CLEAR FAILED", kConfirmItems,
                            std::size(kConfirmItems), 0,
                            "Try again or hold OK to back", true));
                        const ControlResult pause = Wait(
                            pdMS_TO_TICKS(2500), true);
                        if (pause == ControlResult::kShutdown) return pause;
                    } else {
                        ESP_LOGI(kTag, "Wi-Fi credentials cleared; restarting");
                        esp_restart();
                    }
                }
            } else if (selected == 6) {
                if (RunImageUpload() == ControlResult::kShutdown) {
                    return ControlResult::kShutdown;
                }
            } else if (selected == 7) {
                if (RunSavedImage() == ControlResult::kShutdown) {
                    return ControlResult::kShutdown;
                }
            }
        }
    }

    esp_err_t ShowGrayImage(const uint8_t* image) {
        esp_err_t error = ui_.ClearDisplay();
        if (error == ESP_OK) error = zectrix_epd_power_on(epd_);
        if (error == ESP_OK) {
            error = zectrix_epd_refresh_full_4bpp(
                epd_, image, ZECTRIX_EPD_4BPP_FRAME_BYTES);
        }
        const esp_err_t off = zectrix_epd_power_off(epd_);
        return error == ESP_OK ? off : error;
    }

    void ShowImageError(const char* title, esp_err_t error) {
        ESP_LOGE(kTag, "%s: %s", title, esp_err_to_name(error));
        const char* items[] = {esp_err_to_name(error)};
        const esp_err_t ui_error = ui_.ShowMenu(
            title, items, std::size(items), 0, "Hold OK Back  Hold DOWN Off", true);
        if (ui_error != ESP_OK) {
            ESP_LOGE(kTag, "image error display failed: %s",
                     esp_err_to_name(ui_error));
        }
    }

    void ProcessImageUpload() {
        uint8_t* image = nullptr;
        if (!zectrix_wifi_image_take(&image)) return;
        esp_err_t error = SaveImage(image, ZECTRIX_EPD_4BPP_FRAME_BYTES);
        if (error == ESP_OK) error = ShowGrayImage(image);
        heap_caps_free(image);
        zectrix_wifi_image_complete(error);
        if (error != ESP_OK) ShowImageError("IMAGE UPLOAD FAILED", error);
    }

    ControlResult RunImageUpload() {
        char ssid[33] = {};
        char password[17] = {};
        esp_err_t error = zectrix_wifi_image_start(
            ssid, sizeof(ssid), password, sizeof(password));
        if (error != ESP_OK) {
            ShowImageError("UPLOAD START FAILED", error);
            return Wait(portMAX_DELAY, false);
        }
        bool nfc_ready = false;
        if (board_.nfc() != nullptr) {
            error = board_.nfc()->WriteUriNdef("http://192.168.4.1/");
            nfc_ready = error == ESP_OK;
            if (!nfc_ready) {
                ESP_LOGE(kTag, "NFC upload URL write failed: %s",
                         esp_err_to_name(error));
            }
        }
        error = ui_.ShowImageUpload(ssid, password, nfc_ready);
        if (error != ESP_OK) {
            ESP_LOGE(kTag, "upload screen failed: %s", esp_err_to_name(error));
            const esp_err_t stop = zectrix_wifi_image_stop();
            if (stop != ESP_OK) {
                ESP_LOGE(kTag, "upload stop failed: %s", esp_err_to_name(stop));
            }
            uint8_t* queued = nullptr;
            if (zectrix_wifi_image_take(&queued)) {
                heap_caps_free(queued);
                zectrix_wifi_image_complete(error);
            }
            return ControlResult::kBack;
        }
        ControlResult result = ControlResult::kBack;
        while (true) {
            ProcessImageUpload();
            ZectrixButtonEvent event;
            if (!board_.WaitButton(&event, pdMS_TO_TICKS(150))) continue;
            if (event.button == ZectrixButton::kDown &&
                event.action == ZectrixButtonAction::kLongPress) {
                result = ControlResult::kShutdown;
                break;
            }
            if (event.button == ZectrixButton::kOk &&
                event.action == ZectrixButtonAction::kLongPress) {
                break;
            }
        }
        error = zectrix_wifi_image_stop();
        ProcessImageUpload();
        if (error != ESP_OK) {
            ShowImageError("UPLOAD STOP FAILED", error);
            const ControlResult pause = Wait(pdMS_TO_TICKS(2500), true);
            if (pause == ControlResult::kShutdown) result = pause;
        }
        return result;
    }

    ControlResult RunSavedImage() {
        auto* image = static_cast<uint8_t*>(
            heap_caps_malloc(ZECTRIX_EPD_4BPP_FRAME_BYTES,
                             MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
        if (image == nullptr) {
            ShowImageError("IMAGE LOAD FAILED", ESP_ERR_NO_MEM);
            return Wait(portMAX_DELAY, false);
        }
        esp_err_t error = LoadImage(image, ZECTRIX_EPD_4BPP_FRAME_BYTES);
        if (error == ESP_OK) error = ShowGrayImage(image);
        heap_caps_free(image);
        if (error != ESP_OK) ShowImageError("IMAGE LOAD FAILED", error);
        return Wait(portMAX_DELAY, false);
    }

    SceneResult RunLighthouse() {
        SceneResult result;
        const size_t size = static_cast<size_t>(kLighthouse1bppEnd -
                                                kLighthouse1bppStart);
        if (size != ZECTRIX_EPD_1BPP_FRAME_BYTES) {
            result.error = ESP_ERR_INVALID_SIZE;
            return result;
        }
        const int64_t start = esp_timer_get_time();
        result.error = zectrix_epd_power_on(epd_);
        if (result.error == ESP_OK) {
            result.error = zectrix_epd_refresh_full_1bpp(
                epd_, kLighthouse1bppStart, size);
        }
        zectrix_epd_power_off(epd_);
        result.elapsed_ms = (esp_timer_get_time() - start) / 1000;
        if (result.error == ESP_OK) {
            result.control = Wait(pdMS_TO_TICKS(2500), true);
        }
        return result;
    }

    SceneResult RunFootprints() {
        SceneResult result;
        const size_t background_size = static_cast<size_t>(
            kSnowPath1bppEnd - kSnowPath1bppStart);
        const size_t animation_size = static_cast<size_t>(
            kFootprintAnimationEnd - kFootprintAnimationStart);
        if (background_size != ZECTRIX_EPD_1BPP_FRAME_BYTES ||
            animation_size < kAnimationHeaderSize ||
            std::memcmp(kFootprintAnimationStart, kFootprintMagic,
                        sizeof(kFootprintMagic)) != 0) {
            result.error = ESP_ERR_INVALID_SIZE;
            return result;
        }

        const int64_t start = esp_timer_get_time();
        result.error = zectrix_epd_power_on(epd_);
        if (result.error == ESP_OK) {
            result.error = zectrix_epd_refresh_full_1bpp(
                epd_, kSnowPath1bppStart, background_size);
        }
        if (result.error == ESP_OK) {
            result.control = Wait(pdMS_TO_TICKS(900), true);
        }

        const uint16_t count = ReadLe16(kFootprintAnimationStart + 4);
        const uint8_t* cursor = kFootprintAnimationStart + kAnimationHeaderSize;
        for (uint16_t index = 0;
             result.error == ESP_OK &&
             result.control == ControlResult::kContinue && index < count;
             ++index) {
            if (static_cast<size_t>(kFootprintAnimationEnd - cursor) <
                kStepHeaderSize) {
                result.error = ESP_ERR_INVALID_SIZE;
                break;
            }
            const uint16_t x = ReadLe16(cursor);
            const uint16_t y = ReadLe16(cursor + 2);
            const uint16_t width = ReadLe16(cursor + 4);
            const uint16_t height = ReadLe16(cursor + 6);
            const uint16_t data_size = ReadLe16(cursor + 10);
            cursor += kStepHeaderSize;
            const size_t expected = static_cast<size_t>((width + 7) / 8) * height;
            if (data_size != expected ||
                data_size > static_cast<size_t>(kFootprintAnimationEnd - cursor)) {
                result.error = ESP_ERR_INVALID_SIZE;
                break;
            }
            const zectrix_epd_rect_t rect = {
                static_cast<int>(x), static_cast<int>(y),
                static_cast<int>(width), static_cast<int>(height)};
            result.error = zectrix_epd_refresh_partial_1bpp(
                epd_, &rect, cursor, data_size);
            cursor += data_size;
            if (result.error == ESP_OK) {
                result.control = Wait(pdMS_TO_TICKS(400), true);
            }
        }
        zectrix_epd_power_off(epd_);
        result.elapsed_ms = (esp_timer_get_time() - start) / 1000;
        if (result.error == ESP_OK &&
            result.control == ControlResult::kContinue) {
            result.control = Wait(pdMS_TO_TICKS(2200), true);
        }
        return result;
    }

    SceneResult RunMountain() {
        SceneResult result;
        const size_t size = static_cast<size_t>(kMountain4bppEnd -
                                                kMountain4bppStart);
        if (size != ZECTRIX_EPD_4BPP_FRAME_BYTES) {
            result.error = ESP_ERR_INVALID_SIZE;
            return result;
        }
        const int64_t start = esp_timer_get_time();
        // A true white 1bpp full refresh is deliberately performed before
        // every gray refresh to minimize visible history on this panel.
        result.error = ui_.ClearDisplay();
        if (result.error == ESP_OK) {
            result.error = zectrix_epd_power_on(epd_);
        }
        if (result.error == ESP_OK) {
            result.error = zectrix_epd_refresh_full_4bpp(
                epd_, kMountain4bppStart, size);
        }
        zectrix_epd_power_off(epd_);
        result.elapsed_ms = (esp_timer_get_time() - start) / 1000;
        if (result.error == ESP_OK) {
            result.control = Wait(pdMS_TO_TICKS(5000), true);
        }
        return result;
    }

    SceneResult RunScene(size_t scene) {
        ESP_LOGI(kTag, "running display scene %u", static_cast<unsigned>(scene));
        if (scene == 0) return RunLighthouse();
        if (scene == 1) return RunFootprints();
        return RunMountain();
    }

    ControlResult RunAutoShowcase() {
        while (true) {
            for (size_t scene = 0; scene < 3; ++scene) {
                const SceneResult result = RunScene(scene);
                if (result.error != ESP_OK) {
                    ESP_LOGE(kTag, "scene failed: %s",
                             esp_err_to_name(result.error));
                    return ControlResult::kBack;
                }
                if (result.control != ControlResult::kContinue) {
                    return result.control;
                }
            }
        }
    }

    ControlResult RunDisplayGallery() {
        static constexpr const char* kItems[] = {
            "FULL REFRESH / 1BPP", "PARTIAL / FOOTPRINTS",
            "16-GRAY / 4BPP", "RUN ALL SCENES"};
        static constexpr const char* kTitles[] = {
            "LIGHTHOUSE", "FOOTPRINTS", "MOUNTAIN LANDSCAPE"};
        static constexpr const char* kModes[] = {
            "FULL", "PARTIAL", "FULL + PRE-CLEAR"};
        static constexpr const char* kFormats[] = {
            "1BPP B/W", "1BPP B/W", "4BPP / 16 GRAY"};
        size_t selected = 0;
        while (true) {
            const ControlResult menu = RunMenu(
                "DISPLAY GALLERY", kItems, std::size(kItems),
                "UP/DOWN Move  OK Run  Hold OK Back", &selected);
            if (menu == ControlResult::kShutdown) return menu;
            if (menu == ControlResult::kBack) {
                return ControlResult::kBack;
            }
            if (selected == 3) {
                for (size_t scene = 0; scene < 3; ++scene) {
                    const SceneResult result = RunScene(scene);
                    if (result.control == ControlResult::kShutdown) return result.control;
                    if (result.control == ControlResult::kBack) break;
                }
                continue;
            }
            const SceneResult result = RunScene(selected);
            if (result.control == ControlResult::kShutdown) return result.control;
            ESP_ERROR_CHECK(ui_.ShowSceneInfo(
                kTitles[selected], kModes[selected], kFormats[selected],
                selected == 2 ? ZECTRIX_EPD_4BPP_FRAME_BYTES
                              : ZECTRIX_EPD_1BPP_FRAME_BYTES,
                result.elapsed_ms, result.error));
            while (true) {
                ZectrixButtonEvent event;
                if (!board_.WaitButton(&event, portMAX_DELAY)) continue;
                if (event.button == ZectrixButton::kDown &&
                    event.action == ZectrixButtonAction::kLongPress) {
                    return ControlResult::kShutdown;
                }
                if (event.button == ZectrixButton::kOk &&
                    event.action == ZectrixButtonAction::kClick) {
                    break;
                }
                if (event.button == ZectrixButton::kOk &&
                    event.action == ZectrixButtonAction::kLongPress) {
                    break;
                }
            }
        }
    }

    ControlResult RunHardwareTests() {
        static constexpr const char* kItems[] = {
            "RUN ALL TESTS", "SELECT INDIVIDUAL TEST"};
        size_t selected = 0;
        const ControlResult menu = RunMenu(
            "HARDWARE TESTS", kItems, std::size(kItems),
            "UP/DOWN Move  OK Select  Hold OK Back", &selected);
        if (menu == ControlResult::kShutdown) return menu;
        if (menu == ControlResult::kBack) return menu;
        return selected == 0 ? RunAllTests() : RunIndividualTests();
    }

    ZectrixTestResult ExecuteTest(ZectrixTestId id) {
        test_states_[static_cast<size_t>(id)] = ZectrixTestState::kRunning;
        return tests_.Run(id, [this](const ZectrixTestUpdate& update) {
            test_states_[static_cast<size_t>(update.id)] = update.state;
            const esp_err_t err = ui_.ShowTestUpdate(update, test_states_);
            if (err != ESP_OK) {
                ESP_LOGE(kTag, "test UI refresh failed: %s", esp_err_to_name(err));
            }
        });
    }

    ControlResult RunAllTests() {
        test_states_.fill(ZectrixTestState::kWait);
        for (size_t i = 0; i < static_cast<size_t>(ZectrixTestId::kCount); ++i) {
            const ZectrixTestId id = static_cast<ZectrixTestId>(i);
            ESP_ERROR_CHECK(ui_.ShowTestMenu(i, test_states_, true));
            const ZectrixTestResult result = ExecuteTest(id);
            if (result == ZectrixTestResult::kShutdown) {
                return ControlResult::kShutdown;
            }
            if (result == ZectrixTestResult::kCancelled) {
                break;
            }
            test_states_[i] = result == ZectrixTestResult::kPass
                                  ? ZectrixTestState::kPass
                                  : ZectrixTestState::kFail;
            const ControlResult pause = Wait(pdMS_TO_TICKS(800), false);
            if (pause == ControlResult::kShutdown) return pause;
        }
        ESP_ERROR_CHECK(ui_.ShowTestSummary(test_states_));
        return Wait(portMAX_DELAY, true);
    }

    ControlResult RunIndividualTests() {
        size_t selected = 0;
        ESP_ERROR_CHECK(ui_.ShowTestMenu(selected, test_states_, true));
        while (true) {
            ZectrixButtonEvent event;
            if (!board_.WaitButton(&event, portMAX_DELAY)) continue;
            if (event.button == ZectrixButton::kDown &&
                event.action == ZectrixButtonAction::kLongPress) {
                return ControlResult::kShutdown;
            }
            if (event.button == ZectrixButton::kOk &&
                event.action == ZectrixButtonAction::kLongPress) {
                return ControlResult::kBack;
            }
            if (event.action != ZectrixButtonAction::kClick) continue;
            if (event.button == ZectrixButton::kUp) {
                selected = (selected + 6) % 7;
                ESP_ERROR_CHECK(ui_.ShowTestMenu(selected, test_states_, false));
            } else if (event.button == ZectrixButton::kDown) {
                selected = (selected + 1) % 7;
                ESP_ERROR_CHECK(ui_.ShowTestMenu(selected, test_states_, false));
            } else if (event.button == ZectrixButton::kOk) {
                const ZectrixTestId id = static_cast<ZectrixTestId>(selected);
                const ZectrixTestResult result = ExecuteTest(id);
                if (result == ZectrixTestResult::kShutdown) {
                    return ControlResult::kShutdown;
                }
                test_states_[selected] = result == ZectrixTestResult::kPass
                                             ? ZectrixTestState::kPass
                                             : (result == ZectrixTestResult::kFail
                                                    ? ZectrixTestState::kFail
                                                    : test_states_[selected]);
                const ControlResult pause = Wait(pdMS_TO_TICKS(1200), true);
                if (pause == ControlResult::kShutdown) {
                    return pause;
                }
                ESP_ERROR_CHECK(ui_.ShowTestMenu(selected, test_states_, true));
            }
        }
    }

    ControlResult RunDeviceInfo() {
        uint8_t mac_bytes[6] = {};
        esp_read_mac(mac_bytes, ESP_MAC_WIFI_STA);
        char mac[24];
        std::snprintf(mac, sizeof(mac), "%02X:%02X:%02X:%02X:%02X:%02X",
                      mac_bytes[0], mac_bytes[1], mac_bytes[2], mac_bytes[3],
                      mac_bytes[4], mac_bytes[5]);
        uint32_t flash_bytes = 0;
        esp_flash_get_size(nullptr, &flash_bytes);
        const uint32_t psram_bytes = static_cast<uint32_t>(
            heap_caps_get_total_size(MALLOC_CAP_SPIRAM));
        ESP_ERROR_CHECK(ui_.ShowDeviceInfo(
            board_.ReadPowerSnapshot(), board_.rtc() != nullptr,
            board_.nfc() != nullptr, mac, flash_bytes / (1024 * 1024),
            psram_bytes / (1024 * 1024)));
        return Wait(portMAX_DELAY, false);
    }

    [[noreturn]] void Shutdown() {
        ESP_LOGI(kTag, "clearing display before shutdown");
        const esp_err_t clear = ui_.ClearDisplay();
        if (clear != ESP_OK) {
            ESP_LOGW(kTag, "display clear failed: %s", esp_err_to_name(clear));
        }
        board_.SetPowerLed(false);
        board_.SetAudioPower(false);
        ESP_LOGI(kTag, "cutting battery latch");
        vTaskDelay(pdMS_TO_TICKS(100));
        board_.CutBatteryPower();
        vTaskDelay(pdMS_TO_TICKS(100));
        esp_deep_sleep_start();
    }

    ZectrixBoard board_;
    zectrix_epd_handle_t epd_ = nullptr;
    ZectrixDemoUi ui_;
    ZectrixSelfTest tests_;
    std::array<ZectrixTestState,
               static_cast<size_t>(ZectrixTestId::kCount)> test_states_;
};

}  // namespace

extern "C" void app_main(void) {
    static DemoApp app;
    app.Run();
}
