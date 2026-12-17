import 'dart:async';
import 'package:flutter/material.dart';
import 'package:google_fonts/google_fonts.dart';
import '../services/cloud_mqtt_service.dart';

class CloudRemoteScreen extends StatefulWidget {
  const CloudRemoteScreen({super.key});

  @override
  State<CloudRemoteScreen> createState() => _CloudRemoteScreenState();
}

class _CloudRemoteScreenState extends State<CloudRemoteScreen> {
  final _service = CloudMqttService();
  final _hostCtrl = TextEditingController();
  final _portCtrl = TextEditingController(text: '8883');
  final _userCtrl = TextEditingController();
  final _passCtrl = TextEditingController();
  final _devIdCtrl = TextEditingController();
  final _devPassCtrl = TextEditingController();

  bool _useTls = true;
  bool _isConnecting = false;
  bool _isLoggedIn = false;
  bool _brokerConnected = false;
  bool _deviceOnline = false;
  bool _obscurePass = true;
  bool _obscureDevPass = true;
  String? _error;

  Map<String, dynamic>? _state;
  List<dynamic> _radios = [];
  List<dynamic> _files = [];
  List<dynamic> _logs = [];
  String _logLevel = '';
  double _sliderVol = 15;
  bool _draggingVol = false;
  int _tabIndex = 0;

  StreamSubscription? _stSub;
  StreamSubscription? _avSub;
  StreamSubscription? _brSub;

  @override
  void initState() {
    super.initState();
    _stSub = _service.stateStream.listen((s) {
      if (!mounted) return;
      setState(() {
        _state = s;
        if (!_draggingVol && s['volume'] != null) {
          _sliderVol = (s['volume'] as num).toDouble().clamp(0, 30);
        }
      });
    });
    _avSub = _service.availabilityStream.listen((on) {
      if (mounted) setState(() => _deviceOnline = on);
    });
    _brSub = _service.brokerStatusStream.listen((on) {
      if (mounted) setState(() => _brokerConnected = on);
    });
    _loadSaved();
  }

  Future<void> _loadSaved() async {
    final saved = await _service.loadSavedConfig();
    if (saved != null && mounted) {
      setState(() {
        _hostCtrl.text = saved.host;
        _portCtrl.text = saved.port.toString();
        _userCtrl.text = saved.username;
        _passCtrl.text = saved.password;
        _devIdCtrl.text = saved.deviceId;
        _devPassCtrl.text = saved.devicePassword;
        _useTls = saved.useTls;
      });
      if (saved.isValid) {
        _connectCloud();
      }
    }
  }

  @override
  void dispose() {
    _stSub?.cancel();
    _avSub?.cancel();
    _brSub?.cancel();
    _service.dispose();
    _hostCtrl.dispose();
    _portCtrl.dispose();
    _userCtrl.dispose();
    _passCtrl.dispose();
    _devIdCtrl.dispose();
    _devPassCtrl.dispose();
    super.dispose();
  }

  Future<void> _connectCloud() async {
    final host = _hostCtrl.text.trim().replaceAll(RegExp(r'^(mqtts?|wss?)://', caseSensitive: false), '').split('/').first;
    final devId = _devIdCtrl.text.trim().toLowerCase();
    final port = int.tryParse(_portCtrl.text.trim()) ?? (_useTls ? 8883 : 1883);
    if (host.isEmpty || devId.isEmpty) {
      setState(() => _error = 'يرجى إدخال عنوان الخادم ومعرّف الجهاز');
      return;
    }

    setState(() {
      _isConnecting = true;
      _error = null;
    });

    final cfg = CloudMqttConfig(
      host: host,
      port: port,
      username: _userCtrl.text.trim(),
      password: _passCtrl.text,
      deviceId: devId,
      devicePassword: _devPassCtrl.text.isEmpty ? 'admin' : _devPassCtrl.text,
      useTls: _useTls,
    );

    try {
      await _service.connect(cfg);
      try {
        final res = await _service.sendCommand('auth', timeout: const Duration(seconds: 7));
        if (res['state'] is Map<String, dynamic>) {
          _state = res['state'] as Map<String, dynamic>;
          _deviceOnline = true;
        }
      } catch (e) {
        if (e.toString().contains('invalid_password')) {
          await _service.disconnect();
          setState(() {
            _isConnecting = false;
            _error = 'كلمة مرور جهاز Vivo Smart غير صحيحة';
          });
          return;
        }
        // Device might be offline while broker is online; still show dashboard with retained state
      }
      await _service.saveConfig(cfg);
      if (mounted) {
        setState(() {
          _isConnecting = false;
          _isLoggedIn = true;
        });
      }
    } catch (e) {
      if (mounted) {
        setState(() {
          _isConnecting = false;
          _error = 'تعذر الاتصال بالسحابة: ${e.toString().replaceFirst('Exception: ', '')}';
        });
      }
    }
  }

  Future<void> _runCmd(String action, {Map<String, dynamic>? extra, bool silent = false}) async {
    try {
      await _service.sendCommand(action, extra: extra);
      if (!silent && mounted) {
        _toast('تم تنفيذ الأمر ✅', Colors.green);
      }
    } catch (e) {
      if (!mounted) return;
      final raw = e.toString().replaceFirst('Exception: ', '');
      final msg = switch (raw) {
        'adhan_playing' => 'لا يمكن مقاطعة الأذان أو الإقامة 🔒',
        'invalid_password' => 'كلمة مرور الجهاز غير صحيحة ❌',
        'audio_playing' => 'أوقف الصوت أولاً لقراءة ملفات SD',
        _ => 'خطأ: $raw',
      };
      _toast(msg, Colors.redAccent);
    }
  }

  Future<void> _loadRadios() async {
    try {
      final res = await _service.sendCommand('get_radios');
      if (mounted && res['radios'] is List) {
        setState(() => _radios = res['radios'] as List);
      }
    } catch (e) {
      _toast('تعذر جلب الإذاعات', Colors.orange);
    }
  }

  Future<void> _loadFiles() async {
    try {
      final res = await _service.sendCommand('get_files', timeout: const Duration(seconds: 12));
      if (mounted && res['files'] is List) {
        setState(() => _files = res['files'] as List);
      }
    } catch (e) {
      final raw = e.toString();
      _toast(raw.contains('audio_playing') ? 'أوقف الصوت أولاً لقراءة ملفات SD' : 'تعذر جلب الملفات', Colors.orange);
    }
  }

  Future<void> _loadLogs() async {
    try {
      final res = await _service.sendCommand('get_logs', extra: {'limit': 35, 'level': _logLevel});
      if (mounted && res['logs'] is List) {
        setState(() => _logs = (res['logs'] as List).reversed.toList());
      }
    } catch (_) {
      _toast('تعذر جلب السجل', Colors.orange);
    }
  }

  void _toast(String msg, Color color) {
    if (!mounted) return;
    ScaffoldMessenger.of(context).showSnackBar(
      SnackBar(content: Text(msg, style: GoogleFonts.cairo()), backgroundColor: color),
    );
  }

  String _formatUptime(dynamic sec) {
    if (sec is! num) return '--';
    final s = sec.toInt();
    final d = s ~/ 86400;
    final h = (s % 86400) ~/ 3600;
    final m = (s % 3600) ~/ 60;
    return '${d > 0 ? '$dي ' : ''}$hس $mد';
  }

  @override
  Widget build(BuildContext context) {
    return Directionality(
      textDirection: TextDirection.rtl,
      child: Container(
        decoration: const BoxDecoration(
          gradient: LinearGradient(
            begin: Alignment.topCenter,
            end: Alignment.bottomCenter,
            colors: [Color(0xFF1A254B), Color(0xFF3E1C61), Color(0xFF190C2B)],
          ),
        ),
        child: Scaffold(
          backgroundColor: Colors.transparent,
          appBar: AppBar(
            title: Text('التحكم السحابي عن بُعد ☁️', style: GoogleFonts.cairo(fontWeight: FontWeight.bold, fontSize: 18)),
            actions: [
              if (_isLoggedIn) ...[
                IconButton(
                  tooltip: 'تحديث الحالة',
                  icon: const Icon(Icons.refresh),
                  onPressed: () => _runCmd('refresh', silent: true),
                ),
                IconButton(
                  tooltip: 'قطع الاتصال',
                  icon: const Icon(Icons.logout, color: Colors.redAccent),
                  onPressed: () async {
                    await _service.disconnect();
                    if (mounted) setState(() => _isLoggedIn = false);
                  },
                ),
              ],
            ],
          ),
          body: _isLoggedIn ? _buildDashboard() : _buildLoginForm(),
          bottomNavigationBar: _isLoggedIn
              ? BottomNavigationBar(
                  backgroundColor: const Color(0xFF160E28),
                  selectedItemColor: const Color(0xFF00F2FE),
                  unselectedItemColor: Colors.white54,
                  currentIndex: _tabIndex,
                  onTap: (i) {
                    setState(() => _tabIndex = i);
                    if (i == 1 && _radios.isEmpty) _loadRadios();
                    if (i == 2) _loadLogs();
                  },
                  items: const [
                    BottomNavigationBarItem(icon: Icon(Icons.dashboard), label: 'الرئيسية'),
                    BottomNavigationBarItem(icon: Icon(Icons.library_music), label: 'الصوتيات'),
                    BottomNavigationBarItem(icon: Icon(Icons.receipt_long), label: 'السجل'),
                  ],
                )
              : null,
        ),
      ),
    );
  }

  Widget _glassCard({required Widget child}) {
    return Container(
      margin: const EdgeInsets.only(bottom: 14),
      padding: const EdgeInsets.all(16),
      decoration: BoxDecoration(
        color: Colors.white.withOpacity(0.06),
        borderRadius: BorderRadius.circular(18),
        border: Border.all(color: Colors.white.withOpacity(0.12)),
      ),
      child: child,
    );
  }

  Widget _buildLoginForm() {
    return Center(
      child: SingleChildScrollView(
        padding: const EdgeInsets.all(20),
        child: ConstrainedBox(
          constraints: const BoxConstraints(maxWidth: 440),
          child: _glassCard(
            child: Column(
              crossAxisAlignment: CrossAxisAlignment.stretch,
              children: [
                Text(
                  'ربط السحابة (HiveMQ Cloud MQTT)',
                  style: GoogleFonts.cairo(fontSize: 18, fontWeight: FontWeight.bold, color: Colors.white),
                ),
                const SizedBox(height: 6),
                Text(
                  'تحكم في جهازك من أي شبكة 4G/5G أو Wi-Fi في العالم بدون IP عام أو فتح بورتات.',
                  style: GoogleFonts.cairo(fontSize: 12.5, color: Colors.white70),
                ),
                const SizedBox(height: 16),
                _input(_hostCtrl, 'عنوان خادم السحابة (Cluster Host)', 'xxxx.s1.eu.hivemq.cloud', Icons.cloud),
                const SizedBox(height: 10),
                Row(
                  children: [
                    Expanded(child: _input(_portCtrl, 'المنفذ (TLS)', '8883', Icons.numbers, number: true)),
                    const SizedBox(width: 10),
                    Expanded(flex: 2, child: _input(_devIdCtrl, 'معرّف الجهاز (Device ID)', 'vivosmart-e05c', Icons.memory)),
                  ],
                ),
                const SizedBox(height: 10),
                _input(_userCtrl, 'اسم مستخدم MQTT', 'vivo_user', Icons.person),
                const SizedBox(height: 10),
                _input(
                  _passCtrl,
                  'كلمة مرور MQTT',
                  '••••••••',
                  Icons.vpn_key,
                  obscure: _obscurePass,
                  onToggleObscure: () => setState(() => _obscurePass = !_obscurePass),
                ),
                const SizedBox(height: 10),
                _input(
                  _devPassCtrl,
                  'كلمة مرور جهاز Vivo Smart',
                  'admin',
                  Icons.lock,
                  obscure: _obscureDevPass,
                  onToggleObscure: () => setState(() => _obscureDevPass = !_obscureDevPass),
                ),
                SwitchListTile(
                  contentPadding: EdgeInsets.zero,
                  title: Text('تشفير TLS الآمن (مطلوب لـ HiveMQ)', style: GoogleFonts.cairo(color: Colors.white, fontSize: 13)),
                  value: _useTls,
                  onChanged: (v) => setState(() {
                    _useTls = v;
                    _portCtrl.text = v ? '8883' : '1883';
                  }),
                ),
                if (_error != null) ...[
                  const SizedBox(height: 8),
                  Text(_error!, style: GoogleFonts.cairo(color: Colors.redAccent, fontWeight: FontWeight.bold, fontSize: 13)),
                ],
                const SizedBox(height: 14),
                ElevatedButton.icon(
                  onPressed: _isConnecting ? null : _connectCloud,
                  style: ElevatedButton.styleFrom(
                    backgroundColor: const Color(0xFF00A8E8),
                    foregroundColor: Colors.white,
                    padding: const EdgeInsets.symmetric(vertical: 14),
                    shape: RoundedRectangleBorder(borderRadius: BorderRadius.circular(14)),
                  ),
                  icon: _isConnecting
                      ? const SizedBox(width: 18, height: 18, child: CircularProgressIndicator(strokeWidth: 2, color: Colors.white))
                      : const Icon(Icons.cloud_done),
                  label: Text(_isConnecting ? 'جاري الاتصال...' : 'اتصال بالجهاز عن بُعد', style: GoogleFonts.cairo(fontWeight: FontWeight.bold)),
                ),
              ],
            ),
          ),
        ),
      ),
    );
  }

  Widget _input(
    TextEditingController ctrl,
    String label,
    String hint,
    IconData icon, {
    bool obscure = false,
    bool number = false,
    VoidCallback? onToggleObscure,
  }) {
    return TextField(
      controller: ctrl,
      obscureText: obscure,
      keyboardType: number ? TextInputType.number : TextInputType.text,
      textAlign: TextAlign.left,
      style: GoogleFonts.cairo(color: Colors.white, fontSize: 14),
      decoration: InputDecoration(
        labelText: label,
        hintText: hint,
        labelStyle: GoogleFonts.cairo(color: Colors.white70, fontSize: 12.5),
        hintStyle: GoogleFonts.cairo(color: Colors.white30, fontSize: 12.5),
        prefixIcon: Icon(icon, color: Colors.white70, size: 20),
        suffixIcon: onToggleObscure != null
            ? IconButton(
                icon: Icon(obscure ? Icons.visibility_off : Icons.visibility, color: Colors.white54, size: 20),
                onPressed: onToggleObscure,
              )
            : null,
        filled: true,
        fillColor: Colors.black26,
        border: OutlineInputBorder(borderRadius: BorderRadius.circular(12), borderSide: BorderSide(color: Colors.white.withOpacity(0.15))),
        enabledBorder: OutlineInputBorder(borderRadius: BorderRadius.circular(12), borderSide: BorderSide(color: Colors.white.withOpacity(0.12))),
      ),
    );
  }

  Widget _buildDashboard() {
    if (_tabIndex == 1) return _buildMediaTab();
    if (_tabIndex == 2) return _buildLogsTab();
    return _buildHomeTab();
  }

  Widget _buildHomeTab() {
    final s = _state ?? {};
    final prayers = (s['prayers'] is Map) ? s['prayers'] as Map : {};
    final gpio = (s['gpio'] is List) ? s['gpio'] as List : [];
    final inputs = (s['inputs'] is List) ? s['inputs'] as List : [];
    final presence = (s['presence'] is Map) ? s['presence'] as Map : {};
    final presDevices = (presence['devices'] is List) ? presence['devices'] as List : [];
    final sd = (s['sd'] is Map) ? s['sd'] as Map : {};
    final bool isPlaying = s['playing'] == true;
    final bool isAdhan = s['adhan'] == true;
    final bool eidMode = s['eidMode'] == true;

    return ListView(
      padding: const EdgeInsets.all(14),
      children: [
        // Connection Status + Clock
        _glassCard(
          child: Column(
            crossAxisAlignment: CrossAxisAlignment.start,
            children: [
              Wrap(
                spacing: 8,
                runSpacing: 6,
                children: [
                  _chip(_brokerConnected ? 'السحابة متصلة ☁️' : 'إعادة الاتصال...', _brokerConnected ? Colors.green : Colors.orange),
                  _chip(_deviceOnline ? 'الجهاز متصل 🟢' : 'الجهاز غير متصل 🔴', _deviceOnline ? Colors.green : Colors.redAccent),
                  if (prayers['next'] != null) _chip('القادمة: ${prayers['next']}', const Color(0xFF00A8E8)),
                ],
              ),
              const SizedBox(height: 12),
              Row(
                mainAxisAlignment: MainAxisAlignment.spaceBetween,
                children: [
                  Column(
                    crossAxisAlignment: CrossAxisAlignment.start,
                    children: [
                      Text(s['time']?.toString() ?? '--:--', style: GoogleFonts.cairo(fontSize: 30, fontWeight: FontWeight.w800, color: Colors.white)),
                      Text('${s['greg'] ?? '--'} • هجري ${s['hijri'] ?? '--'}', style: GoogleFonts.cairo(fontSize: 12.5, color: Colors.white70)),
                    ],
                  ),
                  Column(
                    crossAxisAlignment: CrossAxisAlignment.end,
                    children: [
                      Text('التشغيل: ${_formatUptime(s['uptime'])}', style: GoogleFonts.cairo(fontSize: 12, color: Colors.white70)),
                      Text('الذاكرة: ${s['freeHeap'] != null ? '${(s['freeHeap'] as num) ~/ 1024} KB' : '--'}', style: GoogleFonts.cairo(fontSize: 12, color: Colors.white70)),
                      Text('SD: ${sd['connected'] == true ? '${sd['usedMB']}/${sd['totalMB']} MB' : 'غير متصلة'}', style: GoogleFonts.cairo(fontSize: 12, color: Colors.white70)),
                    ],
                  ),
                ],
              ),
            ],
          ),
        ),

        // Audio Controls
        _glassCard(
          child: Column(
            crossAxisAlignment: CrossAxisAlignment.start,
            children: [
              Text('🔊 المشغل والصوت', style: GoogleFonts.cairo(fontSize: 16, fontWeight: FontWeight.bold, color: Colors.white)),
              const SizedBox(height: 8),
              Text(isPlaying ? (s['status_text']?.toString() ?? 'قيد التشغيل') : 'متوقف', style: GoogleFonts.cairo(color: const Color(0xFF00F2FE), fontWeight: FontWeight.bold)),
              if (isAdhan) Text('🔒 حماية الأذان/الإقامة مفعّلة', style: GoogleFonts.cairo(color: Colors.amber, fontSize: 12)),
              const SizedBox(height: 10),
              Row(
                children: [
                  Expanded(child: ElevatedButton.icon(onPressed: () => _runCmd('audio_pause'), icon: const Icon(Icons.pause, size: 18), label: const Text('إيقاف مؤقت'))),
                  const SizedBox(width: 8),
                  Expanded(child: ElevatedButton.icon(onPressed: () => _runCmd('audio_resume'), icon: const Icon(Icons.play_arrow, size: 18), label: const Text('استئناف'))),
                  const SizedBox(width: 8),
                  Expanded(
                    child: ElevatedButton.icon(
                      style: ElevatedButton.styleFrom(backgroundColor: Colors.redAccent),
                      onPressed: () => _runCmd('audio_stop'),
                      icon: const Icon(Icons.stop, size: 18),
                      label: const Text('إيقاف'),
                    ),
                  ),
                ],
              ),
              const SizedBox(height: 8),
              Row(
                children: [
                  const Icon(Icons.volume_up, color: Colors.white70),
                  Expanded(
                    child: Slider(
                      value: _sliderVol,
                      min: 0,
                      max: 30,
                      divisions: 30,
                      label: '${_sliderVol.round()}',
                      onChangeStart: (_) => _draggingVol = true,
                      onChanged: (v) => setState(() => _sliderVol = v),
                      onChangeEnd: (v) {
                        _draggingVol = false;
                        _runCmd('audio_volume', extra: {'volume': v.round()}, silent: true);
                      },
                    ),
                  ),
                  Text('${_sliderVol.round()}/30', style: GoogleFonts.cairo(color: Colors.white, fontWeight: FontWeight.bold)),
                ],
              ),
            ],
          ),
        ),

        // GPIO
        if (gpio.isNotEmpty)
          _glassCard(
            child: Column(
              crossAxisAlignment: CrossAxisAlignment.start,
              children: [
                Text('⚡ التحكم في مخارج GPIO', style: GoogleFonts.cairo(fontSize: 16, fontWeight: FontWeight.bold, color: Colors.white)),
                const SizedBox(height: 8),
                ...gpio.map((g) {
                  final pin = g['pin'];
                  final on = g['state'] == true;
                  final lbl = (g['label']?.toString().isNotEmpty == true) ? '${g['label']} (Pin $pin)' : 'مخرج Pin $pin';
                  return SwitchListTile(
                    contentPadding: EdgeInsets.zero,
                    title: Text(lbl, style: GoogleFonts.cairo(color: Colors.white, fontWeight: FontWeight.w600)),
                    subtitle: g['scheduleActive'] == true ? Text('جدول نشط', style: GoogleFonts.cairo(color: Colors.cyanAccent, fontSize: 11.5)) : null,
                    value: on,
                    onChanged: (v) => _runCmd('gpio_toggle', extra: {'pin': pin, 'state': v}),
                  );
                }),
                if (inputs.isNotEmpty) ...[
                  const Divider(color: Colors.white24),
                  Text('الحساسات والمداخل', style: GoogleFonts.cairo(color: Colors.white70, fontSize: 13)),
                  ...inputs.map((inp) => ListTile(
                        contentPadding: EdgeInsets.zero,
                        title: Text(inp['name']?.toString() ?? 'Pin ${inp['pin']}', style: GoogleFonts.cairo(color: Colors.white)),
                        subtitle: Text(inp['active'] == true ? 'نشط 🔴' : 'هادئ 🟢', style: GoogleFonts.cairo(color: Colors.white70, fontSize: 12)),
                        trailing: OutlinedButton(
                          onPressed: () => _runCmd('gpio_input_trigger', extra: {'pin': inp['pin']}),
                          child: const Text('تجربة'),
                        ),
                      )),
                ],
              ],
            ),
          ),

        // Prayers
        if (prayers.isNotEmpty)
          _glassCard(
            child: Column(
              crossAxisAlignment: CrossAxisAlignment.start,
              children: [
                Row(
                  mainAxisAlignment: MainAxisAlignment.spaceBetween,
                  children: [
                    Text('🕌 مواقيت الصلاة', style: GoogleFonts.cairo(fontSize: 16, fontWeight: FontWeight.bold, color: Colors.white)),
                    Text('المصدر: ${prayers['source'] ?? '--'}', style: GoogleFonts.cairo(color: Colors.white60, fontSize: 12)),
                  ],
                ),
                const SizedBox(height: 8),
                for (final item in [
                  ['الفجر', prayers['fajr']],
                  ['الشروق', prayers['sunrise']],
                  ['الظهر', prayers['dhuhr']],
                  ['العصر', prayers['asr']],
                  ['المغرب', prayers['maghrib']],
                  ['العشاء', prayers['isha']],
                ])
                  Padding(
                    padding: const EdgeInsets.symmetric(vertical: 4),
                    child: Row(
                      mainAxisAlignment: MainAxisAlignment.spaceBetween,
                      children: [
                        Text(item[0].toString(), style: GoogleFonts.cairo(color: Colors.white70)),
                        Text(item[1]?.toString() ?? '--:--', style: GoogleFonts.cairo(color: Colors.white, fontWeight: FontWeight.bold)),
                      ],
                    ),
                  ),
              ],
            ),
          ),

        // Presence, Eid & Reboot
        _glassCard(
          child: Column(
            crossAxisAlignment: CrossAxisAlignment.start,
            children: [
              Text('📡 التواجد ووضع العيد والنظام', style: GoogleFonts.cairo(fontSize: 16, fontWeight: FontWeight.bold, color: Colors.white)),
              const SizedBox(height: 8),
              ...presDevices.map((d) {
                final present = d['state'] == 'present';
                return ListTile(
                  dense: true,
                  contentPadding: EdgeInsets.zero,
                  title: Text(d['name']?.toString() ?? '', style: GoogleFonts.cairo(color: Colors.white)),
                  trailing: _chip(present ? 'متواجد 🏠' : 'غائب', present ? Colors.green : Colors.redAccent),
                );
              }),
              const Divider(color: Colors.white24),
              SwitchListTile(
                contentPadding: EdgeInsets.zero,
                title: Text('🌙 وضع العيد', style: GoogleFonts.cairo(color: Colors.white)),
                value: eidMode,
                onChanged: (v) => _runCmd('eid_mode', extra: {'enabled': v}),
              ),
              Wrap(
                spacing: 8,
                runSpacing: 8,
                children: [
                  ElevatedButton.icon(onPressed: () => _runCmd('eid_takbeer'), icon: const Icon(Icons.mosque, size: 18), label: const Text('تكبير العيد')),
                  ElevatedButton.icon(onPressed: () => _runCmd('presence_test'), icon: const Icon(Icons.notifications_active, size: 18), label: const Text('تجربة الترحيب')),
                  ElevatedButton.icon(
                    style: ElevatedButton.styleFrom(backgroundColor: Colors.redAccent),
                    onPressed: () async {
                      final ok = await showDialog<bool>(
                        context: context,
                        builder: (_) => AlertDialog(
                          title: const Text('تأكيد إعادة التشغيل'),
                          content: const Text('هل تريد إعادة تشغيل جهاز Vivo Smart الآن؟'),
                          actions: [
                            TextButton(onPressed: () => Navigator.pop(context, false), child: const Text('إلغاء')),
                            ElevatedButton(onPressed: () => Navigator.pop(context, true), child: const Text('إعادة تشغيل')),
                          ],
                        ),
                      );
                      if (ok == true) _runCmd('reboot');
                    },
                    icon: const Icon(Icons.restart_alt, size: 18),
                    label: const Text('إعادة تشغيل'),
                  ),
                ],
              ),
            ],
          ),
        ),
      ],
    );
  }

  Widget _buildMediaTab() {
    return ListView(
      padding: const EdgeInsets.all(14),
      children: [
        _glassCard(
          child: Column(
            crossAxisAlignment: CrossAxisAlignment.start,
            children: [
              Row(
                mainAxisAlignment: MainAxisAlignment.spaceBetween,
                children: [
                  Text('📻 الإذاعات المباشرة', style: GoogleFonts.cairo(fontSize: 16, fontWeight: FontWeight.bold, color: Colors.white)),
                  IconButton(icon: const Icon(Icons.refresh), onPressed: _loadRadios),
                ],
              ),
              if (_radios.isEmpty)
                Text('اضغط تحديث لجلب الإذاعات', style: GoogleFonts.cairo(color: Colors.white60))
              else
                ..._radios.map((r) {
                  final name = (r['name'] ?? r['title'] ?? 'إذاعة').toString();
                  final url = (r['url'] ?? '').toString();
                  return ListTile(
                    dense: true,
                    contentPadding: EdgeInsets.zero,
                    title: Text(name, style: GoogleFonts.cairo(color: Colors.white, fontSize: 13.5)),
                    trailing: IconButton(
                      icon: const Icon(Icons.play_circle_fill, color: Colors.greenAccent),
                      onPressed: () => _runCmd('audio_play', extra: {'file': url, 'desc': 'بث مباشر: $name'}),
                    ),
                  );
                }),
            ],
          ),
        ),
        _glassCard(
          child: Column(
            crossAxisAlignment: CrossAxisAlignment.start,
            children: [
              Row(
                mainAxisAlignment: MainAxisAlignment.spaceBetween,
                children: [
                  Text('📁 ملفات بطاقة SD', style: GoogleFonts.cairo(fontSize: 16, fontWeight: FontWeight.bold, color: Colors.white)),
                  IconButton(icon: const Icon(Icons.refresh), onPressed: _loadFiles),
                ],
              ),
              if (_files.isEmpty)
                Text('اضغط تحديث لجلب ملفات SD (عند توقف الصوت)', style: GoogleFonts.cairo(color: Colors.white60))
              else
                ..._files.map((f) {
                  final path = f.toString();
                  return ListTile(
                    dense: true,
                    contentPadding: EdgeInsets.zero,
                    title: Text(path, style: GoogleFonts.cairo(color: Colors.white, fontSize: 13)),
                    trailing: IconButton(
                      icon: const Icon(Icons.play_circle_fill, color: Color(0xFF00F2FE)),
                      onPressed: () => _runCmd('audio_play', extra: {'file': path}),
                    ),
                  );
                }),
            ],
          ),
        ),
      ],
    );
  }

  Widget _buildLogsTab() {
    return Column(
      children: [
        Padding(
          padding: const EdgeInsets.fromLTRB(14, 10, 14, 6),
          child: Row(
            children: [
              Expanded(
                child: DropdownButtonFormField<String>(
                  value: _logLevel,
                  dropdownColor: const Color(0xFF1F1638),
                  decoration: const InputDecoration(isDense: true, filled: true, fillColor: Colors.black26),
                  items: const [
                    DropdownMenuItem(value: '', child: Text('كل المستويات')),
                    DropdownMenuItem(value: 'PRAYER', child: Text('PRAYER')),
                    DropdownMenuItem(value: 'AUDIO', child: Text('AUDIO')),
                    DropdownMenuItem(value: 'SYSTEM', child: Text('SYSTEM')),
                    DropdownMenuItem(value: 'WIFI', child: Text('WIFI')),
                    DropdownMenuItem(value: 'WARNING', child: Text('WARNING')),
                    DropdownMenuItem(value: 'ERROR', child: Text('ERROR')),
                  ],
                  onChanged: (v) {
                    setState(() => _logLevel = v ?? '');
                    _loadLogs();
                  },
                ),
              ),
              const SizedBox(width: 8),
              ElevatedButton.icon(onPressed: _loadLogs, icon: const Icon(Icons.refresh, size: 18), label: const Text('تحديث')),
            ],
          ),
        ),
        Expanded(
          child: ListView.builder(
            padding: const EdgeInsets.all(12),
            itemCount: _logs.length,
            itemBuilder: (_, i) {
              final l = _logs[i] as Map;
              final lvl = l['level']?.toString() ?? 'INFO';
              final color = (lvl == 'ERROR' || lvl == 'CRITICAL')
                  ? Colors.redAccent
                  : (lvl == 'WARNING' ? Colors.amber : (lvl == 'PRAYER' ? Colors.lightBlueAccent : Colors.white70));
              return Container(
                margin: const EdgeInsets.only(bottom: 6),
                padding: const EdgeInsets.all(10),
                decoration: BoxDecoration(color: Colors.black26, borderRadius: BorderRadius.circular(10)),
                child: Column(
                  crossAxisAlignment: CrossAxisAlignment.start,
                  children: [
                    Text('${l['timestamp']} • [$lvl/${l['category']}]', style: TextStyle(color: color, fontSize: 11.5, fontFamily: 'monospace')),
                    const SizedBox(height: 2),
                    Text(l['message']?.toString() ?? '', style: GoogleFonts.cairo(color: Colors.white, fontSize: 12.5)),
                  ],
                ),
              );
            },
          ),
        ),
      ],
    );
  }

  Widget _chip(String label, Color color) {
    return Container(
      padding: const EdgeInsets.symmetric(horizontal: 10, vertical: 4),
      decoration: BoxDecoration(
        color: color.withOpacity(0.18),
        borderRadius: BorderRadius.circular(999),
        border: Border.all(color: color.withOpacity(0.5)),
      ),
      child: Text(label, style: GoogleFonts.cairo(color: Colors.white, fontSize: 12, fontWeight: FontWeight.bold)),
    );
  }
}
