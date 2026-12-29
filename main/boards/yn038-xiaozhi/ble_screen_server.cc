#include "ble_screen_server.h"

#if defined(CONFIG_YN038_TFT_DISPLAY) && defined(CONFIG_BT_NIMBLE_ENABLED)

#include <esp_log.h>
#include <host/ble_hs.h>
#include <host/util/util.h>
#include <nimble/nimble_port.h>
#include <nimble/nimble_port_freertos.h>
#include <services/gap/ble_svc_gap.h>
#include <services/gatt/ble_svc_gatt.h>

#include <cstring>

namespace {
constexpr const char* TAG = "BLESCR";
constexpr const char* kDeviceName = "XiaoAi-Screen";
constexpr uint16_t kServiceUuid16 = 0xFFE0;
constexpr uint16_t kWriteCharUuid16 = 0xFFE1;
constexpr uint16_t kAirReadCharUuid16 = 0xFFE2;
constexpr size_t kMaxRxBuffer = 2048;

BleScreenServer* g_instance = nullptr;
const ble_uuid16_t kServiceUuid = BLE_UUID16_INIT(kServiceUuid16);
const ble_uuid16_t kWriteCharUuid = BLE_UUID16_INIT(kWriteCharUuid16);
const ble_uuid16_t kAirReadCharUuid = BLE_UUID16_INIT(kAirReadCharUuid16);
}  // namespace

void BleScreenServer::Start(MessageCallback on_message, LinkCallback on_link_change,
                            AirProvider air_provider) {
    if (started_) return;
    started_ = true;
    on_message_ = std::move(on_message);
    on_link_change_ = std::move(on_link_change);
    air_provider_ = std::move(air_provider);
    g_instance = this;

    esp_err_t ret = nimble_port_init();
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "nimble_port_init failed: %s", esp_err_to_name(ret));
        return;
    }

    ble_hs_cfg.reset_cb = &BleScreenServer::OnReset;
    ble_hs_cfg.sync_cb = &BleScreenServer::OnSync;

    ble_svc_gap_init();
    ble_svc_gatt_init();

    static const struct ble_gatt_chr_def kChars[] = {
        {
            .uuid = &kWriteCharUuid.u,
            .access_cb = &BleScreenServer::GattWriteAccess,
            .arg = nullptr,
            .descriptors = nullptr,
            .flags = BLE_GATT_CHR_F_WRITE | BLE_GATT_CHR_F_WRITE_NO_RSP,
            .min_key_size = 0,
            .val_handle = nullptr,
            .cpfd = nullptr,
        },
        {
            .uuid = &kAirReadCharUuid.u,
            .access_cb = &BleScreenServer::GattAirReadAccess,
            .arg = nullptr,
            .descriptors = nullptr,
            .flags = BLE_GATT_CHR_F_READ,
            .min_key_size = 0,
            .val_handle = nullptr,
            .cpfd = nullptr,
        },
        {0},
    };

    static const struct ble_gatt_svc_def kSvcs[] = {
        {
            .type = BLE_GATT_SVC_TYPE_PRIMARY,
            .uuid = &kServiceUuid.u,
            .includes = nullptr,
            .characteristics = kChars,
        },
        {0},
    };

    int rc = ble_gatts_count_cfg(kSvcs);
    if (rc != 0) {
        ESP_LOGE(TAG, "ble_gatts_count_cfg failed: %d", rc);
        return;
    }
    rc = ble_gatts_add_svcs(kSvcs);
    if (rc != 0) {
        ESP_LOGE(TAG, "ble_gatts_add_svcs failed: %d", rc);
        return;
    }

    rc = ble_svc_gap_device_name_set(kDeviceName);
    if (rc != 0) {
        ESP_LOGW(TAG, "device_name_set failed: %d", rc);
    }

    nimble_port_freertos_init(&BleScreenServer::HostTask);
    ESP_LOGI(TAG, "BLE screen server initialized (%s, svc=0x%04X)", kDeviceName, kServiceUuid16);
}

void BleScreenServer::HostTask(void* param) {
    (void)param;
    nimble_port_run();
    nimble_port_freertos_deinit();
}

void BleScreenServer::OnReset(int reason) {
    ESP_LOGW(TAG, "NimBLE reset: reason=%d", reason);
}

void BleScreenServer::OnSync() {
    if (!g_instance) return;
    int rc = ble_hs_util_ensure_addr(0);
    if (rc != 0) {
        ESP_LOGE(TAG, "ble_hs_util_ensure_addr failed: %d", rc);
        return;
    }
    rc = ble_hs_id_infer_auto(0, &g_instance->own_addr_type_);
    if (rc != 0) {
        ESP_LOGE(TAG, "ble_hs_id_infer_auto failed: %d", rc);
        return;
    }
    uint8_t addr[6] = {0};
    ble_hs_id_copy_addr(g_instance->own_addr_type_, addr, nullptr);
    ESP_LOGI(TAG, "BLE addr: %02X:%02X:%02X:%02X:%02X:%02X",
             addr[5], addr[4], addr[3], addr[2], addr[1], addr[0]);
    g_instance->StartAdvertising();
}

void BleScreenServer::StartAdvertising() {
    struct ble_hs_adv_fields fields = {};
    fields.flags = BLE_HS_ADV_F_DISC_GEN | BLE_HS_ADV_F_BREDR_UNSUP;
    fields.name = reinterpret_cast<const uint8_t*>(kDeviceName);
    fields.name_len = static_cast<uint8_t>(std::strlen(kDeviceName));
    fields.name_is_complete = 1;
    fields.uuids16 = const_cast<ble_uuid16_t*>(&kServiceUuid);
    fields.num_uuids16 = 1;
    fields.uuids16_is_complete = 1;

    int rc = ble_gap_adv_set_fields(&fields);
    if (rc != 0) {
        ESP_LOGE(TAG, "ble_gap_adv_set_fields failed: %d", rc);
        return;
    }

    struct ble_gap_adv_params adv_params = {};
    adv_params.conn_mode = BLE_GAP_CONN_MODE_UND;
    adv_params.disc_mode = BLE_GAP_DISC_MODE_GEN;

    rc = ble_gap_adv_start(own_addr_type_, nullptr, BLE_HS_FOREVER, &adv_params,
                           &BleScreenServer::GapEvent, nullptr);
    if (rc != 0) {
        ESP_LOGE(TAG, "ble_gap_adv_start failed: %d", rc);
    } else {
        ESP_LOGI(TAG, "BLE advertising started (%s)", kDeviceName);
    }
}

int BleScreenServer::GapEvent(struct ble_gap_event* event, void* arg) {
    (void)arg;
    if (!g_instance) return 0;

    switch (event->type) {
        case BLE_GAP_EVENT_CONNECT:
            if (event->connect.status == 0) {
                g_instance->connected_ = true;
                g_instance->rx_buf_.clear();
                ESP_LOGI(TAG, "BLE connected (handle=%u)", event->connect.conn_handle);
                if (g_instance->on_link_change_) {
                    g_instance->on_link_change_(true);
                }
            } else {
                ESP_LOGW(TAG, "BLE connect failed: status=%d", event->connect.status);
                g_instance->StartAdvertising();
            }
            return 0;

        case BLE_GAP_EVENT_DISCONNECT:
            g_instance->connected_ = false;
            g_instance->rx_buf_.clear();
            ESP_LOGI(TAG, "BLE disconnected (reason=%d)", event->disconnect.reason);
            if (g_instance->on_link_change_) {
                g_instance->on_link_change_(false);
            }
            g_instance->StartAdvertising();
            return 0;

        case BLE_GAP_EVENT_ADV_COMPLETE:
            g_instance->StartAdvertising();
            return 0;

        case BLE_GAP_EVENT_MTU:
            ESP_LOGI(TAG, "BLE MTU updated: %u", event->mtu.value);
            return 0;

        default:
            return 0;
    }
}

int BleScreenServer::GattWriteAccess(uint16_t conn_handle, uint16_t attr_handle,
                                     struct ble_gatt_access_ctxt* ctxt, void* arg) {
    (void)conn_handle;
    (void)attr_handle;
    (void)arg;
    if (!g_instance || ctxt->op != BLE_GATT_ACCESS_OP_WRITE_CHR) {
        return BLE_ATT_ERR_UNLIKELY;
    }
    const uint16_t len = OS_MBUF_PKTLEN(ctxt->om);
    if (len == 0) return 0;

    uint8_t chunk[256];
    uint16_t offset = 0;
    while (offset < len) {
        const uint16_t take = (len - offset > sizeof(chunk)) ? sizeof(chunk) : (len - offset);
        if (os_mbuf_copydata(ctxt->om, offset, take, chunk) != 0) {
            return BLE_ATT_ERR_UNLIKELY;
        }
        g_instance->HandleIncomingBytes(chunk, take);
        offset += take;
    }
    return 0;
}

int BleScreenServer::GattAirReadAccess(uint16_t conn_handle, uint16_t attr_handle,
                                       struct ble_gatt_access_ctxt* ctxt, void* arg) {
    (void)conn_handle;
    (void)attr_handle;
    (void)arg;
    if (!g_instance || ctxt->op != BLE_GATT_ACCESS_OP_READ_CHR) {
        return BLE_ATT_ERR_UNLIKELY;
    }
    std::string payload = g_instance->air_provider_ ? g_instance->air_provider_() : "{}";
    if (payload.size() > 240) {
        payload.resize(240);
    }
    const int rc = os_mbuf_append(ctxt->om, payload.data(), static_cast<uint16_t>(payload.size()));
    return rc == 0 ? 0 : BLE_ATT_ERR_INSUFFICIENT_RES;
}

void BleScreenServer::HandleIncomingBytes(const uint8_t* data, size_t len) {
    if (rx_buf_.size() + len > kMaxRxBuffer) {
        ESP_LOGW(TAG, "RX buffer overflow, clearing");
        rx_buf_.clear();
    }
    rx_buf_.append(reinterpret_cast<const char*>(data), len);

    // Delimited frames ending with '\n'
    size_t nl = 0;
    while ((nl = rx_buf_.find('\n')) != std::string::npos) {
        std::string line = rx_buf_.substr(0, nl);
        rx_buf_.erase(0, nl + 1);
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        if (!line.empty()) {
            EmitMessage(line);
        }
    }

    // Convenience: if a single-write complete JSON object arrives without '\n'
    if (rx_buf_.size() >= 2 && rx_buf_.front() == '{' && rx_buf_.back() == '}') {
        std::string line = std::move(rx_buf_);
        rx_buf_.clear();
        EmitMessage(line);
    }
}

void BleScreenServer::EmitMessage(const std::string& payload) {
    ESP_LOGI(TAG, "BLE rx (%u bytes)", static_cast<unsigned>(payload.size()));
    if (on_message_) {
        on_message_(payload);
    }
}

#else

void BleScreenServer::Start(MessageCallback, LinkCallback, AirProvider) {}

#endif
