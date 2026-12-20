(function () {
  'use strict';

  const STORAGE_KEY = 'vivosmart_cloud_cfg_v1';
  const origFetch = window.fetch.bind(window);

  // Prevent script.js auto-login before MQTT connects
  try {
    localStorage.removeItem('vivoSessionTime');
    localStorage.removeItem('vivoSessionToken');
  } catch (_) {}

  let mqttClient = null;
  let cloudCfg = null;
  let cloudConnected = false;
  const httpPending = new Map();

  function b64ToBytes(b64) {
    if (!b64) return new Uint8Array(0);
    const bin = atob(b64);
    const out = new Uint8Array(bin.length);
    for (let i = 0; i < bin.length; i++) out[i] = bin.charCodeAt(i);
    return out;
  }

  function bytesToB64(bytes) {
    let bin = '';
    const chunk = 0x8000;
    for (let i = 0; i < bytes.length; i += chunk) {
      bin += String.fromCharCode.apply(null, bytes.subarray(i, i + chunk));
    }
    return btoa(bin);
  }

  function concatChunks(parts, total) {
    let totalLen = 0;
    for (let i = 0; i < total; i++) totalLen += (parts.get(i)?.length || 0);
    const out = new Uint8Array(totalLen);
    let offset = 0;
    for (let i = 0; i < total; i++) {
      const p = parts.get(i);
      if (p && p.length) {
        out.set(p, offset);
        offset += p.length;
      }
    }
    return out;
  }

  function sendHttpOverMqtt(method, path, contentType, bodyStr, binaryBytes, timeoutMs = 20000) {
    return new Promise((resolve, reject) => {
      if (!mqttClient || !cloudConnected || !cloudCfg) {
        return reject(new Error('غير متصل بالسحابة'));
      }
      const reqId = 'w' + Date.now().toString(36) + Math.floor(Math.random() * 9999);
      const payload = {
        id: reqId,
        action: 'http',
        pass: cloudCfg.devPass || 'admin',
        method: (method || 'GET').toUpperCase(),
        path: path,
      };
      if (contentType) payload.ct = contentType;
      if (binaryBytes && binaryBytes.length > 0) {
        payload.b64 = bytesToB64(binaryBytes);
      } else if (bodyStr && bodyStr.length > 0) {
        payload.body = bodyStr;
      }

      const timer = setTimeout(() => {
        httpPending.delete(reqId);
        reject(new Error('انتهت مهلة انتظار رد الجهاز عبر السحابة'));
      }, timeoutMs);

      httpPending.set(reqId, {
        resolve,
        reject,
        timer,
        parts: new Map(),
        status: 200,
        ct: 'application/json',
        total: 1,
      });

      mqttClient.publish(`vivosmart/${cloudCfg.deviceId}/cmd`, JSON.stringify(payload), { qos: 1 });
    });
  }

  function handleRespMessage(rawText) {
    let msg;
    try {
      msg = JSON.parse(rawText);
    } catch (_) {
      return;
    }
    const id = msg && msg.id;
    if (!id || !httpPending.has(id)) return;
    const entry = httpPending.get(id);

    if (!msg.ok) {
      clearTimeout(entry.timer);
      httpPending.delete(id);
      if (msg.error === 'invalid_password' || msg.status === 401) {
        const bytes = new TextEncoder().encode('{"ok":false,"error":"unauthorized"}');
        entry.resolve({ status: 401, ct: 'application/json', bytes });
      } else {
        entry.reject(new Error(msg.error || 'http_proxy_error'));
      }
      return;
    }

    entry.status = msg.status || 200;
    entry.ct = msg.ct || 'application/json';
    entry.total = msg.total || 1;
    const seq = msg.seq || 0;
    entry.parts.set(seq, b64ToBytes(msg.b64 || ''));

    if (entry.parts.size >= entry.total) {
      clearTimeout(entry.timer);
      httpPending.delete(id);
      const bytes = concatChunks(entry.parts, entry.total);
      entry.resolve({ status: entry.status, ct: entry.ct, bytes });
    }
  }

  // Transparently intercept all /api/* fetch calls and tunnel over Cloud MQTT
  window.fetch = async function (input, init = {}) {
    const urlStr = typeof input === 'string' ? input : (input && input.url ? input.url : '');
    let path = '';
    if (urlStr.startsWith('/api/') || urlStr === '/radios.json') {
      path = urlStr;
    } else if (urlStr.startsWith('http://') || urlStr.startsWith('https://')) {
      try {
        const u = new URL(urlStr);
        if (u.origin === window.location.origin && (u.pathname.startsWith('/api/') || u.pathname === '/radios.json')) {
          path = u.pathname + u.search;
        }
      } catch (_) {}
    }

    if (!path) {
      return origFetch(input, init);
    }

    const method = (init && init.method) ? init.method.toUpperCase() : 'GET';
    let ct = '';
    if (init && init.headers) {
      if (init.headers instanceof Headers) {
        ct = init.headers.get('Content-Type') || '';
      } else {
        ct = init.headers['Content-Type'] || init.headers['content-type'] || '';
      }
    }

    let bodyStr = '';
    let binaryBytes = null;
    if (init && init.body != null) {
      if (typeof init.body === 'string') {
        bodyStr = init.body;
      } else if (init.body instanceof URLSearchParams) {
        bodyStr = init.body.toString();
        if (!ct) ct = 'application/x-www-form-urlencoded;charset=UTF-8';
      } else if (init.body instanceof Uint8Array) {
        binaryBytes = init.body;
        if (!ct) ct = 'application/octet-stream';
      } else if (init.body instanceof ArrayBuffer) {
        binaryBytes = new Uint8Array(init.body);
        if (!ct) ct = 'application/octet-stream';
      } else if (init.body instanceof Blob) {
        binaryBytes = new Uint8Array(await init.body.arrayBuffer());
        if (!ct) ct = init.body.type || 'application/octet-stream';
      } else {
        bodyStr = String(init.body);
      }
    }

    const res = await sendHttpOverMqtt(method, path, ct, bodyStr, binaryBytes);
    return new Response(res.bytes, {
      status: res.status,
      headers: { 'Content-Type': res.ct },
    });
  };

  function updateCloudPill(connected, deviceId) {
    let pill = document.getElementById('vivoCloudPill');
    if (!pill) {
      pill = document.createElement('div');
      pill.id = 'vivoCloudPill';
      pill.style.cssText =
        'position:fixed;bottom:14px;left:14px;z-index:9999;padding:7px 13px;border-radius:999px;' +
        'font-family:Cairo,sans-serif;font-size:12px;font-weight:700;display:flex;align-items:center;gap:8px;' +
        'backdrop-filter:blur(10px);box-shadow:0 6px 20px rgba(0,0,0,0.4);';
      document.body.appendChild(pill);
    }
    if (connected) {
      pill.style.background = 'rgba(20, 45, 35, 0.88)';
      pill.style.border = '1px solid rgba(46, 204, 113, 0.6)';
      pill.style.color = '#52f398';
      pill.innerHTML = `<i class="fas fa-cloud"></i> متصل سحابيًا: ${deviceId}`;
    } else {
      pill.style.background = 'rgba(55, 20, 25, 0.88)';
      pill.style.border = '1px solid rgba(231, 76, 60, 0.6)';
      pill.style.color = '#ff8073';
      pill.innerHTML = `<i class="fas fa-cloud"></i> جاري إعادة الاتصال بالسحابة...`;
    }
  }

  function buildCloudLoginUI() {
    const overlay = document.getElementById('loginOverlay');
    if (!overlay) return;
    const card = overlay.querySelector('.glass-card');
    if (!card) return;

    let saved = {};
    try {
      saved = JSON.parse(localStorage.getItem(STORAGE_KEY) || '{}') || {};
    } catch (_) {}

    card.style.maxWidth = '440px';
    card.style.textAlign = 'right';
    card.innerHTML = `
      <h2 style="font-size:19px;margin-bottom:8px;font-weight:800;color:#fff;text-align:center;">
        <i class="fas fa-cloud" style="margin-left:8px;color:#00f2fe;"></i>
        لوحة التحكم السحابية الكاملة
      </h2>
      <p style="font-size:12.5px;color:rgba(255,255,255,0.75);text-align:center;margin:0 0 16px 0;">
        تحكم كامل بكل مميزات Vivo Smart (التنبيهات، قوائم التشغيل، الأذان، GPIO، الملفات) من أي مكان في العالم
      </p>
      <div style="margin-bottom:10px;">
        <label style="font-size:12px;color:#adccff;">عنوان الخادم (EMQX / HiveMQ Host)</label>
        <input type="text" id="cbHost" dir="ltr" placeholder="xxxx.emqxsl.com" value="${saved.host || ''}" style="width:100%;margin-top:4px;">
      </div>
      <div style="display:flex;gap:10px;margin-bottom:10px;">
        <div style="flex:1;">
          <label style="font-size:12px;color:#adccff;">منفذ المتصفح (WSS)</label>
          <input type="number" id="cbPort" dir="ltr" placeholder="8084" value="${saved.port || 8084}" style="width:100%;margin-top:4px;">
        </div>
        <div style="flex:1;">
          <label style="font-size:12px;color:#adccff;">معرّف الجهاز (Device ID)</label>
          <input type="text" id="cbDeviceId" dir="ltr" placeholder="vivosmart-1" value="${saved.deviceId || 'vivosmart-1'}" style="width:100%;margin-top:4px;">
        </div>
      </div>
      <div style="display:flex;gap:10px;margin-bottom:10px;">
        <div style="flex:1;">
          <label style="font-size:12px;color:#adccff;">اسم مستخدم MQTT</label>
          <input type="text" id="cbUser" dir="ltr" placeholder="admin" value="${saved.user || ''}" style="width:100%;margin-top:4px;">
        </div>
        <div style="flex:1;">
          <label style="font-size:12px;color:#adccff;">كلمة مرور MQTT</label>
          <input type="password" id="cbPass" dir="ltr" value="${saved.pass || ''}" style="width:100%;margin-top:4px;">
        </div>
      </div>
      <div style="margin-bottom:14px;">
        <label style="font-size:12px;color:#adccff;">كلمة مرور جهاز Vivo Smart</label>
        <input type="password" id="cbDevPass" dir="ltr" placeholder="admin" value="${saved.devPass || 'admin'}" style="width:100%;margin-top:4px;">
        <input type="hidden" id="loginPassword" value="">
        <p id="loginError" style="display:none;"></p>
      </div>
      <button id="cbConnectBtn" class="btn" style="width:100%;background:linear-gradient(135deg,#00b4d8,#8e44ad);font-weight:800;">
        <i class="fas fa-cloud-upload-alt"></i> اتصال وفتح لوحة التحكم الكاملة
      </button>
      <p id="cbError" style="color:#ff6b6b;margin-top:10px;display:none;font-weight:700;text-align:center;font-size:13px;"></p>
      <p style="font-size:11px;color:rgba(255,255,255,0.5);text-align:center;margin-top:10px;">
        منفذ WSS الافتراضي: <b>8084</b> لـ EMQX Cloud، أو <b>8884</b> لـ HiveMQ Cloud
      </p>
    `;

    document.getElementById('cbConnectBtn').addEventListener('click', connectFromForm);
  }

  async function connectFromForm() {
    const errEl = document.getElementById('cbError');
    const btn = document.getElementById('cbConnectBtn');
    const showErr = (m) => {
      errEl.textContent = m;
      errEl.style.display = 'block';
      btn.disabled = false;
      btn.innerHTML = '<i class="fas fa-cloud-upload-alt"></i> اتصال وفتح لوحة التحكم الكاملة';
    };

    errEl.style.display = 'none';
    if (typeof window.mqtt === 'undefined') {
      return showErr('تعذر تحميل مكتبة MQTT — تحقق من اتصال الإنترنت وأعد تحميل الصفحة.');
    }

    const host = (document.getElementById('cbHost').value || '')
      .trim()
      .replace(/^(wss?|mqtts?):\/\//i, '')
      .replace(/\/.*$/, '');
    const port = Number(document.getElementById('cbPort').value || 8084);
    const deviceId = (document.getElementById('cbDeviceId').value || '').trim().toLowerCase();
    const user = (document.getElementById('cbUser').value || '').trim();
    const pass = document.getElementById('cbPass').value || '';
    const devPass = document.getElementById('cbDevPass').value || 'admin';

    if (!host || !deviceId) {
      return showErr('يرجى إدخال عنوان الخادم ومعرّف الجهاز.');
    }

    btn.disabled = true;
    btn.innerHTML = '<i class="fas fa-spinner fa-spin"></i> جاري الاتصال بالسحابة...';

    cloudCfg = { host, port, deviceId, user, pass, devPass };
    const wsUrl = `wss://${host}:${port}/mqtt`;
    const clientId = 'vivo-web-' + Math.random().toString(16).slice(2, 10);

    try {
      if (mqttClient) {
        try { mqttClient.end(true); } catch (_) {}
        mqttClient = null;
      }

      await new Promise((resolve, reject) => {
        let settled = false;
        const c = window.mqtt.connect(wsUrl, {
          clientId,
          username: user || undefined,
          password: pass || undefined,
          clean: true,
          connectTimeout: 12000,
          reconnectPeriod: 5000,
          keepalive: 30,
        });
        mqttClient = c;

        c.on('connect', () => {
          cloudConnected = true;
          c.subscribe(`vivosmart/${deviceId}/resp`, { qos: 1 });
          if (document.body.classList.contains('logged-in')) {
            updateCloudPill(true, deviceId);
          }
          if (!settled) {
            settled = true;
            resolve();
          }
        });

        c.on('message', (topic, payload) => {
          if (topic === `vivosmart/${deviceId}/resp`) {
            handleRespMessage(payload.toString('utf8'));
          }
        });

        c.on('offline', () => {
          cloudConnected = false;
          if (document.body.classList.contains('logged-in')) {
            updateCloudPill(false, deviceId);
          }
        });

        c.on('error', (err) => {
          if (!settled) {
            settled = true;
            try { c.end(true); } catch (_) {}
            reject(err || new Error('فشل الاتصال بخادم MQTT'));
          }
        });

        setTimeout(() => {
          if (!settled) {
            settled = true;
            try { c.end(true); } catch (_) {}
            reject(new Error('انتهت مهلة الاتصال بخادم MQTT (تأكد من العنوان والمنفذ 8084/8884)'));
          }
        }, 13000);
      });

      // Verify device password & HTTP-over-MQTT bridge
      const statusRes = await sendHttpOverMqtt('GET', '/api/status?active=1', '', '', null, 12000);
      if (statusRes.status === 401) {
        try { mqttClient.end(true); } catch (_) {}
        cloudConnected = false;
        return showErr('كلمة مرور جهاز Vivo Smart غير صحيحة ❌');
      }

      try {
        localStorage.setItem(STORAGE_KEY, JSON.stringify(cloudCfg));
      } catch (_) {}

      // Open the full Vivo Smart dashboard seamlessly via native doLogin()!
      const hiddenPwd = document.getElementById('loginPassword');
      if (hiddenPwd) hiddenPwd.value = devPass;
      updateCloudPill(true, deviceId);

      if (typeof window.doLogin === 'function') {
        window.doLogin();
      } else {
        document.body.classList.add('logged-in');
        const overlay = document.getElementById('loginOverlay');
        if (overlay) overlay.style.display = 'none';
        const main = document.getElementById('mainContent');
        if (main) main.style.display = 'block';
        if (typeof window.initDashboard === 'function') {
          window.initDashboard();
        }
      }
    } catch (err) {
      cloudConnected = false;
      const msg = (err && err.message) ? err.message : 'تعذر الاتصال بالسحابة';
      if (msg.includes('unknown_action')) {
        return showErr('يرجى تحديث فيرموير الـ ESP (firmware.bin) أولاً لتفعيل اللوحة الكاملة عبر السحابة.');
      }
      showErr('خطأ: ' + msg);
    }
  }

  document.addEventListener('DOMContentLoaded', buildCloudLoginUI);
})();
