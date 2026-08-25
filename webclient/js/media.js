/**
 * NEVO Media Engine — WebCodecs 编解码 + WebSocket 媒体桥接
 * 负责语音/视频的采集、编码、传输、解码、播放
 * 依赖：浏览器 WebCodecs API、AudioContext、canvas
 */
(function (global) {
  'use strict';

  const MediaState = {
    // 语音
    voiceActive: false,
    voiceStream: null,
    audioContext: null,
    audioSource: null,
    audioAnalyser: null,
    audioEncoder: null,
    audioDecoder: null,
    micRafId: null,
    // 远端语音播放
    remoteAudioContext: null,
    remoteMasterGain: null,
    remoteAudioQueue: [],        // 抖动缓冲：待播放的 AudioBuffer
    remoteAudioPlaying: false,
    _nextPlayTime: 0,            // 时钟对齐排程：下一帧的 AudioContext 起始时刻
    // 波形渲染 DOM 缓存（避免每帧 rAF 全量 querySelector）
    _wfCache: { self: null, bars: new Map() },
    // 视频渲染缓存
    _lastCanvasW: 0,
    _lastCanvasH: 0,
    // 视频
    videoActive: false,
    videoStream: null,
    videoEncoder: null,
    videoDecoder: null,
    _videoStreamOwned: true,
    // 屏幕共享
    screenActive: false,
    screenStream: null,
    screenEncoder: null,
    // 解码视频渲染
    remoteVideoCanvas: null,
    remoteVideoCtx: null,
    // 视频大厅：user_id -> { canvas, ctx, decoder, w, h }（多人网格解码目标）
    lobbyTargets: new Map(),
    // 频道内共享画面浮窗：sender_id -> { tile, canvas, ctx, decoder, w, h, lastFrameTime }
    shareTargets: new Map(),
    // 共享渲染容器：null=右下角浮窗；非 null=共享大厅网格
    shareLobbyGrid: null,
    // 音频共享者活跃状态：user_id -> 最近帧时间戳
    audioShareUsers: new Map(),
    _shareStaleTimer: null,
    // 应用音频共享（发送端）
    audioShareActive: false,
    audioShareMode: 'media',        // 'media'（MediaStream 源）| 'gateway'（WASAPI loopback 回退）
    audioShareStream: null,
    audioShareCtx: null,
    audioShareEncoder: null,
    audioShareWorkletNode: null,
    _audioShareFrameCount: 0,
    _screenShareAudio: false,
    _loopbackTs: 0,
    // 应用音频共享（接收端解码播放）
    audioShareDecoder: null,
    audioShareQueue: [],
    audioSharePlaying: false,
    _audioShareNextPlayTime: 0,
    _audioShareDrainTimer: null,
    // PTT
    pttActive: false,
    inputMode: 'continuous', // continuous | ptt | vad
    // 波形数据
    waveformLevels: new Map(), // user_id -> level
    // 本地说话状态上报（VAD）
    speakingSent: false,
    lastSpeakTime: 0,
  };

  const CODEC_CONFIG = {
    audio: {
      codec: 'opus',
      sampleRate: 48000,
      numberOfChannels: 1,
      bitrate: 48000, // 48kbps：语音清晰度与带宽的平衡点（32k 下齿音/电音感明显）
    },
    video: {
      codec: 'avc1.4D0028', // H.264 Main Profile Level 4.0（1080p@30 内可用）
      width: 640,
      height: 480,
      fps: 30,
      bitrate: 1000000,
    },
  };

  // 根据分辨率/帧率动态选择 H.264 codec 配置：
  // - ≤720p@30 用 Baseline 3.1（低延迟、软硬解兼容性最好）
  // - 1080p@30 内用 Main Profile 4.0（修复旧配置 Baseline 3.1 无法编码 1080p 的问题）
  // - 更高规格回退 Main Profile 5.0
  function pickVideoCodec(width, height, fps) {
    const w = width || 640, h = height || 480, f = fps || 30;
    if (w * h <= 1280 * 720 && f <= 30) return 'avc1.42E01F';
    if (w * h <= 1920 * 1080 && f <= 30) return 'avc1.4D0028';
    return 'avc1.4D0033';
  }

  // 本地 VAD 说话检测参数
  // 将 VAD 上报阈值与波形显示阈值对齐，防止"远程已显示说话但本地波形未动"的不同步现象
  const SPEAK_THRESHOLD = 0.08;      // VAD 上报阈值（与 WAVEFORM_THRESHOLD 一致）
  const WAVEFORM_THRESHOLD = 0.08;   // 本地波形显示阈值（高于环境噪音）
  const SPEAK_RELEASE_MS = 600;      // 停止说话判定延迟（毫秒）
  // VAD 输入模式下的 RMS 阈值：RMS 与频谱归一化量纲不同，0.02（约 -34dB）
  // 对应连续模式 0.08 的灵敏度档位，避免环境噪音被误判为说话
  const VAD_RMS_THRESHOLD = 0.02;

  // ---- WS 媒体帧发送 ----

  function sendMediaFrame(type, data, extra = {}) {
    if (!global.NevoApp || !global.NevoApp.state || !global.NevoApp.state.ws) return;
    if (global.NevoApp.state.ws.readyState !== WebSocket.OPEN) return;
    // 将 ArrayBuffer 转为 base64
    const b64 = arrayBufferToBase64(data);
    global.NevoApp.state.ws.send(JSON.stringify({
      action: 'media_frame',
      params: { type, data: b64, ...extra },
      id: 0, // 媒体帧不需要响应
    }));
  }

  // 上报本地说话状态给网关（由网关转发服务器广播给其他客户端）
  function sendSpeakingState(speaking) {
    if (!global.NevoApp || !global.NevoApp.state || !global.NevoApp.state.ws) return;
    if (global.NevoApp.state.ws.readyState !== WebSocket.OPEN) return;
    global.NevoApp.state.ws.send(JSON.stringify({
      action: 'speaking_state',
      params: { speaking },
      id: 0, // 不需要响应
    }));
  }

  function arrayBufferToBase64(buf) {
    const bytes = new Uint8Array(buf);
    let binary = '';
    const chunk = 32768; // 增大分块，减少字符串拼接次数与 GC 压力
    for (let i = 0; i < bytes.length; i += chunk) {
      binary += String.fromCharCode.apply(null, bytes.subarray(i, i + chunk));
    }
    return btoa(binary);
  }

  function base64ToArrayBuffer(b64) {
    const binary = atob(b64);
    const bytes = new Uint8Array(binary.length);
    for (let i = 0; i < binary.length; i++) bytes[i] = binary.charCodeAt(i);
    return bytes.buffer;
  }

  // ---- getUserMedia 约束降级获取 ----
  // 设备 ID 以 { exact } 约束传入时，若该 ID 已过期（设备拔插、蓝牙断连、
  // 系统/浏览器更新后 ID 重排），getUserMedia 会抛 OverconstrainedError——
  // "本机无法访问麦克风、另一平台正常"的典型来源（localStorage 中保存了
  // 上次选择的设备 ID，换设备/断连后失效）。
  // 处理：OverconstrainedError/NotFoundError 时逐级降级重试——
  //   ① 去掉 exact deviceId，保留其余设置约束（回声消除/降噪/采样率/声道）
  //   ② 完全交给浏览器默认（{audio:true} / {video:true}）
  // 权限拒绝（NotAllowedError）等错误不降级，直接抛出由 UI 提示用户授权。
  async function acquireUserMediaWithFallback(primary, fallbackNoDevice, fallbackBare) {
    let lastErr = null;
    for (const constraints of [primary, fallbackNoDevice, fallbackBare]) {
      try {
        return await navigator.mediaDevices.getUserMedia(constraints);
      } catch (e) {
        lastErr = e;
        if (e.name !== 'OverconstrainedError' && e.name !== 'NotFoundError') {
          throw e;
        }
      }
    }
    throw lastErr;
  }

  // ============================================================
  // 语音引擎
  // ============================================================

  async function startVoice(inputDeviceId) {
    if (MediaState.voiceActive) return;
    try {
      const baseAudio = {
        echoCancellation: true,
        autoGainControl: true,
        noiseSuppression: true,
        sampleRate: CODEC_CONFIG.audio.sampleRate,
        channelCount: 1,
      };
      MediaState.voiceStream = await acquireUserMediaWithFallback(
        { audio: { ...baseAudio, deviceId: inputDeviceId ? { exact: inputDeviceId } : undefined } },
        // 设备 ID 过期（OverconstrainedError）：回退默认输入设备
        { audio: baseAudio },
        // 设备不支持强制采样率/声道：完全交给浏览器默认
        { audio: true },
      );
      MediaState.audioContext = new (window.AudioContext || window.webkitAudioContext)({
        sampleRate: CODEC_CONFIG.audio.sampleRate,
      });
      MediaState.audioSource = MediaState.audioContext.createMediaStreamSource(MediaState.voiceStream);
      MediaState.audioAnalyser = MediaState.audioContext.createAnalyser();
      MediaState.audioAnalyser.fftSize = 256;
      MediaState.audioAnalyser.smoothingTimeConstant = 0.6;
      MediaState.audioSource.connect(MediaState.audioAnalyser);

      // WebCodecs 音频编码器
      if (typeof AudioEncoder !== 'undefined') {
        MediaState.audioEncoder = new AudioEncoder({
          output: (chunk, metadata) => {
            // 发送编码后的 Opus 帧到网关
            const buf = new ArrayBuffer(chunk.byteLength);
            chunk.copyTo(buf);
            sendMediaFrame('voice', buf);
          },
          error: (e) => console.error('[MEDIA] AudioEncoder error:', e),
        });
        MediaState.audioEncoder.configure({
          codec: CODEC_CONFIG.audio.codec,
          sampleRate: CODEC_CONFIG.audio.sampleRate,
          numberOfChannels: CODEC_CONFIG.audio.numberOfChannels,
          bitrate: CODEC_CONFIG.audio.bitrate,
        });

        // 使用 AudioWorklet 提取 PCM 数据
        await startAudioWorklet();
      }

      // 初始化远端音频解码器
      if (typeof AudioDecoder !== 'undefined') {
        MediaState.audioDecoder = new AudioDecoder({
          output: (frame) => playRemoteAudio(frame),
          error: (e) => console.error('[MEDIA] AudioDecoder error:', e),
        });
        MediaState.audioDecoder.configure({
          codec: CODEC_CONFIG.audio.codec,
          sampleRate: CODEC_CONFIG.audio.sampleRate,
          numberOfChannels: CODEC_CONFIG.audio.numberOfChannels,
        });
      }

      // 远端播放 AudioContext + 主音量节点（应用"输出音量"设置）
      MediaState.remoteAudioContext = new (window.AudioContext || window.webkitAudioContext)({
        sampleRate: CODEC_CONFIG.audio.sampleRate,
      });
      MediaState.remoteMasterGain = MediaState.remoteAudioContext.createGain();
      MediaState.remoteMasterGain.gain.value = 1.0;
      MediaState.remoteMasterGain.connect(MediaState.remoteAudioContext.destination);
      const outVol = global.NevoApp && global.NevoApp.getSetting
        ? Number(global.NevoApp.getSetting('output_volume', 100)) || 100 : 100;
      MediaState.remoteMasterGain.gain.value = Math.min(1, Math.max(0, outVol / 100));

      MediaState.voiceActive = true;

      // 启动波形可视化
      startWaveformMonitor();
      // 波形容器加上 active 类，CSS 动画作为后备
      const selfWf = document.getElementById('my-waveform');
      if (selfWf) selfWf.classList.add('active');

      console.log('[MEDIA] Voice engine started');
    } catch (e) {
      console.error('[MEDIA] Failed to start voice:', e);
      // 清理已创建的 AudioContext/编码器/解码器等部分资源，避免泄漏
      stopVoice();
      throw e;
    }
  }

  async function startAudioWorklet() {
    // 首选 AudioWorklet（128 帧 ≈ 2.7ms 缓冲，实时线程低延迟），
    // 失败时回退 ScriptProcessorNode（2048 帧 ≈ 43ms，兼容老旧环境）。
    // 旧实现的 ScriptProcessor 4096 帧缓冲（≈85ms）会显著拖慢语音往返延迟。
    if (typeof AudioWorkletNode !== 'undefined' && MediaState.audioContext.audioWorklet) {
      try {
        const workletSrc = `
          class NevoPCMProcessor extends AudioWorkletProcessor {
            constructor() {
              super();
              this._pending = new Float32Array(0);
            }
            process(inputs) {
              const input = inputs[0];
              if (input && input.length && input[0].length) {
                const ch = input[0];
                // 累积到 960 样本（20ms @ 48kHz）再投递：
                // 1) 保证 Opus 编码器输出标准 20ms 帧（各 Chromium 版本行为一致，
                //    避免部分版本按输入块长度输出非 20ms 帧导致对端播放断档）；
                // 2) 主线程消息频率从 ~375 次/s 降到 50 次/s，显著降低
                //    编码/发送路径的抖动（语音卡顿的重要来源）。
                const merged = new Float32Array(this._pending.length + ch.length);
                merged.set(this._pending);
                merged.set(ch, this._pending.length);
                this._pending = merged;
                if (this._pending.length >= 960) {
                  const out = this._pending.slice(0, 960);
                  this._pending = this._pending.slice(960);
                  this.port.postMessage(out, [out.buffer]);
                }
              }
              return true;
            }
          }
          registerProcessor('nevo-pcm-processor', NevoPCMProcessor);
        `;
        const blobUrl = URL.createObjectURL(new Blob([workletSrc], { type: 'application/javascript' }));
        await MediaState.audioContext.audioWorklet.addModule(blobUrl);
        URL.revokeObjectURL(blobUrl);
        const workletNode = new AudioWorkletNode(MediaState.audioContext, 'nevo-pcm-processor');
        workletNode.port.onmessage = (ev) => {
          if (!MediaState.voiceActive || !MediaState.audioEncoder || MediaState.audioEncoder.state !== 'configured') return;
          if (MediaState.inputMode === 'ptt' && !MediaState.pttActive) return;
          if (MediaState.inputMode === 'vad' && !checkVADData(ev.data)) return;
          const frame = new AudioData({
            format: 'f32-planar',
            sampleRate: CODEC_CONFIG.audio.sampleRate,
            numberOfFrames: ev.data.length,
            numberOfChannels: 1,
            timestamp: MediaState.audioContext.currentTime * 1e6,
            data: ev.data,
          });
          try { MediaState.audioEncoder.encode(frame); } catch (err) { /* 编码器可能处于错误状态 */ }
          frame.close();
        };
        MediaState.audioSource.connect(workletNode);
        workletNode.connect(MediaState.audioContext.destination);
        MediaState._audioWorkletNode = workletNode;
        return;
      } catch (e) {
        console.warn('[MEDIA] AudioWorklet unavailable, falling back to ScriptProcessor:', e);
      }
    }

    // 后备：ScriptProcessorNode
    const processor = MediaState.audioContext.createScriptProcessor(2048, 1, 1);
    processor.onaudioprocess = (e) => {
      if (!MediaState.voiceActive || !MediaState.audioEncoder || MediaState.audioEncoder.state !== 'configured') return;
      if (MediaState.inputMode === 'ptt' && !MediaState.pttActive) return;
      if (MediaState.inputMode === 'vad' && !checkVAD(e.inputBuffer)) return;

      const inputData = e.inputBuffer.getChannelData(0);
      const frame = new AudioData({
        format: 'f32-planar',
        sampleRate: CODEC_CONFIG.audio.sampleRate,
        numberOfFrames: inputData.length,
        numberOfChannels: 1,
        timestamp: MediaState.audioContext.currentTime * 1e6,
        data: inputData,
      });
      try {
        MediaState.audioEncoder.encode(frame);
      } catch (err) {
        // 编码器可能处于错误状态
      }
      frame.close();
    };
    MediaState.audioSource.connect(processor);
    processor.connect(MediaState.audioContext.destination);
    MediaState._audioProcessor = processor;
  }

  // VAD：基于 RMS 阈值（Float32Array 版本，供 AudioWorklet 使用）
  function checkVADData(data) {
    let sum = 0;
    for (let i = 0; i < data.length; i++) sum += data[i] * data[i];
    const rms = Math.sqrt(sum / data.length);
    return rms > VAD_RMS_THRESHOLD;
  }

  // VAD：基于 RMS 阈值（AudioBuffer 版本，供 ScriptProcessor 使用）
  function checkVAD(inputBuffer) {
    return checkVADData(inputBuffer.getChannelData(0));
  }

  function stopVoice() {
    MediaState.voiceActive = false;
    // 重置本地说话状态，避免其他客户端残留“说话中”指示
    if (MediaState.speakingSent) {
      MediaState.speakingSent = false;
      sendSpeakingState(false);
    }
    if (MediaState.micRafId) cancelAnimationFrame(MediaState.micRafId);
    MediaState.micRafId = null;
    if (MediaState._audioWorkletNode) {
      try {
        MediaState._audioWorkletNode.disconnect();
        MediaState._audioWorkletNode.port.close();
      } catch (_) {}
      MediaState._audioWorkletNode = null;
    }
    if (MediaState._audioProcessor) {
      try { MediaState._audioProcessor.disconnect(); } catch (_) {}
      MediaState._audioProcessor = null;
    }
    if (MediaState.audioEncoder) {
      try { MediaState.audioEncoder.flush(); MediaState.audioEncoder.close(); } catch (_) {}
      MediaState.audioEncoder = null;
    }
    if (MediaState.audioDecoder) {
      try { MediaState.audioDecoder.close(); } catch (_) {}
      MediaState.audioDecoder = null;
    }
    if (MediaState.audioSource) {
      try { MediaState.audioSource.disconnect(); } catch (_) {}
      MediaState.audioSource = null;
    }
    if (MediaState.audioAnalyser) {
      try { MediaState.audioAnalyser.disconnect(); } catch (_) {}
      MediaState.audioAnalyser = null;
    }
    if (MediaState.audioContext) {
      try { MediaState.audioContext.close(); } catch (_) {}
      MediaState.audioContext = null;
    }
    const selfWf = document.getElementById('my-waveform');
    if (selfWf) selfWf.classList.remove('active');
    // 清理远端播放：停止排程、清空抖动缓冲、断开主音量节点
    if (MediaState._remoteDrainTimer) { clearTimeout(MediaState._remoteDrainTimer); MediaState._remoteDrainTimer = null; }
    MediaState.remoteAudioQueue = [];
    MediaState.remoteAudioPlaying = false;
    MediaState._nextPlayTime = 0;
    // 清理共享音频播放（解码器/队列随远端上下文一并关闭）
    if (MediaState._audioShareDrainTimer) { clearTimeout(MediaState._audioShareDrainTimer); MediaState._audioShareDrainTimer = null; }
    if (MediaState.audioShareDecoder) {
      try { MediaState.audioShareDecoder.close(); } catch (_) {}
      MediaState.audioShareDecoder = null;
    }
    MediaState.audioShareQueue = [];
    MediaState.audioSharePlaying = false;
    MediaState._audioShareNextPlayTime = 0;
    if (MediaState.remoteMasterGain) {
      try { MediaState.remoteMasterGain.disconnect(); } catch (_) {}
      MediaState.remoteMasterGain = null;
    }
    if (MediaState.remoteAudioContext) {
      try { MediaState.remoteAudioContext.close(); } catch (_) {}
      MediaState.remoteAudioContext = null;
    }
    if (MediaState.voiceStream) {
      MediaState.voiceStream.getTracks().forEach(t => t.stop());
      MediaState.voiceStream = null;
    }
    console.log('[MEDIA] Voice engine stopped');
  }

  // ---- 远端语音播放 ----

  // 语音帧固定 20ms（48kHz / 960 样本）。使用"排程循环 + 抖动缓冲"平滑播放，
  // 替代"每帧立即 createBufferSource().start()"的旧方案：
  //  - 避免网络突发时多个 BufferSource 重叠导致爆音
  //  - 避免帧到达间隙 >8ms 即静音（旧 MIN_REMOTE_FRAME_GAP_MS 会丢帧）
  //  - 大幅减少 AudioBufferSourceNode / AudioBuffer 的创建频率（GC 压力）
  const REMOTE_FRAME_MS = 20;
  const REMOTE_QUEUE_MAX = 12; // 240ms，超出说明网络延迟累积，丢弃最旧帧防止延迟堆积
  const REMOTE_PREFILL = 2;    // 预填 2 帧再开始播放，吸收起始抖动避免一帧一断

  function playRemoteAudio(frame) {
    if (!MediaState.remoteAudioContext) { frame.close(); return; }
    try {
      const buf = MediaState.remoteAudioContext.createBuffer(
        frame.numberOfChannels,
        frame.numberOfFrames,
        frame.sampleRate
      );
      for (let ch = 0; ch < frame.numberOfChannels; ch++) {
        const chData = new Float32Array(frame.numberOfFrames);
        frame.copyTo(chData, { planeIndex: ch });
        buf.copyToChannel(chData, ch);
      }
      frame.close();
      if (MediaState.remoteAudioQueue.length >= REMOTE_QUEUE_MAX) {
        MediaState.remoteAudioQueue.shift();
      }
      MediaState.remoteAudioQueue.push(buf);
      if (!MediaState.remoteAudioPlaying &&
          MediaState.remoteAudioQueue.length >= REMOTE_PREFILL) {
        MediaState.remoteAudioPlaying = true;
        drainRemoteAudio();
      }
    } catch (e) {
      frame.close();
    }
  }

  function drainRemoteAudio() {
    const buf = MediaState.remoteAudioQueue.shift();
    if (!buf || !MediaState.remoteAudioContext) {
      MediaState.remoteAudioPlaying = false;
      return;
    }
    const ctx = MediaState.remoteAudioContext;
    try {
      const src = ctx.createBufferSource();
      src.buffer = buf;
      src.connect(MediaState.remoteMasterGain || ctx.destination);
      // 对齐 AudioContext 时钟排程（start(when) 精确到采样点）：
      // 每帧在上帧结束的精确时刻开始，彻底消除 setTimeout 漂移
      // 造成的周期性断音/卡顿。
      const now = ctx.currentTime;
      if (MediaState._nextPlayTime < now + 0.003) {
        // 落后（欠载重启动/定时器迟到）：钳制到 3ms 后，避免 start 时刻在过去
        MediaState._nextPlayTime = now + 0.003;
      }
      src.start(MediaState._nextPlayTime);
      MediaState._nextPlayTime += buf.duration;
      // 提前 5ms 唤醒：容忍定时器延迟，保证每帧在精确时刻开始
      const delayMs = Math.max(2, (MediaState._nextPlayTime - ctx.currentTime) * 1000 - 5);
      MediaState._remoteDrainTimer = setTimeout(drainRemoteAudio, delayMs);
    } catch (e) {
      // 播放失败时按帧长重试，避免死循环
      MediaState._remoteDrainTimer = setTimeout(
        drainRemoteAudio, Math.max(10, (buf.duration || 0.02) * 1000));
    }
  }

  // 实时调整远端语音输出音量（0-100）
  function setRemoteVolume(v) {
    const g = MediaState.remoteMasterGain;
    if (g) g.gain.value = Math.min(1, Math.max(0, Number(v) / 100));
  }

  // 成员列表重建后清空波形 DOM 缓存，避免悬挂引用
  function resetWaveformCache() {
    MediaState._wfCache = { self: null, bars: new Map() };
  }

  // ---- 接收远端语音帧 ----

  function handleVoiceFrame(data) {
    if (!MediaState.audioDecoder || MediaState.audioDecoder.state !== 'configured') return;
    try {
      const buf = base64ToArrayBuffer(data.data);
      // 空载荷（网关注册/保活包被中继）不能喂给 AudioDecoder：
      // Chrome/Electron 会抛 "EncodingError: Null or empty decoder buffer"，
      // 解码器进入 closed 状态后所有语音帧被永久丢弃（"一段时间后无声音"的根因）。
      if (!buf.byteLength) return;
      const chunk = new EncodedAudioChunk({
        type: 'key',
        timestamp: Date.now() * 1000,
        data: buf,
      });
      MediaState.audioDecoder.decode(chunk);
    } catch (e) {
      // 解码错误，忽略
    }
  }

  // ---- 波形可视化 ----

  function startWaveformMonitor() {
    // 复用频谱缓冲，避免每帧 rAF 重复分配
    let dataBuf = null;
    const tick = () => {
      if (!MediaState.voiceActive || !MediaState.audioAnalyser) return;
      if (!dataBuf) dataBuf = new Uint8Array(MediaState.audioAnalyser.frequencyBinCount);
      MediaState.audioAnalyser.getByteFrequencyData(dataBuf);
      let sum = 0;
      for (let i = 0; i < dataBuf.length; i++) sum += dataBuf[i];
      const level = sum / dataBuf.length / 256;
      // 更新本地波形（使用 app.js 暴露的 state）
      const appState = global.NevoApp && global.NevoApp.state;
      const userId = appState && appState.userId ? String(appState.userId) : 'self';
      // 低于波形阈值时压到基线，避免环境噪音让波形一直假动
      updateWaveformUI(userId, level > WAVEFORM_THRESHOLD ? dataBuf : 0);
      // VAD：检测本地说话并上报网关（供其他客户端显示说话指示器）
      const nowMs = performance.now();
      if (level > SPEAK_THRESHOLD) {
        MediaState.lastSpeakTime = nowMs;
        if (!MediaState.speakingSent) {
          MediaState.speakingSent = true;
          sendSpeakingState(true);
        }
      } else if (MediaState.speakingSent && nowMs - MediaState.lastSpeakTime > SPEAK_RELEASE_MS) {
        MediaState.speakingSent = false;
        sendSpeakingState(false);
      }
      MediaState.micRafId = requestAnimationFrame(tick);
    };
    tick();
  }

  // 复用高度缓冲，避免每帧 rAF 反复分配数组
  const heightsBuf = [2, 2, 2, 2];

  // 将频谱/电平数据写入 out（复用），不再每次返回新数组
  function computeBarHeights(data, out) {
    const barCount = out.length;
    if (typeof data === 'number') {
      // 手动/测试传入电平时保留少量随机，避免死板
      for (let i = 0; i < barCount; i++) {
        const r = 0.85 + Math.random() * 0.3;
        out[i] = Math.max(2, Math.min(16, data * 100 * r));
      }
    } else if (data && data.length) {
      // 真实频谱数据：直接按频段平均值计算，不再加随机抖动，波形随语音真实变化
      const binSize = Math.floor(data.length / barCount) || 1;
      for (let i = 0; i < barCount; i++) {
        let sum = 0, count = 0;
        const start = i * binSize;
        const end = Math.min(start + binSize, data.length);
        for (let j = start; j < end; j++) { sum += data[j]; count++; }
        const avg = count ? sum / count : 0;
        out[i] = Math.max(2, Math.min(16, (avg / 256) * 100));
      }
    } else {
      for (let i = 0; i < barCount; i++) out[i] = 2;
    }
    return out;
  }

  // 容器上的 wf-bar 引用只查询一次（首次），之后复用
  function applyHeights(container, heights) {
    if (!container) return;
    let bars = container._wfBars;
    if (!bars) {
      bars = Array.prototype.slice.call(container.querySelectorAll('.wf-bar'));
      container._wfBars = bars;
    }
    for (let i = 0; i < bars.length && i < heights.length; i++) {
      const h = heights[i];
      if (bars[i]._lastH !== h) { bars[i]._lastH = h; bars[i].style.height = h + 'px'; }
    }
  }

  // 按 userId 缓存容器；成员列表重建后（DOM 断开）自动重新查询
  function getWfContainer(userId) {
    const cache = MediaState._wfCache.bars;
    let container = cache.get(userId);
    if (container === undefined || (container && !container.isConnected)) {
      container = document.querySelector('.voice-user[data-user-id="' + userId + '"] .waveform-bar') || null;
      cache.set(userId, container);
    }
    return container;
  }

  function getSelfWf() {
    const selfWf = MediaState._wfCache.self;
    if (selfWf && selfWf.isConnected) return selfWf;
    MediaState._wfCache.self = document.getElementById('my-waveform');
    return MediaState._wfCache.self;
  }

  function updateWaveformUI(userId, data) {
    const heights = computeBarHeights(data, heightsBuf);
    applyHeights(getWfContainer(userId), heights);
    applyHeights(getSelfWf(), heights);
  }

  // ============================================================
  // 视频引擎
  // ============================================================

  async function startVideo(deviceId, width, height, fps, reuseStream) {
    if (MediaState.videoActive) return;
    try {
      if (reuseStream) {
        // 复用调用方（如 PiP 预览）已打开的本地流，避免重复请求摄像头
        MediaState.videoStream = reuseStream;
        MediaState._videoStreamOwned = false;
      } else {
        const videoBase = {
          width: { ideal: width || 640 },
          height: { ideal: height || 480 },
          frameRate: { ideal: fps || 30 },
        };
        MediaState.videoStream = await acquireUserMediaWithFallback(
          { video: { ...videoBase, deviceId: deviceId ? { exact: deviceId } : undefined }, audio: false },
          // 摄像头 ID 过期（OverconstrainedError）：回退默认摄像头
          { video: videoBase, audio: false },
          { video: true, audio: false },
        );
        MediaState._videoStreamOwned = true;
      }
      // 用实际轨道尺寸配置编码器：ideal 约束下浏览器可能给出不同分辨率，
      // 编码器 configure 尺寸与输入帧不符会直接报错（零帧发送的根因）
      const vTrack = MediaState.videoStream.getVideoTracks()[0];
      const vSettings = vTrack ? vTrack.getSettings() : {};
      let vw = vSettings.width || width || 640;
      let vh = vSettings.height || height || 480;
      let vf = Math.round(vSettings.frameRate) || fps || 30;
      let codec = pickVideoCodec(vw, vh, vf);

      // WebCodecs 视频编码器
      if (typeof VideoEncoder !== 'undefined') {
        MediaState.videoEncoder = new VideoEncoder({
          output: (chunk, metadata) => {
            const buf = new ArrayBuffer(chunk.byteLength);
            chunk.copyTo(buf);
            const extra = {
              width: vw,
              height: vh,
              fps: vf,
              keyframe: chunk.type === 'key',
            };
            // H.264 关键帧输出的 decoderConfig.description（avcC/SPS/PPS）
            // 必须随帧传给接收端，否则部分 Chromium 无法初始化 decoder
            const desc = metadata && metadata.decoderConfig && metadata.decoderConfig.description;
            if (desc && chunk.type === 'key') extra.codec_description = arrayBufferToBase64(desc);
            sendMediaFrame('video', buf, extra);
          },
          error: (e) => console.error('[MEDIA] VideoEncoder error:', e),
        });
        MediaState.videoEncoder.configure({
          codec,
          width: vw,
          height: vh,
          bitrate: CODEC_CONFIG.video.bitrate,
          framerate: vf,
        });

        // 先置 active 再启动帧读取循环：readLoop 首次 while 检查依赖该标志，
        // 若在循环启动后才置位，循环立即退出导致视频一帧都不发送
        MediaState.videoActive = true;

        // 使用 VideoTrackReader 提取帧（或用 requestVideoFrameCallback）
        startVideoFrameLoop();
      }

      // 初始化远端视频解码器
      if (typeof VideoDecoder !== 'undefined') {
        MediaState.videoDecoder = new VideoDecoder({
          output: (frame) => renderRemoteVideoFrame(frame),
          error: (e) => console.error('[MEDIA] VideoDecoder error:', e),
        });
        MediaState.videoDecoder.configure({
          codec,
          width: vw,
          height: vh,
        });
      }

      console.log('[MEDIA] Video engine started', { codec, width: vw, height: vh, fps: vf });
    } catch (e) {
      // 失败时重置标志，避免"再次点击无法启动"
      MediaState.videoActive = false;
      console.error('[MEDIA] Failed to start video:', e);
      throw e;
    }
  }

  function startVideoFrameLoop() {
    const videoTrack = MediaState.videoStream.getVideoTracks()[0];
    if (!videoTrack) return;

        // 使用 MediaStreamTrackProcessor（如果可用）
    if (typeof MediaStreamTrackProcessor !== 'undefined') {
      const processor = new MediaStreamTrackProcessor({ track: videoTrack });
      const reader = processor.readable.getReader();
      const readLoop = async () => {
        while (MediaState.videoActive) {
          const { done, value: frame } = await reader.read();
          if (done) break;
          if (MediaState.videoEncoder && MediaState.videoEncoder.state === 'configured') {
            try {
              // 窗口/设备尺寸变化时重建编码器配置（WebCodecs 要求
              // configure 尺寸与输入帧一致，否则编码报错零帧输出）
              if (frame.codedWidth && (frame.codedWidth !== vw || frame.codedHeight !== vh)) {
                vw = frame.codedWidth; vh = frame.codedHeight;
                codec = pickVideoCodec(vw, vh, vf);
                MediaState.videoEncoder.configure({
                  codec,
                  width: vw,
                  height: vh,
                  bitrate: CODEC_CONFIG.video.bitrate,
                  framerate: vf,
                });
              }
              // 关键帧间隔控制（15 帧：更快出画面/恢复，接收端中途加入
              // 或丢帧后不用等太久）
              const keyFrame = (MediaState._videoFrameCount || 0) % 15 === 0;
              MediaState.videoEncoder.encode(frame, { keyFrame });
              MediaState._videoFrameCount = (MediaState._videoFrameCount || 0) + 1;
            } catch (e) {
              // 忽略编码错误
            }
          }
          frame.close();
        }
      };
      readLoop();
    } else {
      // 后备：使用 canvas + requestAnimationFrame
      const video = document.createElement('video');
      video.srcObject = MediaState.videoStream;
      video.play();
      const canvas = document.createElement('canvas');
      canvas.width = 640;
      canvas.height = 480;
      const ctx = canvas.getContext('2d', { alpha: false });
      let frameCount = 0;
      const captureLoop = () => {
        if (!MediaState.videoActive) return;
        ctx.drawImage(video, 0, 0, canvas.width, canvas.height);
        if (MediaState.videoEncoder && MediaState.videoEncoder.state === 'configured') {
          const frame = new VideoFrame(canvas, {
            timestamp: performance.now() * 1000,
          });
          try {
            const keyFrame = frameCount % 30 === 0;
            MediaState.videoEncoder.encode(frame, { keyFrame });
            frameCount++;
          } catch (e) {}
          frame.close();
        }
        requestAnimationFrame(captureLoop);
      };
      captureLoop();
    }
  }

  function stopVideo() {
    MediaState.videoActive = false;
    MediaState._videoFrameCount = 0;
    if (MediaState.videoEncoder) {
      try { MediaState.videoEncoder.flush(); MediaState.videoEncoder.close(); } catch (_) {}
      MediaState.videoEncoder = null;
    }
    if (MediaState.videoDecoder) {
      try { MediaState.videoDecoder.close(); } catch (_) {}
      MediaState.videoDecoder = null;
    }
    // 仅停止本次引擎自己打开的流；外部传入的复用流（如 PiP 预览）由调用方管理
    if (MediaState.videoStream) {
      if (MediaState._videoStreamOwned) MediaState.videoStream.getTracks().forEach(t => t.stop());
      MediaState.videoStream = null;
      MediaState._videoStreamOwned = true;
    }
    console.log('[MEDIA] Video engine stopped');
  }

  // ---- 远端视频渲染 ----

  function setRemoteVideoCanvas(canvas) {
    MediaState.remoteVideoCanvas = canvas;
    MediaState.remoteVideoCtx = canvas.getContext('2d', { alpha: false });
  }

  function renderRemoteVideoFrame(frame) {
    if (!MediaState.remoteVideoCanvas || !MediaState.remoteVideoCtx) {
      frame.close();
      return;
    }
    // 仅当分辨率变化时更新 canvas 尺寸；每帧重设会清空画布并触发重新分配，导致闪烁与开销
    if (MediaState._lastCanvasW !== frame.codedWidth || MediaState._lastCanvasH !== frame.codedHeight) {
      MediaState.remoteVideoCanvas.width = frame.codedWidth;
      MediaState.remoteVideoCanvas.height = frame.codedHeight;
      MediaState._lastCanvasW = frame.codedWidth;
      MediaState._lastCanvasH = frame.codedHeight;
    }
    MediaState.remoteVideoCtx.drawImage(frame, 0, 0);
    frame.close();
  }

  // ---- 视频大厅（多人）解码目标管理 ----

  // 大厅帧超时检测：某成员停止发送视频（关闭摄像头/掉线）后恢复头像占位
  let lobbyStaleTimer = null;

  function startLobbyStaleCheck() {
    if (lobbyStaleTimer) return;
    lobbyStaleTimer = setInterval(() => {
      const now = Date.now();
      for (const [, target] of MediaState.lobbyTargets) {
        if (target.canvas && target.canvas.style.display !== 'none' && now - (target.lastFrameTime || 0) > 2000) {
          target.canvas.style.display = 'none';
          const ph = target.canvas.parentElement && target.canvas.parentElement.querySelector('.lobby-tile-placeholder');
          if (ph) ph.style.display = 'flex';
        }
      }
    }, 1000);
  }

  function stopLobbyStaleCheck() {
    if (lobbyStaleTimer) { clearInterval(lobbyStaleTimer); lobbyStaleTimer = null; }
  }

  // 为某个频道成员注册解码目标 canvas；grid 重建时先 clear 再逐个注册
  function setLobbyVideoTarget(userId, canvas) {
    const ctx = canvas.getContext('2d', { alpha: false });
    let target = MediaState.lobbyTargets.get(userId);
    if (target) {
      target.canvas = canvas;
      target.ctx = ctx;
    } else {
      target = { userId, canvas, ctx, decoder: null, w: 0, h: 0, lastFrameTime: 0 };
      MediaState.lobbyTargets.set(userId, target);
    }
    startLobbyStaleCheck();
  }

  function removeLobbyVideoTarget(userId) {
    const target = MediaState.lobbyTargets.get(userId);
    if (!target) return;
    if (target.decoder) { try { target.decoder.close(); } catch (_) {} }
    MediaState.lobbyTargets.delete(userId);
    if (MediaState.lobbyTargets.size === 0) stopLobbyStaleCheck();
  }

  function clearLobbyVideoTargets() {
    for (const [, target] of MediaState.lobbyTargets) {
      if (target.decoder) { try { target.decoder.close(); } catch (_) {} }
    }
    MediaState.lobbyTargets.clear();
    stopLobbyStaleCheck();
  }

  // 解码输出 → 画到指定成员的 canvas
  function renderLobbyFrame(frame, target) {
    if (!target || !target.canvas || !target.ctx) {
      frame.close();
      return;
    }
    // 首次收到画面：显示 canvas、隐藏头像占位
    if (target.canvas.style.display === 'none') {
      target.canvas.style.display = 'block';
      const ph = target.canvas.parentElement && target.canvas.parentElement.querySelector('.lobby-tile-placeholder');
      if (ph) ph.style.display = 'none';
    }
    if (target.w !== frame.codedWidth || target.h !== frame.codedHeight) {
      target.canvas.width = frame.codedWidth;
      target.canvas.height = frame.codedHeight;
      target.w = frame.codedWidth;
      target.h = frame.codedHeight;
    }
    target.ctx.drawImage(frame, 0, 0);
    frame.close();
  }

  // ---- 接收远端视频帧 ----

  function handleVideoFrame(data) {
    if (!data || !data.data) return;
    const buf = base64ToArrayBuffer(data.data);
    // 与语音一致：空载荷直接跳过，避免解码器进入错误/关闭状态
    if (!buf.byteLength) return;

    // 屏幕共享帧（stream=screen）→ 频道共享浮窗（无条件，独立于 1v1 通话
    // /视频大厅：大厅分流会按 sender 找成员导致共享帧被丢弃 → 画面不显示）
    if (data.stream === 'screen') {
      handleShareScreenFrame(data, buf);
      return;
    }

    // 视频大厅模式：按 sender_id 路由到各成员的解码器
    if (MediaState.lobbyTargets.size > 0) {
      const target = MediaState.lobbyTargets.get(Number(data.sender_id) || 0);
      if (!target) return; // 非大厅目标成员（如不在大厅的其他频道成员）的帧直接丢弃
      try {
        // 惰性创建解码器：首次收到帧时按发送方分辨率/帧率推断 codec（与发送端同一规则）
        if (!target.decoder) {
          const codec = pickVideoCodec(data.width || 640, data.height || 480, data.fps || 30);
          target.decoder = new VideoDecoder({
            output: (frame) => renderLobbyFrame(frame, target),
            error: (e) => console.error('[MEDIA] Lobby VideoDecoder error:', e),
          });
          const config = {
            codec,
            codedWidth: data.width || 640,
            codedHeight: data.height || 480,
          };
          if (data.codec_description) config.description = base64ToArrayBuffer(data.codec_description);
          target.decoder.configure(config);
        }
        if (target.decoder.state !== 'configured') return;
        const chunk = new EncodedVideoChunk({
          type: data.keyframe ? 'key' : 'delta',
          timestamp: Date.now() * 1000,
          data: buf,
        });
        target.decoder.decode(chunk);
      } catch (e) {
        // 解码错误，忽略
      }
      return;
    }

    // 原有 1v1 通话路径：解码器错误后重建（等待关键帧），
    // 未就绪时丢弃 delta 帧避免损坏新解码器
    if (MediaState.videoDecoder && MediaState.videoDecoder.state === 'closed') {
      try { MediaState.videoDecoder.close(); } catch (_) {}
      MediaState.videoDecoder = null;
    }
    if (!MediaState.videoDecoder || MediaState.videoDecoder.state !== 'configured') {
      if (!data.keyframe) return;
      try {
        const codec = pickVideoCodec(data.width || 640, data.height || 480, data.fps || 30);
        MediaState.videoDecoder = new VideoDecoder({
          output: (frame) => renderRemoteVideoFrame(frame),
          error: (e) => console.error('[MEDIA] VideoDecoder error:', e),
        });
        const config = {
          codec,
          codedWidth: data.width || 640,
          codedHeight: data.height || 480,
        };
        if (data.codec_description) config.description = base64ToArrayBuffer(data.codec_description);
        MediaState.videoDecoder.configure(config);
      } catch (e) { return; }
    }
    try {
      const chunk = new EncodedVideoChunk({
        type: data.keyframe ? 'key' : 'delta',
        timestamp: Date.now() * 1000,
        data: buf,
      });
      MediaState.videoDecoder.decode(chunk);
    } catch (e) {
      // 解码错误，忽略
    }
  }

  // ---- 频道内共享画面浮窗（屏幕共享接收渲染） ----

  function shareUserDisplayName(senderId) {
    const appState = global.NevoApp && global.NevoApp.state;
    const users = (appState && appState.channelUsers) || [];
    const u = users.find(item => Number(item.id) === senderId);
    return (u && u.username) || ('#' + senderId);
  }

  // 共享渲染容器：null=右下角浮窗（#share-overlay）；非 null=共享大厅网格
  function setShareLobbyGrid(grid) {
    MediaState.shareLobbyGrid = grid || null;
    const overlay = document.getElementById('share-overlay');
    for (const [, target] of MediaState.shareTargets) {
      if (!target.tile) continue;
      if (target.tile.parentNode) target.tile.parentNode.removeChild(target.tile);
      if (grid) {
        grid.appendChild(target.tile);
        // 大厅内 tile 显示为完整格子
        target.tile.style.display = 'block';
      } else if (overlay) {
        overlay.appendChild(target.tile);
      }
    }
  }

  // 音频共享者活跃状态：user_id -> 最近收到帧的时间戳（供共享大厅展示）
  function noteAudioShareActivity(senderId) {
    MediaState.audioShareUsers.set(senderId, Date.now());
    if (global.NevoApp && typeof global.NevoApp.onAudioShareActivity === 'function') {
      global.NevoApp.onAudioShareActivity(senderId);
    }
  }

  function startShareStaleCheck() {
    if (MediaState._shareStaleTimer) return;
    // 长时间无帧（发送方暂停/网络中断）隐藏浮窗，避免黑屏残留。
    // 10s 宽限：容忍稀疏帧流（发送端关键帧/帧率较低时也不闪烁消失；
    // 新帧到达后 renderShareFrame 会自动恢复显示）
    MediaState._shareStaleTimer = setInterval(() => {
      const now = Date.now();
      for (const [uid, target] of MediaState.shareTargets) {
        if (target.tile && target.tile.style.display !== 'none' && now - (target.lastFrameTime || 0) > 10000) {
          target.tile.style.display = 'none';
          console.warn('[MEDIA][SHARE] tile hidden (no frame >10s) sender=' + uid +
            ' lastFrameMsAgo=' + (now - (target.lastFrameTime || 0)));
        }
      }
    }, 1000);
  }

  function stopShareStaleCheck() {
    if (MediaState._shareStaleTimer) { clearInterval(MediaState._shareStaleTimer); MediaState._shareStaleTimer = null; }
  }

  // 惰性创建共享者 tile（默认右下角浮窗；共享大厅打开时渲染进大厅网格）
  function ensureShareTarget(senderId) {
    const container = MediaState.shareLobbyGrid || document.getElementById('share-overlay');
    if (!container) return null;
    let target = MediaState.shareTargets.get(senderId);
    if (target) return target;
    const tile = document.createElement('div');
    tile.className = 'share-tile';
    tile.dataset.userId = senderId;
    const head = document.createElement('div');
    head.className = 'share-tile-head';
    const name = document.createElement('span');
    name.className = 'share-tile-name';
    name.textContent = shareUserDisplayName(senderId) + ' ' + (global.NevoI18n ? global.NevoI18n.t('正在共享屏幕') : '正在共享屏幕');
    const close = document.createElement('span');
    close.className = 'share-tile-close';
    close.textContent = '×';
    close.title = (global.NevoI18n ? global.NevoI18n.t('关闭') : '关闭');
    close.addEventListener('click', () => removeShareTarget(senderId));
    head.appendChild(name);
    head.appendChild(close);
    const canvas = document.createElement('canvas');
    tile.appendChild(head);
    tile.appendChild(canvas);
    container.appendChild(tile);
    target = { senderId, tile, canvas, ctx: canvas.getContext('2d', { alpha: false }), decoder: null, w: 0, h: 0, lastFrameTime: 0 };
    MediaState.shareTargets.set(senderId, target);
    startShareStaleCheck();
    return target;
  }

  function renderShareFrame(frame, target) {
    if (!target || !target.canvas || !target.ctx) { frame.close(); return; }
    if (target.tile.style.display === 'none') target.tile.style.display = 'block';
    if (target.w !== frame.codedWidth || target.h !== frame.codedHeight) {
      target.canvas.width = frame.codedWidth;
      target.canvas.height = frame.codedHeight;
      target.w = frame.codedWidth;
      target.h = frame.codedHeight;
    }
    target.ctx.drawImage(frame, 0, 0);
    if (target._renderedOnce !== true) {
      target._renderedOnce = true;
      console.log('[MEDIA][SHARE] first share frame rendered sender=' + target.senderId +
        ' ' + frame.codedWidth + 'x' + frame.codedHeight);
    }
    frame.close();
  }

  function handleShareScreenFrame(data, buf) {
    const senderId = Number(data.sender_id) || 0;
    if (!senderId) return;
    // 稀疏诊断：关键帧必记，其他每 25 帧记一条（导出日志可见完整收发链路）
    MediaState._shareDiag = (MediaState._shareDiag || 0) + 1;
    if (data.keyframe || MediaState._shareDiag % 25 === 1) {
      console.log('[MEDIA][SHARE] rx sender=' + senderId + ' key=' + data.keyframe +
        ' bytes=' + buf.byteLength + ' ' + (data.width || 0) + 'x' + (data.height || 0) +
        '@' + (data.fps || 0));
    }
    const target = ensureShareTarget(senderId);
    if (!target) return;
    // 帧到达即视为活跃：等待关键帧/解码失败期间浮窗不因 stale 隐藏
    //（此前 lastFrameTime 只在 decode 后更新，首帧 delta 或解码异常时
    // 浮窗 2.5s 被隐藏 → "黑屏几秒消失"）
    target.lastFrameTime = Date.now();
    // 发送端分辨率变化（如窗口 resize）：关闭解码器等下一个关键帧重建，
    // 否则用旧尺寸解码器解不同尺寸的帧必然失败（黑屏）
    if (target.decoder && (target._cw !== data.width || target._ch !== data.height)) {
      try { target.decoder.close(); } catch (_) {}
      target.decoder = null;
      console.warn('[MEDIA][SHARE] size changed ' + (target._cw || 0) + 'x' + (target._ch || 0) +
        ' -> ' + (data.width || 0) + 'x' + (data.height || 0) + ', waiting keyframe sender=' + senderId);
    }
    // 解码器错误后（closed）丢弃并等待下一个关键帧重建：
    // 解码失败会使解码器进入 closed 状态，之后所有帧（含关键帧）都无法恢复
    if (target.decoder && target.decoder.state === 'closed') {
      try { target.decoder.close(); } catch (_) {}
      target.decoder = null;
      console.warn('[MEDIA][SHARE] decoder was closed, waiting keyframe sender=' + senderId);
    }
    // 首次解码必须从关键帧开始：首帧为 delta 时没有参考帧，解码必然失败
    // 并损坏解码器（中途加入共享 / 首个关键帧丢失的场景）
    if (!target.decoder && !data.keyframe) {
      return;
    }
    // 惰性创建解码器：按发送方分辨率/帧率推断 codec（与发送端同一规则）
    if (!target.decoder) {
      target._cw = data.width || 640;
      target._ch = data.height || 480;
      const codec = pickVideoCodec(data.width || 640, data.height || 480, data.fps || 15);
      try {
        const decoderConfig = {
          codec,
          codedWidth: data.width || 640,
          codedHeight: data.height || 480,
        };
        if (data.codec_description) {
          decoderConfig.description = base64ToArrayBuffer(data.codec_description);
        }
        target.decoder = new VideoDecoder({
          output: (frame) => renderShareFrame(frame, target),
          error: (e) => {
            console.error('[MEDIA] Share VideoDecoder error:', e);
            // 诊断：把解码错误显示在浮窗标题，便于定位"黑屏"原因
            try {
              const nameEl = target.tile.querySelector('.share-tile-name');
              if (nameEl) {
                nameEl.textContent = shareUserDisplayName(senderId) +
                  ' (解码错误: ' + (e && e.message ? e.message : String(e)) + ')';
              }
            } catch (_) {}
          },
        });
        target.decoder.configure(decoderConfig);
        console.log('[MEDIA][SHARE] decoder configured sender=' + senderId +
          ' codec=' + decoderConfig.codec + ' size=' + decoderConfig.codedWidth + 'x' + decoderConfig.codedHeight +
          ' description=' + (decoderConfig.description ? decoderConfig.description.byteLength : 0));
      } catch (e) { return; }
    }
    if (!target.decoder || target.decoder.state !== 'configured') return;
    try {
      target.decoder.decode(new EncodedVideoChunk({
        type: data.keyframe ? 'key' : 'delta',
        timestamp: Date.now() * 1000,
        data: buf,
      }));
      target.lastFrameTime = Date.now();
    } catch (e) {
      // 解码错误，忽略
    }
  }

  // 移除某个共享者的浮窗（发送方停止共享 / 用户手动关闭）
  function removeShareTarget(senderId) {
    const target = MediaState.shareTargets.get(senderId);
    if (!target) return;
    if (target.decoder) { try { target.decoder.close(); } catch (_) {} }
    if (target.tile && target.tile.parentNode) target.tile.parentNode.removeChild(target.tile);
    MediaState.shareTargets.delete(senderId);
    if (MediaState.shareTargets.size === 0) stopShareStaleCheck();
  }

  function clearShareTargets() {
    for (const [, target] of MediaState.shareTargets) {
      if (target.decoder) { try { target.decoder.close(); } catch (_) {} }
      if (target.tile && target.tile.parentNode) target.tile.parentNode.removeChild(target.tile);
    }
    MediaState.shareTargets.clear();
    stopShareStaleCheck();
  }

  // ---- 接收应用音频共享（解码播放） ----

  function handleAudioShareFrame(data) {
    if (!data || !data.data || typeof AudioDecoder === 'undefined') return;
    // 记录共享者活跃状态（共享大厅展示用）
    if (data.sender_id) noteAudioShareActivity(Number(data.sender_id));
    const buf = base64ToArrayBuffer(data.data);
    // 空载荷直接跳过，避免解码器进入错误/关闭状态
    if (!buf.byteLength) return;
    try {
      // 远端播放上下文惰性创建（未开语音时也能播放共享音频）
      if (!MediaState.remoteAudioContext) {
        MediaState.remoteAudioContext = new (window.AudioContext || window.webkitAudioContext)({ sampleRate: 48000 });
        MediaState.remoteMasterGain = MediaState.remoteAudioContext.createGain();
        MediaState.remoteMasterGain.gain.value = 1.0;
        MediaState.remoteMasterGain.connect(MediaState.remoteAudioContext.destination);
      }
      if (!MediaState.audioShareDecoder) {
        MediaState.audioShareDecoder = new AudioDecoder({
          output: (frame) => playAudioShareFrame(frame),
          error: (e) => console.error('[MEDIA] AudioShare decoder error:', e),
        });
        // 共享音频为立体声（应用音频 loopback 通常为 2 声道）
        MediaState.audioShareDecoder.configure({
          codec: 'opus',
          sampleRate: 48000,
          numberOfChannels: 2,
        });
      }
      if (MediaState.audioShareDecoder.state !== 'configured') return;
      MediaState.audioShareDecoder.decode(new EncodedAudioChunk({
        type: 'key',
        timestamp: Date.now() * 1000,
        data: buf,
      }));
    } catch (e) {
      // 解码错误，忽略
    }
  }

  // 共享音频播放队列（与语音播放队列独立，避免互相挤占排程时间槽）
  function playAudioShareFrame(frame) {
    if (!MediaState.remoteAudioContext) { frame.close(); return; }
    try {
      const ctx = MediaState.remoteAudioContext;
      const buf = ctx.createBuffer(frame.numberOfChannels, frame.numberOfFrames, frame.sampleRate);
      for (let ch = 0; ch < frame.numberOfChannels; ch++) {
        const chData = new Float32Array(frame.numberOfFrames);
        frame.copyTo(chData, { planeIndex: ch });
        buf.copyToChannel(chData, ch);
      }
      frame.close();
      if (MediaState.audioShareQueue.length >= REMOTE_QUEUE_MAX) MediaState.audioShareQueue.shift();
      MediaState.audioShareQueue.push(buf);
      if (!MediaState.audioSharePlaying && MediaState.audioShareQueue.length >= REMOTE_PREFILL) {
        MediaState.audioSharePlaying = true;
        drainAudioShare();
      }
    } catch (e) {
      frame.close();
    }
  }

  function drainAudioShare() {
    const buf = MediaState.audioShareQueue.shift();
    if (!buf || !MediaState.remoteAudioContext) {
      MediaState.audioSharePlaying = false;
      return;
    }
    const ctx = MediaState.remoteAudioContext;
    try {
      const src = ctx.createBufferSource();
      src.buffer = buf;
      src.connect(MediaState.remoteMasterGain || ctx.destination);
      const now = ctx.currentTime;
      if (MediaState._audioShareNextPlayTime < now + 0.003) {
        MediaState._audioShareNextPlayTime = now + 0.003;
      }
      src.start(MediaState._audioShareNextPlayTime);
      MediaState._audioShareNextPlayTime += buf.duration;
      const delayMs = Math.max(2, (MediaState._audioShareNextPlayTime - ctx.currentTime) * 1000 - 5);
      MediaState._audioShareDrainTimer = setTimeout(drainAudioShare, delayMs);
    } catch (e) {
      MediaState._audioShareDrainTimer = setTimeout(
        drainAudioShare, Math.max(10, (buf.duration || 0.02) * 1000));
    }
  }

  // ============================================================
  // 屏幕共享
  // ============================================================

  // 读取屏幕共享可调设置（分辨率/帧率/码率/声音），供 startScreenShare 使用
  function getShareSettings() {
    const app = global.NevoApp;
    const g = (k, fb) => (app && app.getSetting ? app.getSetting(k, fb) : fb);
    const res = String(g('screen_share_resolution', 'native'));
    let w = 0, h = 0;
    if (res && res !== 'native') {
      const parts = res.split('x').map(Number);
      w = parts[0] || 0; h = parts[1] || 0;
    }
    return {
      resolution: res,
      width: w,          // 0 = 跟随源（不缩放）
      height: h,
      fps: parseInt(g('screen_share_fps', 15), 10) || 15,
      bitrate: parseInt(g('screen_share_bitrate', 2000000), 10) || 2000000,
      audio: g('screen_share_audio', true) !== false,
    };
  }

  // H.264 (YUV420) 要求宽高为偶数：Chromium 的 VideoEncoder.configure
  // 对奇数尺寸（如 1180x730）会失败，编码器 state 保持非 configured
  // → 帧循环全部跳过 → 一帧都发不出去（"发送端看不到画面"的根因）
  function alignEven(n) {
    const v = Math.round(Number(n) || 0);
    return Math.max(2, v % 2 === 0 ? v : v - 1);
  }

  async function startScreenShare() {
    if (MediaState.screenActive) return;
    const shareCfg = getShareSettings();
    try {
      // 可调设置：分辨率（ideal 约束）+ 帧率 + 声音开关
      const videoConstraints = { frameRate: { ideal: shareCfg.fps } };
      if (shareCfg.width && shareCfg.height) {
        videoConstraints.width = { ideal: shareCfg.width };
        videoConstraints.height = { ideal: shareCfg.height };
      }
      MediaState.screenStream = await navigator.mediaDevices.getDisplayMedia({
        video: videoConstraints,
        audio: shareCfg.audio, // 声音设置为关时不再请求共享音频
      });

      // 先置 active 再启动帧读取循环：readLoop 首次 while 检查依赖该标志，
      // 若在循环启动后才置位，循环立即退出导致一帧都不发送
      MediaState.screenActive = true;

      // 编码尺寸：固定分辨率按设置；跟随源用实际轨道尺寸（均偶数对齐）
      const sTrack = MediaState.screenStream.getVideoTracks()[0];
      const sSettings = sTrack ? sTrack.getSettings() : {};
      let encW = alignEven(shareCfg.width || sSettings.width || 1920);
      let encH = alignEven(shareCfg.height || sSettings.height || 1080);
      const encFps = shareCfg.fps;
      const encBitrate = shareCfg.bitrate;
      let sourceFps = Math.round(sSettings.frameRate) || 30;
      const frameStep = Math.max(1, Math.round(sourceFps / encFps));
      // 固定分辨率时用离屏 canvas 缩放各帧
      let shareCanvas = null;
      let shareCtx = null;

      if (typeof VideoEncoder !== 'undefined') {
        MediaState.screenEncoder = new VideoEncoder({
          output: (chunk, metadata) => {
            const buf = new ArrayBuffer(chunk.byteLength);
            chunk.copyTo(buf);
            // 关键帧输出监控：部分编码器（硬件/高码率）会忽略 keyFrame 请求
            // 导致输出全是 delta，接收端等不到关键帧一直黑屏 —— 记录最近
            // 一次 key 输出时间，超时由保活定时器强制重建编码器
            if (chunk.type === 'key') MediaState._screenLastKeyTs = Date.now();
            const extra = {
              width: encW,
              height: encH,
              fps: encFps,
              keyframe: chunk.type === 'key',
              stream: 'screen',
            };
            const desc = metadata && metadata.decoderConfig && metadata.decoderConfig.description;
            if (desc && chunk.type === 'key') extra.codec_description = arrayBufferToBase64(desc);
            sendMediaFrame('video', buf, extra);
          },
          error: (e) => console.error('[MEDIA] Screen encoder error:', e),
        });
        MediaState.screenEncoder.configure({
          codec: pickVideoCodec(encW, encH, encFps),
          width: encW,
          height: encH,
          bitrate: encBitrate,
          framerate: encFps,
        });

        const videoTrack = MediaState.screenStream.getVideoTracks()[0];
        if (typeof MediaStreamTrackProcessor !== 'undefined') {
          const processor = new MediaStreamTrackProcessor({ track: videoTrack });
          const reader = processor.readable.getReader();
          let readCount = 0;
          const readLoop = async () => {
            while (MediaState.screenActive) {
              const { done, value: frame } = await reader.read();
              if (done) break;
              readCount++;
              let toEncode = null;
              try {
                // 帧率节流：按 源帧率/目标帧率 间隔编码（跟随后达标到编码器 framerate）
                if (readCount % frameStep !== 0) { frame.close(); continue; }
                if (!MediaState.screenEncoder || MediaState.screenEncoder.state !== 'configured') {
                  frame.close(); continue;
                }
                // 分辨率缩放：固定分辨率时把源帧缩放到编码尺寸（canvas 方式）
                if (shareCfg.width && shareCfg.height && frame.codedWidth) {
                  if (!shareCanvas) {
                    shareCanvas = document.createElement('canvas');
                    shareCanvas.width = encW; shareCanvas.height = encH;
                    shareCtx = shareCanvas.getContext('2d', { alpha: false });
                  }
                  shareCtx.drawImage(frame, 0, 0, encW, encH);
                  toEncode = new VideoFrame(shareCanvas, { timestamp: frame.timestamp });
                  frame.close();
                } else {
                  // 跟随源模式：窗口尺寸变化时重建编码器配置（偶数对齐，
                  // 否则奇数尺寸 configure 失败导致零帧）；重建后强制关键帧
                  if (frame.codedWidth && (frame.codedWidth !== encW || frame.codedHeight !== encH)) {
                    encW = alignEven(frame.codedWidth); encH = alignEven(frame.codedHeight);
                    if (shareCanvas) { shareCanvas.width = encW; shareCanvas.height = encH; }
                    MediaState.screenEncoder.configure({
                      codec: pickVideoCodec(encW, encH, encFps),
                      width: encW,
                      height: encH,
                      bitrate: encBitrate,
                      framerate: encFps,
                    });
                    MediaState._screenFrameCount = 0; // 重建后下一帧为关键帧
                  }
                  // 保存最后画面到 canvas：屏幕静止时 Chromium 桌面捕获不产
                  // 新帧，中途加入的接收端等不到关键帧会一直黑屏 —— 关键帧
                  // 保活定时器用此 canvas 定时重发关键帧
                  if (!shareCanvas) {
                    shareCanvas = document.createElement('canvas');
                    shareCanvas.width = encW; shareCanvas.height = encH;
                    shareCtx = shareCanvas.getContext('2d', { alpha: false });
                  }
                  if (shareCanvas.width !== encW || shareCanvas.height !== encH) {
                    shareCanvas.width = encW; shareCanvas.height = encH;
                  }
                  shareCtx.drawImage(frame, 0, 0, encW, encH);
                  toEncode = frame;
                }
                // 关键帧间隔 15 帧：更快出画面/恢复（@15fps=1s，@30fps=0.5s）
                const keyFrame = (MediaState._screenFrameCount || 0) % 15 === 0;
                MediaState.screenEncoder.encode(toEncode, { keyFrame });
                MediaState._screenFrameCount = (MediaState._screenFrameCount || 0) + 1;
                // 发送端稀疏诊断：发送帧计数 / 编码尺寸 / 编码器状态
                MediaState._screenSendDiag = (MediaState._screenSendDiag || 0) + 1;
                if (keyFrame || MediaState._screenSendDiag % 25 === 1) {
                  console.log('[MEDIA][SHARE] tx sender=self tx=' + MediaState._screenSendDiag +
                    ' enc=' + encW + 'x' + encH + '@' + encFps +
                    ' bit=' + encBitrate + ' encState=' + MediaState.screenEncoder.state +
                    ' srcFps=' + sourceFps + ' step=' + frameStep);
                }
              } catch (e) {
                // 编码/重建失败：打印具体错误（此前静默吞掉导致"发送端零输出
                // 且无日志"无法定位）
                console.error('[MEDIA][SHARE] encode/configure error:', e && e.name ? e.name : e, e && e.message ? e.message : '');
              } finally {
                // encode() 会拷贝帧数据，调用后帧即可释放（native 路径此前
                // 未 close 导致逐帧泄漏）
                try { frame.close(); } catch (_) {}
                if (toEncode && toEncode !== frame) { try { toEncode.close(); } catch (_) {} }
              }
            }
          };
          readLoop();
        }
      }

      // 用户点击浏览器原生"停止共享"按钮时
      const shareVideoTrack = MediaState.screenStream.getVideoTracks()[0];
      if (shareVideoTrack) {
        shareVideoTrack.addEventListener('ended', () => {
          stopScreenShare();
        });
      }
      // 声音设置开启且源选择器返回了音频轨道：编码并发送应用音频
      if (shareCfg.audio && MediaState.screenStream.getAudioTracks().length > 0) {
        MediaState._screenShareAudio = true;
        await startAudioShareStream(MediaState.screenStream);
      }

      // 本地预览：发起端实时看到自己共享的画面（video 元素播放共享流，
      // 静音播放避免回声；复用接收端浮窗样式显示在右下角）。
      // 支持：最小化（缩小为小窗）/ 关闭（隐藏预览但共享继续，可用恢复条展开）
      try {
        const prev = document.createElement('video');
        prev.muted = true;
        prev.autoplay = true;
        prev.playsInline = true;
        prev.srcObject = MediaState.screenStream;
        prev.play().catch(() => {});
        MediaState._localPreviewVideo = prev;
        const overlay = document.getElementById('share-overlay');
        if (overlay) {
          const tile = document.createElement('div');
          tile.className = 'share-tile local-share-tile';
          tile.id = 'local-share-preview';
          const head = document.createElement('div');
          head.className = 'share-tile-head';
          const name = document.createElement('span');
          name.className = 'share-tile-name';
          name.textContent = (global.NevoI18n ? global.NevoI18n.t('我') : '我') + ' ' +
            (global.NevoI18n ? global.NevoI18n.t('正在共享屏幕') : '正在共享屏幕');
          head.appendChild(name);
          // 预览控制：最小化 / 关闭
          const controls = document.createElement('span');
          controls.className = 'share-tile-controls';
          const btnMin = document.createElement('span');
          btnMin.className = 'share-tile-ctl';
          btnMin.textContent = '–';
          btnMin.title = (global.NevoI18n ? global.NevoI18n.t('最小化') : '最小化');
          const btnClose = document.createElement('span');
          btnClose.className = 'share-tile-ctl danger';
          btnClose.textContent = '×';
          btnClose.title = (global.NevoI18n ? global.NevoI18n.t('关闭预览') : '关闭预览');
          controls.appendChild(btnMin);
          controls.appendChild(btnClose);
          head.appendChild(controls);
          tile.appendChild(head);
          tile.appendChild(prev);
          overlay.appendChild(tile);
          MediaState._localPreviewTile = tile;

          // 最小化：缩小为小窗（视频隐藏），点击标题区域展开
          btnMin.addEventListener('click', () => {
            tile.classList.add('minimized');
          });
          head.addEventListener('click', () => {
            if (tile.classList.contains('minimized')) tile.classList.remove('minimized');
          });
          // 关闭：隐藏预览（共享继续），右下角显示"恢复预览"小按钮
          btnClose.addEventListener('click', () => {
            tile.style.display = 'none';
            if (!MediaState._localPreviewRestore) {
              const r = document.createElement('div');
              r.className = 'local-preview-restore';
              r.id = 'local-preview-restore';
              r.textContent = (global.NevoI18n ? global.NevoI18n.t('恢复预览') : '恢复预览');
              r.addEventListener('click', () => {
                tile.style.display = '';
                r.remove();
                MediaState._localPreviewRestore = null;
              });
              overlay.appendChild(r);
              MediaState._localPreviewRestore = r;
            }
          });
        }
      } catch (e) {
        console.error('[MEDIA] Local preview failed:', e);
      }

      // 关键帧保活：屏幕静止时 Chromium 桌面捕获不产新帧，发送端无帧可发，
      // 中途加入的接收端会因等不到关键帧而一直黑屏 —— 定时用最后画面
      // 重发一帧关键帧，保证接收端 3 秒内出画面
      if (MediaState._screenKeyKeepalive) clearInterval(MediaState._screenKeyKeepalive);
      MediaState._screenKeyKeepalive = setInterval(() => {
        if (!MediaState.screenActive) return;
        if (MediaState.screenEncoder && MediaState.screenEncoder.state === 'configured' &&
            shareCanvas && shareCanvas.width > 0) {
          // 关键帧输出监控：编码器忽略 keyFrame 请求（硬件编码器/高码率
          // 场景）时输出全为 delta，接收端等不到关键帧一直黑屏 ——
          // 超过 5s 无 key 输出则强制重建编码器（重置后首帧必为 key）
          const lastKey = MediaState._screenLastKeyTs || 0;
          if (lastKey && Date.now() - lastKey > 5000) {
            console.warn('[MEDIA][SHARE] no key output >5s, reconfiguring encoder (was ' +
              encW + 'x' + encH + '@' + encFps + ' bit=' + encBitrate + ')');
            try {
              MediaState.screenEncoder.configure({
                codec: pickVideoCodec(encW, encH, encFps),
                width: encW,
                height: encH,
                bitrate: encBitrate,
                framerate: encFps,
              });
              MediaState._screenFrameCount = 0; // 重建后首帧为关键帧
              MediaState._screenLastKeyTs = Date.now();
            } catch (e) {
              console.error('[MEDIA][SHARE] encoder reconfigure failed:', e && e.message ? e.message : e);
            }
          }
          try {
            const vf = new VideoFrame(shareCanvas, { timestamp: performance.now() * 1000 });
            MediaState.screenEncoder.encode(vf, { keyFrame: true });
            vf.close();
            MediaState._screenFrameCount = (MediaState._screenFrameCount || 0) + 1;
            console.log('[MEDIA][SHARE] keyframe keepalive sent (idle screen)');
          } catch (e) {
            console.error('[MEDIA][SHARE] keyframe keepalive error:', e && e.message ? e.message : e);
          }
        }
      }, 3000);

      console.log('[MEDIA] Screen share started');
    } catch (e) {
      // 失败时重置标志，避免"再次点击无法启动"
      MediaState.screenActive = false;
      console.error('[MEDIA] Failed to start screen share:', e);
      throw e;
    }
  }

  function stopScreenShare() {
    MediaState.screenActive = false;
    MediaState._screenFrameCount = 0;
    // 停止关键帧保活定时器
    if (MediaState._screenKeyKeepalive) {
      clearInterval(MediaState._screenKeyKeepalive);
      MediaState._screenKeyKeepalive = null;
    }
    // 移除本地预览（发起端自看画面）
    if (MediaState._localPreviewRestore) {
      try { MediaState._localPreviewRestore.remove(); } catch (_) {}
      MediaState._localPreviewRestore = null;
    }
    if (MediaState._localPreviewTile) {
      try { MediaState._localPreviewTile.remove(); } catch (_) {}
      MediaState._localPreviewTile = null;
    }
    if (MediaState._localPreviewVideo) {
      try { MediaState._localPreviewVideo.srcObject = null; } catch (_) {}
      MediaState._localPreviewVideo = null;
    }
    // 若屏幕共享同时携带了应用音频（原生流音频 / gateway 回退捕获），一并停止
    if (MediaState._screenShareAudio || MediaState.audioShareActive) {
      MediaState._screenShareAudio = false;
      stopAudioShare();
    }
    if (MediaState.screenEncoder) {
      try { MediaState.screenEncoder.flush(); MediaState.screenEncoder.close(); } catch (_) {}
      MediaState.screenEncoder = null;
    }
    if (MediaState.screenStream) {
      MediaState.screenStream.getTracks().forEach(t => t.stop());
      MediaState.screenStream = null;
    }
    console.log('[MEDIA] Screen share stopped');
  }

  // ============================================================
  // 应用音频共享（独立于屏幕共享，仅共享应用/系统音频）
  // ============================================================

  async function startAudioShare() {
    if (MediaState.audioShareActive) return;
    try {
      // 优先浏览器原生：Electron 的 loopback / Chrome 标签页音频
      const stream = await navigator.mediaDevices.getDisplayMedia({
        video: false,
        audio: true,
      });
      await startAudioShareStream(stream);
      MediaState.audioShareMode = 'media';
      MediaState.audioShareActive = true;
      console.log('[MEDIA] Audio share started (media stream)');
    } catch (e) {
      // Chromium 的 display-capture loopback 在部分设备/驱动上初始化失败
      // （NotReadableError: Could not start audio source）→ 回退网关 WASAPI 捕获
      if (e && /notreadable|could not start audio/i.test(e.message || e.name)) {
        await startGatewayLoopbackShare();
        MediaState.audioShareMode = 'gateway';
        MediaState.audioShareActive = true;
        console.log('[MEDIA] Audio share started (gateway loopback)');
      } else {
        throw e;
      }
    }
  }

  // ---- 共享音频编码器（2ch Opus 48kHz / 128kbps，media 流与 gateway 捕获共用）----

  function createAudioShareEncoder() {
    if (MediaState.audioShareEncoder) return;
    MediaState.audioShareEncoder = new AudioEncoder({
      output: (chunk) => {
        if (!MediaState.audioShareActive && !MediaState._screenShareAudio) return;
        const buf = new ArrayBuffer(chunk.byteLength);
        chunk.copyTo(buf);
        sendMediaFrame('video', buf, {
          width: 0, height: 0, fps: 0,
          keyframe: true,
          stream: 'audio',
        });
      },
      error: (e) => console.error('[MEDIA] AudioShare encoder error:', e),
    });
    MediaState.audioShareEncoder.configure({
      codec: 'opus',
      sampleRate: 48000,
      numberOfChannels: 2,
      bitrate: 128000,
    });
  }

  // ---- 网关 WASAPI loopback 捕获（Chromium loopback 不可用时的回退路径）----
  // 网关进程用 soundcard 捕获默认输出设备音频，PCM 帧经 WS 推来，浏览器编码发送

  async function startGatewayLoopbackShare() {
    const app = global.NevoApp;
    if (!app || !app.state || !app.state.ws || app.state.ws.readyState !== WebSocket.OPEN) {
      throw new Error('WebSocket not connected');
    }
    createAudioShareEncoder();
    // 请求网关启动捕获
    const resp = await new Promise((resolve) => {
      const id = app.state.nextReqId++;
      app.state.pendingCallbacks.set(id, resolve);
      app.state.ws.send(JSON.stringify({ action: 'loopback_audio_start', params: {}, id }));
      setTimeout(() => {
        if (app.state.pendingCallbacks.has(id)) {
          app.state.pendingCallbacks.delete(id);
          resolve({ ok: false, error: 'timeout' });
        }
      }, 5000);
    });
    if (!resp || !resp.ok) {
      // 编码器已创建但捕获未启动，回滚
      if (MediaState.audioShareEncoder) {
        try { MediaState.audioShareEncoder.flush(); MediaState.audioShareEncoder.close(); } catch (_) {}
        MediaState.audioShareEncoder = null;
      }
      throw new Error((resp && resp.error) || 'System audio capture failed');
    }
  }

  function handleLoopbackAudio(data) {
    if (MediaState.audioShareMode !== 'gateway') return;
    if (!MediaState.audioShareEncoder || MediaState.audioShareEncoder.state !== 'configured') return;
    try {
      const buf = base64ToArrayBuffer(data.data);
      if (!buf.byteLength) return;
      const ch = data.channels || 2;
      const frames = Math.floor(buf.byteLength / 4 / ch);
      const chunk = new AudioData({
        format: 'f32',               // interleaved float32
        sampleRate: data.sample_rate || 48000,
        numberOfFrames: frames,
        numberOfChannels: ch,
        timestamp: (MediaState._loopbackTs = (MediaState._loopbackTs || 0) + 40000), // 40ms/帧
        data: buf,
      });
      MediaState.audioShareEncoder.encode(chunk);
      chunk.close();
    } catch (e) {
      // 单帧编码错误忽略
    }
  }

  // 启动共享音频编码链：2ch Opus 48kHz / 128kbps → video UDP 通道（stream=audio）
  async function startAudioShareStream(stream) {
    try {
      const ctx = new (window.AudioContext || window.webkitAudioContext)({ sampleRate: 48000 });
      const source = ctx.createMediaStreamSource(stream);

      createAudioShareEncoder();

      // 2ch AudioWorklet：累积 1920 样本（20ms @ 48kHz 立体声）再投递，
      // 与语音路径相同原因（保证 20ms 帧、降低主线程消息频率）
      const workletSrc = `
        class NevoShareProcessor extends AudioWorkletProcessor {
          constructor() {
            super();
            this._pending = [new Float32Array(0), new Float32Array(0)];
          }
          process(inputs) {
            const input = inputs[0];
            if (input && input.length) {
              // 支持 mono（1 通道）与 stereo（2 通道）源：
              // 共享音频统一按立体声编码，mono 源复制为双通道
              const ch0 = input[0];
              const ch1 = input.length >= 2 ? input[1] : input[0];
              if (ch0 && ch0.length && ch1 && ch1.length) {
                const merged0 = new Float32Array(this._pending[0].length + ch0.length);
                merged0.set(this._pending[0]);
                merged0.set(ch0, this._pending[0].length);
                this._pending[0] = merged0;
                const merged1 = new Float32Array(this._pending[1].length + ch1.length);
                merged1.set(this._pending[1]);
                merged1.set(ch1, this._pending[1].length);
                this._pending[1] = merged1;
                if (this._pending[0].length >= 1920 && this._pending[1].length >= 1920) {
                  const out0 = this._pending[0].slice(0, 1920);
                  const out1 = this._pending[1].slice(0, 1920);
                  this._pending[0] = this._pending[0].slice(1920);
                  this._pending[1] = this._pending[1].slice(1920);
                  this.port.postMessage({ ch0: out0, ch1: out1 }, [out0.buffer, out1.buffer]);
                }
              }
            }
            return true;
          }
        }
        registerProcessor('nevo-share-processor', NevoShareProcessor);
      `;
      const blobUrl = URL.createObjectURL(new Blob([workletSrc], { type: 'application/javascript' }));
      await ctx.audioWorklet.addModule(blobUrl);
      URL.revokeObjectURL(blobUrl);
      const workletNode = new AudioWorkletNode(ctx, 'nevo-share-processor');
      workletNode.port.onmessage = (ev) => {
        if (!MediaState.audioShareEncoder || MediaState.audioShareEncoder.state !== 'configured') return;
        const { ch0, ch1 } = ev.data;
        const planar = new Float32Array(ch0.length + ch1.length);
        planar.set(ch0, 0);
        planar.set(ch1, ch0.length);
        const frame = new AudioData({
          format: 'f32-planar',
          sampleRate: 48000,
          numberOfFrames: ch0.length,
          numberOfChannels: 2,
          timestamp: ctx.currentTime * 1e6,
          data: planar,
        });
        try { MediaState.audioShareEncoder.encode(frame); } catch (err) { /* 编码器可能处于错误状态 */ }
        frame.close();
      };
      source.connect(workletNode);
      // 不连接 destination：避免本地回放自己共享的音频造成回声

      MediaState.audioShareCtx = ctx;
      MediaState.audioShareWorkletNode = workletNode;
      MediaState.audioShareStream = stream;
    } catch (e) {
      console.error('[MEDIA] Failed to start audio share stream:', e);
      throw e;
    }
  }

  function stopAudioShare() {
    MediaState.audioShareActive = false;
    MediaState._audioShareFrameCount = 0;
    // 网关 WASAPI 捕获模式：通知网关停止捕获线程
    if (MediaState.audioShareMode === 'gateway') {
      const ws = global.NevoApp && global.NevoApp.state && global.NevoApp.state.ws;
      if (ws && ws.readyState === WebSocket.OPEN) {
        ws.send(JSON.stringify({ action: 'loopback_audio_stop', params: {}, id: 0 }));
      }
    }
    MediaState.audioShareMode = 'media';
    if (MediaState.audioShareEncoder) {
      try { MediaState.audioShareEncoder.flush(); MediaState.audioShareEncoder.close(); } catch (_) {}
      MediaState.audioShareEncoder = null;
    }
    if (MediaState.audioShareWorkletNode) {
      try { MediaState.audioShareWorkletNode.disconnect(); } catch (_) {}
      MediaState.audioShareWorkletNode = null;
    }
    if (MediaState.audioShareCtx) {
      try { MediaState.audioShareCtx.close(); } catch (_) {}
      MediaState.audioShareCtx = null;
    }
    if (MediaState.audioShareStream) {
      MediaState.audioShareStream.getTracks().forEach(t => t.stop());
      MediaState.audioShareStream = null;
    }
    console.log('[MEDIA] Audio share stopped');
  }

  // ============================================================
  // PTT / 输入模式
  // ============================================================

  function setInputMode(mode) {
    MediaState.inputMode = mode;
  }

  function setPTT(active) {
    MediaState.pttActive = active;
  }

  // ============================================================
  // 提示音
  // ============================================================

  const SOUNDS = {
    connect: [523, 659, 784], // C-E-G 大三和弦
    disconnect: [784, 659, 523], // 反向
    message: [880], // 高音 A5
    call: [659, 523, 659, 523], // 来电铃
  };

  // 复用一个惰性创建的提示音 AudioContext，避免每次提示音 new/close 的开销
  let soundCtx = null;

  function playSound(name, volume = 0.3) {
    const notes = SOUNDS[name];
    if (!notes) return;
    if (!soundCtx || soundCtx.state === 'closed') {
      soundCtx = new (window.AudioContext || window.webkitAudioContext)();
    }
    const ctx = soundCtx;
    if (ctx.state === 'suspended') ctx.resume();
    const dest = ctx.createGain();
    dest.gain.value = volume;
    dest.connect(ctx.destination);
    notes.forEach((freq, i) => {
      const osc = ctx.createOscillator();
      osc.type = 'sine';
      osc.frequency.value = freq;
      const gain = ctx.createGain();
      const t = ctx.currentTime + i * 0.12;
      gain.gain.setValueAtTime(0, t);
      gain.gain.linearRampToValueAtTime(0.5, t + 0.02);
      gain.gain.linearRampToValueAtTime(0, t + 0.1);
      osc.connect(gain);
      gain.connect(dest);
      osc.start(t);
      osc.stop(t + 0.1);
    });
  }

  // ============================================================
  // 桌面通知
  // ============================================================

  function showNotification(title, body) {
    if (!('Notification' in window)) return;
    if (Notification.permission === 'granted') {
      new Notification(title, { body, icon: '/favicon.ico' });
    } else if (Notification.permission !== 'denied') {
      Notification.requestPermission().then(p => {
        if (p === 'granted') new Notification(title, { body });
      });
    }
  }

  function requestNotificationPermission() {
    if ('Notification' in window && Notification.permission === 'default') {
      Notification.requestPermission();
    }
  }

  // ============================================================
  // 导出
  // ============================================================

  global.NevoMedia = {
    state: MediaState,
    startVoice,
    stopVoice,
    handleVoiceFrame,
    startVideo,
    stopVideo,
    handleVideoFrame,
    setRemoteVideoCanvas,
    setLobbyVideoTarget,
    removeLobbyVideoTarget,
    clearLobbyVideoTargets,
    startScreenShare,
    stopScreenShare,
    handleLoopbackAudio,
    startAudioShare,
    stopAudioShare,
    handleAudioShareFrame,
    removeShareTarget,
    clearShareTargets,
    setShareLobbyGrid,
    startGatewayLoopbackShare,
    setInputMode,
    setPTT,
    playSound,
    showNotification,
    requestNotificationPermission,
    updateWaveformUI,
    setRemoteVolume,
    resetWaveformCache,
    _startWaveformMonitor: startWaveformMonitor,
    CODEC_CONFIG,
  };
})(window);
