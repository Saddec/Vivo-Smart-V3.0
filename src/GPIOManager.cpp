#include "GPIOManager.h"
#include "SystemTask.h"          // for sendPlayCommand
#include "EventLogger.h"
#include <ArduinoJson.h>
#include <LittleFS.h>
#include <Preferences.h>

static bool gpioWriteFsAtomic(const char* path, const char* tmpPath, const String& data) {
    LittleFS.begin(true);
    File f = LittleFS.open(tmpPath, FILE_WRITE);
    if (!f) return false;
    size_t w = f.write((const uint8_t*)data.c_str(), data.length());
    f.flush();
    f.close();
    if (w != data.length()) {
        LittleFS.remove(tmpPath);
        return false;
    }
    if (LittleFS.exists(path)) LittleFS.remove(path);
    return LittleFS.rename(tmpPath, path);
}

static bool gpioReadFs(const char* path, String& out) {
    LittleFS.begin(true);
    if (!LittleFS.exists(path)) return false;
    File f = LittleFS.open(path, FILE_READ);
    if (!f) return false;
    out = f.readString();
    f.close();
    return out.length() > 0;
}
#include <vector>
#include <algorithm>
#include <math.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>

static SemaphoreHandle_t gpioMutex = NULL;
static void lockGpio() {
    if (gpioMutex == NULL) gpioMutex = xSemaphoreCreateRecursiveMutex();
    xSemaphoreTakeRecursive(gpioMutex, portMAX_DELAY);
}
static void unlockGpio() {
    if (gpioMutex != NULL) xSemaphoreGiveRecursive(gpioMutex);
}

// ---- static structures ----
static std::vector<InputMapping> inputMappings;
static std::vector<OutputMapping> outputMappings;
static std::vector<std::pair<uint8_t, unsigned long>> outputTimers;
static bool pinOutputStates[49] = {false};
static bool pinPwmAttached[49] = {false};
static String pinActiveMode[49];
static String pinPreferredMode[49];
static bool virtualInputStates[49] = {false};
static unsigned long inputLastTriggerMs[49] = {0};

// GPIO schedule storage
static std::vector<GpioScheduleEntry> gpioSchedules;

// Active Output Pattern tracking (handles manual patterns, alert outputs, mappings, schedules, inputs)
struct ActiveAlertOutput {
    uint8_t pin;
    String mode;          // "continuous", "flasher", "fast_flash", "double_flash", "pulse", "soft_fade", "breathe", "heartbeat", "sos"
    String durationMode;  // "audio_duration", "custom", "indefinite"
    int durationSec;
    unsigned long startTime;
    unsigned long endTime; // for custom duration & audio_duration failsafe
    unsigned long lastFlashToggle;
    bool currentFlashState;
};
static std::vector<ActiveAlertOutput> activeAlertOutputs;

// ---- helper: valid GPIO pins for ESP32-S3 ----
// Excluded: SD SPI pins (10-CS,11-MOSI,12-SCK,13-MISO) and I2S pins (16-BCLK,17-LRCK,18-DOUT)
static bool isValidPin(uint8_t pin) {
    const uint8_t validPins[] = {3,4,5,6,7,8,9,14,15,19,47};
    for (uint8_t p : validPins) if (pin == p) return true;
    return false;
}
static bool isInputPin(uint8_t pin) {
    const uint8_t inputPins[] = {8,9,14,47};
    for (uint8_t p : inputPins) if (pin == p) return true;
    return false;
}
static bool isOutputPin(uint8_t pin) {
    const uint8_t outputPins[] = {4,5,6,7,15};
    for (uint8_t p : outputPins) if (pin == p) return true;
    return false;
}
static bool isControllableOutputPin(uint8_t pin) {
    return isValidPin(pin) && !isInputPin(pin);
}

static String normalizeOutputMode(const String& rawMode) {
    String m = rawMode;
    m.trim();
    m.toLowerCase();
    if (m == "continuous" || m == "flasher" || m == "fast_flash" ||
        m == "double_flash" || m == "pulse" || m == "soft_fade" ||
        m == "breathe" || m == "heartbeat" || m == "sos") {
        return m;
    }
    return "continuous";
}

static int getLedcChannelForPin(uint8_t pin) {
    switch (pin) {
        case 4:  return 0;
        case 5:  return 1;
        case 6:  return 2;
        case 7:  return 3;
        case 15: return 4;
        case 3:  return 5;
        case 19: return 6;
        default: return -1;
    }
}

static void detachPinPwmIfNeeded(uint8_t pin) {
    if (pin < 49 && pinPwmAttached[pin]) {
        int ch = getLedcChannelForPin(pin);
        if (ch >= 0) {
            ledcWrite(ch, 0);
            ledcDetachPin(pin);
        }
        pinPwmAttached[pin] = false;
    }
}

static void setGpioPinPwmDuty(uint8_t pin, uint8_t duty) {
    if (!isValidPin(pin)) return;
    int ch = getLedcChannelForPin(pin);
    if (ch >= 0 && pin < 49) {
        if (!pinPwmAttached[pin]) {
            ledcSetup(ch, 5000, 8);
            ledcAttachPin(pin, ch);
            pinPwmAttached[pin] = true;
        }
        ledcWrite(ch, duty);
    } else {
        pinMode(pin, OUTPUT);
        digitalWrite(pin, duty >= 128 ? HIGH : LOW);
    }
}

static void setGpioPinHardwareLevel(uint8_t pin, bool high) {
    if (!isValidPin(pin)) return;
    detachPinPwmIfNeeded(pin);
    pinMode(pin, OUTPUT);
    digitalWrite(pin, high ? HIGH : LOW);
}

static void setGpioPinLevel(uint8_t pin, bool high) {
    if (!isValidPin(pin)) return;
    setGpioPinHardwareLevel(pin, high);
    if (pin < 49) {
        pinOutputStates[pin] = high;
        if (high) {
            if (pinActiveMode[pin].length() == 0) pinActiveMode[pin] = "continuous";
        } else {
            pinActiveMode[pin] = "";
        }
    }
}

static void cancelTimersForPinUnlocked(uint8_t pin) {
    outputTimers.erase(std::remove_if(outputTimers.begin(), outputTimers.end(),
        [pin](const std::pair<uint8_t, unsigned long>& t) { return t.first == pin; }), outputTimers.end());
    activeAlertOutputs.erase(std::remove_if(activeAlertOutputs.begin(), activeAlertOutputs.end(),
        [pin](const ActiveAlertOutput& out) { return out.pin == pin; }), activeAlertOutputs.end());
}

static void stopOutputPinUnlocked(uint8_t pin) {
    if (!isValidPin(pin)) return;
    cancelTimersForPinUnlocked(pin);
    setGpioPinLevel(pin, false);
}

static void applyOutputPatternFrame(ActiveAlertOutput& item, unsigned long nowMs) {
    unsigned long elapsed = nowMs - item.startTime;
    const String& m = item.mode;

    if (m == "continuous" || m == "pulse") {
        if (!item.currentFlashState) {
            item.currentFlashState = true;
            setGpioPinHardwareLevel(item.pin, true);
        }
    } else if (m == "flasher") {
        bool on = ((elapsed % 1000UL) < 500UL);
        if (on != item.currentFlashState) {
            item.currentFlashState = on;
            setGpioPinHardwareLevel(item.pin, on);
        }
    } else if (m == "fast_flash") {
        bool on = ((elapsed % 300UL) < 150UL);
        if (on != item.currentFlashState) {
            item.currentFlashState = on;
            setGpioPinHardwareLevel(item.pin, on);
        }
    } else if (m == "double_flash") {
        unsigned long t = elapsed % 1200UL;
        bool on = (t < 150UL) || (t >= 300UL && t < 450UL);
        if (on != item.currentFlashState) {
            item.currentFlashState = on;
            setGpioPinHardwareLevel(item.pin, on);
        }
    } else if (m == "sos") {
        // S (...) O (---) S (...) + pause: 34 units * 180ms = 6120ms
        static const uint8_t sosSeq[34] = {
            1,0,1,0,1, 0,0,0,
            1,1,1,0,1,1,1,0,1,1,1, 0,0,0,
            1,0,1,0,1, 0,0,0,0,0,0,0
        };
        unsigned long idx = (elapsed / 180UL) % 34UL;
        bool on = (sosSeq[idx] != 0);
        if (on != item.currentFlashState) {
            item.currentFlashState = on;
            setGpioPinHardwareLevel(item.pin, on);
        }
    } else if (m == "soft_fade") {
        // Smooth PWM gamma fade-in over 1600ms, then steady full brightness
        if (elapsed >= 1600UL) {
            setGpioPinPwmDuty(item.pin, 255);
        } else {
            float f = (float)elapsed / 1600.0f;
            uint8_t duty = (uint8_t)(255.0f * f * f);
            if (elapsed > 0 && duty < 2) duty = 2;
            setGpioPinPwmDuty(item.pin, duty);
        }
    } else if (m == "breathe") {
        // Smooth cosine PWM breathing over 3200ms cycle with perceptual gamma curve
        float phase = (float)(elapsed % 3200UL) / 3200.0f;
        float wave = 0.5f * (1.0f - cosf(2.0f * 3.14159265f * phase));
        uint8_t duty = (uint8_t)(6.0f + 249.0f * wave * wave);
        setGpioPinPwmDuty(item.pin, duty);
    } else if (m == "heartbeat") {
        // Smooth dual-peak PWM lub-dub glow over 2000ms cycle
        unsigned long t = elapsed % 2000UL;
        uint8_t duty = 0;
        if (t < 360UL) {
            float w = sinf(3.14159265f * (float)t / 360.0f);
            duty = (uint8_t)(255.0f * w * w);
        } else if (t >= 420UL && t < 840UL) {
            float w = sinf(3.14159265f * (float)(t - 420UL) / 420.0f);
            duty = (uint8_t)(190.0f * w * w);
        }
        setGpioPinPwmDuty(item.pin, duty);
    }
}

static void startOutputPatternUnlocked(uint8_t pin, const String& rawMode, const String& durationMode, int durationSec) {
    if (!isValidPin(pin)) return;
    cancelTimersForPinUnlocked(pin);

    String mode = normalizeOutputMode(rawMode);
    String effDurMode = durationMode;
    int effDurSec = durationSec;

    // Pulse mode always auto-turns OFF after durationSec (default 2s if manual pulse)
    if (mode == "pulse" && effDurMode == "indefinite") {
        effDurMode = "custom";
        if (effDurSec <= 0) effDurSec = 2;
    }

    if (pin < 49) {
        pinOutputStates[pin] = true;
        pinActiveMode[pin] = mode;
        pinPreferredMode[pin] = mode;
    }

    // Pure indefinite continuous needs no active polling entry
    if (mode == "continuous" && effDurMode == "indefinite") {
        setGpioPinHardwareLevel(pin, true);
        return;
    }

    ActiveAlertOutput activeOut;
    activeOut.pin = pin;
    activeOut.mode = mode;
    activeOut.durationMode = effDurMode;
    activeOut.durationSec = effDurSec;
    activeOut.startTime = millis();
    activeOut.lastFlashToggle = activeOut.startTime;
    activeOut.currentFlashState = false;

    if (effDurMode == "custom") {
        int sec = (effDurSec > 0) ? effDurSec : 2;
        activeOut.endTime = activeOut.startTime + ((unsigned long)sec * 1000UL);
    } else if (effDurMode == "audio_duration") {
        // Failsafe 10 minutes
        activeOut.endTime = activeOut.startTime + (600UL * 1000UL);
    } else {
        // indefinite
        activeOut.endTime = 0;
    }

    // Apply initial frame immediately
    if (mode == "continuous" || mode == "pulse") {
        activeOut.currentFlashState = true;
        setGpioPinHardwareLevel(pin, true);
    } else if (mode == "soft_fade" || mode == "breathe" || mode == "heartbeat") {
        applyOutputPatternFrame(activeOut, activeOut.startTime);
    } else {
        activeOut.currentFlashState = true;
        setGpioPinHardwareLevel(pin, true);
    }

    activeAlertOutputs.push_back(activeOut);
}

// ---- internal save/load ----
static void saveGPIOMappings() {
    DynamicJsonDocument doc(6144);
    JsonObject root = doc.to<JsonObject>();
    JsonArray inputs = root.createNestedArray("inputs");
    for (const auto& in : inputMappings) {
        JsonObject o = inputs.createNestedObject();
        o["name"] = in.name;
        o["pin"] = in.pin;
        o["file"] = in.file;
        o["playDuration"] = in.playDurationSec;
        o["repeatCount"] = in.repeatCount;
        o["outputPin"] = in.outputPin;
        o["outputDuration"] = in.outputDurationSec;
        o["outputPattern"] = normalizeOutputMode(in.outputPattern);
        o["volume"] = in.volume;
        o["outputState"] = (in.outputPin > 0 && in.outputPin < 49) ? pinOutputStates[in.outputPin] : false;
    }
    JsonArray outputs = root.createNestedArray("outputs");
    for (const auto& out : outputMappings) {
        JsonObject o = outputs.createNestedObject();
        o["pin"] = out.pin;
        o["alert"] = out.alertFile;
        o["duration"] = out.durationSec;
        o["mode"] = normalizeOutputMode(out.mode);
        o["currentState"] = (out.pin < 49) ? pinOutputStates[out.pin] : false;
    }
    String json;
    serializeJson(doc, json);
    gpioWriteFsAtomic("/gpio_mappings.json", "/gpio_mappings.tmp", json);
    Preferences prefs;
    prefs.begin("gpio", false);
    if (json.length() <= 1600) {
        prefs.putString("mappings", json);
    } else if (prefs.isKey("mappings")) {
        prefs.remove("mappings");
    }
    prefs.end();
}

static void loadGPIOMappings() {
    String json;
    if (!gpioReadFs("/gpio_mappings.json", json)) {
        Preferences prefs;
        prefs.begin("gpio", true);
        json = prefs.getString("mappings", "{}");
        prefs.end();
    }

    DynamicJsonDocument doc(6144);
    DeserializationError err = deserializeJson(doc, json);
    if (!err) {
        JsonObject root = doc.as<JsonObject>();
        if (root.containsKey("inputs")) {
            JsonArray inArr = root["inputs"].as<JsonArray>();
            inputMappings.clear();
            for (JsonObject o : inArr) {
                InputMapping m;
                m.name = o["name"] | "";
                m.pin = o["pin"];
                m.file = o["file"] | "";
                m.playDurationSec = o["playDuration"] | 0;
                m.repeatCount = o["repeatCount"] | 0;
                m.outputPin = o["outputPin"] | 0;
                m.outputDurationSec = o["outputDuration"] | 0;
                m.outputPattern = normalizeOutputMode(o["outputPattern"] | "continuous");
                m.volume = o["volume"] | 20;
                m.lastState = HIGH;
                inputMappings.push_back(m);
            }
        }
        if (root.containsKey("outputs")) {
            JsonArray outArr = root["outputs"].as<JsonArray>();
            outputMappings.clear();
            for (JsonObject o : outArr) {
                OutputMapping m;
                m.pin = o["pin"];
                m.alertFile = o["alert"] | "";
                m.durationSec = o["duration"] | 5;
                m.mode = normalizeOutputMode(o["mode"] | "continuous");
                outputMappings.push_back(m);
            }
        }
    }
}

static void executeInputTriggerUnlocked(InputMapping& in, bool isManual) {
    if (in.pin < 49) inputLastTriggerMs[in.pin] = millis();

    Serial.printf("[GPIO] Input pin %d triggered%s: %s\n", in.pin, isManual ? " (manual)" : "", in.name.c_str());
    LOG_SYS("GPIO", "Input pin %d triggered%s (%s)", in.pin, isManual ? " [يدوي]" : "", in.name.c_str());

    // 1. Play audio file if set
    if (in.file.length() > 0) {
        String desc = (isManual ? "اختبار مدخل GPIO (" : "مدخل GPIO (") + (in.name.length() > 0 ? in.name : String(in.pin)) + "): " + in.file;
        audioManager.setAudioDescription(desc);
        sendPlayCommand(in.file.c_str(), 1, in.playDurationSec, in.volume, 0, in.repeatCount);
    }

    // 2. Output pin handling for Pulse and Toggle modes (using configured outputPattern!)
    if (isValidPin(in.outputPin)) {
        String pat = normalizeOutputMode(in.outputPattern);
        if (in.outputDurationSec > 0) { // Pulse / timed mode
            startOutputPatternUnlocked(in.outputPin, pat, "custom", in.outputDurationSec);
        } else if (in.outputDurationSec == -1) { // Toggle mode
            bool curOut = (in.outputPin < 49) ? pinOutputStates[in.outputPin] : false;
            if (curOut) {
                stopOutputPinUnlocked(in.outputPin);
            } else {
                startOutputPatternUnlocked(in.outputPin, pat, "indefinite", 0);
            }
        }
    }
}

// ---- public functions ----
void initGPIO() {
    lockGpio();
    // Initialize all standard output pins cleanly to LOW
    const uint8_t defaultOutPins[] = {4, 5, 6, 7, 15};
    for (uint8_t p : defaultOutPins) {
        pinPreferredMode[p] = "continuous";
        setGpioPinLevel(p, false);
    }
    // Initialize all standard input pins as INPUT_PULLUP so live state is always readable
    const uint8_t defaultInPins[] = {8, 9, 14, 47};
    for (uint8_t p : defaultInPins) {
        pinMode(p, INPUT_PULLUP);
        virtualInputStates[p] = false;
        inputLastTriggerMs[p] = 0;
    }

    loadGPIOMappings();
    for (auto& in : inputMappings) {
        if (isValidPin(in.pin) && isInputPin(in.pin)) {
            pinMode(in.pin, INPUT_PULLUP);
            in.lastState = digitalRead(in.pin);
        }
        if (isValidPin(in.outputPin)) {
            setGpioPinLevel(in.outputPin, false);
        }
    }
    for (auto& out : outputMappings) {
        if (isValidPin(out.pin)) {
            setGpioPinLevel(out.pin, false);
        }
    }
    for (auto& sched : gpioSchedules) {
        if (isValidPin(sched.pin)) {
            setGpioPinLevel(sched.pin, false);
        }
    }
    unlockGpio();
}

void checkGPIOInputs() {
    lockGpio();
    for (auto& in : inputMappings) {
        if (!isValidPin(in.pin) || !isInputPin(in.pin)) continue;
        bool cur = digitalRead(in.pin);
        if (in.lastState == HIGH && cur == LOW) {
            // falling edge (active transition)
            executeInputTriggerUnlocked(in, false);
        }

        // Level active mode output handling: only write on state change so other outputs on that pin are not overwritten every tick
        if (isValidPin(in.outputPin) && in.outputDurationSec == 0 && in.lastState != cur) {
            if (cur == LOW) {
                startOutputPatternUnlocked(in.outputPin, normalizeOutputMode(in.outputPattern), "indefinite", 0);
            } else if (!virtualInputStates[in.pin]) {
                stopOutputPinUnlocked(in.outputPin);
            }
        }

        in.lastState = cur;
    }
    unlockGpio();
}

void addInputMapping(const String& name, int pin, const String& file, int playDuration, int repeatCount, int outputPin, int outputDuration, int volume, const String& outputPattern) {
    if (!isValidPin(pin) || !isInputPin(pin)) return;
    lockGpio();
    inputMappings.erase(std::remove_if(inputMappings.begin(), inputMappings.end(),
        [pin](const InputMapping& m) { return m.pin == pin; }), inputMappings.end());
    InputMapping m;
    m.name = name;
    m.pin = pin;
    m.file = file;
    m.playDurationSec = playDuration;
    m.repeatCount = repeatCount;
    m.outputPin = outputPin;
    m.outputDurationSec = outputDuration;
    m.outputPattern = normalizeOutputMode(outputPattern);
    m.volume = volume;
    pinMode(pin, INPUT_PULLUP);
    m.lastState = digitalRead(pin);
    if (outputPin != 0 && (isValidPin(outputPin) || isOutputPin(outputPin))) {
        stopOutputPinUnlocked(outputPin);
    }
    inputMappings.push_back(m);
    saveGPIOMappings();
    unlockGpio();
}

void removeInputMapping(int pin) {
    lockGpio();
    Serial.printf("[GPIOManager] Removing input mapping for pin %d. Previous count: %d\n", pin, (int)inputMappings.size());
    inputMappings.erase(std::remove_if(inputMappings.begin(), inputMappings.end(),
        [pin](const InputMapping& m) { return m.pin == pin; }), inputMappings.end());
    if (pin >= 0 && pin < 49) virtualInputStates[pin] = false;
    Serial.printf("[GPIOManager] Mapping removed. Current count: %d\n", (int)inputMappings.size());
    saveGPIOMappings();
    unlockGpio();
}

void removeOutputMapping(int pin) {
    lockGpio();
    Serial.printf("[GPIOManager] Removing output mapping for pin %d. Previous count: %d\n", pin, (int)outputMappings.size());
    outputMappings.erase(std::remove_if(outputMappings.begin(), outputMappings.end(),
        [pin](const OutputMapping& m) { return m.pin == pin; }), outputMappings.end());
    Serial.printf("[GPIOManager] Output mapping removed. Current count: %d\n", (int)outputMappings.size());
    saveGPIOMappings();
    unlockGpio();
}

void addOutputMapping(int pin, const String& alertFile, int durationSec, const String& mode) {
    if (!isValidPin(pin) || !isOutputPin(pin)) return;
    lockGpio();
    outputMappings.erase(std::remove_if(outputMappings.begin(), outputMappings.end(),
        [pin](const OutputMapping& m) { return m.pin == pin; }), outputMappings.end());
    OutputMapping m;
    m.pin = pin;
    m.alertFile = alertFile;
    m.durationSec = durationSec;
    m.mode = normalizeOutputMode(mode);
    stopOutputPinUnlocked(pin);
    outputMappings.push_back(m);
    saveGPIOMappings();
    unlockGpio();
}

String getGpioMappingsJson() {
    lockGpio();
    DynamicJsonDocument doc(6144);
    JsonObject root = doc.to<JsonObject>();
    JsonArray inputs = root.createNestedArray("inputs");
    for (const auto& in : inputMappings) {
        JsonObject o = inputs.createNestedObject();
        o["name"] = in.name;
        o["pin"] = in.pin;
        o["file"] = in.file;
        o["playDuration"] = in.playDurationSec;
        o["repeatCount"] = in.repeatCount;
        o["outputPin"] = in.outputPin;
        o["outputDuration"] = in.outputDurationSec;
        o["outputPattern"] = normalizeOutputMode(in.outputPattern);
        o["volume"] = in.volume;
        o["outputState"] = (in.outputPin > 0 && in.outputPin < 49) ? pinOutputStates[in.outputPin] : false;
        o["inputActive"] = (isInputPin(in.pin) && (digitalRead(in.pin) == LOW || virtualInputStates[in.pin]));
    }
    JsonArray outputs = root.createNestedArray("outputs");
    for (const auto& out : outputMappings) {
        JsonObject o = outputs.createNestedObject();
        o["pin"] = out.pin;
        o["alert"] = out.alertFile;
        o["duration"] = out.durationSec;
        o["mode"] = normalizeOutputMode(out.mode);
        o["currentState"] = (out.pin < 49) ? pinOutputStates[out.pin] : false;
    }
    String json;
    serializeJson(doc, json);
    unlockGpio();
    return json;
}

void setOutputForAlert(const String& alertName, int durationSec) {
    lockGpio();
    for (auto& out : outputMappings) {
        if (out.alertFile.length() > 0 && alertName.indexOf(out.alertFile) >= 0) {
            int effDuration = (out.durationSec > 0) ? out.durationSec : (durationSec > 0 ? durationSec : 5);
            String effMode = normalizeOutputMode(out.mode);
            startOutputPatternUnlocked(out.pin, effMode, "custom", effDuration);
            LOG_SYS("GPIO", "Alert mapping triggered: Pin %d (%s) for %ds [alert=%s]",
                    out.pin, effMode.c_str(), effDuration, out.alertFile.c_str());
        }
    }
    unlockGpio();
}

void checkOutputTimers() {
    lockGpio();
    for (auto it = outputTimers.begin(); it != outputTimers.end(); ) {
        if (millis() >= it->second) {
            setGpioPinLevel(it->first, false);
            it = outputTimers.erase(it);
        } else {
            ++it;
        }
    }
    checkActiveAlertOutputs();
    unlockGpio();
}

void triggerAlertOutput(uint8_t pin, const String& mode, const String& durationMode, int durationSec) {
    if (!isValidPin(pin)) return;
    lockGpio();
    String normMode = normalizeOutputMode(mode);
    String effDurMode = durationMode;
    int effDurSec = durationSec;
    if (normMode == "pulse") {
        effDurMode = "custom";
        if (effDurSec <= 0) effDurSec = 1;
    }
    startOutputPatternUnlocked(pin, normMode, effDurMode, effDurSec);
    Serial.printf("[GPIO] Triggered Alert Output: Pin=%d, Mode=%s, DurationMode=%s, DurSec=%d\n",
                  pin, normMode.c_str(), effDurMode.c_str(), effDurSec);
    unlockGpio();
}

void checkActiveAlertOutputs() {
    unsigned long nowMs = millis();
    bool isAudioPlaying = (audioManager.getState() == AUDIO_PLAYING);

    for (auto it = activeAlertOutputs.begin(); it != activeAlertOutputs.end(); ) {
        bool shouldTurnOff = false;

        if (it->durationMode != "indefinite" && it->endTime > 0 && nowMs >= it->endTime) {
            shouldTurnOff = true;
        }

        if (it->durationMode == "audio_duration") {
            unsigned long elapsed = nowMs - it->startTime;
            if (elapsed > 2000 && !isAudioPlaying) {
                shouldTurnOff = true;
                Serial.printf("[GPIO] Alert output pin %d turned off because audio finished\n", it->pin);
            }
        }

        if (shouldTurnOff) {
            setGpioPinLevel(it->pin, false);
            Serial.printf("[GPIO] Active Output pin %d deactivated\n", it->pin);
            it = activeAlertOutputs.erase(it);
        } else {
            applyOutputPatternFrame(*it, nowMs);
            ++it;
        }
    }
}

// ---- GPIO schedule functions ----
void addGpioSchedule(const GpioScheduleEntry& entry, int index) {
    if (!isValidPin(entry.pin)) return;
    lockGpio();
    pinMode(entry.pin, OUTPUT);
    GpioScheduleEntry cleanEntry = entry;
    cleanEntry.mode = normalizeOutputMode(entry.mode);
    if (index >= 0 && index < (int)gpioSchedules.size()) {
        uint8_t oldPin = gpioSchedules[index].pin;
        bool oldWasActive = gpioSchedules[index].wasActive;
        gpioSchedules[index] = cleanEntry;
        if (oldWasActive && isValidPin(oldPin)) {
            stopOutputPinUnlocked(oldPin);
        }
    } else {
        gpioSchedules.push_back(cleanEntry);
    }
    saveGpioSchedules();
    unlockGpio();
}

void removeGpioSchedule(int index) {
    lockGpio();
    if (index >= 0 && index < (int)gpioSchedules.size()) {
        if (gpioSchedules[index].wasActive && isValidPin(gpioSchedules[index].pin)) {
            stopOutputPinUnlocked(gpioSchedules[index].pin);
        }
        gpioSchedules.erase(gpioSchedules.begin() + index);
        saveGpioSchedules();
    }
    unlockGpio();
}

String getGpioSchedulesJson() {
    lockGpio();
    DynamicJsonDocument doc(6144);
    JsonArray arr = doc.to<JsonArray>();
    for (const auto& s : gpioSchedules) {
        JsonObject o = arr.createNestedObject();
        o["name"] = s.name;
        o["pin"] = s.pin;
        o["state"] = s.state;
        o["mode"] = normalizeOutputMode(s.mode);
        o["type"] = s.type;
        o["startHour"] = s.startHour;
        o["startMin"] = s.startMin;
        o["endHour"] = s.endHour;
        o["endMin"] = s.endMin;
        o["dayOfWeek"] = s.dayOfWeek;
        o["dayOfMonth"] = s.dayOfMonth;
        o["specificDate"] = s.specificDate;
        o["alertFile"] = s.alertFile;
        o["playDurationSec"] = s.playDurationSec;
        o["repeatCount"] = s.repeatCount;
        o["volume"] = s.volume;
        o["enabled"] = s.enabled;
        o["currentState"] = (s.pin < 49) ? pinOutputStates[s.pin] : false;
        o["scheduleActive"] = s.wasActive;
    }
    String json;
    serializeJson(doc, json);
    unlockGpio();
    return json;
}

void checkGpioSchedules() {
    lockGpio();
    time_t now = time(nullptr);
    struct tm timeinfo;
    localtime_r(&now, &timeinfo);
    if (timeinfo.tm_year + 1900 < 2024) {
        unlockGpio();
        return;
    }
    int curHour = timeinfo.tm_hour;
    int curMin = timeinfo.tm_min;
    int curWday = timeinfo.tm_wday;
    int curMday = timeinfo.tm_mday;
    int curMon = timeinfo.tm_mon + 1;
    int curYear = timeinfo.tm_year + 1900;

    std::vector<uint8_t> deactivatedPins;

    for (auto& sched : gpioSchedules) {
        if (!sched.enabled || !isValidPin(sched.pin)) {
            if (sched.wasActive && isValidPin(sched.pin)) {
                sched.wasActive = false;
                sched.triggered = false;
                deactivatedPins.push_back(sched.pin);
            }
            continue;
        }
        bool match = false;
        if (sched.type == "daily") {
            match = true;
        } else if (sched.type == "weekly") {
            if (sched.dayOfWeek >= 128) {
                int mask = sched.dayOfWeek & 0x7F;
                match = ((mask & (1 << curWday)) != 0);
            } else if (sched.dayOfWeek >= 0 && sched.dayOfWeek <= 6) {
                match = (curWday == sched.dayOfWeek);
            } else if (sched.dayOfWeek > 6) {
                match = ((sched.dayOfWeek & (1 << curWday)) != 0);
            }
        } else if (sched.type == "monthly") {
            match = (curMday == sched.dayOfMonth);
        } else if (sched.type == "specific") {
            if (sched.specificDate.length() == 10) {
                int y = sched.specificDate.substring(0,4).toInt();
                int m = sched.specificDate.substring(5,7).toInt();
                int d = sched.specificDate.substring(8,10).toInt();
                match = (curYear == y && curMon == m && curMday == d);
            }
        } else if (sched.type == "yearly") {
            if (sched.specificDate.length() >= 10) {
                int m = sched.specificDate.substring(5,7).toInt();
                int d = sched.specificDate.substring(8,10).toInt();
                match = (curMon == m && curMday == d);
            }
        }

        int startMinutes = sched.startHour * 60 + sched.startMin;
        int endMinutes = sched.endHour * 60 + sched.endMin;
        int curMinutes = curHour * 60 + curMin;

        bool activate = false;
        if (match) {
            if (startMinutes <= endMinutes) {
                if (curMinutes >= startMinutes && curMinutes < endMinutes) activate = true;
            } else { // overnight schedule
                if (curMinutes >= startMinutes || curMinutes < endMinutes) activate = true;
            }
        }

        if (activate) {
            // Only drive pin on entering the schedule window so manual toggles during an active window are respected!
            if (!sched.wasActive) {
                if (sched.state) {
                    startOutputPatternUnlocked(sched.pin, normalizeOutputMode(sched.mode), "indefinite", 0);
                } else {
                    stopOutputPinUnlocked(sched.pin);
                }
                LOG_SYS("GPIO", "GPIO Schedule activated: %s (Pin=%d, State=%s, Mode=%s)",
                        sched.name.c_str(), sched.pin, sched.state ? "HIGH" : "LOW", sched.mode.c_str());
                sched.wasActive = true;
            }
            if (!sched.triggered) {
                sched.triggered = true;
                if (sched.alertFile.length() > 0) {
                    audioManager.setAudioDescription("جدول GPIO (" + sched.name + "): " + sched.alertFile);
                    sendPlayCommand(sched.alertFile.c_str(), 1, sched.playDurationSec, sched.volume, 0, sched.repeatCount);
                }
            }
        } else {
            if (sched.wasActive) {
                sched.wasActive = false;
                sched.triggered = false;
                deactivatedPins.push_back(sched.pin);
                LOG_SYS("GPIO", "GPIO Schedule window ended: %s (Pin=%d)", sched.name.c_str(), sched.pin);
            } else {
                sched.triggered = false;
            }
        }
    }

    // Only pull a pin LOW on the exact transition when its schedule ended AND no other schedule is actively holding that pin
    for (uint8_t pin : deactivatedPins) {
        bool anyOtherActive = false;
        for (const auto& s : gpioSchedules) {
            if (s.enabled && s.pin == pin && s.wasActive) {
                anyOtherActive = true;
                break;
            }
        }
        if (!anyOtherActive) {
            stopOutputPinUnlocked(pin);
        }
    }
    unlockGpio();
}

void loadGpioSchedules() {
    lockGpio();
    String json;
    if (!gpioReadFs("/gpio_schedules.json", json)) {
        Preferences prefs;
        prefs.begin("gpio_sched", true);
        json = prefs.getString("schedules", "[]");
        prefs.end();
    }

    DynamicJsonDocument doc(6144);
    DeserializationError err = deserializeJson(doc, json);
    if (!err) {
        JsonArray arr = doc.as<JsonArray>();
        gpioSchedules.clear();
        for (JsonObject o : arr) {
            GpioScheduleEntry e;
            e.name = o["name"] | "";
            e.pin = o["pin"];
            e.state = o["state"] | false;
            e.mode = normalizeOutputMode(o["mode"] | "continuous");
            e.type = o["type"].as<String>();
            e.startHour = o["startHour"];
            e.startMin = o["startMin"];
            e.endHour = o["endHour"];
            e.endMin = o["endMin"];
            e.dayOfWeek = o["dayOfWeek"] | -1;
            e.dayOfMonth = o["dayOfMonth"] | -1;
            e.specificDate = o["specificDate"].as<String>();
            e.alertFile = o["alertFile"] | "";
            e.playDurationSec = o["playDurationSec"] | 0;
            e.repeatCount = o["repeatCount"] | 0;
            e.volume = o["volume"] | 20;
            e.enabled = o["enabled"] | true;
            e.triggered = false;
            e.wasActive = false;
            if (isValidPin(e.pin)) {
                setGpioPinLevel(e.pin, false);
            }
            gpioSchedules.push_back(e);
        }
    }
    unlockGpio();
}

void saveGpioSchedules() {
    DynamicJsonDocument doc(6144);
    JsonArray arr = doc.to<JsonArray>();
    for (const auto& s : gpioSchedules) {
        JsonObject o = arr.createNestedObject();
        o["name"] = s.name;
        o["pin"] = s.pin;
        o["state"] = s.state;
        o["mode"] = normalizeOutputMode(s.mode);
        o["type"] = s.type;
        o["startHour"] = s.startHour;
        o["startMin"] = s.startMin;
        o["endHour"] = s.endHour;
        o["endMin"] = s.endMin;
        o["dayOfWeek"] = s.dayOfWeek;
        o["dayOfMonth"] = s.dayOfMonth;
        o["specificDate"] = s.specificDate;
        o["alertFile"] = s.alertFile;
        o["playDurationSec"] = s.playDurationSec;
        o["repeatCount"] = s.repeatCount;
        o["volume"] = s.volume;
        o["enabled"] = s.enabled;
        o["currentState"] = (s.pin < 49) ? pinOutputStates[s.pin] : false;
        o["scheduleActive"] = s.wasActive;
    }
    String json;
    serializeJson(doc, json);
    gpioWriteFsAtomic("/gpio_schedules.json", "/gpio_schedules.tmp", json);
    Preferences prefs;
    prefs.begin("gpio_sched", false);
    if (json.length() <= 1600) {
        prefs.putString("schedules", json);
    } else if (prefs.isKey("schedules")) {
        prefs.remove("schedules");
    }
    prefs.end();
}

// ---- Manual GPIO output control & live state queries ----
bool setGpioOutputPin(uint8_t pin, bool state, const String& mode, int durationSec) {
    if (!isControllableOutputPin(pin)) return false;
    lockGpio();
    String normMode = mode.length() > 0
        ? normalizeOutputMode(mode)
        : (pin < 49 && pinPreferredMode[pin].length() > 0 ? pinPreferredMode[pin] : String("continuous"));
    if (state) {
        String durMode = (durationSec > 0) ? "custom" : "indefinite";
        startOutputPatternUnlocked(pin, normMode, durMode, durationSec);
        Serial.printf("[GPIO] Manual set: Pin %d -> ON (mode=%s, dur=%ds)\n", pin, normMode.c_str(), durationSec);
        LOG_SYS("GPIO", "Manual control: Pin %d -> ON (%s)", pin, normMode.c_str());
    } else {
        stopOutputPinUnlocked(pin);
        if (pin < 49 && mode.length() > 0) pinPreferredMode[pin] = normMode;
        Serial.printf("[GPIO] Manual set: Pin %d -> OFF\n", pin);
        LOG_SYS("GPIO", "Manual control: Pin %d -> OFF", pin);
    }
    unlockGpio();
    return true;
}

bool toggleGpioOutputPin(uint8_t pin, bool* outNewState, const String& mode, int durationSec) {
    if (!isControllableOutputPin(pin)) return false;
    lockGpio();
    bool cur = (pin < 49) ? pinOutputStates[pin] : false;
    bool nextState = !cur;
    String normMode = mode.length() > 0
        ? normalizeOutputMode(mode)
        : (pin < 49 && pinPreferredMode[pin].length() > 0 ? pinPreferredMode[pin] : String("continuous"));

    if (nextState) {
        String durMode = (durationSec > 0) ? "custom" : "indefinite";
        startOutputPatternUnlocked(pin, normMode, durMode, durationSec);
    } else {
        stopOutputPinUnlocked(pin);
    }
    if (outNewState) *outNewState = nextState;
    Serial.printf("[GPIO] Manual toggle: Pin %d (%s -> %s, mode=%s)\n",
                  pin, cur ? "ON" : "OFF", nextState ? "ON" : "OFF", normMode.c_str());
    LOG_SYS("GPIO", "Manual toggle: Pin %d -> %s (%s)", pin, nextState ? "ON" : "OFF", normMode.c_str());
    unlockGpio();
    return true;
}

bool getGpioOutputState(uint8_t pin) {
    if (pin >= 49) return false;
    lockGpio();
    bool st = pinOutputStates[pin];
    unlockGpio();
    return st;
}

String getGpioOutputMode(uint8_t pin) {
    if (pin >= 49) return "continuous";
    lockGpio();
    String m = pinOutputStates[pin]
        ? (pinActiveMode[pin].length() > 0 ? pinActiveMode[pin] : String("continuous"))
        : (pinPreferredMode[pin].length() > 0 ? pinPreferredMode[pin] : String("continuous"));
    unlockGpio();
    return m;
}

String getGpioOutputStatesJson() {
    lockGpio();
    DynamicJsonDocument doc(3072);
    JsonArray arr = doc.to<JsonArray>();

    std::vector<uint8_t> pins = {4, 5, 6, 7, 15};
    for (const auto& s : gpioSchedules) {
        if (isControllableOutputPin(s.pin) && std::find(pins.begin(), pins.end(), s.pin) == pins.end()) {
            pins.push_back(s.pin);
        }
    }
    for (const auto& o : outputMappings) {
        if (isControllableOutputPin(o.pin) && std::find(pins.begin(), pins.end(), o.pin) == pins.end()) {
            pins.push_back(o.pin);
        }
    }

    for (uint8_t p : pins) {
        JsonObject obj = arr.createNestedObject();
        bool isOn = (p < 49) ? pinOutputStates[p] : false;
        obj["pin"] = p;
        obj["state"] = isOn;
        String activeM = (p < 49 && isOn && pinActiveMode[p].length() > 0)
            ? pinActiveMode[p]
            : ((p < 49 && pinPreferredMode[p].length() > 0) ? pinPreferredMode[p] : String("continuous"));
        obj["mode"] = activeM;
        obj["pwmSupported"] = (getLedcChannelForPin(p) >= 0);

        String label = "";
        bool hasSchedule = false;
        bool scheduleActive = false;
        for (const auto& s : gpioSchedules) {
            if (s.pin == p) {
                hasSchedule = true;
                if (s.wasActive) scheduleActive = true;
                if (label.length() == 0 && s.name.length() > 0) label = s.name;
            }
        }
        if (label.length() == 0) {
            for (const auto& o : outputMappings) {
                if (o.pin == p && o.alertFile.length() > 0) {
                    label = "تنبيه: " + o.alertFile;
                    break;
                }
            }
        }
        if (label.length() == 0) {
            for (const auto& in : inputMappings) {
                if (in.outputPin == p) {
                    label = in.name.length() > 0 ? ("مرتبط بـ: " + in.name) : ("مرتبط بمدخل " + String(in.pin));
                    break;
                }
            }
        }
        obj["label"] = label;
        obj["hasSchedule"] = hasSchedule;
        obj["scheduleActive"] = scheduleActive;
    }

    String json;
    serializeJson(doc, json);
    unlockGpio();
    return json;
}

// ---- Manual GPIO input control / virtual trigger & live input state queries ----
String getGpioInputStatesJson() {
    lockGpio();
    DynamicJsonDocument doc(3072);
    JsonArray arr = doc.to<JsonArray>();

    std::vector<uint8_t> pins = {8, 9, 14, 47};
    for (const auto& in : inputMappings) {
        if (isInputPin(in.pin) && std::find(pins.begin(), pins.end(), in.pin) == pins.end()) {
            pins.push_back(in.pin);
        }
    }

    unsigned long nowMs = millis();
    for (uint8_t p : pins) {
        JsonObject obj = arr.createNestedObject();
        bool physActive = (digitalRead(p) == LOW);
        bool virtActive = (p < 49) ? virtualInputStates[p] : false;
        obj["pin"] = p;
        obj["physicalActive"] = physActive;
        obj["virtualActive"] = virtActive;
        obj["active"] = (physActive || virtActive);

        const InputMapping* mapped = nullptr;
        for (const auto& in : inputMappings) {
            if (in.pin == p) {
                mapped = &in;
                break;
            }
        }

        if (mapped) {
            obj["configured"] = true;
            obj["name"] = mapped->name;
            obj["file"] = mapped->file;
            obj["outputPin"] = mapped->outputPin;
            obj["outputDuration"] = mapped->outputDurationSec;
            obj["outputPattern"] = normalizeOutputMode(mapped->outputPattern);
            obj["outputState"] = (mapped->outputPin > 0 && mapped->outputPin < 49) ? pinOutputStates[mapped->outputPin] : false;
        } else {
            obj["configured"] = false;
            obj["name"] = "";
            obj["file"] = "";
            obj["outputPin"] = 0;
            obj["outputDuration"] = 0;
            obj["outputPattern"] = "continuous";
            obj["outputState"] = false;
        }

        if (p < 49 && inputLastTriggerMs[p] > 0) {
            obj["lastTriggerAgoSec"] = (long)((nowMs - inputLastTriggerMs[p]) / 1000UL);
        } else {
            obj["lastTriggerAgoSec"] = -1;
        }
    }

    String json;
    serializeJson(doc, json);
    unlockGpio();
    return json;
}

bool triggerGpioInputPin(uint8_t pin, bool* outActive, String* outSummary) {
    if (!isValidPin(pin) || !isInputPin(pin)) return false;
    lockGpio();
    if (pin < 49) inputLastTriggerMs[pin] = millis();

    InputMapping* mapped = nullptr;
    for (auto& in : inputMappings) {
        if (in.pin == pin) {
            mapped = &in;
            break;
        }
    }

    bool activeResult = false;
    String summary = "";

    if (mapped != nullptr) {
        // If Level-Active output mapping, toggle virtual hold ON/OFF so the user can both activate & release it
        if (isValidPin(mapped->outputPin) && mapped->outputDurationSec == 0) {
            bool nextVirt = !virtualInputStates[pin];
            virtualInputStates[pin] = nextVirt;
            activeResult = nextVirt;
            if (nextVirt) {
                if (mapped->file.length() > 0) {
                    String desc = "محاكاة مدخل GPIO (" + (mapped->name.length() > 0 ? mapped->name : String(pin)) + "): " + mapped->file;
                    audioManager.setAudioDescription(desc);
                    sendPlayCommand(mapped->file.c_str(), 1, mapped->playDurationSec, mapped->volume, 0, mapped->repeatCount);
                }
                startOutputPatternUnlocked(mapped->outputPin, normalizeOutputMode(mapped->outputPattern), "indefinite", 0);
                summary = "تم تنشيط المدخل والمخرج المرتبط";
                LOG_SYS("GPIO", "Manual virtual input ON: Pin %d -> Out %d (%s)", pin, mapped->outputPin, mapped->outputPattern.c_str());
            } else {
                stopOutputPinUnlocked(mapped->outputPin);
                summary = "تم إيقاف محاكاة المدخل والمخرج المرتبط";
                LOG_SYS("GPIO", "Manual virtual input OFF: Pin %d -> Out %d", pin, mapped->outputPin);
            }
        } else if (mapped->file.length() == 0 && !isValidPin(mapped->outputPin)) {
            // Mapped input with neither audio nor output yet: toggle virtual test state & inform user
            virtualInputStates[pin] = !virtualInputStates[pin];
            activeResult = virtualInputStates[pin];
            summary = activeResult
                ? "تم تنشيط اختبار المدخل (بدون صوت أو مخرج مرتبط - اضغط ⚙️ للربط)"
                : "تم إيقاف اختبار المدخل";
            LOG_SYS("GPIO", "Manual test mapped-empty input Pin %d -> %s", pin, activeResult ? "ACTIVE" : "IDLE");
        } else {
            // Pulse, Toggle, or Audio-only input: fire the exact configured input action immediately!
            executeInputTriggerUnlocked(*mapped, true);
            activeResult = (mapped->outputPin > 0 && mapped->outputPin < 49) ? pinOutputStates[mapped->outputPin] : true;
            if (mapped->outputPin > 0 && mapped->outputDurationSec == -1) {
                summary = activeResult ? "تم تشغيل المخرج المرتبط بالمدخل" : "تم إيقاف المخرج المرتبط بالمدخل";
            } else if (mapped->outputPin > 0 && mapped->outputDurationSec > 0) {
                summary = "تم تشغيل المدخل ونبضة المخرج " + String(mapped->outputPin) + " لمدة " + String(mapped->outputDurationSec) + " ث";
            } else {
                summary = "تم تشغيل صوت المدخل بنجاح";
            }
        }
    } else {
        // Unconfigured input pin: toggle virtual test state
        virtualInputStates[pin] = !virtualInputStates[pin];
        activeResult = virtualInputStates[pin];
        summary = activeResult ? "تم تنشيط اختبار المدخل (غير مربوط بعد)" : "تم إيقاف اختبار المدخل";
        LOG_SYS("GPIO", "Manual test input Pin %d -> %s", pin, activeResult ? "ACTIVE" : "IDLE");
    }

    if (outActive) *outActive = activeResult;
    if (outSummary) *outSummary = summary;
    unlockGpio();
    return true;
}
