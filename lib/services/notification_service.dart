import 'dart:convert';
import 'dart:io';
import 'package:flutter/foundation.dart';
import 'package:flutter/material.dart';
import 'package:flutter_local_notifications/flutter_local_notifications.dart';
import 'package:shared_preferences/shared_preferences.dart';
import 'package:timezone/data/latest_all.dart' as tz;
import 'package:timezone/timezone.dart' as tz;

class NotificationPrefs {
  final bool masterEnabled;
  final bool adhanEnabled;
  final bool iqamaEnabled;
  final bool alertsEnabled;
  final bool gpioOutputsEnabled;
  final bool gpioInputsEnabled;
  final bool presenceEnabled;
  final bool systemErrorsEnabled;

  const NotificationPrefs({
    this.masterEnabled = true,
    this.adhanEnabled = true,
    this.iqamaEnabled = true,
    this.alertsEnabled = true,
    this.gpioOutputsEnabled = true,
    this.gpioInputsEnabled = true,
    this.presenceEnabled = true,
    this.systemErrorsEnabled = true,
  });

  NotificationPrefs copyWith({
    bool? masterEnabled,
    bool? adhanEnabled,
    bool? iqamaEnabled,
    bool? alertsEnabled,
    bool? gpioOutputsEnabled,
    bool? gpioInputsEnabled,
    bool? presenceEnabled,
    bool? systemErrorsEnabled,
  }) {
    return NotificationPrefs(
      masterEnabled: masterEnabled ?? this.masterEnabled,
      adhanEnabled: adhanEnabled ?? this.adhanEnabled,
      iqamaEnabled: iqamaEnabled ?? this.iqamaEnabled,
      alertsEnabled: alertsEnabled ?? this.alertsEnabled,
      gpioOutputsEnabled: gpioOutputsEnabled ?? this.gpioOutputsEnabled,
      gpioInputsEnabled: gpioInputsEnabled ?? this.gpioInputsEnabled,
      presenceEnabled: presenceEnabled ?? this.presenceEnabled,
      systemErrorsEnabled: systemErrorsEnabled ?? this.systemErrorsEnabled,
    );
  }

  Map<String, dynamic> toJson() => {
        'masterEnabled': masterEnabled,
        'adhanEnabled': adhanEnabled,
        'iqamaEnabled': iqamaEnabled,
        'alertsEnabled': alertsEnabled,
        'gpioOutputsEnabled': gpioOutputsEnabled,
        'gpioInputsEnabled': gpioInputsEnabled,
        'presenceEnabled': presenceEnabled,
        'systemErrorsEnabled': systemErrorsEnabled,
      };

  factory NotificationPrefs.fromJson(Map<String, dynamic> json) => NotificationPrefs(
        masterEnabled: json['masterEnabled'] ?? true,
        adhanEnabled: json['adhanEnabled'] ?? true,
        iqamaEnabled: json['iqamaEnabled'] ?? true,
        alertsEnabled: json['alertsEnabled'] ?? true,
        gpioOutputsEnabled: json['gpioOutputsEnabled'] ?? true,
        gpioInputsEnabled: json['gpioInputsEnabled'] ?? true,
        presenceEnabled: json['presenceEnabled'] ?? true,
        systemErrorsEnabled: json['systemErrorsEnabled'] ?? true,
      );
}

class NotificationService {
  NotificationService._();
  static final NotificationService instance = NotificationService._();

  final FlutterLocalNotificationsPlugin _notificationsPlugin =
      FlutterLocalNotificationsPlugin();

  bool _isInitialized = false;
  NotificationPrefs _prefs = const NotificationPrefs();
  NotificationPrefs get prefs => _prefs;

  // Channel IDs
  static const String _adhanChannelId = 'adhan_channel';
  static const String _iqamaChannelId = 'iqama_channel';
  static const String _alertsChannelId = 'alerts_channel';
  static const String _gpioOutputsChannelId = 'gpio_outputs_channel';
  static const String _gpioInputsChannelId = 'gpio_inputs_channel';
  static const String _systemEventsChannelId = 'system_events_channel';

  // Cache Keys
  static const String _prefsKey = 'vivo_notification_prefs_v2';
  static const String _cachedPrayersKey = 'cached_prayer_times_for_notif';
  static const String _cachedIqamaKey = 'cached_iqama_config_for_notif';
  static const String _cachedAlertsKey = 'cached_alerts_for_notif';
  static const String _cachedMaghribKey = 'cached_maghrib_for_notif';
  static const String _cachedGpioSchedKey = 'cached_gpio_sched_for_notif';
  static const String _cachedEidModeKey = 'cached_eid_mode_for_notif';

  // Tracked scheduled IDs keys
  static const String _prayerIdsKey = 'sched_ids_prayers_v2';
  static const String _alertIdsKey = 'sched_ids_alerts_v2';
  static const String _maghribIdsKey = 'sched_ids_maghrib_v2';
  static const String _gpioSchedIdsKey = 'sched_ids_gpio_v2';

  // Signatures to avoid redundant cancel/reschedule storms
  String? _lastPrayerSignature;
  String? _lastAlertsSignature;
  String? _lastMaghribSignature;
  String? _lastGpioSchedSignature;

  // Live event monitor state
  String? _seededDeviceIp;
  final List<String> _seenLogSignatures = <String>[];
  final Set<String> _seenLogSet = <String>{};
  int _liveNotifCounter = 50000;
  final Map<String, DateTime> _scheduledMinuteKeys = <String, DateTime>{};

  bool get _supportsScheduled => !kIsWeb && (Platform.isAndroid || Platform.isIOS);
  bool get _supportsAny => !kIsWeb && (Platform.isAndroid || Platform.isIOS || Platform.isWindows);

  Future<void> initialize() async {
    if (_isInitialized) return;
    await _loadPrefs();

    if (!_supportsAny) return;

    try {
      tz.initializeTimeZones();
      _configureLocalTimeZone();

      const AndroidInitializationSettings androidSettings =
          AndroidInitializationSettings('@mipmap/launcher_icon');

      const DarwinInitializationSettings iosSettings =
          DarwinInitializationSettings(
        requestAlertPermission: true,
        requestBadgePermission: true,
        requestSoundPermission: true,
      );

      const WindowsInitializationSettings windowsSettings =
          WindowsInitializationSettings(
        appName: 'VivoSmart',
        appUserModelId: 'Com.VivoSmart.SmartHome',
        guid: 'a8e7f420-3b19-4e92-b107-6c4d5e89a312',
      );

      const InitializationSettings initSettings = InitializationSettings(
        android: androidSettings,
        iOS: iosSettings,
        windows: windowsSettings,
      );

      await _notificationsPlugin.initialize(
        settings: initSettings,
        onDidReceiveNotificationResponse: (NotificationResponse response) {
          debugPrint('Notification clicked: ${response.payload}');
        },
      );

      if (Platform.isAndroid) {
        final androidPlugin = _notificationsPlugin
            .resolvePlatformSpecificImplementation<
                AndroidFlutterLocalNotificationsPlugin>();

        if (androidPlugin != null) {
          await androidPlugin.createNotificationChannel(
            const AndroidNotificationChannel(
              _adhanChannelId,
              'مواقيت الأذان والصلوات',
              description: 'تنبيهات دقيقة عند دخول وقت الصلاة ورفع الأذان',
              importance: Importance.max,
              playSound: true,
              enableVibration: true,
              showBadge: true,
            ),
          );

          await androidPlugin.createNotificationChannel(
            const AndroidNotificationChannel(
              _iqamaChannelId,
              'مواقيت إقامة الصلاة',
              description: 'تنبيهات عند حلول موعد إقامة الصلاة',
              importance: Importance.high,
              playSound: true,
              enableVibration: true,
              showBadge: true,
            ),
          );

          await androidPlugin.createNotificationChannel(
            const AndroidNotificationChannel(
              _alertsChannelId,
              'التنبيهات المجدولة والملفات',
              description: 'إشعارات انطلاق التنبيهات المجدولة وما قبل المغرب وتكبيرات العيد',
              importance: Importance.high,
              playSound: true,
              enableVibration: true,
              showBadge: true,
            ),
          );

          await androidPlugin.createNotificationChannel(
            const AndroidNotificationChannel(
              _gpioOutputsChannelId,
              'المخارج والأجهزة (GPIO Outputs)',
              description: 'إشعارات تشغيل وإيقاف المخارج يدوياً أو تلقائياً أو حسب الجدول',
              importance: Importance.high,
              playSound: true,
              enableVibration: true,
              showBadge: true,
            ),
          );

          await androidPlugin.createNotificationChannel(
            const AndroidNotificationChannel(
              _gpioInputsChannelId,
              'المداخل وإشارات الدخول (GPIO Inputs)',
              description: 'إشعارات فورية عند استلام إشارة دخول أو تفعيل حساس/زر',
              importance: Importance.max,
              playSound: true,
              enableVibration: true,
              showBadge: true,
            ),
          );

          await androidPlugin.createNotificationChannel(
            const AndroidNotificationChannel(
              _systemEventsChannelId,
              'أحداث النظام والحضور',
              description: 'إشعارات الترحيب بالحضور وتنبيهات وأخطاء النظام',
              importance: Importance.high,
              playSound: true,
              enableVibration: true,
              showBadge: true,
            ),
          );
        }
      }

      _isInitialized = true;
      debugPrint('NotificationService initialized successfully.');

      if (_supportsScheduled) {
        await restoreAndScheduleCached();
      }
    } catch (e) {
      debugPrint('Error initializing NotificationService: $e');
    }
  }

  Future<void> _loadPrefs() async {
    try {
      final sp = await SharedPreferences.getInstance();
      final raw = sp.getString(_prefsKey);
      if (raw != null && raw.isNotEmpty) {
        _prefs = NotificationPrefs.fromJson(jsonDecode(raw));
      }
    } catch (_) {}
  }

  Future<void> savePrefs(NotificationPrefs newPrefs) async {
    _prefs = newPrefs;
    try {
      final sp = await SharedPreferences.getInstance();
      await sp.setString(_prefsKey, jsonEncode(newPrefs.toJson()));
    } catch (_) {}

    // Reset signatures and re-apply scheduled notifications immediately
    _lastPrayerSignature = null;
    _lastAlertsSignature = null;
    _lastMaghribSignature = null;
    _lastGpioSchedSignature = null;

    if (!_prefs.masterEnabled) {
      await cancelAllScheduled();
    } else if (_supportsScheduled) {
      await restoreAndScheduleCached(force: true);
    }
  }

  void _configureLocalTimeZone() {
    try {
      final now = DateTime.now();
      final offset = now.timeZoneOffset;
      final offsetMs = offset.inMilliseconds;

      // Prefer fixed Etc/GMT zone when whole hours so DST mismatches never shift alarm times!
      if (offset.inMinutes % 60 == 0) {
        final hours = offset.inHours;
        final etcName = hours == 0
            ? 'Etc/UTC'
            : (hours > 0 ? 'Etc/GMT-$hours' : 'Etc/GMT+${-hours}');
        if (tz.timeZoneDatabase.locations.containsKey(etcName)) {
          tz.setLocalLocation(tz.getLocation(etcName));
          return;
        }
      }

      // Fallback: search common Middle East / matching zones
      const preferred = [
        'Africa/Cairo',
        'Asia/Riyadh',
        'Asia/Dubai',
        'Asia/Kuwait',
        'Asia/Amman',
        'Asia/Baghdad',
        'Asia/Qatar',
        'Asia/Bahrain',
        'Africa/Casablanca',
        'Africa/Tunis',
        'Africa/Algiers',
      ];
      for (final name in preferred) {
        if (tz.timeZoneDatabase.locations.containsKey(name)) {
          final loc = tz.getLocation(name);
          if (loc.currentTimeZone.offset == offsetMs) {
            tz.setLocalLocation(loc);
            return;
          }
        }
      }

      for (final loc in tz.timeZoneDatabase.locations.values) {
        if (loc.currentTimeZone.offset == offsetMs) {
          tz.setLocalLocation(loc);
          return;
        }
      }
    } catch (e) {
      debugPrint('Error matching local timezone: $e');
    }
  }

  Future<void> requestPermissions() async {
    if (kIsWeb) return;
    if (Platform.isAndroid) {
      final androidPlugin = _notificationsPlugin
          .resolvePlatformSpecificImplementation<
              AndroidFlutterLocalNotificationsPlugin>();
      if (androidPlugin != null) {
        final granted = await androidPlugin.requestNotificationsPermission();
        final exactGranted = await androidPlugin.requestExactAlarmsPermission();
        debugPrint('Notification permission: $granted, Exact alarm: $exactGranted');
      }
    } else if (Platform.isIOS) {
      final iosPlugin = _notificationsPlugin
          .resolvePlatformSpecificImplementation<
              IOSFlutterLocalNotificationsPlugin>();
      if (iosPlugin != null) {
        await iosPlugin.requestPermissions(
          alert: true,
          badge: true,
          sound: true,
        );
      }
    }
  }

  Future<int> getPendingCount() async {
    if (!_supportsScheduled) return 0;
    try {
      final pending = await _notificationsPlugin.pendingNotificationRequests();
      return pending.length;
    } catch (_) {
      return 0;
    }
  }

  Future<void> _cancelTrackedIds(String prefKey) async {
    try {
      final sp = await SharedPreferences.getInstance();
      final oldIds = sp.getStringList(prefKey) ?? const [];
      for (final idStr in oldIds) {
        final id = int.tryParse(idStr);
        if (id != null) {
          await _notificationsPlugin.cancel(id: id);
        }
      }
      await sp.setStringList(prefKey, const []);
    } catch (_) {}
  }

  Future<void> _saveTrackedIds(String prefKey, List<int> ids) async {
    try {
      final sp = await SharedPreferences.getInstance();
      await sp.setStringList(prefKey, ids.map((e) => e.toString()).toList());
    } catch (_) {}
  }

  String _todayKey(DateTime now) =>
      '${now.year}-${now.month.toString().padLeft(2, '0')}-${now.day.toString().padLeft(2, '0')}';

  // --- 1. Schedule Prayer & Iqama Notifications (Deduplicated, Accurate) ---
  Future<void> schedulePrayerNotifications({
    required Map<String, String> prayerTimes,
    Map<String, dynamic>? iqamaConfig,
    bool force = false,
  }) async {
    if (!_supportsScheduled) return;
    if (!_isInitialized) await initialize();
    if (prayerTimes.isEmpty) return;

    // Persist cache for offline/boot resilience
    try {
      final sp = await SharedPreferences.getInstance();
      await sp.setString(_cachedPrayersKey, jsonEncode(prayerTimes));
      if (iqamaConfig != null) {
        await sp.setString(_cachedIqamaKey, jsonEncode(iqamaConfig));
      }
    } catch (_) {}

    final now = DateTime.now();
    final sig = '${_todayKey(now)}|${jsonEncode(prayerTimes)}|${jsonEncode(iqamaConfig ?? {})}|${_prefs.masterEnabled}|${_prefs.adhanEnabled}|${_prefs.iqamaEnabled}';
    if (!force && sig == _lastPrayerSignature) return;
    _lastPrayerSignature = sig;

    _configureLocalTimeZone();
    await _cancelTrackedIds(_prayerIdsKey);

    if (!_prefs.masterEnabled || (!_prefs.adhanEnabled && !_prefs.iqamaEnabled)) {
      return;
    }

    final prayerOrder = [
      {'key': 'الفجر', 'name': 'صلاة الفجر', 'index': 0},
      {'key': 'الظهر', 'name': 'صلاة الظهر', 'index': 1},
      {'key': 'العصر', 'name': 'صلاة العصر', 'index': 2},
      {'key': 'المغرب', 'name': 'صلاة المغرب', 'index': 3},
      {'key': 'العشاء', 'name': 'صلاة العشاء', 'index': 4},
    ];

    final scheduledIds = <int>[];

    for (final prayer in prayerOrder) {
      final key = prayer['key'] as String;
      final name = prayer['name'] as String;
      final pIndex = prayer['index'] as int;

      final timeStr = prayerTimes[key];
      if (timeStr == null || !timeStr.contains(':')) continue;

      final parts = timeStr.split(':');
      final hour = int.tryParse(parts[0]) ?? 0;
      final minute = int.tryParse(parts[1]) ?? 0;

      final iqamaEn = iqamaConfig != null &&
          (iqamaConfig['iqama_en_$pIndex'] == 1 ||
              iqamaConfig['iqama_en_$pIndex'] == '1' ||
              iqamaConfig['iqama_en_$pIndex'] == true);
      final iqamaDelay = iqamaConfig != null
          ? (int.tryParse(iqamaConfig['iqama_del_$pIndex']?.toString() ?? '10') ?? 10)
          : 10;

      for (int dayOffset = 0; dayOffset <= 1; dayOffset++) {
        final targetDate = now.add(Duration(days: dayOffset));
        final prayerDateTime =
            DateTime(targetDate.year, targetDate.month, targetDate.day, hour, minute);

        final adhanNotifId = 100 + (dayOffset * 10) + pIndex;
        final iqamaNotifId = 200 + (dayOffset * 10) + pIndex;

        if (_prefs.adhanEnabled && prayerDateTime.isAfter(now)) {
          final tzScheduled = tz.TZDateTime.from(prayerDateTime, tz.local);
          final ok = await _scheduleNotification(
            id: adhanNotifId,
            channelId: _adhanChannelId,
            channelName: 'مواقيت الأذان والصلوات',
            title: '🕌 حان الآن موعد أذان $name',
            body: 'الله أكبر، الله أكبر — موعد أذان $name الآن ($timeStr).',
            scheduledDate: tzScheduled,
            category: AndroidNotificationCategory.alarm,
          );
          if (ok) {
            scheduledIds.add(adhanNotifId);
            _recordScheduledKey('adhan|$key|${_minuteStamp(prayerDateTime)}', prayerDateTime);
          }
        }

        if (_prefs.iqamaEnabled && iqamaEn) {
          final iqamaDateTime = prayerDateTime.add(Duration(minutes: iqamaDelay));
          if (iqamaDateTime.isAfter(now)) {
            final tzIqama = tz.TZDateTime.from(iqamaDateTime, tz.local);
            final iqamaTimeStr =
                '${iqamaDateTime.hour.toString().padLeft(2, '0')}:${iqamaDateTime.minute.toString().padLeft(2, '0')}';
            final ok = await _scheduleNotification(
              id: iqamaNotifId,
              channelId: _iqamaChannelId,
              channelName: 'مواقيت إقامة الصلاة',
              title: '⏱️ حان الآن موعد إقامة $name',
              body: 'قد قامت الصلاة — موعد إقامة $name الآن ($iqamaTimeStr) بعد $iqamaDelay دقيقة من الأذان.',
              scheduledDate: tzIqama,
              category: AndroidNotificationCategory.alarm,
            );
            if (ok) {
              scheduledIds.add(iqamaNotifId);
              _recordScheduledKey('iqama|$key|${_minuteStamp(iqamaDateTime)}', iqamaDateTime);
            }
          }
        }
      }
    }

    await _saveTrackedIds(_prayerIdsKey, scheduledIds);
  }

  // --- 2. Schedule Custom Alerts (Daily, Weekly, Monthly, Specific Date, Prayer Relative, Repeats, Eid Mode) ---
  Future<void> scheduleCustomAlerts(
    List<dynamic> alerts, {
    bool isEidMode = false,
    Map<String, String>? prayerTimesOverride,
    bool force = false,
  }) async {
    if (!_supportsScheduled) return;
    if (!_isInitialized) await initialize();

    try {
      final sp = await SharedPreferences.getInstance();
      await sp.setString(_cachedAlertsKey, jsonEncode(alerts));
      await sp.setBool(_cachedEidModeKey, isEidMode);
    } catch (_) {}

    Map<String, dynamic>? prayerMap = prayerTimesOverride;
    if (prayerMap == null || prayerMap.isEmpty) {
      try {
        final sp = await SharedPreferences.getInstance();
        final pStr = sp.getString(_cachedPrayersKey);
        if (pStr != null) prayerMap = jsonDecode(pStr);
      } catch (_) {}
    }

    final now = DateTime.now();
    final sig = '${_todayKey(now)}|$isEidMode|${jsonEncode(prayerMap ?? {})}|${jsonEncode(alerts)}|${_prefs.masterEnabled}|${_prefs.alertsEnabled}';
    if (!force && sig == _lastAlertsSignature) return;
    _lastAlertsSignature = sig;

    _configureLocalTimeZone();
    await _cancelTrackedIds(_alertIdsKey);

    if (!_prefs.masterEnabled || !_prefs.alertsEnabled) return;

    final scheduledIds = <int>[];
    int nextId = 1000;
    const int maxAlertAlarms = 250; // Stay safely under Android's 500 alarm limit

    for (int i = 0; i < alerts.length && scheduledIds.length < maxAlertAlarms; i++) {
      final alert = alerts[i];
      if (alert is! Map) continue;

      final enabled = alert['enabled'] == true ||
          alert['enabled'] == 1 ||
          alert['enabled'] == '1';
      if (!enabled) continue;

      // Respect Eid Mode matching ESP32 Scheduler.cpp
      final eidOnly = alert['eidOnly'] == true || alert['eidOnly'] == 1 || alert['eidOnly'] == '1';
      final bothModes = alert['bothModes'] == true || alert['bothModes'] == 1 || alert['bothModes'] == '1';
      if (!bothModes) {
        if (eidOnly && !isEidMode) continue;
        if (!eidOnly && isEidMode) continue;
      }

      final name = (alert['name'] ?? 'تنبيه مجدول').toString().trim();
      final type = (alert['type'] ?? 'daily').toString();
      final validFrom = (alert['validFrom'] ?? '').toString().trim();
      final validTo = (alert['validTo'] ?? '').toString().trim();
      final repeatInterval = int.tryParse(alert['repeatInterval']?.toString() ?? '0') ?? 0;
      final endHour = int.tryParse(alert['endHour']?.toString() ?? '-1') ?? -1;
      final endMinute = int.tryParse(alert['endMinute']?.toString() ?? '-1') ?? -1;
      final gpioActive = alert['gpioActive'] == true || alert['gpioActive'] == 1 || alert['gpioActive'] == '1';
      final gpioPin = int.tryParse(alert['gpioPin']?.toString() ?? '0') ?? 0;
      final fileStr = (alert['file'] ?? alert['fileName'] ?? '').toString();

      int baseHour = 0;
      int baseMinute = 0;
      bool hasValidTime = true;

      if (type == 'prayer_relative' || alert['isPrayerRelative'] == true) {
        hasValidTime = false;
        final pIdx = int.tryParse(alert['prayerIndex']?.toString() ?? '0') ?? 0;
        final offsetSeconds = int.tryParse(alert['offsetSeconds']?.toString() ?? '0') ?? 0;
        if (prayerMap != null) {
          const pKeysAr = ['الفجر', 'الظهر', 'العصر', 'المغرب', 'العشاء'];
          const pKeysEn = ['Fajr', 'Dhuhr', 'Asr', 'Maghrib', 'Isha'];
          if (pIdx >= 0 && pIdx < pKeysAr.length) {
            final pTime = (prayerMap[pKeysAr[pIdx]] ?? prayerMap[pKeysEn[pIdx]])?.toString() ?? '';
            if (pTime.contains(':')) {
              final pParts = pTime.split(':');
              final pH = int.tryParse(pParts[0]) ?? 0;
              final pM = int.tryParse(pParts[1]) ?? 0;
              int totalSec = (pH * 3600 + pM * 60) + offsetSeconds;
              while (totalSec < 0) {
                totalSec += 86400;
              }
              totalSec %= 86400;
              baseHour = totalSec ~/ 3600;
              baseMinute = (totalSec % 3600) ~/ 60;
              hasValidTime = true;
            }
          }
        }
        if (!hasValidTime) continue;
      } else {
        if (alert['hour'] != null) {
          baseHour = int.tryParse(alert['hour'].toString()) ?? 0;
          baseMinute = int.tryParse(alert['minute']?.toString() ?? '0') ?? 0;
        } else if (alert['time'] != null) {
          final timeStr = alert['time'].toString();
          if (timeStr.contains(':')) {
            final parts = timeStr.split(':');
            baseHour = int.tryParse(parts[0]) ?? 0;
            baseMinute = int.tryParse(parts[1]) ?? 0;
          }
        }
      }

      final activeDays = _parseActiveDays(alert, type);
      final dayOfMonth = int.tryParse(alert['dayOfMonth']?.toString() ?? '0') ?? 0;
      final specificDate = (alert['specificDate'] ?? '').toString().trim();

      final lookaheadDays = (type == 'specific_date' || type == 'monthly') ? 31 : 7;

      for (int dayOffset = 0; dayOffset < lookaheadDays && scheduledIds.length < maxAlertAlarms; dayOffset++) {
        final targetDate = now.add(Duration(days: dayOffset));
        final dateStr = _todayKey(targetDate);

        // Date range filter (validFrom / validTo)
        if (validFrom.isNotEmpty && dateStr.compareTo(validFrom) < 0) continue;
        if (validTo.isNotEmpty && dateStr.compareTo(validTo) > 0) continue;

        if (!_matchesScheduleDay(
          type: type,
          targetDate: targetDate,
          activeDays: activeDays,
          dayOfMonth: dayOfMonth,
          specificDate: specificDate,
        )) {
          continue;
        }

        // Build trigger timestamps for this day (including repeatInterval if configured)
        final triggerTimes = <DateTime>[];
        final startMinOfDay = baseHour * 60 + baseMinute;
        if (repeatInterval > 0 && dayOffset <= 1) {
          final endMinOfDay = (endHour >= 0 && endMinute >= 0) ? (endHour * 60 + endMinute) : 1439;
          int curMin = startMinOfDay;
          int repeatCount = 0;
          while (curMin <= endMinOfDay && repeatCount < 16) {
            final dt = DateTime(targetDate.year, targetDate.month, targetDate.day, curMin ~/ 60, curMin % 60);
            if (dt.isAfter(now)) {
              triggerTimes.add(dt);
              repeatCount++;
            }
            curMin += repeatInterval;
          }
        } else {
          final dt = DateTime(targetDate.year, targetDate.month, targetDate.day, baseHour, baseMinute);
          if (dt.isAfter(now)) {
            triggerTimes.add(dt);
          }
        }

        for (final alertDateTime in triggerTimes) {
          if (scheduledIds.length >= maxAlertAlarms || nextId >= 2999) break;
          final timeStr =
              '${alertDateTime.hour.toString().padLeft(2, '0')}:${alertDateTime.minute.toString().padLeft(2, '0')}';

          final isRadio = fileStr.startsWith('http://') || fileStr.startsWith('https://');
          final buffer = StringBuffer('موعد انطلاق التنبيه الساعة $timeStr');
          if (isRadio) {
            buffer.write(' • بث إذاعي مباشر');
          } else if (fileStr.isNotEmpty) {
            final shortFile = fileStr.contains('/') ? fileStr.split('/').last : fileStr;
            buffer.write(' • $shortFile');
          }
          if (gpioActive && gpioPin > 0) {
            buffer.write(' • تشغيل المخرج $gpioPin');
          }

          final id = nextId++;
          final ok = await _scheduleNotification(
            id: id,
            channelId: _alertsChannelId,
            channelName: 'التنبيهات المجدولة والملفات',
            title: '⏰ انطلاق تنبيه: $name',
            body: buffer.toString(),
            scheduledDate: tz.TZDateTime.from(alertDateTime, tz.local),
            category: AndroidNotificationCategory.alarm,
          );
          if (ok) {
            scheduledIds.add(id);
            _recordScheduledKey('alert|$name|${_minuteStamp(alertDateTime)}', alertDateTime);
          }
        }
      }
    }

    await _saveTrackedIds(_alertIdsKey, scheduledIds);
  }

  // --- 3. Schedule Pre-Maghrib Alerts ---
  Future<void> scheduleMaghribAlerts({
    required Map<String, dynamic> maghribConfig,
    Map<String, String>? prayerTimesOverride,
    bool isEidMode = false,
    bool force = false,
  }) async {
    if (!_supportsScheduled) return;
    if (!_isInitialized) await initialize();

    try {
      final sp = await SharedPreferences.getInstance();
      await sp.setString(_cachedMaghribKey, jsonEncode(maghribConfig));
    } catch (_) {}

    Map<String, dynamic>? prayerMap = prayerTimesOverride;
    if (prayerMap == null || prayerMap.isEmpty) {
      try {
        final sp = await SharedPreferences.getInstance();
        final pStr = sp.getString(_cachedPrayersKey);
        if (pStr != null) prayerMap = jsonDecode(pStr);
      } catch (_) {}
    }

    final now = DateTime.now();
    final maghribTimeStr = (prayerMap?['المغرب'] ?? prayerMap?['Maghrib'] ?? '').toString();
    final sig = '${_todayKey(now)}|$isEidMode|$maghribTimeStr|${jsonEncode(maghribConfig)}|${_prefs.masterEnabled}|${_prefs.alertsEnabled}';
    if (!force && sig == _lastMaghribSignature) return;
    _lastMaghribSignature = sig;

    _configureLocalTimeZone();
    await _cancelTrackedIds(_maghribIdsKey);

    if (!_prefs.masterEnabled || !_prefs.alertsEnabled || isEidMode) return;
    if (!maghribTimeStr.contains(':')) return;

    final parts = maghribTimeStr.split(':');
    final mH = int.tryParse(parts[0]) ?? 18;
    final mM = int.tryParse(parts[1]) ?? 0;
    final offsetMin = int.tryParse(maghribConfig['offset']?.toString() ?? '1') ?? 1;
    final offsetSec = int.tryParse(maghribConfig['offsetSec']?.toString() ?? '') ?? (offsetMin * 60);
    final alerts = (maghribConfig['alerts'] is List) ? (maghribConfig['alerts'] as List) : const [];

    final scheduledIds = <int>[];
    for (int dayOffset = 0; dayOffset < 7; dayOffset++) {
      final targetDate = now.add(Duration(days: dayOffset));
      final wday = targetDate.weekday % 7; // 0=Sunday..6=Saturday

      Map<String, dynamic>? dayCfg;
      for (final a in alerts) {
        if (a is Map && int.tryParse(a['day']?.toString() ?? '-1') == wday) {
          dayCfg = Map<String, dynamic>.from(a);
          break;
        }
      }
      if (dayCfg == null) continue;
      final enabled = dayCfg['enabled'] == true || dayCfg['enabled'] == 1 || dayCfg['enabled'] == '1';
      final file = (dayCfg['file'] ?? '').toString().trim();
      if (!enabled || file.isEmpty) continue;

      final durSec = int.tryParse(dayCfg['duration']?.toString() ?? '0') ?? 0;
      final loopSec = int.tryParse(dayCfg['loop']?.toString() ?? '0') ?? 0;
      final playSec = loopSec > 0 ? loopSec : durSec;
      final totalLeadSec = offsetSec + playSec;
      final triggerDt = DateTime(targetDate.year, targetDate.month, targetDate.day, mH, mM)
          .subtract(Duration(seconds: totalLeadSec));
      if (!triggerDt.isAfter(now)) continue;

      final id = 300 + dayOffset;
      final tStr = '${triggerDt.hour.toString().padLeft(2, '0')}:${triggerDt.minute.toString().padLeft(2, '0')}';
      final ok = await _scheduleNotification(
        id: id,
        channelId: _alertsChannelId,
        channelName: 'التنبيهات المجدولة والملفات',
        title: '🌇 تنبيه ما قبل المغرب',
        body: 'حان موعد تشغيل تنبيه ما قبل صلاة المغرب ($tStr).',
        scheduledDate: tz.TZDateTime.from(triggerDt, tz.local),
        category: AndroidNotificationCategory.alarm,
      );
      if (ok) {
        scheduledIds.add(id);
        _recordScheduledKey('maghrib|${_minuteStamp(triggerDt)}', triggerDt);
      }
    }

    await _saveTrackedIds(_maghribIdsKey, scheduledIds);
  }

  // --- 4. Schedule GPIO Output Schedules (Start & End Times) ---
  Future<void> scheduleGpioSchedules(
    List<dynamic> schedules, {
    bool force = false,
  }) async {
    if (!_supportsScheduled) return;
    if (!_isInitialized) await initialize();

    try {
      final sp = await SharedPreferences.getInstance();
      await sp.setString(_cachedGpioSchedKey, jsonEncode(schedules));
    } catch (_) {}

    final now = DateTime.now();
    final sig = '${_todayKey(now)}|${jsonEncode(schedules)}|${_prefs.masterEnabled}|${_prefs.gpioOutputsEnabled}';
    if (!force && sig == _lastGpioSchedSignature) return;
    _lastGpioSchedSignature = sig;

    _configureLocalTimeZone();
    await _cancelTrackedIds(_gpioSchedIdsKey);

    if (!_prefs.masterEnabled || !_prefs.gpioOutputsEnabled) return;

    final scheduledIds = <int>[];
    int nextId = 3000;
    const int maxGpioAlarms = 100;

    for (int i = 0; i < schedules.length && scheduledIds.length < maxGpioAlarms; i++) {
      final s = schedules[i];
      if (s is! Map) continue;

      final enabled = s['enabled'] == true || s['enabled'] == 1 || s['enabled'] == '1';
      if (!enabled) continue;

      final name = (s['name'] ?? 'جدول مخرج').toString().trim();
      final pin = int.tryParse(s['pin']?.toString() ?? '0') ?? 0;
      final targetOn = s['state'] == true || s['state'] == 1 || s['state'] == '1';
      final mode = _translateGpioMode((s['mode'] ?? 'continuous').toString());
      final type = (s['type'] ?? 'daily').toString();
      final startHour = int.tryParse(s['startHour']?.toString() ?? '0') ?? 0;
      final startMin = int.tryParse(s['startMin']?.toString() ?? '0') ?? 0;
      final endHour = int.tryParse(s['endHour']?.toString() ?? '-1') ?? -1;
      final endMin = int.tryParse(s['endMin']?.toString() ?? '-1') ?? -1;
      final activeDays = _parseActiveDays(s, type);
      final dayOfMonth = int.tryParse(s['dayOfMonth']?.toString() ?? '0') ?? 0;
      final specificDate = (s['specificDate'] ?? '').toString().trim();

      final lookaheadDays = (type == 'specific_date' || type == 'monthly') ? 31 : 7;

      for (int dayOffset = 0; dayOffset < lookaheadDays && scheduledIds.length < maxGpioAlarms; dayOffset++) {
        final targetDate = now.add(Duration(days: dayOffset));
        if (!_matchesScheduleDay(
          type: type,
          targetDate: targetDate,
          activeDays: activeDays,
          dayOfMonth: dayOfMonth,
          specificDate: specificDate,
        )) {
          continue;
        }

        // Start trigger
        final startDt = DateTime(targetDate.year, targetDate.month, targetDate.day, startHour, startMin);
        if (startDt.isAfter(now) && nextId < 4999) {
          final tStr = '${startHour.toString().padLeft(2, '0')}:${startMin.toString().padLeft(2, '0')}';
          final id = nextId++;
          final ok = await _scheduleNotification(
            id: id,
            channelId: _gpioOutputsChannelId,
            channelName: 'المخارج والأجهزة (GPIO Outputs)',
            title: targetOn ? '⚡ تشغيل مخرج مجدول: $name' : '🔌 إيقاف مخرج مجدول: $name',
            body: 'المخرج رقم $pin • الحالة: ${targetOn ? 'تشغيل ($mode)' : 'إيقاف'} • الساعة $tStr',
            scheduledDate: tz.TZDateTime.from(startDt, tz.local),
            category: AndroidNotificationCategory.event,
          );
          if (ok) {
            scheduledIds.add(id);
            _recordScheduledKey('gpio_sched|$pin|start|${_minuteStamp(startDt)}', startDt);
          }
        }

        // End trigger (if configured)
        if (endHour >= 0 && endMin >= 0 && nextId < 4999 && scheduledIds.length < maxGpioAlarms) {
          var endDt = DateTime(targetDate.year, targetDate.month, targetDate.day, endHour, endMin);
          if (!endDt.isAfter(startDt)) {
            endDt = endDt.add(const Duration(days: 1));
          }
          if (endDt.isAfter(now)) {
            final tStr = '${endHour.toString().padLeft(2, '0')}:${endMin.toString().padLeft(2, '0')}';
            final id = nextId++;
            final ok = await _scheduleNotification(
              id: id,
              channelId: _gpioOutputsChannelId,
              channelName: 'المخارج والأجهزة (GPIO Outputs)',
              title: '🔌 انتهاء وقت المخرج: $name',
              body: 'انتهت فترة تشغيل المخرج رقم $pin الساعة $tStr.',
              scheduledDate: tz.TZDateTime.from(endDt, tz.local),
              category: AndroidNotificationCategory.event,
            );
            if (ok) {
              scheduledIds.add(id);
              _recordScheduledKey('gpio_sched|$pin|end|${_minuteStamp(endDt)}', endDt);
            }
          }
        }
      }
    }

    await _saveTrackedIds(_gpioSchedIdsKey, scheduledIds);
  }

  // --- 5. Live Real-Time Event Processor (from ESP32 /api/logs) ---
  void resetLiveMonitor() {
    _seededDeviceIp = null;
    _seenLogSignatures.clear();
    _seenLogSet.clear();
  }

  Future<void> processDeviceLogs({
    required String deviceIp,
    required List<dynamic> logs,
    Map<String, dynamic>? gpioMappings,
  }) async {
    if (!_supportsAny || logs.isEmpty) return;
    if (!_isInitialized) await initialize();

    // First poll for this device: seed existing logs so we never spam historical entries
    if (_seededDeviceIp != deviceIp) {
      _seededDeviceIp = deviceIp;
      _seenLogSignatures.clear();
      _seenLogSet.clear();
      for (final entry in logs) {
        if (entry is Map) {
          final sig = _logSignature(entry);
          _rememberLogSignature(sig);
        }
      }
      return;
    }

    if (!_prefs.masterEnabled) {
      for (final entry in logs) {
        if (entry is Map) _rememberLogSignature(_logSignature(entry));
      }
      return;
    }

    // Build pin->friendly name maps from gpioMappings
    final inputNames = <int, String>{};
    final outputNames = <int, String>{};
    if (gpioMappings != null) {
      final inputs = gpioMappings['inputs'];
      if (inputs is List) {
        for (final item in inputs) {
          if (item is Map) {
            final pin = int.tryParse(item['pin']?.toString() ?? '') ?? -1;
            final name = (item['name'] ?? '').toString().trim();
            if (pin >= 0 && name.isNotEmpty) inputNames[pin] = name;
          }
        }
      }
      final outputs = gpioMappings['outputs'];
      if (outputs is List) {
        for (final item in outputs) {
          if (item is Map) {
            final pin = int.tryParse(item['pin']?.toString() ?? '') ?? -1;
            final name = (item['name'] ?? item['alertFile'] ?? '').toString().trim();
            if (pin >= 0 && name.isNotEmpty) outputNames[pin] = name;
          }
        }
      }
    }

    // Process chronologically (oldest new entry -> newest new entry)
    final newEntries = <Map<String, dynamic>>[];
    for (final raw in logs) {
      if (raw is! Map) continue;
      final entry = Map<String, dynamic>.from(raw);
      final sig = _logSignature(entry);
      if (!_seenLogSet.contains(sig)) {
        _rememberLogSignature(sig);
        newEntries.add(entry);
      }
    }

    if (newEntries.isEmpty) return;

    // /api/logs returns newest-first or oldest-first; sort by uptime ascending to fire in order
    newEntries.sort((a, b) {
      final ua = int.tryParse(a['uptime']?.toString() ?? '0') ?? 0;
      final ub = int.tryParse(b['uptime']?.toString() ?? '0') ?? 0;
      return ua.compareTo(ub);
    });

    for (final entry in newEntries) {
      await _notifyFromLogEntry(entry, inputNames: inputNames, outputNames: outputNames);
    }
  }

  Future<void> _notifyFromLogEntry(
    Map<String, dynamic> entry, {
    required Map<int, String> inputNames,
    required Map<int, String> outputNames,
  }) async {
    final level = (entry['level'] ?? '').toString().toUpperCase();
    final cat = (entry['category'] ?? '').toString().toUpperCase();
    final msg = (entry['message'] ?? '').toString();
    final ts = (entry['timestamp'] ?? '').toString();
    final timeOnly = ts.contains(' ') ? ts.split(' ').last : ts;

    // 1. GPIO INPUT EVENTS (إشارة دخول)
    if (cat == 'GPIO' &&
        (msg.startsWith('Input pin ') ||
            msg.startsWith('Manual virtual input ') ||
            msg.startsWith('Manual test input ') ||
            msg.startsWith('Manual test mapped-empty input '))) {
      if (!_prefs.gpioInputsEnabled) return;

      final pinMatch = RegExp(r'[Pp]in\s+(\d+)').firstMatch(msg);
      final pin = pinMatch != null ? int.tryParse(pinMatch.group(1)!) : null;
      final parenMatch = RegExp(r'\(([^)]+)\)\s*$').firstMatch(msg);
      final inlineName = parenMatch?.group(1)?.trim() ?? '';
      final friendlyName = (pin != null && inputNames[pin] != null)
          ? inputNames[pin]!
          : (inlineName.isNotEmpty && inlineName != 'ON' && inlineName != 'OFF' ? inlineName : '');

      final isManual = msg.contains('[يدوي]') || msg.startsWith('Manual ');
      final pinLabel = pin != null
          ? (friendlyName.isNotEmpty ? '$friendlyName (مدخل $pin)' : 'مدخل رقم $pin')
          : 'مدخل GPIO';

      String title = '🚪 إشارة دخول: $pinLabel';
      String body = isManual
          ? 'تم تفعيل المدخل يدوياً الساعة $timeOnly.'
          : 'تم استلام إشارة دخول فعلية على الجهاز الساعة $timeOnly.';

      if (msg.contains('Manual virtual input OFF')) {
        title = '🚪 إيقاف مدخل افتراضي: $pinLabel';
        body = 'تم إيقاف الإشارة الافتراضية الساعة $timeOnly.';
      } else if (msg.contains('-> Out ')) {
        final outMatch = RegExp(r'-> Out (\d+)').firstMatch(msg);
        if (outMatch != null) {
          body = 'تم ربط الإشارة بالمخرج رقم ${outMatch.group(1)} الساعة $timeOnly.';
        }
      }

      await showImmediateNotification(
        channelId: _gpioInputsChannelId,
        channelName: 'المداخل وإشارات الدخول (GPIO Inputs)',
        title: title,
        body: body,
        color: const Color(0xFFFF9F0A),
      );
      return;
    }

    // 2. GPIO OUTPUT EVENTS (تشغيل / إيقاف مخرج)
    if (cat == 'GPIO') {
      if (!_prefs.gpioOutputsEnabled) return;

      final pinMatch = RegExp(r'[Pp]in[=\s]+(\d+)').firstMatch(msg);
      final pin = pinMatch != null ? int.tryParse(pinMatch.group(1)!) : null;
      final outFriendly = (pin != null && outputNames[pin] != null) ? ' (${outputNames[pin]})' : '';
      final pinText = pin != null ? 'المخرج $pin$outFriendly' : 'مخرج GPIO';

      if (msg.startsWith('Alert mapping triggered:')) {
        final alertMatch = RegExp(r'\[alert=([^\]]+)\]').firstMatch(msg);
        final durMatch = RegExp(r'for (\d+)s').firstMatch(msg);
        final modeMatch = RegExp(r'Pin \d+ \(([^)]+)\)').firstMatch(msg);
        final alertName = alertMatch?.group(1) ?? '';
        final durText = durMatch != null ? ' لمدة ${durMatch.group(1)} ثانية' : '';
        final modeText = modeMatch != null ? ' (${_translateGpioMode(modeMatch.group(1)!)})' : '';
        await showImmediateNotification(
          channelId: _gpioOutputsChannelId,
          channelName: 'المخارج والأجهزة (GPIO Outputs)',
          title: '⚡ تشغيل مخرج مع تنبيه: $pinText',
          body: 'انطلق $pinText$modeText$durText${alertName.isNotEmpty ? ' مع "$alertName"' : ''} • $timeOnly',
          color: const Color(0xFF00F2FE),
        );
        return;
      }

      if (msg.startsWith('GPIO Schedule activated:')) {
        final schedNameMatch = RegExp(r'GPIO Schedule activated:\s*([^(]+)\(').firstMatch(msg);
        final stateMatch = RegExp(r'State=(ON|OFF)').firstMatch(msg);
        final modeMatch = RegExp(r'Mode=([^)]+)').firstMatch(msg);
        final sName = schedNameMatch?.group(1)?.trim() ?? pinText;
        final isOn = (stateMatch?.group(1) ?? 'ON') == 'ON';
        final modeText = modeMatch != null ? _translateGpioMode(modeMatch.group(1)!) : '';
        if (pin != null && _wasJustScheduled('gpio_sched|$pin|start')) return;

        await showImmediateNotification(
          channelId: _gpioOutputsChannelId,
          channelName: 'المخارج والأجهزة (GPIO Outputs)',
          title: isOn ? '⚡ تشغيل مخرج مجدول: $sName' : '🔌 إيقاف مخرج مجدول: $sName',
          body: '$pinText • ${isOn ? 'تم التشغيل ($modeText)' : 'تم الإيقاف'} • $timeOnly',
          color: isOn ? const Color(0xFF00F2FE) : Colors.blueGrey,
        );
        return;
      }

      if (msg.startsWith('GPIO Schedule window ended:')) {
        final schedNameMatch = RegExp(r'GPIO Schedule window ended:\s*([^(]+)\(').firstMatch(msg);
        final sName = schedNameMatch?.group(1)?.trim() ?? pinText;
        if (pin != null && _wasJustScheduled('gpio_sched|$pin|end')) return;

        await showImmediateNotification(
          channelId: _gpioOutputsChannelId,
          channelName: 'المخارج والأجهزة (GPIO Outputs)',
          title: '🔌 إيقاف مخرج مجدول: $sName',
          body: 'انتهت فترة تشغيل $pinText • $timeOnly',
          color: Colors.blueGrey,
        );
        return;
      }

      if (msg.startsWith('Manual control:') || msg.startsWith('Manual toggle:')) {
        final isOn = msg.contains('-> ON');
        final modeMatch = RegExp(r'-> ON \(([^)]+)\)').firstMatch(msg);
        final modeText = modeMatch != null ? ' (${_translateGpioMode(modeMatch.group(1)!)})' : '';
        await showImmediateNotification(
          channelId: _gpioOutputsChannelId,
          channelName: 'المخارج والأجهزة (GPIO Outputs)',
          title: isOn ? '⚡ تم تشغيل $pinText' : '🔌 تم إيقاف $pinText',
          body: '${isOn ? 'تشغيل يدوي$modeText' : 'إيقاف يدوي'} على الجهاز الساعة $timeOnly.',
          color: isOn ? const Color(0xFF00F2FE) : Colors.blueGrey,
        );
        return;
      }
    }

    // 3. SCHEDULED ALERTS (انطلاق / إيقاف تنبيه)
    if (cat == 'SCHEDULER') {
      if (!_prefs.alertsEnabled) return;

      if (msg.startsWith('Triggering alert:')) {
        final nameMatch = RegExp(r"Triggering alert:\s*'([^']+)'").firstMatch(msg);
        final fileMatch = RegExp(r'file:\s*([^,]+)').firstMatch(msg);
        final volMatch = RegExp(r'vol:\s*(\d+)').firstMatch(msg);
        final name = nameMatch?.group(1)?.trim() ?? 'تنبيه مجدول';
        if (_wasJustScheduled('alert|$name')) return;

        final file = fileMatch?.group(1)?.trim() ?? '';
        final shortFile = file.startsWith('http')
            ? 'بث راديو مباشر'
            : (file.contains('/') ? file.split('/').last : file);
        final vol = volMatch?.group(1);
        await showImmediateNotification(
          channelId: _alertsChannelId,
          channelName: 'التنبيهات المجدولة والملفات',
          title: '⏰ انطلاق تنبيه: $name',
          body: 'جاري التشغيل الآن${shortFile.isNotEmpty ? ' ($shortFile)' : ''}${vol != null ? ' • الصوت: $vol' : ''} • $timeOnly',
          color: const Color(0xFF8E44AD),
        );
        return;
      }

      if (msg.startsWith('Stopping alert ')) {
        final nameMatch = RegExp(r"Stopping alert '([^']+)'").firstMatch(msg);
        final name = nameMatch?.group(1)?.trim() ?? 'تنبيه مجدول';
        await showImmediateNotification(
          channelId: _alertsChannelId,
          channelName: 'التنبيهات المجدولة والملفات',
          title: '⏹️ انتهاء تنبيه: $name',
          body: 'توقف التنبيه تلقائياً عند وقت النهاية المحدد ($timeOnly).',
          color: Colors.blueGrey,
        );
        return;
      }
    }

    // 4. PRAYER (Adhan & Iqama live confirmation — fires on Windows or if not already fired by local alarm)
    if (cat == 'PRAYER') {
      if (msg.startsWith('Triggering Adhan play command for:')) {
        if (!_prefs.adhanEnabled) return;
        final pMatch = RegExp(r'for:\s*([^,]+)').firstMatch(msg);
        final prayerName = pMatch?.group(1)?.trim() ?? 'الصلاة';
        if (_wasJustScheduled('adhan|$prayerName')) return;

        await showImmediateNotification(
          channelId: _adhanChannelId,
          channelName: 'مواقيت الأذان والصلوات',
          title: '🕌 حان الآن أذان $prayerName',
          body: 'بدأ الجهاز الآن في رفع أذان $prayerName ($timeOnly).',
          color: const Color(0xFFF1C40F),
        );
        return;
      }

      if (msg.startsWith('Triggering Iqama play command for:')) {
        if (!_prefs.iqamaEnabled) return;
        final pMatch = RegExp(r'for:\s*([^,]+)').firstMatch(msg);
        final prayerName = pMatch?.group(1)?.trim() ?? 'الصلاة';
        if (_wasJustScheduled('iqama|$prayerName')) return;

        await showImmediateNotification(
          channelId: _iqamaChannelId,
          channelName: 'مواقيت إقامة الصلاة',
          title: '⏱️ حان الآن إقامة $prayerName',
          body: 'بدأ الجهاز الآن في تشغيل إقامة $prayerName ($timeOnly).',
          color: const Color(0xFF00F2FE),
        );
        return;
      }
    }

    // 5. MAGHRIB & EID
    if (cat == 'MAGHRIB' && msg.startsWith('Triggering ')) {
      if (!_prefs.alertsEnabled) return;
      if (_wasJustScheduled('maghrib')) return;
      final isRadio = msg.contains('live radio');
      await showImmediateNotification(
        channelId: _alertsChannelId,
        channelName: 'التنبيهات المجدولة والملفات',
        title: '🌇 انطلاق تنبيه ما قبل المغرب',
        body: isRadio
            ? 'بدأ الجهاز الآن تشغيل البث الإذاعي المباشر قبل المغرب ($timeOnly).'
            : 'بدأ الجهاز الآن تشغيل تنبيه ما قبل صلاة المغرب ($timeOnly).',
        color: const Color(0xFFE67E22),
      );
      return;
    }

    if (cat == 'EID') {
      if (!_prefs.alertsEnabled) return;
      if (msg.startsWith('Triggering Eid Takbeerat')) {
        await showImmediateNotification(
          channelId: _alertsChannelId,
          channelName: 'التنبيهات المجدولة والملفات',
          title: '🌙 انطلاق تكبيرات العيد',
          body: 'بدأ الجهاز الآن تشغيل تكبيرات العيد ($timeOnly).',
          color: const Color(0xFFF1C40F),
        );
        return;
      }
      if (msg.startsWith('Eid Mode automatically activated')) {
        await showImmediateNotification(
          channelId: _systemEventsChannelId,
          channelName: 'أحداث النظام والحضور',
          title: '🎉 تم تفعيل وضع العيد تلقائياً',
          body: msg.replaceFirst('Eid Mode automatically activated for:', 'المناسبة:').trim(),
          color: const Color(0xFFF1C40F),
        );
        return;
      }
    }

    // 6. PRESENCE / WELCOME
    if (cat == 'PRESENCE') {
      if (!_prefs.presenceEnabled) return;
      if (msg.startsWith('Welcome triggered for ')) {
        final whoMatch = RegExp(r'Welcome triggered for ([^(:]+)').firstMatch(msg);
        final who = whoMatch?.group(1)?.trim() ?? 'جهاز مسجل';
        await showImmediateNotification(
          channelId: _systemEventsChannelId,
          channelName: 'أحداث النظام والحضور',
          title: '👋 ترحيب بالحضور: $who',
          body: 'تم رصد حضور $who وتشغيل رسالة الترحيب الساعة $timeOnly.',
          color: Colors.greenAccent,
        );
        return;
      }
      if (msg.startsWith('Device ') && msg.contains('departed')) {
        final whoMatch = RegExp(r'Device ([^(:]+)').firstMatch(msg);
        final who = whoMatch?.group(1)?.trim() ?? 'جهاز مسجل';
        await showImmediateNotification(
          channelId: _systemEventsChannelId,
          channelName: 'أحداث النظام والحضور',
          title: '🚶 مغادرة: $who',
          body: 'غادر الجهاز $who نطاق المنزل الساعة $timeOnly.',
          color: Colors.white70,
        );
        return;
      }
    }

    // 7. SYSTEM ERRORS
    if (level == 'ERROR' && _prefs.systemErrorsEnabled) {
      await showImmediateNotification(
        channelId: _systemEventsChannelId,
        channelName: 'أحداث النظام والحضور',
        title: '⚠️ تنبيه خطأ في الجهاز ($cat)',
        body: '$msg • $timeOnly',
        color: Colors.redAccent,
      );
    }
  }

  Future<void> showImmediateNotification({
    required String channelId,
    required String channelName,
    required String title,
    required String body,
    Color color = const Color(0xFF00F2FE),
    String? payload,
  }) async {
    if (!_supportsAny) return;
    if (!_isInitialized) await initialize();

    try {
      final id = _liveNotifCounter++;
      if (_liveNotifCounter > 59999) _liveNotifCounter = 50000;

      final androidDetails = AndroidNotificationDetails(
        channelId,
        channelName,
        channelDescription: channelName,
        importance: channelId == _gpioInputsChannelId || channelId == _adhanChannelId
            ? Importance.max
            : Importance.high,
        priority: Priority.high,
        ticker: title,
        styleInformation: BigTextStyleInformation(
          body,
          contentTitle: title,
          summaryText: 'VivoSmart',
        ),
        icon: '@mipmap/launcher_icon',
        color: color,
        visibility: NotificationVisibility.public,
        playSound: true,
        enableVibration: true,
        vibrationPattern: Int64List.fromList([0, 350, 180, 350]),
      );

      final notifDetails = NotificationDetails(
        android: androidDetails,
        iOS: const DarwinNotificationDetails(
          presentAlert: true,
          presentBadge: true,
          presentSound: true,
        ),
        windows: const WindowsNotificationDetails(),
      );

      await _notificationsPlugin.show(
        id: id,
        title: title,
        body: body,
        notificationDetails: notifDetails,
        payload: payload,
      );
    } catch (e) {
      debugPrint('Error showing immediate notification: $e');
    }
  }

  Future<void> showTestNotification() async {
    await showImmediateNotification(
      channelId: _alertsChannelId,
      channelName: 'التنبيهات المجدولة والملفات',
      title: '🔔 اختبار إشعارات VivoSmart',
      body: 'نظام الإشعارات المطور يعمل بدقة للتنبيهات والأذان والمداخل والمخارج!',
      color: const Color(0xFF00F2FE),
    );
  }

  Future<bool> _scheduleNotification({
    required int id,
    required String channelId,
    required String channelName,
    required String title,
    required String body,
    required tz.TZDateTime scheduledDate,
    AndroidNotificationCategory category = AndroidNotificationCategory.alarm,
  }) async {
    try {
      final androidDetails = AndroidNotificationDetails(
        channelId,
        channelName,
        channelDescription: 'تنبيهات تلقائية مجدولة من تطبيق VivoSmart',
        importance: Importance.max,
        priority: Priority.high,
        ticker: title,
        styleInformation: BigTextStyleInformation(
          body,
          contentTitle: title,
          summaryText: 'VivoSmart',
        ),
        icon: '@mipmap/launcher_icon',
        color: const Color(0xFF00F2FE),
        category: category,
        visibility: NotificationVisibility.public,
        playSound: true,
        enableVibration: true,
        vibrationPattern: Int64List.fromList([0, 450, 220, 450]),
      );

      final notifDetails = NotificationDetails(
        android: androidDetails,
        iOS: const DarwinNotificationDetails(
          presentAlert: true,
          presentBadge: true,
          presentSound: true,
        ),
      );

      await _notificationsPlugin.zonedSchedule(
        id: id,
        title: title,
        body: body,
        scheduledDate: scheduledDate,
        notificationDetails: notifDetails,
        androidScheduleMode: AndroidScheduleMode.exactAllowWhileIdle,
      );
      return true;
    } catch (e) {
      debugPrint('Error scheduling notification $id: $e');
      return false;
    }
  }

  // --- Helpers ---
  String _logSignature(Map entry) =>
      '${entry['timestamp'] ?? ''}|${entry['uptime'] ?? ''}|${entry['category'] ?? ''}|${entry['message'] ?? ''}';

  void _rememberLogSignature(String sig) {
    if (_seenLogSet.add(sig)) {
      _seenLogSignatures.add(sig);
      if (_seenLogSignatures.length > 300) {
        final removed = _seenLogSignatures.removeAt(0);
        _seenLogSet.remove(removed);
      }
    }
  }

  String _minuteStamp(DateTime dt) =>
      '${dt.year}-${dt.month}-${dt.day} ${dt.hour}:${dt.minute}';

  void _recordScheduledKey(String key, DateTime when) {
    _scheduledMinuteKeys[key] = when;
    if (_scheduledMinuteKeys.length > 400) {
      final cutoff = DateTime.now().subtract(const Duration(hours: 2));
      _scheduledMinuteKeys.removeWhere((_, v) => v.isBefore(cutoff));
    }
  }

  bool _wasJustScheduled(String prefix) {
    // Only deduplicate on Android/iOS where exact local alarms actually fire; Windows always shows live notifications
    if (!_supportsScheduled) return false;
    final now = DateTime.now();
    for (final entry in _scheduledMinuteKeys.entries) {
      if (entry.key.startsWith(prefix)) {
        final diffSec = now.difference(entry.value).inSeconds.abs();
        if (diffSec <= 90) return true;
      }
    }
    return false;
  }

  String _translateGpioMode(String mode) {
    switch (mode.toLowerCase().trim()) {
      case 'continuous':
        return 'مستمر';
      case 'pulse':
        return 'نبضة';
      case 'blink':
        return 'وميض';
      case 'momentary':
        return 'لحظي';
      default:
        return mode;
    }
  }

  List<int> _parseActiveDays(Map item, String type) {
    final activeDays = <int>[];
    if (item['dayOfWeek'] != null) {
      final int dow = int.tryParse(item['dayOfWeek'].toString()) ?? -1;
      if (dow >= 128) {
        final int mask = dow & 0x7F;
        for (int d = 0; d < 7; d++) {
          if ((mask & (1 << d)) != 0) activeDays.add(d);
        }
      } else if (dow >= 0 && dow <= 6) {
        activeDays.add(dow);
      } else if (dow > 6) {
        for (int d = 0; d < 7; d++) {
          if ((dow & (1 << d)) != 0) activeDays.add(d);
        }
      }
    } else if (item['days'] is List) {
      for (final e in (item['days'] as List)) {
        final d = int.tryParse(e.toString());
        if (d != null) activeDays.add(d);
      }
    } else if (item['days'] is String) {
      for (final s in item['days'].toString().split(',')) {
        final d = int.tryParse(s.trim());
        if (d != null) activeDays.add(d);
      }
    }

    if (activeDays.isEmpty && (type == 'daily' || type == 'prayer_relative')) {
      return [0, 1, 2, 3, 4, 5, 6];
    }
    return activeDays;
  }

  bool _matchesScheduleDay({
    required String type,
    required DateTime targetDate,
    required List<int> activeDays,
    required int dayOfMonth,
    required String specificDate,
  }) {
    if (type == 'specific_date') {
      return specificDate.isNotEmpty && _todayKey(targetDate) == specificDate;
    }
    if (type == 'monthly') {
      return dayOfMonth > 0 && targetDate.day == dayOfMonth;
    }
    if (type == 'weekly') {
      if (activeDays.isEmpty) return false;
      final weekdayZeroBased = targetDate.weekday % 7; // Sunday=0..Saturday=6
      return activeDays.contains(weekdayZeroBased);
    }
    // daily / prayer_relative
    if (activeDays.isEmpty) return true;
    final weekdayZeroBased = targetDate.weekday % 7;
    return activeDays.contains(weekdayZeroBased);
  }

  // --- Restore and schedule from offline cache ---
  Future<void> restoreAndScheduleCached({bool force = false}) async {
    if (!_supportsScheduled) return;
    try {
      final sp = await SharedPreferences.getInstance();
      final isEid = sp.getBool(_cachedEidModeKey) ?? false;

      Map<String, String>? prayerTimes;
      final cachedPrayersStr = sp.getString(_cachedPrayersKey);
      if (cachedPrayersStr != null) {
        final Map<String, dynamic> rawMap = jsonDecode(cachedPrayersStr);
        prayerTimes = rawMap.map((k, v) => MapEntry(k, v.toString()));

        Map<String, dynamic>? iqamaConfig;
        final cachedIqamaStr = sp.getString(_cachedIqamaKey);
        if (cachedIqamaStr != null) {
          iqamaConfig = jsonDecode(cachedIqamaStr);
        }

        await schedulePrayerNotifications(
          prayerTimes: prayerTimes,
          iqamaConfig: iqamaConfig,
          force: force,
        );
      }

      final cachedAlertsStr = sp.getString(_cachedAlertsKey);
      if (cachedAlertsStr != null) {
        final List<dynamic> alerts = jsonDecode(cachedAlertsStr);
        await scheduleCustomAlerts(
          alerts,
          isEidMode: isEid,
          prayerTimesOverride: prayerTimes,
          force: force,
        );
      }

      final cachedMaghribStr = sp.getString(_cachedMaghribKey);
      if (cachedMaghribStr != null) {
        final Map<String, dynamic> maghrib = jsonDecode(cachedMaghribStr);
        await scheduleMaghribAlerts(
          maghribConfig: maghrib,
          prayerTimesOverride: prayerTimes,
          isEidMode: isEid,
          force: force,
        );
      }

      final cachedGpioStr = sp.getString(_cachedGpioSchedKey);
      if (cachedGpioStr != null) {
        final List<dynamic> gpioScheds = jsonDecode(cachedGpioStr);
        await scheduleGpioSchedules(gpioScheds, force: force);
      }
    } catch (e) {
      debugPrint('Error restoring cached notifications: $e');
    }
  }

  Future<void> cancelAllScheduled() async {
    await _cancelTrackedIds(_prayerIdsKey);
    await _cancelTrackedIds(_alertIdsKey);
    await _cancelTrackedIds(_maghribIdsKey);
    await _cancelTrackedIds(_gpioSchedIdsKey);
  }

  Future<void> cancelAll() async {
    await _notificationsPlugin.cancelAll();
  }
}
