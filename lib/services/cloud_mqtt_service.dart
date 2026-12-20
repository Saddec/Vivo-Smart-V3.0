import 'dart:async';
import 'dart:convert';
import 'dart:io';
import 'dart:math';
import 'dart:typed_data';
import 'package:flutter/foundation.dart';
import 'package:flutter_secure_storage/flutter_secure_storage.dart';
import 'package:shared_preferences/shared_preferences.dart';

class CloudHttpResponse {
  final int statusCode;
  final String contentType;
  final Uint8List bodyBytes;

  const CloudHttpResponse({
    required this.statusCode,
    required this.contentType,
    required this.bodyBytes,
  });

  String get bodyText => utf8.decode(bodyBytes, allowMalformed: true);
}

class _HttpChunkCollector {
  final Completer<CloudHttpResponse> completer = Completer<CloudHttpResponse>();
  final Map<int, Uint8List> parts = {};
  int statusCode = 200;
  String contentType = 'application/json';
  int totalChunks = 0;
}

class CloudMqttConfig {
  final String host;
  final int port;
  final String username;
  final String password;
  final String deviceId;
  final String devicePassword;
  final bool useTls;

  const CloudMqttConfig({
    required this.host,
    this.port = 8883,
    required this.username,
    required this.password,
    required this.deviceId,
    required this.devicePassword,
    this.useTls = true,
  });

  bool get isValid => host.trim().isNotEmpty && deviceId.trim().isNotEmpty;
}

class CloudMqttService {
  static const _kHost = 'cloud_mqtt_host';
  static const _kPort = 'cloud_mqtt_port';
  static const _kUser = 'cloud_mqtt_user';
  static const _kDevId = 'cloud_mqtt_device_id';
  static const _kTls = 'cloud_mqtt_tls';
  static const _kPass = 'cloud_mqtt_pass';
  static const _kDevPass = 'cloud_mqtt_dev_pass';

  final _secureStorage = const FlutterSecureStorage();

  Socket? _socket;
  StreamSubscription<Uint8List>? _sub;
  Timer? _pingTimer;
  Timer? _reconnectTimer;
  bool _manualDisconnect = false;
  bool _brokerConnected = false;
  bool _deviceOnline = false;
  int _nextPacketId = 1;
  final List<int> _rxBuf = [];

  CloudMqttConfig? _config;
  Completer<void>? _connackCompleter;
  final Map<String, Completer<Map<String, dynamic>>> _pending = {};
  final Map<String, _HttpChunkCollector> _httpPending = {};

  final _stateController = StreamController<Map<String, dynamic>>.broadcast();
  final _availabilityController = StreamController<bool>.broadcast();
  final _brokerStatusController = StreamController<bool>.broadcast();

  Stream<Map<String, dynamic>> get stateStream => _stateController.stream;
  Stream<bool> get availabilityStream => _availabilityController.stream;
  Stream<bool> get brokerStatusStream => _brokerStatusController.stream;

  bool get isBrokerConnected => _brokerConnected;
  bool get isDeviceOnline => _deviceOnline;
  CloudMqttConfig? get currentConfig => _config;
  Map<String, dynamic>? lastState;

  String get _prefix => 'vivosmart/${_config?.deviceId.trim().toLowerCase() ?? ''}';

  Future<CloudMqttConfig?> loadSavedConfig() async {
    final prefs = await SharedPreferences.getInstance();
    final host = prefs.getString(_kHost) ?? '';
    final devId = prefs.getString(_kDevId) ?? '';
    if (host.isEmpty && devId.isEmpty) return null;
    final port = prefs.getInt(_kPort) ?? 8883;
    final user = prefs.getString(_kUser) ?? '';
    final useTls = prefs.getBool(_kTls) ?? true;
    final pass = await _secureStorage.read(key: _kPass) ?? '';
    final devPass = await _secureStorage.read(key: _kDevPass) ?? 'admin';
    return CloudMqttConfig(
      host: host,
      port: port,
      username: user,
      password: pass,
      deviceId: devId,
      devicePassword: devPass,
      useTls: useTls,
    );
  }

  Future<void> saveConfig(CloudMqttConfig cfg) async {
    final prefs = await SharedPreferences.getInstance();
    await prefs.setString(_kHost, cfg.host.trim());
    await prefs.setInt(_kPort, cfg.port);
    await prefs.setString(_kUser, cfg.username.trim());
    await prefs.setString(_kDevId, cfg.deviceId.trim().toLowerCase());
    await prefs.setBool(_kTls, cfg.useTls);
    await _secureStorage.write(key: _kPass, value: cfg.password);
    await _secureStorage.write(key: _kDevPass, value: cfg.devicePassword);
  }

  Future<void> clearSavedConfig() async {
    final prefs = await SharedPreferences.getInstance();
    await prefs.remove(_kHost);
    await prefs.remove(_kPort);
    await prefs.remove(_kUser);
    await prefs.remove(_kDevId);
    await prefs.remove(_kTls);
    await _secureStorage.delete(key: _kPass);
    await _secureStorage.delete(key: _kDevPass);
  }

  Future<void> connect(CloudMqttConfig cfg) async {
    await disconnect(clearConfig: false);
    _config = cfg;
    _manualDisconnect = false;
    await _openSocket();
  }

  Future<void> _openSocket() async {
    final cfg = _config;
    if (cfg == null || !cfg.isValid) {
      throw Exception('إعدادات السحابة غير مكتملة');
    }

    _rxBuf.clear();
    _connackCompleter = Completer<void>();

    try {
      if (cfg.useTls) {
        _socket = await SecureSocket.connect(
          cfg.host.trim(),
          cfg.port,
          timeout: const Duration(seconds: 12),
        );
      } else {
        _socket = await Socket.connect(
          cfg.host.trim(),
          cfg.port,
          timeout: const Duration(seconds: 12),
        );
      }
    } catch (e) {
      _setBrokerConnected(false);
      rethrow;
    }

    _sub = _socket!.listen(
      _onData,
      onError: (err) {
        debugPrint('[CloudMQTT] Socket error: $err');
        _handleDisconnect();
      },
      onDone: () {
        debugPrint('[CloudMQTT] Socket closed');
        _handleDisconnect();
      },
      cancelOnError: true,
    );

    final rand = Random().nextInt(0xFFFF).toRadixString(16).padLeft(4, '0');
    final clientId = 'vivo-app-$rand';
    _sendConnectPacket(clientId, cfg.username.trim(), cfg.password);

    await _connackCompleter!.future.timeout(
      const Duration(seconds: 10),
      onTimeout: () => throw TimeoutException('انتهت مهلة مصادقة خادم MQTT'),
    );

    _setBrokerConnected(true);
    _subscribe([
      '$_prefix/availability',
      '$_prefix/state',
      '$_prefix/resp',
    ]);

    _pingTimer?.cancel();
    _pingTimer = Timer.periodic(const Duration(seconds: 20), (_) {
      if (_brokerConnected && _socket != null) {
        try {
          _socket!.add(const [0xC0, 0x00]); // PINGREQ
        } catch (_) {}
      }
    });
  }

  void _setBrokerConnected(bool val) {
    _brokerConnected = val;
    if (!_brokerStatusController.isClosed) {
      _brokerStatusController.add(val);
    }
  }

  void _handleDisconnect() {
    _pingTimer?.cancel();
    _pingTimer = null;
    _sub?.cancel();
    _sub = null;
    try {
      _socket?.destroy();
    } catch (_) {}
    _socket = null;

    if (_connackCompleter != null && !_connackCompleter!.isCompleted) {
      _connackCompleter!.completeError(Exception('تم إغلاق الاتصال قبل اكتمال المصادقة'));
    }

    _setBrokerConnected(false);
    for (final c in _pending.values) {
      if (!c.isCompleted) c.completeError(Exception('انقطع الاتصال بالسحابة'));
    }
    _pending.clear();
    for (final hc in _httpPending.values) {
      if (!hc.completer.isCompleted) {
        hc.completer.completeError(Exception('انقطع الاتصال بالسحابة'));
      }
    }
    _httpPending.clear();

    if (!_manualDisconnect && _config != null) {
      _reconnectTimer?.cancel();
      _reconnectTimer = Timer(const Duration(seconds: 5), () {
        if (!_manualDisconnect && !_brokerConnected && _config != null) {
          _openSocket().catchError((_) {});
        }
      });
    }
  }

  Future<void> disconnect({bool clearConfig = false}) async {
    _manualDisconnect = true;
    _reconnectTimer?.cancel();
    _reconnectTimer = null;
    _pingTimer?.cancel();
    _pingTimer = null;
    if (_socket != null) {
      try {
        _socket!.add(const [0xE0, 0x00]); // DISCONNECT
        await _socket!.flush();
      } catch (_) {}
      try {
        await _socket!.close();
      } catch (_) {}
      _socket = null;
    }
    await _sub?.cancel();
    _sub = null;
    _setBrokerConnected(false);
    _deviceOnline = false;
    if (!_availabilityController.isClosed) _availabilityController.add(false);
    for (final c in _pending.values) {
      if (!c.isCompleted) c.completeError(Exception('disconnected'));
    }
    _pending.clear();
    for (final hc in _httpPending.values) {
      if (!hc.completer.isCompleted) {
        hc.completer.completeError(Exception('disconnected'));
      }
    }
    _httpPending.clear();
    if (clearConfig) {
      _config = null;
      lastState = null;
    }
  }

  Future<Map<String, dynamic>> sendCommand(
    String action, {
    Map<String, dynamic>? extra,
    Duration timeout = const Duration(seconds: 10),
  }) async {
    if (!_brokerConnected || _socket == null || _config == null) {
      throw Exception('غير متصل بالسحابة');
    }
    final reqId = 'a${DateTime.now().millisecondsSinceEpoch.toRadixString(36)}${Random().nextInt(999)}';
    final payload = <String, dynamic>{
      'id': reqId,
      'action': action,
      'pass': _config!.devicePassword,
      if (extra != null) ...extra,
    };

    final completer = Completer<Map<String, dynamic>>();
    _pending[reqId] = completer;

    _publish('$_prefix/cmd', jsonEncode(payload), qos: 1);

    try {
      final resp = await completer.future.timeout(timeout);
      if (resp['ok'] == true) {
        return resp;
      }
      throw Exception(resp['error'] ?? 'فشل تنفيذ الأمر');
    } finally {
      _pending.remove(reqId);
    }
  }

  Future<CloudHttpResponse> sendHttpRequest({
    required String method,
    required String path,
    String? contentType,
    String? body,
    Uint8List? binaryBody,
    Duration timeout = const Duration(seconds: 18),
  }) async {
    if (!_brokerConnected || _socket == null || _config == null) {
      throw Exception('غير متصل بالسحابة');
    }
    final reqId = 'h${DateTime.now().millisecondsSinceEpoch.toRadixString(36)}${Random().nextInt(9999)}';
    final payload = <String, dynamic>{
      'id': reqId,
      'action': 'http',
      'pass': _config!.devicePassword,
      'method': method.toUpperCase(),
      'path': path,
      if (contentType != null && contentType.isNotEmpty) 'ct': contentType,
      if (binaryBody != null && binaryBody.isNotEmpty)
        'b64': base64Encode(binaryBody)
      else if (body != null && body.isNotEmpty)
        'body': body,
    };

    final collector = _HttpChunkCollector();
    _httpPending[reqId] = collector;
    _publish('$_prefix/cmd', jsonEncode(payload), qos: 1);

    try {
      return await collector.completer.future.timeout(timeout);
    } finally {
      _httpPending.remove(reqId);
    }
  }

  // ---- Low-level MQTT 3.1.1 packet builders & parser ----

  int _allocPacketId() {
    _nextPacketId = (_nextPacketId % 65534) + 1;
    return _nextPacketId;
  }

  List<int> _encodeString(String s) {
    final bytes = utf8.encode(s);
    return [(bytes.length >> 8) & 0xFF, bytes.length & 0xFF, ...bytes];
  }

  List<int> _encodeRemainingLength(int len) {
    final out = <int>[];
    var x = len;
    do {
      var encoded = x % 128;
      x = x ~/ 128;
      if (x > 0) encoded |= 0x80;
      out.add(encoded);
    } while (x > 0);
    return out;
  }

  void _sendConnectPacket(String clientId, String user, String pass) {
    int flags = 0x02; // Clean session
    if (user.isNotEmpty) flags |= 0x80;
    if (pass.isNotEmpty) flags |= 0x40;

    final varHeader = <int>[
      0x00, 0x04, 0x4D, 0x51, 0x54, 0x54, // "MQTT"
      0x04, // Level 4 (3.1.1)
      flags,
      0x00, 0x1E, // Keep alive = 30s
    ];

    final payload = <int>[
      ..._encodeString(clientId),
      if (user.isNotEmpty) ..._encodeString(user),
      if (pass.isNotEmpty) ..._encodeString(pass),
    ];

    final rem = varHeader.length + payload.length;
    final packet = <int>[0x10, ..._encodeRemainingLength(rem), ...varHeader, ...payload];
    _socket?.add(packet);
  }

  void _subscribe(List<String> topics) {
    final pid = _allocPacketId();
    final body = <int>[(pid >> 8) & 0xFF, pid & 0xFF];
    for (final t in topics) {
      body.addAll(_encodeString(t));
      body.add(1); // QoS 1
    }
    final packet = <int>[0x82, ..._encodeRemainingLength(body.length), ...body];
    _socket?.add(packet);
  }

  void _publish(String topic, String message, {int qos = 1}) {
    final topicBytes = _encodeString(topic);
    final msgBytes = utf8.encode(message);
    final body = <int>[...topicBytes];
    if (qos > 0) {
      final pid = _allocPacketId();
      body.add((pid >> 8) & 0xFF);
      body.add(pid & 0xFF);
    }
    body.addAll(msgBytes);
    final headerByte = 0x30 | ((qos & 0x03) << 1);
    final packet = <int>[headerByte, ..._encodeRemainingLength(body.length), ...body];
    _socket?.add(packet);
  }

  void _onData(Uint8List chunk) {
    _rxBuf.addAll(chunk);
    while (_rxBuf.length >= 2) {
      int multiplier = 1;
      int value = 0;
      int idx = 1;
      bool lenDone = false;
      while (idx < _rxBuf.length && idx <= 4) {
        final b = _rxBuf[idx++];
        value += (b & 0x7F) * multiplier;
        if ((b & 0x80) == 0) {
          lenDone = true;
          break;
        }
        multiplier *= 128;
      }
      if (!lenDone) return;
      final totalLen = idx + value;
      if (_rxBuf.length < totalLen) return;

      final header = _rxBuf[0];
      final payload = _rxBuf.sublist(idx, totalLen);
      _rxBuf.removeRange(0, totalLen);
      _handlePacket(header, payload);
    }
  }

  void _handlePacket(int header, List<int> body) {
    final type = (header >> 4) & 0x0F;
    switch (type) {
      case 2: // CONNACK
        if (body.length >= 2) {
          final rc = body[1];
          if (rc == 0) {
            if (_connackCompleter != null && !_connackCompleter!.isCompleted) {
              _connackCompleter!.complete();
            }
          } else {
            final msg = (rc == 4 || rc == 5)
                ? 'بيانات الدخول لخادم MQTT غير صحيحة'
                : 'رفض خادم MQTT الاتصال (رمز $rc)';
            if (_connackCompleter != null && !_connackCompleter!.isCompleted) {
              _connackCompleter!.completeError(Exception(msg));
            }
          }
        }
        break;

      case 3: // PUBLISH
        if (body.length < 2) return;
        final topicLen = (body[0] << 8) | body[1];
        if (body.length < 2 + topicLen) return;
        final topic = utf8.decode(body.sublist(2, 2 + topicLen), allowMalformed: true);
        int offset = 2 + topicLen;
        final qos = (header >> 1) & 0x03;
        if (qos > 0) {
          if (body.length < offset + 2) return;
          final pidHi = body[offset];
          final pidLo = body[offset + 1];
          offset += 2;
          if (qos == 1) {
            _socket?.add([0x40, 0x02, pidHi, pidLo]); // PUBACK
          }
        }
        final text = utf8.decode(body.sublist(offset), allowMalformed: true);
        _dispatchMessage(topic, text);
        break;

      default:
        break;
    }
  }

  void _dispatchMessage(String topic, String text) {
    if (topic == '$_prefix/availability') {
      _deviceOnline = text.trim() == 'online';
      if (!_availabilityController.isClosed) {
        _availabilityController.add(_deviceOnline);
      }
    } else if (topic == '$_prefix/state') {
      try {
        final map = jsonDecode(text) as Map<String, dynamic>;
        lastState = map;
        if (!_stateController.isClosed) {
          _stateController.add(map);
        }
      } catch (_) {}
    } else if (topic == '$_prefix/resp') {
      try {
        final map = jsonDecode(text) as Map<String, dynamic>;
        final id = map['id']?.toString();
        if (id != null && _httpPending.containsKey(id)) {
          final collector = _httpPending[id]!;
          if (map['ok'] != true) {
            _httpPending.remove(id);
            final errStr = map['error']?.toString() ?? 'http_proxy_error';
            final status = (map['status'] as num?)?.toInt() ?? (errStr == 'invalid_password' ? 401 : 502);
            if (status == 401) {
              if (!collector.completer.isCompleted) {
                collector.completer.complete(CloudHttpResponse(
                  statusCode: 401,
                  contentType: 'application/json',
                  bodyBytes: Uint8List.fromList(utf8.encode('{"ok":false,"error":"unauthorized"}')),
                ));
              }
            } else if (!collector.completer.isCompleted) {
              collector.completer.completeError(Exception(errStr));
            }
            return;
          }

          collector.statusCode = (map['status'] as num?)?.toInt() ?? 200;
          collector.contentType = map['ct']?.toString() ?? 'application/json';
          final seq = (map['seq'] as num?)?.toInt() ?? 0;
          final total = (map['total'] as num?)?.toInt() ?? 1;
          collector.totalChunks = total;
          final b64 = map['b64']?.toString() ?? '';
          collector.parts[seq] = b64.isEmpty ? Uint8List(0) : base64Decode(b64);

          if (collector.parts.length >= collector.totalChunks) {
            _httpPending.remove(id);
            final builder = BytesBuilder(copy: false);
            for (int i = 0; i < collector.totalChunks; i++) {
              final part = collector.parts[i];
              if (part != null && part.isNotEmpty) {
                builder.add(part);
              }
            }
            if (!collector.completer.isCompleted) {
              collector.completer.complete(CloudHttpResponse(
                statusCode: collector.statusCode,
                contentType: collector.contentType,
                bodyBytes: builder.takeBytes(),
              ));
            }
          }
          return;
        }
        if (id != null && _pending.containsKey(id)) {
          final c = _pending.remove(id)!;
          if (!c.isCompleted) c.complete(map);
        }
      } catch (_) {}
    }
  }

  void dispose() {
    disconnect();
    _stateController.close();
    _availabilityController.close();
    _brokerStatusController.close();
  }
}
