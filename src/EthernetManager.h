#ifndef ETHERNET_MANAGER_H
#define ETHERNET_MANAGER_H

#include <Arduino.h>
#include <IPAddress.h>

// Rev 6.0 PCB Dedicated SPI3 Pinout for WIZnet W5500 (ZERO overlap with MicroSD FSPI GPIO10..13)
#define ETH_W5500_MOSI      38
#define ETH_W5500_SCK       39
#define ETH_W5500_MISO      40
#define ETH_W5500_CS        41
#define ETH_W5500_INT       42
#define ETH_W5500_RST        2
#define ETH_W5500_CLOCK_MHZ 16

class EthernetManager {
public:
    // Probes W5500 VERSIONR (0x04) safely; if detected, starts native ESP-IDF LwIP Ethernet driver.
    // Returns true if W5500 hardware was detected and driver started, false if absent (Wi-Fi-only mode).
    bool begin();

    // Periodic maintenance (handles route failover & NTP trigger after Ethernet IP acquisition).
    void loop();

    bool isDetected() const { return _detected; }
    bool isLinkUp() const { return _linkUp; }
    bool isConnected() const { return _hasIP; }

    IPAddress localIP() const { return _ip; }
    IPAddress gatewayIP() const { return _gateway; }
    IPAddress subnetMask() const { return _subnet; }
    String ipString() const { return _hasIP ? _ip.toString() : String("0.0.0.0"); }
    String macString() const { return _macStr; }

    // Unified network helpers (Ethernet preferred when connected, automatic Wi-Fi failover)
    static bool isAnyNetworkConnected();
    static String getActiveIP();
    static String getActiveNetworkMode(); // "ethernet", "ethernet+wifi", "wifi", or "ap"

    // Internal callbacks invoked by ESP-IDF event loop
    void onEthConnected();
    void onEthDisconnected();
    void onEthGotIP(uint32_t ipAddr, uint32_t gwAddr, uint32_t maskAddr);

private:
    bool probeW5500();
    void promoteDefaultRoute(bool preferEthernet);

    bool _initialized = false;
    bool _detected = false;
    volatile bool _linkUp = false;
    volatile bool _hasIP = false;
    volatile bool _justGotIP = false;
    volatile bool _justLostLink = false;

    IPAddress _ip;
    IPAddress _gateway;
    IPAddress _subnet;
    String _macStr = "";
    void* _ethNetif = nullptr;
    void* _ethHandle = nullptr;
};

extern EthernetManager ethernetManager;

#endif // ETHERNET_MANAGER_H
