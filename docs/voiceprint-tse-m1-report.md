> **状态：已被取代。** 本文记录的自研 TSE 模型（合成语料训练的 CRN）已于 2026-12-04 整体删除，
> 降噪改为 DeepFilterNet3，TSE 推理层预留 WeSep。现状与迁移细节见 [voiceprint-opensource-migration.md](voiceprint-opensource-migration.md)。

# 声纹目标说话人提取（TSE）M1 开发测试报告

- 日期：2026-11-20
- 范围：方案 v3「W1–W2 骨架」里的两个可先行项
  1. `TseProcessor` 纯逻辑（STFT/iSTFT 分块状态、重叠相加、残留软闸）+ 逐样本对齐单测
  2. Electron 侧「首启声纹注册向导」原型（3 句引导 + 实时质检 + 试听对比）
- 未包含：模型训练、ONNX 推理、AEC、移动端接入、与主链路的合流（见 §6）

## 0. 结论先说

| 项目 | 状态 | 证据 |
|---|---|---|
| DSP 骨架进 `src/core`，无外部依赖 | 完成 | `audio_test` 28 个 DSP 用例全通过；全量 170 用例通过 |
| 分块流式处理的正确性（任意块长、就地、复位） | 完成 | 与整段离线处理逐位一致（误差 < 2e-5） |
| 实时性 | 完成 | RTF **0.00066**（10s 音频 6.6ms），预算 0.25 |
| 注册向导能走完 3 句采集 → 质检 → 试听 → 保存 | 完成 | Edge headless + CDP 自动跑通，6 项质检全部 pass |
| 真实分离质量（SI-SDRi / 干扰残留） | **未验证** | 模型尚未训练，当前为恒等掩码直通 |
| 真实声纹区分力 | **未验证** | 向导内嵌入是占位实现（频谱统计），见 §5 |

一句话：**链路和契约焊死了，指标一个都还没测**——这是 W7–W10 的事，不要在灰度前把 §5 的占位能力当成产品能力。

## 1. 交付物

### C++（`src/core`，高保护路径）

| 文件 | 行数 | 作用 |
|---|---|---|
| `src/core/include/nevo/core/audio/dsp/Fft.h` / `src/audio/dsp/Fft.cpp` | 40 / 104 | 定长 radix-2 复数 FFT，构造期预计算位反转与三角函数表，正/逆变换零分配 |
| `src/core/include/nevo/core/audio/dsp/Stft.h` / `src/audio/dsp/Stft.cpp` | 60 / 132 | 流式分析/合成，sqrt-Hann 窗 + 按相位的重叠归一化表 |
| `src/core/include/nevo/core/audio/dsp/SoftGate.h` / `src/audio/dsp/SoftGate.cpp` | 87 / 161 | 残留软闸：双阈值滞回 + hangover + 逐样本增益平滑 + 舒适噪声 |
| `src/core/include/nevo/core/audio/TseProcessor.h` / `src/audio/TseProcessor.cpp` | 107 / 189 | 处理器：环形输入、分帧调度、掩码调用、软闸、输出 FIFO、统计 |
| `tests/audio_tests/TestTseDsp.cpp` | 219 | FFT 4 例 + STFT 6 例 |
| `tests/audio_tests/TestTseProcessor.cpp` | 391 | TseProcessor 13 例 + SoftGate 5 例 |

`src/core/CMakeLists.txt` 与 `tests/CMakeLists.txt` 各加了对应条目；未改动任何既有公共接口。

### Web 原型（不侵入主链路）

| 文件 | 行数 | 作用 |
|---|---|---|
| `webclient/voiceprint.html` | 181 | 三步页面（准备/录音/确认），复用 `css/theme.css` 变量与按钮 |
| `webclient/js/voiceprint.js` | 729 | 纯逻辑 core（电平/SNR/嵌入/余弦/单人校验/软闸/质检）+ `Wizard` 采集状态机 |
| `webclient/js/voiceprint-ui.js` | 298 | 设备指纹、渲染、A/B 试听、localStorage 保存、导出 JSON、测试钩子 `window.__vpUI` |
| `tests/voiceprint/voiceprint_core.test.mjs` | 343 | Node ESM 单测 29 例（无需浏览器） |
| `webclient/tools/voiceprint_e2e/cdp.js` | 277 | Edge headless + CDP 端到端驱动（截图/取值/保存回读） |
| `webclient/tools/voiceprint_e2e/make_fake_speech.py` | 73 | 合成 40.5s「类人声」WAV，供正向路径复现 |

原型是独立页面，没有改 `index.html` / `app.js` / `media.js` / `gateway.py`，因此**不需要**重打 `app.asar`。新增文件已 `git add`，`python scripts/check_repo_integrity.py` 通过（631 个入库文件）。

## 2. 第 1 项：TSE DSP 骨架

### 2.1 数据流

```
16kHz 单声道 float
  → ring_（2 的幂环形缓冲，累计样本计数）
  → 每凑满 hop(320) 取一帧 512 点 → 窗 → FFT
  → provider_->estimate(spectrum, 257, mask)   // 空实现 = 恒等掩码
  → 掩码乘 → IFFT → 窗 → 重叠相加 → 归一化
  → SoftGate（逐样本增益 + 舒适噪声）
  → outq_ 环形 FIFO（预垫 320 个静音）→ 与输入等长的输出
```

平台侧职责（不在本类）：AEC、48k↔16k 重采样、AGC、Opus 编解码。

### 2.2 与方案 v3 的偏差（重要）

| 项 | 方案 v3 | 实现 | 原因 |
|---|---|---|---|
| 分析窗 | 40ms | **32ms（512 点）** | 512 是 2 的幂，自带 radix-2 FFT 就够；640 点要写 5×128 混合基，收益仅 8ms 频率分辨率 |
| 频点数 | 321 bin | **257 bin** | 随窗长 | 
| 算法延迟 | 40ms 级 | **20ms（320 样本）** | 延迟 = `hops_ahead × hop`，`hops_ahead = max(1, ceil((N−H)/H))`；512/320 → 1 hop |
| 帧移 | 20ms | 20ms（320） | 与 Opus 帧对齐，未变 |

模型侧的输入形状要跟着改成 `257 × 2`（实部/虚部）或 `257` 幅度。**现在改代价为零，等模型训完再改就是返工。**

### 2.3 三个关键设计决策

1. **重叠归一化不依赖 Hann 的 COLA。** 归一化表按相位算：`norm[i] = 1 / Σ_k w²[i + k·hop]`（k 使下标 < fft_size）。这样任意 `0 < hop < fft_size` 都能精确重构，后面想把 hop 改成 256 或 400 不用重算窗。首块只有第 0 帧覆盖，单独用 `1/w²[i]` 归一。
2. **窗取 sqrt-Hann 且样本点偏移 (n+0.5)。** 周期 Hann 的 `w[0] = 0`，首样本归一化会除零；偏移半点的对称窗两端非零（`w[0] ≈ 0.00307`），且仍满足 `Σ w² = 1`。
3. **输出 FIFO 每凑满一个 hop 就排空。** 最初是「`process()` 结束时统一搬出」，块长 3200（10 hop）时 FIFO 溢出，输出在 index 29951 处与输入不符（0.0478 vs 0.1343）。改成逐 hop 排空 + FIFO 容量 `nextPow2(latency + 2·hop)` 后，块长无关性才成立。

另外两条约定写进了头文件注释，避免后面接错：

- `process(in, out, frames)` 1:1 进出、支持就地（`in == out`）。**frames 必须是 `hopSize()` 的整数倍**；非整数倍时尾部不足一帧的样本留到下次，本次对应输出补零（不丢样，但会顺延半帧）。
- **旁路（`setBypass(true)`）仍然走 STFT + 恒等掩码**，只是不调模型、软闸全开。这样开/关功能时延迟恒定、切换无爆音。代价是关闭功能也有 20ms 延迟——如果产品要求「关闭时与现在完全一致（0 延迟）」，那就得在平台层做整体旁路，本类做不到。

### 2.4 测试

```
& .\build\bin\Release\audio_test.exe --gtest_filter="*Tse*:*Stft*:*Fft*:*SoftGate*"
[==========] 28 tests from 4 test suites ran. (29 ms total)
[  PASSED  ] 28 tests.
```

| 套件 | 关键用例 | 验证内容 |
|---|---|---|
| FftTest（4） | `ForwardInverseRoundTrip` / `SinePeaksAtExpectedBin` / `ImpulseHasFlatSpectrum` / `RejectsNonPowerOfTwo` | 数值正确性、单频定位、非 2 的幂报错 |
| StftTest（6） | `PerfectReconstructionWithIdentityMask`（hop 320）、`PerfectReconstructionAtHalfOverlap`（hop 256）、`ConstantHalfMaskHalvesAmplitude`、`ZeroMaskSilencesOutput`、`ResetRestoresInitialState`、`RejectsInvalidConfig` | 最大绝对误差 **< 2e-5**；0.5 掩码衰减 ±3%；全零掩码静音；复位后逐位一致 |
| TseProcessorTest（13） | `ChunkSizeDoesNotChangeOutput`（320/1600/3200 逐位一致）、`InPlaceProcessingMatchesOutOfPlace`、`BypassIsPureDelay`、`GateTransitionsHaveNoClicks`、`ProviderFailureFallsBackToIdentity`、`LatencyScalesWithWindowSize`、`RealTimeFactorIsComfortablyBelowOne` | 分块无关性、就地处理、旁路纯延迟、开关门无爆音、模型异常不断音、延迟公式 |
| SoftGateTest（5） | `HysteresisAndHangover`、`SingleBlipDoesNotOpen`、`DisabledGateIsTransparent`、`EnergyFallbackMapsDbToScore`、`ComfortNoiseOnlyWhileClosing` | 双阈值滞回、防单帧爆音、关闭态透明、能量回退映射 |

全量回归：

```
& .\build\bin\Release\audio_test.exe
[==========] 170 tests from 15 test suites ran. (801 ms total)
[  PASSED  ] 170 tests.   exit=0
```

性能（`RealTimeFactorIsComfortablyBelowOne` 实测打印）：

```
[ RTF ] 16kHz 单声道: 0.00065961 (6.5961 ms / 10s 音频)
```

注意这是**纯 DSP、无模型**的数字，只说明骨架不是瓶颈。真正的 RTF 由 ONNX 推理决定（方案 v3 里桌面预算 0.25、移动 0.35）。

## 3. 第 2 项：注册向导原型

### 3.1 流程

```
准备（1.2s，列注意事项 + 设备指纹）
  → 第 1/2/3 句：说话 12s（环形倒计时 + 实时电平/SNR/有效语音/削波）
  → 每句后 1.5s 静音（明确提示「请保持安静，用来估环境噪声」）
  → 汇总 6 项质检（pass / warn / fail）
  → A/B 试听：原始 vs「只保留你的声音（模拟）」
  → 保存（localStorage）/ 重录 / 导出 JSON
```

采集用 `getUserMedia` + `AudioContext({sampleRate: 16000})` + `ScriptProcessorNode(2048)`，原型期不开 `AudioWorklet`（省一个 worklet 文件，代价是 128ms 级缓冲延迟，正式版必须换）。

### 3.2 质检 6 项（阈值与实测）

| 检查 | 门限 | 依据 |
|---|---|---|
| 峰值电平 | -24 ~ -12 dBFS（低于 -36 直接 fail） | 太小声噪声占比高，太大声易削波 |
| 削波比例 | < 0.1% | 削波不可逆，直接毁嵌入 |
| 信噪比 | ≥ 15 dB（12~15 warn） | 用**句间静音窗**估噪声底 |
| 有效语音 | ≥ 25s | 低于此嵌入方差大，后面误杀率高 |
| 单人校验 | 分段嵌入两两余弦最小 ≥ 0.6（0.5~0.6 warn） | 防「拉个人一起念」 |
| 每句时长 | 3 句齐全，单句 ≥ 8s | 空 sentences 不能算通过 |

有效语音的判定阈值取 `max(噪声底 + 6dB, -50dBFS)`，而不是固定门限——安静房间和吵闹房间里「有声」的定义本来就不同。

### 3.3 两处占位（必须知道边界）

1. **嵌入是占位的**：`Core.embed()` 取 64 个对数频带的均值/标准差/偏度拼成 192 维再 L2 归一化。它能区分「明显不同音色」（单测里两个人造声源余弦 0.5 上下），但**不是声纹模型**。接口（192 维、余弦、`singleSpeakerCheck`）是照 ECAPA/CAM++ 的输出契约定的，模型训好后只替换 `embed()` 内部与 `embedModel` 字段。
2. **试听对比是模拟的**：`Core.gatePreview()` 用能量软闸 + 双阈值 + hangover + 5ms/80ms 平滑 + 舒适噪声把非语音段压下去，用来演示「开关这个功能听起来差多少」。它不是 TSE，重叠说话的部分会原样保留。页面上写明了「（模拟）」。

### 3.4 端到端验证方案

**为什么不用 Electron**：本机 Electron 33.4.11 与 38.8.6 都启动即崩（`0x80000003` / `0xC0000005`，AGENTS.md 有记录），连只 `app.whenReady()` 的最小程序也 exit=1 无输出。改用系统自带 Edge 157（Chromium 内核）+ DevTools 协议驱动同一份 `voiceprint.html`，验证对象没变。

三个跑法：

```
# 1) 快速负向路径（9s）：验证状态机、保存、设备指纹
node webclient\tools\voiceprint_e2e\cdp.js --fast=1

# 2) 完整时长 + Chromium 默认假设备（440Hz 断续纯音）：验证「时长够但有效语音不足」被拒
node webclient\tools\voiceprint_e2e\cdp.js --fast=0

# 3) 完整时长 + 喂合成人声：验证 6 项全通过的正向路径
python webclient\tools\voiceprint_e2e\make_fake_speech.py "%TEMP%\fake-speech.wav"
node webclient\tools\voiceprint_e2e\cdp.js --fast=0 --feed="%TEMP%\fake-speech.wav"
```

第 3 种用 `--feed` 把波形直接喂进 `Wizard`（新增 `feed()` / `feedOnly` 两个测试钩子，走与实时采集**完全相同**的 `_onAudio → 帧统计 → 质检` 路径）。之所以不用 Chromium 的 `--use-file-for-fake-audio-capture`：实测该开关在 Edge 157 上被忽略，采到的是默认假设备的信号。

### 3.5 结果

| 场景 | 句数/时长 | 峰值 | SNR | 有效语音 | 单人余弦 | 结论 |
|---|---|---|---|---|---|---|
| `--fast`（3×2s） | 3 句各约 2s（总 8.3s） | -0.5 | 36.3 | 2.5s | 1.00 | 有效语音 **fail**、每句时长 warn（预期） |
| 完整 + 假纯音 | 3 句 12.07/11.94/11.94s | -0.5 | 52.6 | 12.6s | 0.99 | 有效语音 **fail**（纯音断续，预期） |
| 完整 + 喂合成人声 | 3 句 10.5/12.1/11.1s | -18.0 | 60.8 | 31.0s | 0.967 | **6 项全 pass** |

正向路径的关键数字：总时长 40.5s，有效语音 31.0s（句间静音共 4.5s 被正确排除），分段 40 段，最小余弦 0.967，保存的嵌入 192 维、2.2KB（含设备指纹与阈值快照）。

截图与数据都在 `docs/reports/voiceprint-m1/`，文件名按场景前缀区分（`PREFIX = [full-][file-]`）：

| 场景 | 截图 | 数据 |
|---|---|---|
| `--fast` 负向 | `01-intro.png` / `02-recording.png` / `03-result.png` | `e2e-result.json` |
| 完整 + 假纯音 负向 | `full-01-intro.png` / `full-02-recording.png` / `full-03-result.png` | `full-e2e-result.json` |
| 完整 + 喂音频 正向 | `full-file-01-intro.png` / `full-file-02-recording.png` / `full-file-03-result.png` | `full-file-e2e-result.json` |

Node 纯逻辑单测：`node tests\voiceprint\voiceprint_core.test.mjs` → **29 passed, 0 failed**。

## 4. 过程中修掉的缺陷

这几个都是「跑起来才发现」的，不是笔误，值得记进回归清单。

| # | 现象 | 根因 | 修法 | 防回归 |
|---|---|---|---|---|
| D1 | 3 句流程只录到第 1 句就结束（实测 2.8s 收工） | `_tick()` 每句结束都把 phase 设成 `DONE`，UI 看到 `DONE` 就 `buildSession()` | DONE 分支先记账，`marks.length >= PROMPTS.length` 才 `_finish()`，否则回到 PREPARE | e2e 断言 3 句时长齐全 |
| D2 | 「每句时长」检查永远 pass（假绿） | `(session.sentences ‖ []).some(...)` 在空数组上恒 false；标签硬编码 `/ 3 句` | 用 `expectedSentences`（= PROMPTS.length）先比数量，再比单句时长；标签动态 | 单测：句子数不足 → fail；句数够但有短句 → warn |
| D3 | 连续说话的正常用户被判「有效语音不足」（36s 只量出 13s） | 噪声底取全段帧 dBFS 的 20 分位；语音占 90% 时分位数落在语音上，噪声被高估 | 新增 `estimateNoiseDbfs()`：优先取句间静音窗的中位数，静音帧 < 8 时才退回 10 分位 | 单测两例：静音窗法与分位数法差 > 15dB |
| D4 | 安静房间里「降噪」反而灌进更响的嘶声（-3.6dB，输出比输入还响） | 舒适噪声固定 -60dBFS，与房间底噪无关 | `noiseDbfs = max(-80, min(设定值, max(-75, 底噪) - 3))`，跟随实测底噪 | 单测：-40dB 背景要求 ≥15dB 衰减；-59dB 背景要求输出 ≤ 输入 1.2 倍 |
| D5 | 只 `stop()` 麦克风轨道后，样本数还在涨（12s 的句子被记成 24s） | `AudioContext` 仍在跑，`ScriptProcessor` 继续以固定节奏送静音进来 | `stopMic()` 同时断开采集节点并 `close()` 上下文 | e2e 断言各句时长 ≈ 12s |
| D6 | 3200 样本块长下输出与输入不符（C++） | 输出 FIFO 只在 `process()` 末尾排空，中途溢出 | 每凑满一个 hop 立即排空 | `ChunkSizeDoesNotChangeOutput` |

另外修掉一个显示误导：实时「信噪比」原来用最近 1.2s 的 15/85 分位差，连续说话时恒为 1~2dB，静音时又是 0dB。改成「只在说话阶段、且已有一段句间静音时」才显示，否则显示「—」。

## 5. 已知局限（灰度前必须逐条消掉）

1. **没有分离能力。** 当前恒等掩码 = 直通，`provider_` 为 `nullptr`。SI-SDRi、干扰残留、MOS 全部未测。
2. **占位嵌入不是声纹。** 0.967 的余弦是同一个合成声源自己的相似度，不代表真人区分力；换真人跨设备大概率掉到 0.5 以下。真实模型必须重测「同人跨设备 vs 异人」分布，再定阈值。
3. **试听对比是能量软闸**，用户听到的「过滤效果」会比真实 TSE 好或差（重叠说话时软闸不会分离）。
4. **C++ 软闸的舒适噪声仍是固定 -60dBFS**，没有同步 JS 侧的自适应底噪（D4）。C++ 侧接的是 TSE 残留，底噪构成不同，需要单独标定，不能直接照搬。
5. **采集端还没法做语料。** 导出 JSON 只有嵌入，没有原始音频。W1–W2 的采集工具必须能落原始 WAV（匿名 ID、设备/房间标签、逐句质检），否则 150 人的数据收不起来。
6. **原型未接入设置页、未打包 app.asar、无 i18n、无错误态兜底**（设备被占用、权限拒绝只有 console 报错）。
7. **移动端零验证。** Android 侧要接 `onnxruntime-android`，且 `mobile/android/native/CMakeLists.txt` 目前根本没进 Gradle 构建。
8. **测试信号是人造的。** 三个 e2e 场景都不含真实房间混响、双讲、非平稳噪声。

## 6. 下一步建议（按性价比排序）

1. **采集工具化**（1~2 天）：把 `voiceprint.html` 扩成「采集模式」——落 16k WAV、按 `speakerId/sessionId/sentence` 命名、导出质检元数据 JSON。这是整条线的数据入口，越早越好。
2. **ONNX 契约先定**（2~3 天）：写一个随机权重的 `TseMaskProvider` 实现（输入 257×2 谱 + 192 维嵌入 → 257×2 CRM），把 RTF 基准跑出来。方案 v3 里「桌面 ORT-WASM 可能 0.3~0.5」这个未定数要在 W3 之前有答案。
3. **AudioWorklet 化**（1~2 天）：去掉 128ms 级缓冲，顺带把软闸挪进 worklet。
4. **C++ 软闸自适应底噪** + 与 JS 侧参数对齐（半天）。
5. **AEC 前置**：现在 `getUserMedia` 已开 `echoCancellation`，但自研 TSE 上线后要确认外放场景不会把远端声音当「干扰」压掉又漏回来。

## 7. 复现命令

```powershell
# C++ 构建与测试
cmake --build build --config Release --target audio_test --parallel 1
& .\build\bin\Release\audio_test.exe            # 170 tests / 15 suites
& .\build\bin\Release\audio_test.exe --gtest_filter="*Tse*:*Stft*:*Fft*:*SoftGate*"

# JS 单测
node tests\voiceprint\voiceprint_core.test.mjs

# 端到端（三种场景见 §3.4）
node webclient\tools\voiceprint_e2e\cdp.js --fast=0 --feed="$env:TEMP\fake-speech.wav"

# 入库完整性
python scripts\check_repo_integrity.py
```

> 注意：`ctest -R audio` 匹配不到任何用例——gtest 用例名是 `TseProcessorTest.ChunkSizeDoesNotChangeOutput` 这种全名，不含 `audio`。用 gtest_filter 或直接跑可执行文件。

## 8. 附录：方案 v3 验收指标对照

| 指标 | 方案目标 | 当前 |
|---|---|---|
| SI-SDRi @0dB SIR | ≥ 8 dB | 未测（无模型） |
| 干扰残留（机主说话时） | ≤ -15 dB | 未测 |
| 干扰残留（机主停顿） | ≤ -30 dB | 骨架侧软闸可到 -34dB 关门增益；真实残留未测 |
| 机主保留率 | ≥ 95% | 未测 |
| MOS | ≥ 3.8 | 未测 |
| 桌面 RTF | ≤ 0.25 | DSP 部分 0.00066；含模型待测 |
| 移动 RTF | ≤ 0.35 | 未测 |
| 附加延迟 | ≤ 80ms | DSP 20ms；+模型（预算 40~60ms） |
| 换设备误杀率 | ≤ 5% | 未测 |
