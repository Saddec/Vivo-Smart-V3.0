#ifndef VIVOWEBSERVER_H
#define VIVOWEBSERVER_H

#include <ESPAsyncWebServer.h>
#include <ArduinoJson.h>
#include <Preferences.h>

void startWebServer();
void handleFileUpload(AsyncWebServerRequest *request, String filename, size_t index, uint8_t *data, size_t len, bool final);
String getCloudInternalToken();
String getCachedFileListJson();

extern AsyncWebServer server;
extern Preferences prefs;
extern QueueHandle_t audioQueue;
extern volatile unsigned long g_lastWebActivityMs;

#endif