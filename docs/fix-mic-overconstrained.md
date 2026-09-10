# 进入频道无法访问麦克风（OverconstrainedError）— 修复报告

**状态:** ✅ 已修复并验证
**日期:** 2026-08-14
**影响面:** V3 Web 客户端（Electron + 网关）语音输入
**交付:** `test/V3` 网关已重新打包（media.js md5 `dab3bbf1…`）；源码改动 `webclient/js/media.js`

---

## 1. 问题现象

- 本机 V3 客户端进入频道时提示「无法访问麦克风: **OverconstrainedError**」，语音不可用；
- 另一测试平台（不同电脑）相同客户端未出现该问题。

## 2. 根因

`webclient/js/media.js` 的 `startVoice()` 在调用 `getUserMedia` 时，对
用户**上次在设置中选择的麦克风**使用**硬性约束**：

```js
deviceId: inputDeviceId ? { exact: inputDeviceId } : undefined
```

`{ exact: … }` 是强制约束：浏览器必须精确使用该设备，否则直接抛
`OverconstrainedError`（约束无法满足），且不会回退到默认设备。

设备 ID 在以下场景会失效（浏览器按枚举顺序/系统分配，拔插后变化）：
- USB 麦克风/耳机拔插；
- 蓝牙设备断连/重连；
- 系统或浏览器更新后设备 ID 重排；
- 设备被更换/禁用。

本机 localStorage 中保存了上次选择的麦克风 ID（`input_device` 设置，
`app.js:2253` 写入），设备变动后该 ID 过期 → 进入频道启动语音时
`{ exact: 过期ID }` → `OverconstrainedError`。另一测试平台未选择过
麦克风（`input_device` 为空 → 无 exact 约束）或设备 ID 未变化，因此正常。

> 语音约束中的 `sampleRate: 48000`、`channelCount: 1` 为 ideal 语义
> （非 exact/min/max），不会触发 OverconstrainedError；**唯一硬约束是
> deviceId 的 exact**。视频引擎 `startVideo()` 存在同一缺陷类别
> （摄像头 ID exact），一并修复。

## 3. 修复内容

`webclient/js/media.js`：

1. 新增 `acquireUserMediaWithFallback(primary, fallbackNoDevice, fallbackBare)`：
   依次尝试三档约束，仅在 `OverconstrainedError` / `NotFoundError` 时降级——
   ① 完整约束（含 `{ exact: deviceId }`）；
   ② 去掉 exact deviceId，保留回声消除/降噪/采样率/单声道（回退默认输入设备）；
   ③ `{ audio: true }` / `{ video: true }` 完全交给浏览器。
   权限拒绝（`NotAllowedError`）等错误**不降级**，直接抛出由 UI 提示授权。
2. `startVoice()`：改用降级链获取音频流（AudioContext 48000 重采样层不变，
   输入流采样率差异自动适配）。
3. `startVideo()`：摄像头获取同步改用降级链（同缺陷类别）。

## 4. 验证

| 检查项 | 结果 |
|---|---|
| `node --check` 语法（media.js / app.js） | PASS |
| 真实源码提取 + mock getUserMedia 集成验证（4 场景：过期 ID 降级 / 全失败兜底 / 权限拒绝不降级 / 有效 ID 一次成功） | **4/4 PASS** |
| V3 网关重新打包（PyInstaller），产物 `_internal/js/media.js` 与源码 md5 一致 | PASS |
| 打包网关 HTTP 冒烟（页面 200 + 新函数已分发） | PASS |
| 打包双网关链路冒烟（登录/互见/聊天/语音 8 项） | **8/8 PASS** |

## 5. 交付物

- **源码**：`webclient/js/media.js`（降级链修复，语音 + 视频）；
- **`test/V3`**：`resources/nevo_gateway` 已替换为新构建
  （`nevo_gateway.exe` md5 `2b07de3f…`，`media.js` md5 `dab3bbf1…`）；
- 服务器无改动，无需部署。

## 6. 备注

- 浏览器实测（IAB）因本机 webview 环境不可用未执行，采用真实源码提取 +
  mock 集成验证替代；如本机复现仍有问题，可再手动验证设备选择流程。
- 语音修复后若仍需固定指定麦克风，可在设备选择器保存前重新枚举校验设备
  存在性（后续可选项，当前降级链已覆盖过期场景）。
