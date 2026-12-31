#include "SystemTask.h"
#include "AudioTask.h"
#include "PrayerTimesEngine.h"
#include "Scheduler.h"
#include "GPIOManager.h"
#include "EidMode.h"
#include "MaghribManager.h"
#include "EthernetManager.h"
#include "VivoWebServer.h"
#include "LEDManager.h"
#include "CSVManager.h"
#include "SDManager.h"
#include "DDNSManager.h"
#include "EventLogger.h"
#include "PresenceManager.h"
#include "CloudMqttManager.h"
#include <WiFi.h>
#include <WiFiUdp.h>
#include <esp_wifi.h>
#include <lwip/etharp.h>
#include <lwip/tcpip.h>
#include <lwip/netif.h>
#include <esp_netif.h>
#include <lwip/dns.h>
#include <lwip/ip_addr.h>
#include <time.h>
#include <Preferences.h>
#include <math.h>
#include <freertos/semphr.h>
#include <HTTPClient.h>
#include <esp_task_wdt.h>
#include <esp_system.h>
#include <WiFiClient.h>
#include <DNSServer.h>

extern Preferences prefs;
extern QueueHandle_t audioQueue;
extern char fileBuffer[256];

static const char* defaultSSID = "HONOR X9d";
static const char* defaultPass = "123456789";
static const char* setupApName = "VivoSmart-Setup";
static DNSServer dnsServer;
static const unsigned long reconnectIntervalMs = 15000;
static const unsigned long apEnableDelayMs = 60000;
static const unsigned long apDisableStableMs = 5000;
IPAddress staticIP(192,168,1,100), gateway(192,168,1,1), subnet(255,255,255,0), dns(8,8,8,8);

PrayerTimesResult todayPrayer;
static SemaphoreHandle_t prayerDataMutex = NULL;
static void lockPrayerData() {
    if (prayerDataMutex == NULL) prayerDataMutex = xSemaphoreCreateRecursiveMutex();
    xSemaphoreTakeRecursive(prayerDataMutex, portMAX_DELAY);
}
static void unlockPrayerData() {
    if (prayerDataMutex != NULL) xSemaphoreGiveRecursive(prayerDataMutex);
}
PrayerTimesResult getTodayPrayerSafe() {
    lockPrayerData();
    PrayerTimesResult res = todayPrayer;
    unlockPrayerData();
    return res;
}
void setTodayPrayerSafe(const PrayerTimesResult& p) {
    lockPrayerData();
    todayPrayer = p;
    unlockPrayerData();
}
time_t lastPrayerCalc = 0;
static time_t lastCalendarLoad = 0;
static time_t loadManualTimeStatus = 0;
static time_t lastCSVLoad = 0;
bool adhanPlayed[5] = {false};
bool iqamaPlayed[5] = {false};
bool fridayAdhan1Played = false;
bool fridayAdhan2Played = false;
unsigned long fridayAdhan1StartTime = 0;
unsigned long adhanStartTime = 0;
String todayHijri;
IqamaConfig currentIqamaConfig;
FridayAdhanConfig currentFridayAdhanConfig = {true, 20, 0, true};
String currentAudioDescription = "";
static bool setupApActive = false;
static bool lastWifiConnected = false;
static unsigned long wifiDisconnectedAt = 0;
static unsigned long wifiConnectedAt = 0;
static unsigned long lastReconnectAttempt = 0;
static bool startupAlertQueued = false;
static unsigned long systemReadyAtMs = 0;
static const unsigned long startupAlertDelayMs = 3000;
static const unsigned long onlinePrayerStartupDelayMs = 20000;

void forcePrayerRecalc() {
    lockPrayerData();
    lastPrayerCalc = 0;
    lastCalendarLoad = 0;
    lastCSVLoad = 0;
    todayPrayer.valid = false;
    unlockPrayerData();
    resetEidTakbeerWindow();
}

static bool isApModeActive() {
    wifi_mode_t mode = WiFi.getMode();
    return mode == WIFI_AP || mode == WIFI_AP_STA;
}

static unsigned long apReconnectTryStartedAt = 0;
static bool apStaTryActive = false;

static void startSetupAp() {
    if (!setupApActive) {
        // Stop background STA auto-reconnect loop so the shared 2.4GHz radio stays on the SoftAP channel
        WiFi.setAutoReconnect(false);
        WiFi.disconnect(false);
        vTaskDelay(pdMS_TO_TICKS(50));

        if (!isApModeActive()) WiFi.mode(WIFI_AP_STA);

        Preferences prefsAp;
        prefsAp.begin("setup_ap", true);
        String apSsid = prefsAp.getString("ssid", setupApName);
        String apPass = prefsAp.getString("pass", "");
        prefsAp.end();

        IPAddress apIP(192, 168, 4, 1);
        IPAddress netMsk(255, 255, 255, 0);

        if (apPass.length() >= 8) {
            WiFi.softAP(apSsid.c_str(), apPass.c_str(), 1, 0, 4);
        } else {
            WiFi.softAP(apSsid.c_str(), NULL, 1, 0, 4);
        }
        vTaskDelay(pdMS_TO_TICKS(100));
        WiFi.softAPConfig(apIP, apIP, netMsk);

        dnsServer.setErrorReplyCode(DNSReplyCode::NoError);
        dnsServer.start(53, "*", apIP);
        setupApActive = true;
        apStaTryActive = false;
        lastReconnectAttempt = millis();
        LOG_WF("WIFI", "Setup AP active: %s (IP: 192.168.4.1, Captive Portal started)", apSsid.c_str());
        Serial.printf("[WiFi] Setup AP started: %s (192.168.4.1, DNS active)\n", apSsid.c_str());
    }
}

static void stopSetupAp() {
    if (setupApActive) {
        dnsServer.stop();
        if (isApModeActive()) {
            WiFi.softAPdisconnect(true);
            WiFi.mode(WIFI_STA);
        }
        WiFi.setAutoReconnect(true);
        setupApActive = false;
        apStaTryActive = false;
        LOG_WF("WIFI", "Setup AP stopped");
        Serial.println("[WiFi] Setup AP stopped");
    }
}

void stopSetupApIfRunning() {
    stopSetupAp();
}

// ---------- WiFi ----------
static void configureIPv6DnsBackup() {
    ip_addr_t dns6;
    if (ipaddr_aton("2001:4860:4860::8888", &dns6)) {
        dns_setserver(1, &dns6);
    }
}

static volatile bool pendingNtpSyncFromEvent = false;

void feedSystemWatchdog() {
    if (esp_task_wdt_status(NULL) == ESP_OK) {
        esp_task_wdt_reset();
    }
}

static BootDiagStats s_bootDiag = {0, 0, 0, 0, 0, 0};
static bool s_bootDiagRecorded = false;
static bool s_bootDiagLoggedToSd = false;

static void recordBootDiagInNVS() {
    if (s_bootDiagRecorded) return;
    s_bootDiagRecorded = true;
    esp_reset_reason_t r = esp_reset_reason();
    Preferences prefs;
    if (prefs.begin("boot_diag", false)) {
        s_bootDiag.totalBoots     = prefs.getULong("total", 0) + 1;
        s_bootDiag.wdtResets      = prefs.getULong("wdt", 0);
        s_bootDiag.panicResets    = prefs.getULong("panic", 0);
        s_bootDiag.brownoutResets = prefs.getULong("brownout", 0);
        s_bootDiag.poweronResets  = prefs.getULong("pwr", 0);
        s_bootDiag.swResets       = prefs.getULong("sw", 0);

        if (r == ESP_RST_TASK_WDT || r == ESP_RST_INT_WDT || r == ESP_RST_WDT) {
            s_bootDiag.wdtResets++;
        } else if (r == ESP_RST_PANIC) {
            s_bootDiag.panicResets++;
        } else if (r == ESP_RST_BROWNOUT) {
            s_bootDiag.brownoutResets++;
        } else if (r == ESP_RST_POWERON || r == ESP_RST_EXT) {
            s_bootDiag.poweronResets++;
        } else if (r == ESP_RST_SW) {
            s_bootDiag.swResets++;
        }

        prefs.putULong("total", s_bootDiag.totalBoots);
        prefs.putULong("wdt", s_bootDiag.wdtResets);
        prefs.putULong("panic", s_bootDiag.panicResets);
        prefs.putULong("brownout", s_bootDiag.brownoutResets);
        prefs.putULong("pwr", s_bootDiag.poweronResets);
        prefs.putULong("sw", s_bootDiag.swResets);
        prefs.putInt("lastR", (int)r);
        prefs.end();
    }
}

BootDiagStats getBootDiagStats() {
    return s_bootDiag;
}

const char* getBootResetReasonStr() {
    switch (esp_reset_reason()) {
        case ESP_RST_POWERON:   return "POWERON";
        case ESP_RST_EXT:       return "EXTERNAL_RESET";
        case ESP_RST_SW:        return "SOFTWARE_RESET";
        case ESP_RST_PANIC:     return "PANIC_EXCEPTION";
        case ESP_RST_INT_WDT:   return "INTERRUPT_WATCHDOG";
        case ESP_RST_TASK_WDT:  return "TASK_WATCHDOG";
        case ESP_RST_WDT:       return "OTHER_WATCHDOG";
        case ESP_RST_DEEPSLEEP: return "DEEP_SLEEP_WAKE";
        case ESP_RST_BROWNOUT:  return "BROWNOUT_POWER_DROP";
        case ESP_RST_SDIO:      return "SDIO_RESET";
        default:                return "UNKNOWN";
    }
}

void setupWiFi() {
    static bool wifiEventsRegistered = false;
    if (!wifiEventsRegistered) {
        wifiEventsRegistered = true;
        WiFi.onEvent([](WiFiEvent_t event, WiFiEventInfo_t info) {
            if (event == ARDUINO_EVENT_WIFI_STA_CONNECTED || event == ARDUINO_EVENT_WIFI_STA_GOT_IP) {
                WiFi.enableIpV6();
            } else if (event == ARDUINO_EVENT_WIFI_STA_GOT_IP6) {
                configureIPv6DnsBackup();
                // NEVER call blocking syncTimeFromNTP()/LOG_WF() inside sys_evt callback (small 3KB stack!).
                // Defer to SystemTask via lightweight flag.
                if (!isSystemTimeValid()) {
                    pendingNtpSyncFromEvent = true;
                }
            }
        });
    }
    WiFi.mode(WIFI_STA);
    // Probe and start integrated W5500 wired Ethernet (SPI3) if present on Rev 6.0 PCB
    bool ethPresent = ethernetManager.begin();
    Preferences prefs;
    prefs.begin("network", true);
    bool useStatic = prefs.getBool("dhcp", false) == false;
    if (useStatic) {
        staticIP.fromString(prefs.getString("ip", "192.168.1.100"));
        gateway.fromString(prefs.getString("gw", "192.168.1.1"));
        subnet.fromString(prefs.getString("mask", "255.255.255.0"));
        dns.fromString(prefs.getString("dns", "8.8.8.8"));
        WiFi.config(staticIP, gateway, subnet, dns, gateway);
        LOG_WF("WIFI", "Configured static IP: %s", staticIP.toString().c_str());
    } else {
        LOG_WF("WIFI", "Configured DHCP IP");
    }
    String ssid = prefs.getString("ssid", defaultSSID);
    String pass = prefs.getString("pass", defaultPass);
    prefs.end();

    setLedState(LED_WIFI_CONNECTING);
    LOG_WF("WIFI", "Connecting to SSID: %s", ssid.c_str());
    WiFi.setSleep(false);
    esp_wifi_set_ps(WIFI_PS_NONE);
    WiFi.begin(ssid.c_str(), pass.c_str());
    WiFi.enableIpV6();
    int tries = 0;
    while (WiFi.status() != WL_CONNECTED && !ethernetManager.isConnected() && tries < 30) {
        feedSystemWatchdog();
        ethernetManager.loop();
        vTaskDelay(500 / portTICK_PERIOD_MS);
        tries++;
    }
    ethernetManager.loop();
    if (ethernetManager.isConnected()) {
        setLedState(LED_WIFI_OK);
        LOG_SYS("NET", "Wired Ethernet online at boot (IP: %s). Wi-Fi remains active for Auto-Failover.",
                ethernetManager.ipString().c_str());
        if (WiFi.status() == WL_CONNECTED) {
            lastWifiConnected = true;
            wifiConnectedAt = millis();
        }
    } else if (WiFi.status() == WL_CONNECTED) {
        WiFi.setSleep(false);
        esp_wifi_set_ps(WIFI_PS_NONE);
        WiFi.enableIpV6();
        configureIPv6DnsBackup();
        setLedState(LED_WIFI_OK);
        lastWifiConnected = true;
        wifiConnectedAt = millis();
        LOG_WF("WIFI", "Connected to WiFi successfully. IP: %s", WiFi.localIP().toString().c_str());
    } else if (ethPresent && ethernetManager.isLinkUp()) {
        // Cable is physically plugged in and DHCP is still negotiating — wait briefly before starting AP
        for (int ew = 0; ew < 10 && !ethernetManager.isConnected(); ew++) {
            ethernetManager.loop();
            vTaskDelay(300 / portTICK_PERIOD_MS);
        }
        if (ethernetManager.isConnected()) {
            setLedState(LED_WIFI_OK);
        } else {
            setLedState(LED_ERROR);
            LOG_W("WIFI", "Failed to connect to SSID: %s, starting Setup AP", ssid.c_str());
            startSetupAp();
            wifiDisconnectedAt = millis();
        }
    } else {
        setLedState(LED_ERROR);
        LOG_W("WIFI", "Failed to connect to SSID: %s, starting Setup AP", ssid.c_str());
        startSetupAp();
        wifiDisconnectedAt = millis();
    }
}

void maintainWiFi() {
    ethernetManager.loop();
    bool ethUp = ethernetManager.isConnected();
    bool connected = WiFi.status() == WL_CONNECTED;
    unsigned long nowMs = millis();
    static unsigned long lastHardReconnect = 0;
    static unsigned long lastTimeSave = 0;

    if (setupApActive) {
        dnsServer.processNextRequest();
    }

    if (ethUp) {
        if (setupApActive && WiFi.softAPgetStationNum() == 0) {
            stopSetupAp();
        }
        static unsigned long lastEthNtpCheck = 0;
        if (!isSystemTimeValid()) {
            if (nowMs - lastEthNtpCheck >= 15000 || lastEthNtpCheck == 0) {
                lastEthNtpCheck = nowMs;
                syncTimeFromNTP();
            }
        } else {
            if (nowMs - lastEthNtpCheck >= 43200000) {
                lastEthNtpCheck = nowMs;
                syncTimeFromNTP();
            }
            if (nowMs - lastTimeSave >= 300000 || lastTimeSave == 0) {
                lastTimeSave = nowMs;
                saveTimeBackupToNVS();
            }
        }
        // Keep Wi-Fi state tracked quietly in background for failover without triggering AP
        lastWifiConnected = connected;
        return;
    }

    if (connected) {
        if (!lastWifiConnected) {
            lastWifiConnected = true;
            wifiConnectedAt = nowMs;
            lastHardReconnect = 0;
            apStaTryActive = false;
            WiFi.setAutoReconnect(true);
            WiFi.setSleep(false);
            esp_wifi_set_ps(WIFI_PS_NONE);
            WiFi.enableIpV6();
            configureIPv6DnsBackup();
            setLedState(LED_WIFI_OK);
            LOG_WF("WIFI", "WiFi reconnected. IP: %s", WiFi.localIP().toString().c_str());
            syncTimeFromNTP();
        }

        // Gateway keepalive + Zombie-WiFi self-healing watchdog (every 90s when audio is idle)
        static unsigned long lastGwKeepaliveMs = 0;
        static uint8_t gwFailStreak = 0;
        if (nowMs - wifiConnectedAt >= 30000 && (lastGwKeepaliveMs == 0 || nowMs - lastGwKeepaliveMs >= 90000)) {
            if (audioManager.getState() == AUDIO_IDLE && !setupApActive) {
                lastGwKeepaliveMs = nowMs;
                // If Cloud MQTT is connected, or web/app communicated recently, or NetScan is active, gateway is healthy!
                if (cloudMqttManager.isConnected() ||
                    (g_lastWebActivityMs > 0 && (nowMs - g_lastWebActivityMs) < 90000UL) ||
                    isNetworkScanRunning()) {
                    gwFailStreak = 0;
                } else {
                    IPAddress gw = WiFi.gatewayIP();
                    if (gw != IPAddress(0,0,0,0)) {
                        ip4_addr_t gw4;
                        gw4.addr = (uint32_t)gw;
                        // Send direct lwIP ARP request (far more reliable than UDP port 9 discard!)
#ifdef LOCK_TCPIP_CORE
                        LOCK_TCPIP_CORE();
#endif
                        if (netif_default != nullptr) {
                            etharp_request(netif_default, &gw4);
                        }
#ifdef LOCK_TCPIP_CORE
                        UNLOCK_TCPIP_CORE();
#endif
                        vTaskDelay(pdMS_TO_TICKS(350));

                        bool gwReachable = false;
#ifdef LOCK_TCPIP_CORE
                        LOCK_TCPIP_CORE();
#endif
                        if (netif_default != nullptr) {
                            struct eth_addr *eth_ret = nullptr;
                            const ip4_addr_t *ip_ret = nullptr;
                            gwReachable = (etharp_find_addr(netif_default, &gw4, &eth_ret, &ip_ret) >= 0 && eth_ret != nullptr);
                        }
#ifdef LOCK_TCPIP_CORE
                        UNLOCK_TCPIP_CORE();
#endif
                        if (gwReachable) {
                            gwFailStreak = 0;
                        } else {
                            gwFailStreak++;
                            LOG_W("WIFI", "Gateway %s unreachable in ARP check (%u/5)", gw.toString().c_str(), gwFailStreak);
                            if (gwFailStreak >= 5) {
                                gwFailStreak = 0;
                                LOG_W("WIFI", "Zombie WiFi detected (gateway unreachable). Forcing clean WiFi reconnect...");
                                WiFi.disconnect(false);
                                vTaskDelay(pdMS_TO_TICKS(250));
                                WiFi.setSleep(false);
                                esp_wifi_set_ps(WIFI_PS_NONE);
                                WiFi.reconnect();
                                lastWifiConnected = false;
                                wifiDisconnectedAt = millis();
                                lastReconnectAttempt = millis();
                                return;
                            }
                        }
                    }
                }
            }
        }

        if (setupApActive && nowMs - wifiConnectedAt >= apDisableStableMs) {
            // Only stop Setup AP if no client is actively connected to it
            if (WiFi.softAPgetStationNum() == 0) {
                LOG_WF("WIFI", "WiFi connection stable and no client on AP, stopping Setup AP");
                stopSetupAp();
            }
        }

        static unsigned long lastNtpCheck = 0;
        if (!isSystemTimeValid()) {
            if (nowMs - lastNtpCheck >= 15000 || lastNtpCheck == 0) {
                lastNtpCheck = nowMs;
                LOG_SYS("SYSTEM", "Clock invalid, synchronizing time (NTP / HTTP fallback)...");
                syncTimeFromNTP();
            }
        } else {
            if (nowMs - lastNtpCheck >= 43200000) { // 12 hours periodic refresh
                lastNtpCheck = nowMs;
                syncTimeFromNTP();
            }
            if (nowMs - lastTimeSave >= 300000 || lastTimeSave == 0) { // 5 minutes periodic NVS save
                lastTimeSave = nowMs;
                saveTimeBackupToNVS();
            }
        }
        return;
    }

    if (lastWifiConnected) {
        lastWifiConnected = false;
        wifiDisconnectedAt = nowMs;
        lastReconnectAttempt = nowMs;
        lastHardReconnect = 0;
        setLedState(LED_WIFI_CONNECTING);
        LOG_W("WIFI", "WiFi disconnected");
    }

    if (!setupApActive && nowMs - wifiDisconnectedAt >= apEnableDelayMs) {
        setLedState(LED_ERROR);
        LOG_W("WIFI", "WiFi disconnected, starting Setup AP");
        startSetupAp();
        return;
    }

    if (setupApActive) {
        bool clientOnAp = (WiFi.softAPgetStationNum() > 0);
        if (clientOnAp) {
            // A phone/laptop is connected to VivoSmart-Setup: abort any background STA scan immediately
            // so the shared 2.4GHz radio stays 100% locked on Channel 1 for DHCP and Web UI (192.168.4.1)
            if (apStaTryActive) {
                WiFi.setAutoReconnect(false);
                WiFi.disconnect(false);
                apStaTryActive = false;
            }
            lastReconnectAttempt = nowMs;
            return;
        }

        // No client connected to Setup AP: allow a 20s check every 40s to re-establish STA connection
        if (apStaTryActive) {
            if (WiFi.status() == WL_CONNECTED) {
                apStaTryActive = false;
                stopSetupAp();
            } else if (nowMs - apReconnectTryStartedAt >= 20000) {
                WiFi.setAutoReconnect(false);
                WiFi.disconnect(false);
                apStaTryActive = false;
                lastReconnectAttempt = nowMs;
            }
        } else if (nowMs - lastReconnectAttempt >= 40000) {
            lastReconnectAttempt = nowMs;
            apReconnectTryStartedAt = nowMs;
            apStaTryActive = true;

            Preferences prefs;
            prefs.begin("network", true);
            String ssid = prefs.getString("ssid", defaultSSID);
            String pass = prefs.getString("pass", defaultPass);
            prefs.end();

            LOG_WF("WIFI", "Checking if saved WiFi (%s) is available...", ssid.c_str());
            WiFi.begin(ssid.c_str(), pass.c_str());
        }
        return;
    }

    if (nowMs - lastReconnectAttempt >= reconnectIntervalMs) {
        lastReconnectAttempt = nowMs;
        if (WiFi.getMode() == WIFI_OFF) WiFi.mode(WIFI_STA);
        LOG_WF("WIFI", "Attempting WiFi reconnection...");
        WiFi.reconnect();
    }
}

static SemaphoreHandle_t nvsTzMutex = NULL;
static void lockNvsTz() {
    if (nvsTzMutex == NULL) nvsTzMutex = xSemaphoreCreateRecursiveMutex();
    xSemaphoreTakeRecursive(nvsTzMutex, portMAX_DELAY);
}
static void unlockNvsTz() {
    if (nvsTzMutex != NULL) xSemaphoreGiveRecursive(nvsTzMutex);
}

void applyConfiguredTimezone() {
    lockNvsTz();
    Preferences prefs;
    prefs.begin("prayer_cfg", true);
    String country = prefs.getString("country", "Egypt");
    bool egyptDst = prefs.getBool("egyptDst", true);
    prefs.end();

    char tzBuf[64];
    if ((country == "Egypt" || country == "مصر") && egyptDst) {
        strncpy(tzBuf, "EET-2EEST,M4.5.5/0,M10.5.4/24", sizeof(tzBuf));
    } else {
        int tzOffset = currentPrayerConfig.timezone;
        snprintf(tzBuf, sizeof(tzBuf), "UTC%+d", -tzOffset);
    }
    setenv("TZ", tzBuf, 1);
    tzset();
    unlockNvsTz();
    Serial.printf("[Time] Timezone applied: country=%s, egyptDst=%d, TZ=%s\n", country.c_str(), egyptDst, tzBuf);
    LOG_SYS("SYSTEM", "Timezone applied: country=%s, egyptDst=%d, TZ=%s", country.c_str(), egyptDst, tzBuf);
}

bool isSystemTimeValid() {
    time_t now = time(nullptr);
    struct tm tinfo;
    localtime_r(&now, &tinfo);
    return (tinfo.tm_year + 1900) >= 2024;
}

void saveTimeBackupToNVS() {
    // Defer Flash NVS writes while audio is playing (SPI Flash erase halts Core 1 cache -> audio stutter!)
    if (audioManager.getState() != AUDIO_IDLE) return;
    time_t now = time(nullptr);
    if (now >= 1704067200) { // >= 2024
        Preferences prefs;
        prefs.begin("time_backup", false);
        prefs.putULong("lastEpoch", (uint32_t)now);
        prefs.end();
    }
}

void restoreTimeBackupFromNVS() {
    if (isSystemTimeValid()) return;
    Preferences prefs;
    prefs.begin("time_backup", true);
    uint32_t lastEpoch = prefs.getULong("lastEpoch", 0);
    prefs.end();

    if (lastEpoch >= 1704067200) {
        struct timeval tv = {(time_t)lastEpoch, 0};
        settimeofday(&tv, NULL);
        applyConfiguredTimezone();
        forcePrayerRecalc();
        LOG_SYS("SYSTEM", "Restored time backup from NVS: epoch=%lu", (unsigned long)lastEpoch);
        Serial.printf("[Time] Restored last known epoch from NVS: %lu\n", (unsigned long)lastEpoch);
    }
}

static time_t parseHttpDate(const String& dateStr) {
    // Format: "Day, DD Mon YYYY HH:MM:SS GMT"
    int comma = dateStr.indexOf(',');
    if (comma < 0 || dateStr.length() < comma + 20) return 0;
    String rest = dateStr.substring(comma + 2);
    rest.trim();

    int day = 0, year = 0, hour = 0, min = 0, sec = 0;
    char monStr[8] = {0};
    if (sscanf(rest.c_str(), "%d %3s %d %d:%d:%d", &day, monStr, &year, &hour, &min, &sec) < 6) {
        return 0;
    }

    const char* months[] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
    int month = -1;
    for (int m = 0; m < 12; m++) {
        if (strcasecmp(monStr, months[m]) == 0) {
            month = m;
            break;
        }
    }
    if (month < 0 || year < 2024 || day < 1 || day > 31) return 0;

    struct tm tm_utc;
    memset(&tm_utc, 0, sizeof(tm_utc));
    tm_utc.tm_year = year - 1900;
    tm_utc.tm_mon = month;
    tm_utc.tm_mday = day;
    tm_utc.tm_hour = hour;
    tm_utc.tm_min = min;
    tm_utc.tm_sec = sec;
    tm_utc.tm_isdst = 0;

    char oldTz[64] = {0};
    const char* curTz = getenv("TZ");
    if (curTz) strncpy(oldTz, curTz, sizeof(oldTz)-1);
    setenv("TZ", "UTC0", 1);
    tzset();
    time_t epoch = mktime(&tm_utc);
    if (oldTz[0]) {
        setenv("TZ", oldTz, 1);
    } else {
        unsetenv("TZ");
    }
    tzset();

    return epoch;
}

static bool setSystemEpoch(time_t epoch, const char *source) {
    if (epoch < 1704067200) {
        Serial.printf("[Time] Ignored invalid %s epoch: %ld\n", source, (long)epoch);
        LOG_E("SYSTEM", "Ignored invalid time sync epoch from %s: %ld", source, (long)epoch);
        return false;
    }
    struct timeval tv = {epoch, 0};
    settimeofday(&tv, NULL);
    applyConfiguredTimezone();
    forcePrayerRecalc();
    saveTimeBackupToNVS();
    Serial.printf("[Time] System time set from %s: epoch=%ld\n", source, (long)epoch);
    LOG_SYS("SYSTEM", "System time updated from %s: epoch=%ld", source, (long)epoch);
    return true;
}

bool syncTimeFromHttp() {
    if (!EthernetManager::isAnyNetworkConnected()) return false;

    const char* endpoints[] = {
        "http://connectivitycheck.gstatic.com/generate_204",
        "http://www.google.com",
        "http://api.aladhan.com"
    };

    const char* headerKeys[] = {"Date"};

    for (int i = 0; i < 3; i++) {
        feedSystemWatchdog();
        HTTPClient http;
        http.setConnectTimeout(2500);
        http.setTimeout(3000);
        http.collectHeaders(headerKeys, 1);
        if (http.begin(endpoints[i])) {
            int code = http.GET();
            if (code > 0 && http.hasHeader("Date")) {
                String dStr = http.header("Date");
                http.end();
                time_t epoch = parseHttpDate(dStr);
                if (epoch >= 1704067200) {
                    applyConfiguredTimezone();
                    bool ok = setSystemEpoch(epoch, "HTTP-Date");
                    if (ok) {
                        Serial.printf("[Time] HTTP Date sync success from %s: %s (epoch=%ld)\n", endpoints[i], dStr.c_str(), (long)epoch);
                        LOG_SYS("SYSTEM", "HTTP Date sync success from %s: %s", endpoints[i], dStr.c_str());
                        return true;
                    }
                }
            } else {
                http.end();
            }
        }
    }
    return false;
}

bool syncTimeFromBrowser(time_t browserEpoch) {
    applyConfiguredTimezone();
    time_t current = time(nullptr);
    double delta = fabs(difftime(current, browserEpoch));
    if (!isSystemTimeValid() || delta > 120.0) {
        LOG_SYS("SYSTEM", "Synchronizing system time from browser");
        return setSystemEpoch(browserEpoch, "browser");
    }
    Serial.printf("[Time] Browser sync skipped: delta=%.0f seconds\n", delta);
    LOG_SYS("SYSTEM", "Browser time sync skipped: current delta is %.0f seconds", delta);
    return false;
}

void syncTimeFromNTP() {
    applyConfiguredTimezone();
    Preferences prefs;
    prefs.begin("time_manual", true);
    bool manual = prefs.getBool("enabled", false);
    if (manual) {
        int year = prefs.getInt("year", 2026);
        int month = prefs.getInt("month", 1);
        int day = prefs.getInt("day", 1);
        int hour = prefs.getInt("hour", 12);
        int minute = prefs.getInt("minute", 0);
        prefs.end();
        struct tm t;
        t.tm_year = year - 1900;
        t.tm_mon = month - 1;
        t.tm_mday = day;
        t.tm_hour = hour;
        t.tm_min = minute;
        t.tm_sec = 0;
        t.tm_isdst = -1;
        time_t epoch = mktime(&t);
        setSystemEpoch(epoch, "manual");
        Serial.printf("[Time] Manual time applied: %04d-%02d-%02d %02d:%02d\n", year, month, day, hour, minute);
        LOG_SYS("SYSTEM", "Manual time configuration applied: %04d-%02d-%02d %02d:%02d", year, month, day, hour, minute);
        return;
    }
    prefs.end();
    
    Preferences prefsCfg;
    prefsCfg.begin("prayer_cfg", true);
    String country = prefsCfg.getString("country", "Egypt");
    bool egyptDst = prefsCfg.getBool("egyptDst", true);
    prefsCfg.end();

    char tzBuf[64];
    if ((country == "Egypt" || country == "مصر") && egyptDst) {
        strncpy(tzBuf, "EET-2EEST,M4.5.5/0,M10.5.4/24", sizeof(tzBuf));
    } else {
        int tzOffset = currentPrayerConfig.timezone;
        snprintf(tzBuf, sizeof(tzBuf), "UTC%+d", -tzOffset);
    }
    configTzTime(tzBuf, "time.google.com", "time.cloudflare.com", "pool.ntp.org");
    Serial.println("[Time] NTP sync requested");
    LOG_SYS("SYSTEM", "NTP time synchronization requested");
    struct tm tinfo;
    bool ntpOk = getLocalTime(&tinfo, 3000);
    if (ntpOk && (tinfo.tm_year + 1900) >= 2024) {
        Serial.printf("[Time] NTP time valid: %04d-%02d-%02d %02d:%02d\n",
                      tinfo.tm_year + 1900, tinfo.tm_mon + 1, tinfo.tm_mday,
                      tinfo.tm_hour, tinfo.tm_min);
        LOG_SYS("SYSTEM", "NTP sync successful: %04d-%02d-%02d %02d:%02d",
                tinfo.tm_year + 1900, tinfo.tm_mon + 1, tinfo.tm_mday,
                tinfo.tm_hour, tinfo.tm_min);
        saveTimeBackupToNVS();
    } else {
        Serial.println("[Time] NTP sync failed or timed out, trying HTTP Date fallback...");
        if (syncTimeFromHttp()) {
            saveTimeBackupToNVS();
        } else {
            LOG_E("SYSTEM", "Both NTP and HTTP time synchronization failed");
        }
    }
    forcePrayerRecalc();
}

String getCurrentTimeStr() {
    time_t now = time(nullptr); struct tm t; localtime_r(&now, &t);
    char buf[6]; snprintf(buf, sizeof(buf), "%02d:%02d", t.tm_hour, t.tm_min);
    return String(buf);
}

String getCurrentDateStr() {
    time_t now = time(nullptr); struct tm t; localtime_r(&now, &t);
    char buf[11]; snprintf(buf, sizeof(buf), "%04d-%02d-%02d", t.tm_year+1900, t.tm_mon+1, t.tm_mday);
    return String(buf);
}

void sendPlayCommand(const char* file, int priority, int duration, uint8_t volume, uint32_t loopDuration, int repeatCount) {
    if (xSemaphoreTake(fileBufferMutex, pdMS_TO_TICKS(100)) == pdTRUE) {
        strncpy(fileBuffer, file, sizeof(fileBuffer)-1);
        fileBuffer[sizeof(fileBuffer)-1] = '\0';
        xSemaphoreGive(fileBufferMutex);
    } else {
        Serial.println("[System] fileBufferMutex timeout in sendPlayCommand");
        return;
    }
    AudioMessage msg = {CMD_PLAY_FILE, 0, duration, priority, volume, loopDuration, repeatCount};
    if (xQueueSend(audioQueue, &msg, pdMS_TO_TICKS(100)) == pdFALSE) {
        Serial.println("[System] audioQueue full, dropping CMD_PLAY_FILE");
    }
}

bool loadManualPrayerTimes(PrayerTimesResult &result) {
    Preferences prefs;
    prefs.begin("prayer_manual", true);
    bool enabled = prefs.getBool("enabled", false);
    if (!enabled) { prefs.end(); return false; }
    result.fajr = prefs.getString("fajr", "04:30");
    result.dhuhr = prefs.getString("dhuhr", "12:00");
    result.asr = prefs.getString("asr", "15:30");
    result.maghrib = prefs.getString("maghrib", "18:00");
    result.isha = prefs.getString("isha", "19:30");
    result.valid = true;
    result.source = "يدوي";
    prefs.end();
    todayHijri = "";
    return true;
}

static void applyDailyData(const DailyData& data) {
    todayPrayer.fajr = data.fajr;
    todayPrayer.sunrise = data.shuruk;
    todayPrayer.dhuhr = data.dhuhr;
    todayPrayer.asr = data.asr;
    todayPrayer.maghrib = data.maghrib;
    todayPrayer.isha = data.isha;
    todayPrayer.valid = true;
    todayPrayer.source = "روزمانة";
    PrayerTimesEngine::applyOffsets(todayPrayer, currentPrayerConfig);
    PrayerTimesEngine::applyDailyOffsets(todayPrayer, time(nullptr));
    todayHijri = data.hijri;
}

void loadIqamaConfig() {
    Preferences prefs;
    prefs.begin("adhan_files", true);
    for (int i = 0; i < 5; i++) {
        String enKey = "iqama_en_" + String(i);
        String delKey = "iqama_del_" + String(i);
        bool defEnable = (i != 3); // Default: enabled for all except Maghrib (3)
        currentIqamaConfig.enabled[i] = prefs.getBool(enKey.c_str(), defEnable);
        currentIqamaConfig.delayMin[i] = prefs.getInt(delKey.c_str(), 10);
    }
    currentFridayAdhanConfig.enabled = prefs.getBool("fri_en", true);
    int gap = prefs.getInt("fri_gap", 20);
    if (gap < 1) gap = 1;
    if (gap > 90) gap = 90;
    currentFridayAdhanConfig.gapMinutes = gap;
    int mode = prefs.getInt("fri_mode", 0);
    currentFridayAdhanConfig.mode = (mode == 1) ? 1 : 0;
    currentFridayAdhanConfig.skipIqama = prefs.getBool("fri_skip_iqama", true);
    prefs.end();
}

static String getAdhanFile(int prayerIndex) {
    Preferences prefs;
    prefs.begin("adhan_files", true);
    String legacyAdhan = prefs.getString("adhan", "adhan.mp3");
    String chosen = "";
    switch (prayerIndex) {
        case 0: chosen = prefs.getString("fajr", "fajr_adhan.mp3"); break;
        case 1: chosen = prefs.getString("dhuhr", ""); break;
        case 2: chosen = prefs.getString("asr", ""); break;
        case 3: chosen = prefs.getString("maghrib", ""); break;
        case 4: chosen = prefs.getString("isha", ""); break;
        default: chosen = legacyAdhan; break;
    }
    prefs.end();
    chosen.trim();
    if (chosen.isEmpty()) {
        return (prayerIndex == 0) ? String("fajr_adhan.mp3") : legacyAdhan;
    }
    return chosen;
}

static String getFridayAdhanFile(int which) {
    Preferences prefs;
    prefs.begin("adhan_files", true);
    String key = (which == 1) ? "fri_file1" : "fri_file2";
    String chosen = prefs.getString(key.c_str(), "");
    String dhuhrFile = prefs.getString("dhuhr", "");
    String legacyAdhan = prefs.getString("adhan", "adhan.mp3");
    prefs.end();
    chosen.trim();
    if (!chosen.isEmpty()) return chosen;
    dhuhrFile.trim();
    if (!dhuhrFile.isEmpty()) return dhuhrFile;
    return legacyAdhan;
}

static String getIqamaFile() {
    String iqamaFile;
    Preferences prefs;
    prefs.begin("adhan_files", true);
    iqamaFile = prefs.getString("iqama", "iqama.mp3");
    prefs.end();
    return iqamaFile;
}

void checkPrayerTimes() {
    time_t now = time(nullptr);
    bool calOnly = CSVManager::isCalendarOnly();
    bool csvEnabledAndAvail = (!calOnly && CSVManager::isEnabled() && CSVManager::isAvailable());

    // Reset daily Adhan/Iqama flags ONLY when the calendar date changes (covers all modes:
    // manual, calendar-only, CSV, and online/fallback) so hourly refreshes or NTP syncs never
    // drop a pending Iqama or re-trigger an already played Adhan.
    static int lastPrayerDayKey = -1;
    struct tm t_day;
    localtime_r(&now, &t_day);
    int currentDayKey = (t_day.tm_year + 1900) * 1000 + t_day.tm_yday;
    if (isSystemTimeValid() && currentDayKey != lastPrayerDayKey) {
        bool isNewDayTransition = (lastPrayerDayKey != -1);
        lastPrayerDayKey = currentDayKey;
        for (int i = 0; i < 5; i++) {
            adhanPlayed[i] = false;
            iqamaPlayed[i] = false;
        }
        fridayAdhan1Played = false;
        fridayAdhan2Played = false;
        fridayAdhan1StartTime = 0;
        if (isNewDayTransition) {
            lockPrayerData();
            todayPrayer.valid = false;
            lastPrayerCalc = 0;
            lastCalendarLoad = 0;
            lastCSVLoad = 0;
            unlockPrayerData();
            LOG_PR("PRAYER", "New day detected (%04d-%02d-%02d): reset daily Adhan/Iqama flags",
                   t_day.tm_year + 1900, t_day.tm_mon + 1, t_day.tm_mday);
        }
    }

    lockPrayerData();
    if (loadManualPrayerTimes(todayPrayer)) {
        // already filled
    }
    else if (calOnly) {
        if (!todayPrayer.valid || now - lastCalendarLoad > 60) {
            unlockPrayerData();
            DailyData csv;
            bool hasCal = CSVManager::getCalendarData(csv);
            lockPrayerData();
            if (hasCal) {
                applyDailyData(csv);
                Serial.println("[Prayer] Using SD calendar only");
                LOG_PR("PRAYER", "Using SD calendar timing data");
            } else {
                Serial.println("[Prayer] SD calendar only enabled but today's row is missing");
                LOG_E("PRAYER", "SD calendar only enabled but today's row is missing");
                todayPrayer.valid = false;
            }
            lastCalendarLoad = now;
        }
    }
    else if (csvEnabledAndAvail) {
        if (!todayPrayer.valid || now - lastCSVLoad > 60) {
            unlockPrayerData();
            DailyData csv = CSVManager::getTodayData();
            lockPrayerData();
            applyDailyData(csv);
            LOG_PR("PRAYER", "Loaded daily prayer times from SD CSV database");
            lastCSVLoad = now;
        }
    }
    else {
        // If we already have valid timings for today and audio (e.g. Adhan) is playing,
        // defer refresh until audio finishes so we don't hit SD/HTTP mid-playback.
        // Refresh every 6h (21600s) instead of 1h to avoid unnecessary TLS churn on no-PSRAM ESP32-S3.
        bool needPrayerRefresh = !todayPrayer.valid || ((now - lastPrayerCalc > 21600) && audioManager.getState() == AUDIO_IDLE);
        if (needPrayerRefresh) {
            unlockPrayerData();

            // Prefer official SD Aladhan Calendar directly when present — avoids opening a 45 KB
            // secondary HTTPS TLS handshake on top of Cloud MQTT TLS!
            DailyData csv;
            bool hasSdCal = (CSVManager::isCalendarFallback() && CSVManager::getCalendarData(csv));
            if (hasSdCal) {
                lockPrayerData();
                applyDailyData(csv);
                Serial.println("[Prayer] System task using SD calendar data (zero-TLS fast path)");
                LOG_PR("PRAYER", "Using SD calendar timing data");
            } else {
                String country, city;
                Preferences prefs;
                prefs.begin("prayer_cfg", true);
                country = prefs.getString("country", "Egypt");
                city = prefs.getString("city", "Cairo");
                prefs.end();

                PrayerTimesResult online;
                bool allowOnlineFetch = millis() > onlinePrayerStartupDelayMs &&
                                        EthernetManager::isAnyNetworkConnected() &&
                                        audioManager.getState() == AUDIO_IDLE &&
                                        ESP.getFreeHeap() >= 68000 &&
                                        ESP.getMaxAllocHeap() >= 48000;
                if (allowOnlineFetch && PrayerTimesEngine::fetchOnline(country, city, now, currentPrayerConfig, online)) {
                    PrayerTimesEngine::applyDailyOffsets(online, now);
                    online.source = "انترنت";
                    lockPrayerData();
                    todayPrayer = online;
                    todayHijri = "";
                    Serial.println("[Prayer] System task using online timings");
                    LOG_PR("PRAYER", "Using online timings fetched from API for %s, %s", city.c_str(), country.c_str());
                } else {
                    PrayerTimesResult localCalc = PrayerTimesEngine::calculate(now, currentPrayerConfig);
                    PrayerTimesEngine::applyDailyOffsets(localCalc, now);
                    localCalc.source = "محلي";
                    lockPrayerData();
                    todayPrayer = localCalc;
                    todayHijri = "";
                    Serial.println("[Prayer] System task using local calculated timings");
                    if (allowOnlineFetch) {
                        LOG_PR("PRAYER", "Online timing failed. Using locally calculated timings");
                    } else {
                        LOG_PR("PRAYER", "Using locally calculated timings (fast/low-RAM safe mode)");
                    }
                }
            }
            lastPrayerCalc = now;
            if (todayHijri.length() == 0) todayHijri = PrayerTimesEngine::gregorianToHijri(now);
        }
    }

    if (!todayPrayer.valid) {
        unlockPrayerData();
        return;
    }

    time_t now_ts = time(nullptr);
    struct tm t_now;
    localtime_r(&now_ts, &t_now);
    int curMin = t_now.tm_hour * 60 + t_now.tm_min;
    const String prayers[5] = {todayPrayer.fajr, todayPrayer.dhuhr, todayPrayer.asr, todayPrayer.maghrib, todayPrayer.isha};
    unlockPrayerData();

    static int activePrayerIndex = -1;
    const String prayerNames[5] = {"الفجر", "الظهر", "العصر", "المغرب", "العشاء"};
    bool isFridayDual = (t_now.tm_wday == 5 && currentFridayAdhanConfig.enabled);
    int fri1Min = -1;
    int fri2Min = -1;
    if (isFridayDual && prayers[1].length() >= 5) {
        int dH = prayers[1].substring(0, 2).toInt();
        int dM = prayers[1].substring(3, 5).toInt();
        int dhuhrMin = dH * 60 + dM;
        int gap = currentFridayAdhanConfig.gapMinutes;
        if (gap < 1) gap = 1;
        if (gap > 90) gap = 90;
        if (currentFridayAdhanConfig.mode == 1) {
            fri1Min = (dhuhrMin >= gap) ? (dhuhrMin - gap) : 0;
            fri2Min = dhuhrMin;
        } else {
            fri1Min = dhuhrMin;
            fri2Min = dhuhrMin + gap;
            if (fri2Min > 1438) fri2Min = 1438;
        }
    }

    // Helper lambda: stop active audio 15 seconds before a target minute-of-day
    auto stopAudioBeforeTarget = [&](int targetMin, bool alreadyPlayed, const char* label) {
        if (alreadyPlayed || targetMin < 0) return;
        struct tm t_target = t_now;
        t_target.tm_hour = targetMin / 60;
        t_target.tm_min = targetMin % 60;
        t_target.tm_sec = 0;
        time_t target_ts = mktime(&t_target);
        time_t diff = target_ts - now_ts;
        if (diff > 0 && diff <= 15 && audioManager.getState() != AUDIO_IDLE) {
            Serial.printf("[System] Stopping audio playback 15s before %s\n", label);
            LOG_SYS("SYSTEM", "Stopping audio playback 15s before %s", label);
            AudioMessage msgCmd = {CMD_STOP, 0, 0, 0, 0, 0, 0};
            xQueueSend(audioQueue, &msgCmd, 0);
        }
    };

    // Stop playing audio 15 seconds before any upcoming Adhan
    for (int i = 0; i < 5; i++) {
        if (i == 3 && (maghribManager.shouldSkipAdhan() || maghribManager.isMaghribAlertActive())) {
            // MaghribManager enforces its own exact stop-before-Maghrib second (or lets audio continue if skipAdhan)
            continue;
        }
        if (isFridayDual && i == 1) {
            stopAudioBeforeTarget(fri1Min, fridayAdhan1Played, "الأذان الأول للجمعة");
            stopAudioBeforeTarget(fri2Min, fridayAdhan2Played, "الأذان الثاني للجمعة");
            continue;
        }
        if (prayers[i].length() >= 5) {
            int hh = prayers[i].substring(0, 2).toInt();
            int mm = prayers[i].substring(3, 5).toInt();
            stopAudioBeforeTarget(hh * 60 + mm, adhanPlayed[i], prayerNames[i].c_str());
        }
    }

    // Friday Dual Adhan trigger block (replaces single Dhuhr Adhan on Fridays when enabled)
    if (isFridayDual && fri1Min >= 0 && fri2Min >= 0) {
        if (fridayAdhan1Played && !fridayAdhan2Played && curMin < fri1Min) {
            fridayAdhan1Played = false;
        }
        if (fridayAdhan2Played && iqamaPlayed[1] && curMin < fri2Min) {
            fridayAdhan2Played = false;
            adhanPlayed[1] = false;
            iqamaPlayed[1] = false;
        }

        // First Adhan of Friday
        if (curMin >= fri1Min && curMin < fri1Min + 2 && !fridayAdhan1Played) {
            fridayAdhan1Played = true;
            fridayAdhan1StartTime = millis();
            if (scheduler.shouldSkipAdhan(1)) {
                LOG_PR("PRAYER", "Skipping Friday First Adhan due to radio schedule override");
            } else {
                String file = getFridayAdhanFile(1);
                audioManager.setAudioDescription("يرفع الآن الأذان الأول لصلاة الجمعة");
                LOG_PR("PRAYER", "Triggering Friday First Adhan play command, file: %s", file.c_str());
                sendPlayCommand(file.c_str(), 3, 0, 0);
                setLedState(LED_ADHAN);
                setOutputForAlert("أذان الجمعة الأول " + file, 0);
            }
        }

        // Return LED to IDLE after Friday First Adhan finishes (while waiting for Second Adhan)
        if (fridayAdhan1Played && !fridayAdhan2Played && fridayAdhan1StartTime > 0) {
            if (millis() - fridayAdhan1StartTime > 15000 && audioManager.getState() == AUDIO_IDLE) {
                setLedState(LED_IDLE);
                fridayAdhan1StartTime = 0;
            }
        }

        // Second Adhan of Friday
        if (curMin >= fri2Min && curMin < fri2Min + 2 && !fridayAdhan2Played) {
            fridayAdhan2Played = true;
            adhanPlayed[1] = true;
            adhanStartTime = millis();
            activePrayerIndex = 1;
            if (scheduler.shouldSkipAdhan(1)) {
                LOG_PR("PRAYER", "Skipping Friday Second Adhan due to radio schedule override");
            } else {
                String file = getFridayAdhanFile(2);
                audioManager.setAudioDescription("يرفع الآن الأذان الثاني لصلاة الجمعة");
                LOG_PR("PRAYER", "Triggering Friday Second Adhan play command, file: %s", file.c_str());
                sendPlayCommand(file.c_str(), 3, 0, 0);
                setLedState(LED_ADHAN);
                setOutputForAlert("أذان الجمعة الثاني " + file, 0);
            }
            if (currentFridayAdhanConfig.skipIqama) {
                iqamaPlayed[1] = true;
                LOG_PR("PRAYER", "Skipping Iqama for Friday prayer (configured in Friday settings)");
            }
        }
    }

    for (int i=0; i<5; i++) {
        if (isFridayDual && i == 1) continue; // Handled by Friday Dual Adhan block above
        if (prayers[i].length() < 5) continue;
        int hh = prayers[i].substring(0, 2).toInt();
        int mm = prayers[i].substring(3, 5).toInt();
        int prayerMin = hh * 60 + mm;
        // Re-arm a completed prayer if the user manually moved the clock backward
        // or shifted that prayer time into the future on the same day (never while Iqama is pending).
        if (adhanPlayed[i] && iqamaPlayed[i] && curMin < prayerMin) {
            adhanPlayed[i] = false;
            iqamaPlayed[i] = false;
        }
        if (curMin >= prayerMin && curMin < prayerMin + 2 && !adhanPlayed[i]) {
            adhanPlayed[i] = true;
            adhanStartTime = millis();
            activePrayerIndex = i;
            
            if (i == 3 && maghribManager.shouldSkipAdhan()) {
                Serial.println("[System] Skipping Adhan for Maghrib (disabled in Maghrib settings)");
                LOG_PR("PRAYER", "Skipping Adhan for Maghrib (disabled in Maghrib settings)");
            } else if (scheduler.shouldSkipAdhan(i)) {
                Serial.printf("[System] Skipping Adhan for prayer %d due to radio schedule override\n", i);
                LOG_PR("PRAYER", "Skipping Adhan for prayer %s due to radio schedule override", prayerNames[i].c_str());
            } else {
                String file = getAdhanFile(i);
                audioManager.setAudioDescription("يرفع الآن أذان " + prayerNames[i]);
                LOG_PR("PRAYER", "Triggering Adhan play command for: %s, file: %s", prayerNames[i].c_str(), file.c_str());
                sendPlayCommand(file.c_str(), 3, 0, 0);
                setLedState(LED_ADHAN);
                setOutputForAlert("أذان " + prayerNames[i] + " " + file, 0);
            }
        }
    }
    for (int i=0; i<5; i++) {
        if (adhanPlayed[i] && !iqamaPlayed[i]) {
            if (i == 3 && maghribManager.shouldSkipIqama()) {
                Serial.println("[System] Skipping Iqama for Maghrib (disabled in Maghrib settings)");
                LOG_PR("PRAYER", "Skipping Iqama for Maghrib (disabled in Maghrib settings)");
                iqamaPlayed[i] = true;
            } else if (scheduler.shouldSkipIqama(i)) {
                Serial.printf("[System] Skipping Iqama for prayer %d due to radio schedule override\n", i);
                LOG_PR("PRAYER", "Skipping Iqama for prayer %s due to radio schedule override", prayerNames[i].c_str());
                iqamaPlayed[i] = true;
            } else if (currentIqamaConfig.enabled[i]) {
                unsigned long delayMs = (unsigned long)currentIqamaConfig.delayMin[i] * 60000UL;
                if (millis() - adhanStartTime >= delayMs) {
                    String iqamaFile = getIqamaFile();
                    audioManager.setAudioDescription("تقام الآن صلاة " + prayerNames[i]);
                    LOG_PR("PRAYER", "Triggering Iqama play command for: %s, file: %s", prayerNames[i].c_str(), iqamaFile.c_str());
                    sendPlayCommand(iqamaFile.c_str(), 2, 0, 0);
                    iqamaPlayed[i] = true;
                    setLedState(LED_IQAMA);
                    setOutputForAlert("إقامة " + prayerNames[i] + " " + iqamaFile, 0);
                }
            } else {
                iqamaPlayed[i] = true;
            }
        }
    }
    if (activePrayerIndex != -1) {
        unsigned long delayMs = 600000UL;
        if (activePrayerIndex >= 0 && activePrayerIndex < 5) {
            delayMs = currentIqamaConfig.enabled[activePrayerIndex] ? ((unsigned long)currentIqamaConfig.delayMin[activePrayerIndex] * 60000UL) : 0UL;
        }
        if (millis() - adhanStartTime > (delayMs + 60000UL)) {
            setLedState(LED_IDLE);
            activePrayerIndex = -1;
        }
    }
}

void playStartupAlert() {
    Preferences prefs;
    prefs.begin("startup", true);
    bool enabled = prefs.getBool("enabled", false);
    String file = prefs.getString("file", "");
    prefs.end();
    if (enabled && file.length() > 0) {
        audioManager.setAudioDescription("تنبيه بدء التشغيل");
        sendPlayCommand(file.c_str(), 1, 0, 30, 0);
    }
}

// Dedicated 40Hz real-time task for GPIO inputs, relay cutoff timers & relay PWM/flash patterns.
// Runs at Priority 4 on Core 0 so Cloud MQTT, Presence, NTP, or WebServer NEVER make relays stutter!
static void gpioRealtimeTask(void *pvParameters) {
    (void)pvParameters;
    for (;;) {
        checkGPIOInputs();
        checkOutputTimers();
        vTaskDelay(pdMS_TO_TICKS(25));
    }
}

void systemTask(void *pvParameters) {
    recordBootDiagInNVS();
    EventLogger::getInstance().begin();
    LOG_SYS("SYSTEM", "System task starting...");

    restoreTimeBackupFromNVS();

    Preferences prefs;
    prefs.begin("prayer_cfg", true);
    currentPrayerConfig.latitude = prefs.getFloat("lat", 30.0444);
    currentPrayerConfig.longitude = prefs.getFloat("lng", 31.2357);
    currentPrayerConfig.timezone = prefs.getInt("tz", 2);
    currentPrayerConfig.method = prefs.getInt("method", 0);
    currentPrayerConfig.offsetFajr = prefs.getInt("fajr", 0);
    currentPrayerConfig.offsetDhuhr = prefs.getInt("dhuhr", 0);
    currentPrayerConfig.offsetAsr = prefs.getInt("asr", 0);
    currentPrayerConfig.offsetMaghrib = prefs.getInt("maghrib", 0);
    currentPrayerConfig.offsetIsha = prefs.getInt("isha", 0);
    currentPrayerConfig.hijriOffset = prefs.getInt("hijriOffset", 0);
    prefs.end();

    loadIqamaConfig();

    initLED(); setLedState(LED_BOOTING);
    setupWiFi();
    if (EthernetManager::isAnyNetworkConnected()) {
        syncTimeFromNTP();
    } else {
        applyConfiguredTimezone();
    }
    startWebServer();
    initEidMode();
    maghribManager.begin();
    scheduler.begin();
    ddnsManager.begin();
    cloudMqttManager.begin();
    initGPIO();
    loadGpioSchedules();
    xTaskCreatePinnedToCore(gpioRealtimeTask, "GpioRT", 3072, NULL, 4, NULL, 0);
    initPresenceManager();

    systemReadyAtMs = millis();
    esp_task_wdt_add(NULL);
    LOG_SYS("SYSTEM", "Task Watchdog enabled (30s) on SystemTask+AudioTask. FreeHeap=%lu MaxAlloc=%lu PSRAM=%luKB",
            (unsigned long)ESP.getFreeHeap(), (unsigned long)ESP.getMaxAllocHeap(), (unsigned long)(ESP.getPsramSize() / 1024));

    static unsigned long lowHeapSinceMs = 0;

    for (;;) {
        feedSystemWatchdog();
        // Ensure persistent Boot Reset Reason + crash counters are always written to SD log once SD is ready!
        if (!s_bootDiagLoggedToSd && isSDReady()) {
            s_bootDiagLoggedToSd = true;
            esp_reset_reason_t rr = esp_reset_reason();
            LogLevel bLvl = (rr == ESP_RST_BROWNOUT || rr == ESP_RST_PANIC ||
                             rr == ESP_RST_TASK_WDT || rr == ESP_RST_INT_WDT ||
                             rr == ESP_RST_WDT) ? LOG_LEVEL_CRITICAL : LOG_LEVEL_SYSTEM;
            EventLogger::getInstance().log(bLvl, "BOOT",
                "Boot #%lu reason=%s (%d) | WDT=%lu PANIC=%lu BROWNOUT=%lu PWR=%lu SW=%lu | Free=%lu MaxAlloc=%lu PSRAM=%luKB",
                (unsigned long)s_bootDiag.totalBoots, getBootResetReasonStr(), (int)rr,
                (unsigned long)s_bootDiag.wdtResets, (unsigned long)s_bootDiag.panicResets,
                (unsigned long)s_bootDiag.brownoutResets, (unsigned long)s_bootDiag.poweronResets,
                (unsigned long)s_bootDiag.swResets,
                (unsigned long)ESP.getFreeHeap(), (unsigned long)ESP.getMaxAllocHeap(),
                (unsigned long)(ESP.getPsramSize() / 1024));
        }
        updateLEDTask();
        maintainWiFi();
        if (pendingNtpSyncFromEvent) {
            pendingNtpSyncFromEvent = false;
            if (EthernetManager::isAnyNetworkConnected() && !isSystemTimeValid()) {
                syncTimeFromNTP();
            }
        }
        if (shouldRetrySDCard() && audioManager.getState() == AUDIO_IDLE) {
            static uint8_t sdRetryLogCount = 0;
            if (sdRetryLogCount < 2) {
                LOG_SYS("SYSTEM", "SD card not detected (%s) — backing off background checks", getLastSDError().c_str());
                sdRetryLogCount++;
            }
            if (initSDCard(false)) {
                sdRetryLogCount = 0;
                LOG_SYS("SYSTEM", "SD card mounted successfully");
            }
        }
        feedSystemWatchdog();
        checkPrayerTimes();
        checkGpioSchedules();
        scheduler.checkAndTrigger();
        if (!isEidMode()) {
            maghribManager.checkAndTrigger();
        }
        checkEidSchedule();
        feedSystemWatchdog();
        updatePresenceManager();
        feedSystemWatchdog();
        ddnsManager.loop();
        cloudMqttManager.loop();
        feedSystemWatchdog();
        if (!startupAlertQueued && millis() - systemReadyAtMs >= startupAlertDelayMs) {
            startupAlertQueued = true;
            playStartupAlert();
        }
        // Self-healing low-heap & heap-fragmentation guard:
        // Recover cleanly if free internal heap < 18KB OR largest contiguous block < 10KB for 30s while audio is idle
        uint32_t curFreeHeap = ESP.getFreeHeap();
        uint32_t curMaxAlloc = ESP.getMaxAllocHeap();
        if (audioManager.getState() == AUDIO_IDLE && (curFreeHeap < 18000 || curMaxAlloc < 10000)) {
            if (lowHeapSinceMs == 0) {
                lowHeapSinceMs = millis();
            } else if (millis() - lowHeapSinceMs >= 30000UL) {
                LOG_C("SYSTEM", "Critical low/fragmented heap (free=%lu B, maxAlloc=%lu B) for 30s — rebooting cleanly",
                      (unsigned long)curFreeHeap, (unsigned long)curMaxAlloc);
                vTaskDelay(pdMS_TO_TICKS(400));
                ESP.restart();
            }
        } else {
            lowHeapSinceMs = 0;
        }
        for (int step = 0; step < 33; ++step) {
            feedSystemWatchdog();
            if (setupApActive) {
                dnsServer.processNextRequest();
            }
            vTaskDelay(30 / portTICK_PERIOD_MS);
        }
    }
}
