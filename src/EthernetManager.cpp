#include "EthernetManager.h"
#include "EventLogger.h"
#include "LEDManager.h"
#include "SystemTask.h"
#include <WiFi.h>
#include <driver/gpio.h>
#include <driver/spi_master.h>
#include <esp_eth.h>
#include <esp_event.h>
#include <esp_mac.h>
#include <esp_netif.h>
#include <Preferences.h>

EthernetManager ethernetManager;

extern bool isSystemTimeValid();
extern void syncTimeFromNTP();
extern void stopSetupApIfRunning();

static void ethEventHandler(void *arg, esp_event_base_t event_base, int32_t event_id, void *event_data) {
    (void)arg;
    (void)event_data;
    if (event_base == ETH_EVENT) {
        switch (event_id) {
            case ETHERNET_EVENT_CONNECTED:
                ethernetManager.onEthConnected();
                break;
            case ETHERNET_EVENT_DISCONNECTED:
                ethernetManager.onEthDisconnected();
                break;
            case ETHERNET_EVENT_START:
                Serial.println("[ETH] W5500 Ethernet started");
                break;
            case ETHERNET_EVENT_STOP:
                ethernetManager.onEthDisconnected();
                break;
            default:
                break;
        }
    }
}

static void gotIpEventHandler(void *arg, esp_event_base_t event_base, int32_t event_id, void *event_data) {
    (void)arg;
    if (event_base == IP_EVENT && event_id == IP_EVENT_ETH_GOT_IP && event_data) {
        ip_event_got_ip_t *event = (ip_event_got_ip_t *)event_data;
        ethernetManager.onEthGotIP(event->ip_info.ip.addr, event->ip_info.gw.addr, event->ip_info.netmask.addr);
    }
}

bool EthernetManager::probeW5500() {
    // Hardware reset pulse on GPIO2
    pinMode(ETH_W5500_RST, OUTPUT);
    digitalWrite(ETH_W5500_RST, LOW);
    vTaskDelay(pdMS_TO_TICKS(20));
    digitalWrite(ETH_W5500_RST, HIGH);
    vTaskDelay(pdMS_TO_TICKS(60));

    spi_bus_config_t buscfg = {};
    buscfg.mosi_io_num = ETH_W5500_MOSI;
    buscfg.miso_io_num = ETH_W5500_MISO;
    buscfg.sclk_io_num = ETH_W5500_SCK;
    buscfg.quadwp_io_num = -1;
    buscfg.quadhd_io_num = -1;

    esp_err_t err = spi_bus_initialize(SPI3_HOST, &buscfg, SPI_DMA_CH_AUTO);
    if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) {
        Serial.printf("[ETH] SPI3 bus init failed: %d\n", (int)err);
        return false;
    }

    spi_device_interface_config_t probeCfg = {};
    probeCfg.mode = 0;
    probeCfg.clock_speed_hz = 4 * 1000 * 1000; // Safe 4 MHz probe speed
    probeCfg.spics_io_num = ETH_W5500_CS;
    probeCfg.queue_size = 2;

    spi_device_handle_t probeDev = nullptr;
    err = spi_bus_add_device(SPI3_HOST, &probeCfg, &probeDev);
    if (err != ESP_OK || !probeDev) {
        spi_bus_free(SPI3_HOST);
        return false;
    }

    // Read W5500 Common Register VERSIONR (0x0039): 16-bit addr + 8-bit control (0x00=Read Common) + 1 data byte
    uint8_t txBuf[4] = {0x00, 0x39, 0x00, 0x00};
    uint8_t rxBuf[4] = {0, 0, 0, 0};
    spi_transaction_t t = {};
    t.length = 32;
    t.tx_buffer = txBuf;
    t.rx_buffer = rxBuf;

    uint8_t version = 0;
    if (spi_device_transmit(probeDev, &t) == ESP_OK) {
        version = rxBuf[3];
    }

    spi_bus_remove_device(probeDev);

    if (version != 0x04) {
        Serial.printf("[ETH] W5500 not detected (VERSIONR=0x%02X, expected 0x04) -> Wi-Fi only mode\n", version);
        spi_bus_free(SPI3_HOST);
        return false;
    }

    Serial.println("[ETH] W5500 hardware detected (VERSIONR=0x04) on SPI3 (GPIO38/39/40/41/42/2)");
    return true;
}

bool EthernetManager::begin() {
    if (_initialized) return _detected;
    _initialized = true;

#if !CONFIG_ETH_SPI_ETHERNET_W5500
    Serial.println("[ETH] SDK built without CONFIG_ETH_SPI_ETHERNET_W5500");
    return false;
#else
    if (!probeW5500()) {
        _detected = false;
        return false;
    }

    // Ensure TCP/IP stack & default event loop exist (Arduino WiFi.mode() normally creates them too)
    esp_netif_init();
    esp_err_t evErr = esp_event_loop_create_default();
    if (evErr != ESP_OK && evErr != ESP_ERR_INVALID_STATE) {
        Serial.printf("[ETH] Event loop init error: %d\n", (int)evErr);
        spi_bus_free(SPI3_HOST);
        return false;
    }

    esp_err_t isrErr = gpio_install_isr_service(0);
    if (isrErr != ESP_OK && isrErr != ESP_ERR_INVALID_STATE) {
        Serial.printf("[ETH] GPIO ISR service error: %d\n", (int)isrErr);
    }

    esp_netif_inherent_config_t eth_base_cfg = ESP_NETIF_INHERENT_DEFAULT_ETH();
    eth_base_cfg.route_prio = 150; // Higher than Wi-Fi STA (100) -> automatic Ethernet primary + Wi-Fi failover
    esp_netif_config_t netif_cfg = {
        .base = &eth_base_cfg,
        .driver = nullptr,
        .stack = ESP_NETIF_NETSTACK_DEFAULT_ETH
    };
    esp_netif_t *eth_netif = esp_netif_new(&netif_cfg);
    if (!eth_netif) {
        Serial.println("[ETH] Failed to create esp_netif");
        spi_bus_free(SPI3_HOST);
        return false;
    }
    _ethNetif = eth_netif;

    spi_device_interface_config_t devcfg = {};
    devcfg.command_bits = 16;
    devcfg.address_bits = 8;
    devcfg.mode = 0;
    devcfg.clock_speed_hz = ETH_W5500_CLOCK_MHZ * 1000 * 1000;
    devcfg.spics_io_num = ETH_W5500_CS;
    devcfg.queue_size = 20;

    spi_device_handle_t spi_handle = nullptr;
    esp_err_t err = spi_bus_add_device(SPI3_HOST, &devcfg, &spi_handle);
    if (err != ESP_OK || !spi_handle) {
        Serial.printf("[ETH] spi_bus_add_device failed: %d\n", (int)err);
        spi_bus_free(SPI3_HOST);
        return false;
    }

    eth_w5500_config_t w5500_config = ETH_W5500_DEFAULT_CONFIG(spi_handle);
    w5500_config.int_gpio_num = ETH_W5500_INT;

    eth_mac_config_t mac_config = ETH_MAC_DEFAULT_CONFIG();
    eth_phy_config_t phy_config = ETH_PHY_DEFAULT_CONFIG();
    phy_config.phy_addr = 1;
    phy_config.reset_gpio_num = ETH_W5500_RST;

    esp_eth_mac_t *mac = esp_eth_mac_new_w5500(&w5500_config, &mac_config);
    esp_eth_phy_t *phy = esp_eth_phy_new_w5500(&phy_config);
    if (!mac || !phy) {
        Serial.println("[ETH] Failed to allocate W5500 MAC/PHY");
        return false;
    }

    esp_eth_config_t eth_config = ETH_DEFAULT_CONFIG(mac, phy);
    esp_eth_handle_t eth_handle = nullptr;
    err = esp_eth_driver_install(&eth_config, &eth_handle);
    if (err != ESP_OK || !eth_handle) {
        Serial.printf("[ETH] esp_eth_driver_install failed: %d\n", (int)err);
        return false;
    }
    _ethHandle = eth_handle;

    // Assign factory-unique Ethernet MAC derived from ESP32-S3 eFuse
    uint8_t baseMac[6] = {0};
    esp_read_mac(baseMac, ESP_MAC_ETH);
    esp_eth_ioctl(eth_handle, ETH_CMD_S_MAC_ADDR, baseMac);
    char macBuf[24];
    snprintf(macBuf, sizeof(macBuf), "%02X:%02X:%02X:%02X:%02X:%02X",
             baseMac[0], baseMac[1], baseMac[2], baseMac[3], baseMac[4], baseMac[5]);
    _macStr = String(macBuf);

    // Optional static IP support if user configured static LAN in "network" prefs
    esp_netif_attach(eth_netif, esp_eth_new_netif_glue(eth_handle));
    esp_event_handler_register(ETH_EVENT, ESP_EVENT_ANY_ID, &ethEventHandler, nullptr);
    esp_event_handler_register(IP_EVENT, IP_EVENT_ETH_GOT_IP, &gotIpEventHandler, nullptr);

    err = esp_eth_start(eth_handle);
    if (err != ESP_OK) {
        Serial.printf("[ETH] esp_eth_start failed: %d\n", (int)err);
        return false;
    }

    _detected = true;
    LOG_SYS("ETH", "W5500 Ethernet initialized (MAC: %s, SPI3 16MHz)", _macStr.c_str());
    return true;
#endif
}

void EthernetManager::onEthConnected() {
    _linkUp = true;
    Serial.println("[ETH] Cable connected (Link UP)");
}

void EthernetManager::onEthDisconnected() {
    bool wasConnected = _hasIP;
    _linkUp = false;
    _hasIP = false;
    _ip = IPAddress(0, 0, 0, 0);
    if (wasConnected) {
        _justLostLink = true;
    }
    Serial.println("[ETH] Cable disconnected (Link DOWN)");
}

void EthernetManager::onEthGotIP(uint32_t ipAddr, uint32_t gwAddr, uint32_t maskAddr) {
    _ip = IPAddress(ipAddr);
    _gateway = IPAddress(gwAddr);
    _subnet = IPAddress(maskAddr);
    _linkUp = true;
    _hasIP = true;
    _justGotIP = true;
}

void EthernetManager::promoteDefaultRoute(bool preferEthernet) {
    // Handled automatically by ESP-IDF 4.4 LwIP route_prio (ETH=150 > Wi-Fi STA=100)
    (void)preferEthernet;
}

void EthernetManager::loop() {
    if (!_detected) return;

    if (_justGotIP) {
        _justGotIP = false;
        promoteDefaultRoute(true);
        stopSetupApIfRunning();
        setLedState(LED_WIFI_OK);
        LOG_SYS("ETH", "Wired Ethernet connected! IP: %s (GW: %s)",
                _ip.toString().c_str(), _gateway.toString().c_str());
        if (!isSystemTimeValid()) {
            syncTimeFromNTP();
        }
    }

    if (_justLostLink) {
        _justLostLink = false;
        promoteDefaultRoute(false);
        if (WiFi.status() == WL_CONNECTED) {
            LOG_SYS("ETH", "Ethernet cable unplugged -> Seamless Auto-Failover to Wi-Fi (%s)",
                    WiFi.localIP().toString().c_str());
        } else {
            LOG_W("ETH", "Ethernet cable unplugged and Wi-Fi disconnected -> Attempting Wi-Fi failover");
            WiFi.reconnect();
        }
    }
}

bool EthernetManager::isAnyNetworkConnected() {
    return ethernetManager.isConnected() || (WiFi.status() == WL_CONNECTED);
}

String EthernetManager::getActiveIP() {
    if (ethernetManager.isConnected()) return ethernetManager.ipString();
    if (WiFi.status() == WL_CONNECTED) return WiFi.localIP().toString();
    return WiFi.softAPIP().toString();
}

String EthernetManager::getActiveNetworkMode() {
    bool eth = ethernetManager.isConnected();
    bool wifi = (WiFi.status() == WL_CONNECTED);
    if (eth && wifi) return "ethernet+wifi";
    if (eth) return "ethernet";
    if (wifi) return "wifi";
    return "ap";
}
