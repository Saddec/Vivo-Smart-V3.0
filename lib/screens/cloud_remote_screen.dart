import 'package:flutter/material.dart';
import 'package:flutter_riverpod/flutter_riverpod.dart';
import 'package:google_fonts/google_fonts.dart';
import '../providers/app_state.dart';
import '../services/cloud_mqtt_service.dart';

class CloudRemoteScreen extends ConsumerStatefulWidget {
  const CloudRemoteScreen({super.key});

  @override
  ConsumerState<CloudRemoteScreen> createState() => _CloudRemoteScreenState();
}

class _CloudRemoteScreenState extends ConsumerState<CloudRemoteScreen> {
  final _hostCtrl = TextEditingController();
  final _portCtrl = TextEditingController(text: '8883');
  final _userCtrl = TextEditingController();
  final _passCtrl = TextEditingController();
  final _devIdCtrl = TextEditingController();
  final _devPassCtrl = TextEditingController();

  bool _useTls = true;
  bool _isConnecting = false;
  bool _obscurePass = true;
  bool _obscureDevPass = true;
  String? _error;

  @override
  void initState() {
    super.initState();
    _loadSaved();
  }

  Future<void> _loadSaved() async {
    final saved = await CloudMqttService().loadSavedConfig();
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
    }
  }

  @override
  void dispose() {
    _hostCtrl.dispose();
    _portCtrl.dispose();
    _userCtrl.dispose();
    _passCtrl.dispose();
    _devIdCtrl.dispose();
    _devPassCtrl.dispose();
    super.dispose();
  }

  Future<void> _connectCloud() async {
    final host = _hostCtrl.text
        .trim()
        .replaceAll(RegExp(r'^(mqtts?|wss?)://', caseSensitive: false), '')
        .split('/')
        .first;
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

    final res = await ref.read(connectionStateProvider.notifier).loginViaCloud(cfg);
    if (!mounted) return;

    if (res['ok'] == true) {
      ScaffoldMessenger.of(context).showSnackBar(
        SnackBar(
          content: Text(
            'تم الاتصال السحابي الكامل بـ $devId ✅ (كل المميزات متاحة)',
            style: GoogleFonts.cairo(fontWeight: FontWeight.bold),
          ),
          backgroundColor: Colors.green,
        ),
      );
      Navigator.of(context).popUntil((route) => route.isFirst);
    } else {
      setState(() {
        _isConnecting = false;
        _error = res['error']?.toString() ?? 'فشل الاتصال بالسحابة';
      });
    }
  }

  @override
  Widget build(BuildContext context) {
    final conn = ref.watch(connectionStateProvider);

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
            title: Text(
              'التحكم السحابي الكامل ☁️',
              style: GoogleFonts.cairo(fontWeight: FontWeight.bold, fontSize: 18),
            ),
          ),
          body: Center(
            child: SingleChildScrollView(
              padding: const EdgeInsets.all(20),
              child: ConstrainedBox(
                constraints: const BoxConstraints(maxWidth: 460),
                child: Container(
                  padding: const EdgeInsets.all(20),
                  decoration: BoxDecoration(
                    color: const Color(0x7316132C),
                    borderRadius: BorderRadius.circular(20),
                    border: Border.all(color: Colors.white.withOpacity(0.1)),
                  ),
                  child: Column(
                    crossAxisAlignment: CrossAxisAlignment.stretch,
                    children: [
                      if (conn.isCloudMode && conn.isLoggedIn) ...[
                        Container(
                          padding: const EdgeInsets.all(12),
                          margin: const EdgeInsets.only(bottom: 14),
                          decoration: BoxDecoration(
                            color: Colors.green.withOpacity(0.16),
                            borderRadius: BorderRadius.circular(12),
                            border: Border.all(color: Colors.greenAccent.withOpacity(0.4)),
                          ),
                          child: Row(
                            children: [
                              const Icon(Icons.cloud_done, color: Colors.greenAccent),
                              const SizedBox(width: 10),
                              Expanded(
                                child: Text(
                                  'متصل حاليًا بالسحابة (${conn.cloudDeviceId ?? ''}) بكل المميزات',
                                  style: GoogleFonts.cairo(color: Colors.greenAccent, fontWeight: FontWeight.bold, fontSize: 13),
                                ),
                              ),
                            ],
                          ),
                        ),
                      ],
                      Text(
                        'الاتصال عن بُعد عبر EMQX / HiveMQ Cloud',
                        style: GoogleFonts.cairo(fontSize: 17, fontWeight: FontWeight.bold, color: Colors.white),
                      ),
                      const SizedBox(height: 6),
                      Text(
                        'يفتح لوحة التحكم الكاملة بكل مميزاتها (التنبيهات، قوائم التشغيل، الأذان والجمعة، GPIO، الملفات، التقاويم، الضبط) من أي مكان في العالم وكأنك متصل محليًا.',
                        style: GoogleFonts.cairo(fontSize: 12.5, color: Colors.white70),
                      ),
                      const SizedBox(height: 16),
                      _field(_hostCtrl, 'عنوان الخادم (Cluster URL / Host)', hint: 'xxxx.emqxsl.com أو xxxx.hivemq.cloud', ltr: true),
                      const SizedBox(height: 10),
                      Row(
                        children: [
                          Expanded(child: _field(_portCtrl, 'منفذ MQTT (TLS)', hint: '8883', ltr: true, number: true)),
                          const SizedBox(width: 10),
                          Expanded(child: _field(_devIdCtrl, 'معرّف الجهاز (Device ID)', hint: 'vivosmart-1', ltr: true)),
                        ],
                      ),
                      const SizedBox(height: 10),
                      _field(_userCtrl, 'اسم مستخدم MQTT', ltr: true),
                      const SizedBox(height: 10),
                      _field(
                        _passCtrl,
                        'كلمة مرور MQTT',
                        ltr: true,
                        obscure: _obscurePass,
                        onToggleObscure: () => setState(() => _obscurePass = !_obscurePass),
                      ),
                      const SizedBox(height: 10),
                      _field(
                        _devPassCtrl,
                        'كلمة مرور جهاز Vivo Smart',
                        hint: 'admin',
                        ltr: true,
                        obscure: _obscureDevPass,
                        onToggleObscure: () => setState(() => _obscureDevPass = !_obscureDevPass),
                      ),
                      const SizedBox(height: 8),
                      SwitchListTile(
                        contentPadding: EdgeInsets.zero,
                        value: _useTls,
                        onChanged: (v) => setState(() => _useTls = v),
                        activeColor: const Color(0xFF00F2FE),
                        title: Text(
                          'تفعيل التشفير الآمن (TLS / SSL)',
                          style: GoogleFonts.cairo(color: Colors.white, fontSize: 13.5),
                        ),
                      ),
                      if (_error != null) ...[
                        const SizedBox(height: 8),
                        Container(
                          padding: const EdgeInsets.all(10),
                          decoration: BoxDecoration(
                            color: Colors.redAccent.withOpacity(0.16),
                            borderRadius: BorderRadius.circular(10),
                            border: Border.all(color: Colors.redAccent.withOpacity(0.4)),
                          ),
                          child: Text(
                            _error!,
                            textAlign: TextAlign.center,
                            style: GoogleFonts.cairo(color: Colors.redAccent, fontSize: 13, fontWeight: FontWeight.bold),
                          ),
                        ),
                      ],
                      const SizedBox(height: 14),
                      ElevatedButton.icon(
                        onPressed: _isConnecting ? null : _connectCloud,
                        style: ElevatedButton.styleFrom(
                          padding: const EdgeInsets.symmetric(vertical: 14),
                          backgroundColor: const Color(0xFF00B4D8),
                          foregroundColor: Colors.white,
                          shape: RoundedRectangleBorder(borderRadius: BorderRadius.circular(14)),
                        ),
                        icon: _isConnecting
                            ? const SizedBox(
                                width: 18,
                                height: 18,
                                child: CircularProgressIndicator(strokeWidth: 2, color: Colors.white),
                              )
                            : const Icon(Icons.cloud_done),
                        label: Text(
                          _isConnecting ? 'جاري الاتصال بالسحابة...' : 'اتصال وفتح لوحة التحكم الكاملة',
                          style: GoogleFonts.cairo(fontSize: 15, fontWeight: FontWeight.bold),
                        ),
                      ),
                    ],
                  ),
                ),
              ),
            ),
          ),
        ),
      ),
    );
  }

  Widget _field(
    TextEditingController ctrl,
    String label, {
    String? hint,
    bool ltr = false,
    bool number = false,
    bool obscure = false,
    VoidCallback? onToggleObscure,
  }) {
    return TextField(
      controller: ctrl,
      obscureText: obscure,
      keyboardType: number ? TextInputType.number : TextInputType.text,
      textDirection: ltr ? TextDirection.ltr : TextDirection.rtl,
      style: GoogleFonts.cairo(color: Colors.white, fontSize: 14),
      decoration: InputDecoration(
        labelText: label,
        hintText: hint,
        labelStyle: GoogleFonts.cairo(color: Colors.white70, fontSize: 12.5),
        hintStyle: GoogleFonts.cairo(color: Colors.white30, fontSize: 12),
        filled: true,
        fillColor: Colors.white.withOpacity(0.06),
        contentPadding: const EdgeInsets.symmetric(horizontal: 14, vertical: 12),
        border: OutlineInputBorder(borderRadius: BorderRadius.circular(12), borderSide: BorderSide.none),
        suffixIcon: onToggleObscure != null
            ? IconButton(
                icon: Icon(obscure ? Icons.visibility : Icons.visibility_off, color: Colors.white60, size: 20),
                onPressed: onToggleObscure,
              )
            : null,
      ),
    );
  }
}
