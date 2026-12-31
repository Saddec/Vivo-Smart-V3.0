#ifndef SYSTEM_TASK_H
#define SYSTEM_TASK_H

#include <Arduino.h>
#include "PrayerTimesEngine.h"
#include "AudioTask.h"

void systemTask(void *pvParameters);
void sendPlayCommand(const char* file, int priority, int duration, uint8_t volume = 0, uint32_t loopDuration = 0, int repeatCount = 0);
void setupWiFi();
void maintainWiFi();
void applyConfiguredTimezone();
void syncTimeFromNTP();
bool syncTimeFromHttp();
void saveTimeBackupToNVS();
void restoreTimeBackupFromNVS();
bool syncTimeFromBrowser(time_t browserEpoch);
bool isSystemTimeValid();
String getCurrentTimeStr();
String getCurrentDateStr();
void forcePrayerRecalc();
void feedSystemWatchdog();
const char* getBootResetReasonStr();
struct BootDiagStats {
    uint32_t totalBoots;
    uint32_t wdtResets;
    uint32_t panicResets;
    uint32_t brownoutResets;
    uint32_t poweronResets;
    uint32_t swResets;
};
BootDiagStats getBootDiagStats();

extern PrayerTimesResult todayPrayer;
extern PrayerConfig currentPrayerConfig;

struct IqamaConfig {
    bool enabled[5];
    int delayMin[5];
};

struct FridayAdhanConfig {
    bool enabled;       // Enable 2 Adhans on Friday (Jumu'ah)
    int gapMinutes;     // Minutes between First and Second Adhan (default: 20, range 1..90)
    int mode;           // 0 = First at Dhuhr & Second after gap (Egypt), 1 = First before Dhuhr & Second at Dhuhr
    bool skipIqama;     // Skip Dhuhr Iqama on Friday (default: true, because Khutbah follows 2nd Adhan)
};

extern IqamaConfig currentIqamaConfig;
extern FridayAdhanConfig currentFridayAdhanConfig;
void loadIqamaConfig();
extern String currentAudioDescription;
PrayerTimesResult getTodayPrayerSafe();
void setTodayPrayerSafe(const PrayerTimesResult& p);

#endif
