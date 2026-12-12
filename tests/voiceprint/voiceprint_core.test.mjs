/**
 * 声纹注册向导纯逻辑单测（Node，无需浏览器/麦克风）
 *
 * 跑法：node tests/voiceprint/voiceprint_core.test.mjs
 * 覆盖：电平/SNR 估计、占位嵌入的确定性与判别力、单人校验、软闸门限行为、
 *       质检汇总的三态判定、WAV 头、FFT 正确性。
 */
import assert from 'node:assert/strict';
import { createRequire } from 'node:module';
import path from 'node:path';
import { fileURLToPath } from 'node:url';

const require = createRequire(import.meta.url);
const here = path.dirname(fileURLToPath(import.meta.url));
const Core = require(path.join(here, '..', '..', 'webclient', 'js', 'voiceprint.js'));

const SR = Core.SR;
let pass = 0;
const failures = [];

function test(name, fn) {
  try {
    fn();
    pass++;
    console.log(`  ok   ${name}`);
  } catch (e) {
    failures.push({ name, e });
    console.log(`  FAIL ${name}\n       ${e.message}`);
  }
}

// ---------------------------------------------------------------- 信号工具

function rng(seed) {
  let s = seed >>> 0;
  return () => {
    s ^= s << 13; s ^= s >>> 17; s ^= s << 5;
    return ((s >>> 0) / 0xffffffff) * 2 - 1;
  };
}

function noise(seconds, amp, seed) {
  const n = Math.round(seconds * SR);
  const out = new Float32Array(n);
  const r = rng(seed);
  for (let i = 0; i < n; i++) out[i] = r() * amp;
  return out;
}

/** 合成元音：基频 + 三个共振峰，用来区分「不同音色」 */
function voice(seconds, f0, formants, amp, seed) {
  const n = Math.round(seconds * SR);
  const out = new Float32Array(n);
  const r = rng(seed || 1);
  for (let i = 0; i < n; i++) {
    const t = i / SR;
    let v = 0;
    for (let h = 1; h <= 12; h++) {
      const f = f0 * h;
      let g = 0;
      for (const [fc, bw, gain] of formants) g += gain / (1 + Math.pow((f - fc) / bw, 2));
      v += (g / h) * Math.sin(2 * Math.PI * f * t);
    }
    // 轻微噪声 + 包络，避免纯音过于理想
    out[i] = amp * (0.7 * v + 0.3 * r() * 0.15);
  }
  return out;
}

const FORMANT_A = [[700, 130, 1.0], [1220, 160, 0.6], [2600, 200, 0.3]];
const FORMANT_B = [[380, 90, 1.0], [2200, 180, 0.7], [3100, 220, 0.4]];

// ---------------------------------------------------------------- 电平 / SNR

test('dbfs: 满幅正弦约 -3dBFS，静音为 -120', () => {
  const s = new Float32Array(SR).map((_, i) => Math.sin((2 * Math.PI * 440 * i) / SR));
  const db = Core.dbfs(Core.frameRms(s, 0, s.length));
  assert.ok(Math.abs(db - (-3.01)) < 0.2, `got ${db}`);
  assert.equal(Core.dbfs(0), -120);
});

test('frameDbfs: 20ms 一帧，10s 音频 500 帧', () => {
  const dbs = Core.frameDbfs(noise(10, 0.1, 7), SR);
  assert.equal(dbs.length, 500);
});

test('SNR 估计：语音段 -20dBFS + 噪声段 -60dBFS 应约 40dB', () => {
  const speech = voice(3, 120, FORMANT_A, 0.2, 3);
  const silence = noise(2, 0.002, 4);
  const all = new Float32Array(speech.length + silence.length);
  all.set(speech, 0); all.set(silence, speech.length);
  const dbs = Core.frameDbfs(all, SR).sort((a, b) => a - b);
  const noiseDb = Math.max(-90, Core.percentile(dbs, 0.2));
  const speechDb = Core.percentile(dbs, 0.9);
  assert.ok(speechDb - noiseDb > 25, `snr=${(speechDb - noiseDb).toFixed(1)}`);
});

test('削波比例：把信号乘 8 后应远超 0.1%', () => {
  const s = voice(2, 120, FORMANT_A, 0.3, 9);
  let clip = 0;
  for (let i = 0; i < s.length; i++) if (Math.abs(s[i] * 8) >= 0.999) clip++;
  assert.ok(clip / s.length > 0.001, `clipRatio=${clip / s.length}`);
});

// ---------------------------------------------------------------- 嵌入

test('embed: 维度 192 且 L2 归一化', () => {
  const e = Core.embed(voice(2, 120, FORMANT_A, 0.2, 5), SR);
  assert.equal(e.length, Core.EMBED_DIM);
  let n = 0;
  for (const v of e) n += v * v;
  assert.ok(Math.abs(Math.sqrt(n) - 1) < 1e-5, `norm=${Math.sqrt(n)}`);
});

test('embed: 同一段音频（加不同噪声种子）余弦 > 0.97', () => {
  const a = Core.embed(voice(2, 120, FORMANT_A, 0.2, 1), SR);
  const b = Core.embed(voice(2, 120, FORMANT_A, 0.2, 2), SR);
  const c = Core.cosine(a, b);
  assert.ok(c > 0.97, `cos=${c.toFixed(4)}`);
});

test('embed: 不同音色（共振峰差异大）余弦明显低于同一人', () => {
  const a = Core.embed(voice(2, 120, FORMANT_A, 0.2, 1), SR);
  const b = Core.embed(voice(2, 210, FORMANT_B, 0.2, 1), SR);
  const same = Core.cosine(a, Core.embed(voice(2, 120, FORMANT_A, 0.2, 3), SR));
  const diff = Core.cosine(a, b);
  assert.ok(diff < same - 0.05, `diff=${diff.toFixed(3)} same=${same.toFixed(3)}`);
});

test('embed: 空输入返回全零且不崩', () => {
  const e = Core.embed(new Float32Array(0), SR);
  assert.equal(e.length, 192);
  assert.ok(e.every((v) => v === 0));
});

// ---------------------------------------------------------------- 单人校验

test('singleSpeakerCheck: 同一人分段 → 通过', () => {
  const a = voice(3, 120, FORMANT_A, 0.2, 11);
  const b = voice(3, 120, FORMANT_A, 0.2, 12);
  const r = Core.singleSpeakerCheck(new Float32Array([...a, ...b]), SR);
  assert.ok(r.segments >= 2, `segments=${r.segments}`);
  assert.ok(r.pass, `minCos=${r.minCos}`);
});

test('singleSpeakerCheck: 两段拼接（前后不同人）→ 检出低相似度', () => {
  const a = voice(3, 120, FORMANT_A, 0.2, 11);
  const b = voice(3, 210, FORMANT_B, 0.2, 13);
  const r = Core.singleSpeakerCheck(new Float32Array([...a, ...b]), SR);
  assert.ok(r.minCos < Core.THRESHOLDS.singleSpeakerMinCos, `minCos=${r.minCos.toFixed(3)}`);
  assert.equal(r.pass, false);
});

test('singleSpeakerCheck: 太短 → 段数不足，不判失败', () => {
  const r = Core.singleSpeakerCheck(voice(0.5, 120, FORMANT_A, 0.2, 1), SR);
  assert.ok(r.segments < 2);
});

// ---------------------------------------------------------------- 软闸

test('gatePreview: 嘈杂背景（-40dB）静音段被压 15dB 以上，语音段基本保留', () => {
  const speech = voice(2, 120, FORMANT_A, 0.25, 21);
  const sil = noise(2, 0.01, 22);   // 约 -40dBFS 的底噪
  const input = new Float32Array([...speech, ...sil]);
  const out = Core.gatePreview(input, SR);

  const speechIn = Core.frameRms(input, 0, speech.length);
  const speechOut = Core.frameRms(out, 0, speech.length);
  const silIn = Core.frameRms(input, speech.length, sil.length);
  const silOut = Core.frameRms(out, speech.length + SR * 0.3, sil.length - SR * 0.3);

  const speechGainDb = 20 * Math.log10(speechOut / speechIn);
  assert.ok(speechGainDb > -1.5, `speech gain ${speechGainDb.toFixed(2)} dB`);
  const attenDb = 20 * Math.log10(silOut / silIn);
  assert.ok(attenDb < -15, `silence atten ${attenDb.toFixed(1)} dB`);
});

test('gatePreview: 本来就很安静时不会灌进更响的嘶声', () => {
  const speech = voice(2, 120, FORMANT_A, 0.25, 21);
  const sil = noise(2, 0.002, 22);   // 约 -59dBFS
  const input = new Float32Array([...speech, ...sil]);
  const out = Core.gatePreview(input, SR);
  const silIn = Core.frameRms(input, speech.length, sil.length);
  const silOut = Core.frameRms(out, speech.length + SR * 0.3, sil.length - SR * 0.3);
  assert.ok(silOut < silIn * 1.2, `in=${silIn} out=${silOut}`);
});

test('gatePreview: 输出长度不变且无 NaN', () => {
  const input = noise(1.5, 0.1, 31);
  const out = Core.gatePreview(input, SR);
  assert.equal(out.length, input.length);
  assert.ok(out.every((v) => Number.isFinite(v)));
});

test('gatePreview: 关闭态注入舒适噪声，不是绝对零', () => {
  const silence = new Float32Array(SR);
  const out = Core.gatePreview(silence, SR);
  const rms = Core.frameRms(out, SR * 0.5, SR * 0.4);
  assert.ok(rms > 1e-5 && rms < 1e-2, `rms=${rms}`);
});

test('gatePreview: 单帧尖峰不打开闸门（minSpeech 抑制）', () => {
  const inp = new Float32Array(SR);
  for (let i = 0; i < 160; i++) inp[SR / 2 + i] = 0.5;   // 10ms 尖峰
  const out = Core.gatePreview(inp, SR);
  const after = Core.frameRms(out, SR / 2 + 320, 320);
  assert.ok(after < 0.05, `after=${after}`);
});

// 回归：连续说话、静音只占 10% 时，用「全段 20 分位」会把噪声估高，
// 有效语音被算少（实测 36s 语音只量出 13s，正常用户被判不合格）。
// 正确做法是用句间静音窗估噪声底。

test('estimateNoiseDbfs: 优先取句间静音，不被连续语音拉高', () => {
  const parts = [];
  const gapRanges = [];
  const gapAmp = 3e-4;                     // ≈ -70 dBFS 的本底噪声
  let off = 0;
  for (let i = 0; i < 3; i++) {
    const s = voice(6, 140 + i * 12, FORMANT_A, 0.2, 7 + i);
    parts.push(s); off += s.length;
    const g = noise(1.5, gapAmp, 31 + i);
    gapRanges.push([off, off + g.length]);
    parts.push(g); off += g.length;
  }
  const all = new Float32Array(off);
  let w = 0;
  for (const p of parts) { all.set(p, w); w += p.length; }

  const est = Core.estimateNoiseDbfs(all, SR, gapRanges);
  const truth = Core.dbfs(gapAmp / Math.sqrt(3));   // 均匀分布 RMS = amp/√3
  assert.ok(Math.abs(est - truth) < 6, `est=${est.toFixed(1)} truth=${truth.toFixed(1)}`);

  const naive = Core.percentile(Core.frameDbfs(all, SR).sort((a, b) => a - b), 0.2);
  assert.ok(naive > est + 15, `分位数法应明显高估：naive=${naive.toFixed(1)} est=${est.toFixed(1)}`);
});

test('estimateNoiseDbfs: 静音帧不足时退回全段 10 分位', () => {
  const s = noise(3, 0.05, 5);
  const est = Core.estimateNoiseDbfs(s, SR, []);
  const truth = Core.dbfs(0.05 / Math.sqrt(3));
  assert.ok(Math.abs(est - truth) < 2, `est=${est.toFixed(1)} truth=${truth.toFixed(1)}`);
});

// ---------------------------------------------------------------- 质检汇总

function mkSession(over) {
  return Object.assign({
    peakDbfs: -18,
    clipRatio: 0.0001,
    snrDb: 22,
    voicedSec: 30,
    sentences: [{ durationSec: 12 }, { durationSec: 11 }, { durationSec: 10 }],
    speaker: { segments: 4, minCos: 0.82, pass: true },
  }, over || {});
}

test('evaluate: 全部达标 → pass 且无 fail', () => {
  const r = Core.evaluate(mkSession());
  assert.equal(r.pass, true);
  assert.equal(r.checks.length, 6);
  assert.ok(r.checks.every((c) => c.status === 'pass'));
});

test('evaluate: SNR 过低 → fail', () => {
  const r = Core.evaluate(mkSession({ snrDb: 8 }));
  assert.equal(r.pass, false);
  assert.equal(r.checks.find((c) => c.id === 'snr').status, 'fail');
});

test('evaluate: 电平偏低但在硬下限以上 → 仅 warn', () => {
  const r = Core.evaluate(mkSession({ peakDbfs: -30 }));
  assert.equal(r.pass, true);
  assert.equal(r.checks.find((c) => c.id === 'peak').status, 'warn');
});

test('evaluate: 削波超标 → fail', () => {
  const r = Core.evaluate(mkSession({ clipRatio: 0.02 }));
  assert.equal(r.checks.find((c) => c.id === 'clip').status, 'fail');
});

test('evaluate: 有效语音不足 → fail', () => {
  const r = Core.evaluate(mkSession({ voicedSec: 12 }));
  assert.equal(r.checks.find((c) => c.id === 'voiced').status, 'fail');
});

test('evaluate: 单人校验偏低 → fail，段数不足 → warn', () => {
  assert.equal(Core.evaluate(mkSession({ speaker: { segments: 5, minCos: 0.3 } }))
    .checks.find((c) => c.id === 'speaker').status, 'fail');
  assert.equal(Core.evaluate(mkSession({ speaker: { segments: 1, minCos: 1 } }))
    .checks.find((c) => c.id === 'speaker').status, 'warn');
});

// 回归：UI 在 state===DONE 时就 buildSession，曾导致最后一句还没入表、sentences 为空数组，
// 「每句时长」检查因为空数组 some() 恒为 false 而永远 pass（假绿）。下面三例锁住这个行为。

test('evaluate: 句子数不足 → 每句时长 fail（空 sentences 不能算通过）', () => {
  const none = Core.evaluate(mkSession({ sentences: [] }));
  const noneCheck = none.checks.find((c) => c.id === 'length');
  assert.equal(noneCheck.status, 'fail');
  assert.equal(noneCheck.value, '0 / 3 句');
  assert.equal(none.pass, false);

  const one = Core.evaluate(mkSession({ sentences: [{ durationSec: 12 }] }));
  assert.equal(one.checks.find((c) => c.id === 'length').value, '1 / 3 句');
  assert.equal(one.checks.find((c) => c.id === 'length').status, 'fail');
});

test('evaluate: 句数够但有短句 → 仅 warn', () => {
  const r = Core.evaluate(mkSession({ sentences: [{ durationSec: 12 }, { durationSec: 5 }, { durationSec: 9 }] }));
  assert.equal(r.checks.find((c) => c.id === 'length').status, 'warn');
  assert.equal(r.pass, true);
});

test('evaluate: expectedSentences 跟随实际提示词数量（fast 模式 1 句）', () => {
  const r = Core.evaluate(mkSession({
    sentences: [{ durationSec: 2 }], expectedSentences: 1,
  }));
  const c = r.checks.find((x) => x.id === 'length');
  assert.equal(c.value, '1 / 1 句');
  assert.equal(c.status, 'warn', '句数够但太短只应 warn');
});

// ---------------------------------------------------------------- FFT / WAV

test('fft: 单频 bin 的幅度与位置正确', () => {
  const n = 512;
  const re = new Float64Array(n);
  const im = new Float64Array(n);
  for (let i = 0; i < n; i++) re[i] = Math.cos((2 * Math.PI * 32 * i) / n);
  Core.fft(re, im);
  const mag = (k) => Math.hypot(re[k], im[k]);
  assert.ok(Math.abs(mag(32) - n / 2) < 1e-6, `bin32=${mag(32)}`);
  assert.ok(mag(10) < 1e-6);
});

test('toWav: 44 字节头 + 16bit 单声道数据', () => {
  const s = new Float32Array(SR);
  const buf = Core.toWav(s, SR);
  const v = new DataView(buf);
  assert.equal(buf.byteLength, 44 + SR * 2);
  assert.equal(String.fromCharCode(...new Uint8Array(buf, 0, 4)), 'RIFF');
  assert.equal(v.getUint32(24, true), SR);
  assert.equal(v.getUint16(22, true), 1);
});

// ---------------------------------------------------------------- 结果

console.log(`\n${pass} passed, ${failures.length} failed`);
if (failures.length) {
  for (const f of failures) console.error(`\n${f.name}\n${f.e.stack}`);
  process.exit(1);
}
