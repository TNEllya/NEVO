# NEVO 客户端启动动画设计（视频生成方案）

> 目标：为 Electron 客户端（V3）制作一段约 5 秒的电影级 3D 启动动画。
> 品牌锚点：**官方斜切 Logo**（`docs/assets/ne-logo.png`，生产环境复制到 `webclient/assets/branding/`）、主色 `#F5B731`（金黄）、底色 `#1A1B1E`（炭灰）。
> 启动窗口规格：**550 × 330**，背景**纯深灰**（无渐变/无暗角/无颗粒），图标居中偏上、占比偏小，底部金色加载进度条。
> 配套实时预览原型：`docs/previz-startup-animation.html`（双击即可在浏览器查看动态效果）。

---

## 1. 一句话概念

纯净深灰空间中，一块半透明磨砂玻璃徽牌（内嵌官方斜切 Logo）失重悬浮、居中偏上，金黄光线掠过玻璃棱边折射出光芒，下方进度条指示加载；
镜头单次缓慢推进，浅景深微距质感，60 帧丝滑，现代极简科技风。

---

## 2. 分镜脚本（5 s @ 60 fps）

| 时间 | 画面 | 运镜 | 光效 |
|------|------|------|------|
| 0.0 – 0.8 s | 黑场渐显：炭灰空间浮现，体积雾与微尘缓慢漂浮 | 远景固定 | 右上方微弱金色辉光渗入 |
| 0.8 – 2.5 s | 玻璃徽牌（官方 Logo）从虚焦中浮现，带轻微起伏悬浮 | 推镜启动（慢） | 第一次边缘扫光，棱边折射金芒 |
| 2.5 – 4.0 s | 推近至特写，景深收窄，焦外金色 bokeh 增多 | 推镜主段（匀速） | 光束穿越棱边产生高光星芒，玻璃体内黑色反光与金边对比 |
| 4.0 – 5.0 s | 对焦至最锐利一帧并稳态定格，供 UI 淡入接管 | 微推停止 | 收敛为稳定的金色轮廓光 |

---

## 3. 两条制作路线

**路线 A · 整体直出（快）**
把 §4 提示词整体投给视频模型，一次成片。
风险：AI 会自行"重绘" N 字形，Logo 细节可能扭曲走样，适合先验证氛围。

**路线 B · 分层合成（推荐，保真度最高）**
让 AI 只生成"**空白磨砂玻璃板 + 环境 + 光效**"，真实的 N 标不进模型：
- 后期方案：AE/Premiere 中将官方 Logo 以"屏幕/叠加"混合模式贴上玻璃板表面；
- **Electron 方案（零成本）**：`<video>` 打底播 AI 环境视频，上层用 HTML/CSS 叠真实 Logo，
  并用 `backdrop-filter` 还原磨砂质感（`previz-startup-animation.html` 已实现该效果，可直接复用）。
  两层做同一缓动的缩放即可与视频运镜同步，完全规避 AI 画错 Logo 的问题。

---

## 4. 视频生成提示词

### 4.1 英文母版（Sora / Veo 3 / Runway Gen-3 · 路线 A）

```text
Cinematic 3D logo reveal, 5 seconds, one continuous shot. A translucent frosted-glass
emblem floats weightlessly at the center of a vast charcoal-gray minimalist void,
with soft volumetric haze and slowly drifting dust motes catching the light.
Warm golden-yellow light (#F5B731) streams in from the upper right and grazes along
the glass edges, refracting into brilliant prismatic flares and crisp specular
star-glints; deep obsidian-black reflections pool inside the frosted body, giving
the yellow-and-black palette a restrained premium contrast. The emblem bobs almost
imperceptibly, suspended mid-air with a faint micro-rotation.
Camera: single slow smooth dolly-in, medium-wide to close-up, no cuts.
Shallow depth of field with gentle golden bokeh; the glass starts slightly
out-of-focus and racks into tack-sharp focus as the camera approaches.
Physically-based rendering, ray-traced refraction and dispersion, ultra-smooth
60 fps motion, 4K UHD. Modern minimalist tech aesthetic, high-end commercial
product-film look, clean centered composition.
```

### 4.2 英文·路线 B（空白玻璃板，供叠加真实 Logo）

```text
Cinematic macro shot, 5 seconds, one continuous shot. An EMPTY translucent
frosted-glass rounded square tile — completely blank surface, no logo, no text,
no engraving — floats weightlessly in a charcoal-gray minimalist void with soft
volumetric haze and drifting dust motes. Golden-yellow light (#F5B731) grazes the
tile's edges, refracting into prismatic edge-flares; deep black reflections sit
inside the frosted body. Keep the tile's face clean, even and uncluttered for
post compositing. Camera: slow dolly-in to close-up, shallow depth of field,
golden bokeh, rack focus onto the tile. Physically-based rendering, ray-traced
refraction, 60 fps, 4K UHD, modern minimalist tech look.
```

### 4.3 中文版（即梦 / 可灵 Kling · 路线 A）

```text
电影级 3D 产品开场镜头，时长 5 秒，单一连续镜头。深邃的炭灰色极简空间中，
一块半透明的磨砂玻璃方形徽牌失重般缓缓悬浮，周围有稀薄的体积雾与缓慢漂浮的
微尘颗粒。暖金黄色光线（#F5B731）从右上方斜射而入，沿玻璃棱边掠过，在边缘
折射出耀眼的金色光芒与锐利的高光星芒；玻璃磨砂体内沉淀着深黑色的反射，
黄黑对比克制而高级。徽牌带着几乎不可察觉的上下起伏与微小旋转，悬浮于空中。
运镜：一次连续的缓慢推镜，由中景匀速推至特写，无剪辑。浅景深，柔和的金色
焦外光斑；玻璃从轻微虚化逐渐对焦至锐利清晰。物理渲染，光线追踪折射与色散，
60 帧丝滑流畅，4K 画质。现代极简科技风，高端商业产品片质感，居中构图，
背景纯净深灰。
```

### 4.4 负面提示词（各平台通用）

```text
文字、字母、水印、人物、手、多余物体、杂乱背景、镜头切换、画面抖动、频闪、
低帧率卡顿、过曝白场、重噪点、形状扭曲变形、塑料廉价感
```

### 4.5 平台投放建议

| 平台 | 建议 |
|------|------|
| Sora / Veo 3 | 直接投英文母版；Veo 3 可在末尾追加音效描述：`deep soft ambient hum with a delicate glass chime at the focus moment`（客户端播放仍建议静音） |
| Runway Gen-3 | 提示词压缩为一两句主描述；Camera Control 选 **Dolly-in、低强度**；可用 Motion Brush 锁定玻璃主体减少漂移 |
| 可灵 Kling | 投中文版，运镜选「推进」，创意/相关性取中间偏高 |
| 即梦（推荐工作流） | 先用**图片模式**以同一提示词生成首帧"定妆照"反复抽卡满意后，再用**图生视频**驱动运动——首帧构图与 Logo 形态可控性最好 |

---

## 5. 导出与集成规格

| 项目 | 规格 |
|------|------|
| 时长 | 5 s，其中最后 0.6–1.0 s 为稳态定格，留给 UI 淡入衔接 |
| 分辨率 | 4K（3840×2160）导出，客户端按窗口尺寸自适应播放 |
| 帧率 | 60 fps；模型只出 30 fps 时用 RIFE/Flowframes 补帧至 60 |
| 编码 | H.264 High@L5.0 / MP4；4K 码率 ≥ 20 Mbps（或 CRF 18–20 压制，控制在 ~8 MB） |
| 音频 | 无声（Electron 中 muted 播放）；如需保留 Veo 3 音效另存一版 |
| 存放位置 | `webclient/assets/branding/splash.mp4` + `splash-poster.jpg`（首帧，防黑闪） |
| 启动窗口 | 550 × 330，背景纯深灰 `#1A1B1E`，无渐变/暗角/颗粒 |
| Logo 资产 | `docs/assets/ne-logo.png`（透明底，已裁边 681×584；生产复制到 `webclient/assets/branding/`） |
| 版式 | 玻璃徽牌约 60 px，水平居中、垂直 40%（居中偏上）；进度条 280×8 px 位于 73.5% 高度处，金色渐变 `#C98F1B → #F5B731 → #FFE9AE`，可绑定真实加载进度 |

### Electron 集成要点

```js
// 透明无边框 splash 窗口
const splash = new BrowserWindow({
  width: 480, height: 480, frame: false, transparent: true,
  resizable: false, alwaysOnTop: true, skipTaskbar: true,
});
splash.loadFile('assets/branding/splash.html');
// splash.html 内：<video autoplay muted playsinline poster="splash-poster.jpg" src="splash.mp4">
// 结束时机：video.onended 或主窗口 ready-to-show（取先到者）→ splash 300 ms 透明淡出 → destroy
```

注意事项：
- 主窗口就绪前不要销毁 splash；淡出与主窗显示需交叉衔接（≤ 300 ms），避免闪黑。
- mp4 随 asar 打包即可（`loadFile` 相对路径）；若走 extraResources 记得改绝对路径拼接。
- 首帧海报图必须设置，防止视频加载期间闪纯黑。

---

## 6. 备选：实时渲染方案（已附原型）

`docs/previz-startup-animation.html` 已按定稿版式实现（纯 CSS/JS，双击即可预览）：
550 × 330 画布、纯深灰背景、官方斜切 Logo 置于磨砂玻璃徽牌内（居中偏上、占比偏小），
旋转棱边折射光 + 扫光 + 悬浮起伏 + 微推镜对焦 + 微尘景深 + 底部金色加载进度条，60 fps 实时渲染。

**生产落地**：`test/V3版本客户端的启动动画/` —— 含生产版 `splash.html`（宿主进度 API：
`NevoSplash.setProgress / setIndeterminate / finish`，未接入宿主时自动模拟循环演示）、
Electron 主进程与 preload 接入示例、README 集成说明。双击 `splash.html` 即可独立预览。

**已接入 V3 客户端（2026-08-26）**：生产副本位于 `webclient/electron/splash/`（splash.html +
splash-preload.js + assets），`main.js` 在 `whenReady` 最先创建 splash 窗口并按启动阶段驱动进度
（网关冷启动为扫动模式），主窗口改为 `show:false`、`ready-to-show` 时 `finish()` 交接；
`package.json` 的 `build.files` 已加入 `splash/**/*`。重新打包（`npm run build:dir`）后
`test/V3/NEVO.exe` 启动即先显示动画再进入原页面，已实测验证。

相对预渲染视频的优势：矢量无损、体积 < 20 KB、任意分辨率/DPR 锐利、可跟随主题换色、
无需处理加载与循环点。**若非追求"电影级光线追踪折射"质感，实时方案是更工程化的首选**；
两者也可组合：实时版作兜底，视频版作高配彩蛋。

---

## 7. 验收清单

- [ ] 全程 60 fps 无掉帧（开发机 Performance 面板确认）
- [ ] 首帧从黑场渐显，无白闪/资源未加载闪烁
- [ ] Logo 不变形、品牌色 `#F5B731` 准确（路线 B 必查）
- [ ] 结尾淡出与主窗口显示交叉衔接 ≤ 300 ms
- [ ] 视频文件压制后增量 < 8 MB；离线（无网络）可正常播放
- [ ] Windows / macOS 双平台透明窗口下边缘无锯齿毛边
