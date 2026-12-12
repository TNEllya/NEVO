# TSE 推理层：WeSep 接入位（数据到位即可插上）

自研 TSE 已删除。这一格现在的状态是**空实现**：`TseStage`（48k↔16k 桥）、`SoftGate`（残留压制）、
`TseMaskProvider` 契约都在，缺的是一个训好的 16 kHz 掩码模型。

本目录提供三样东西，让「拿到录音 → 训出模型 → 插进客户端」只差数据：

| 文件 | 作用 |
|---|---|
| `wesep_speakerbeam.yaml` | WeSep 的最小训练配置（24 kHz→16 kHz 重采样、8 kHz 带宽、SpeakerBeam 配方） |
| `export_wesep.py` | 把 WeSep checkpoint 导出成客户端契约的 ONNX，并做「整段 vs 逐帧」一致性校验 |
| `check_contract.mjs` | 用 onnxruntime-node 检查任意 ONNX 是否符合契约（名字/形状/dtype/输出范围），插错模型会立刻报错 |

## 一、要准备什么数据

| 类别 | 内容 | 建议时长 |
|---|---|---|
| 机主单人 | 安静房间、正常语速，读新闻/随意说 | 20~30 分钟 |
| 双人混说 | 你和另一个人**同时**说话（不要轮流），对方声音别比你大 10 dB 以上 | 20~30 分钟 |
| 噪声底 | 同一房间的空场录音（只录环境） | 2~5 分钟 |

- 采样率 48 kHz、单声道、16 bit PCM；文件名 `spk<编号>_<场景>_<序号>.wav`。
- 双人混说文件需要**同时**提供两条单说话人参考轨（同一台设备、同一时间分别独说的近似版本），
  WeSep 的训练目标就是这两条里的「机主轨」。
- 房间/设备尽量分散：至少 3 类房间（小卧室、客厅、办公室），2 类麦克风（笔记本内置、耳机麦）。

## 二、训练

```bash
# 1) 装 WeSep（Apache-2.0），CUDA 机器
git clone https://github.com/wenet-e2e/wesep.git && cd wesep && pip install -e .

# 2) 按 wesep_speakerbeam.yaml 里的路径整理数据（wav.scp / spk2utt / mix.scp）

# 3) 训练（单卡 8G 显存够跑，batch 由 yaml 控制）
wesep --config /path/to/wesep_speakerbeam.yaml --exp_dir exp/speakerbeam
```

## 三、导出与校验

```bash
# WeSep checkpoint → 客户端契约的 ONNX
python tools/sep/export_wesep.py \
  --ckpt exp/speakerbeam/final.pt \
  --out  webclient/models/wesep_tse.onnx

# 用 Node 侧同一套 onnxruntime 校验契约（名字、形状、dtype、掩码范围）
node tools/sep/check_contract.mjs webclient/models/wesep_tse.onnx
```

契约（与 `src/core/include/nevo/core/audio/TseProcessor.h` 的 `TseMaskProvider::estimate` 对齐）：

| 方向 | 名称 | 形状 | 说明 |
|---|---|---|---|
| 入 | `spectrum` | float32 `[1, 1, 257, 2]` | 512 点 STFT、320 hop（20 ms）、交错实虚部 |
| 入 | `embed` | float32 `[1, 192]` | 机主声纹（注册时算好，存 localStorage） |
| 入 | `h0` / `h1` | float32 `[1, 1, H]` | 递归状态（H 由模型决定，check_contract 会打印） |
| 出 | `mask` | float32 `[1, 1, 257, 2]` | CRM 实掩码，逐 bin |
| 出 | `h0_out` / `h1_out` | 同入 | 供下一帧使用 |

## 四、插进客户端要改的地方

1. 模型文件放 `resources/models/wesep_tse.onnx`（与 DFN 模型同目录）。
2. `webclient/electron/` 新增一个 host（可照 `dfn-host.js` 的写法）：`processFrame(spectrum, embed) → mask`，
   内部维护 `h0/h1`；IPC 走 `tse:*` 前缀，`frame` 必须串行。
3. `media.js` 在 DFN 之后、软闸之前插入该管道（DFN 是 48k 降噪，TSE 走 `TseStage` 的 16k 桥）。
4. 设置页开关沿用 `target_speaker`（已有），文案从「分离模型未就绪」改为「只保留你的声音」。

**在模型就位之前不要打开这个开关**：`target_speaker` 目前只等于「降噪 + 停顿压制」，UI 文案已经如实这么写。

## 五、验收指标（沿用 M3 口径）

| 指标 | 目标 | 说明 |
|---|---|---|
| SI-SDRi @ 0 dB SIR | ≥ 3 dB | 真实房间单麦，达不到就别上线 |
| 机主保留 | ≥ 95% | 用单人录音测，别把机主自己压没了 |
| 干扰残留（机主说话时） | ≤ −12 dB | 现场用「被移除的能量」看 |
| 停顿残留 | ≤ −30 dB | 由 SoftGate 兜底 |
| RTF | ≤ 0.35 | 16k、2M 参数级别，桌面 2 线程应能到 0.1 以内 |
