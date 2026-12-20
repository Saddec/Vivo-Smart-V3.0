#ifndef CLOUD_MQTT_MANAGER_H
#define CLOUD_MQTT_MANAGER_H

#include <Arduino.h>
#include <vector>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <mqtt_client.h>

class CloudMqttManager {
public:
    void begin();
    void loop();
    void reloadConfig();
    void requestStatePublish();
    bool isConnected() const { return _connected; }
    bool isEnabled() const { return _enabled; }
    String getStatusJson();
    String getDeviceId() const { return _deviceId; }

private:
    bool _enabled = false;
    bool _useTls = true;
    String _host = "";
    uint16_t _port = 8883;
    uint16_t _wsPort = 8884;
    String _user = "";
    String _pass = "";
    String _deviceId = "";

    // Stored persistent topic strings for esp_mqtt_client_config_t
    String _uriBuf = "";
    String _clientIdBuf = "";
    String _availTopic = "";
    String _stateTopic = "";
    String _cmdTopic = "";
    String _respTopic = "";

    esp_mqtt_client_handle_t _client = nullptr;
    SemaphoreHandle_t _mutex = nullptr;
    std::vector<String> _cmdQueue;
    String _rxAccum = "";

    volatile bool _connected = false;
    volatile bool _justConnected = false;
    volatile bool _reloadRequested = false;
    volatile bool _stateDirty = false;

    String _lastStatus = "غير مفعل";
    String _lastError = "";
    unsigned long _lastStatePubMs = 0;
    unsigned long _lastConnectAttemptMs = 0;

    // Last-published fingerprint to auto-push on important state transitions
    int _lastAudioState = -1;
    uint8_t _lastAudioVol = 255;
    bool _lastEidMode = false;

    void loadConfig();
    void startClient();
    void stopClient();
    void publishState();
    void publishResponse(const String& reqId, const String& action, bool ok, const String& extraJson = "");
    void handleCommand(const String& payload);
    void handleHttpProxy(const String& reqId, const String& method, const String& path, const String& ct, const String& body, const String& bodyB64);
    String buildStateJson();
    String buildFilesJson();
    String buildRadiosJson();
    String buildLogsJson(int limit, const String& levelFilter);
    String getDefaultDeviceId();
    static String sanitizeDeviceId(const String& raw);
    static void mqttEventHandler(void* handler_args, esp_event_base_t base, int32_t event_id, void* event_data);
};

extern CloudMqttManager cloudMqttManager;

#endif
