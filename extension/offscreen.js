'use strict';

let current = null;

function end(session, type) {
  if (current !== session) return;
  current = null;
  session.epoch = 0;
  if (session.tap) {
    session.tap.port.onmessage = null;
    session.tap.port.close();
    session.tap.disconnect();
  }
  session.source?.disconnect();
  session.stream?.getTracks().forEach(track => track.stop());
  if (session.ctx) session.ctx.close().catch(() => {});
  if (type) {
    try { session.port.postMessage({ type }); } catch { /* worker closed */ }
  }
}

async function start(s, id) {
  // A tab stream ID is mandatory. Never fall back to an ordinary audio input.
  if (!id || typeof id !== 'string') throw new Error('Missing stream ID');
  const stream = await navigator.mediaDevices.getUserMedia({
    video: false,
    audio: { mandatory: { chromeMediaSource: 'tab', chromeMediaSourceId: id } }
  });
  if (current !== s) {
    stream.getTracks().forEach(track => track.stop());
    return;
  }
  s.stream = stream;
  const [track] = stream.getAudioTracks();
  if (!track || track.readyState !== 'live') throw new Error('No active tab stream');
  track.addEventListener('ended', () => end(s, 'END'), { once: true });
  stream.addEventListener('inactive', () => end(s, 'END'), { once: true });
  const ctx = s.ctx = new AudioContext({ sampleRate: 44100, latencyHint: 'interactive' });
  if (ctx.sampleRate !== 44100) throw new Error('Unsupported rate');

  // tabCapture diverts the selected tab's local sound. Restore it exactly once,
  // even when sending to Discord is paused or the tab is on the other screen.
  s.source = ctx.createMediaStreamSource(stream);
  s.source.connect(ctx.destination);
  await ctx.resume();
  if (current !== s) return;
  await ctx.audioWorklet.addModule(chrome.runtime.getURL('worklet.js'));
  if (current !== s) return;
  s.tap = new AudioWorkletNode(ctx, 'screenrelay-pcm', {
    numberOfInputs: 1, numberOfOutputs: 1, outputChannelCount: [1],
    channelCount: 2, channelCountMode: 'clamped-max'
  });
  s.tap.onprocessorerror = () => end(s, 'ERROR');
  s.tap.port.onmessage = ({ data }) => {
    if (current !== s || !s.epoch || data.epoch !== s.epoch ||
        s.inFlight >= 4 || data.buffer.byteLength !== 3528) return;
    const pcm = btoa(String.fromCharCode(...new Uint8Array(data.buffer)));
    try {
      s.port.postMessage({ type: 'PCM', epoch: s.epoch, data: pcm, time: Date.now() });
      s.inFlight++;
    } catch { end(s); }
  };
  s.source.connect(s.tap);
  s.tap.connect(ctx.destination); // Output is all zeroes.
  s.port.postMessage({ type: 'READY' });
}

chrome.runtime.onConnect.addListener(port => {
  if (port.name !== 'screenrelay-audio' || current) {
    port.disconnect();
    return;
  }
  const s = current = { port, started: false, epoch: 0, inFlight: 0 };
  port.onDisconnect.addListener(() => {
    void chrome.runtime.lastError;
    end(s);
  });
  port.onMessage.addListener(msg => {
    if (current !== s) return;
    if (msg.type === 'START' && !s.started) {
      s.started = true;
      start(s, msg.streamId).catch(() => end(s, 'ERROR'));
    } else if (msg.type === 'ROUTE' && s.tap) {
      s.epoch = Number.isSafeInteger(msg.epoch) && msg.epoch > 0 ? msg.epoch : 0;
      s.tap.port.postMessage(s.epoch);
    } else if (msg.type === 'ACK' && s.inFlight > 0) {
      s.inFlight--;
    }
  });
});

window.addEventListener('pagehide', () => { if (current) end(current); });
