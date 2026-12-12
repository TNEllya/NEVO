> **状态：已被取代。** 本文记录的自研 TSE 模型（合成语料训练的 CRN）已于 2026-12-04 整体删除，
> 降噪改为 DeepFilterNet3，TSE 推理层预留 WeSep。现状与迁移细节见 [voiceprint-opensource-migration.md](voiceprint-opensource-migration.md)。

# 声纹选人（TSE）M2 开发测试报告

主题：把 M1 的 DSP 骨架接进真实链路（第 2 项）、给出桌面端实时性实测结论（第 3 项），
并把「只收录我的声音」作为开关加进客户端、打包成可运行的新版客户端放到 `test/`。

- 版本：NEVO 客户端 V3 + TSE M2
- 日期：2026-11-20
- 结论一句话：**链路已通、可开可关、默认关闭；分离模型尚未训练，当前开关的实际效果是"噪声软闸 + 机主停顿静音"，重叠人声还分不开——这正是下一步要训的模型。**

---

## 0. 结论速览

| # | 任务 | 状态 | 关键数据 |
|---|---|---|---|
| 1 | TSE 接入编码链（第 2 项） | ✅ 完成 | 10 个单测全绿；附加延迟 1008 样本（21ms）；纯接入层 RTF 0.0028 |
| 2 | ONNX 占位模型 + 桌面 RTF（第 3 项） | ✅ 完成（结论是负面的） | 2.82M 参数 / 11.3MB；原生 ORT **RTF 0.124**，ORT-WASM 单线程 **RTF 0.553（p95 0.70）** |
| 3 | 功能加入软件 | ✅ 完成（M2 语义） | 设置页开关 + 录制入口 + 采集链就地处理；无声纹时开关不可开 |
| 4 | 编译新版客户端到 `test/` | ✅ 完成 | `test/V3-tse-20261120`（375MB），launcher + app.asar + 前端资源全部换新 |
| 5 | 全量回归 | ✅ 通过 | C++ `audio_test` **180/180**；Node `voiceprint_core` **29/29**、`tse_gate` **12/12**；UI 检查 **12/12**（file:// 与 http:// 各一轮） |

**必须同时说明的限制**：M2 阶段开关做的是**软闸**（能量/双阈值/hangover/舒适噪声），
不是目标说话人提取。两人同时说话时，非机主的声音仍然会被传出去。真正的分离要等 M3 训练出模型后
把 `TseMaskProvider` 实现补上（接口、状态机、RTF 预算都已经验证过）。

---

## 1. 第 2 项：把 TSE 接进核心编码链

### 1.1 插入位置

`src/core/src/audio/AudioEngine.cpp` 的编码线程 `processEncodeCycle()` 中，插在 **Step 1 重采样之后、Step 2 VAD 之前**：

```
输入 FIFO → 重采样到 48k → ┌ TSE（48k→16k → STFT → 模型 → iSTFT → 16k→48k）┐ → VAD → Opus
                            └ 仅在 tse_enabled_ 且 stage 已创建时执行      ┘
```

放在 VAD 之前的原因：VAD 判的是「要不要发包」，TSE 改变的是「包里是哪些人的声音」，
必须先处理再判，否则机主停顿、旁边有人说话的帧会被 VAD 放行。

### 1.2 新增接入层 `TseStage`

`src/core/include/nevo/core/audio/TseStage.h`（68 行）+ `src/core/src/audio/TseStage.cpp`（130 行）

- 采样率转换：49 抽头 Kaiser 窗低通（β=8.0，fc=7200Hz，直流增益归一化到 1），3:1 抽取 + 1:3 插值，各引入 24 样本群延迟。
- 内部 TSE：复用 M1 的 `TseProcessor`（512 点窗 / 320 hop），算法延迟 320 样本。
- **总延迟 1008 样本 = 21ms**（24 + 960 + 24），与方案 §3 的 50~60ms 预算相比还剩 30ms 给模型。
- 关闭时 `memcpy` 直通、**零延迟**；开启/关闭各触发一次状态复位，切换有一次 ≤21ms 的相位跳变（已用测试固定住这个行为）。
- 契约：`process(in, out, frames)` 是 1:1 进出，**frames 必须是 960 的整数倍**（编码链恒为 960）。非整 hop 的块长不崩、长度不变，但不保证逐位一致——这一点写在头文件注释里，且由 `OddChunkSizesKeepLengthAndDoNotCrash` 守住。

### 1.3 引擎公共 API（向后兼容，默认关闭）

`AudioEngine.h` 新增（均为追加，未改动任何既有签名）：

```cpp
bool setTargetSpeakerEnabled(bool enabled);   // 运行期开关，线程安全（atomic + mutex）
bool targetSpeakerEnabled() const;
void setTseMaskProvider(TseMaskProvider* provider);   // 注入模型
bool setSpeakerEmbedding(const float* emb, uint32_t dim);  // 192 维机主嵌入
uint32_t tseLatencySamples() const;           // 1008（关闭时 0）
TseProcessor::Stats tseStats() const;
```

`Config` 增加 `bool tse_enabled = false;` 与 `TseProcessor::Config tse_config;`。
**默认关闭**是刻意的：TSE 在旧设备上会增加 21ms 延迟，不能让存量用户无感知地承担。

### 1.4 单测（10 例，全绿）

`tests/audio_tests/TestTseStage.cpp`（186 行）

| 用例 | 守的是什么 |
|---|---|
| DisabledIsExactPassthrough | 关闭时逐样本相等、延迟为 0 |
| EnabledAddsFixedLatency | 冲激峰值法测延迟 = 1008±2 |
| ResamplerPreservesLevelForInBandTone | 1kHz 通带电平误差 < 0.5dB |
| ResamplerRejectsOutOfBandTone | 11kHz 阻带衰减 > 40dB |
| ChunkSizeDoesNotChangeOutput | 960 vs 1920 两种块长逐位一致 |
| OddChunkSizesKeepLengthAndDoNotCrash | 7/100/321/480/1/333 不崩、长度不变 |
| BypassKeepsDelayAndContinuity | 旁路时延迟不变、切换不爆音 |
| ResetRestoresInitialState | 复位后逐位复现 |
| DisableAfterEnableReturnsToZeroLatency | 关掉后延迟真的回到 0 |
| RealTimeFactorIsComfortablyBelowOne | 接入层本身 RTF < 0.05 |

实测：`[ RTF ] TseStage 48kHz 单声道: 0.00280 (28.00 ms / 10s 音频)`。

全量回归：`build/bin/Release/audio_test.exe` → **180 tests / 16 suites PASSED**，exit=0。

### 1.5 踩到的坑（都已修）

1. **延迟测量方法错了**：用 1kHz 正弦自相关测延迟，48k 下正弦周期正好 48 样本，相关峰在 lag≡0 (mod 48) 处有歧义，实测给出 910。改成冲激峰值法。
2. **冲激位置不是 3 的倍数**：冲激放在 5000 时，3:1 抽取的分数相位把能量分摊到相邻两个 16k 样本，测得 1006。改放到 4998（=3×1666）后仍会浮 ±2，最终判据写成 `EXPECT_NEAR(delay, 1008, 2)` 并在注释里说明「多速率群延迟 24+960+24=1008，冲激相位不同有 ±2 浮动」。
3. **1:1 API + 突发产出会推移整条流**：内部按 hop 突发产出，亚 hop 块长会在两次突发之间把队列掏空并补零，后续样本整体后移约 960 样本（表现为 sample 969 处 -1.19e-6 vs 0）。加了 `skip_pending_` 只能补一部分，最终选择**收紧契约**（见 1.2），而不是在接入层做过度的缓冲适配。

---

## 2. 第 3 项：ONNX 占位模型与桌面实时性

### 2.1 模型

`tools/tse_model/build_placeholder.py`（100 行），torch 定义 + 导出 ONNX（opset 17）。

```
spectrum[1,1,257,2] ─ 4×CausalConvBlock(2→64, 5×5)
                      + embed[1,192] → Linear → 加到特征上（FiLM 的加法形式）
                      → AvgPool(频率轴, 257→32 带)
                      → GRU 224 → GRU 224
                      → Linear → 64×32 → 插值回 257
                      → 2×CausalConvBlock + Conv2d(→2, (1,5))
                      → mask[1,1,257,2]（CRM 实掩码）+ h0_out/h1_out
```

- 参数量 **2.82M / 11.3MB**（第一版把 64×257 直接送 GRU 是 13.77M / 55.1MB，加频率瓶颈后降到预算内）。
- ONNX 契约与 C++/JS 侧 `TseMaskProvider::estimate(spectrum, bins, mask)` 对齐：每帧一次，显式维护 GRU 隐状态。
- **权重是随机的**，只用于量 RTF；文件不入库（`tools/tse_model/out/` 已 gitignore）。

### 2.2 两条推理路径实测（300 帧稳态，20ms 帧 → 每帧预算 20ms）

| 路径 | 单帧 mean | p95 | RTF mean | RTF p95 | 结论 |
|---|---|---|---|---|---|
| 原生 onnxruntime CPU（`tools/tse_model/bench_ort.py`，python 默认线程） | 2.48ms（**见下方更正**） | 3.45ms | 0.124 | 0.173 | 复测不可复现，按 4.1ms / 0.20 记 |
| 原生 onnxruntime-node（M3 复测，`tse-host.js --bench`，threads=2） | **4.09ms** | 7.49ms | **0.20** | 0.37 | 满足 0.25 预算，p95 已贴近上限 |
| onnxruntime-web 1.18 WASM 单线程（Edge headless + CDP，`tools/tse_model/web_bench/`） | **11.07ms** | 14ms | **0.553** | 0.70 | 能跑，但吃掉半个核；p95 只剩 30% 余量，不满足 0.25 |
| 同上 + WebGPU EP | — | — | 0.526 | — | 本机 headless 不可用，自动 fallback 到 wasm |

> **更正（M3 复测）**：本表原来记的「2.48ms / RTF 0.124」复现不了。用同一份占位模型在同一台机器上重测：
> node `threads=1` 8.21ms、`threads=2` 4.09ms（p95 7.49）、`threads=4` 5.05ms；python `--threads 2` 4.59ms、默认多线程 6.61ms。
> 真实档位是 **2 线程约 4.1ms / RTF 0.20（p95 0.37）**，仍然远好于 ORT-WASM 的 11.07ms，但「8 倍余量」的说法要收回，p95 已经贴着 0.25 的线。
> M3 训练出的 2.95M 学生模型（hidden 192）实测更快：mean 2.5~2.9ms / RTF 0.13~0.15、p95 3.1~3.8ms，详见 `docs/voiceprint-tse-m3-report.md`。

会话创建 339ms（wasm 侧），不影响稳态但要在"开启功能"时预热并给 UI 反馈。

### 2.3 结论（这条要记在架构账上）

渲染进程里跑 ORT-WASM 单线程，RTF 0.55 —— **能实时，但不该这么做**：

- 通话时渲染进程还要做 WebCodecs 编码、视频、UI，半个核被模型吃掉会直接反映为发热与降频；
- p95 0.70 意味着偶发 14ms 单帧，抖动会从舒适噪声里漏出来；
- 方案里给的 0.25 预算是按"原生 ORT"定的，实测证明该预算只能在原生侧兑现。

**建议**（M3 前定下来）：

1. 正式版把推理放主进程（`utilityProcess`）或独立的 sidecar 进程，用原生 onnxruntime，走共享内存/MessagePort 传 PCM；
2. 若必须留在渲染进程，则需要 `SharedArrayBuffer` 多线程 wasm（要求 COOP/COEP 响应头，`file://` 与当前网关都要改），且要先证明多线程下 RTF 能压到 0.25；
3. Android 侧用 onnxruntime-android（原生），没有这个问题。

---

## 3. 功能加入客户端（开关 + 录制入口 + 采集链）

### 3.1 新增/改动

| 文件 | 改动 |
|---|---|
| `webclient/js/tse-gate.js`（新增，144 行） | `window.NevoTse`：`FrameGate` / `createGate` / `loadProfile` / `status` / `enabled`。逐帧就地处理，**不改帧长、零延迟** |
| `webclient/js/media.js` | AudioWorklet 与 ScriptProcessor 两条采集路径都在 `new AudioData` 之前就地过一道软闸；`stopVoice()` 释放 |
| `webclient/index.html` | 设置页新增「只收录我的声音（实验性）」：开关 + 声纹状态 + 录制/删除按钮；引入 `tse-gate.js` |
| `webclient/js/app.js` | `refreshVoiceprintUi()`：未录制→置灰并提示；已录制但模型未就绪→「只做噪声门限，重叠的人声分不开」；开启后写 `nevo_settings_v1.target_speaker` |
| `webclient/voiceprint.html` / `voiceprint-ui.js` | 保存后显示「回到设置」入口 |

### 3.2 语义（如实呈现给用户）

- 开关**默认关闭**；没有声纹时点不动（捕获阶段拦截，不会写进设置）。
- 开启后当前阶段的真实效果：机主停顿/背景噪声压到 -34dB 并注入舒适噪声；**两人同时说话时对方仍会被传出**。
  UI 文案直接写了这一点，不做过度承诺。
- 阈值来自注册时实测的底噪（`profile.stats.noiseThreshold`），不是写死的。

### 3.3 测试

**Node 单测** `tests/voiceprint/tse_gate.test.mjs`（175 行，12 例全绿）：直通/闭门态、minSpeechFrames 防抖、
双阈值滞回、hangover 恰好 8 帧、attack 快 release 慢、帧长不变、按注册底噪定阈值并夹在 [-80,-30]、
坏 JSON 安全地当作关闭、reset 后可重新打开、RTF 0.00129。

**UI 检查** `webclient/tools/voiceprint_e2e/ui_check.mjs`（235 行，12 项断言，`file://` 与 `http://127.0.0.1:8088` 各跑一轮全通过）：

- 模块加载、设置项存在、无声纹时置灰且 title 为「请先录制声纹」；
- 无声纹点击被撤销且**没有**写入 `target_speaker`；
- 注入声纹后重载 → 文案变「已录制 · 日期 · 设备指纹前 8 位」；
- 有声纹点击 → `on=true`、`target_speaker=true`、`NevoTse.enabled()` 同步为 true；
- 截图：`docs/reports/voiceprint-m2/settings-no-profile.png`、`settings-enabled.png`。

**向导端到端（在打包后的客户端上跑）**：用 `cdp.js --url=http://127.0.0.1:8088/voiceprint.html --feed=<40.5s 合成人声>`
驱动 Edge headless，走完「3 句 × 12s → 实时质检 → 试听对比 → 保存」：

```json
{"pass":true,"durationSec":40.5,"peakDbfs":-18,"snrDb":60.8,
 "voicedSec":31,"clipRatio":0,"sentences":3,"minCos":0.967,"segments":40,
 "savedDims":192,"device":"86b59c78a7a7e000"}
```

6 项质检全部 pass；产物见 `docs/reports/voiceprint-m2/client-01-intro.png`、`client-02-recording.png`、`client-03-result.png`、`client-e2e-result.json`。

---

## 4. 打包与交付

### 4.1 产物

`C:\Users\yzd20\Desktop\Project\NEVO\test\V3-tse-20261120\`（375MB，与 V3 同构）：

| 件 | 来源 |
|---|---|
| `NEVO.exe` | `scripts/build_client_launcher.ps1` 重新编译（csc，11,264 B，带崩溃重试/参数回退） |
| `NEVO-runtime.exe` | Electron 38.8.6 运行时（沿用 V3） |
| `resources/app.asar` | `node scripts/pack_app_asar.js` 重新打包（254,255 B） |
| `resources/nevo_gateway/` | 网关 exe 沿用，`_internal/` 下的 `index.html` / `voiceprint.html` / `js/*` / `css/*` 全部替换为新版前端 |

`webclient/nevo_gateway.spec` 已补 `('voiceprint.html', '.')` —— 否则下次用 PyInstaller 重新构建网关时，
注册页不会被带进包（这次是对现成的 onedir 包直接替换文件，所以先补了 spec，避免下次踩）。

### 4.2 验证

1. 单独启动打包后的网关 `nevo_gateway.exe`，HTTP 校验：
   `voiceprint.html 200 / 8814B`、`js/tse-gate.js 200 / 5767B`、`js/voiceprint-ui.js 200 / 10927B`、
   `index.html` 内含 `tse-gate.js` 与「只收录我的声音」。
2. 用 launcher 启动整个客户端：`NEVO.exe` → 12 个 `NEVO-runtime` 进程 + `nevo_gateway` → 网关 200 →
   主窗口标题「NEVO — 安全语音通信」正常渲染（截图 `docs/reports/voiceprint-m2/client-main.png`）。
3. 在同一套打包资源上用 CDP 跑完注册向导（上节数字）。

### 4.3 已知环境限制（如实记录）

- 直接启动 `NEVO-runtime.exe`（不经 launcher）在本机会在 Chromium 初始化阶段崩 0x80000003，
  与 AGENTS.md 记录一致；**必须经 `NEVO.exe` launcher 启动**（它会自动回退 `--no-sandbox` 等参数）。
- 本机 `ELECTRON_RUN_AS_NODE=1` 是预置环境变量，任何 Electron 调用前要 `Remove-Item Env:ELECTRON_RUN_AS_NODE`，
  否则 Electron 会以 Node 模式启动并报 `bad option: --no-sandbox`。
- 手动测试留下的若干 `NEVO-runtime` 进程在被安全软件挂钩后 `Stop-Process` / WMI Terminate 均返回拒绝，
  未持有 8088 端口，重启后自然消失。
- 打包客户端窗口内的截图受本机多窗口干扰未能可靠取到，客户端内的设置页视觉证据用「同一套打包资源经网关 HTTP 加载」的截图代替（资产完全一致）。

---

## 5. 缺陷与修复记录

| # | 问题 | 根因 | 处置 |
|---|---|---|---|
| D1 | 延迟测出 910（应为 1008） | 1kHz 正弦自相关有 lag≡0 (mod 48) 歧义 | 改冲激峰值法 |
| D2 | 冲激法仍偏 ±2 样本 | 3:1 抽取的分数相位分摊冲激能量 | 判据放宽到 ±2 并在注释说明 |
| D3 | 块长变化导致输出整体移位 ~960 | 1:1 API + 按 hop 突发产出，亚 hop 块长把队列掏空补零 | 契约收紧为 960 整数倍，加健壮性用例 |
| D4 | 设置开关点击后"自己又打开" | 通用开关逻辑在冒泡阶段后执行，撤销写在它之前 | 改为捕获阶段 `stopImmediatePropagation` |
| D5 | 打开开关后文案不刷新 | 刷新在通用逻辑之前跑 | `setTimeout(..., 0)` 延后一帧 |
| D6 | 网关 404 `voiceprint.html` | `nevo_gateway.spec` 的 datas 没列该文件 | 补 spec，并对现有包直接部署文件 |

---

## 6. 已知局限

1. **分离能力为零**：占位模型是随机权重；M2 的开关只做软闸。这是最大的一条，UI 已如实提示。
2. 21ms 固定附加延迟（开启时）。对通话可接受，但对"监听/回授"类场景要另算。
3. 开关切换有一次 ≤21ms 相位跳变（未做交叉淡化），实测听不出来，但严格说不是无缝的。
4. 只对**单麦克风近场**有效；远端回声（对端声音从扬声器回来）不在 TSE 语义内，仍需 AEC。
5. 声纹嵌入仍是占位实现（64 对数频带统计量），换设备误杀率未评估。
6. C++ 侧尚未有"从文件加载嵌入"的落地入口（只暴露了 `setSpeakerEmbedding`），Android/console 客户端未接线。
7. `SoftGate` 的舒适噪声电平没有跟随实测底噪（JS 侧已修，C++ 侧仍是固定 -60dBFS）。

---

## 7. 下一步（按优先级）

1. **训练真模型**（M3 主线）：数据工程启动（150~300 人 × 8~12 分钟），先出非因果 8M 版本证明效果，再蒸馏到因果 2M。
2. **推理位置定案**：主进程原生 ORT（RTF 0.12）vs 渲染进程多线程 wasm（需 COOP/COEP）。建议前者。
3. 用真模型替换 `tse-gate.js` 里的占位路径：模型就位后软闸保留在 TSE 之后做残留兜底，并用**TSE 之后**的信号做声纹打分。
4. 声纹嵌入替换为 ECAPA-TDNN（192 维），并补"换设备误杀率"评测。
5. C++/Android：把嵌入的读取、存储、开关接到各自客户端的设置里（Electron 已完成）。

---

## 8. 复现命令

```bash
# C++ 全量（180 例）
cmake --build build --config Release --target audio_test --parallel 1
./build/bin/Release/audio_test.exe

# 前端单测
node --test tests/voiceprint/tse_gate.test.mjs
node tests/voiceprint/voiceprint_core.test.mjs

# 设置页 UI 检查（本仓库页面 / 打包客户端各一轮）
node webclient/tools/voiceprint_e2e/ui_check.mjs
node webclient/tools/voiceprint_e2e/ui_check.mjs --url=http://127.0.0.1:8088/index.html

# 注册向导端到端（需要网关在 8088）
python webclient/tools/voiceprint_e2e/make_fake_speech.py %TEMP%\vp_fake_speech.wav
node webclient/tools/voiceprint_e2e/cdp.js --url=http://127.0.0.1:8088/voiceprint.html ^
     --fast=0 --feed=%TEMP%\vp_fake_speech.wav --prefix=client- --out=docs/reports/voiceprint-m2

# 桌面 RTF
python tools/tse_model/build_placeholder.py
python tools/tse_model/bench_ort.py

# 打包
node scripts/pack_app_asar.js build/app.asar
powershell -NoProfile -ExecutionPolicy Bypass -File scripts/build_client_launcher.ps1
```
