// MaghribManager.cpp — Precision Duration-Aware Pre-Maghrib Scheduler & Auto-Stop
#include "MaghribManager.h"
#include "SystemTask.h"              // sendPlayCommand, currentPrayerConfig
#include "PrayerTimesEngine.h"
#include "AudioTask.h"
#include "EventLogger.h"
#include <SD.h>
#include <LittleFS.h>
#include "SDManager.h"
#include <ArduinoJson.h>
#include <time.h>
#include <Preferences.h>

MaghribManager maghribManager;

extern QueueHandle_t audioQueue;
extern PrayerTimesResult getTodayPrayerSafe();
extern PrayerConfig currentPrayerConfig;
extern void setOutputForAlert(const String& alertName, int durationSec);

// ----------------------------------------------------------------
// Accurate Audio Duration Parser (WAV + VBR Xing/Info/VBRI MP3 + Multi-Point CBR MP3)
// ----------------------------------------------------------------
struct MP3FrameMeta {
    int bitrate = 0;        // kbps
    int sampleRate = 0;     // Hz
    int samplesPerFrame = 1152;
    int mpegVersion = 3;    // 3=MPEG1, 2=MPEG2, 0=MPEG2.5
    int channelMode = 0;    // 3=Mono, else Stereo
    uint32_t audioOffset = 0;
    uint32_t vbrFrames = 0; // Exact frame count if Xing/Info/VBRI header present
    bool valid = false;
};

static uint32_t readBE32(const uint8_t* p) {
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | (uint32_t)p[3];
}

static uint32_t readLE32(const uint8_t* p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static bool parseMp3HeaderAt(const uint8_t* h, int& outBr, int& outSr, int& outSpf, int& outVer, int& outChMode) {
    if (h[0] != 0xFF || (h[1] & 0xE0) != 0xE0) return false;
    uint8_t version    = (h[1] >> 3) & 0x03;
    uint8_t layer      = (h[1] >> 1) & 0x03;
    uint8_t bitrateIdx = (h[2] >> 4) & 0x0F;
    uint8_t srIdx      = (h[2] >> 2) & 0x03;
    uint8_t chMode     = (h[3] >> 6) & 0x03;
    if (version == 1 || layer == 0 || bitrateIdx == 0 || bitrateIdx == 15 || srIdx >= 3) return false;

    static const uint16_t bitrateTable[2][3][16] = {
        // MPEG1
        {{0,32,64,96,128,160,192,224,256,288,320,352,384,416,448,0},
         {0,32,48,56,64,80,96,112,128,160,192,224,256,320,384,0},
         {0,32,40,48,56,64,80,96,112,128,160,192,224,256,320,0}},
        // MPEG2 / MPEG2.5
        {{0,32,48,56,64,80,96,112,128,144,160,176,192,224,256,0},
         {0,8,16,24,32,40,48,56,64,80,96,112,128,144,160,0},
         {0,8,16,24,32,40,48,56,64,80,96,112,128,144,160,0}}
    };
    static const uint16_t sampleRateTable[3][4] = {
        {44100,48000,32000,0},
        {22050,24000,16000,0},
        {11025,12000,8000,0}
    };

    int vIdx = (version == 3) ? 0 : 1;
    int lIdx = (layer == 3) ? 0 : (layer == 2) ? 1 : 2;
    int br = bitrateTable[vIdx][lIdx][bitrateIdx];
    int srVIdx = (version == 3) ? 0 : (version == 2) ? 1 : 2;
    int sr = sampleRateTable[srVIdx][srIdx];
    if (br <= 0 || sr <= 0) return false;

    int spf = 1152;
    if (layer == 3) spf = 384;                          // Layer I
    else if (layer == 1 && version != 3) spf = 576;     // MPEG2/2.5 Layer III

    outBr = br;
    outSr = sr;
    outSpf = spf;
    outVer = version;
    outChMode = chMode;
    return true;
}

static int parseWavDuration(File& f) {
    f.seek(0);
    uint8_t hdr[12];
    if (f.read(hdr, 12) != 12) return 0;
    if (memcmp(hdr, "RIFF", 4) != 0 || memcmp(hdr + 8, "WAVE", 4) != 0) return 0;

    uint32_t byteRate = 0;
    uint32_t dataSize = 0;
    while (f.available() >= 8) {
        uint8_t ch[8];
        if (f.read(ch, 8) != 8) break;
        uint32_t chunkSize = readLE32(ch + 4);
        if (memcmp(ch, "fmt ", 4) == 0 && chunkSize >= 16) {
            uint8_t fmt[16];
            if (f.read(fmt, 16) == 16) {
                byteRate = readLE32(fmt + 8);
            }
            if (chunkSize > 16) f.seek(f.position() + (chunkSize - 16));
        } else if (memcmp(ch, "data", 4) == 0) {
            dataSize = chunkSize;
            break;
        } else {
            uint32_t skip = chunkSize + (chunkSize & 1);
            if (f.position() + skip >= f.size()) break;
            f.seek(f.position() + skip);
        }
    }
    if (byteRate > 0 && dataSize > 0) {
        return (int)((double)dataSize / (double)byteRate + 0.5);
    }
    return 0;
}

static MP3FrameMeta readMp3Meta(File& file) {
    MP3FrameMeta meta;
    if (!file) return meta;

    uint32_t fileSize = file.size();
    file.seek(0);
    uint32_t startOffset = 0;
    uint8_t id3[10];
    if (file.read(id3, 10) == 10 && id3[0] == 'I' && id3[1] == 'D' && id3[2] == '3') {
        uint32_t tagSize = ((uint32_t)(id3[6] & 0x7F) << 21) |
                           ((uint32_t)(id3[7] & 0x7F) << 14) |
                           ((uint32_t)(id3[8] & 0x7F) << 7)  |
                           ((uint32_t)(id3[9] & 0x7F));
        startOffset = 10 + tagSize;
        if (startOffset < fileSize) file.seek(startOffset);
        else { startOffset = 0; file.seek(0); }
    } else {
        file.seek(0);
    }

    uint8_t buf[520];
    uint32_t scanned = 0;
    const uint32_t maxScan = 65536;
    while (file.available() && scanned < maxScan) {
        uint32_t pos = file.position();
        int n = file.read(buf, sizeof(buf));
        if (n < 4) break;

        for (int i = 0; i <= n - 4; ++i) {
            int br = 0, sr = 0, spf = 1152, ver = 3, chMode = 0;
            if (!parseMp3HeaderAt(buf + i, br, sr, spf, ver, chMode)) continue;

            // Verify a plausible frame size and check for Xing / Info / VBRI VBR header inside this frame
            uint32_t frameOffset = pos + i;
            meta.bitrate = br;
            meta.sampleRate = sr;
            meta.samplesPerFrame = spf;
            meta.mpegVersion = ver;
            meta.channelMode = chMode;
            meta.audioOffset = frameOffset;
            meta.valid = true;

            // Read first 220 bytes of frame to check Xing / Info / VBRI tags (exact VBR duration!)
            uint8_t fbuf[220];
            file.seek(frameOffset);
            int fn = file.read(fbuf, sizeof(fbuf));
            if (fn >= 48) {
                int sideInfo = (ver == 3) ? ((chMode == 3) ? 17 : 32) : ((chMode == 3) ? 9 : 17);
                int xingOff = 4 + sideInfo;
                if (xingOff + 12 <= fn &&
                    (memcmp(fbuf + xingOff, "Xing", 4) == 0 || memcmp(fbuf + xingOff, "Info", 4) == 0)) {
                    uint32_t flags = readBE32(fbuf + xingOff + 4);
                    if (flags & 0x0001) { // Frame count field present
                        meta.vbrFrames = readBE32(fbuf + xingOff + 8);
                    }
                } else if (36 + 18 <= fn && memcmp(fbuf + 36, "VBRI", 4) == 0) {
                    meta.vbrFrames = readBE32(fbuf + 36 + 14);
                }
            }
            return meta;
        }
        scanned += (n - 3);
        if (file.available()) file.seek(pos + n - 3);
    }
    return meta;
}

static int sampleBitrateAt(File& file, uint32_t offset) {
    if (offset + 512 >= file.size()) return 0;
    file.seek(offset);
    uint8_t buf[512];
    int n = file.read(buf, sizeof(buf));
    if (n < 4) return 0;
    for (int i = 0; i <= n - 4; ++i) {
        int br = 0, sr = 0, spf = 1152, ver = 3, chMode = 0;
        if (parseMp3HeaderAt(buf + i, br, sr, spf, ver, chMode)) {
            return br;
        }
    }
    return 0;
}

int MaghribManager::getSingleFileDurationSec(const String& path) {
    String clean = path;
    clean.trim();
    clean.replace("\\", "/");
    while (clean.startsWith("/")) clean.remove(0, 1);
    if (clean.length() == 0) return 0;
    String fullPath = "/" + clean;

    lockSD();
    if (!SD.exists(fullPath)) {
        unlockSD();
        return 0;
    }
    File f = SD.open(fullPath);
    if (!f) {
        unlockSD();
        return 0;
    }

    String lower = clean;
    lower.toLowerCase();
    if (lower.endsWith(".wav")) {
        int wavDur = parseWavDuration(f);
        f.close();
        unlockSD();
        return wavDur;
    }

    MP3FrameMeta meta = readMp3Meta(f);
    if (!meta.valid) {
        f.close();
        unlockSD();
        return 0;
    }

    // 1. Exact VBR/Xing/Info/VBRI duration if header contains total frame count!
    if (meta.vbrFrames > 0 && meta.sampleRate > 0) {
        f.close();
        unlockSD();
        double exactSec = ((double)meta.vbrFrames * (double)meta.samplesPerFrame) / (double)meta.sampleRate;
        return (int)(exactSec + 0.5);
    }

    // 2. CBR or headerless VBR: sample 3 interior points to avoid low-bitrate silent intro frames
    uint32_t fileSize = f.size();
    uint32_t audioBytes = (fileSize > meta.audioOffset) ? (fileSize - meta.audioOffset) : fileSize;
    // Strip trailing 128-byte ID3v1 tag if present
    if (audioBytes > 128) {
        f.seek(fileSize - 128);
        uint8_t tag[3];
        if (f.read(tag, 3) == 3 && tag[0] == 'T' && tag[1] == 'A' && tag[2] == 'G') {
            audioBytes -= 128;
        }
    }

    double brSum = 0.0;
    int brCount = 0;
    uint32_t probes[3] = {
        meta.audioOffset + audioBytes / 4,
        meta.audioOffset + audioBytes / 2,
        meta.audioOffset + (audioBytes * 3) / 4
    };
    for (int k = 0; k < 3; ++k) {
        int b = sampleBitrateAt(f, probes[k]);
        if (b > 0) {
            brSum += b;
            brCount++;
        }
    }
    f.close();
    unlockSD();

    double avgBitrate = (brCount > 0) ? (brSum / brCount) : (double)meta.bitrate;
    if (avgBitrate <= 0.0) return 0;
    return (int)(((double)audioBytes * 8.0) / (avgBitrate * 1000.0) + 0.5);
}

int MaghribManager::getAudioDurationSec(const String& pathOrPlaylist) {
    String raw = pathOrPlaylist;
    raw.trim();
    if (raw.length() == 0) return 0;
    if (raw.startsWith("http://") || raw.startsWith("https://")) return 0;

    if (raw.indexOf(',') < 0) {
        return getSingleFileDurationSec(raw);
    }

    int total = 0;
    int start = 0;
    while (start < (int)raw.length()) {
        int comma = raw.indexOf(',', start);
        String item = (comma < 0) ? raw.substring(start) : raw.substring(start, comma);
        item.trim();
        if (item.length() > 0) {
            total += getSingleFileDurationSec(item);
        }
        if (comma < 0) break;
        start = comma + 1;
    }
    return total;
}

int MaghribManager::getMP3Duration(const String& path) {
    return getAudioDurationSec(path);
}

// ----------------------------------------------------------------
bool MaghribManager::getTodayMaghribEpoch(time_t now, time_t& outMaghribEpoch, String& outMaghribStr) {
    struct tm timeinfo;
    localtime_r(&now, &timeinfo);
    if (timeinfo.tm_year + 1900 < 2024) return false;

    PrayerTimesResult cachedP = getTodayPrayerSafe();
    PrayerTimesResult times = cachedP.valid ? cachedP : PrayerTimesEngine::calculate(now, currentPrayerConfig);
    if (!times.valid) return false;

    int maghribHour = 0, maghribMin = 0;
    if (sscanf(times.maghrib.c_str(), "%d:%d", &maghribHour, &maghribMin) != 2) return false;

    struct tm maghribTm = timeinfo;
    maghribTm.tm_hour = maghribHour;
    maghribTm.tm_min = maghribMin;
    maghribTm.tm_sec = 0;
    outMaghribEpoch = mktime(&maghribTm);
    outMaghribStr = times.maghrib;
    return true;
}

String MaghribManager::formatEpochHMS(time_t ts) {
    if (ts <= 0) return "";
    struct tm ti;
    localtime_r(&ts, &ti);
    char buf[16];
    snprintf(buf, sizeof(buf), "%02d:%02d:%02d", ti.tm_hour, ti.tm_min, ti.tm_sec);
    return String(buf);
}

// ----------------------------------------------------------------
void MaghribManager::begin() {
    if (_maghribMutex == NULL) _maghribMutex = xSemaphoreCreateRecursiveMutex();
    loadFromNVS();
    triggeredToday = false;
    _maghribPlayingToday = false;
    triggerTimeToday = 0;
    _activeStopEpoch = 0;
}

void MaghribManager::setFileForDay(int dayOfWeek, const String& fileName) {
    if (dayOfWeek < 0 || dayOfWeek > 6) return;
    int dur = fileName.length() > 0 ? getAudioDurationSec(fileName) : 0;
    if (_maghribMutex) xSemaphoreTakeRecursive(_maghribMutex, portMAX_DELAY);
    alerts[dayOfWeek].fileName = fileName;
    alerts[dayOfWeek].durationSec = dur;
    triggeredToday = false;
    _maghribPlayingToday = false;
    saveToNVS();
    if (_maghribMutex) xSemaphoreGiveRecursive(_maghribMutex);
}

void MaghribManager::setEnabledForDay(int dayOfWeek, bool enable) {
    if (dayOfWeek < 0 || dayOfWeek > 6) return;
    if (_maghribMutex) xSemaphoreTakeRecursive(_maghribMutex, portMAX_DELAY);
    alerts[dayOfWeek].enabled = enable;
    triggeredToday = false;
    _maghribPlayingToday = false;
    saveToNVS();
    if (_maghribMutex) xSemaphoreGiveRecursive(_maghribMutex);
}

void MaghribManager::setVolumeForDay(int dayOfWeek, uint8_t vol) {
    if (dayOfWeek < 0 || dayOfWeek > 6) return;
    if (_maghribMutex) xSemaphoreTakeRecursive(_maghribMutex, portMAX_DELAY);
    alerts[dayOfWeek].volume = vol;
    saveToNVS();
    if (_maghribMutex) xSemaphoreGiveRecursive(_maghribMutex);
}

void MaghribManager::setLoopForDay(int dayOfWeek, uint32_t loopMin) {
    if (dayOfWeek < 0 || dayOfWeek > 6) return;
    if (_maghribMutex) xSemaphoreTakeRecursive(_maghribMutex, portMAX_DELAY);
    alerts[dayOfWeek].loopDuration = loopMin;
    triggeredToday = false;
    saveToNVS();
    if (_maghribMutex) xSemaphoreGiveRecursive(_maghribMutex);
}

void MaghribManager::setOffsetSec(int offsetSec) {
    if (offsetSec < 0) offsetSec = 0;
    if (offsetSec > 7200) offsetSec = 7200; // Max 2 hours before Maghrib
    if (_maghribMutex) xSemaphoreTakeRecursive(_maghribMutex, portMAX_DELAY);
    _offsetSec = offsetSec;
    triggeredToday = false;
    _maghribPlayingToday = false;
    Preferences prefs;
    prefs.begin("maghrib", false);
    prefs.putInt("offsetSec", _offsetSec);
    prefs.putInt("offset", _offsetSec / 60);
    prefs.end();
    if (_maghribMutex) xSemaphoreGiveRecursive(_maghribMutex);
}

int MaghribManager::getOffsetSec() {
    if (_maghribMutex) xSemaphoreTakeRecursive(_maghribMutex, portMAX_DELAY);
    int val = _offsetSec;
    if (_maghribMutex) xSemaphoreGiveRecursive(_maghribMutex);
    return val;
}

void MaghribManager::setOffset(int offsetMin) {
    if (offsetMin < 0) offsetMin = 0;
    setOffsetSec(offsetMin * 60);
}

int MaghribManager::getOffset() {
    return getOffsetSec() / 60;
}

bool MaghribManager::shouldSkipAdhan() {
    if (_maghribMutex) xSemaphoreTakeRecursive(_maghribMutex, portMAX_DELAY);
    time_t now = time(nullptr);
    struct tm tinfo;
    localtime_r(&now, &tinfo);
    int wday = tinfo.tm_wday;
    bool val = _skipAdhan;
    if (wday >= 0 && wday < 7 && alerts[wday].enabled) {
        val = alerts[wday].skipAdhan;
    }
    if (_maghribMutex) xSemaphoreGiveRecursive(_maghribMutex);
    return val;
}

bool MaghribManager::shouldSkipIqama() {
    if (_maghribMutex) xSemaphoreTakeRecursive(_maghribMutex, portMAX_DELAY);
    time_t now = time(nullptr);
    struct tm tinfo;
    localtime_r(&now, &tinfo);
    int wday = tinfo.tm_wday;
    bool val = _skipIqama;
    if (wday >= 0 && wday < 7 && alerts[wday].enabled) {
        val = alerts[wday].skipIqama;
    }
    if (_maghribMutex) xSemaphoreGiveRecursive(_maghribMutex);
    return val;
}

void MaghribManager::setSkipAdhan(bool skip) {
    if (_maghribMutex) xSemaphoreTakeRecursive(_maghribMutex, portMAX_DELAY);
    _skipAdhan = skip;
    Preferences prefs;
    prefs.begin("maghrib", false);
    prefs.putBool("skipAdhan", _skipAdhan);
    prefs.end();
    if (_maghribMutex) xSemaphoreGiveRecursive(_maghribMutex);
}

void MaghribManager::setSkipIqama(bool skip) {
    if (_maghribMutex) xSemaphoreTakeRecursive(_maghribMutex, portMAX_DELAY);
    _skipIqama = skip;
    Preferences prefs;
    prefs.begin("maghrib", false);
    prefs.putBool("skipIqama", _skipIqama);
    prefs.end();
    if (_maghribMutex) xSemaphoreGiveRecursive(_maghribMutex);
}

String MaghribManager::getFileDurationPreviewJson(const String& fileName, int overrideOffsetSec, int overrideLoopMin) {
    int durSec = getAudioDurationSec(fileName);
    int effOffsetSec = (overrideOffsetSec >= 0) ? overrideOffsetSec : getOffsetSec();
    int effPlaySec = (overrideLoopMin > 0) ? (overrideLoopMin * 60) : durSec;

    DynamicJsonDocument doc(512);
    doc["file"] = fileName;
    doc["durationSec"] = durSec;
    doc["offsetSec"] = effOffsetSec;

    time_t maghribEpoch = 0;
    String maghribStr = "";
    if (getTodayMaghribEpoch(time(nullptr), maghribEpoch, maghribStr)) {
        time_t stopTs = maghribEpoch - effOffsetSec;
        doc["todayMaghrib"] = maghribStr;
        doc["stopTime"] = formatEpochHMS(stopTs);
        if (effPlaySec > 0) {
            doc["startTime"] = formatEpochHMS(stopTs - effPlaySec);
        } else {
            doc["startTime"] = "";
        }
    }
    String out;
    serializeJson(doc, out);
    return out;
}

String MaghribManager::getAlertsJson() {
    if (_maghribMutex) xSemaphoreTakeRecursive(_maghribMutex, portMAX_DELAY);

    time_t maghribEpoch = 0;
    String maghribStr = "";
    bool hasMaghrib = getTodayMaghribEpoch(time(nullptr), maghribEpoch, maghribStr);
    time_t stopTs = hasMaghrib ? (maghribEpoch - _offsetSec) : 0;

    DynamicJsonDocument doc(6144);
    JsonObject root = doc.to<JsonObject>();
    root["skipAdhan"] = _skipAdhan;
    root["skipIqama"] = _skipIqama;
    root["offsetSec"] = _offsetSec;
    root["offset"] = _offsetSec / 60;
    if (hasMaghrib) {
        root["todayMaghrib"] = maghribStr;
        root["todayStopTime"] = formatEpochHMS(stopTs);
    }

    JsonArray arr = root.createNestedArray("alerts");
    for (int i = 0; i < 7; i++) {
        bool isRadio = (alerts[i].type == 1) || alerts[i].fileName.startsWith("http://") || alerts[i].fileName.startsWith("https://");
        // Lazy-compute duration if missing and SD is idle
        if (!isRadio && alerts[i].fileName.length() > 0 && alerts[i].durationSec <= 0 && audioManager.getState() == AUDIO_IDLE) {
            alerts[i].durationSec = getAudioDurationSec(alerts[i].fileName);
        }

        int playWindowSec = 0;
        if (isRadio) {
            playWindowSec = (alerts[i].loopDuration > 0) ? (int)alerts[i].loopDuration : 900; // Default 15m radio if 0
        } else {
            playWindowSec = (alerts[i].loopDuration > 0) ? (int)alerts[i].loopDuration : alerts[i].durationSec;
        }

        JsonObject obj = arr.createNestedObject();
        obj["day"] = i;
        obj["type"] = isRadio ? 1 : 0;
        obj["file"] = alerts[i].fileName;
        obj["duration"] = alerts[i].durationSec;
        obj["enabled"] = alerts[i].enabled;
        obj["volume"] = alerts[i].volume;
        obj["loop"] = alerts[i].loopDuration;
        obj["skipAdhan"] = alerts[i].skipAdhan;
        obj["skipIqama"] = alerts[i].skipIqama;
        if (hasMaghrib && playWindowSec > 0 && alerts[i].fileName.length() > 0) {
            obj["startTime"] = formatEpochHMS(stopTs - playWindowSec);
            obj["stopTime"] = formatEpochHMS(stopTs);
        } else {
            obj["startTime"] = "";
            obj["stopTime"] = hasMaghrib ? formatEpochHMS(stopTs) : "";
        }
    }
    String json;
    serializeJson(doc, json);
    if (_maghribMutex) xSemaphoreGiveRecursive(_maghribMutex);
    return json;
}

void MaghribManager::saveAlertsJson(const String& json) {
    DynamicJsonDocument doc(6144);
    DeserializationError err = deserializeJson(doc, json);
    if (err) return;
    if (_maghribMutex) xSemaphoreTakeRecursive(_maghribMutex, portMAX_DELAY);

    JsonArray arr;
    if (doc.is<JsonObject>()) {
        if (doc.containsKey("skipAdhan")) _skipAdhan = doc["skipAdhan"];
        if (doc.containsKey("skipIqama")) _skipIqama = doc["skipIqama"];
        if (doc.containsKey("offsetSec")) {
            _offsetSec = doc["offsetSec"] | 30;
            if (_offsetSec < 0) _offsetSec = 0;
            if (_offsetSec > 7200) _offsetSec = 7200;
        } else if (doc.containsKey("offset")) {
            int om = doc["offset"] | 1;
            if (om < 0) om = 0;
            _offsetSec = om * 60;
        }
        if (doc.containsKey("alerts") && doc["alerts"].is<JsonArray>()) {
            arr = doc["alerts"].as<JsonArray>();
        }
    } else if (doc.is<JsonArray>()) {
        arr = doc.as<JsonArray>();
    }

    if (!arr.isNull()) {
        int i = 0;
        for (JsonObject obj : arr) {
            if (i >= 7) break;
            String newFile = obj["file"].as<String>();
            bool fileChanged = (alerts[i].fileName != newFile);
            alerts[i].fileName = newFile;
            alerts[i].type = obj["type"] | 0;
            if (newFile.startsWith("http://") || newFile.startsWith("https://")) {
                alerts[i].type = 1;
            }
            alerts[i].enabled = obj["enabled"] | false;
            alerts[i].volume = obj["volume"] | 15;
            alerts[i].loopDuration = obj["loop"] | 0;
            alerts[i].skipAdhan = obj["skipAdhan"] | false;
            alerts[i].skipIqama = obj["skipIqama"] | false;

            if (alerts[i].type == 1) {
                alerts[i].durationSec = (alerts[i].loopDuration > 0) ? (int)alerts[i].loopDuration : 900;
            } else {
                if (newFile.length() == 0) {
                    alerts[i].durationSec = 0;
                } else if (fileChanged || alerts[i].durationSec <= 0) {
                    if (audioManager.getState() == AUDIO_IDLE) {
                        alerts[i].durationSec = getAudioDurationSec(newFile);
                    } else {
                        alerts[i].durationSec = 0; // Will compute on next idle check
                    }
                }
            }
            i++;
        }
    }
    triggeredToday = false;
    _maghribPlayingToday = false;
    _activeStopEpoch = 0;
    saveToNVS();
    if (_maghribMutex) xSemaphoreGiveRecursive(_maghribMutex);
}

void MaghribManager::checkAndTrigger() {
    if (_maghribMutex && xSemaphoreTakeRecursive(_maghribMutex, pdMS_TO_TICKS(100)) != pdTRUE) return;
    time_t now = time(nullptr);
    struct tm timeinfo;
    localtime_r(&now, &timeinfo);
    if (timeinfo.tm_year + 1900 < 2024) {
        if (_maghribMutex) xSemaphoreGiveRecursive(_maghribMutex);
        return;
    }
    int wday = timeinfo.tm_wday;   // 0 = Sunday
    int yday = timeinfo.tm_yday;   // 0..365

    static int lastCheckedYday = -1;
    if (yday != lastCheckedYday) {
        triggeredToday = false;
        _maghribPlayingToday = false;
        triggerTimeToday = 0;
        _activeStopEpoch = 0;
        lastCheckedYday = yday;
    }

    DailyMaghribAlert &alert = alerts[wday];

    // 1. EXACT HARD-STOP ENFORCEMENT AT (Maghrib - _offsetSec)!
    if (_maghribPlayingToday) {
        if (audioManager.getState() == AUDIO_IDLE) {
            _maghribPlayingToday = false;
        } else if (!alert.skipAdhan && _activeStopEpoch > 0 && now >= _activeStopEpoch) {
            _maghribPlayingToday = false;
            if (!audioManager.isAdhanPlaying()) {
                Serial.printf("[Maghrib] Auto-stopping audio at exact stop time (%ds before Maghrib)\n", _offsetSec);
                LOG_SYS("MAGHRIB", "Auto-stopped pre-Maghrib audio at exact scheduled stop time (%ds before Maghrib)", _offsetSec);
                AudioMessage stopCmd = {CMD_STOP, 0, 0, 0, 0, 0, 0};
                xQueueSend(audioQueue, &stopCmd, 0);
            }
        }
    }

    if (!alert.enabled || alert.fileName.length() == 0) {
        if (_maghribMutex) xSemaphoreGiveRecursive(_maghribMutex);
        return;
    }

    bool isRadio = (alert.type == 1) || alert.fileName.startsWith("http://") || alert.fileName.startsWith("https://");

    if (!isRadio && alert.durationSec <= 0) {
        if (audioManager.getState() == AUDIO_IDLE) {
            alert.durationSec = getAudioDurationSec(alert.fileName);
            if (alert.durationSec > 0) saveToNVS();
        }
        if (alert.durationSec <= 0) {
            if (_maghribMutex) xSemaphoreGiveRecursive(_maghribMutex);
            return;
        }
    }

    time_t maghribEpoch = 0;
    String maghribStr = "";
    if (!getTodayMaghribEpoch(now, maghribEpoch, maghribStr)) {
        if (_maghribMutex) xSemaphoreGiveRecursive(_maghribMutex);
        return;
    }

    // Core Precision Formula:
    //   stopTime    = MaghribTime - stopBeforeMaghribSec
    //   playWindow  = manualLoopMinutes*60 (if set > 0) ELSE exact file durationSec
    //   triggerTime = stopTime - playWindow
    time_t stopTime = maghribEpoch - _offsetSec;
    int playWindowSec = 0;
    if (isRadio) {
        playWindowSec = (alert.loopDuration > 0) ? (int)alert.loopDuration : 900; // Default 15 min radio
        if (playWindowSec < 60) playWindowSec = 60;
    } else {
        playWindowSec = (alert.loopDuration > 0) ? (int)alert.loopDuration : alert.durationSec;
        if (playWindowSec < 1) playWindowSec = 1;
    }

    time_t triggerTime = stopTime - playWindowSec;
    triggerTimeToday = triggerTime;

    if (!triggeredToday && now >= triggerTime && now < stopTime) {
        uint32_t remainingSec = (uint32_t)(stopTime - now);
        if (remainingSec < 2) {
            triggeredToday = true;
            if (_maghribMutex) xSemaphoreGiveRecursive(_maghribMutex);
            return;
        }

        if (isRadio) {
            uint32_t radioDur = alert.skipAdhan ? (uint32_t)playWindowSec : remainingSec;
            Serial.printf("[Maghrib] Starting radio before Maghrib (day=%d, stop=%ds before, play=%lus, vol=%d)\n",
                          wday, _offsetSec, (unsigned long)radioDur, alert.volume);
            LOG_SYS("MAGHRIB", "Starting pre-Maghrib radio (day=%d, vol=%d, dur=%lus, stopBefore=%ds)",
                    wday, alert.volume, (unsigned long)radioDur, _offsetSec);
            audioManager.setAudioDescription("إذاعة قبل المغرب");
            sendPlayCommand(alert.fileName.c_str(), 1, alert.skipAdhan ? 0 : (int)radioDur, alert.volume, radioDur);
            setOutputForAlert("تنبيه المغرب " + alert.fileName, 0);
            _activeStopEpoch = alert.skipAdhan ? 0 : stopTime;
            _maghribPlayingToday = true;
            triggeredToday = true;
        } else if (alert.fileName.indexOf(',') >= 0) {
            // Multi-file playlist
            LOG_SYS("MAGHRIB", "Starting pre-Maghrib playlist (day=%d, dur=%ds, stopBefore=%ds, vol=%d)",
                    wday, alert.durationSec, _offsetSec, alert.volume);
            audioManager.setAudioDescription("تنبيه قبل المغرب (قائمة)");
            audioManager.playPlaylist(alert.fileName, alert.volume, !alert.skipAdhan, 0, 1);
            setOutputForAlert("تنبيه المغرب " + alert.fileName, 0);
            _activeStopEpoch = alert.skipAdhan ? 0 : stopTime;
            _maghribPlayingToday = true;
            triggeredToday = true;
        } else {
            String clean = alert.fileName;
            clean.trim();
            clean.replace("\\", "/");
            while (clean.startsWith("/")) clean.remove(0, 1);
            String fullPath = "/" + clean;
            bool exists = false;
            if (isSDReady()) {
                lockSD();
                exists = SD.exists(fullPath);
                unlockSD();
            }

            if (!exists) {
                LOG_E("MAGHRIB", "Pre-Maghrib alert file missing on SD: %s", fullPath.c_str());
                triggeredToday = true;
            } else {
                uint32_t hardDurSec = alert.skipAdhan ? 0 : remainingSec;
                uint32_t loopSec = (alert.loopDuration > 0) ? remainingSec : 0;
                Serial.printf("[Maghrib] Starting file before Maghrib (day=%d, file=%s, fileDur=%ds, start=%s, stop=%s [-%ds])\n",
                              wday, alert.fileName.c_str(), alert.durationSec,
                              formatEpochHMS(now).c_str(), formatEpochHMS(stopTime).c_str(), _offsetSec);
                LOG_SYS("MAGHRIB", "Starting pre-Maghrib file (day=%d, file=%s, fileDur=%ds, stopBefore=%ds, hardStop=%lus)",
                        wday, alert.fileName.c_str(), alert.durationSec, _offsetSec, (unsigned long)hardDurSec);
                audioManager.setAudioDescription("تنبيه قبل المغرب: " + alert.fileName);
                sendPlayCommand(alert.fileName.c_str(), 1, (int)hardDurSec, alert.volume, loopSec);
                setOutputForAlert("تنبيه المغرب " + alert.fileName, 0);
                _activeStopEpoch = alert.skipAdhan ? 0 : stopTime;
                _maghribPlayingToday = true;
                triggeredToday = true;
            }
        }
    }
    if (_maghribMutex) xSemaphoreGiveRecursive(_maghribMutex);
}

void MaghribManager::loadFromNVS() {
    Preferences prefs;
    prefs.begin("maghrib", true);
    if (prefs.isKey("offsetSec")) {
        _offsetSec = prefs.getInt("offsetSec", 30);
    } else if (prefs.isKey("offset")) {
        _offsetSec = prefs.getInt("offset", 1) * 60;
    } else {
        _offsetSec = 30;
    }
    if (_offsetSec < 0) _offsetSec = 0;
    if (_offsetSec > 7200) _offsetSec = 7200;
    _skipAdhan = prefs.getBool("skipAdhan", false);
    _skipIqama = prefs.getBool("skipIqama", false);

    auto applyMaghribDay = [&](int idx, JsonObject obj) {
        if (idx < 0 || idx >= 7) return;
        alerts[idx].type = obj["type"] | 0;
        alerts[idx].fileName = obj["file"] | "";
        if (alerts[idx].fileName.startsWith("http://") || alerts[idx].fileName.startsWith("https://")) {
            alerts[idx].type = 1;
        }
        alerts[idx].durationSec = obj["duration"] | 0;
        alerts[idx].enabled = obj["enabled"] | false;
        alerts[idx].volume = obj["volume"] | 15;
        alerts[idx].loopDuration = obj["loop"] | 0;
        alerts[idx].skipAdhan = obj["skipAdhan"] | false;
        alerts[idx].skipIqama = obj["skipIqama"] | false;
    };

    bool loaded = false;
    LittleFS.begin(true);
    if (LittleFS.exists("/maghrib_alerts.json")) {
        File f = LittleFS.open("/maghrib_alerts.json", FILE_READ);
        if (f) {
            String fsJson = f.readString();
            f.close();
            DynamicJsonDocument doc(4096);
            if (!deserializeJson(doc, fsJson) && doc.is<JsonArray>()) {
                int i = 0;
                for (JsonObject obj : doc.as<JsonArray>()) {
                    if (i >= 7) break;
                    applyMaghribDay(i++, obj);
                }
                loaded = true;
            }
        }
    }

    if (!loaded) {
        bool hasPerDay = prefs.isKey("d0");
        if (hasPerDay) {
            for (int i = 0; i < 7; i++) {
                char key[6];
                snprintf(key, sizeof(key), "d%d", i);
                String dayJson = prefs.getString(key, "");
                if (dayJson.length() > 2) {
                    DynamicJsonDocument ddoc(768);
                    if (!deserializeJson(ddoc, dayJson) && ddoc.is<JsonObject>()) {
                        applyMaghribDay(i, ddoc.as<JsonObject>());
                    }
                }
            }
            loaded = true;
        } else {
            String json = prefs.getString("alerts", "[]");
            DynamicJsonDocument doc(4096);
            if (!deserializeJson(doc, json) && doc.is<JsonArray>()) {
                int i = 0;
                for (JsonObject obj : doc.as<JsonArray>()) {
                    if (i >= 7) break;
                    applyMaghribDay(i++, obj);
                }
            }
        }
    }
    prefs.end();

    for (int j = 0; j < 7; j++) {
        if (alerts[j].fileName.length() == 0) alerts[j].enabled = false;
    }
}

void MaghribManager::saveToNVS() {
    DynamicJsonDocument doc(4096);
    JsonArray arr = doc.to<JsonArray>();
    for (int i = 0; i < 7; i++) {
        JsonObject obj = arr.createNestedObject();
        obj["day"] = i;
        obj["type"] = alerts[i].type;
        obj["file"] = alerts[i].fileName;
        obj["duration"] = alerts[i].durationSec;
        obj["enabled"] = alerts[i].enabled;
        obj["volume"] = alerts[i].volume;
        obj["loop"] = alerts[i].loopDuration;
        obj["skipAdhan"] = alerts[i].skipAdhan;
        obj["skipIqama"] = alerts[i].skipIqama;
    }
    String json;
    serializeJson(doc, json);

    // 1. Atomic LittleFS mirror (no 1984-byte limit even with 7 long Arabic filenames)
    LittleFS.begin(true);
    File f = LittleFS.open("/maghrib_alerts.tmp", FILE_WRITE);
    if (f) {
        size_t w = f.write((const uint8_t*)json.c_str(), json.length());
        f.flush();
        f.close();
        if (w == json.length()) {
            if (LittleFS.exists("/maghrib_alerts.json")) LittleFS.remove("/maghrib_alerts.json");
            LittleFS.rename("/maghrib_alerts.tmp", "/maghrib_alerts.json");
        } else {
            LittleFS.remove("/maghrib_alerts.tmp");
        }
    }

    // 2. Per-day NVS keys ("d0".."d6", ~250 B each) so settings survive even littlefs.bin re-flashes
    Preferences prefs;
    prefs.begin("maghrib", false);
    if (prefs.isKey("alerts")) prefs.remove("alerts");
    for (int i = 0; i < 7; i++) {
        DynamicJsonDocument ddoc(768);
        JsonObject obj = ddoc.to<JsonObject>();
        obj["day"] = i;
        obj["type"] = alerts[i].type;
        obj["file"] = alerts[i].fileName;
        obj["duration"] = alerts[i].durationSec;
        obj["enabled"] = alerts[i].enabled;
        obj["volume"] = alerts[i].volume;
        obj["loop"] = alerts[i].loopDuration;
        obj["skipAdhan"] = alerts[i].skipAdhan;
        obj["skipIqama"] = alerts[i].skipIqama;
        String dayJson;
        serializeJson(ddoc, dayJson);
        char key[6];
        snprintf(key, sizeof(key), "d%d", i);
        prefs.putString(key, dayJson);
    }
    prefs.putInt("offsetSec", _offsetSec);
    prefs.putInt("offset", _offsetSec / 60);
    prefs.putBool("skipAdhan", _skipAdhan);
    prefs.putBool("skipIqama", _skipIqama);
    prefs.end();
}
