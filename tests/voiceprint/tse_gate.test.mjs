/**
 * tse-gate.js 单测（M2 采集链软闸）
 *
 * 覆盖：直通/关闭态、开门与关门滞回、hangover、attack/release 平滑、
 * 舒适噪声电平、帧长不变与就地处理、按注册底噪定阈值、stats 计数。
 * 与 C++ 侧 tests/audio_tests/TestTseProcessor.cpp 的 SoftGateTest 同构。
 */
import { test } from 'node:test';
import assert from 'node:assert/strict';
import { createRequire } from 'node:module';

const require = createRequire(import.meta.url);
const Tse = require('../../webclient/js/tse-gate.js');

const FRAME = 960;

function rms(buf) {
  let s = 0;
  for (let i = 0; i < buf.length; i++) s += buf[i] * buf[i];
  return Math.sqrt(s / Math.max(1, buf.length));
}
function dbfs(x) { return 20 * Math.log10(Math.max(1e-12, x)); }

/** 生成一帧正弦，RMS 精确等于给定 dBFS */
function tone(dbfsLevel, n = FRAME, freq = 440, sr = 48000, phase0 = 0) {
  const amp = Math.pow(10, dbfsLevel / 20) * Math.SQRT2;
  const out = new Float32Array(n);
  for (let i = 0; i < n; i++) out[i] = amp * Math.sin(2 * Math.PI * freq * (i + phase0) / sr);
  return out;
}
function silence(n = FRAME) { return new Float32Array(n); }

function feed(gate, frames, make) {
  const gains = [];
  for (let k = 0; k < frames; k++) {
    const buf = make(k);
    gains.push(gate.process(buf));
    buf._rms = rms(buf);
  }
  return gains;
}

test('默认参数：底噪 -60dBFS 时开门阈值约 -48dBFS、关门阈值 -56dBFS', () => {
  const g = new Tse.FrameGate({ sampleRate: 48000 });
  assert.equal(g.frame, FRAME);
  assert.ok(Math.abs(g.openDbfs - (-48)) < 0.01, `open=${g.openDbfs}`);
  assert.ok(Math.abs(g.closeDbfs - (-56)) < 0.01, `close=${g.closeDbfs}`);
  assert.ok(Math.abs(g.o.closedGain - 0.02) < 1e-9);
});

test('闭门态是静音：输出只有舒适噪声，且远低于输入语音电平', () => {
  const g = new Tse.FrameGate({ sampleRate: 48000 });
  const out = [];
  for (let k = 0; k < 20; k++) {
    const buf = silence();
    g.process(buf);
    out.push(rms(buf));
  }
  const settled = out[out.length - 1];
  assert.ok(settled > 0, '应当有舒适噪声，而不是绝对 0');
  assert.ok(dbfs(settled) < -50, `舒适噪声应很轻，实测 ${dbfs(settled).toFixed(1)}dBFS`);
  assert.equal(g.open, false);
  assert.equal(g.stats.openFrames, 0);
  assert.equal(g.stats.closedFrames, 20);
});

test('语音电平打开闸门：minSpeechFrames 之后增益升到 1，输出接近原信号', () => {
  const g = new Tse.FrameGate({ sampleRate: 48000 });
  const inLevel = -20;
  const gains = [];
  let lastRatio = 0;
  for (let k = 0; k < 20; k++) {
    const buf = tone(inLevel);
    const before = rms(buf);
    gains.push(g.process(buf));
    lastRatio = rms(buf) / before;
  }
  assert.equal(g.open || gains[gains.length - 1] > 0.9, true);
  assert.ok(gains[gains.length - 1] > 0.95, `稳态增益应接近 1，实测 ${gains[gains.length - 1]}`);
  assert.ok(Math.abs(dbfs(lastRatio)) < 1.0, `稳态输出电平偏差应 <1dB，实测 ${dbfs(lastRatio).toFixed(2)}dB`);
  assert.equal(g.stats.openFrames, 20 - 2, '前 2 帧是 minSpeechFrames 的判定期');
});

test('单帧短促尖峰不足以开门（防抖）', () => {
  const g = new Tse.FrameGate({ sampleRate: 48000 });
  g.process(tone(-10));
  assert.equal(g.open, false, 'minSpeechFrames=3，单帧不应开门');
  g.process(silence());
  g.process(tone(-10));
  assert.equal(g.open, false, '不连续的两帧不应开门');
});

test('hangover：语音停止后保持开启 hangoverFrames 帧再关门', () => {
  const g = new Tse.FrameGate({ sampleRate: 48000 });
  for (let k = 0; k < 6; k++) g.process(tone(-20));
  assert.equal(g.open, true);
  let stillOpenFrames = 0;
  for (let k = 0; k < 20; k++) {
    g.process(silence());
    if (g.open) stillOpenFrames++;
    else break;
  }
  assert.equal(stillOpenFrames, g.o.hangoverFrames, '关闭应恰好推迟 hangoverFrames 帧');
});

test('attack 快、release 慢：开门 5ms 内到位，关门 80ms 后仍在压', () => {
  const g = new Tse.FrameGate({ sampleRate: 48000 });
  // 用 -20dBFS 打开
  for (let k = 0; k < 8; k++) g.process(tone(-20));
  const afterOpen = g.gain;
  assert.ok(afterOpen > 0.95);

  // 语音停 → 增益按 release 下降；160ms(8帧 hangover) 之后开始压
  for (let k = 0; k < 9; k++) g.process(silence());
  const midGain = g.gain;
  assert.ok(midGain > 0.5, `hangover 期间增益应基本保持，实测 ${midGain.toFixed(3)}`);

  // 再 20ms：仍然远高于 closedGain，说明是平滑衰减而非跳变
  for (let k = 0; k < 1; k++) g.process(silence());
  assert.ok(g.gain > g.o.closedGain, 'release 不应在一帧内跳到 closedGain');
  assert.ok(g.gain < midGain, 'release 应当单调下降');
});

test('不改变帧长、不改数组引用、就地处理', () => {
  const g = new Tse.FrameGate({ sampleRate: 48000 });
  const buf = tone(-20);
  const ref = buf;
  g.process(buf);
  assert.equal(buf.length, FRAME);
  assert.equal(buf, ref, '应就地处理，不返回新数组');
  for (let i = 0; i < buf.length; i++) assert.ok(Number.isFinite(buf[i]));
});

test('createGate 用注册时实测底噪定阈值，并夹在 [-80,-30]', () => {
  const g = Tse.createGate({ stats: { noiseThreshold: -62 } });
  assert.ok(Math.abs(g.openDbfs - (-50)) < 0.01, `open=${g.openDbfs}`);

  const quiet = Tse.createGate({ stats: { noiseThreshold: -120 } });
  assert.equal(quiet.o.noiseDbfs, -80, '过低的底噪要夹到 -80');

  const loud = Tse.createGate({ stats: { noiseThreshold: -5 } });
  assert.equal(loud.o.noiseDbfs, -30, '过高的底噪要夹到 -30');

  const none = Tse.createGate(null);
  assert.equal(none.o.noiseDbfs, Tse.DEFAULTS.noiseDbfs, '没有声纹时退回默认 -60');
});

test('没有声纹时 status().enrolled 为 false（Node 无 localStorage）', () => {
  const st = Tse.status();
  assert.equal(st.enrolled, false);
  assert.equal(st.modelReady, false);
  assert.equal(Tse.enabled(), false);
  assert.equal(Tse.loadProfile(), null);
});

test('localStorage 中的设置项控制 enabled()', () => {
  const store = new Map();
  globalThis.localStorage = {
    getItem: (k) => (store.has(k) ? store.get(k) : null),
    setItem: (k, v) => store.set(k, String(v)),
    removeItem: (k) => store.delete(k),
  };
  try {
    store.set('nevo_settings_v1', JSON.stringify({ target_speaker: true }));
    assert.equal(Tse.enabled(), true);
    store.set('nevo_settings_v1', JSON.stringify({ target_speaker: false }));
    assert.equal(Tse.enabled(), false);
    store.set('nevo_settings_v1', 'not-json');
    assert.equal(Tse.enabled(), false, '坏 JSON 必须安全地当作关闭');

    store.set('nevo.voiceprint.profile.v1', JSON.stringify({ version: 1, device: 'abc', createdAt: 1 }));
    const st = Tse.status();
    assert.equal(st.enrolled, true);
    assert.equal(st.device, 'abc');
  } finally {
    delete globalThis.localStorage;
  }
});

test('reset() 回到关闭态，可从关闭态重新淡入', () => {
  const g = new Tse.FrameGate({ sampleRate: 48000 });
  for (let k = 0; k < 10; k++) g.process(tone(-20));
  assert.ok(g.gain > 0.9);
  g.reset();
  assert.equal(g.gain, 0);
  assert.equal(g.open, false);
  assert.equal(g.stats.frames, 0);
  for (let k = 0; k < 10; k++) g.process(tone(-20));
  assert.ok(g.gain > 0.9, '重置后应当能再次打开');
});

test('10 秒 48kHz 语音的实时性（Node，参考值）', () => {
  const g = new Tse.FrameGate({ sampleRate: 48000 });
  const frames = 500; // 10s
  const t0 = process.hrtime.bigint();
  for (let k = 0; k < frames; k++) g.process(tone(-20));
  const ms = Number(process.hrtime.bigint() - t0) / 1e6;
  const rtf = ms / 1000 / (frames * FRAME / 48000);
  console.log(`[ RTF ] tse-gate 48kHz: ${rtf.toFixed(5)} (${ms.toFixed(1)} ms / 10s 音频)`);
  assert.ok(rtf < 0.02, `软闸应远快于实时，实测 RTF=${rtf.toFixed(5)}`);
});
