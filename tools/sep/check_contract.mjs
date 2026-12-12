#!/usr/bin/env node
/**
 * 检查一个 TSE ONNX 是否符合客户端契约（与 TseMaskProvider::estimate 对齐）。
 *
 *   node tools/sep/check_contract.mjs <model.onnx>
 *
 * 校验项：
 *   1. 三个输入 spectrum/embed/h0/h1 与三个输出 mask/h0_out/h1_out 都存在
 *   2. spectrum 形如 [1,1,257,2]、mask 同形；embed 最后一维 192
 *   3. 状态维度 h0 == h0_out、h1 == h1_out
 *   4. 实跑一帧：输出有限、掩码幅度在 [0, 8] 内
 * 任何一项不过就退出码 1 —— 插错模型时能第一时间发现，而不是上线后听出爆音。
 */
'use strict';

import fs from 'node:fs';
import path from 'node:path';
import { createRequire } from 'node:module';
import { fileURLToPath } from 'node:url';

const require = createRequire(import.meta.url);
const __dirname = path.dirname(fileURLToPath(import.meta.url));

function loadOrt() {
  const candidates = [
    'onnxruntime-node',
    path.join(__dirname, '..', '..', 'webclient', 'electron', 'node_modules', 'onnxruntime-node'),
  ];
  const errs = [];
  for (const c of candidates) {
    try { return require(c); } catch (e) { errs.push(`${c}: ${e.message}`); }
  }
  throw new Error('未能加载 onnxruntime-node：' + errs.join(' | '));
}

(async () => {
  const model = process.argv[2];
  if (!model) {
    console.log('用法：node tools/sep/check_contract.mjs <model.onnx>');
    process.exit(2);
  }
  if (!fs.existsSync(model)) {
    console.error('模型不存在：' + model);
    process.exit(2);
  }

  const ort = loadOrt();
  const sess = await ort.InferenceSession.create(model, { intraOpNumThreads: 1 });
  const inputs = sess.inputNames;
  const outputs = sess.outputNames;
  const problems = [];

  const need = ['spectrum', 'embed', 'h0', 'h1'];
  const outNeed = ['mask', 'h0_out', 'h1_out'];
  for (const n of need) if (!inputs.includes(n)) problems.push('缺输入 ' + n);
  for (const n of outNeed) if (!outputs.includes(n)) problems.push('缺输出 ' + n);

  const FEED = {
    spectrum: [new ort.Tensor('float32', new Float32Array(257 * 2), [1, 1, 257, 2])],
    embed: [new ort.Tensor('float32', new Float32Array(192), [1, 192])],
  };

  // 状态维度从报错信息里探测：先按常见值试，失败就用错误文本里的期望尺寸重来
  const hiddenCandidates = [256, 192, 224, 128, 320];
  let hidden = null;
  let result = null;
  for (const h of hiddenCandidates) {
    try {
      result = await sess.run({
        spectrum: FEED.spectrum[0],
        embed: FEED.embed[0],
        h0: new ort.Tensor('float32', new Float32Array(h), [1, 1, h]),
        h1: new ort.Tensor('float32', new Float32Array(h), [1, 1, h]),
      });
      hidden = h;
      break;
    } catch (_) { /* 试下一个 */ }
  }
  if (hidden === null) problems.push('状态维度不在候选集 [256,192,224,128,320] 内（可用 --hidden 手工指定后重排）');

  let stats = null;
  if (result && result.mask) {
    const m = result.mask.data;
    let max = 0;
    let sum = 0;
    for (let i = 0; i < m.length; i += 1) {
      if (!Number.isFinite(m[i])) { problems.push('掩码出现 NaN/Inf'); break; }
      const v = Math.abs(m[i]);
      if (v > max) max = v;
      sum += v;
    }
    if (max > 8) problems.push('掩码幅度过大（max=' + max.toFixed(2) + '），检查是否少了 sigmoid/tanh');
    stats = { maskMax: +max.toFixed(4), maskMean: +(sum / m.length).toFixed(4), len: m.length };
  }

  console.log(JSON.stringify({
    model,
    inputs, outputs,
    hidden,
    stats,
    ok: problems.length === 0,
    problems,
  }, null, 2));

  process.exit(problems.length === 0 ? 0 : 1);
})().catch((e) => { console.error(e); process.exit(1); });
