'use strict';

// 20 ms of interleaved stereo PCM, 44100 Hz. AudioContext handles resampling.
// This branch is a silent tap. Local listening has its own direct connection.
class ScreenRelayPCM extends AudioWorkletProcessor {
  constructor() {
    super();
    this.epoch = 0;
    this.index = 0;
    this.samples = new DataView(new ArrayBuffer(882 * 4));
    this.port.onmessage = ({ data }) => {
      this.epoch = Number.isSafeInteger(data) && data > 0 ? data : 0;
      this.index = 0; // Never carry a partial packet across a mute or a move.
    };
  }

  toPCM(x) {
    if (!Number.isFinite(x)) return 0;
    return Math.max(-32768, Math.min(32767, Math.round(x * (x < 0 ? 32768 : 32767))));
  }

  process(inputs) {
    if (!this.epoch) return true;
    const left = inputs[0]?.[0];
    if (!left) {
      this.index = 0;
      return true;
    }
    const right = inputs[0][1] || left;
    for (let i = 0; i < left.length; i++) {
      this.samples.setInt16(this.index, this.toPCM(left[i]), true);
      this.samples.setInt16(this.index + 2, this.toPCM(right[i]), true);
      this.index += 4;
      if (this.index === 3528) {
        const buffer = this.samples.buffer;
        this.port.postMessage({ epoch: this.epoch, buffer }, [buffer]);
        this.samples = new DataView(new ArrayBuffer(3528));
        this.index = 0;
      }
    }
    return true;
  }
}
registerProcessor('screenrelay-pcm', ScreenRelayPCM);
