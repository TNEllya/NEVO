# 从「自研模型」切到开源方案：迁移记录

日期：2026-12-04　对应决定：用户要求「根据建议路线进行替换，删除自研模型及技术」。

## 0. 一句话结论

自研 TSE 模型（合成语料训练的 2.95M CRN）已整体删除；降噪这一格换成 **DeepFilterNet3（48 kHz、流式、状态递归）**，模型与推理都跑在客户端主进程，**默认关闭、设置页可开**。目标说话人提取（TSE）不再维护自研权重，预留 WeSep 训练导出的接入位，48k↔16k 桥与残留软闸保留。

## 1. 为什么要删（不是拍脑袋）

对自研模型做掩码诊断（工具 `tools/tse_model/mask_probe.mjs`，已随目录删除）：

| 指标 | 干净参考音 | 混合音自估（用户实际情形） |
|---|---|---|
| 平均掩码 \|m\| | 0.2419 | 0.2321 |
| 掩码 <0.7 的频点占比 | 91.2% | 92.8% |
| 被移除的能量 | −10.6 dB | −10.1 dB |
| **SI-SDRi** | **−0.29 dB** | **−0.40 dB** |

两个参考音嵌入的余弦是 **0.9766** —— 编码器几乎不区分「谁是谁」。也就是说模型学到的是「全频段压低 10 dB」，不是「挑人」。用户听到的「降噪前后没区别」是它的真实能力，不是参数没调好。

## 2. 删掉了什么

| 类型 | 内容 |
|---|---|
| 训练与评测 | 整个 `tools/tse_model/`（280.8 MB，含 `train.py`、`models.py`、`audio_dsp.py`、`synth.py`、`export_tse.py`、`eval_*.py`、`run_eval.mjs`、`bench_ort.py`、`web_bench/`） |
| 权重 | `tse.onnx`（11.8 MB）、`tse_embed.onnx`（0.46 MB），客户端 `resources/models/` 内同名文件 |
| 主进程推理 | `main.js` 的「目标说话人分离（TSE）推理服务」整段（`tseModelPath`/`tseEmbedPath`/`startTseService`/`setupTseService` 与 7 个 IPC，1041→838 行）、`webclient/electron/tse-host.js` |
| 预加载桥 | `preload.js` 的 `window.nevoTse`（49 行） |
| 渲染层 | `webclient/js/tse-pipeline.js`、`media.js` 里的 `tsePipe` 分支、`voiceprint-ui.js` 的 `computeModelEmbedding()` |
| 页面与入口 | `webclient/tse-test.html`、`webclient/js/tse-test.js`、设置页「模型实测」按钮、`nevo_gateway.spec` 里对应条目 |
| 测试 | `tests/voiceprint/tse_pipeline.test.mjs`（被测模块已不存在） |

**保留**（属于工程胶水，不属于模型）：

- `webclient/js/tse-gate.js`：零延迟残留软闸（双阈值 + hangover + 跟随底噪的舒适噪声），开关仍叫「只收录我的声音」。
- `src/core/src/audio/TseStage.cpp` + `TseProcessor` + `SoftGate`：48k↔16k 桥（1008 样本延迟，21 ms）与通用掩码管线；换成 WeSep 的 16k 模型时直接复用，无需改链路。
- `onnxruntime-node` 依赖：DFN3 也用同一条原生推理路径。

## 3. 换上了什么：DeepFilterNet3

### 3.1 模型来源与契约

- 权重：DeepFilterNet3 v0.5.6 的**流式 ONNX 导出**（社区包 `yuyun2000/SpeechDenoiser/48k/denoiser_model.onnx`，16.1 MB，SHA-256 前缀 `fe5eb64f…`）。上游代码 MIT/Apache-2.0 双许可，**权重许可仍需随分发再核一遍**。
- 图内自带 DSP（STFT / Vorbis 窗 / ERB / 深度滤波），只暴露：

  | 方向 | 名称 | 形状 |
  |---|---|---|
  | 入 | `input_frame` | float32[480]（10 ms @48k） |
  | 入 | `states` | float32[45304]（递归状态，跨帧携带） |
  | 入 | `atten_lim_db` | float32[]（压制上限，0 = 不限制） |
  | 出 | `enhanced_audio_frame` | float32[480] |
  | 出 | `new_states` | float32[45304] |
  | 出 | `lsnr` | float32[1]（估计信噪比） |

- 独立复现校验：Python 逐帧跑 10 s 素材（1002 帧），与仓库自带参考输出 `out.wav` 的 **SI-SDR 72.85 dB、最大绝对误差 3.15e-05** → 契约无误。
- **算法延迟 480 样本（10 ms）**；渲染侧再排一块（20 ms），端到端约 30 ms。

### 3.2 接线位置

```
麦克风 → AudioWorklet(960/20ms) → [DFN3 主进程推理] → 软闸 → VAD → Opus(48kbps)
                                   ↑ ipc: dfn:frame（串行，45304 维状态不能并发）
```

- `webclient/electron/dfn-host.js`：`DfnHost`（`init/processHalf(480)/processBlock(960)/reset`，内部延迟线把「输出晚 1 帧」补成对外固定 480 延迟）。
- `webclient/electron/main.js`：`setupDfnService()` 注册 `dfn:start|frame|status|reset|stop`，模型懒加载；启动时 `startupLog('[dfn] model: …')`。
- `webclient/electron/preload.js`：`window.nevoDfn`。
- `webclient/js/media.js`：`readDfnSetting()`（读 `nevo_settings_v1.dfn_enabled`）+ `createDfnPipe()`（一块排队，推理跟不上时原样放行保持时延稳定）。
- `webclient/index.html`：设置 → 音频 → **「AI 降噪」开关**（`data-setting="dfn_enabled"`，默认关）。

### 3.3 实测性能

| 场景 | 线程 | 每 20 ms 块 | RTF |
|---|---|---|---|
| Node 直跑 `dfn-host.js --bench` | 1 | 9.02 ms | 0.451 |
| 同上 | 2 | 8.38 ms | 0.419 |
| 同上 | 4 | 7.15 ms | 0.357 |
| **打包客户端内自检**（Electron 主进程） | 2 | 9.21 ms | **0.461** |

结论：**能用，但贵** —— 连续通话会常驻约半个核。因此默认关闭，开关文案里直接写「开启后单核约多占 35%」。

### 3.4 怎么自检

```powershell
$env:NEVO_DFN_SELFTEST = '1'
.\NEVO.exe
# 客户端目录 startup.log 里应出现：
# [dfn] model: …\resources\models\deepfilter3.onnx
# [dfn][selftest] {"initMs":469,"perBlockMs":9.21,"rtf":0.461,"frames":240,"latencySamples":480}
```

## 4. TSE 那一格怎么办：WeSep，但要先有语料

自研权重删了之后，**「两人同时说话只保留机主」这件事目前没有可用模型**：开关打开时只剩「降噪 + 停顿压制」，设置页文案已如实写「只做噪声门限，重叠的人声分不开」。

下一步（代码位置已经留好，缺的是数据）：

1. 用 [WeSep](https://github.com/wenet-e2e/wesep)（Apache-2.0）的 SpeakerBeam/USEF-TSE 配方，在 30~60 分钟真实录音上微调；
2. 导出 16 kHz 的掩码模型，契约对齐 `TseMaskProvider::estimate(spectrum, bins, mask)`；
3. 复用现成的 `TseStage`（48k↔16k 桥）与 `SoftGate`（残留压制），**协议、服务端、Opus 参数都不用动**；
4. 评估沿用 `SI-SDRi` + 「被移除的能量 / 平均掩码」两个现场指标，避免再出现「只是变小声」。

## 5. 回归

| 项目 | 结果 |
|---|---|
| C++ `audio_test.exe` | **181 tests / 16 suites PASSED，exit=0** |
| `node tests/voiceprint/voiceprint_core.test.mjs` | 29 passed / 0 failed |
| `node tests/voiceprint/tse_gate.test.mjs` | 12 passed / 0 failed |
| 客户端启动 | 6 `NEVO-runtime` + 1 网关；`index.html 200`；`tse-test.html` 已 404（预期） |
| 设置页 `ui_check.mjs` | ok=true（12 项） |
| DFN 自检 | 见 §3.4，模型路径解析正确、240 帧跑通 |

## 6. 风险与遗留

1. **权重许可**：DFN3 代码 MIT/Apache-2.0，但预训练权重是否可随客户端分发需再确认（上游 issue #700 至今无明确答复）。若要商用，建议用法务能接受的训练数据自己重训一份，或换 Apache-2.0 明确覆盖权重的替代品。
2. **RTF 0.46**：笔记本连续通话会明显发热；后续可试 int8 动态量化（预计降 30~40%）或把降噪放在更省电的 16k 模型上。
3. **TSE 空缺**：没有真实语料就没有可用的分离模型，这是本次迁移最关键的功能欠账。
4. `webclient/js/app.js` 工作区版本落后于暂存区（视频通话相关代码被移除了 500 余行，`index.html` 仍留 9 处旧标记）——属于用户自己的在途改动，本次迁移**没有动它**。
