#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>

class BleScreenServer {
public:
    using MessageCallback = std::function<void(const std::string&)>;
    using LinkCallback = std::function<void(bool)>;
    using AirProvider = std::function<std::string()>;

    void Start(MessageCallback on_message, LinkCallback on_link_change,
               AirProvider air_provider);

    bool IsConnected() const { return connected_; }

private:
    static void OnSync();
    static void OnReset(int reason);
    static void HostTask(void* param);
    static int GapEvent(struct ble_gap_event* event, void* arg);
    static int GattWriteAccess(uint16_t conn_handle, uint16_t attr_handle,
                               struct ble_gatt_access_ctxt* ctxt, void* arg);
    static int GattAirReadAccess(uint16_t conn_handle, uint16_t attr_handle,
                                 struct ble_gatt_access_ctxt* ctxt, void* arg);

    void StartAdvertising();
    void HandleIncomingBytes(const uint8_t* data, size_t len);
    void EmitMessage(const std::string& payload);

    MessageCallback on_message_;
    LinkCallback on_link_change_;
    AirProvider air_provider_;
    std::string rx_buf_;
    uint8_t own_addr_type_ = 0;
    bool connected_ = false;
    bool started_ = false;
};
