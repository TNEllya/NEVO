> **状态：已被取代。** 本文记录的自研 TSE 模型（合成语料训练的 CRN）已于 2026-12-04 整体删除，
> 降噪改为 DeepFilterNet3，TSE 推理层预留 WeSep。现状与迁移细节见 [voiceprint-opensource-migration.md](voiceprint-opensource-migration.md)。

# 目标说话人分离（TSE）M3 开发测试报告

> 日期：2026-11-20
> 范围：用户 m01405 的「1,2,3 按顺序做」——①训练管线与真模型 ②推理落到主进程原生 ORT ③C++ 软闸自适应底噪 + Android 接线。
> 前序：`docs/voiceprint-tse-m1-report.md`（DSP 骨架 + 注册向导）、`docs/voiceprint-tse-m2-report.md`（接入编码链 + 占位模型 + 客户端集成）。
> 方案：`docs/voiceprint-target-speaker-plan.md`。

---

## 0. 结论速览

| # | 任务 | 状态 | 关键结果 |
|---|------|------|----------|
| 1 | 训练管线 + 真模型 | ✅ 完成（数据是合成的） | teacher 8.99M / student 2.95M；蒸馏后留出说话人 **SI-SDRi 3.46 dB**；导出 ONNX 11.8MB，流式一致性 **1.03e-6** |
| 2 | 推理落到主进程 | ✅ 代码完成并实测 | onnxruntime-node 2 线程 **2.5~2.9 ms/帧（RTF 0.13~0.15，p95 3.1~3.8 ms）**，比 ORT-WASM 快 3.8 倍 |
| 3 | C++ 软闸自适应 + Android | ✅ C++ 已验证 / ⚠️ Android 未构建 | 舒适噪声跟随房间底噪；181 个 C++ 用例全绿；Android 的 DataStore 读写、设置开关、开麦前下发嵌入全部接好，**本机无 JDK/SDK/NDK，无法编译验证** |

**必须同时说明的三件事**（避免误读成「功能做好了」）：

1. **训练语料是程序合成的，不是人声。** 仓库里没有任何真实录音，M3 用的是 `tools/tse_model/synth.py` 生成的「类人声」+ 镜像源法 RIR。分数只能证明**管线闭环**，不代表真人场景效果。方案里定的 150~300 人真实语料仍是硬前置。
2. **端到端实测这一支只有 −0.29 dB**（8 秒、SIR 0 dB、混响参考音），而留出说话人平均是 +3.46 dB。差额来自「注册音带混响」这个域差异，见 §4.3。
3. **Electron 的 IPC 缝合线本机没法验证**（渲染进程调试端口不可用，见 §6）。已验证的是它调用的两个模块：`tse-host.js`（ORT）与 `tse-dsp.js`（48k↔16k + STFT + CRM），两者跑在同一条链路上，且与 torch 参考实现的输出一致到 0.01 dB；另有 9 个 Node 用例覆盖渲染进程侧的 `tse-pipeline.js`（预垫帧数、顺序、**推理失败透传原始帧**、异常、非 960 帧长直通、reset/stop）。

---

## 1. 第 1 项：训练管线与模型

### 1.1 文件

| 文件 | 职责 |
|---|---|
| `tools/tse_model/synth.py` | 参数化「类人声」合成（f0 + 三共振峰 + 抖动 + 气声），镜像源法 RIR，白/粉/嘈杂噪声 |
| `tools/tse_model/audio_dsp.py` | 与 `src/core/src/audio/dsp/Stft.cpp` 同构的 STFT/iSTFT + CRM 复数乘 + SI-SDR |
| `tools/tse_model/models.py` | `ConvBlock` / `SpeakerEncoder` / `CausalTse` / `build_teacher` / `build_student` |
| `tools/tse_model/data.py` | 在线合成数据；48 训练 / 12 验证说话人，**按说话人划分，不跨集** |
| `tools/tse_model/train.py` | SI-SDR 损失 + 谱收敛 + 蒸馏；AdamW + 余弦退火；验证集算 SI-SDRi |
| `tools/tse_model/export_tse.py` | 导出流式 ONNX（T=1 固定形状）+ 说话人编码器 ONNX + 流式一致性校验 |
| `tools/tse_model/make_eval_clip.py` | 造一段 8 秒「两人同时说话」评测片段（48kHz，SIR 0 dB / SNR 25 dB） |
| `tools/tse_model/run_eval.mjs` | 用端上同一套 JS（`tse-dsp.js` + `tse-host.js`）跑完整链路，输出 RTF 与分离结果 |
| `tools/tse_model/eval_sisdr.py` | 按 1008 样本延迟对齐后算 SI-SDR / SI-SDRi |
| `tools/tse_model/eval_torch.py` | torch 参考实现，用来判断差异出在模型还是端上链路 |
| `tools/tse_model/probe_eval.py` | 诊断：干净参考音 vs 混响参考音、2.4s vs 8s、不同 SIR/SNR |

### 1.2 数据

- 每个说话人固定一组 f0 / 共振峰 / 语速 / 气声比例，句子之间音节包络随机；
- 目标与干扰各自过一个 RIR（rt60 0.15~0.6s），按 SIR −5~10 dB 混合，再按 SNR 10~30 dB 加噪；
- 参考音（算声纹嵌入用）**60% 概率做混响 + 噪声增强**——理由见 §2.5，这一条是 M3 最重要的修正。

### 1.3 模型结构

两个模型共用一套骨架，差别在宽度与 GRU 方向：

| | 通道 | GRU | 参数量 | 用途 |
|---|---|---|---|---|
| teacher | 128 | 双向 ×2 层，hidden 224 | **8.99M** | 教师（非因果，只训练时用） |
| student | 96 | 单向 ×2 层，hidden 192 | **2.95M** | 端上部署 |
| 说话人编码器 | — | — | 0.115M | 参考谱 → 192 维嵌入 |

骨架要点：

- 编码：4 层 `Conv2d(2→64, kernel (1,5))`，**时间维 kernel 恒为 1**。端上每帧只喂一帧谱，卷积一旦跨时间，T=1 与 T>1 就不再等价；
- 声纹条件：`x = x + Linear(embed)`（加法 FiLM）；
- 频率瓶颈：`AvgPool2d((1,8))` 把 257 bin 压成 32 频带，再送 GRU（不做这一步 GRU 输入是 16448 维，参数量会到 13.77M）；
- 时间建模：只有 GRU 的隐状态，故「整段前向」与「逐帧带状态前向」数学等价；
- 输出：`Linear → nearest 插值回 257 bin → 2 层卷积 → Conv(1,5) → 2 通道`，即 CRM 掩码的实部/虚部。

### 1.4 训练结果（12 个留出说话人，合成语料）

| 模型 | 步数 | val@中途 | 最终 SI-SDRi |
|---|---|---|---|
| teacher | 200（batch 6，约 3.6s/步） | 2.48 dB @100 / 1.94 dB @200 | **3.26 dB** |
| student（蒸馏 teacher） | 300（约 3.6s/步） | 2.95 dB @150 / 2.52 dB @300 | **3.46 dB** |

学生反而比教师高 0.2 dB——因为验证集是 12 个说话人的小样本，这个量级的差别不显著。

### 1.5 导出与流式一致性

```
wrote tools/tse_model/out/tse.onnx (11.8 MB)
streaming parity: max |mask_stream - mask_full| = 1.028e-06
wrote tools/tse_model/out/tse_embed.onnx (0.46 MB)
```

ONNX 契约（与 `TseMaskProvider::estimate` / `TseHost.processFrame` 对齐）：

```
spectrum [1,1,257,2] + embed [1,192] + h0/h1 [1,1,192]
  -> mask [1,1,257,2] + h0_out/h1_out
```

### 1.6 这一段踩的坑

1. **`GroupNorm(1, C)` 把时间维也纳入了统计量**，整段前向与逐帧前向的掩码差 0.25（几乎不可用）。改成「把 T 折进 batch、在 (C,1,F) 上归一化」后降到 5e-7，ONNX 侧 1.03e-6。这是「因果模型」的隐藏陷阱：只要有任何一层在 T 维做归一化/池化，流式就是假的。
2. **参考音只用干声训练 → 端上一注册就崩。** 诊断表（`probe_eval.py`）：同一条 8 秒片段，干净参考音 +7.63 dB，混响参考音只有 **+0.45 dB**。加入混响/噪声增强后，2.4s 情形从 +1.20 提到 **+4.72**，8s 情形 +0.45 → +1.03。
3. `torch.onnx.export` 在 opset 17 不支持 `aten::view_as_complex`——编码器改成从实部/虚部直接算 `log1p(sqrt(re²+im²))`。
4. `train.py` 存的是 `enc.state_dict()` 不是模块，导出时直接 `EncoderOnnx(ck["encoder"])` 会得到 `OrderedDict`，报 `'collections.OrderedDict' object is not callable`。
5. `CausalTse.forward` 在训练路径只返回 mask，导出流式图时给了 3 个输出名 → `number of output names provided (3) exceeded number of outputs (1)`；改成「传了 h0/h1 就返回 (mask, h0, h1)」。
6. `make_eval_clip.py` 把 16kHz 合成信号直接按 48kHz 写盘，8 秒的片段变成 2.66 秒（而且音调高了 3 倍）；`scipy.signal.resample_poly` 上采样后才对。
7. `data.py` 里 `synth.convolve` 用了模块名但只 `from synth import ...`，NameError；补 `import synth`。

---

## 2. 第 2 项：推理落到主进程

### 2.1 模块

| 文件 | 内容 |
|---|---|
| `webclient/electron/tse-host.js` | `TseHost`：加载 ONNX、维护 GRU 隐状态、`processFrame(spectrum, embed)`；`--bench` CLI |
| `webclient/electron/tse-dsp.js` | 48k↔16k（49 抽头 Kaiser，β=8，fc 7.2kHz）、`StftStream`、`TseChannel`、`spectraForEmbed` |
| `webclient/js/tse-pipeline.js` | 渲染进程侧异步管道：预垫 4 帧（80ms），稳态队列恒定，欠载补静音并记 underruns，推理失败**透传原始帧** |
| `webclient/electron/main.js` | `setupTseService()` 注册 6 个 IPC：`tse:start/frame/embed/status/reset/stop`；`tse:frame` 必须串行（STFT 相位与 GRU 状态都有顺序依赖） |
| `webclient/electron/preload.js` | `window.nevoTse` 暴露同样的 6 个方法 |
| `webclient/js/media.js` | worklet 帧处理顺序改为 **TSE 管道 → 软闸 → VAD → 编码**（VAD 判断真正要发出去的信号） |
| `webclient/js/voiceprint-ui.js` | 注册保存时调 `nevoTse.embed()` 把 192 维写进档案（`embedModel: 'tse-embed-192'`） |

### 2.2 延迟分解

| 环节 | 延迟 |
|---|---|
| 48k↔16k 重采样（抽取 + 插值） | 48 样本（1ms） |
| TSE 的 STFT 帧 | 960 样本（20ms） |
| `TseChannel` 总延迟 | **1008 样本 = 21ms** |
| 异步管道预垫 4 帧 | 80ms |
| **合计（不含网络）** | **≈101ms** |

方案给的是 ≤80ms 附加延迟——现在超了 21ms，主因是 IPC 往返要预垫帧。若把推理挪进 `utilityProcess` 共享内存（或渲染进程内 worker），预垫可降到 2 帧，总量回到 ~61ms。

### 2.3 RTF 实测（student 2.95M，20ms 帧预算 20ms）

| 路径 | 单帧 mean | p95 | RTF mean | RTF p95 |
|---|---|---|---|---|
| onnxruntime-node，threads=2 | **2.5~2.9ms** | 3.1~3.8ms | **0.13~0.15** | 0.15~0.19 |
| onnxruntime-web WASM 单线程（M2 占位模型） | 11.07ms | 14ms | 0.553 | 0.70 |

真模型比 M2 的占位模型还快一点（hidden 192 vs 224），**桌面端 RTF 预算 0.25 达成**。

M2 报告里记的「2.48ms / RTF 0.124」复现不了，已在 `docs/voiceprint-tse-m2-report.md` 就地更正为「2 线程 ≈4.1ms / RTF 0.20（p95 0.37）」。

### 2.4 两个工程细节

- **隐状态维度不能写死。** onnxruntime-node 1.18 不暴露 `inputMetadata`，`TseHost` 改成初始化时用 0 帧探测（192/224/256/128/320 依次试），不匹配会抛错，命中的就是真实维度。
- **注册录音是 16kHz，链路是 48kHz。** `spectraForEmbed` 两条路径都支持；实测同一段音频 48k 与 16k 两种喂法算出的 192 维嵌入**余弦相似度 1.0000**，注册页走 16k 不会踩到采样率坑。

### 2.5 软闸仍留在链路里

TSE 之后还有一级 `tse-gate.js` 能量软闸（双阈值 + hangover + 随底噪变化的舒适噪声）。它是「残留兜底」：机主停顿时把残留和底噪一起压下去，避免「背景里有个人在小声说话」的效果。

---

## 3. 第 3 项：C++ 自适应底噪 + Android 接线

### 3.1 C++ `SoftGate`

- 新增 `adaptive_comfort_noise`（默认开）、`noise_floor_min_dbfs`（−80）、`noise_floor_max_dbfs`（−30）、`comfort_noise_offset_db`（−3）；
- 最小值跟踪：下降 `+= 0.25·(x−floor)`、上升 `+= 0.002·(x−floor)`（≈10s 时间常数），数字静音（< −100 dBFS）直接跳过；
- 只在关门分支更新底噪，注入幅度 `= dbfsToAmp(floor − 3dB) · (1 − gain)`。

新增用例 `SoftGateTest.AdaptiveComfortNoiseFollowsRoomFloor`：−50 dBFS 房间 2000 帧后底噪落在 −50±3 dB、噪声峰值 < 房间 RMS×1.5；−95 dBFS 输入被 `noise_floor_min_dbfs` 截到 −80±1。

回归：`build\bin\Release\audio_test.exe` → **181 tests / 16 suites PASSED，exit=0**。

### 3.2 Android

- `mobile/android/native/jni_audio.cpp`：模块级 `g_tse_stage` / `g_tse_enabled`；新增 `nativeSetTargetSpeakerEnabled`、`nativeSetSpeakerEmbedding`、`nativeTargetSpeakerLatency`；`nativeEncodeOpus` 在拿到 PCM 之后、`opus_encode` 之前过一遍 TSE（仅当 `n % 960 == 0`，而 `VoiceEngine` 的 `FRAME_SAMPLES=1920` 正好整除）；
- `mobile/android/native/CMakeLists.txt`：把 `TseStage.cpp`、`TseProcessor.cpp`、`Fft.cpp`、`Stft.cpp`、`SoftGate.cpp` 加进 `nevo_jni`（这些只依赖标准库）；
- `NativeAudioEngine.kt` / `VoiceEngine.kt`：三个方法透传 JNI，旧 so 没符号时 catch 住返回 false。
- **声纹的读写与开关（本轮补齐）**：
  - `core/datastore/NevoPreferences.kt`：新增 `KEY_TARGET_SPEAKER_ENABLED` / `KEY_TARGET_SPEAKER_EMBEDDING`，`targetSpeakerEnabled: Flow<Boolean>`、`targetSpeakerEmbedding: Flow<FloatArray?>`（逗号分隔、`Locale.US` 定量 6 位小数——避免某些地区把小数点写成逗号与分隔符打架）、`setTargetSpeakerEnabled`、`setTargetSpeakerEmbedding(null)` 即清除；
  - 新增 `feature/voice/data/TargetSpeakerSettings.kt`：`EMBEDDING_DIM = 192`；`apply(preferences, voiceEngine)` 读开关与嵌入 → 交给 native → **只有 native 接受嵌入才真的启用**（否则开着只是白加 21ms 延迟），返回 `Result(requested, applied, reason)`；
  - `feature/channel/ui/ChannelViewModel.kt`：开麦之前调用 `TargetSpeakerSettings.apply(...)`，失败只 warn，不影响通话；
  - `feature/settings/ui/SettingsContent.kt`：新增「Target Speaker」一节——开关（未录声纹时 disabled）、说明文案、「清除声纹」按钮。

**未验证**：该 native CMake 至今没接入 Gradle（缺 libsodium/opus 的 Android 预编译库）；本机 `C:\Android` 不存在、SDK 里没有 platforms/NDK、也没有 JDK，所以 Kotlin 与 C++ 都**没有编译过**。能保证的只有：接口与 `src/core` 一致、State 键名与桌面端语义一致、逻辑与桌面端 `tse-gate.js`/`media.js` 对齐。Android 端也还没有录制向导（桌面端有），声纹需要从桌面端导出后导入。

---

## 4. 端到端评测

### 4.1 做法

`make_eval_clip.py` 生成 8 秒 48kHz 片段（SIR 0 dB、SNR 25 dB），`run_eval.mjs` 用**端上同一套 JS**（`tse-dsp.js` + `tse-host.js`）逐 960 样本跑完，写 `separated.wav`，`eval_sisdr.py` 按 1008 样本延迟对齐后算 SI-SDRi。

### 4.2 结果

| 指标 | 值 |
|---|---|
| 帧数 / 时长 | 400 帧 / 8.0 s |
| 初始化 | 210 ms |
| 单帧 mean / p95 | 2.94 ms / 3.81 ms（RTF 0.147 / 0.19） |
| SI-SDR 混合 | −0.11 dB |
| SI-SDR 分离后 | −0.40 dB |
| **SI-SDRi** | **−0.29 dB** |

同一段音频用 `eval_torch.py`（torch 参考实现，不经过任何 JS）跑：**−0.29 dB**，逐位吻合到 0.01 dB。这说明 JS 端链路（重采样、STFT、CRM、掩码应用）与训练时的数学习完全一致——问题不在端上实现。

### 4.3 为什么是负的：参考音域差异

`probe_eval.py` 把变量拆开（同一个训练好的模型）：

| 条件 | 增强前 | 增强后 |
|---|---|---|
| 训练同款 2.4s，干净参考音 | +2.49 | +2.55 |
| 训练同款 2.4s，**混响参考音** | +1.20 | **+4.72** |
| 留出说话人 2.4s，干净参考音 | +7.67 | +8.10 |
| 留出说话人 8s SIR0 SNR25，干净参考音 | +7.63 | +7.84 |
| 留出说话人 8s SIR0 SNR25，**混响参考音** | +0.45 | **+1.03** |
| 留出说话人 2.4s SIR−5 SNR10，干净参考音 | +5.91 | +6.25 |

结论：**模型对「参考音（注册录音）」的条件极其敏感**。真实注册必然带混响，所以端到端只能拿到 +1 dB 量级，而 8 秒 + SIR 0 dB 这一支更差（−0.29 dB 的片段里，说话人又是随机抽的一个）。

这解释了为什么「留出说话人 3.46 dB」与「端到端 −0.29 dB」不矛盾：前者用干净参考音，后者用混响参考音。

### 4.4 测试汇总

| 套件 | 结果 |
|---|---|
| `build\bin\Release\audio_test.exe` | **181 passed / 16 suites，exit=0** |
| `node tests\voiceprint\voiceprint_core.test.mjs` | **29 passed** |
| `node tests\voiceprint\tse_gate.test.mjs` | **12 passed** |
| `node tests\voiceprint\tse_pipeline.test.mjs` | **9 passed**（预垫/顺序/失败透传/异常/非 960 直通/reset/stop） |
| `node tools\tse_model\run_eval.mjs` | 400 帧，RTF 0.147，见 §4.2 |
| 导出流式一致性 | 1.028e-6 |

---

## 5. 缺陷与修正（D1–D7）

| # | 缺陷 | 影响 | 修正 |
|---|---|---|---|
| D1 | `GroupNorm` 在时间维做归一化 | 流式推理与整段推理不等价（掩码差 0.25） | 逐帧归一化，差降到 5e-7 |
| D2 | 参考音只做干声 | 混响注册音下 SI-SDRi 从 +7.6 掉到 +0.45 | 参考音 60% 做混响+噪声增强 |
| D3 | `CausalTse.forward` 不返回隐状态 | ONNX 导出直接失败 | 有状态时返回 `(mask, h0, h1)` |
| D4 | 编码器导出用 `view_as_complex` | opset 17 不支持，导出失败 | 用实部/虚部直接算幅度 |
| D5 | `TseHost.hidden` 写死 224 | 真实模型 192，推理抛维度错 | 初始化时探测 |
| D6 | `make_eval_clip` 采样率错位 | 8s 片段变 2.66s，音调 ×3 | `resample_poly` 上采样到 48k |
| D7 | M2 报告的 RTF 数字复现不了 | 高估了原生 ORT 的余量 | 在 M2 报告就地更正为 4.1ms / 0.20 |

---

## 6. 已知局限

1. **语料是合成的**：合成器只有 f0/共振峰/语速三个维度，学不到真实人声的发音细节；模型学到的更接近「哪个音色在说话」而不是「怎么把两个人拆开」。这就是为什么真实语料仍是硬前置。
2. **端到端 −0.29 dB**：见 §4.3，模型小、数据少、参考音域差异三者叠加。距离方案的 8 dB 差得很远，**不能**对外宣称「能分离同时说话的人」。
3. **Electron IPC 缝合线未验证**：本机渲染进程调试端口起不来（`--remote-debugging-port` 后进程崩掉，见 M2/M3 排查），所以 `main.js` 的 6 个 handler 只做了语法检查与模块级实测，没在真实窗口里跑过一次 `tse:frame`。
4. **Android 未构建**：native CMake 未接 Gradle，本机无 NDK 交叉编译链。
5. **模型文件不入库**：`tools/tse_model/**/*.onnx` 与 `webclient/electron/node_modules` 已加进 `.gitignore`；客户端包里放的是 `resources/models/tse.onnx`（11.8MB）+ `tse_embed.onnx`（0.46MB）。`onnxruntime-node` 是原生模块不能进 asar，随包放在 `resources/node_modules/onnxruntime-node`（连同 `onnxruntime-common`），由 `tse-host.js` 的 `loadOrt()` 依次尝试常规解析 → `resources/node_modules` → `resources/app.asar.unpacked/node_modules`。
6. **延迟 101ms**：超过方案 80ms 预算，主因是 IPC 预垫 4 帧。
7. **只测了一个说话人组合**：§4.2 的数字来自单条 8 秒片段，没有做片段集上的统计。

---

## 7. 下一步

1. **补真实语料**（方案 §2）：至少 50 人、理想 150~300 人，按说话人划分；这是唯一能把 SI-SDRi 从 3 dB 推到 8 dB 的动作。
2. **注册音与推理音做同域处理**：注册时把混响/信道对齐（或用增强后的多版本平均嵌入），把 §4.3 的域差异吃掉。
3. **把推理挪进 `utilityProcess`**：预垫从 4 帧降到 2 帧，附加延迟回到 ~61ms。
4. **接好 Android 构建**（sodium/opus 的 Android 预编译库 + Gradle externalNativeBuild），验证 `n % 960` 分支与 1008 样本延迟。
5. **在真实窗口里跑一次 `tse:frame`**：用带麦克风的机器开启开关，确认 `nevoTse.status()` 与媒体链路状态一致。

---

## 8. 复现命令

```powershell
# 1) 训练（约 12 + 18 分钟，CPU）
python -u tools\tse_model\train.py --role teacher --steps 200 --batch 6 --eval-every 100 --out tools\tse_model\out\teacher.pt
python -u tools\tse_model\train.py --role student --teacher tools\tse_model\out\teacher.pt --steps 300 --batch 6 --eval-every 150 --out tools\tse_model\out\student.pt

# 2) 导出 + 流式一致性
python -u tools\tse_model\export_tse.py --ckpt tools\tse_model\out\student.pt --out tools\tse_model\out\tse.onnx --embed-out tools\tse_model\out\tse_embed.onnx

# 3) 评测片段与端到端分离
python tools\tse_model\make_eval_clip.py --out tools\tse_model\out\eval --seconds 8 --sir 0 --snr 25
node tools\tse_model\run_eval.mjs --dir tools\tse_model\out\eval
python tools\tse_model\eval_sisdr.py --dir tools\tse_model\out\eval
python tools\tse_model\eval_torch.py --dir tools\tse_model\out\eval

# 4) 诊断（干净参考音 vs 混响参考音）
python tools\tse_model\probe_eval.py

# 5) 只量推理速度
node webclient\electron\tse-host.js --bench --model tools\tse_model\out\tse.onnx --frames 200

# 6) 回归
cmake --build build --config Release --target audio_test --parallel 1
& .\build\bin\Release\audio_test.exe
node tests\voiceprint\voiceprint_core.test.mjs
node tests\voiceprint\tse_gate.test.mjs
```
