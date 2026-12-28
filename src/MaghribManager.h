#ifndef MAGHRIBMANAGER_H
#define MAGHRIBMANAGER_H
#include <Arduino.h>
#include <vector>
#include <Preferences.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>

struct DailyMaghribAlert {
    uint8_t type = 0;          // 0 = File / Playlist (SD card), 1 = Live Radio Station (URL)
    String fileName;
    int durationSec = 0;       // Exact measured audio duration in seconds (CBR/VBR MP3, WAV, or playlist sum)
    bool enabled = false;
    uint8_t volume = 15;
    uint32_t loopDuration = 0; // Optional manual duration in MINUTES (0 = auto-fit full audio file duration)
    bool skipAdhan = false;
    bool skipIqama = false;
};

class MaghribManager {
public:
    void begin();
    void setFileForDay(int dayOfWeek, const String& fileName);
    void setEnabledForDay(int dayOfWeek, bool enable);
    void setVolumeForDay(int dayOfWeek, uint8_t vol);
    void setLoopForDay(int dayOfWeek, uint32_t loopMin);

    // Stop-before-Maghrib offset in SECONDS (e.g. 30 = half a minute before Maghrib Adhan)
    void setOffsetSec(int offsetSec);
    int getOffsetSec();

    // Legacy minute-based wrappers (backward compatible)
    void setOffset(int offsetMin);
    int getOffset();

    bool shouldSkipAdhan();
    bool shouldSkipIqama();
    void setSkipAdhan(bool skip);
    void setSkipIqama(bool skip);

    // Returns true while a pre-Maghrib alert is actively running under MaghribManager's own exact stop timer
    bool isMaghribAlertActive() const { return _maghribPlayingToday; }

    String getAlertsJson();
    String getFileDurationPreviewJson(const String& fileName, int overrideOffsetSec = -1, int overrideLoopMin = 0);
    void saveAlertsJson(const String& json);
    void checkAndTrigger();

    // Supports CBR MP3, VBR MP3 (Xing/Info/VBRI), WAV, and comma-separated playlists
    static int getMP3Duration(const String& path);
    static int getAudioDurationSec(const String& pathOrPlaylist);

private:
    DailyMaghribAlert alerts[7];
    SemaphoreHandle_t _maghribMutex = NULL;
    time_t triggerTimeToday = 0;
    time_t _activeStopEpoch = 0;
    bool triggeredToday = false;
    volatile bool _maghribPlayingToday = false;
    int _offsetSec = 30; // Default: stop 30 seconds (half a minute) before Maghrib Adhan
    bool _skipAdhan = false;
    bool _skipIqama = false;

    static int getSingleFileDurationSec(const String& path);
    static bool getTodayMaghribEpoch(time_t now, time_t& outMaghribEpoch, String& outMaghribStr);
    static String formatEpochHMS(time_t ts);
    void loadFromNVS();
    void saveToNVS();
};

extern MaghribManager maghribManager;
#endif
