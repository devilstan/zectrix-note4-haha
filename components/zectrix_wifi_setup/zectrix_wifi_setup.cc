#include "zectrix_wifi_setup.h"

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <mutex>
#include <new>
#include <string>
#include <vector>

#include "esp_event.h"
#include "esp_http_server.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_mac.h"
#include "esp_netif.h"
#include "esp_random.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "lwip/inet.h"
#include "lwip/sockets.h"
#include "nvs.h"
#include "nvs_flash.h"
#include "zectrix_epd.h"

namespace {

constexpr char kTag[] = "zectrix_wifi";
constexpr char kNvsNamespace[] = "wifi_config";
constexpr char kSetupPassword[] = "zectrix-setup";
constexpr EventBits_t kConnectedBit = BIT0;
constexpr EventBits_t kConnectingBit = BIT1;
constexpr EventBits_t kConnectFailedBit = BIT2;
constexpr EventBits_t kPhoneConnectedBit = BIT3;
constexpr EventBits_t kDnsStoppedBit = BIT4;
constexpr TickType_t kConnectTimeout = pdMS_TO_TICKS(15000);
constexpr char kCaptivePortalUri[] = "http://192.168.4.1/";

struct Credentials {
    char ssid[33] = {};
    char password[64] = {};
};

EventGroupHandle_t s_wifi_events = nullptr;
esp_netif_t* s_sta_netif = nullptr;
esp_netif_t* s_ap_netif = nullptr;
httpd_handle_t s_http_server = nullptr;
bool s_wifi_initialized = false;
bool s_wifi_started = false;
bool s_event_handlers_registered = false;
std::mutex s_mode_mutex;
std::atomic<bool> s_dns_stop{false};
bool s_dns_started = false;
bool s_portal_cleanup_failed = false;
std::atomic<bool> s_image_mode{false};
QueueHandle_t s_image_queue = nullptr;

enum class ImageState { kIdle, kReceiving, kQueued, kWorking, kDone, kError };
std::atomic<ImageState> s_image_state{ImageState::kIdle};
std::atomic<esp_err_t> s_image_error{ESP_OK};

constexpr char kSetupPage[] = R"html(<!doctype html>
<html lang="zh-Hant"><meta name="viewport" content="width=device-width,initial-scale=1">
<meta charset="utf-8"><title>ZECTRIX Wi-Fi</title>
<style>body{font:16px system-ui,sans-serif;max-width:34rem;margin:3rem auto;padding:0 1rem;color:#17221e;background:#f3f5ef}h1{font-size:1.6rem}label{display:block;margin:1rem 0 .35rem}select,input,button{box-sizing:border-box;width:100%;padding:.8rem;border:1px solid #87958a;border-radius:4px;background:white;font:inherit}button{margin-top:1.2rem;background:#174b3a;color:white;border:0;font-weight:700}#message{min-height:1.5rem}</style>
<h1>ZECTRIX Wi-Fi 設定</h1><form id="form">
<label for="ssid">附近的 Wi-Fi</label><select id="ssid" name="ssid" required></select>
<button type="button" id="refresh">重新掃描</button>
<label for="password">Wi-Fi 密碼</label><input id="password" name="password" type="password" autocomplete="current-password">
<button type="submit">連線並儲存</button></form><p id="message" role="status"></p>
<script>
const list=document.querySelector('#ssid'),message=document.querySelector('#message');
async function scan(){message.textContent='正在掃描…';try{const aps=await(await fetch('/scan')).json();list.replaceChildren();for(const ap of aps){const o=document.createElement('option');o.value=ap.ssid;o.textContent=`${ap.ssid} (${ap.rssi} dBm)`;list.append(o)}message.textContent=aps.length?'選擇 Wi-Fi 並輸入密碼。':'沒有找到可用 Wi-Fi。'}catch{message.textContent='掃描失敗，請重新掃描。'}}
document.querySelector('#refresh').onclick=scan;
document.querySelector('#form').onsubmit=async e=>{e.preventDefault();message.textContent='正在連線，請保持手機連接設定網路…';try{const r=await fetch('/connect',{method:'POST',headers:{'Content-Type':'application/x-www-form-urlencoded'},body:new URLSearchParams(new FormData(e.target))});const data=await r.json();if(!r.ok){message.textContent=data.message;return}const timer=setInterval(async()=>{try{const s=await(await fetch('/status')).json();if(s.status==='connected'){clearInterval(timer);message.textContent='連線成功，Wi-Fi 資料已儲存。請重新啟動裝置。'}else if(s.status==='failed'){clearInterval(timer);message.textContent='連線失敗，請檢查密碼後重試。'}}catch{}},1500)}catch{message.textContent='無法送出設定，請確認仍連接裝置設定網路。'}};
scan();
</script></html>)html";

constexpr char kImagePage[] = R"html(<!doctype html>
<html lang="zh-Hant"><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<title>ZECTRIX 圖片上傳</title>
<style>body{font:16px system-ui,sans-serif;max-width:34rem;margin:2rem auto;padding:0 1rem;color:#17221e;background:#f3f5ef}input,button{box-sizing:border-box;width:100%;margin:.6rem 0;padding:.8rem;font:inherit}button{background:#174b3a;color:white;border:0;border-radius:4px}button:disabled{opacity:.5}canvas{display:block;width:100%;max-width:400px;border:1px solid #87958a;background:white}#message{min-height:1.5rem}</style>
<h1>圖片上傳</h1><p>選擇圖片後會自動縮放至 400 × 300 並轉換為 16 階灰階。請保持手機連接裝置熱點。</p>
<input id="file" type="file" accept="image/*"><canvas id="preview" width="400" height="300"></canvas>
<button id="send" disabled>上傳並顯示</button><p id="message" role="status"></p>
<script>
const file=document.querySelector('#file'),canvas=document.querySelector('#preview'),ctx=canvas.getContext('2d',{willReadFrequently:true}),send=document.querySelector('#send'),message=document.querySelector('#message');
let frame=null,loadId=0;
file.onchange=()=>{
 const id=++loadId;frame=null;send.disabled=true;
 const f=file.files[0];if(!f)return;
 if(f.size>20*1024*1024){message.textContent='圖片超過 20 MB，請選擇較小的檔案。';return}
 const url=URL.createObjectURL(f),img=new Image();
 img.onload=()=>{URL.revokeObjectURL(url);if(id!==loadId)return;
  ctx.fillStyle='white';ctx.fillRect(0,0,400,300);
  const scale=Math.min(400/img.naturalWidth,300/img.naturalHeight),w=img.naturalWidth*scale,h=img.naturalHeight*scale;
  ctx.drawImage(img,(400-w)/2,(300-h)/2,w,h);
  const pixels=ctx.getImageData(0,0,400,300),data=pixels.data,out=new Uint8Array(60000);
  for(let i=0;i<120000;i++){const p=i*4,gray=Math.round((data[p]*0.299+data[p+1]*0.587+data[p+2]*0.114)/17),v=gray*17;
   data[p]=data[p+1]=data[p+2]=v;if(i%2===0)out[i/2]=gray<<4;else out[(i-1)/2]|=gray}
  ctx.putImageData(pixels,0,0);frame=out;send.disabled=false;message.textContent='預覽完成。'};
 img.onerror=()=>{URL.revokeObjectURL(url);if(id===loadId)message.textContent='無法讀取圖片。'};
 img.src=url;
};
const wait=ms=>new Promise(resolve=>setTimeout(resolve,ms));
async function request(url,options={},timeout=15000){const controller=new AbortController(),timer=setTimeout(()=>controller.abort(),timeout);
 try{return await fetch(url,{...options,signal:controller.signal})}finally{clearTimeout(timer)}}
send.onclick=async()=>{if(!frame)return;send.disabled=true;file.disabled=true;message.textContent='正在上傳…';
 try{const response=await request('/image',{method:'POST',headers:{'Content-Type':'application/octet-stream'},body:frame},45000);
  if(!response.ok)throw new Error(await response.text());
  const deadline=Date.now()+180000;
  for(;;){if(Date.now()>deadline)throw new Error('等待逾時，請檢查裝置畫面');await wait(1000);const r=await request('/image-status',{cache:'no-store'});if(!r.ok)throw new Error('無法查詢狀態');
   const state=await r.json();if(state.status==='done'){message.textContent='圖片已儲存並顯示。';break}
   if(state.status==='error')throw new Error('裝置處理失敗：'+state.error);
   if(state.status==='idle')throw new Error('裝置已重啟或上傳狀態遺失');
   message.textContent=state.status==='working'?'正在儲存並更新螢幕，請稍候…':'正在等待裝置處理…'}
 }catch(error){message.textContent='上傳失敗：'+error.message}
 finally{send.disabled=!frame;file.disabled=false}
};
</script></html>)html";

void WifiEventHandler(void*, esp_event_base_t event_base, int32_t event_id,
                      void*) {
    if (event_base == WIFI_EVENT && event_id == WIFI_EVENT_AP_STACONNECTED) {
        xEventGroupSetBits(s_wifi_events, kPhoneConnectedBit);
    } else if (event_base == WIFI_EVENT &&
               event_id == WIFI_EVENT_STA_DISCONNECTED) {
        xEventGroupClearBits(s_wifi_events, kConnectedBit);
    } else if (event_base == IP_EVENT && event_id == IP_EVENT_STA_GOT_IP) {
        xEventGroupSetBits(s_wifi_events, kConnectedBit);
    }
}

uint16_t ReadDnsUint16(const uint8_t* data) {
    return static_cast<uint16_t>((data[0] << 8) | data[1]);
}

void WriteDnsUint16(uint8_t* data, uint16_t value) {
    data[0] = static_cast<uint8_t>(value >> 8);
    data[1] = static_cast<uint8_t>(value);
}

bool BuildDnsResponse(uint8_t* packet, size_t* packet_size,
                      uint32_t ap_address) {
    if (*packet_size < 17 || ReadDnsUint16(packet + 4) != 1 ||
        (packet[2] & 0x80) != 0) {
        return false;
    }
    size_t offset = 12;
    while (offset < *packet_size) {
        const uint8_t label_size = packet[offset++];
        if (label_size == 0) break;
        if ((label_size & 0xC0) != 0 || offset + label_size > *packet_size) {
            return false;
        }
        offset += label_size;
    }
    if (offset + 4 > *packet_size) return false;
    const uint16_t query_type = ReadDnsUint16(packet + offset);
    const uint16_t query_class = ReadDnsUint16(packet + offset + 2);
    offset += 4;
    const bool answer_a_record = query_type == 1 && query_class == 1;

    packet[2] = 0x81;
    packet[3] = 0x80;
    WriteDnsUint16(packet + 4, 1);
    WriteDnsUint16(packet + 6, answer_a_record ? 1 : 0);
    WriteDnsUint16(packet + 8, 0);
    WriteDnsUint16(packet + 10, 0);
    *packet_size = offset;

    if (answer_a_record) {
        if (offset + 16 > 512) return false;
        packet[offset++] = 0xC0;
        packet[offset++] = 0x0C;
        WriteDnsUint16(packet + offset, 1);
        offset += 2;
        WriteDnsUint16(packet + offset, 1);
        offset += 2;
        packet[offset++] = 0;
        packet[offset++] = 0;
        packet[offset++] = 0;
        packet[offset++] = 60;
        WriteDnsUint16(packet + offset, 4);
        offset += 2;
        std::memcpy(packet + offset, &ap_address, sizeof(ap_address));
        offset += sizeof(ap_address);
    }
    *packet_size = offset;
    return true;
}

void DnsServerTask(void*) {
    esp_netif_ip_info_t ap_info = {};
    if (esp_netif_get_ip_info(s_ap_netif, &ap_info) != ESP_OK) {
        ESP_LOGE(kTag, "Could not get SoftAP address for captive DNS");
        xEventGroupSetBits(s_wifi_events, kDnsStoppedBit);
        vTaskDelete(nullptr);
        return;
    }
    const int server_socket = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (server_socket < 0) {
        ESP_LOGE(kTag, "Could not create captive DNS socket");
        xEventGroupSetBits(s_wifi_events, kDnsStoppedBit);
        vTaskDelete(nullptr);
        return;
    }
    const timeval timeout = {0, 250000};
    if (setsockopt(server_socket, SOL_SOCKET, SO_RCVTIMEO, &timeout,
                   sizeof(timeout)) != 0) {
        ESP_LOGE(kTag, "Could not set captive DNS timeout");
        close(server_socket);
        xEventGroupSetBits(s_wifi_events, kDnsStoppedBit);
        vTaskDelete(nullptr);
        return;
    }
    sockaddr_in server_address = {};
    server_address.sin_family = AF_INET;
    server_address.sin_port = htons(53);
    server_address.sin_addr.s_addr = ap_info.ip.addr;
    if (bind(server_socket, reinterpret_cast<sockaddr*>(&server_address),
             sizeof(server_address)) != 0) {
        ESP_LOGE(kTag, "Could not bind captive DNS socket");
        close(server_socket);
        xEventGroupSetBits(s_wifi_events, kDnsStoppedBit);
        vTaskDelete(nullptr);
        return;
    }
    ESP_LOGI(kTag, "Captive DNS listening on UDP port 53");

    while (!s_dns_stop.load()) {
        uint8_t packet[512] = {};
        sockaddr_in client_address = {};
        socklen_t client_size = sizeof(client_address);
        const int received = recvfrom(
            server_socket, packet, sizeof(packet), 0,
            reinterpret_cast<sockaddr*>(&client_address), &client_size);
        if (received <= 0) continue;
        size_t response_size = static_cast<size_t>(received);
        if (BuildDnsResponse(packet, &response_size, ap_info.ip.addr)) {
            sendto(server_socket, packet, response_size, 0,
                   reinterpret_cast<sockaddr*>(&client_address), client_size);
        }
    }
    close(server_socket);
    xEventGroupSetBits(s_wifi_events, kDnsStoppedBit);
    vTaskDelete(nullptr);
}

esp_err_t InitializeWifi() {
    esp_err_t error = nvs_flash_init();
    if (error == ESP_ERR_NVS_NO_FREE_PAGES ||
        error == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        error = nvs_flash_erase();
        if (error == ESP_OK) error = nvs_flash_init();
    }
    if (error != ESP_OK) return error;

    error = esp_netif_init();
    if (error != ESP_OK && error != ESP_ERR_INVALID_STATE) return error;
    error = esp_event_loop_create_default();
    if (error != ESP_OK && error != ESP_ERR_INVALID_STATE) return error;

    if (s_wifi_events == nullptr) {
        s_wifi_events = xEventGroupCreate();
        if (s_wifi_events == nullptr) return ESP_ERR_NO_MEM;
    }
    if (!s_wifi_initialized) {
        s_sta_netif = esp_netif_create_default_wifi_sta();
        s_ap_netif = esp_netif_create_default_wifi_ap();
        if (s_sta_netif == nullptr || s_ap_netif == nullptr) {
            return ESP_ERR_NO_MEM;
        }
        wifi_init_config_t config = WIFI_INIT_CONFIG_DEFAULT();
        error = esp_wifi_init(&config);
        if (error != ESP_OK) return error;
        s_wifi_initialized = true;
    }
    if (!s_event_handlers_registered) {
        error = esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID,
                                           WifiEventHandler, nullptr);
        if (error != ESP_OK) return error;
        error = esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP,
                                           WifiEventHandler, nullptr);
        if (error != ESP_OK) return error;
        s_event_handlers_registered = true;
    }
    return esp_wifi_set_storage(WIFI_STORAGE_RAM);
}

bool ReadCredentials(Credentials* credentials) {
    nvs_handle_t handle;
    if (nvs_open(kNvsNamespace, NVS_READONLY, &handle) != ESP_OK) return false;
    size_t ssid_size = sizeof(credentials->ssid);
    size_t password_size = sizeof(credentials->password);
    const esp_err_t ssid_error = nvs_get_str(handle, "ssid", credentials->ssid,
                                             &ssid_size);
    const esp_err_t password_error = nvs_get_str(
        handle, "password", credentials->password, &password_size);
    nvs_close(handle);
    return ssid_error == ESP_OK && password_error == ESP_OK &&
           credentials->ssid[0] != '\0';
}

esp_err_t SaveCredentials(const Credentials& credentials) {
    nvs_handle_t handle;
    esp_err_t error = nvs_open(kNvsNamespace, NVS_READWRITE, &handle);
    if (error != ESP_OK) return error;
    error = nvs_set_str(handle, "ssid", credentials.ssid);
    if (error == ESP_OK) {
        error = nvs_set_str(handle, "password", credentials.password);
    }
    if (error == ESP_OK) error = nvs_commit(handle);
    nvs_close(handle);
    return error;
}

bool Connect(const Credentials& credentials, bool keep_setup_ap) {
    xEventGroupClearBits(s_wifi_events,
                         kConnectedBit | kConnectFailedBit);
    esp_err_t error = esp_wifi_set_mode(
        keep_setup_ap ? WIFI_MODE_APSTA : WIFI_MODE_STA);
    wifi_config_t config = {};
    std::memcpy(config.sta.ssid, credentials.ssid,
                std::strlen(credentials.ssid));
    std::memcpy(config.sta.password, credentials.password,
                std::strlen(credentials.password));
    if (error == ESP_OK) error = esp_wifi_set_config(WIFI_IF_STA, &config);
    if (error == ESP_OK && !s_wifi_started) {
        error = esp_wifi_start();
        s_wifi_started = error == ESP_OK;
    }
    if (error == ESP_OK) esp_wifi_disconnect();
    if (error == ESP_OK) error = esp_wifi_connect();
    if (error != ESP_OK) {
        ESP_LOGW(kTag, "Wi-Fi connect setup failed: %s", esp_err_to_name(error));
        return false;
    }
    const EventBits_t bits = xEventGroupWaitBits(
        s_wifi_events, kConnectedBit, pdFALSE, pdFALSE, kConnectTimeout);
    return (bits & kConnectedBit) != 0;
}

bool DecodeFormValue(const std::string& encoded, std::string* decoded) {
    decoded->clear();
    for (size_t index = 0; index < encoded.size(); ++index) {
        if (encoded[index] == '+') {
            decoded->push_back(' ');
        } else if (encoded[index] == '%') {
            if (index + 2 >= encoded.size()) return false;
            char hex[3] = {encoded[index + 1], encoded[index + 2], '\0'};
            char* end = nullptr;
            const long value = std::strtol(hex, &end, 16);
            if (end == hex || *end != '\0' || value == 0) return false;
            decoded->push_back(static_cast<char>(value));
            index += 2;
        } else {
            decoded->push_back(encoded[index]);
        }
    }
    return true;
}

bool GetFormField(const std::string& body, const char* name,
                  std::string* value) {
    const std::string key = std::string(name) + "=";
    size_t start = 0;
    while (start <= body.size()) {
        const size_t end = body.find('&', start);
        const std::string field = body.substr(start, end - start);
        if (field.compare(0, key.size(), key) == 0) {
            return DecodeFormValue(field.substr(key.size()), value);
        }
        if (end == std::string::npos) break;
        start = end + 1;
    }
    return false;
}

esp_err_t RootHandler(httpd_req_t* request) {
    httpd_resp_set_type(request, "text/html; charset=utf-8");
    httpd_resp_set_hdr(request, "Cache-Control", "no-store");
    return httpd_resp_sendstr(request, s_image_mode.load() ? kImagePage : kSetupPage);
}

esp_err_t ImageHandler(httpd_req_t* request) {
    char content_type[64] = {};
    if (request->content_len != ZECTRIX_EPD_4BPP_FRAME_BYTES ||
        httpd_req_get_hdr_value_str(request, "Content-Type", content_type,
                                   sizeof(content_type)) != ESP_OK ||
        std::strcmp(content_type, "application/octet-stream") != 0) {
        httpd_resp_send_err(request, HTTPD_400_BAD_REQUEST,
                            "Expected a 60000-byte grayscale frame");
        return ESP_FAIL;
    }
    ImageState state = s_image_state.load();
    do {
        if (state == ImageState::kReceiving || state == ImageState::kQueued ||
            state == ImageState::kWorking) {
            httpd_resp_set_status(request, "409 Conflict");
            return httpd_resp_sendstr(request, "Another image is being processed");
        }
    } while (!s_image_state.compare_exchange_weak(state, ImageState::kReceiving));
    auto* image = static_cast<uint8_t*>(
        heap_caps_malloc(ZECTRIX_EPD_4BPP_FRAME_BYTES,
                         MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    if (image == nullptr) {
        s_image_error.store(ESP_ERR_NO_MEM);
        s_image_state.store(ImageState::kError);
        httpd_resp_send_err(request, HTTPD_500_INTERNAL_SERVER_ERROR,
                            "Out of image memory");
        return ESP_ERR_NO_MEM;
    }
    size_t received = 0;
    while (received < ZECTRIX_EPD_4BPP_FRAME_BYTES) {
        const size_t remaining = ZECTRIX_EPD_4BPP_FRAME_BYTES - received;
        const int length = httpd_req_recv(
            request, reinterpret_cast<char*>(image + received),
            std::min(remaining, size_t{2048}));
        if (length <= 0) {
            heap_caps_free(image);
            s_image_error.store(ESP_ERR_INVALID_SIZE);
            s_image_state.store(ImageState::kError);
            httpd_resp_send_err(request, HTTPD_400_BAD_REQUEST,
                                "Image transfer was incomplete");
            return ESP_FAIL;
        }
        received += static_cast<size_t>(length);
    }
    s_image_state.store(ImageState::kQueued);
    if (xQueueSend(s_image_queue, &image, 0) != pdTRUE) {
        heap_caps_free(image);
        s_image_error.store(ESP_ERR_INVALID_STATE);
        s_image_state.store(ImageState::kError);
        httpd_resp_send_err(request, HTTPD_500_INTERNAL_SERVER_ERROR,
                            "Could not queue image");
        return ESP_FAIL;
    }
    httpd_resp_set_type(request, "application/json");
    return httpd_resp_sendstr(request, "{\"status\":\"queued\"}");
}

esp_err_t ImageStatusHandler(httpd_req_t* request) {
    const ImageState state = s_image_state.load();
    const char* status = state == ImageState::kDone ? "done" :
                         state == ImageState::kError ? "error" :
                         state == ImageState::kWorking ? "working" :
                         state == ImageState::kIdle ? "idle" : "queued";
    char response[128];
    std::snprintf(response, sizeof(response), "{\"status\":\"%s\",\"error\":\"%s\"}",
                  status, esp_err_to_name(s_image_error.load()));
    httpd_resp_set_type(request, "application/json");
    httpd_resp_set_hdr(request, "Cache-Control", "no-store");
    return httpd_resp_sendstr(request, response);
}

esp_err_t ScanHandler(httpd_req_t* request) {
    wifi_scan_config_t scan = {};
    scan.scan_type = WIFI_SCAN_TYPE_ACTIVE;
    scan.show_hidden = false;
    esp_err_t error = esp_wifi_scan_start(&scan, true);
    if (error != ESP_OK) {
        httpd_resp_send_err(request, HTTPD_500_INTERNAL_SERVER_ERROR,
                            "Wi-Fi scan failed");
        return error;
    }
    uint16_t count = 0;
    error = esp_wifi_scan_get_ap_num(&count);
    if (error != ESP_OK) return error;
    std::vector<wifi_ap_record_t> records(count);
    uint16_t retrieved = count;
    if (count > 0) {
        error = esp_wifi_scan_get_ap_records(&retrieved, records.data());
        if (error != ESP_OK) return error;
    }
    std::map<std::string, int> access_points;
    for (uint16_t index = 0; index < retrieved; ++index) {
        const std::string ssid(
            reinterpret_cast<const char*>(records[index].ssid));
        if (ssid.empty()) continue;
        const auto existing = access_points.find(ssid);
        if (existing == access_points.end() ||
            records[index].rssi > existing->second) {
            access_points[ssid] = records[index].rssi;
        }
    }
    std::string response = "[";
    for (const auto& access_point : access_points) {
        if (response.size() > 1) response += ',';
        response += "{\"ssid\":\"";
        for (const unsigned char character : access_point.first) {
            if (character == '"' || character == '\\') response += '\\';
            if (character >= 0x20) response += static_cast<char>(character);
        }
        response += "\",\"rssi\":" + std::to_string(access_point.second) + "}";
    }
    response += ']';
    httpd_resp_set_type(request, "application/json");
    return httpd_resp_send(request, response.c_str(), response.size());
}

void ConnectTask(void* argument) {
    const Credentials credentials = *static_cast<Credentials*>(argument);
    delete static_cast<Credentials*>(argument);
    ulTaskNotifyTake(pdTRUE, portMAX_DELAY);

    const bool connected = Connect(credentials, true);
    if (connected) {
        const esp_err_t error = SaveCredentials(credentials);
        if (error == ESP_OK) {
            xEventGroupSetBits(s_wifi_events, kConnectedBit);
            ESP_LOGI(kTag, "Connected to configured Wi-Fi and saved credentials");
        } else {
            ESP_LOGE(kTag, "Could not save Wi-Fi credentials: %s",
                     esp_err_to_name(error));
            xEventGroupSetBits(s_wifi_events, kConnectFailedBit);
        }
    } else {
        xEventGroupSetBits(s_wifi_events, kConnectFailedBit);
    }
    xEventGroupClearBits(s_wifi_events, kConnectingBit);
    vTaskDelete(nullptr);
}

esp_err_t ConnectHandler(httpd_req_t* request) {
    std::lock_guard<std::mutex> lock(s_mode_mutex);
    if (s_image_mode.load()) {
        httpd_resp_set_status(request, "409 Conflict");
        return httpd_resp_sendstr(request, "Image upload mode is active");
    }
    const EventBits_t bits = xEventGroupGetBits(s_wifi_events);
    if ((bits & kConnectingBit) != 0) {
        httpd_resp_set_status(request, "503 Service Unavailable");
        httpd_resp_set_type(request, "application/json");
        return httpd_resp_sendstr(
            request, "{\"message\":\"連線作業進行中，請稍後再試。\"}");
    }
    if (request->content_len <= 0 || request->content_len > 256) {
        httpd_resp_send_err(request, HTTPD_400_BAD_REQUEST,
                            "Invalid request size");
        return ESP_FAIL;
    }
    std::string body(static_cast<size_t>(request->content_len), '\0');
    size_t received = 0;
    while (received < body.size()) {
        const int length = httpd_req_recv(
            request, body.data() + received, body.size() - received);
        if (length <= 0) {
            httpd_resp_send_err(request, HTTPD_400_BAD_REQUEST,
                                "Could not read request");
            return ESP_FAIL;
        }
        received += static_cast<size_t>(length);
    }
    Credentials credentials;
    std::string ssid;
    std::string password;
    if (!GetFormField(body, "ssid", &ssid) ||
        !GetFormField(body, "password", &password) || ssid.empty() ||
        ssid.size() > 32 || password.size() > 63 ||
        (!password.empty() && password.size() < 8)) {
        httpd_resp_set_status(request, "400 Bad Request");
        httpd_resp_set_type(request, "application/json");
        return httpd_resp_sendstr(
            request,
            "{\"message\":\"請選擇 Wi-Fi，並確認密碼為 8 至 63 個字元。\"}");
    }
    std::memcpy(credentials.ssid, ssid.data(), ssid.size());
    std::memcpy(credentials.password, password.data(), password.size());
    xEventGroupClearBits(s_wifi_events,
                         kConnectedBit | kConnectFailedBit);
    xEventGroupSetBits(s_wifi_events, kConnectingBit);
    auto* task_credentials = new (std::nothrow) Credentials(credentials);
    if (task_credentials == nullptr) {
        xEventGroupClearBits(s_wifi_events, kConnectingBit);
        httpd_resp_send_err(request, HTTPD_500_INTERNAL_SERVER_ERROR,
                            "Out of memory");
        return ESP_ERR_NO_MEM;
    }
    TaskHandle_t task = nullptr;
    if (xTaskCreate(ConnectTask, "wifi_connect", 4096, task_credentials, 5,
                    &task) != pdPASS) {
        delete task_credentials;
        xEventGroupClearBits(s_wifi_events, kConnectingBit);
        httpd_resp_send_err(request, HTTPD_500_INTERNAL_SERVER_ERROR,
                            "Could not start connection task");
        return ESP_ERR_NO_MEM;
    }
    httpd_resp_set_type(request, "application/json");
    const esp_err_t response = httpd_resp_sendstr(
        request, "{\"message\":\"正在連線\"}");
    xTaskNotifyGive(task);
    return response;
}

esp_err_t StatusHandler(httpd_req_t* request) {
    const EventBits_t bits = xEventGroupGetBits(s_wifi_events);
    const char* status = (bits & kConnectingBit) != 0
                             ? "connecting"
                             : ((bits & kConnectedBit) != 0
                                    ? "connected"
                                    : ((bits & kConnectFailedBit) != 0
                                           ? "failed"
                                           : "idle"));
    char response[48];
    std::snprintf(response, sizeof(response), "{\"status\":\"%s\"}", status);
    httpd_resp_set_type(request, "application/json");
    return httpd_resp_sendstr(request, response);
}

esp_err_t RedirectHandler(httpd_req_t* request) {
    httpd_resp_set_status(request, "302 Found");
    httpd_resp_set_hdr(request, "Location", kCaptivePortalUri);
    httpd_resp_set_type(request, "text/plain");
    return httpd_resp_sendstr(request, "Opening Wi-Fi setup");
}

bool PortalUriMatcher(const char* uri_template, const char* uri_to_match,
                      size_t) {
    return std::strcmp(uri_template, "/") == 0 && uri_to_match[0] == '/';
}

bool IsImageRequestOnAccessPoint(httpd_req_t* request) {
    sockaddr_storage local = {};
    socklen_t size = sizeof(local);
    esp_netif_ip_info_t ap_info = {};
    if (getsockname(httpd_req_to_sockfd(request),
                    reinterpret_cast<sockaddr*>(&local), &size) != 0) {
        ESP_LOGE(kTag, "Could not determine image request address");
        return false;
    }
    const esp_err_t error = esp_netif_get_ip_info(s_ap_netif, &ap_info);
    if (error != ESP_OK) {
        ESP_LOGE(kTag, "Could not determine upload AP address: %s",
                 esp_err_to_name(error));
        return false;
    }
    if (local.ss_family == AF_INET && size >= sizeof(sockaddr_in)) {
        const auto* address = reinterpret_cast<const sockaddr_in*>(&local);
        return address->sin_addr.s_addr == ap_info.ip.addr;
    }
#if CONFIG_LWIP_IPV6
    if (local.ss_family == AF_INET6 && size >= sizeof(sockaddr_in6)) {
        const auto* address = reinterpret_cast<const sockaddr_in6*>(&local);
        constexpr uint8_t prefix[12] = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0xff, 0xff};
        return std::memcmp(address->sin6_addr.s6_addr, prefix, sizeof(prefix)) == 0 &&
               std::memcmp(address->sin6_addr.s6_addr + sizeof(prefix),
                           &ap_info.ip.addr, sizeof(ap_info.ip.addr)) == 0;
    }
#endif
    return false;
}

esp_err_t PortalHandler(httpd_req_t* request) {
    if (s_image_mode.load() && !IsImageRequestOnAccessPoint(request)) {
        return httpd_resp_send_err(request, HTTPD_403_FORBIDDEN,
                                   "Connect to the device hotspot");
    }
    if (request->method == HTTP_GET && std::strcmp(request->uri, "/") == 0) {
        return RootHandler(request);
    }
    if (s_image_mode.load()) {
        if (request->method == HTTP_POST &&
            std::strcmp(request->uri, "/image") == 0) {
            return ImageHandler(request);
        }
        if (request->method == HTTP_GET &&
            std::strcmp(request->uri, "/image-status") == 0) {
            return ImageStatusHandler(request);
        }
        if (request->method == HTTP_GET) return RedirectHandler(request);
        return httpd_resp_send_err(request, HTTPD_404_NOT_FOUND, "Not found");
    }
    if (request->method == HTTP_GET &&
        std::strcmp(request->uri, "/scan") == 0) {
        return ScanHandler(request);
    }
    if (request->method == HTTP_POST &&
        std::strcmp(request->uri, "/connect") == 0) {
        return ConnectHandler(request);
    }
    if (request->method == HTTP_GET &&
        std::strcmp(request->uri, "/status") == 0) {
        return StatusHandler(request);
    }
    return RedirectHandler(request);
}

esp_err_t FormatAccessPointSsid(char* ssid, size_t ssid_size,
                                const char* prefix) {
    uint8_t mac[6] = {};
    const esp_err_t error = esp_read_mac(mac, ESP_MAC_WIFI_SOFTAP);
    if (error != ESP_OK) return error;
    const int length = std::snprintf(ssid, ssid_size, "%s%02X%02X", prefix,
                                     mac[4], mac[5]);
    if (length < 0 || static_cast<size_t>(length) >= ssid_size) {
        return ESP_ERR_INVALID_SIZE;
    }
    return ESP_OK;
}

esp_err_t StartSetupAccessPoint(const char* ssid, const char* password) {
    wifi_config_t ap_config = {};
    std::snprintf(reinterpret_cast<char*>(ap_config.ap.ssid),
                  sizeof(ap_config.ap.ssid), "%s", ssid);
    std::snprintf(reinterpret_cast<char*>(ap_config.ap.password),
                  sizeof(ap_config.ap.password), "%s", password);
    ap_config.ap.ssid_len = std::strlen(ssid);
    ap_config.ap.channel = 1;
    ap_config.ap.max_connection = 4;
    ap_config.ap.authmode = WIFI_AUTH_WPA2_PSK;

    esp_netif_dns_info_t dns_info = {};
    dns_info.ip.type = IPADDR_TYPE_V4;
    dns_info.ip.u_addr.ip4.addr = htonl(0xC0A80401);
    esp_err_t error = esp_netif_set_dns_info(s_ap_netif, ESP_NETIF_DNS_MAIN, &dns_info);
    if (error != ESP_OK) return error;
    error = esp_netif_dhcps_option(
        s_ap_netif, ESP_NETIF_OP_SET, ESP_NETIF_DOMAIN_NAME_SERVER,
        &dns_info.ip.u_addr.ip4, sizeof(dns_info.ip.u_addr.ip4));
    if (error != ESP_OK) {
        ESP_LOGW(kTag, "Could not advertise captive DNS: %s",
                 esp_err_to_name(error));
    }
    error = esp_netif_dhcps_option(
        s_ap_netif, ESP_NETIF_OP_SET, ESP_NETIF_CAPTIVEPORTAL_URI,
        const_cast<char*>(kCaptivePortalUri), sizeof(kCaptivePortalUri) - 1);
    if (error != ESP_OK) {
        ESP_LOGW(kTag, "Could not advertise captive portal URI: %s",
                 esp_err_to_name(error));
    }

    error = esp_wifi_set_mode(WIFI_MODE_APSTA);
    if (error == ESP_OK) error = esp_wifi_set_config(WIFI_IF_AP, &ap_config);
    if (error == ESP_OK && !s_wifi_started) {
        error = esp_wifi_start();
        s_wifi_started = error == ESP_OK;
    }
    if (error != ESP_OK) return error;
    xEventGroupClearBits(s_wifi_events, kPhoneConnectedBit);
    s_dns_stop.store(false);
    xEventGroupClearBits(s_wifi_events, kDnsStoppedBit);
    if (xTaskCreate(DnsServerTask, "captive_dns", 4096, nullptr, 4,
                    nullptr) != pdPASS) {
        ESP_LOGE(kTag, "Could not start captive DNS task");
        return ESP_ERR_NO_MEM;
    }
    s_dns_started = true;

    httpd_config_t server_config = HTTPD_DEFAULT_CONFIG();
    server_config.max_uri_handlers = 1;
    server_config.uri_match_fn = PortalUriMatcher;
    error = httpd_start(&s_http_server, &server_config);
    if (error != ESP_OK) return error;

    httpd_uri_t portal_route = {};
    portal_route.uri = "/";
    portal_route.method = static_cast<httpd_method_t>(HTTP_ANY);
    portal_route.handler = PortalHandler;
    error = httpd_register_uri_handler(s_http_server, &portal_route);
    if (error != ESP_OK) return error;
    ESP_LOGI(kTag, "Portal AP started: SSID=%s, URL=http://192.168.4.1",
             ssid);
    return ESP_OK;
}

}  // namespace

esp_err_t zectrix_wifi_setup_start(bool* connected, char* setup_ssid,
                                   size_t setup_ssid_size,
                                   const char** setup_password) {
    if (connected == nullptr || setup_ssid == nullptr ||
        setup_ssid_size == 0 || setup_password == nullptr) {
        return ESP_ERR_INVALID_ARG;
    }
    *connected = false;
    setup_ssid[0] = '\0';
    *setup_password = nullptr;
    esp_err_t error = InitializeWifi();
    if (error != ESP_OK) return error;

    Credentials credentials;
    if (ReadCredentials(&credentials) && Connect(credentials, false)) {
        *connected = true;
        ESP_LOGI(kTag, "Connected to saved Wi-Fi network");
        return ESP_OK;
    }
    if (s_wifi_started) {
        esp_wifi_stop();
        s_wifi_started = false;
    }
    error = FormatAccessPointSsid(setup_ssid, setup_ssid_size, "ZECTRIX-");
    if (error == ESP_OK) error = StartSetupAccessPoint(setup_ssid, kSetupPassword);
    if (error == ESP_OK) *setup_password = kSetupPassword;
    if (error != ESP_OK) {
        const esp_err_t stop_error = zectrix_wifi_image_stop();
        if (stop_error != ESP_OK) {
            ESP_LOGE(kTag, "Could not clean up setup portal: %s",
                     esp_err_to_name(stop_error));
        }
    }
    return error;
}

bool zectrix_wifi_setup_phone_connected(void) {
    return s_wifi_events != nullptr &&
           (xEventGroupGetBits(s_wifi_events) & kPhoneConnectedBit) != 0;
}

esp_err_t zectrix_wifi_setup_clear_credentials(void) {
    nvs_handle_t handle;
    esp_err_t error = nvs_open(kNvsNamespace, NVS_READWRITE, &handle);
    if (error == ESP_ERR_NVS_NOT_FOUND) return ESP_OK;
    if (error != ESP_OK) return error;

    const esp_err_t ssid_error = nvs_erase_key(handle, "ssid");
    const esp_err_t password_error = nvs_erase_key(handle, "password");
    if (ssid_error != ESP_OK && ssid_error != ESP_ERR_NVS_NOT_FOUND) {
        error = ssid_error;
    } else if (password_error != ESP_OK &&
               password_error != ESP_ERR_NVS_NOT_FOUND) {
        error = password_error;
    } else {
        error = nvs_commit(handle);
    }
    nvs_close(handle);
    return error;
}

esp_err_t zectrix_wifi_image_stop(void) {
    esp_err_t result = ESP_OK;
    if (s_http_server != nullptr) {
        const esp_err_t error = httpd_stop(s_http_server);
        if (error == ESP_OK) {
            s_http_server = nullptr;
        } else {
            result = error;
        }
    }
    s_image_mode.store(false);
    if (s_dns_started) {
        s_dns_stop.store(true);
        const EventBits_t bits = xEventGroupWaitBits(
            s_wifi_events, kDnsStoppedBit, pdTRUE, pdTRUE, pdMS_TO_TICKS(2000));
        if ((bits & kDnsStoppedBit) == 0) {
            ESP_LOGE(kTag, "Timed out stopping captive DNS");
            if (result == ESP_OK) result = ESP_ERR_TIMEOUT;
        } else {
            s_dns_started = false;
        }
    }
    if (s_wifi_started) {
        esp_err_t error;
        if ((xEventGroupGetBits(s_wifi_events) & kConnectedBit) != 0) {
            error = esp_wifi_set_mode(WIFI_MODE_STA);
        } else {
            error = esp_wifi_stop();
            if (error == ESP_OK) s_wifi_started = false;
        }
        if (result == ESP_OK) result = error;
    }
    if (result != ESP_OK) s_portal_cleanup_failed = true;
    return result;
}

esp_err_t zectrix_wifi_image_start(char* ssid, size_t ssid_size,
                                    char* password, size_t password_size) {
    if (ssid == nullptr || ssid_size < sizeof("ZECTRIX-UP-FFFF") ||
        password == nullptr || password_size < 17) {
        return ESP_ERR_INVALID_ARG;
    }
    std::unique_lock<std::mutex> lock(s_mode_mutex);
    if (s_image_mode.load() || s_portal_cleanup_failed || s_wifi_events == nullptr ||
        (xEventGroupGetBits(s_wifi_events) & kConnectingBit) != 0) {
        return ESP_ERR_INVALID_STATE;
    }
    if (s_image_queue == nullptr) {
        s_image_queue = xQueueCreate(1, sizeof(uint8_t*));
        if (s_image_queue == nullptr) return ESP_ERR_NO_MEM;
    }
    if (uxQueueMessagesWaiting(s_image_queue) != 0) return ESP_ERR_INVALID_STATE;
    esp_err_t error = FormatAccessPointSsid(ssid, ssid_size, "ZECTRIX-UP-");
    if (error != ESP_OK) return error;
    if (!s_wifi_started) {
        error = esp_wifi_set_mode(WIFI_MODE_STA);
        if (error == ESP_OK) error = esp_wifi_start();
        if (error != ESP_OK) return error;
        s_wifi_started = true;
    }
    uint8_t random[8] = {};
    esp_fill_random(random, sizeof(random));
    for (size_t i = 0; i < sizeof(random); ++i) {
        std::snprintf(password + i * 2, password_size - i * 2, "%02X", random[i]);
    }
    s_image_error.store(ESP_OK);
    s_image_state.store(ImageState::kIdle);
    if (s_http_server == nullptr) {
        error = StartSetupAccessPoint(ssid, password);
    } else {
        wifi_config_t config = {};
        error = esp_wifi_get_config(WIFI_IF_AP, &config);
        if (error == ESP_OK) {
            std::snprintf(reinterpret_cast<char*>(config.ap.ssid),
                          sizeof(config.ap.ssid), "%s", ssid);
            config.ap.ssid_len = std::strlen(ssid);
            std::snprintf(reinterpret_cast<char*>(config.ap.password),
                          sizeof(config.ap.password), "%s", password);
            error = esp_wifi_set_config(WIFI_IF_AP, &config);
            if (error == ESP_OK) error = esp_wifi_deauth_sta(0);
        }
    }
    if (error == ESP_OK) s_image_mode.store(true);
    lock.unlock();
    if (error != ESP_OK) {
        ESP_LOGE(kTag, "Could not start image upload: %s", esp_err_to_name(error));
        const esp_err_t stop_error = zectrix_wifi_image_stop();
        if (stop_error != ESP_OK) {
            ESP_LOGE(kTag, "Could not stop upload portal: %s",
                     esp_err_to_name(stop_error));
        }
    }
    return error;
}

bool zectrix_wifi_image_take(uint8_t** image) {
    if (image == nullptr || s_image_queue == nullptr ||
        xQueueReceive(s_image_queue, image, 0) != pdTRUE) {
        return false;
    }
    s_image_state.store(ImageState::kWorking);
    return true;
}

void zectrix_wifi_image_complete(esp_err_t result) {
    s_image_error.store(result);
    s_image_state.store(result == ESP_OK ? ImageState::kDone : ImageState::kError);
}