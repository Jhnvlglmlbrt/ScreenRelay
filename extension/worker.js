'use strict';

const NATIVE = 'com.screenrelay.tab';
const IDLE = 'Share this tab’s audio (Ctrl+Shift+Y)';
const PERIOD = 180, FRESH = 550, MAX_AUDIO = 4;
let current = null;
let documents = Promise.resolve();

// The native host identifies the target as primary or secondary, not by
// Chrome's unrelated display IDs. Ambiguous layouts are never guessed.
function validBounds(r) {
  return r && [r.left, r.top, r.width, r.height].every(Number.isSafeInteger) &&
    r.width > 0 && r.height > 0 && Number.isSafeInteger(r.width * r.height);
}
function intersection(a, b) {
  const x = Math.min(a.left + a.width, b.left + b.width) - Math.max(a.left, b.left);
  const y = Math.min(a.top + a.height, b.top + b.height) - Math.max(a.top, b.top);
  return Math.max(0, x) * Math.max(0, y);
}
function validLayout(displays) {
  return Array.isArray(displays) && displays.length >= 1 && displays.length <= 2 &&
    displays.every(d => d && typeof d.isPrimary === 'boolean' && d.isEnabled !== false &&
      !d.isUnified && !d.mirroringSourceId && !d.mirroringDestinationIds?.length &&
      validBounds(d.bounds)) &&
    displays.filter(d => d.isPrimary).length === 1 &&
    (displays.length === 1 || intersection(displays[0].bounds, displays[1].bounds) === 0);
}
function matchesDisplay(tab, win, displays, role) {
  // active is per-window. Focus may be in a game on a different monitor.
  if (!tab || !tab.active || tab.discarded || tab.frozen || tab.status === 'loading' ||
      !win || win.id !== tab.windowId || !Number.isInteger(win.id) ||
      !['normal', 'maximized', 'fullscreen'].includes(win.state) ||
      !validBounds(win) || !validLayout(displays) ||
      !['PRIMARY', 'SECONDARY'].includes(role)) return false;
  const target = displays.find(d => d.isPrimary === (role === 'PRIMARY'));
  return !!target && intersection(win, target.bounds) > win.width * win.height / 2;
}

let lastBadge = '';
function badge(text, label) {
  if (lastBadge === text + label) return;
  lastBadge = text + label;
  const color = { LIVE: '#08785F', WAIT: '#835400', ERR: '#B12239' }[text] || '#31415C';
  const title = 'ScreenRelay — ' + label + (current
    ? '. Click again on the selected tab to stop or on another tab to switch' : '');
  Promise.all([
    chrome.action.setBadgeBackgroundColor({ color }),
    chrome.action.setBadgeText({ text }),
    chrome.action.setTitle({ title })
  ]).catch(() => {});
}

// Serialize document lifetimes so closing an old capture cannot tear down a new one.
function documentTask(task) {
  const work = documents.then(task);
  documents = work.catch(() => {});
  return work;
}
async function closeDocument() {
  const found = await chrome.runtime.getContexts({ contextTypes: ['OFFSCREEN_DOCUMENT'] });
  if (found.length) await chrome.offscreen.closeDocument();
}
function stop(s, error = '') {
  if (!s || current !== s) return;
  current = null;
  clearInterval(s.timer);
  try { s.audio?.disconnect(); } catch {}
  try { s.native?.postMessage('MUTE'); } catch {}
  try { s.native?.disconnect(); } catch {}
  documentTask(closeDocument);
  badge(error ? 'ERR' : '', error || IDLE);
}
function hostError(s) {
  stop(s, 'Connection lost. Select “One Chrome tab” in ScreenRelay and try again');
}

function send(s, payload, kind = payload) {
  if (s !== current) return;
  if (s.pending.length >= 10) return hostError(s);
  s.pending.push({ kind, at: performance.now() });
  if (kind === 'PCM') s.inFlight++;
  try { s.native.postMessage(payload); } catch { hostError(s); }
}
function toAudio(s, message) {
  try { s.audio.postMessage(message); }
  catch { stop(s, 'Tab capture ended. Click to retry'); }
}
function mute(s, reason) {
  if (current !== s) return;
  if (s.epoch) {
    s.epoch = 0;
    toAudio(s, { type: 'ROUTE', epoch: 0 });
    send(s, 'MUTE');
  }
  if (current === s) badge('WAIT', reason);
}

function hostReply(s, role) {
  if (current !== s) return;
  const request = s.pending.shift();
  if (!request || !['PRIMARY', 'SECONDARY', 'PAUSED', 'STOP'].includes(role)) return hostError(s);
  if (request.kind === 'PCM') s.inFlight--;
  if (role === 'STOP') return stop(s, request.kind === 'HELLO'
    ? 'Select “One Chrome tab” in ScreenRelay and click “Open LIVE” first' : '');
  // A backlog of old responses must not grant fresh permission.
  s.confirmed = request.at;
  if (s.role !== role) {
    s.role = role;
    invalidate(s);
  }
}
function receive(s, msg) {
  if (current !== s) return;
  if (msg.type === 'END') return stop(s);
  if (msg.type === 'ERROR') return stop(s, 'Could not capture audio. Try again on a regular web page');
  if (msg.type === 'READY') {
    s.ready = true;
    return invalidate(s);
  }
  if (msg.type !== 'PCM') return;
  toAudio(s, { type: 'ACK' });
  if (current !== s || !s.epoch || msg.epoch !== s.epoch) return;
  const now = performance.now();
  if (now - s.checked > FRESH || now - s.confirmed > FRESH)
    return mute(s, 'Checking the display and connection');
  if (s.inFlight >= MAX_AUDIO || Math.abs(Date.now() - msg.time) > 160) return;
  if (typeof msg.data === 'string' && msg.data.length === 4704) send(s, msg.data, 'PCM');
}

async function check(s) {
  if (current !== s || !s.ready || !s.role || s.role === 'PAUSED' || s.detached) return;
  if (s.loading) return mute(s, 'Waiting for the selected tab to load');
  if (s.checking) { s.repeat = true; return; }
  s.checking = true;
  const version = s.version;
  const started = performance.now();
  try {
    const tab = await chrome.tabs.get(s.id);
    if (current !== s || version !== s.version) return;
    if (tab.id !== s.id || tab.discarded) return stop(s);
    s.windowId = tab.windowId;
    if (!tab.active) return mute(s, 'Another tab is active in this window');
    if (tab.status === 'loading') return mute(s, 'Waiting for the selected tab to load');
    const [win, displays] = await Promise.all([
      chrome.windows.get(tab.windowId), chrome.system.display.getInfo()
    ]);
    if (current !== s || version !== s.version) return;
    if (!validLayout(displays)) return mute(s, 'Use one display or two in Extend mode');
    if (!matchesDisplay(tab, win, displays, s.role))
      return mute(s, 'Show the tab’s window on the selected display');
    const now = performance.now();
    if (now - started > FRESH || now - s.confirmed > FRESH)
      return mute(s, 'Checking the display and connection');
    s.checked = started;
    if (!s.epoch) {
      s.epoch = ++s.serial;
      toAudio(s, { type: 'ROUTE', epoch: s.epoch });
    }
    if (current === s) badge('LIVE', 'Sharing audio from the selected tab');
  } catch {
    if (current === s && version === s.version) mute(s, 'Could not locate the window');
  } finally {
    s.checking = false;
    if (s.repeat && current === s) { s.repeat = false; void check(s); }
  }
}

function invalidate(s) {
  if (current !== s) return;
  s.version++;
  mute(s, s.role === 'PAUSED' ? 'Audio muted in ScreenRelay' : 'Checking the tab’s location');
  void check(s);
}
function poll(s) {
  if (current !== s) return;
  const now = performance.now();
  if (s.pending.length && now - s.pending[0].at > 2500) return hostError(s);
  if (!s.ready && now - s.begin > 8000) return stop(s, 'Tab timed out. Click to retry');
  if (s.epoch && (now - s.checked > FRESH || now - s.confirmed > FRESH))
    mute(s, 'Checking the display and connection');
  if (s.role && !s.pending.some(p => p.kind === 'POLL')) send(s, 'POLL');
  void check(s);
}

async function start(tab) {
  if (!Number.isInteger(tab?.id) || tab.id < 0 || !tab.active) {
    badge('ERR', 'Select a tab and try again');
    return;
  }
  const s = current = {
    id: tab.id, windowId: tab.windowId, begin: performance.now(),
    loading: tab.status === 'loading',
    pending: [], inFlight: 0, serial: 0, epoch: 0, version: 0,
    ready: false, confirmed: -Infinity, checked: -Infinity
  };
  badge('WAIT', 'Connecting to the tab');
  try {
    s.native = chrome.runtime.connectNative(NATIVE);
    s.native.onMessage.addListener(value => hostReply(s, value));
    s.native.onDisconnect.addListener(() => {
      void chrome.runtime.lastError;
      if (current === s) hostError(s);
    });
    s.timer = setInterval(() => poll(s), PERIOD);
    send(s, 'HELLO');
    await documentTask(async () => {
      if (current !== s) return;
      await closeDocument();
      if (current !== s) return;
      await chrome.offscreen.createDocument({
        url: 'offscreen.html', reasons: ['USER_MEDIA'],
        justification: 'Capture audio from the selected tab and keep it playing on your device.'
      });
    });
    if (current !== s) return;
    const streamId = await chrome.tabCapture.getMediaStreamId({ targetTabId: s.id });
    if (current !== s) return;
    const port = s.audio = chrome.runtime.connect({ name: 'screenrelay-audio' });
    port.onMessage.addListener(msg => receive(s, msg));
    port.onDisconnect.addListener(() => {
      void chrome.runtime.lastError;
      if (current === s) stop(s, 'Capture ended. Click to retry');
    });
    toAudio(s, { type: 'START', streamId });
  } catch {
    stop(s, 'Could not connect. Select “One Chrome tab” in ScreenRelay and try again on a regular web page');
  }
}

// Both the toolbar button and Chrome's _execute_action shortcut are explicit
// user gestures. No focus, activation or navigation event can choose a new ID.
chrome.action.onClicked.addListener(tab => {
  if (current) {
    const same = current.id === tab?.id;
    stop(current);
    if (same) return;
  }
  void start(tab);
});
chrome.tabs.onRemoved.addListener(id => { if (id === current?.id) stop(current); });
chrome.tabs.onReplaced.addListener((_, id) => { if (id === current?.id) stop(current); });
chrome.tabs.onUpdated.addListener((id, change) => {
  if (id !== current?.id) return;
  if (change.discarded) return stop(current);
  // Chrome's tab stream persists across navigations. Flush audio and invalidate
  // pending geometry checks, then recheck the same tab after its page loads.
  if (change.status === 'loading' || change.status === 'complete') {
    current.loading = change.status === 'loading';
    invalidate(current);
  }
});
chrome.tabs.onActivated.addListener(({ tabId, windowId }) => {
  if (current && (tabId === current.id || windowId === current.windowId)) invalidate(current);
});
chrome.tabs.onDetached.addListener(id => {
  if (id !== current?.id) return;
  current.detached = true;
  invalidate(current);
});
chrome.tabs.onAttached.addListener((id, { newWindowId }) => {
  if (id !== current?.id) return;
  current.detached = false;
  current.windowId = newWindowId;
  invalidate(current);
});
chrome.windows.onBoundsChanged.addListener(win => {
  if (win.id === current?.windowId) invalidate(current);
});
chrome.system.display.onDisplayChanged.addListener(() => {
  if (current) invalidate(current);
});
