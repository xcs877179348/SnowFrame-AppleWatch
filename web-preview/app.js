'use strict';

const SCENES = {
  meili: {
    id: 'meili',
    title: '梅里雪山',
    short: '梅里',
    subtitle: '卡瓦格博东坡 · 明永冰川',
    elevation: '6,740 m',
    coords: '28.44°N  98.68°E'
  },
  close: {
    id: 'close',
    title: '贡嘎近景',
    short: '贡嘎·近',
    subtitle: '主峰雪脊与岩壁 · 近景',
    elevation: '7,556 m',
    coords: '29.60°N  101.88°E'
  },
  wide: {
    id: 'wide',
    title: '贡嘎远景',
    short: '贡嘎·远',
    subtitle: '蜀山之王全景 · 傍晚金山',
    elevation: '7,556 m',
    coords: '29.60°N  101.88°E'
  }
};
const SCENE_ORDER = ['meili', 'close', 'wide'];

const $ = id => document.getElementById(id);
const watchCanvas = $('watchCanvas');
const iosCanvas = $('iosCanvas');
const watchCtx = watchCanvas.getContext('2d', { alpha: false });
const iosCtx = iosCanvas.getContext('2d', { alpha: false });

// Offscreen full 480x480 buffer from WASM; we crop the pure mountain aperture (348x348)
// to eliminate SnowFrame's recessed desktop shadow-box frame on Apple Watch & iPhone.
const offscreenCanvas = document.createElement('canvas');
offscreenCanvas.width = 480;
offscreenCanvas.height = 480;
const offscreenCtx = offscreenCanvas.getContext('2d', { alpha: false });

let wasm = null;
let imageData = null;
let lastPtr = 0;

let activeScene = 'meili';
let demoMode = false;
let manualMode = false;
let manualMinute = currentChinaMinute();
let lightSecond = manualMinute * 60;
let demoStartMs = 0;

const HUD_ON_RAISE_KEY = 'snowframe.hudOnRaise.v1';
let hudOnRaise = false;
try {
  hudOnRaise = localStorage.getItem(HUD_ON_RAISE_KEY) === '1';
} catch (_) {}

let hudOpen = hudOnRaise;
let hudHideAt = 0;
let hudClockLastMin = -1;

// Live weather state for both Watch & iPhone native HUD overlays
const liveWeather = {
  city: '杭州',
  tempText: '--°',
  cond: '获取中',
  wicon: '⛅',
  wind: '-- m/s',
  humidity: '湿度 --%',
  source: 'Open-Meteo'
};

// Smooth parallax state (matching SnowFrame's return-to-center physics)
let poseX = 0, poseY = 0;
let targetX = 0, targetY = 0;
let recenterAt = 0, recenterStartX = 0, recenterStartY = 0;
let crownVisualOffset = 0;
let pillTimer = 0;

// Mobile gyroscope support
let gyroEnabled = false;
let gyroBaseBeta = null;
let gyroBaseGamma = null;

let lastFrameMs = performance.now();
let lastWind = -999;
let dirty = true;

function currentChinaMinute() {
  const now = new Date();
  const chinaMinutes = Math.floor((now.getTime() / 60000 + 480) % 1440);
  return chinaMinutes < 0 ? chinaMinutes + 1440 : chinaMinutes;
}

function currentChinaSecond() {
  const now = new Date();
  const sec = Math.floor((now.getTime() / 1000 + 8 * 3600) % 86400);
  return sec < 0 ? sec + 86400 : sec;
}

function clamp(v, lo = -1, hi = 1) {
  return Math.max(lo, Math.min(hi, v));
}

function moveToward(a, b, step) {
  return a + Math.max(-step, Math.min(step, b - a));
}

function formatClock(totalSeconds) {
  const s = ((Math.floor(totalSeconds) % 86400) + 86400) % 86400;
  const h = Math.floor(s / 3600);
  const m = Math.floor((s % 3600) / 60);
  return `${String(h).padStart(2, '0')}:${String(m).padStart(2, '0')}`;
}

function showWatchPill(text, sub = '') {
  if (hudOpen) return;
  $('watchPillText').textContent = text;
  $('watchPillSub').textContent = sub;
  $('watchPill').classList.remove('hidden');
  clearTimeout(pillTimer);
  if (!demoMode) {
    pillTimer = setTimeout(() => {
      if (!demoMode) $('watchPill').classList.add('hidden');
    }, 2200);
  }
}

function selectScene(sceneId) {
  if (!wasm || !SCENES[sceneId]) return;
  const ok = sceneId === 'meili'
    ? wasm.selectMeili()
    : wasm.selectWide(sceneId === 'wide' ? 1 : 0);
  if (!ok) return;

  activeScene = sceneId;
  const info = SCENES[sceneId];
  $('peakSubtitle').textContent = `${info.title} · ${info.subtitle}（真实原版 C++ WASM 渲染核）`;
  $('iosPeakTitle').textContent = info.title;
  $('iosPeakElevation').textContent = info.elevation;
  $('iosPeakSub').textContent = info.subtitle;
  $('coordMeta').textContent = info.coords;

  document.querySelectorAll('.scene-card').forEach(btn => {
    btn.classList.toggle('active', btn.dataset.scene === sceneId);
  });
  renderWatchSheetScenes();
  showWatchPill(info.title, info.elevation);
  dirty = true;
}

function setDemoMode(enabled) {
  demoMode = enabled;
  if (demoMode) {
    manualMode = false;
    demoStartMs = performance.now();
  }
  $('demoBtn').classList.toggle('active', demoMode);
  $('demoBtn').textContent = demoMode ? '⏸ 停止延时' : '▶ 30秒昼夜';
  $('watchToggleDemo').textContent = `30 秒昼夜循环：${demoMode ? '开启' : '关闭'}`;
  $('watchToggleDemo').classList.toggle('active', demoMode);
  updateModeLabels();
  if (demoMode) {
    showWatchPill(formatClock(lightSecond), '30s');
  } else {
    $('watchPill').classList.add('hidden');
  }
  dirty = true;
}

function setManualMinute(minute, fromCrown = false) {
  const m = ((Math.round(minute) % 1440) + 1440) % 1440;
  manualMinute = m;
  manualMode = true;
  if (demoMode) setDemoMode(false);
  lightSecond = m * 60;
  $('timeSlider').value = String(m);
  $('timeOutput').textContent = formatClock(lightSecond);
  updateModeLabels();
  if (fromCrown) {
    showWatchPill(formatClock(lightSecond), '表冠');
  }
  dirty = true;
}

function resetToRealTime() {
  manualMode = false;
  if (demoMode) setDemoMode(false);
  lightSecond = currentChinaSecond();
  manualMinute = Math.floor(lightSecond / 60);
  $('timeSlider').value = String(manualMinute);
  $('timeOutput').textContent = formatClock(lightSecond);
  updateModeLabels();
  showWatchPill(formatClock(lightSecond), '实时');
  dirty = true;
}

function formatChinaDate() {
  const china = new Date(Date.now() + 8 * 3600 * 1000);
  const month = china.getUTCMonth() + 1;
  const day = china.getUTCDate();
  const weekdays = ['周日', '周一', '周二', '周三', '周四', '周五', '周六'];
  return `${month}月${day}日 ${weekdays[china.getUTCDay()]}`;
}

function setHudField(name, text) {
  document.querySelectorAll(`[data-hud="${name}"]`).forEach(el => {
    el.textContent = text;
  });
}

function refreshHudDOM() {
  const sec = currentChinaSecond();
  setHudField('clock', formatClock(sec));
  setHudField('date', formatChinaDate());
  setHudField('city', liveWeather.city);
  setHudField('temp', liveWeather.tempText);
  setHudField('cond', liveWeather.cond);
  setHudField('wicon', liveWeather.wicon);
  setHudField('wind', liveWeather.wind);
  setHudField('humidity', liveWeather.humidity);
  setHudField('source', liveWeather.source);
  setHudField('mode', demoMode ? '30秒演示' : manualMode ? '手动日照' : '实时日照');
}

function applyHudVisibility() {
  $('watchHud').classList.toggle('hidden', !hudOpen);
  $('iosHud').classList.toggle('hidden', !hudOpen);
  $('watchDrawerTrigger').classList.toggle('hidden', hudOpen);
  $('hudBtn').classList.toggle('active', hudOpen);
  if (hudOpen) {
    $('watchPill').classList.add('hidden');
    refreshHudDOM();
  }
}

function syncHudOnRaiseUI() {
  const watchBtn = $('watchHudOnRaiseBtn');
  watchBtn.setAttribute('aria-pressed', String(hudOnRaise));
  $('watchHudOnRaiseDesc').textContent = hudOnRaise
    ? '开启：抬腕常驻显示时间与天气'
    : '关闭：抬腕仅显示纯净雪山';

  const iosBtn = $('iosHudOnRaiseBtn');
  iosBtn.textContent = hudOnRaise ? '抬手HUD：开' : '抬手HUD：关';
  iosBtn.classList.toggle('active', hudOnRaise);
}

function setHudOnRaise(enabled) {
  hudOnRaise = Boolean(enabled);
  try {
    localStorage.setItem(HUD_ON_RAISE_KEY, hudOnRaise ? '1' : '0');
  } catch (_) {}
  hudOpen = hudOnRaise;
  hudHideAt = hudOpen && !hudOnRaise ? performance.now() + 12000 : 0;
  syncHudOnRaiseUI();
  applyHudVisibility();
}

function simulateWristRaise() {
  $('watchSheet').classList.add('hidden');
  const mask = $('watchSleepMask');
  mask.classList.add('sleeping');
  setTimeout(() => {
    hudOpen = hudOnRaise;
    hudHideAt = 0;
    applyHudVisibility();
    mask.classList.remove('sleeping');
    if (!hudOnRaise) {
      showWatchPill('抬腕唤醒', '纯净雪山');
    }
  }, 360);
}

function toggleHUD() {
  hudOpen = !hudOpen;
  // Auto-hide after 12s only when HUD-on-raise is OFF (temporary peek mode).
  if (hudOpen && !hudOnRaise) {
    hudHideAt = performance.now() + 12000;
  } else {
    hudHideAt = 0;
  }
  applyHudVisibility();
}

function updateModeLabels() {
  $('solarModeLabel').textContent = demoMode
    ? '30秒昼夜演示'
    : manualMode ? '手动日照' : '实时日照';

  document.querySelectorAll('#presetRow button').forEach(btn => {
    btn.classList.toggle('active', btn.dataset.preset === 'realtime' && !demoMode && !manualMode);
  });
  setHudField('mode', demoMode ? '30秒演示' : manualMode ? '手动日照' : '实时日照');
}

function applyPreset(name) {
  if (!wasm) return;
  if (name === 'realtime') {
    resetToRealTime();
    return;
  }
  // wasm.lightMinute: 0=morning, 1=noon, 2=evening, 3=first light, 4=last light
  const first = wasm.lightMinute(3);
  const noon = wasm.lightMinute(1);
  const evening = wasm.lightMinute(2);
  let targetMin = noon;
  if (name === 'pink') targetMin = first - 15;
  else if (name === 'gold') targetMin = first + 6;
  else if (name === 'noon') targetMin = noon;
  else if (name === 'sunset') targetMin = evening;
  else if (name === 'night') targetMin = 23 * 60;
  setManualMinute(targetMin, true);
}

function releaseParallax() {
  recenterStartX = targetX;
  recenterStartY = targetY;
  recenterAt = performance.now() + 260;
}

function attachInteractiveSurface(element, allowSwipeScene) {
  let active = null;

  element.addEventListener('pointerdown', e => {
    if (e.target.closest('button') || e.target.closest('.watch-sheet')) return;
    element.setPointerCapture(e.pointerId);
    active = {
      id: e.pointerId,
      x0: e.clientX,
      y0: e.clientY,
      moved: false,
      t0: performance.now()
    };
    recenterAt = 0;
  });

  element.addEventListener('pointermove', e => {
    if (!active || active.id !== e.pointerId) return;
    const dx = e.clientX - active.x0;
    const dy = e.clientY - active.y0;
    if (dx * dx + dy * dy > 36) active.moved = true;
    const rect = element.getBoundingClientRect();
    targetX = clamp(dx / (rect.width * 0.36));
    targetY = clamp(-dy / (rect.height * 0.36));
    recenterAt = 0;
  });

  const end = e => {
    if (!active || active.id !== e.pointerId) return;
    const dx = e.clientX - active.x0;
    const dy = e.clientY - active.y0;
    const elapsed = performance.now() - active.t0;
    const wasTap = !active.moved && elapsed < 380;
    active = null;

    if (wasTap) {
      toggleHUD();
    } else if (allowSwipeScene && elapsed < 420 && Math.abs(dx) > 62 && Math.abs(dx) > Math.abs(dy) * 1.4) {
      const idx = SCENE_ORDER.indexOf(activeScene);
      const next = SCENE_ORDER[(idx + (dx < 0 ? 1 : -1) + SCENE_ORDER.length) % SCENE_ORDER.length];
      selectScene(next);
    } else if (allowSwipeScene && elapsed < 420 && dy < -70 && Math.abs(dy) > Math.abs(dx) * 1.4) {
      $('watchSheet').classList.remove('hidden');
    }
    releaseParallax();
  };

  element.addEventListener('pointerup', end);
  element.addEventListener('pointercancel', end);
}

function spinCrown(deltaMinutes) {
  crownVisualOffset += deltaMinutes * 1.4;
  $('crownKnurl').style.backgroundPositionY = `${crownVisualOffset}px`;
  const baseMin = manualMode ? manualMinute : Math.floor(lightSecond / 60);
  setManualMinute(baseMin + deltaMinutes, true);
}

function initDigitalCrown() {
  const crown = $('digitalCrown');
  const watchScreen = $('watchScreen');

  // Wheel over Watch screen OR Digital Crown spins the crown smoothly
  const onWheel = e => {
    e.preventDefault();
    const step = Math.sign(e.deltaY) * 6;
    if (step !== 0) spinCrown(step);
  };
  watchScreen.addEventListener('wheel', onWheel, { passive: false });
  crown.addEventListener('wheel', onWheel, { passive: false });

  // Vertical drag directly on the Digital Crown hardware knob
  let crownDragY = null;
  crown.addEventListener('pointerdown', e => {
    crown.setPointerCapture(e.pointerId);
    crownDragY = e.clientY;
  });
  crown.addEventListener('pointermove', e => {
    if (crownDragY === null) return;
    const dy = e.clientY - crownDragY;
    if (Math.abs(dy) >= 2) {
      spinCrown(dy * 1.6);
      crownDragY = e.clientY;
    }
  });
  crown.addEventListener('pointerup', () => { crownDragY = null; });
  crown.addEventListener('pointercancel', () => { crownDragY = null; });
}

function renderWatchSheetScenes() {
  const container = $('watchSheetScenes');
  container.innerHTML = '';
  for (const id of SCENE_ORDER) {
    const item = SCENES[id];
    const btn = document.createElement('button');
    btn.type = 'button';
    btn.className = `sheet-action${id === activeScene ? ' active' : ''}`;
    btn.textContent = `${item.title} · ${item.elevation}`;
    btn.onclick = () => {
      selectScene(id);
      $('watchSheet').classList.add('hidden');
    };
    container.appendChild(btn);
  }
}

function wmoMeta(code, isDay) {
  if (code === 0 || code === 1) return [isDay ? '☀️' : '🌙', '晴'];
  if (code === 2) return [isDay ? '⛅' : '☁️', '多云'];
  if (code === 3) return ['☁️', '阴'];
  if (code === 45 || code === 48) return ['🌫️', '雾'];
  if ((code >= 51 && code <= 65) || (code >= 80 && code <= 82)) return ['🌧️', '雨'];
  if (code === 56 || code === 57 || code === 66 || code === 67) return ['🌧️', '冻雨'];
  if ((code >= 71 && code <= 77) || code === 85 || code === 86) return ['❄️', '雪'];
  if (code >= 95) return ['⛈️', '雷雨'];
  return ['⛅', '多云'];
}

async function fetchLiveWeather() {
  $('weatherMeta').textContent = 'Open-Meteo 获取中…';
  try {
    let lat = 30.2741, lon = 120.1551, city = '杭州';
    try {
      const geoRes = await fetch('https://ipwho.is/?fields=success,city,latitude,longitude');
      const geo = await geoRes.json();
      if (geo && geo.success && typeof geo.latitude === 'number') {
        lat = geo.latitude;
        lon = geo.longitude;
        if (geo.city) city = geo.city;
      }
    } catch (_) {}

    const url = `https://api.open-meteo.com/v1/forecast?latitude=${lat.toFixed(4)}&longitude=${lon.toFixed(4)}&current=temperature_2m,relative_humidity_2m,wind_speed_10m,wind_direction_10m,is_day,weather_code&wind_speed_unit=ms`;
    const res = await fetch(url);
    const json = await res.json();
    const cur = json && json.current;
    if (cur) {
      const dirs = ['北', '东北', '东', '东南', '南', '西南', '西', '西北'];
      const dirIdx = cur.wind_speed_10m > 0 ? (Math.floor((cur.wind_direction_10m + 22.5) / 45) & 7) : 0;
      const windStr = cur.wind_speed_10m > 0
        ? `${dirs[dirIdx]}风 ${cur.wind_speed_10m.toFixed(1)} m/s`
        : '0.0 m/s';
      const [icon, cond] = wmoMeta(cur.weather_code, cur.is_day !== 0);

      liveWeather.city = city;
      liveWeather.tempText = `${Math.round(cur.temperature_2m)}°`;
      liveWeather.cond = cond;
      liveWeather.wicon = icon;
      liveWeather.wind = windStr;
      liveWeather.humidity = `湿度 ${Math.round(cur.relative_humidity_2m)}%`;
      liveWeather.source = 'Open-Meteo';

      $('weatherMeta').textContent = `${city} ${Math.round(cur.temperature_2m)}°C ${cond} · ${liveWeather.humidity} · ${windStr}`;
      refreshHudDOM();
    }
  } catch (_) {
    liveWeather.cond = '离线';
    liveWeather.source = '本地离线';
    $('weatherMeta').textContent = '离线模式（雪山光照本地计算）';
    refreshHudDOM();
  }
}

async function toggleMobileGyro() {
  const btn = $('gyroBtn');
  if (gyroEnabled) {
    gyroEnabled = false;
    gyroBaseBeta = gyroBaseGamma = null;
    btn.classList.remove('active');
    btn.textContent = '开启手机陀螺仪';
    releaseParallax();
    return;
  }

  if (typeof DeviceOrientationEvent !== 'undefined' && typeof DeviceOrientationEvent.requestPermission === 'function') {
    try {
      const res = await DeviceOrientationEvent.requestPermission();
      if (res !== 'granted') return;
    } catch (_) {
      return;
    }
  }
  gyroEnabled = true;
  gyroBaseBeta = gyroBaseGamma = null;
  btn.classList.add('active');
  btn.textContent = '手机陀螺仪：已开';
}

window.addEventListener('deviceorientation', e => {
  if (!gyroEnabled || e.beta === null || e.gamma === null) return;
  if (gyroBaseBeta === null) {
    gyroBaseBeta = e.beta;
    gyroBaseGamma = e.gamma;
  }
  targetX = clamp((e.gamma - gyroBaseGamma) / 22);
  targetY = clamp((e.beta - gyroBaseBeta) / 18);
  recenterAt = 0;
});

function renderLoop(now) {
  const dtMs = Math.min(55, Math.max(1, now - lastFrameMs));
  lastFrameMs = now;

  if (demoMode) {
    const elapsed = Math.max(0, Math.trunc(now - demoStartMs));
    const nextSec = wasm.demoSecond(elapsed % wasm.cycleMs());
    if (nextSec !== lightSecond) {
      lightSecond = nextSec;
      const m = Math.floor(lightSecond / 60);
      $('timeSlider').value = String(m);
      $('timeOutput').textContent = formatClock(lightSecond);
      $('watchPillText').textContent = formatClock(lightSecond);
      dirty = true;
    }
  } else if (!manualMode) {
    const realSec = currentChinaSecond();
    if (Math.floor(realSec / 60) !== Math.floor(lightSecond / 60)) {
      lightSecond = realSec;
      manualMinute = Math.floor(realSec / 60);
      $('timeSlider').value = String(manualMinute);
      $('timeOutput').textContent = formatClock(lightSecond);
      dirty = true;
    }
  }

  if (!hudOnRaise && hudOpen && hudHideAt > 0 && now >= hudHideAt) {
    hudOpen = false;
    applyHudVisibility();
  }

  const realClockMin = Math.floor(currentChinaSecond() / 60);
  if (realClockMin !== hudClockLastMin) {
    hudClockLastMin = realClockMin;
    refreshHudDOM();
  }

  if (recenterAt && now >= recenterAt) {
    const p = 1 - Math.min(1, (now - recenterAt) / 1450);
    const eased = p * p;
    targetX = recenterStartX * eased;
    targetY = recenterStartY * eased;
    if (p <= 0) recenterAt = 0;
  }

  const prevX = poseX, prevY = poseY;
  const step = dtMs * 0.00218;
  poseX = moveToward(poseX, targetX, step);
  poseY = moveToward(poseY, targetY, step);

  const wind = Math.sin((demoMode ? now : Math.floor(now / 100) * 100) * Math.PI / 32000);
  if (dirty || poseX !== prevX || poseY !== prevY || wind !== lastWind) {
    wasm.animateLight(demoMode ? 1 : 0);
    const clockSec = currentChinaSecond();
    // Always pass hudOpacity = 0 to WASM so we render pure snow mountains;
    // crisp vector HUD is overlaid cleanly in DOM/SwiftUI with safe rounded-corner insets.
    const ptr = wasm.draw(poseX, poseY, wind, lightSecond, 0, clockSec);
    if (!imageData || lastPtr !== ptr || imageData.data.buffer !== wasm.memory.buffer) {
      lastPtr = ptr;
      imageData = new ImageData(new Uint8ClampedArray(wasm.memory.buffer, ptr, 480 * 480 * 4), 480, 480);
    }
    offscreenCtx.putImageData(imageData, 0, 0);

    // Crop cleanly inside SnowFrame's recessed desktop shadow-box opening (66+sx, 66+sy, 348x348)
    // so both Apple Watch and iPhone show pure borderless mountains with full 37-layer parallax.
    const sx = Math.round(poseX * 44);
    const sy = Math.round(poseY * 44);
    const cropX = Math.max(0, Math.min(480 - 348, 66 + sx));
    const cropY = Math.max(0, Math.min(480 - 348, 66 + sy));

    // Watch screen: tall aspect 292x348 centered inside the pure mountain aperture
    watchCtx.drawImage(offscreenCanvas, cropX + 28, cropY, 292, 348, 0, 0, watchCanvas.width, watchCanvas.height);
    // iPhone square frame: full 348x348 pure mountain aperture
    iosCtx.drawImage(offscreenCanvas, cropX, cropY, 348, 348, 0, 0, iosCanvas.width, iosCanvas.height);

    lastWind = wind;
    dirty = false;
  }

  requestAnimationFrame(renderLoop);
}

function wireControls() {
  document.querySelectorAll('.seg-btn').forEach(btn => {
    btn.onclick = () => {
      document.querySelectorAll('.seg-btn').forEach(b => b.classList.remove('active'));
      btn.classList.add('active');
      const grid = $('stageGrid');
      grid.className = `stage-grid mode-${btn.dataset.mode}`;
    };
  });

  document.querySelectorAll('.scene-card').forEach(btn => {
    btn.onclick = () => selectScene(btn.dataset.scene);
  });

  $('timeSlider').addEventListener('input', e => {
    setManualMinute(Number(e.target.value), false);
  });

  document.querySelectorAll('#presetRow button').forEach(btn => {
    btn.onclick = () => applyPreset(btn.dataset.preset);
  });

  $('demoBtn').onclick = () => setDemoMode(!demoMode);
  $('hudBtn').onclick = toggleHUD;
  $('iosHudOnRaiseBtn').onclick = () => setHudOnRaise(!hudOnRaise);
  $('watchHudOnRaiseBtn').onclick = () => setHudOnRaise(!hudOnRaise);
  $('simRaiseBtn').onclick = simulateWristRaise;
  $('recenterBtn').onclick = () => {
    gyroBaseBeta = gyroBaseGamma = null;
    targetX = targetY = 0;
    recenterAt = 0;
  };
  $('weatherRefreshBtn').onclick = fetchLiveWeather;
  $('gyroBtn').onclick = toggleMobileGyro;

  $('watchDrawerTrigger').onclick = () => $('watchSheet').classList.remove('hidden');
  $('watchSideBtn').onclick = () => $('watchSheet').classList.toggle('hidden');
  $('watchSheetClose').onclick = () => $('watchSheet').classList.add('hidden');
  $('watchToggleDemo').onclick = () => setDemoMode(!demoMode);
  $('watchResetReal').onclick = () => {
    resetToRealTime();
    $('watchSheet').classList.add('hidden');
  };
  $('watchToggleHud').onclick = () => {
    $('watchSheet').classList.add('hidden');
    toggleHUD();
  };

  attachInteractiveSurface($('watchScreen'), true);
  attachInteractiveSurface($('iosCanvasWrap'), false);
  initDigitalCrown();

  window.addEventListener('keydown', e => {
    if (e.key === '1') selectScene('meili');
    else if (e.key === '2') selectScene('close');
    else if (e.key === '3') selectScene('wide');
    else if (e.key === 'd' || e.key === 'D') setDemoMode(!demoMode);
    else if (e.key === 'r' || e.key === 'R') resetToRealTime();
    else if (e.code === 'Space') { e.preventDefault(); toggleHUD(); }
    else if (e.key === 'ArrowLeft') { recenterAt = 0; targetX = clamp(targetX - 0.35); }
    else if (e.key === 'ArrowRight') { recenterAt = 0; targetX = clamp(targetX + 0.35); }
    else if (e.key === 'ArrowUp') { recenterAt = 0; targetY = clamp(targetY + 0.35); }
    else if (e.key === 'ArrowDown') { recenterAt = 0; targetY = clamp(targetY - 0.35); }
  });
  window.addEventListener('keyup', e => {
    if (['ArrowLeft', 'ArrowRight', 'ArrowUp', 'ArrowDown'].includes(e.key)) {
      releaseParallax();
    }
  });
}

async function boot() {
  wireControls();
  fetchLiveWeather();

  const [wasmRes, meiliRes, closeRes, wideRes] = await Promise.all([
    fetch('assets/scene.wasm'),
    fetch('assets/MEILI30.BIN'),
    fetch('assets/GGCLOSE.BIN'),
    fetch('assets/GGWIDE.BIN')
  ]);

  const [wasmBuf, meiliBuf, closeBuf, wideBuf] = await Promise.all([
    wasmRes.arrayBuffer(),
    meiliRes.arrayBuffer(),
    closeRes.arrayBuffer(),
    wideRes.arrayBuffer()
  ]);

  const { instance } = await WebAssembly.instantiate(wasmBuf, {
    env: { sin: Math.sin, atan2: Math.atan2 }
  });
  wasm = instance.exports;

  new Uint8Array(wasm.memory.buffer, wasm.meiliPayload(), meiliBuf.byteLength).set(new Uint8Array(meiliBuf));
  new Uint8Array(wasm.memory.buffer, wasm.closePayload(), closeBuf.byteLength).set(new Uint8Array(closeBuf));
  new Uint8Array(wasm.memory.buffer, wasm.payload(), wideBuf.byteLength).set(new Uint8Array(wideBuf));

  selectScene('meili');
  resetToRealTime();
  syncHudOnRaiseUI();
  applyHudVisibility();

  $('watchLoading').classList.add('hidden');
  $('iosLoading').classList.add('hidden');

  requestAnimationFrame(renderLoop);
}

boot().catch(err => {
  console.error(err);
  const msg = '请通过 serve.py 本地服务打开（不要直接双击 file://）';
  $('watchLoading').textContent = msg;
  $('iosLoading').textContent = msg;
});
