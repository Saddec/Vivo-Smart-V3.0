#include "CloudMqttManager.h"
#include "EthernetManager.h"
#include "VivoWebServer.h"
#include "SystemTask.h"
#include "AudioTask.h"
#include "GPIOManager.h"
#include "PresenceManager.h"
#include "EidMode.h"
#include "Scheduler.h"
#include "MaghribManager.h"
#include "SDManager.h"
#include "EventLogger.h"
#include "PrayerTimesEngine.h"

#include <WiFi.h>
#include <WiFiClient.h>
#include <HTTPClient.h>
#include <Preferences.h>
#include <ArduinoJson.h>
#include <LittleFS.h>
#include <SD.h>
#include <mbedtls/base64.h>

// Root CA certificates for major free TLS MQTT cloud brokers:
// 1. DigiCert Global Root G2 (EMQX Cloud Serverless *.emqxsl.com, valid until 2038)
// 2. DigiCert Global Root CA (DigiCert cross-signed chains, valid until 2031)
// 3. ISRG Root X1 (HiveMQ Cloud *.hivemq.cloud & Let's Encrypt, valid until 2035)
static const char CLOUD_ROOT_CAS_PEM[] =
"-----BEGIN CERTIFICATE-----\n"
"MIIDjjCCAnagAwIBAgIQAzrx5qcRqaC7KGSxHQn65TANBgkqhkiG9w0BAQsFADBh\n"
"MQswCQYDVQQGEwJVUzEVMBMGA1UEChMMRGlnaUNlcnQgSW5jMRkwFwYDVQQLExB3\n"
"d3cuZGlnaWNlcnQuY29tMSAwHgYDVQQDExdEaWdpQ2VydCBHbG9iYWwgUm9vdCBH\n"
"MjAeFw0xMzA4MDExMjAwMDBaFw0zODAxMTUxMjAwMDBaMGExCzAJBgNVBAYTAlVT\n"
"MRUwEwYDVQQKEwxEaWdpQ2VydCBJbmMxGTAXBgNVBAsTEHd3dy5kaWdpY2VydC5j\n"
"b20xIDAeBgNVBAMTF0RpZ2lDZXJ0IEdsb2JhbCBSb290IEcyMIIBIjANBgkqhkiG\n"
"9w0BAQEFAAOCAQ8AMIIBCgKCAQEAuzfNNNx7a8myaJCtSnX/RrohCgiN9RlUyfuI\n"
"2/Ou8jqJkTx65qsGGmvPrC3oXgkkRLpimn7Wo6h+4FR1IAWsULecYxpsMNzaHxmx\n"
"1x7e/dfgy5SDN67sH0NO3Xss0r0upS/kqbitOtSZpLYl6ZtrAGCSYP9PIUkY92eQ\n"
"q2EGnI/yuum06ZIya7XzV+hdG82MHauVBJVJ8zUtluNJbd134/tJS7SsVQepj5Wz\n"
"tCO7TG1F8PapspUwtP1MVYwnSlcUfIKdzXOS0xZKBgyMUNGPHgm+F6HmIcr9g+UQ\n"
"vIOlCsRnKPZzFBQ9RnbDhxSJITRNrw9FDKZJobq7nMWxM4MphQIDAQABo0IwQDAP\n"
"BgNVHRMBAf8EBTADAQH/MA4GA1UdDwEB/wQEAwIBhjAdBgNVHQ4EFgQUTiJUIBiV\n"
"5uNu5g/6+rkS7QYXjzkwDQYJKoZIhvcNAQELBQADggEBAGBnKJRvDkhj6zHd6mcY\n"
"1Yl9PMWLSn/pvtsrF9+wX3N3KjITOYFnQoQj8kVnNeyIv/iPsGEMNKSuIEyExtv4\n"
"NeF22d+mQrvHRAiGfzZ0JFrabA0UWTW98kndth/Jsw1HKj2ZL7tcu7XUIOGZX1NG\n"
"Fdtom/DzMNU+MeKNhJ7jitralj41E6Vf8PlwUHBHQRFXGU7Aj64GxJUTFy8bJZ91\n"
"8rGOmaFvE7FBcf6IKshPECBV1/MUReXgRPTqh5Uykw7+U0b6LJ3/iyK5S9kJRaTe\n"
"pLiaWN0bfVKfjllDiIGknibVb63dDcY3fe0Dkhvld1927jyNxF1WW6LZZm6zNTfl\n"
"MrY=\n"
"-----END CERTIFICATE-----\n"
"-----BEGIN CERTIFICATE-----\n"
"MIIDrzCCApegAwIBAgIQCDvgVpBCRrGhdWrJWZHHSjANBgkqhkiG9w0BAQUFADBh\n"
"MQswCQYDVQQGEwJVUzEVMBMGA1UEChMMRGlnaUNlcnQgSW5jMRkwFwYDVQQLExB3\n"
"d3cuZGlnaWNlcnQuY29tMSAwHgYDVQQDExdEaWdpQ2VydCBHbG9iYWwgUm9vdCBD\n"
"QTAeFw0wNjExMTAwMDAwMDBaFw0zMTExMTAwMDAwMDBaMGExCzAJBgNVBAYTAlVT\n"
"MRUwEwYDVQQKEwxEaWdpQ2VydCBJbmMxGTAXBgNVBAsTEHd3dy5kaWdpY2VydC5j\n"
"b20xIDAeBgNVBAMTF0RpZ2lDZXJ0IEdsb2JhbCBSb290IENBMIIBIjANBgkqhkiG\n"
"9w0BAQEFAAOCAQ8AMIIBCgKCAQEA4jvhEXLeqKTTo1eqUKKPC3eQyaKl7hLOllsB\n"
"CSDMAZOnTjC3U/dDxGkAV53ijSLdhwZAAIEJzs4bg7/fzTtxRuLWZscFs3YnFo97\n"
"nh6Vfe63SKMI2tavegw5BmV/Sl0fvBf4q77uKNd0f3p4mVmFaG5cIzJLv07A6Fpt\n"
"43C/dxC//AH2hdmoRBBYMql1GNXRor5H4idq9Joz+EkIYIvUX7Q6hL+hqkpMfT7P\n"
"T19sdl6gSzeRntwi5m3OFBqOasv+zbMUZBfHWymeMr/y7vrTC0LUq7dBMtoM1O/4\n"
"gdW7jVg/tRvoSSiicNoxBN33shbyTApOB6jtSj1etX+jkMOvJwIDAQABo2MwYTAO\n"
"BgNVHQ8BAf8EBAMCAYYwDwYDVR0TAQH/BAUwAwEB/zAdBgNVHQ4EFgQUA95QNVbR\n"
"TLtm8KPiGxvDl7I90VUwHwYDVR0jBBgwFoAUA95QNVbRTLtm8KPiGxvDl7I90VUw\n"
"DQYJKoZIhvcNAQEFBQADggEBAMucN6pIExIK+t1EnE9SsPTfrgT1eXkIoyQY/Esr\n"
"hMAtudXH/vTBH1jLuG2cenTnmCmrEbXjcKChzUyImZOMkXDiqw8cvpOp/2PV5Adg\n"
"06O/nVsJ8dWO41P0jmP6P6fbtGbfYmbW0W5BjfIttep3Sp+dWOIrWcBAI+0tKIJF\n"
"PnlUkiaY4IBIqDfv8NZ5YBberOgOzW6sRBc4L0na4UU+Krk2U886UAb3LujEV0ls\n"
"YSEY1QSteDwsOoBrp+uvFRTp2InBuThs4pFsiv9kuXclVzDAGySj4dzp30d8tbQk\n"
"CAUw7C29C79Fv1C5qfPrmAESrciIxpg0X40KPMbp1ZWVbd4=\n"
"-----END CERTIFICATE-----\n"
"-----BEGIN CERTIFICATE-----\n"
"MIIFazCCA1OgAwIBAgIRAIIQz7DSQONZRGPgu2OCiwAwDQYJKoZIhvcNAQELBQAw\n"
"TzELMAkGA1UEBhMCVVMxKTAnBgNVBAoTIEludGVybmV0IFNlY3VyaXR5IFJlc2Vh\n"
"cmNoIEdyb3VwMRUwEwYDVQQDEwxJU1JHIFJvb3QgWDEwHhcNMTUwNjA0MTEwNDM4\n"
"WhcNMzUwNjA0MTEwNDM4WjBPMQswCQYDVQQGEwJVUzEpMCcGA1UEChMgSW50ZXJu\n"
"ZXQgU2VjdXJpdHkgUmVzZWFyY2ggR3JvdXAxFTATBgNVBAMTDElTUkcgUm9vdCBY\n"
"MTCCAiIwDQYJKoZIhvcNAQEBBQADggIPADCCAgoCggIBAK3oJHP0FDfzm54rVygc\n"
"h77ct984kIxuPOZXoHj3dcKi/vVqbvYATyjb3miGbESTtrFj/RQSa78f0uoxmyF+\n"
"0TM8ukj13Xnfs7j/EvEhmkvBioZxaUpmZmyPfjxwv60pIgbz5MDmgK7iS4+3mX6U\n"
"A5/TR5d8mUgjU+g4rk8Kb4Mu0UlXjIB0ttov0DiNewNwIRt18jA8+o+u3dpjq+sW\n"
"T8KOEUt+zwvo/7V3LvSye0rgTBIlDHCNAymg4VMk7BPZ7hm/ELNKjD+Jo2FR3qyH\n"
"B5T0Y3HsLuJvW5iB4YlcNHlsdu87kGJ55tukmi8mxdAQ4Q7e2RCOFvu396j3x+UC\n"
"B5iPNgiV5+I3lg02dZ77DnKxHZu8A/lJBdiB3QW0KtZB6awBdpUKD9jf1b0SHzUv\n"
"KBds0pjBqAlkd25HN7rOrFleaJ1/ctaJxQZBKT5ZPt0m9STJEadao0xAH0ahmbWn\n"
"OlFuhjuefXKnEgV4We0+UXgVCwOPjdAvBbI+e0ocS3MFEvzG6uBQE3xDk3SzynTn\n"
"jh8BCNAw1FtxNrQHusEwMFxIt4I7mKZ9YIqioymCzLq9gwQbooMDQaHWBfEbwrbw\n"
"qHyGO0aoSCqI3Haadr8faqU9GY/rOPNk3sgrDQoo//fb4hVC1CLQJ13hef4Y53CI\n"
"rU7m2Ys6xt0nUW7/vGT1M0NPAgMBAAGjQjBAMA4GA1UdDwEB/wQEAwIBBjAPBgNV\n"
"HRMBAf8EBTADAQH/MB0GA1UdDgQWBBR5tFnme7bl5AFzgAiIyBpY9umbbjANBgkq\n"
"hkiG9w0BAQsFAAOCAgEAVR9YqbyyqFDQDLHYGmkgJykIrGF1XIpu+ILlaS/V9lZL\n"
"ubhzEFnTIZd+50xx+7LSYK05qAvqFyFWhfFQDlnrzuBZ6brJFe+GnY+EgPbk6ZGQ\n"
"3BebYhtF8GaV0nxvwuo77x/Py9auJ/GpsMiu/X1+mvoiBOv/2X/qkSsisRcOj/KK\n"
"NFtY2PwByVS5uCbMiogziUwthDyC3+6WVwW6LLv3xLfHTjuCvjHIInNzktHCgKQ5\n"
"ORAzI4JMPJ+GslWYHb4phowim57iaztXOoJwTdwJx4nLCgdNbOhdjsnvzqvHu7Ur\n"
"TkXWStAmzOVyyghqpZXjFaH3pO3JLF+l+/+sKAIuvtd7u+Nxe5AW0wdeRlN8NwdC\n"
"jNPElpzVmbUq4JUagEiuTDkHzsxHpFKVK7q4+63SM1N95R1NbdWhscdCb+ZAJzVco\n"
"yi3B43njTOQ5yOf+1CceWxG1bQVs5ZufpsMljq4Ui0/1lvh+wjChP4kqKOJ2qxq4\n"
"RgqsahDYVvTH9w7jXbyLeiNdd8XM2w9U/t7y0Ff/9yi0GE44Za4rF2LN9d11TPAm\n"
"RGunUHBcnWEvgJBQl9nJEiU0Zsnvgc/ubhPgXRR4Xq37Z0j4r7g1SgEEzwxA57de\n"
"myPxgcYxn/eR44/KJ4EBs+lVDR3veyJm+kXQ99b21/+jh5Xos1AnX5iItreGCc=\n"
"-----END CERTIFICATE-----\n";

CloudMqttManager cloudMqttManager;

static const unsigned long STATE_PUBLISH_INTERVAL_MS = 30000;
static const unsigned long STATE_MIN_PUSH_GAP_MS = 3000;
static const size_t MAX_CMD_QUEUE_SIZE = 16;
static const size_t MAX_CMD_PAYLOAD_BYTES = 16384;
static const size_t MAX_HTTP_RESP_BYTES = 49152;
static const size_t HTTP_CHUNK_RAW_BYTES = 2700;

String CloudMqttManager::getDefaultDeviceId() {
    uint64_t mac = ESP.getEfuseMac();
    uint16_t suffix = (uint16_t)((mac >> 32) & 0xFFFF);
    char buf[32];
    snprintf(buf, sizeof(buf), "vivosmart-%04x", suffix);
    return String(buf);
}

String CloudMqttManager::sanitizeDeviceId(const String& raw) {
    String out = "";
    for (size_t i = 0; i < raw.length() && out.length() < 32; i++) {
        char c = raw.charAt(i);
        if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' || c == '_') {
            out += c;
        } else if (c >= 'A' && c <= 'Z') {
            out += (char)(c + 32);
        }
    }
    return out;
}

void CloudMqttManager::begin() {
    if (_mutex == nullptr) {
        _mutex = xSemaphoreCreateMutex();
    }
    loadConfig();
}

void CloudMqttManager::loadConfig() {
    Preferences prefs;
    prefs.begin("cloud_mqtt", true);
    _enabled = prefs.getBool("enabled", false);
    _host = prefs.getString("host", "");
    _port = prefs.getUShort("port", 8883);
    _wsPort = prefs.getUShort("wsPort", 8884);
    _user = prefs.getString("user", "");
    _pass = prefs.getString("pass", "");
    _deviceId = sanitizeDeviceId(prefs.getString("deviceId", ""));
    _useTls = prefs.getBool("useTls", true);
    prefs.end();

    _host.trim();
    _user.trim();
    if (_deviceId.isEmpty()) {
        _deviceId = getDefaultDeviceId();
    }
    if (_port == 0) _port = _useTls ? 8883 : 1883;
    if (_wsPort == 0) _wsPort = _useTls ? 8884 : 8000;

    _availTopic = "vivosmart/" + _deviceId + "/availability";
    _stateTopic = "vivosmart/" + _deviceId + "/state";
    _cmdTopic   = "vivosmart/" + _deviceId + "/cmd";
    _respTopic  = "vivosmart/" + _deviceId + "/resp";

    if (!_enabled) {
        _lastStatus = "غير مفعل";
        _lastError = "";
    } else if (_host.isEmpty()) {
        _lastStatus = "يرجى إدخال عنوان الخادم (Host)";
    } else {
        _lastStatus = "جاري الاتصال بالسحابة...";
    }
}

void CloudMqttManager::reloadConfig() {
    _reloadRequested = true;
}

void CloudMqttManager::requestStatePublish() {
    _stateDirty = true;
}

void CloudMqttManager::stopClient() {
    if (_client != nullptr) {
        if (_connected) {
            esp_mqtt_client_publish(_client, _availTopic.c_str(), "offline", 0, 1, 1);
            vTaskDelay(pdMS_TO_TICKS(80));
        }
        esp_mqtt_client_stop(_client);
        esp_mqtt_client_destroy(_client);
        _client = nullptr;
    }
    _connected = false;
    _justConnected = false;
    if (_mutex && xSemaphoreTake(_mutex, pdMS_TO_TICKS(100)) == pdTRUE) {
        _cmdQueue.clear();
        _rxAccum = "";
        xSemaphoreGive(_mutex);
    }
}

void CloudMqttManager::startClient() {
    if (_client != nullptr || !_enabled || _host.isEmpty()) return;

    _uriBuf = String(_useTls ? "mqtts://" : "mqtt://") + _host + ":" + String(_port);
    _clientIdBuf = _deviceId + "-esp-" + String((uint32_t)(ESP.getEfuseMac() & 0xFFFF), HEX);

    esp_mqtt_client_config_t cfg;
    memset(&cfg, 0, sizeof(cfg));
    cfg.uri = _uriBuf.c_str();
    cfg.client_id = _clientIdBuf.c_str();
    if (_user.length() > 0) cfg.username = _user.c_str();
    if (_pass.length() > 0) cfg.password = _pass.c_str();

    cfg.lwt_topic = _availTopic.c_str();
    cfg.lwt_msg = "offline";
    cfg.lwt_msg_len = 7;
    cfg.lwt_qos = 1;
    cfg.lwt_retain = 1;

    cfg.keepalive = 45;
    cfg.reconnect_timeout_ms = 10000;
    cfg.network_timeout_ms = 10000;
    cfg.buffer_size = 4096;
    cfg.out_buffer_size = 4096;
    cfg.task_stack = 6144;
    cfg.task_prio = 3;

    if (_useTls) {
        cfg.cert_pem = CLOUD_ROOT_CAS_PEM;
    }

    _client = esp_mqtt_client_init(&cfg);
    if (_client == nullptr) {
        _lastStatus = "فشل تهيئة عميل السحابة ❌";
        _lastError = "esp_mqtt_client_init failed";
        LOG_E("CLOUD", "Failed to initialize Cloud MQTT client");
        return;
    }

    esp_mqtt_client_register_event(_client, MQTT_EVENT_ANY, mqttEventHandler, this);
    esp_err_t err = esp_mqtt_client_start(_client);
    if (err != ESP_OK) {
        _lastStatus = "فشل تشغيل عميل السحابة ❌";
        _lastError = "esp_mqtt_client_start err=" + String((int)err);
        LOG_E("CLOUD", "Failed to start Cloud MQTT client (err=%d)", (int)err);
        esp_mqtt_client_destroy(_client);
        _client = nullptr;
        return;
    }

    _lastConnectAttemptMs = millis();
    _lastStatus = "جاري الاتصال بالسحابة...";
    LOG_SYS("CLOUD", "Cloud MQTT starting -> %s (deviceId=%s)", _uriBuf.c_str(), _deviceId.c_str());
}

void CloudMqttManager::mqttEventHandler(void* handler_args, esp_event_base_t base, int32_t event_id, void* event_data) {
    CloudMqttManager* self = static_cast<CloudMqttManager*>(handler_args);
    esp_mqtt_event_handle_t event = static_cast<esp_mqtt_event_handle_t>(event_data);
    if (!self || !event) return;

    switch ((esp_mqtt_event_id_t)event_id) {
        case MQTT_EVENT_CONNECTED:
            self->_connected = true;
            self->_justConnected = true;
            self->_lastStatus = "متصل بالسحابة ✅";
            self->_lastError = "";
            break;

        case MQTT_EVENT_DISCONNECTED:
            self->_connected = false;
            if (self->_enabled && !self->_lastError.startsWith("auth_refused_") && !self->_lastError.startsWith("conn_refused_")) {
                self->_lastStatus = "غير متصل - جاري إعادة المحاولة...";
            }
            break;

        case MQTT_EVENT_DATA: {
            if (event->data == nullptr || event->data_len <= 0) break;
            if (event->total_data_len > (int)MAX_CMD_PAYLOAD_BYTES) break;

            if (self->_mutex && xSemaphoreTake(self->_mutex, pdMS_TO_TICKS(50)) == pdTRUE) {
                if (event->current_data_offset == 0) {
                    self->_rxAccum = "";
                    self->_rxAccum.reserve(event->total_data_len + 1);
                }
                self->_rxAccum.concat(event->data, event->data_len);
                if (event->current_data_offset + event->data_len >= event->total_data_len) {
                    if (self->_cmdQueue.size() < MAX_CMD_QUEUE_SIZE) {
                        self->_cmdQueue.push_back(self->_rxAccum);
                    }
                    self->_rxAccum = "";
                }
                xSemaphoreGive(self->_mutex);
            }
            break;
        }

        case MQTT_EVENT_ERROR:
            if (event->error_handle) {
                if (event->error_handle->error_type == MQTT_ERROR_TYPE_CONNECTION_REFUSED) {
                    int rc = (int)event->error_handle->connect_return_code;
                    if (rc == MQTT_CONNECTION_REFUSE_BAD_USERNAME || rc == MQTT_CONNECTION_REFUSE_NOT_AUTHORIZED) {
                        self->_lastStatus = "فشل المصادقة (تحقق من اسم المستخدم وكلمة المرور) ❌";
                        self->_lastError = "auth_refused_" + String(rc);
                    } else {
                        self->_lastStatus = "رفض الخادم الاتصال (رمز " + String(rc) + ") ❌";
                        self->_lastError = "conn_refused_" + String(rc);
                    }
                } else if (event->error_handle->error_type == MQTT_ERROR_TYPE_TCP_TRANSPORT) {
                    self->_lastStatus = "تعذر الاتصال بالخادم (تحقق من العنوان والإنترنت) ❌";
                    self->_lastError = "tls_or_tcp_err_" + String((int)event->error_handle->esp_tls_last_esp_err)
                        + "_stack_" + String((int)event->error_handle->esp_tls_stack_err)
                        + "_flags_" + String((int)event->error_handle->esp_tls_cert_verify_flags);
                }
            }
            break;

        default:
            break;
    }
}

void CloudMqttManager::loop() {
    if (_reloadRequested) {
        _reloadRequested = false;
        stopClient();
        loadConfig();
    }

    if (!_enabled || _host.isEmpty()) {
        if (_client != nullptr) stopClient();
        return;
    }

    if (!EthernetManager::isAnyNetworkConnected()) {
        return;
    }

    // Start client once Wi-Fi + system clock are ready (needed for TLS certificate validation)
    if (_client == nullptr) {
        if (isSystemTimeValid() || millis() > 25000) {
            if (_lastConnectAttemptMs == 0 || millis() - _lastConnectAttemptMs >= 10000) {
                startClient();
            }
        }
        return;
    }

    if (_justConnected) {
        _justConnected = false;
        esp_mqtt_client_enqueue(_client, _availTopic.c_str(), "online", 0, 1, 1, true);
        esp_mqtt_client_subscribe(_client, _cmdTopic.c_str(), 1);
        LOG_SYS("CLOUD", "Connected to Cloud MQTT broker: %s (topic: vivosmart/%s)", _host.c_str(), _deviceId.c_str());
        publishState();
    }

    if (!_connected) return;

    // Process queued remote commands safely on Core 0
    std::vector<String> batch;
    if (_mutex && xSemaphoreTake(_mutex, pdMS_TO_TICKS(50)) == pdTRUE) {
        if (!_cmdQueue.empty()) {
            batch.swap(_cmdQueue);
        }
        xSemaphoreGive(_mutex);
    }
    for (const String& payload : batch) {
        feedSystemWatchdog();
        handleCommand(payload);
    }

    // Detect important local state changes so remote dashboards update immediately
    int curAudioState = (int)audioManager.getState();
    uint8_t curVol = audioManager.getVolume();
    bool curEid = isEidMode();
    if (curAudioState != _lastAudioState || curVol != _lastAudioVol || curEid != _lastEidMode) {
        _stateDirty = true;
    }

    unsigned long nowMs = millis();
    bool periodicDue = (_lastStatePubMs == 0 || nowMs - _lastStatePubMs >= STATE_PUBLISH_INTERVAL_MS);
    bool dirtyDue = (_stateDirty && (nowMs - _lastStatePubMs >= STATE_MIN_PUSH_GAP_MS));
    if (periodicDue || dirtyDue) {
        _stateDirty = false;
        publishState();
    }
}

static String computeNextPrayerStr(const PrayerTimesResult& pt) {
    if (!pt.valid) return "--";
    time_t now = time(nullptr);
    struct tm t;
    localtime_r(&now, &t);
    int curMin = t.tm_hour * 60 + t.tm_min;
    const String names[5] = {"الفجر", "الظهر", "العصر", "المغرب", "العشاء"};
    const String times[5] = {pt.fajr, pt.dhuhr, pt.asr, pt.maghrib, pt.isha};
    for (int i = 0; i < 5; i++) {
        if (times[i].length() >= 5) {
            int pMin = times[i].substring(0, 2).toInt() * 60 + times[i].substring(3, 5).toInt();
            if (pMin > curMin) {
                return names[i] + " " + times[i];
            }
        }
    }
    return "الفجر " + pt.fajr;
}

String CloudMqttManager::buildStateJson() {
    DynamicJsonDocument doc(3072);

    bool isPlaying = (audioManager.getState() != AUDIO_IDLE);
    doc["online"] = true;
    doc["deviceId"] = _deviceId;
    doc["time"] = getCurrentTimeStr();
    doc["greg"] = getCurrentDateStr();
    doc["hijri"] = PrayerTimesEngine::gregorianToHijri(time(nullptr));
    doc["uptime"] = (uint32_t)(millis() / 1000);
    doc["freeHeap"] = ESP.getFreeHeap();
    doc["ip"] = EthernetManager::getActiveIP();
    doc["ssid"] = WiFi.status() == WL_CONNECTED ? WiFi.SSID() : "";
    doc["eth"] = ethernetManager.isConnected();
    doc["ethIp"] = ethernetManager.ipString();
    doc["ethLink"] = ethernetManager.isLinkUp();
    doc["netMode"] = EthernetManager::getActiveNetworkMode();

    doc["playing"] = isPlaying;
    doc["state"] = (int)audioManager.getState();
    doc["adhan"] = audioManager.isAdhanPlaying();
    doc["eidMode"] = isEidMode();
    doc["volume"] = audioManager.getVolume();
    doc["file"] = audioManager.getCurrentFile();
    doc["status_text"] = isPlaying ? audioManager.getAudioDescription() : "متوقف";
    doc["pos"] = audioManager.getAudioCurrentTime();
    doc["dur"] = audioManager.getAudioFileDuration();

    JsonObject sdObj = doc.createNestedObject("sd");
    sdObj["connected"] = isSDReady();
    sdObj["totalMB"] = getSDTotalMB();
    sdObj["usedMB"] = getSDUsedMB();

    PrayerTimesResult pt = getTodayPrayerSafe();
    JsonObject prObj = doc.createNestedObject("prayers");
    prObj["valid"] = pt.valid;
    prObj["fajr"] = pt.fajr;
    prObj["sunrise"] = pt.sunrise;
    prObj["dhuhr"] = pt.dhuhr;
    prObj["asr"] = pt.asr;
    prObj["maghrib"] = pt.maghrib;
    prObj["isha"] = pt.isha;
    prObj["source"] = pt.source;
    prObj["next"] = computeNextPrayerStr(pt);

    // GPIO outputs (compact, tightly scoped to minimize peak internal DRAM)
    {
        DynamicJsonDocument gpioDoc(1024);
        if (deserializeJson(gpioDoc, getGpioOutputStatesJson()) == DeserializationError::Ok && gpioDoc.is<JsonArray>()) {
            JsonArray outArr = doc.createNestedArray("gpio");
            for (JsonObject g : gpioDoc.as<JsonArray>()) {
                JsonObject o = outArr.createNestedObject();
                o["pin"] = g["pin"];
                o["state"] = g["state"];
                o["mode"] = g["mode"];
                o["label"] = g["label"];
                o["scheduleActive"] = g["scheduleActive"];
            }
        }
    }

    // GPIO inputs (only configured pins to save payload, tightly scoped)
    {
        DynamicJsonDocument inDoc(1024);
        if (deserializeJson(inDoc, getGpioInputStatesJson()) == DeserializationError::Ok && inDoc.is<JsonArray>()) {
            JsonArray inArr = doc.createNestedArray("inputs");
            for (JsonObject inp : inDoc.as<JsonArray>()) {
                if (inp["configured"] | false) {
                    JsonObject o = inArr.createNestedObject();
                    o["pin"] = inp["pin"];
                    o["name"] = inp["name"];
                    o["active"] = inp["active"];
                    o["lastTriggerAgoSec"] = inp["lastTriggerAgoSec"];
                }
            }
        }
    }

    // Presence summary (compact, tightly scoped)
    {
        DynamicJsonDocument presDoc(1536);
        if (deserializeJson(presDoc, getPresenceStatusJson()) == DeserializationError::Ok && presDoc.is<JsonObject>()) {
            JsonObject pObj = doc.createNestedObject("presence");
            pObj["enabled"] = presDoc["enabled"] | false;
            pObj["state"] = presDoc["state"] | "away";
            pObj["mode"] = presDoc["mode"] | 2;
            JsonArray devs = pObj.createNestedArray("devices");
            if (presDoc["devices"].is<JsonArray>()) {
                for (JsonObject d : presDoc["devices"].as<JsonArray>()) {
                    JsonObject o = devs.createNestedObject();
                    o["name"] = d["name"];
                    o["state"] = d["state"];
                    o["lastIp"] = d["lastIp"];
                    o["enabled"] = d["enabled"];
                }
            }
        }
    }

    String out;
    serializeJson(doc, out);
    return out;
}

void CloudMqttManager::publishState() {
    if (!_client || !_connected) return;
    if (ESP.getFreeHeap() < 20000) return;
    String json = buildStateJson();
    // Non-blocking enqueue so SystemTask NEVER stalls on Cloud TLS network writes
    esp_mqtt_client_enqueue(_client, _stateTopic.c_str(), json.c_str(), json.length(), 0, 1, true);
    _lastStatePubMs = millis();
    _lastAudioState = (int)audioManager.getState();
    _lastAudioVol = audioManager.getVolume();
    _lastEidMode = isEidMode();
}

void CloudMqttManager::publishResponse(const String& reqId, const String& action, bool ok, const String& extraJson) {
    if (!_client || !_connected) return;
    String out;
    out.reserve(extraJson.length() + 128);
    out = "{\"id\":\"" + reqId + "\",\"action\":\"" + action + "\",\"ok\":" + (ok ? "true" : "false");
    if (extraJson.length() > 0) {
        out += "," + extraJson;
    }
    out += "}";
    esp_mqtt_client_enqueue(_client, _respTopic.c_str(), out.c_str(), out.length(), 1, 0, true);
}

String CloudMqttManager::buildLogsJson(int limit, const String& levelFilter) {
    if (limit < 1) limit = 1;
    if (limit > 35) limit = 35;
    std::vector<String> logs = EventLogger::getInstance().getRecentLogs(limit, levelFilter);
    String json;
    json.reserve(min((size_t)(logs.size() * 140 + 32), (size_t)6500));
    json = "[";
    for (size_t i = 0; i < logs.size(); i++) {
        String line = logs[i];
        int p1 = line.indexOf('|'); if (p1 == -1) continue;
        int p2 = line.indexOf('|', p1 + 1); if (p2 == -1) continue;
        int p3 = line.indexOf('|', p2 + 1); if (p3 == -1) continue;
        int p4 = line.indexOf('|', p3 + 1); if (p4 == -1) continue;
        int p5 = line.indexOf('|', p4 + 1); if (p5 == -1) continue;

        String ts = line.substring(0, p1);
        String lvl = line.substring(p1 + 1, p2);
        String cat = line.substring(p2 + 1, p3);
        String msg = line.substring(p3 + 1, p4);
        String heap = line.substring(p4 + 1, p5);
        String uptime = line.substring(p5 + 1);

        msg.replace("\\", "\\\\");
        msg.replace("\"", "\\\"");

        String entry = "{\"timestamp\":\"" + ts + "\",\"level\":\"" + lvl + "\",\"category\":\"" + cat + "\",\"message\":\"" + msg + "\",\"freeHeap\":" + heap + ",\"uptime\":" + uptime + "}";
        if (json.length() + entry.length() + 4 > 6500) break;
        if (json.length() > 1) json += ",";
        json += entry;
    }
    json += "]";
    return json;
}

static bool isAudioFilename(const String& name) {
    String lower = name;
    lower.toLowerCase();
    return lower.endsWith(".mp3") || lower.endsWith(".wav") || lower.endsWith(".aac") || lower.endsWith(".m4a");
}

static void collectAudioFiles(File dir, const String& prefix, std::vector<String>& out, int depth, size_t maxFiles) {
    if (depth > 2 || out.size() >= maxFiles) return;
    File f = dir.openNextFile();
    while (f && out.size() < maxFiles) {
        String fname = String(f.name());
        int slash = fname.lastIndexOf('/');
        String base = (slash >= 0) ? fname.substring(slash + 1) : fname;
        if (base.startsWith(".") || base == "logs" || base == "prayer_csv" || base == "System Volume Information") {
            f.close();
            f = dir.openNextFile();
            continue;
        }
        String rel = prefix.isEmpty() ? base : (prefix + "/" + base);
        if (f.isDirectory()) {
            collectAudioFiles(f, rel, out, depth + 1, maxFiles);
        } else if (isAudioFilename(base)) {
            out.push_back(rel);
        }
        f.close();
        f = dir.openNextFile();
    }
}

String CloudMqttManager::buildFilesJson() {
    if (!isSDReady()) return "[]";
    if (!tryLockSD(300)) return "[]";
    std::vector<String> files;
    File root = SD.open("/");
    if (root) {
        collectAudioFiles(root, "", files, 0, 60);
        root.close();
    }
    unlockSD();

    DynamicJsonDocument doc(4096);
    JsonArray arr = doc.to<JsonArray>();
    for (const String& rel : files) {
        arr.add(rel);
    }
    String out;
    serializeJson(doc, out);
    return out;
}

String CloudMqttManager::buildRadiosJson() {
    if (!LittleFS.exists("/radios.json")) return "[]";
    File f = LittleFS.open("/radios.json", "r");
    if (!f) return "[]";
    size_t sz = f.size();
    if (sz > 6000) {
        f.close();
        return "[]";
    }
    String content = f.readString();
    f.close();
    content.trim();
    return content.length() > 0 ? content : "[]";
}

static String cloudUrlDecode(const String& str) {
    String ret;
    ret.reserve(str.length());
    char temp[3];
    for (size_t i = 0; i < str.length(); i++) {
        char c = str[i];
        if (c == '%' && i + 2 < str.length()) {
            temp[0] = str[i + 1];
            temp[1] = str[i + 2];
            temp[2] = '\0';
            ret += (char)strtol(temp, NULL, 16);
            i += 2;
        } else if (c == '+') {
            ret += ' ';
        } else {
            ret += c;
        }
    }
    return ret;
}

static String extractFormParam(const String& queryOrBody, const char* key, const String& fallback = "") {
    if (queryOrBody.length() == 0) return fallback;
    String search = String(key) + "=";
    int pos = 0;
    while (pos < (int)queryOrBody.length()) {
        int amp = queryOrBody.indexOf('&', pos);
        String pair = (amp < 0) ? queryOrBody.substring(pos) : queryOrBody.substring(pos, amp);
        if (pair.startsWith(search)) {
            return cloudUrlDecode(pair.substring(search.length()));
        }
        if (amp < 0) break;
        pos = amp + 1;
    }
    return fallback;
}

void CloudMqttManager::handleHttpProxy(
    const String& reqId,
    const String& methodIn,
    const String& pathIn,
    const String& ctIn,
    const String& bodyIn,
    const String& bodyB64
) {
    String path = pathIn;
    path.trim();
    if (!path.startsWith("/api/") && path != "/radios.json") {
        publishResponse(reqId, "http", false, "\"status\":403,\"error\":\"invalid_path\"");
        return;
    }

    String method = methodIn;
    method.toUpperCase();
    if (method != "GET" && method != "POST" && method != "DELETE" && method != "PUT") {
        method = "GET";
    }

    String ct = ctIn.length() > 0 ? ctIn : "application/x-www-form-urlencoded;charset=UTF-8";

    // Prepare optional raw/binary payload
    std::vector<uint8_t> binPayload;
    const uint8_t* sendPtr = nullptr;
    size_t sendLen = 0;
    if (bodyB64.length() > 0) {
        size_t maxDec = (bodyB64.length() * 3) / 4 + 4;
        binPayload.resize(maxDec);
        size_t decLen = 0;
        if (mbedtls_base64_decode(binPayload.data(), binPayload.size(), &decLen,
                (const unsigned char*)bodyB64.c_str(), bodyB64.length()) == 0) {
            sendPtr = binPayload.data();
            sendLen = decLen;
        } else {
            publishResponse(reqId, "http", false, "\"status\":400,\"error\":\"invalid_b64\"");
            return;
        }
    } else if (bodyIn.length() > 0) {
        sendPtr = (const uint8_t*)bodyIn.c_str();
        sendLen = bodyIn.length();
    }

    int httpCode = -1;
    String respCt = "application/json";
    String respBody = "";
    bool handledDirectly = false;

    // Zero-socket direct in-memory handlers for high-frequency polled GET endpoints!
    // Eliminates ~95% of loopback TCP sockets and prevents lwIP TIME_WAIT/PCB exhaustion on ESP32-S3.
    if (method == "GET") {
        int qPos = path.indexOf('?');
        String basePath = (qPos >= 0) ? path.substring(0, qPos) : path;
        String queryStr = (qPos >= 0) ? path.substring(qPos + 1) : "";

        if (basePath == "/api/status") {
            DynamicJsonDocument sdoc(1536);
            bool isPlaying = (audioManager.getState() != AUDIO_IDLE);
            sdoc["authenticated"] = true;
            sdoc["playing"] = isPlaying;
            sdoc["file"] = audioManager.getCurrentFile();
            sdoc["volume"] = audioManager.getVolume();
            sdoc["state"] = (int)audioManager.getState();
            sdoc["adhan"] = audioManager.isAdhanPlaying();
            sdoc["eidMode"] = isEidMode();
            sdoc["status_text"] = isPlaying ? audioManager.getAudioDescription() : "متوقف";
            sdoc["wifi"] = WiFi.status() == WL_CONNECTED;
            sdoc["eth"] = ethernetManager.isConnected();
            sdoc["ethIp"] = ethernetManager.ipString();
            sdoc["ethLink"] = ethernetManager.isLinkUp();
            sdoc["ethDetected"] = ethernetManager.isDetected();
            sdoc["netMode"] = EthernetManager::getActiveNetworkMode();
            sdoc["ip"] = EthernetManager::getActiveIP();
            sdoc["time"] = getCurrentTimeStr();
            sdoc["greg"] = getCurrentDateStr();
            sdoc["hijri"] = PrayerTimesEngine::gregorianToHijri(time(nullptr));
            sdoc["resetReason"] = getBootResetReasonStr();
            sdoc["freeHeap"] = (uint32_t)ESP.getFreeHeap();
            sdoc["minFreeHeap"] = (uint32_t)ESP.getMinFreeHeap();
            sdoc["maxAllocHeap"] = (uint32_t)ESP.getMaxAllocHeap();
            sdoc["psramSize"] = (uint32_t)ESP.getPsramSize();
            sdoc["freePsram"] = (uint32_t)ESP.getFreePsram();
            BootDiagStats bs = getBootDiagStats();
            sdoc["bootCount"] = bs.totalBoots;
            sdoc["wdtResets"] = bs.wdtResets;
            sdoc["panicResets"] = bs.panicResets;
            sdoc["brownoutResets"] = bs.brownoutResets;
            sdoc["uptime"] = (uint32_t)(millis() / 1000UL);
            serializeJson(sdoc, respBody);
            httpCode = 200;
            handledDirectly = true;
        } else if (basePath == "/api/clock") {
            DynamicJsonDocument cdoc(256);
            cdoc["time"] = getCurrentTimeStr();
            cdoc["greg"] = getCurrentDateStr();
            cdoc["hijri"] = PrayerTimesEngine::gregorianToHijri(time(nullptr));
            serializeJson(cdoc, respBody);
            httpCode = 200;
            handledDirectly = true;
        } else if (basePath == "/api/prayer/times" && queryStr.length() == 0) {
            PrayerTimesResult pt = getTodayPrayerSafe();
            if (pt.valid) {
                DynamicJsonDocument pdoc(512);
                pdoc["valid"] = pt.valid;
                pdoc["fajr"] = pt.fajr;
                pdoc["sunrise"] = pt.sunrise;
                pdoc["dhuhr"] = pt.dhuhr;
                pdoc["asr"] = pt.asr;
                pdoc["maghrib"] = pt.maghrib;
                pdoc["isha"] = pt.isha;
                pdoc["source"] = pt.source;
                pdoc["next"] = computeNextPrayerStr(pt);
                serializeJson(pdoc, respBody);
                httpCode = 200;
                handledDirectly = true;
            }
        } else if (basePath == "/api/logs") {
            int limit = 35;
            String level = "";
            if (queryStr.length() > 0) {
                int lIdx = queryStr.indexOf("limit=");
                if (lIdx >= 0) {
                    int end = queryStr.indexOf('&', lIdx);
                    String lVal = (end >= 0) ? queryStr.substring(lIdx + 6, end) : queryStr.substring(lIdx + 6);
                    int parsed = lVal.toInt();
                    if (parsed > 0) limit = parsed;
                }
                int lvIdx = queryStr.indexOf("level=");
                if (lvIdx >= 0) {
                    int end = queryStr.indexOf('&', lvIdx);
                    level = (end >= 0) ? queryStr.substring(lvIdx + 6, end) : queryStr.substring(lvIdx + 6);
                }
            }
            respBody = buildLogsJson(limit, level);
            httpCode = 200;
            handledDirectly = true;
        } else if (basePath == "/api/presence/status") {
            respBody = getPresenceStatusJson();
            httpCode = 200;
            handledDirectly = true;
        } else if (basePath == "/api/presence/config") {
            respBody = getPresenceConfigJson();
            httpCode = 200;
            handledDirectly = true;
        } else if (basePath == "/api/cloud/config") {
            respBody = getStatusJson();
            httpCode = 200;
            handledDirectly = true;
        } else if (basePath == "/api/gpio/states") {
            respBody = getGpioOutputStatesJson();
            httpCode = 200;
            handledDirectly = true;
        } else if (basePath == "/api/gpio/inputs/states") {
            respBody = getGpioInputStatesJson();
            httpCode = 200;
            handledDirectly = true;
        } else if (basePath == "/api/scheduler/list") {
            respBody = scheduler.getAlertsJson();
            httpCode = 200;
            handledDirectly = true;
        } else if (basePath == "/api/audio/track_info") {
            // Polled every 2 seconds during playback — MUST stay zero-socket so audio & relays never stutter!
            DynamicJsonDocument tdoc(384);
            tdoc["duration"] = audioManager.getAudioFileDuration();
            tdoc["position"] = audioManager.getAudioCurrentTime();
            tdoc["state"] = (int)audioManager.getState();
            tdoc["adhan"] = audioManager.isAdhanPlaying();
            tdoc["file"] = audioManager.getCurrentFile();
            serializeJson(tdoc, respBody);
            httpCode = 200;
            handledDirectly = true;
        } else if (basePath == "/api/gpio/mappings") {
            respBody = getGpioMappingsJson();
            httpCode = 200;
            handledDirectly = true;
        } else if (basePath == "/api/gpio/schedule/list") {
            respBody = getGpioSchedulesJson();
            httpCode = 200;
            handledDirectly = true;
        } else if (basePath == "/api/maghrib/list") {
            respBody = maghribManager.getAlertsJson();
            httpCode = 200;
            handledDirectly = true;
        } else if (basePath == "/api/files/list") {
            bool forceRefresh = (queryStr.indexOf("force=1") >= 0 || queryStr.indexOf("force=true") >= 0);
            String cached = getCachedFileListJson();
            if ((!forceRefresh && cached.length() > 0) || (audioManager.getState() != AUDIO_IDLE && cached.length() > 0)) {
                respBody = cached;
                httpCode = 200;
                handledDirectly = true;
            }
        }
    } else if (method == "POST") {
        // Zero-socket direct in-memory handlers for playback & relay control over Cloud MQTT!
        // Eliminates loopback HTTP TCP blocking on Core 0 while audio/relays are active.
        int qPos = path.indexOf('?');
        String basePath = (qPos >= 0) ? path.substring(0, qPos) : path;
        String queryStr = (qPos >= 0) ? path.substring(qPos + 1) : "";
        String formParams;
        if (sendPtr != nullptr && sendLen > 0) {
            formParams.reserve(sendLen + 1);
            formParams.concat((const char*)sendPtr, sendLen);
        } else {
            formParams = bodyIn;
        }
        auto getParam = [&](const char* k, const String& fb = "") -> String {
            String v = extractFormParam(formParams, k, "\x01");
            if (v != "\x01") return v;
            return extractFormParam(queryStr, k, fb);
        };

        if (basePath == "/api/audio/stop") {
            if (audioManager.isAdhanPlaying()) {
                respBody = "{\"ok\":false,\"error\":\"adhan_playing\"}";
                httpCode = 400;
            } else {
                AudioMessage msg = {CMD_STOP, 0, 0, 0, 0, 0, 0};
                xQueueSend(audioQueue, &msg, 0);
                respBody = "{\"ok\":true}";
                httpCode = 200;
            }
            handledDirectly = true;
        } else if (basePath == "/api/audio/pause") {
            if (audioManager.isAdhanPlaying()) {
                respBody = "{\"ok\":false,\"error\":\"adhan_playing\"}";
                httpCode = 400;
            } else {
                AudioMessage msg = {CMD_PAUSE, 0, 0, 0, 0, 0, 0};
                xQueueSend(audioQueue, &msg, 0);
                respBody = "{\"ok\":true}";
                httpCode = 200;
            }
            handledDirectly = true;
        } else if (basePath == "/api/audio/resume") {
            AudioMessage msg = {CMD_RESUME, 0, 0, 0, 0, 0, 0};
            xQueueSend(audioQueue, &msg, 0);
            respBody = "{\"ok\":true}";
            httpCode = 200;
            handledDirectly = true;
        } else if (basePath == "/api/audio/volume") {
            if (audioManager.isAdhanPlaying()) {
                respBody = "{\"ok\":false,\"error\":\"adhan_playing\"}";
                httpCode = 400;
            } else {
                int vol = getParam("volume", "15").toInt();
                if (vol < 0) vol = 0;
                if (vol > 30) vol = 30;
                AudioMessage msg = {CMD_SET_VOLUME, vol, 0, 0, 0, 0, 0};
                xQueueSend(audioQueue, &msg, 0);
                respBody = "{\"ok\":true}";
                httpCode = 200;
            }
            handledDirectly = true;
        } else if (basePath == "/api/audio/seek") {
            int seconds = getParam("seconds", "0").toInt();
            if (seconds < 0) seconds = 0;
            AudioMessage msg = {CMD_SEEK, seconds, 0, 0, 0, 0, 0};
            xQueueSend(audioQueue, &msg, 0);
            respBody = "{\"ok\":true}";
            httpCode = 200;
            handledDirectly = true;
        } else if (basePath == "/api/audio/play") {
            if (audioManager.isAdhanPlaying()) {
                respBody = "{\"ok\":false,\"error\":\"adhan_playing\"}";
                httpCode = 400;
            } else {
                String file = getParam("file", "");
                file.trim();
                if (file.length() == 0) {
                    respBody = "{\"ok\":false,\"error\":\"missing file\"}";
                    httpCode = 400;
                } else {
                    String name = getParam("name", "");
                    bool isUrl = file.startsWith("http://") || file.startsWith("https://");
                    audioManager.setAudioDescription((isUrl ? "بث مباشر: " : "تشغيل يدوي: ") + (name.length() > 0 ? name : file));
                    uint32_t loopDur = (uint32_t)getParam("loopDuration", "0").toInt();
                    int prio = getParam("priority", "0").toInt();
                    uint8_t vol = (uint8_t)getParam("volume", "0").toInt();
                    sendPlayCommand(file.c_str(), prio, 0, vol, loopDur);
                    respBody = "{\"ok\":true}";
                    httpCode = 200;
                }
            }
            handledDirectly = true;
        } else if (basePath == "/api/gpio/toggle") {
            uint8_t pin = (uint8_t)getParam("pin", "0").toInt();
            String mode = getParam("mode", "");
            int dur = getParam("duration", "0").toInt();
            String stateParam = getParam("state", "");
            bool newState = false;
            bool ok = false;
            if (stateParam.length() > 0) {
                stateParam.toLowerCase();
                newState = (stateParam == "1" || stateParam == "true" || stateParam == "on");
                ok = setGpioOutputPin(pin, newState, mode.length() > 0 ? mode : "continuous", dur);
            } else {
                ok = toggleGpioOutputPin(pin, &newState, mode, dur);
            }
            if (ok) {
                respBody = String("{\"ok\":true,\"pin\":") + String(pin) + ",\"state\":" + (newState ? "true" : "false") + "}";
                httpCode = 200;
            } else {
                respBody = "{\"ok\":false,\"error\":\"invalid_pin\"}";
                httpCode = 400;
            }
            handledDirectly = true;
        }
    }

    if (!handledDirectly) {
        if (ESP.getFreeHeap() < 16000) {
            publishResponse(reqId, "http", false, "\"status\":503,\"error\":\"low_heap\"");
            return;
        }

        const char* headerKeys[] = {"Content-Type"};

        // Try 127.0.0.1 loopback first, fallback to WiFi.localIP() if needed
        for (int attempt = 0; attempt < 2; attempt++) {
            feedSystemWatchdog();
            String hostAddr = (attempt == 0) ? String("127.0.0.1") : EthernetManager::getActiveIP();
            if (hostAddr.isEmpty() || hostAddr == "0.0.0.0") continue;

            WiFiClient localClient;
            localClient.setTimeout(3);
            HTTPClient http;
            http.setReuse(false);
            http.setConnectTimeout(2000);
            http.setTimeout(3500);
            if (!http.begin(localClient, String("http://") + hostAddr + path)) {
                continue;
            }
            http.collectHeaders(headerKeys, 1);
            http.addHeader("X-Session-Token", getCloudInternalToken());
            http.addHeader("Connection", "close");

            if (method == "GET") {
                httpCode = http.GET();
            } else if (method == "POST") {
                http.addHeader("Content-Type", ct);
                if (sendPtr != nullptr && sendLen > 0) {
                    httpCode = http.POST((uint8_t*)sendPtr, sendLen);
                } else {
                    httpCode = http.POST("");
                }
            } else {
                if (sendPtr != nullptr && sendLen > 0) {
                    http.addHeader("Content-Type", ct);
                    httpCode = http.sendRequest(method.c_str(), (uint8_t*)sendPtr, sendLen);
                } else {
                    httpCode = http.sendRequest(method.c_str());
                }
            }

            if (httpCode > 0) {
                if (http.hasHeader("Content-Type")) {
                    respCt = http.header("Content-Type");
                    respCt.replace("\"", "");
                }
                int contentLen = http.getSize();
                if (contentLen > (int)MAX_HTTP_RESP_BYTES) {
                    http.end();
                    publishResponse(reqId, "http", false, "\"status\":413,\"error\":\"response_too_large\"");
                    return;
                }
                WiFiClient* stream = http.getStreamPtr();
                if (stream != nullptr) {
                    if (contentLen > 0) respBody.reserve((size_t)contentLen + 1);
                    uint8_t buf[512];
                    unsigned long readStart = millis();
                    while ((http.connected() || stream->available() > 0) && (contentLen > 0 || contentLen == -1)) {
                        feedSystemWatchdog();
                        size_t avail = stream->available();
                        if (avail > 0) {
                            size_t toRead = avail < sizeof(buf) ? avail : sizeof(buf);
                            if (respBody.length() + toRead > MAX_HTTP_RESP_BYTES) {
                                toRead = MAX_HTTP_RESP_BYTES - respBody.length();
                            }
                            if (toRead == 0) break;
                            int n = stream->readBytes(buf, toRead);
                            if (n > 0) {
                                respBody.concat((const char*)buf, (size_t)n);
                                if (contentLen > 0) contentLen -= n;
                            }
                            readStart = millis();
                        } else {
                            if (!http.connected()) break;
                            if (millis() - readStart > 3000) break;
                            vTaskDelay(pdMS_TO_TICKS(2));
                        }
                    }
                }
                http.end();
                break;
            }
            http.end();
        }
    }

    if (httpCode <= 0) {
        publishResponse(reqId, "http", false, "\"status\":502,\"error\":\"loopback_err_" + String(httpCode) + "\"");
        return;
    }

    if ((method == "POST" || method == "DELETE") && httpCode == 200 && !path.startsWith("/api/time/sync_browser")) {
        _stateDirty = true;
    }

    // Stream response back in Base64 chunks (safe for Arabic UTF-8, JSON, CSV, and low RAM)
    size_t totalBytes = respBody.length();
    size_t totalChunks = (totalBytes == 0) ? 1 : ((totalBytes + HTTP_CHUNK_RAW_BYTES - 1) / HTTP_CHUNK_RAW_BYTES);
    std::vector<unsigned char> b64Buf((HTTP_CHUNK_RAW_BYTES * 4) / 3 + 16);

    for (size_t seq = 0; seq < totalChunks; seq++) {
        size_t offset = seq * HTTP_CHUNK_RAW_BYTES;
        size_t chunkLen = (offset < totalBytes) ? min(HTTP_CHUNK_RAW_BYTES, totalBytes - offset) : 0;
        size_t outLen = 0;
        if (chunkLen > 0) {
            mbedtls_base64_encode(
                b64Buf.data(),
                b64Buf.size(),
                &outLen,
                (const unsigned char*)(respBody.c_str() + offset),
                chunkLen
            );
        }
        b64Buf[outLen] = '\0';

        String extra;
        extra.reserve(outLen + 96);
        extra = "\"status\":" + String(httpCode)
              + ",\"ct\":\"" + respCt + "\""
              + ",\"seq\":" + String((unsigned long)seq)
              + ",\"total\":" + String((unsigned long)totalChunks)
              + ",\"b64\":\"" + String((const char*)b64Buf.data()) + "\"";
        publishResponse(reqId, "http", true, extra);

        if (totalChunks > 1 && seq + 1 < totalChunks) {
            vTaskDelay(pdMS_TO_TICKS(15));
        }
    }
}

void CloudMqttManager::handleCommand(const String& payload) {
    size_t docCap = payload.length() + 1024;
    if (docCap < 1536) docCap = 1536;
    if (docCap > 24576) docCap = 24576;
    DynamicJsonDocument doc(docCap);
    DeserializationError err = deserializeJson(doc, payload);
    if (err != DeserializationError::Ok) return;

    String reqId = doc["id"] | "";
    String action = doc["action"] | "";
    String pass = doc["pass"] | "";

    // Sanitize reqId / action for safe JSON embedding
    reqId.replace("\"", "");
    action.replace("\"", "");

    // Verify device password (matches Web UI / Flutter app auth)
    Preferences authPrefs;
    authPrefs.begin("auth", true);
    String savedPass = authPrefs.getString("password", "admin");
    authPrefs.end();

    if (pass != savedPass) {
        LOG_W("CLOUD", "Rejected unauthorized cloud command '%s'", action.c_str());
        publishResponse(reqId, action, false, "\"error\":\"invalid_password\"");
        return;
    }

    if (action == "http") {
        String method = doc["method"] | "GET";
        String path = doc["path"] | "";
        String ct = doc["ct"] | "";
        String body = doc["body"] | "";
        String bodyB64 = doc["b64"] | "";
        handleHttpProxy(reqId, method, path, ct, body, bodyB64);
        return;
    }

    if (action == "auth") {
        publishResponse(reqId, action, true, "\"state\":" + buildStateJson());
        return;
    }

    if (action == "refresh" || action == "status") {
        String st = buildStateJson();
        publishState();
        publishResponse(reqId, action, true, "\"state\":" + st);
        return;
    }

    if (action == "audio_stop") {
        if (audioManager.isAdhanPlaying()) {
            publishResponse(reqId, action, false, "\"error\":\"adhan_playing\"");
            return;
        }
        AudioMessage msg = {CMD_STOP, 0, 0, 0, 0, 0, 0};
        xQueueSend(audioQueue, &msg, 0);
        _stateDirty = true;
        publishResponse(reqId, action, true);
        return;
    }

    if (action == "audio_pause") {
        if (audioManager.isAdhanPlaying()) {
            publishResponse(reqId, action, false, "\"error\":\"adhan_playing\"");
            return;
        }
        AudioMessage msg = {CMD_PAUSE, 0, 0, 0, 0, 0, 0};
        xQueueSend(audioQueue, &msg, 0);
        _stateDirty = true;
        publishResponse(reqId, action, true);
        return;
    }

    if (action == "audio_resume") {
        AudioMessage msg = {CMD_RESUME, 0, 0, 0, 0, 0, 0};
        xQueueSend(audioQueue, &msg, 0);
        _stateDirty = true;
        publishResponse(reqId, action, true);
        return;
    }

    if (action == "audio_seek") {
        if (audioManager.isAdhanPlaying()) {
            publishResponse(reqId, action, false, "\"error\":\"adhan_playing\"");
            return;
        }
        int pos = doc["pos"] | 0;
        if (pos < 0) pos = 0;
        AudioMessage msg = {CMD_SEEK, pos, 0, 0, 0, 0, 0};
        xQueueSend(audioQueue, &msg, 0);
        publishResponse(reqId, action, true);
        return;
    }

    if (action == "audio_volume") {
        if (audioManager.isAdhanPlaying()) {
            publishResponse(reqId, action, false, "\"error\":\"adhan_playing\"");
            return;
        }
        int vol = doc["volume"] | 15;
        if (vol < 0) vol = 0;
        if (vol > 30) vol = 30;
        AudioMessage msg = {CMD_SET_VOLUME, vol, 0, 0, 0, 0, 0};
        xQueueSend(audioQueue, &msg, 0);
        _stateDirty = true;
        publishResponse(reqId, action, true, "\"volume\":" + String(vol));
        return;
    }

    if (action == "audio_play") {
        if (audioManager.isAdhanPlaying()) {
            publishResponse(reqId, action, false, "\"error\":\"adhan_playing\"");
            return;
        }
        String file = doc["file"] | "";
        String desc = doc["desc"] | "";
        int vol = doc["volume"] | 0;
        if (file.isEmpty()) {
            publishResponse(reqId, action, false, "\"error\":\"missing_file\"");
            return;
        }
        if (vol < 0) vol = 0;
        if (vol > 30) vol = 30;
        if (desc.length() > 0) {
            audioManager.setAudioDescription(desc);
        } else if (file.startsWith("http://") || file.startsWith("https://")) {
            audioManager.setAudioDescription("بث مباشر (عن بعد)");
        } else {
            audioManager.setAudioDescription(file);
        }
        sendPlayCommand(file.c_str(), 0, 0, (uint8_t)vol, 0, 0);
        _stateDirty = true;
        publishResponse(reqId, action, true);
        return;
    }

    if (action == "gpio_toggle") {
        uint8_t pin = (uint8_t)(doc["pin"] | 0);
        String mode = doc["mode"] | "";
        bool newState = false;
        bool ok = false;
        if (doc.containsKey("state")) {
            newState = doc["state"].as<bool>();
            ok = setGpioOutputPin(pin, newState, mode.isEmpty() ? "continuous" : mode, 0);
        } else {
            ok = toggleGpioOutputPin(pin, &newState, mode, 0);
        }
        _stateDirty = true;
        publishResponse(reqId, action, ok, "\"pin\":" + String(pin) + ",\"state\":" + (newState ? "true" : "false"));
        return;
    }

    if (action == "gpio_input_trigger") {
        uint8_t pin = (uint8_t)(doc["pin"] | 0);
        bool active = false;
        String summary = "";
        bool ok = triggerGpioInputPin(pin, &active, &summary);
        _stateDirty = true;
        publishResponse(reqId, action, ok, "\"pin\":" + String(pin) + ",\"active\":" + (active ? "true" : "false"));
        return;
    }

    if (action == "eid_mode") {
        bool en = doc["enabled"] | false;
        setEidMode(en);
        _stateDirty = true;
        publishResponse(reqId, action, true, "\"eidMode\":" + String(isEidMode() ? "true" : "false"));
        return;
    }

    if (action == "eid_takbeer") {
        if (audioManager.isAdhanPlaying()) {
            publishResponse(reqId, action, false, "\"error\":\"adhan_playing\"");
            return;
        }
        String tf = getResolvedEidTakbeerFile();
        if (tf.isEmpty()) {
            publishResponse(reqId, action, false, "\"error\":\"no_takbeer_file\"");
            return;
        }
        audioManager.setAudioDescription("تكبيرات العيد (عن بعد)");
        sendPlayCommand(tf.c_str(), 1, 0, 27, 0, 0);
        _stateDirty = true;
        publishResponse(reqId, action, true);
        return;
    }

    if (action == "get_logs") {
        int limit = doc["limit"] | 25;
        String level = doc["level"] | "";
        String logsJson = buildLogsJson(limit, level);
        publishResponse(reqId, action, true, "\"logs\":" + logsJson);
        return;
    }

    if (action == "get_files") {
        if (audioManager.getState() != AUDIO_IDLE) {
            publishResponse(reqId, action, false, "\"error\":\"audio_playing\"");
            return;
        }
        String filesJson = buildFilesJson();
        publishResponse(reqId, action, true, "\"files\":" + filesJson);
        return;
    }

    if (action == "get_radios") {
        String radiosJson = buildRadiosJson();
        publishResponse(reqId, action, true, "\"radios\":" + radiosJson);
        return;
    }

    if (action == "get_scheduler") {
        publishResponse(reqId, action, true, "\"alerts\":" + scheduler.getAlertsJson());
        return;
    }

    if (action == "scheduler_toggle") {
        int idx = doc["index"] | -1;
        bool en = doc["enabled"] | true;
        if (idx >= 0) {
            scheduler.setAlertEnabled(idx, en);
            publishResponse(reqId, action, true);
        } else {
            publishResponse(reqId, action, false, "\"error\":\"invalid_index\"");
        }
        return;
    }

    if (action == "presence_test") {
        if (audioManager.isAdhanPlaying()) {
            publishResponse(reqId, action, false, "\"error\":\"adhan_playing\"");
            return;
        }
        String file = doc["file"] | "";
        uint8_t vol = (uint8_t)(doc["volume"] | 0);
        testPlayWelcome(file.length() > 0 ? file.c_str() : nullptr, vol);
        _stateDirty = true;
        publishResponse(reqId, action, true);
        return;
    }

    if (action == "reboot") {
        LOG_SYS("CLOUD", "Remote reboot requested via Cloud MQTT");
        publishResponse(reqId, action, true);
        xTaskCreate([](void*) {
            vTaskDelay(pdMS_TO_TICKS(1500));
            ESP.restart();
            vTaskDelete(NULL);
        }, "cloud_reboot", 2048, NULL, 1, NULL);
        return;
    }

    publishResponse(reqId, action, false, "\"error\":\"unknown_action\"");
}

String CloudMqttManager::getStatusJson() {
    DynamicJsonDocument doc(768);
    doc["enabled"] = _enabled;
    doc["connected"] = _connected;
    doc["host"] = _host;
    doc["port"] = _port;
    doc["wsPort"] = _wsPort;
    doc["user"] = _user;
    doc["hasPass"] = (_pass.length() > 0);
    doc["deviceId"] = _deviceId;
    doc["useTls"] = _useTls;
    doc["status"] = _lastStatus;
    doc["error"] = _lastError;
    doc["topicPrefix"] = "vivosmart/" + _deviceId;
    String out;
    serializeJson(doc, out);
    return out;
}
