#include <Arduino.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <freertos/queue.h>
#include <freertos/semphr.h>
#include <esp_task_wdt.h>
#include <Preferences.h>

#include "AudioTask.h"
#include "SystemTask.h"
#include "SDManager.h"

QueueHandle_t audioQueue;
SemaphoreHandle_t fileBufferMutex;
Preferences prefs;

char fileBuffer[256] = {0};

void setup() {
    Serial.begin(115200);
#if defined(ARDUINO_USB_CDC_ON_BOOT) && ARDUINO_USB_CDC_ON_BOOT && defined(ARDUINO_USB_MODE) && ARDUINO_USB_MODE
    // Critical on ESP32-S3 HWCDC: prevent Serial.printf() from blocking 50ms+ when no PC terminal is reading USB
    Serial.setTxTimeoutMs(0);
#endif
    Serial.println("بدء تشغيل Vivo Smart ESP32-S3");

    // Hardware Task Watchdog (30s timeout with panic reboot) so any unforeseen hang/deadlock auto-recovers
    esp_task_wdt_init(30, true);

    initSDMutex();
    audioQueue = xQueueCreate(10, sizeof(AudioMessage));
    fileBufferMutex = xSemaphoreCreateMutex();

    xTaskCreatePinnedToCore(
        systemTask, "SystemTask", 12288, NULL, 2, NULL, 0
    );

    xTaskCreatePinnedToCore(
        audioTask, "AudioTask", 14336, NULL, 12, NULL, 1
    );
}

void loop() {
    vTaskDelete(NULL);
}
