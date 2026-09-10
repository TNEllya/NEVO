/**
 * NEVO Web Client — Application Logic
 * Handles WebSocket communication, page routing, UI interactions,
 * media engine integration (NevoMedia), and i18n (NevoI18n).
 */

(function () {
  'use strict';

  // Global error handler — 显示未捕获的异常
  window.addEventListener('error', (e) => {
    console.error('[NEVO] Uncaught error:', e.error || e.message);
    document.body.insertAdjacentHTML('afterbegin',
      '<div style="position:fixed;top:0;left:0;right:0;z-index:99999;padding:8px 16px;background:#c0392b;color:#fff;font-family:monospace;font-size:12px;">JS Error: ' + e.message + ' (' + e.filename + ':' + e.lineno + ')</div>');
  });

  // ============================================================
  // i18n shortcut
  // ============================================================
  const t = (key, ...args) => window.NevoI18n ? window.NevoI18n.t(key, ...args) : key;

  // ============================================================
  // State
  // ============================================================
  const state = {
    ws: null,
    wsConnected: false,
    reconnTry: 0,
    connected: false,
    inChannel: false,
    username: '',
    userId: 0,
    isAdmin: false,
    isAdminAuthed: false,
    channels: [],
    channelUsers: [],
    currentChannelId: 0,
    currentChannelName: '',
    isMuted: false,
    isDeafened: false,
    serverName: 'NEVO Server',
    latency: 0,
    // Video call
    videoCallActive: false,
    currentCallId: 0,
    callPeerId: 0,
    callPeerName: '',
    callStartTime: 0,
    callTimerInterval: null,
    localStream: null,
    // Incoming call
    incomingCallId: 0,
    incomingCallerName: '',
    // Pending command responses
    pendingCallbacks: new Map(),
    nextReqId: 1,
    // Input mode
    inputMode: 'continuous',
    pttKey: null,
    pttActive: false,
    // PTT key capture
    capturingPTTKey: false,
    // Screen share
    screenSharing: false,
    // Audio share (应用音频共享)
    audioSharing: false,
    // 屏幕共享勾选"同时共享系统音频"：暂存标记（源选择浮层勾选）+ 生效标记
    pendingShareAudio: false,
    screenShareAudio: false,
    // Video lobby (Teams-style meeting room)
    videoLobbyActive: false,
    lobbyCamOn: false,
    // Share lobby（频道内屏幕/音频共享集中展示）
    shareLobbyActive: false,
    // File list
    fileList: [],
    // Server quick access
    serverFavorites: [],
    serverRecent: [],
    // 当前连接的服务器（host:port），用于左栏高亮
    activeServerKey: null,
  };

  // Expose state for media.js
  window.NevoApp = { state };

  // ============================================================
  // DOM helpers
  // ============================================================
  const $ = (id) => document.getElementById(id);
  const el = (tag, attrs = {}, children = []) => {
    const node = document.createElement(tag);
    for (const [k, v] of Object.entries(attrs)) {
      if (k === 'class') node.className = v;
      else if (k === 'style') node.style.cssText = v;
      else if (k === 'html') node.innerHTML = v;
      else node.setAttribute(k, v);
    }
    for (const c of [].concat(children)) {
      if (c == null) continue;
      node.appendChild(typeof c === 'string' ? document.createTextNode(c) : c);
    }
    return node;
  };

  // ============================================================
  // Toast notifications
  // ============================================================
  function toast(message, type = 'info', duration = 3000) {
    const container = $('toast-container');
    const tNode = el('div', { class: `toast ${type}` }, message);
    container.appendChild(tNode);
    setTimeout(() => {
      tNode.style.opacity = '0';
      tNode.style.transition = 'opacity 0.3s';
      setTimeout(() => tNode.remove(), 300);
    }, duration);
  }

  // ============================================================
  // Sound effects
  // ============================================================
  function playSoundEffect(src) {
    try {
      const audio = new Audio(src);
      audio.volume = (parseInt(getSetting('output_volume', '100'), 10) || 100) / 100;
      audio.play().catch(() => {});
    } catch (e) { console.error('[APP] Sound effect error:', e); }
  }

  // ============================================================
  // Page routing
  // ============================================================
  function showPage(pageId) {
    document.querySelectorAll('.page').forEach(p => p.classList.remove('active'));
    $(pageId).classList.add('active');
  }

  // ============================================================
  // WebSocket client
  // ============================================================
  function connectWebSocket() {
    const protocol = location.protocol === 'https:' ? 'wss:' : 'ws:';
    const wsUrl = `${protocol}//${location.host}/ws`;
    state.ws = new WebSocket(wsUrl);

    state.ws.onopen = () => {
      state.wsConnected = true;
      state.reconnTry = 0; // 重连成功后复位退避计数
      console.log('[WS] Connected');
    };

    state.ws.onclose = () => {
      state.wsConnected = false;
      console.log('[WS] Disconnected');
      if (state.connected) {
        // 指数退避重连：3s -> 6s -> 12s -> 24s -> 30s(封顶)，避免风暴式重连
        const delay = Math.min(30000, 3000 * Math.pow(2, state.reconnTry));
        state.reconnTry = Math.min(state.reconnTry + 1, 5);
        toast(t('连接断开，正在重连...'), 'error');
        setTimeout(() => { if (!state.wsConnected) connectWebSocket(); }, delay);
      }
    };

    state.ws.onerror = (err) => console.error('[WS] Error:', err);

    state.ws.onmessage = (event) => {
      try {
        const msg = JSON.parse(event.data);
        if (msg.event) {
          handleEvent(msg.event, msg.data);
        } else if (msg.id !== undefined) {
          const cb = state.pendingCallbacks.get(msg.id);
          if (cb) { state.pendingCallbacks.delete(msg.id); cb(msg); }
        }
      } catch (e) { console.error('[WS] Parse error:', e); }
    };
  }

  function sendCommand(action, params = {}) {
    return new Promise((resolve) => {
      if (!state.ws || state.ws.readyState !== WebSocket.OPEN) {
        resolve({ ok: false, error: 'WebSocket not connected' });
        return;
      }
      const id = state.nextReqId++;
      state.pendingCallbacks.set(id, resolve);
      state.ws.send(JSON.stringify({ action, params, id }));
      setTimeout(() => {
        if (state.pendingCallbacks.has(id)) {
          state.pendingCallbacks.delete(id);
          resolve({ ok: false, error: t('请求超时') });
        }
      }, 15000);
    });
  }

  // ============================================================
  // Event handlers (from backend via gateway)
  // ============================================================
  function handleEvent(event, data) {
    switch (event) {
      case 'ws_connected':
        console.log('[WS] Gateway ready, client_available:', data.client_available);
        break;
      case 'state_changed': handleStateChanged(data); break;
      case 'channel_list':
        state.channels = data.channels || [];
        syncCurrentChannel();
        renderChannelList();
        renderAdminPanel();
        break;
      case 'user_joined': handleUserJoined(data.user); break;
      case 'user_left': handleUserLeft(data.user_id); break;
      case 'user_speaking': handleUserSpeaking(data.user_id, data.speaking); break;
      case 'chat_message': addChatMessage(data); break;
      case 'server_message': addSystemMessage(data.text); break;
      case 'error': toast(data.message || t('服务器错误'), 'error'); break;
      case 'latency_update':
        state.latency = data.latency_ms || 0;
        updateLatencyDisplay();
        break;
      case 'video_call_incoming': handleIncomingCall(data); break;
      case 'video_call_established': handleCallEstablished(data); break;
      case 'video_call_ended': handleCallEnded(data); break;
      case 'video_call_error': toast(data.message || t('视频通话错误'), 'error'); break;
      case 'admin_auth_result': handleAdminAuthResult(data); break;
      case 'admin_action_result': handleAdminActionResult(data); break;
      case 'file_upload_response': handleFileUploadResponse(data); break;
      case 'file_list': state.fileList = data.files || []; renderFileList(); break;
      case 'screen_share_state': handleScreenShareState(data); break;
      case 'voice_frame':
        if (window.NevoMedia) window.NevoMedia.handleVoiceFrame(data);
        break;
      case 'video_frame':
        if (window.NevoMedia) window.NevoMedia.handleVideoFrame(data);
        break;
      case 'audio_share_frame':
        if (window.NevoMedia) window.NevoMedia.handleAudioShareFrame(data);
        break;
      case 'loopback_audio':
        if (window.NevoMedia) window.NevoMedia.handleLoopbackAudio(data);
        break;
      case 'loopback_audio_error':
        if (window.NevoMedia) window.NevoMedia.stopAudioShare();
        state.audioSharing = false;
        updateShareButtons();
        toast(data.message || t('系统音频捕获不可用'), 'error');
        break;
    }
  }

  function syncCurrentChannel() {
    const channel = state.channels.find(item =>
      (item.users || []).some(user => user.id === state.userId)
    );
    if (!channel) return;
    state.currentChannelId = channel.id;
    state.currentChannelName = channel.name;
    state.channelUsers = channel.users || [];
    renderVoiceUsers();
    updateMyStatus();
    startVoiceEngine();
  }

  function handleStateChanged(data) {
    const newState = data.state;
    if (newState === 'disconnected') {
      if (state.connected) toast(t('已断开连接'), 'error');
      state.connected = false;
      state.inChannel = false;
      stopVoiceEngine();
      if (state.audioSharing) { if (window.NevoMedia) window.NevoMedia.stopAudioShare(); state.audioSharing = false; }
      if (state.screenSharing) { if (window.NevoMedia) window.NevoMedia.stopScreenShare(); state.screenSharing = false; }
      if (window.NevoMedia) window.NevoMedia.clearShareTargets();
      updateShareButtons();
      if (state.videoLobbyActive) {
        stopLobbyCamera();
        state.videoLobbyActive = false;
        if (window.NevoMedia) window.NevoMedia.clearLobbyVideoTargets();
      }
      if (state.shareLobbyActive) {
        state.shareLobbyActive = false;
        stopShareLobbyTimer();
        if (window.NevoMedia) window.NevoMedia.setShareLobbyGrid(null);
      }
      resetDisconnectedUI();
    } else if (newState === 'connected') {
      state.connected = true;
      state.inChannel = false;
    } else if (newState === 'in_channel') {
      state.inChannel = true;
      $('chat-input').disabled = false;
    }
    updateMyStatus();
  }

  function handleUserJoined(user) {
    if (!user) return;
    const existing = state.channelUsers.find(u => u.id === user.id);
    if (!existing) state.channelUsers.push(user);
    renderVoiceUsers();
    updateLobbyEntryBadge();
    if (state.videoLobbyActive) { updateLobbySubtitle(); renderLobbyGrid(); }
    addSystemMessage(t('{0} 加入了频道', user.username));
    if (getSetting('desktop_notify', false)) {
      if (window.NevoMedia) window.NevoMedia.showNotification('NEVO', t('{0} 加入了频道', user.username));
    }
  }

  function handleUserLeft(userId) {
    const user = state.channelUsers.find(u => u.id === userId);
    state.channelUsers = state.channelUsers.filter(u => u.id !== userId);
    renderVoiceUsers();
    updateLobbyEntryBadge();
    if (state.videoLobbyActive) { updateLobbySubtitle(); renderLobbyGrid(); }
    if (user) addSystemMessage(t('{0} 离开了频道', user.username));
  }

  function handleUserSpeaking(userId, speaking) {
    const userEl = document.querySelector('.voice-user[data-user-id="' + userId + '"]');
    if (!userEl) return;
    const isMe = state.userId && userId === state.userId;
    // 本地麦克风正在运行时，由本地波形条直接驱动；避免服务端回环覆盖本地真实波形
    if (isMe && window.NevoMedia && window.NevoMedia.state.voiceActive) return;

    const bars = userEl.querySelector('.speaking-bars');
    const waveform = userEl.querySelector('.waveform-bar');
    const avatar = userEl.querySelector('.vu-avatar');

    if (speaking) {
      // 远程/跨设备用户说话时显示统一的波形条动画，隐藏原来的 speaking-bars
      if (bars) bars.style.display = 'none';
      if (waveform) {
        waveform.classList.add('speaking');
        waveform.style.display = 'flex';
      }
      if (avatar) avatar.classList.add('speaking-ring');
    } else {
      // 静默时恢复默认显示：远程显示 speaking-bars，自己保留 waveform-bar
      if (bars) bars.style.display = isMe ? 'none' : 'flex';
      if (waveform) {
        waveform.classList.remove('speaking');
        waveform.style.display = isMe ? 'flex' : 'none';
      }
      if (avatar) avatar.classList.remove('speaking-ring');
    }
  }

  function handleIncomingCall(data) {
    state.incomingCallId = data.call_id;
    state.incomingCallerName = data.caller_name || t('未知用户');
    $('ic-name').textContent = state.incomingCallerName;
    $('ic-avatar').textContent = (state.incomingCallerName[0] || '?').toUpperCase();
    $('incoming-call-overlay').classList.add('show');
    toast(t('{0} {1}', state.incomingCallerName, t('邀请你视频通话')), 'info', 5000);
    if (getSetting('call_ring', true) && window.NevoMedia) window.NevoMedia.playSound('call');
  }

  function handleCallEstablished(data) {
    // 1v1 通话与视频大厅互斥：接通通话时先退出大厅（若在大厅），避免视频帧被大厅路由截走
    if (state.videoLobbyActive) {
      stopLobbyCamera();
      state.videoLobbyActive = false;
      if (window.NevoMedia) window.NevoMedia.clearLobbyVideoTargets();
    }
    state.videoCallActive = true;
    state.currentCallId = data.call_id;
    state.callPeerId = data.peer_id;
    state.callStartTime = Date.now();
    state.callTimerInterval = setInterval(updateCallTimer, 1000);
    showPage('page-video-call');
    // Start local camera + video encoding
    startVideoCallMedia();
    const peer = state.channelUsers.find(u => u.id === data.peer_id);
    if (peer) {
      state.callPeerName = peer.username;
      $('video-remote-name').textContent = peer.username;
      $('video-remote-avatar').textContent = (peer.username[0] || '?').toUpperCase();
    }
    toast(t('视频通话已建立'), 'success');
  }

  function handleCallEnded(data) {
    state.videoCallActive = false;
    state.currentCallId = 0;
    if (state.callTimerInterval) { clearInterval(state.callTimerInterval); state.callTimerInterval = null; }
    stopVideoCallMedia();
    showPage('page-main');
    toast(t('通话已结束'), 'info');
  }

  function updateCallTimer() {
    if (!state.callStartTime) return;
    const elapsed = Math.floor((Date.now() - state.callStartTime) / 1000);
    const mins = Math.floor(elapsed / 60);
    const secs = elapsed % 60;
    $('video-timer').textContent = (mins < 10 ? '0' : '') + mins + ':' + (secs < 10 ? '0' : '') + secs;
  }

  // ============================================================
  // Media engine integration (NevoMedia)
  // ============================================================
  async function startVoiceEngine() {
    if (!window.NevoMedia || state.voiceStarting || window.NevoMedia.state.voiceActive) return;
    state.voiceStarting = true;
    try {
      const inputDevice = getSetting('input_device', '');
      await window.NevoMedia.startVoice(inputDevice);
      // Apply input mode
      window.NevoMedia.setInputMode(state.inputMode);
      // Show self waveform
      $('my-waveform').style.display = 'flex';
    } catch (e) {
      console.error('[APP] Failed to start voice:', e);
      toast(t('无法访问麦克风') + ': ' + (e.message || e.name), 'error');
    } finally {
      state.voiceStarting = false;
    }
  }

  function stopVoiceEngine() {
    if (!window.NevoMedia) return;
    window.NevoMedia.stopVoice();
    $('my-waveform').style.display = 'none';
  }

  async function startVideoCallMedia() {
    if (!window.NevoMedia) { startLocalCamera(); return; }
    try {
      const cameraId = getSetting('camera_device', '');
      const res = getSetting('resolution', '1280x720');
      const [w, h] = res.split('x').map(Number);
      const fps = parseInt(getSetting('fps', '30'), 10);
      // Start local camera preview in PiP
      await startLocalCamera();
      // Start video encoding + transmission（复用 PiP 已打开的本地流，避免重复请求摄像头）
      await window.NevoMedia.startVideo(cameraId, w || 640, h || 480, fps, state.localStream);
      // Set remote video canvas
      const remoteCanvas = $('video-remote-canvas');
      window.NevoMedia.setRemoteVideoCanvas(remoteCanvas);
      remoteCanvas.style.display = 'block';
    } catch (e) {
      console.error('[APP] Failed to start video call media:', e);
      toast(t('摄像头不可用') + ': ' + (e.message || e.name), 'error');
    }
  }

  function stopVideoCallMedia() {
    if (window.NevoMedia) window.NevoMedia.stopVideo();
    stopLocalCamera();
    $('video-remote-canvas').style.display = 'none';
    if (state.screenSharing) { if (window.NevoMedia) window.NevoMedia.stopScreenShare(); state.screenSharing = false; }
  }

  // ============================================================
  // Local camera (getUserMedia) for PiP preview
  // ============================================================
  async function startLocalCamera() {
    try {
      const stream = await navigator.mediaDevices.getUserMedia({ video: getVideoConstraints(), audio: false });
      state.localStream = stream;
      const pip = $('video-self-pip');
      pip.innerHTML = '';
      const video = el('video', { autoplay: true, muted: true, playsinline: true });
      video.srcObject = stream;
      pip.appendChild(video);
    } catch (e) {
      console.error('Camera access failed:', e);
      $('video-self-pip').innerHTML = `
        <div class="pip-placeholder">
          <svg width="32" height="32" viewBox="0 0 24 24" fill="none" stroke="var(--state-error)" stroke-width="1.5" stroke-linecap="round" stroke-linejoin="round"><circle cx="12" cy="12" r="10"/><line x1="15" y1="9" x2="9" y2="15"/><line x1="9" y1="9" x2="15" y2="15"/></svg>
          <span class="pip-label">${t('摄像头不可用')}</span>
        </div>`;
      toast(t('摄像头不可用') + ': ' + (e.message || e.name), 'error');
    }
  }

  function stopLocalCamera() {
    if (state.localStream) {
      state.localStream.getTracks().forEach(t => t.stop());
      state.localStream = null;
    }
    $('video-self-pip').innerHTML = `
      <div class="pip-placeholder">
        <svg width="32" height="32" viewBox="0 0 24 24" fill="none" stroke="var(--color-text-muted)" stroke-width="1.5" stroke-linecap="round" stroke-linejoin="round"><path d="M23 7l-7 5 7 5V7z"/><rect x="1" y="5" width="15" height="14" rx="2" ry="2"/></svg>
        <span class="pip-label">${t('摄像头未开启')}</span>
      </div>`;
  }

  // ============================================================
  // UI rendering
  // ============================================================
  function getAvatarColor(username) {
    const colors = ['bg-primary', 'bg-info', 'bg-warning', 'bg-muted'];
    let hash = 0;
    for (let i = 0; i < (username || '').length; i++) hash = username.charCodeAt(i) + ((hash << 5) - hash);
    return colors[Math.abs(hash) % colors.length];
  }

  function getInitials(name) { return (name || '?')[0].toUpperCase(); }

  function renderChannelList() {
    const container = $('channel-list');
    container.innerHTML = '';
    if (state.channels.length > 0) {
      const section = el('div', { class: 'channel-section' });
      section.appendChild(el('div', { class: 'channel-section-header' }, [el('span', { class: 'caption' }, t('语音频道'))]));
      for (const ch of state.channels) {
        const isActive = ch.id === state.currentChannelId;
        const userCount = (ch.users || []).length;
        const item = el('div', { class: `channel-item ${isActive ? 'active' : ''}`, 'data-channel-id': ch.id }, [
          el('span', { class: 'nevo-icon', style: 'width:16px; height:16px; color: var(--color-text-muted);' }, [svgVolumeIcon()]),
          el('span', { class: 'ch-name' }, ch.name),
          userCount > 0 ? el('span', { class: 'ch-count' }, String(userCount)) : null,
        ]);
        item.addEventListener('dblclick', () => joinChannel(ch.id));
        // Right-click for admin context menu
        item.addEventListener('contextmenu', (e) => {
          e.preventDefault();
          if (state.isAdminAuthed) { adminRenameChannel(ch); }
        });
        section.appendChild(item);
      }
      container.appendChild(section);
    }
  }

  function svgVolumeIcon() {
    const ns = 'http://www.w3.org/2000/svg';
    const svg = document.createElementNS(ns, 'svg');
    svg.setAttribute('width', '16'); svg.setAttribute('height', '16');
    svg.setAttribute('viewBox', '0 0 24 24'); svg.setAttribute('fill', 'none');
    svg.setAttribute('stroke', 'currentColor'); svg.setAttribute('stroke-width', '2');
    svg.setAttribute('stroke-linecap', 'round'); svg.setAttribute('stroke-linejoin', 'round');
    svg.innerHTML = `<polygon points="11 5 6 9 2 9 2 15 6 15 11 19 11 5"/><path d="M19.07 4.93a10 10 0 0 1 0 14.14M15.54 8.46a5 5 0 0 1 0 7.07"/>`;
    return svg;
  }

  function renderVoiceUsers() {
    const container = $('voice-users');
    // 成员列表即将重建，重置波形 DOM 缓存，避免旧引用
    if (window.NevoMedia && window.NevoMedia.resetWaveformCache) window.NevoMedia.resetWaveformCache();
    container.innerHTML = '';
    if (!state.inChannel || state.channelUsers.length === 0) {
      container.innerHTML = `<div class="voice-empty">${t('当前频道暂无其他成员')}</div>`;
      return;
    }
    for (const user of state.channelUsers) {
      const isMe = user.id === state.userId;
      const isMuted = user.muted || (isMe && state.isMuted);
      const isDeafened = user.deafened || (isMe && state.isDeafened);
      const userAttrs = { class: `voice-user ${isMe ? 'is-me' : ''} ${isMuted ? 'muted' : ''}`, 'data-user-id': user.id };
      if (isMe) userAttrs.id = 'voice-user-self';
      const userEl = el('div', userAttrs);
      userEl.appendChild(el('div', { class: `vu-avatar ${getAvatarColor(user.username)}` }, getInitials(user.username)));
      userEl.appendChild(el('span', { class: 'vu-name' }, user.username + (isMe ? ` (${t('我')})` : '')));
      const actions = el('div', { class: 'vu-actions' });
      if (isMuted) actions.appendChild(el('div', { class: 'vu-action mic-off', title: t('已静音') }, [micOffIcon()]));
      if (isDeafened) actions.appendChild(el('div', { class: 'vu-action deafened', title: t('已关闭音频') }, [deafenIcon()]));
      userEl.appendChild(actions);
      // Waveform bars：自己显示，其他人隐藏
      const wf = el('div', { class: 'waveform-bar', style: isMe ? 'display:flex;' : 'display:none;' });
      for (let i = 0; i < 4; i++) wf.appendChild(el('div', { class: 'wf-bar', style: 'height: 4px;' }));
      userEl.appendChild(wf);
      // Speaking bars：远程说话时播放动画，自己隐藏避免和波形重复
      const bars = el('div', { class: 'speaking-bars', style: isMe ? 'display:none;' : 'display:flex;' });
      for (let i = 0; i < 4; i++) bars.appendChild(el('div', { class: 'bar', style: 'height: 4px;' }));
      userEl.appendChild(bars);
      container.appendChild(userEl);
    }
    updateLobbyEntryBadge();
  }

  function micOffIcon() {
    const ns = 'http://www.w3.org/2000/svg';
    const svg = document.createElementNS(ns, 'svg');
    svg.setAttribute('width', '14'); svg.setAttribute('height', '14');
    svg.setAttribute('viewBox', '0 0 24 24'); svg.setAttribute('fill', 'none');
    svg.setAttribute('stroke', 'currentColor'); svg.setAttribute('stroke-width', '2');
    svg.setAttribute('stroke-linecap', 'round'); svg.setAttribute('stroke-linejoin', 'round');
    svg.innerHTML = `<line x1="1" y1="1" x2="23" y2="23"/><path d="M9 9v3a3 3 0 0 0 5.12 2.12M15 9.34V4a3 3 0 0 0-5.94-.6"/><path d="M17 16.95A7 7 0 0 1 5 12v-2m14 0v2a7 7 0 0 1-.11 1.23"/><line x1="12" y1="19" x2="12" y2="23"/>`;
    return svg;
  }

  function deafenIcon() {
    const ns = 'http://www.w3.org/2000/svg';
    const svg = document.createElementNS(ns, 'svg');
    svg.setAttribute('width', '14'); svg.setAttribute('height', '14');
    svg.setAttribute('viewBox', '0 0 24 24'); svg.setAttribute('fill', 'none');
    svg.setAttribute('stroke', 'currentColor'); svg.setAttribute('stroke-width', '2');
    svg.setAttribute('stroke-linecap', 'round'); svg.setAttribute('stroke-linejoin', 'round');
    svg.innerHTML = `<path d="M3 18v-6a9 9 0 0 1 18 0v6"/><path d="M21 19a2 2 0 0 1-2 2h-1a2 2 0 0 1-2-2v-3a2 2 0 0 1 2-2h3zM3 19a2 2 0 0 0 2 2h1a2 2 0 0 0 2-2v-3a2 2 0 0 0-2-2H3z"/>`;
    return svg;
  }

  function updateMyStatus() {
    $('my-username').textContent = state.username || '—';
    $('my-avatar').textContent = getInitials(state.username);
    $('my-avatar').className = `user-avatar ${getAvatarColor(state.username)}`;
    let statusText = t('在线');
    if (state.isMuted && state.isDeafened) statusText = t('已静音') + '/' + t('已关闭音频');
    else if (state.isMuted) statusText = t('已静音');
    else if (state.isDeafened) statusText = t('已关闭音频');
    else if (state.inChannel) statusText = state.currentChannelName || t('语音频道');
    $('my-status').textContent = statusText;
    $('btn-mute').classList.toggle('active', state.isMuted);
    $('btn-deafen').classList.toggle('deafened', state.isDeafened);
    $('header-channel-name').textContent = state.currentChannelName || t('未连接频道');
    $('voice-channel-label').textContent = state.inChannel
      ? `${t('语音频道')} / ${state.currentChannelName}` : t('未连接语音频道');
    $('server-name-display').textContent = state.serverName || 'NEVO Server';
    // Show admin rail item if admin
    $('rail-admin').style.display = state.isAdmin ? 'flex' : 'none';
  }

  function updateLatencyDisplay() {
    const el2 = $('latency-value');
    if (!el2) return;
    el2.textContent = state.latency > 0 ? `${state.latency}ms` : '--';
    const display = $('latency-display');
    if (display) {
      if (state.latency > 200) display.style.color = 'var(--state-error)';
      else if (state.latency > 100) display.style.color = 'var(--state-warning)';
      else display.style.color = 'var(--color-text-muted)';
    }
  }

  // ============================================================
  // Chat messages (with rich text: code blocks, URLs, emoji)
  // ============================================================
  function escapeHtml(s) {
    return String(s).replace(/&/g, '&amp;').replace(/</g, '&lt;')
      .replace(/>/g, '&gt;').replace(/"/g, '&quot;');
  }

  function formatChatText(text) {
    const codeParts = [];
    let html = String(text == null ? '' : text);
    // 1) 先提取代码块/行内代码，避免后续 URL 链接化与转义破坏代码内容
    html = html.replace(/```([\s\S]*?)```/g, (m, code) => {
      codeParts.push({ isBlock: true, code });
      return '@@NEVO_CODE_' + (codeParts.length - 1) + '@@';
    });
    html = html.replace(/`([^`]+)`/g, (m, code) => {
      codeParts.push({ isBlock: false, code });
      return '@@NEVO_CODE_' + (codeParts.length - 1) + '@@';
    });
    // 2) 转义 HTML（含引号，防止 URL 属性注入导致 XSS）
    html = escapeHtml(html);
    // 3) URL 链接化（排除空白与引号字符）
    html = html.replace(/(https?:\/\/[^\s<>"']+)/g,
      '<a href="$1" target="_blank" rel="noopener" class="msg-link">$1</a>');
    // 4) 还原代码片段
    html = html.replace(/@@NEVO_CODE_(\d+)@@/g, (m, i) => {
      const part = codeParts[+i];
      if (!part) return m;
      const escaped = escapeHtml(part.code);
      return part.isBlock
        ? '<pre class="msg-code">' + escaped + '</pre>'
        : '<code class="msg-inline-code">' + escaped + '</code>';
    });
    return html;
  }

  function addChatMessage(data) {
    const container = $('messages');
    const isMe = data.user_id === state.userId;
    const msg = el('div', { class: 'message fade-in' });
    msg.appendChild(el('div', { class: `msg-avatar ${getAvatarColor(data.username)}` }, getInitials(data.username)));
    const body = el('div', { class: 'msg-body' });
    const header = el('div', { class: 'msg-header' });
    header.appendChild(el('span', { class: 'msg-username', style: `color: ${isMe ? 'var(--color-primary)' : 'var(--state-info)'};` }, data.username));
    let ts = Number(data.timestamp);
    if (!ts || ts <= 0) ts = Date.now();
    else if (ts < 1e12) ts *= 1000; // 兼容秒级时间戳
    const time = new Date(ts);
    header.appendChild(el('span', { class: 'msg-time' }, (time.getHours() < 10 ? '0' : '') + time.getHours() + ':' + (time.getMinutes() < 10 ? '0' : '') + time.getMinutes()));
    body.appendChild(header);
    const textP = el('p', { class: 'msg-text' });
    textP.innerHTML = formatChatText(data.text);
    body.appendChild(textP);
    msg.appendChild(body);
    container.appendChild(msg);
    container.scrollTop = container.scrollHeight;
    // Play message sound + notification
    if (!isMe && getSetting('msg_sound', true) && window.NevoMedia) window.NevoMedia.playSound('message');
    if (!isMe && getSetting('desktop_notify', false) && window.NevoMedia) {
      window.NevoMedia.showNotification(data.username, data.text);
    }
  }

  function addSystemMessage(text) {
    const container = $('messages');
    const msg = el('div', { class: 'message-system fade-in' });
    msg.appendChild(el('div', { class: 'line' }));
    msg.appendChild(el('span', { class: 'text' }, text));
    msg.appendChild(el('div', { class: 'line' }));
    container.appendChild(msg);
    container.scrollTop = container.scrollHeight;
  }

  // ============================================================
  // Emoji Panel
  // ============================================================
  const EMOJI_DATA = {
    smileys: ['😀','😄','😁','😊','😍','🥰','😎','🤔','😂','🤣','😅','🙂','😇','🤩','😴','🤤','😪','😓','😏','😬'],
    gestures: ['👍','👎','👌','✌️','🤞','🤟','🤘','👏','🙌','🤝','🙏','💪','✊','👊','🤛','🤜','👋','🤚','✋','🖐️'],
    animals: ['🐶','🐱','🐭','🐹','🐰','🦊','🐻','🐼','🐨','🐯','🦁','🐮','🐷','🐸','🐵','🐔','🐧','🐦','🦆','🦅'],
    food: ['🍔','🍟','🍕','🌭','🥪','🌮','🌯','🍜','🍣','🍱','🍙','🍘','🍚','🍰','🎂','🍦','🍩','🍪','🍫','🍬'],
    activities: ['⚽','🏀','🏈','⚾','🎾','🏐','🏉','🎱','🏓','🏸','🥅','🏒','🎯','🎮','🎲','🎵','🎶','🎤','🎧','🎸'],
    symbols: ['❤️','🧡','💛','💚','💙','💜','🖤','🤍','💔','❣️','💕','💞','💓','💗','💖','💘','💯','✨','🔥','⭐'],
  };

  function initEmojiPanel() {
    const grid = $('emoji-grid');
    const cats = document.querySelectorAll('.emoji-cat');
    function renderCat(cat) {
      grid.innerHTML = '';
      EMOJI_DATA[cat].forEach(e => {
        const btn = el('button', { class: 'emoji-item' }, e);
        btn.addEventListener('click', () => {
          const input = $('chat-input');
          const start = input.selectionStart || input.value.length;
          const end = input.selectionEnd || input.value.length;
          input.value = input.value.slice(0, start) + e + input.value.slice(end);
          input.focus();
          const pos = start + e.length;
          input.setSelectionRange(pos, pos);
        });
        grid.appendChild(btn);
      });
    }
    renderCat('smileys');
    cats.forEach(c => c.addEventListener('click', () => {
      cats.forEach(x => x.classList.remove('active'));
      c.classList.add('active');
      renderCat(c.dataset.cat);
    }));
  }

  // ============================================================
  // Admin Panel
  // ============================================================
  function openAdminPanel() {
    $('admin-modal-overlay').classList.add('show');
    if (state.isAdminAuthed) showAdminActions(); else showAdminAuthForm();
  }

  function closeAdminPanel() { $('admin-modal-overlay').classList.remove('show'); }

  function showAdminAuthForm() {
    $('admin-auth-form').style.display = 'block';
    $('admin-actions').style.display = 'none';
  }

  function showAdminActions() {
    $('admin-auth-form').style.display = 'none';
    $('admin-actions').style.display = 'block';
    renderAdminPanel();
  }

  async function doAdminAuth() {
    const password = $('admin-password-input').value;
    if (!password) { toast(t('请输入管理员密码'), 'error'); return; }
    await sendCommand('admin_auth', { password });
  }

  function handleAdminAuthResult(data) {
    if (data.success) {
      state.isAdminAuthed = true;
      state.isAdmin = true;
      toast(t('管理员认证成功'), 'success');
      showAdminActions();
      updateMyStatus();
    } else {
      toast(t('管理员认证失败') + ': ' + (data.message || ''), 'error');
    }
  }

  function handleAdminActionResult(data) {
    toast(data.success ? t('操作成功') : t('操作失败') + ': ' + (data.message || ''),
      data.success ? 'success' : 'error');
    if (data.success) renderAdminPanel();
  }

  function renderAdminPanel() {
    if (!state.isAdminAuthed) return;
    // Channel list
    const chList = $('admin-channel-list');
    chList.innerHTML = '';
    state.channels.forEach(ch => {
      const item = el('div', { class: 'admin-channel-item' }, [
        el('span', { class: 'admin-ch-name' }, ch.name),
        el('div', { class: 'admin-ch-actions' }, [
          el('button', { class: 'nevo-btn nevo-btn-sm', title: t('重命名频道'), onclick: () => adminRenameChannel(ch) }, '✎'),
          el('button', { class: 'nevo-btn nevo-btn-sm nevo-btn-danger', title: t('删除频道'), onclick: () => adminDeleteChannel(ch) }, '✕'),
        ]),
      ]);
      chList.appendChild(item);
    });
    // User list (all users in all channels)
    const userList = $('admin-user-list');
    userList.innerHTML = '';
    const allUsers = new Map();
    state.channels.forEach(ch => {
      (ch.users || []).forEach(u => { if (!allUsers.has(u.id)) allUsers.set(u.id, Object.assign({}, u, { channelName: ch.name })); });
    });
    allUsers.forEach(user => {
      const item = el('div', { class: 'admin-user-item' }, [
        el('span', { class: 'admin-user-name' }, user.username),
        el('span', { class: 'admin-user-channel' }, user.channelName),
        el('div', { class: 'admin-user-actions' }, [
          el('button', { class: 'nevo-btn nevo-btn-sm', title: t('移动用户'), onclick: () => adminMoveUser(user) }, '→'),
          el('button', { class: 'nevo-btn nevo-btn-sm', title: t('踢出用户'), onclick: () => adminKickUser(user) }, '⏏'),
          el('button', { class: 'nevo-btn nevo-btn-sm nevo-btn-danger', title: t('封禁用户'), onclick: () => adminBanUser(user) }, '🚫'),
        ]),
      ]);
      userList.appendChild(item);
    });
  }

  async function adminCreateChannel() {
    const name = $('admin-channel-name').value.trim();
    if (!name) { toast(t('请输入频道名称'), 'error'); return; }
    await sendCommand('create_channel', { name, parent_id: 0 });
    $('admin-channel-name').value = '';
  }

  async function adminSetServerName() {
    const name = $('admin-server-name').value.trim();
    if (!name) { toast(t('请输入新的服务器名称'), 'error'); return; }
    await sendCommand('set_server_name', { server_name: name });
    state.serverName = name;
    updateMyStatus();
    $('admin-server-name').value = '';
  }

  async function adminRenameChannel(ch) {
    const newName = prompt(t('请输入新频道名称'), ch.name);
    if (newName && newName !== ch.name) await sendCommand('rename_channel', { channel_id: ch.id, new_name: newName });
  }

  async function adminDeleteChannel(ch) {
    if (confirm(t('确定要删除此频道吗？此操作不可撤销。'))) await sendCommand('delete_channel', { channel_id: ch.id });
  }

  async function adminKickUser(user) {
    const reason = prompt(`${t('踢出用户')} ${user.username}:`, '');
    if (reason !== null) await sendCommand('kick_user', { user_id: user.id, reason });
  }

  async function adminBanUser(user) {
    const reason = prompt(`${t('封禁用户')} ${user.username}:`, '');
    if (reason !== null) await sendCommand('ban_user', { user_id: user.id, reason, expires_at: 0 });
  }

  async function adminMoveUser(user) {
    const chNames = state.channels.map(c => `${c.id}:${c.name}`).join('\n');
    const target = prompt(`${t('移动用户')} ${user.username} ${t('到频道ID')}:`, '');
    if (target) await sendCommand('move_user', { user_id: user.id, channel_id: parseInt(target, 10) });
  }

  // ============================================================
  // File Transfer
  // ============================================================
  async function loadFileList() {
    await sendCommand('file_list', { channel_id: state.currentChannelId });
    // 服务端通过 file_list 事件异步返回列表
  }

  function renderFileList() {
    const container = $('file-list');
    container.innerHTML = '';
    if (state.fileList.length === 0) {
      container.innerHTML = `<div class="file-empty">${t('无文件')}</div>`;
      return;
    }
    state.fileList.forEach(f => {
      const item = el('div', { class: 'file-item' }, [
        el('div', { class: 'file-icon' }, '📄'),
        el('div', { class: 'file-info' }, [
          el('div', { class: 'file-name' }, f.filename || f.name || 'unknown'),
          el('div', { class: 'file-size' }, formatFileSize(f.size || f.file_size || 0)),
        ]),
        el('div', { class: 'file-actions' }, [
          el('button', { class: 'nevo-btn nevo-btn-sm', title: t('下载'), onclick: () => downloadFile(f) }, '⬇'),
          el('button', { class: 'nevo-btn nevo-btn-sm nevo-btn-danger', title: t('删除'), onclick: () => deleteFile(f) }, '✕'),
        ]),
      ]);
      container.appendChild(item);
    });
  }

  function formatFileSize(bytes) {
    if (bytes < 1024) return `${bytes} B`;
    if (bytes < 1024 * 1024) return `${(bytes / 1024).toFixed(1)} KB`;
    return `${(bytes / 1024 / 1024).toFixed(1)} MB`;
  }

  async function uploadFile(file) {
    const resp = await sendCommand('file_upload', {
      channel_id: state.currentChannelId,
      filename: file.name,
      file_size: file.size,
    });
    if (resp.ok) {
      toast(t('操作成功') + ': ' + t('文件上传请求已发送'), 'success');
      // Note: actual file data transfer would happen via a separate channel
    } else {
      toast(t('操作失败') + ': ' + (resp.error || ''), 'error');
    }
  }

  async function downloadFile(f) {
    // File download via gateway would need a separate HTTP endpoint
    toast(t('下载') + ': ' + (f.filename || f.name || ''), 'info');
  }

  async function deleteFile(f) {
    const fileId = f.id || f.file_id;
    if (confirm(t('删除') + ' ' + (f.filename || f.name || '') + '?')) {
      await sendCommand('file_delete', { file_id: fileId });
      loadFileList();
    }
  }

  function handleFileUploadResponse(data) {
    if (data.success) {
      toast(t('操作成功'), 'success');
      loadFileList();
    } else {
      toast(t('操作失败') + ': ' + (data.message || ''), 'error');
    }
  }

  // ============================================================
  // 实时日志面板（设置页）
  // ============================================================
  let _logPanelLast = '';

  // 合并前端日志（NevoLog 缓冲）与 gateway 日志（WS log_get）后显示
  async function refreshLogPanel() {
    const view = $('log-view');
    if (!view) return;
    // 仅设置页可见时更新 DOM（避免后台持续重绘）
    const page = document.querySelector('.page.active');
    if (!page || page.id !== 'page-settings') return;
    try {
      const resp = await sendCommand('log_get', {});
      const gatewayLogs = (resp && resp.ok && Array.isArray(resp.logs)) ? resp.logs.join('\n') : '';
      const frontLogs = window.NevoLog ? window.NevoLog.getFormatted(300) : '';
      const combined = [gatewayLogs, frontLogs].filter(Boolean).join('\n');
      if (combined === _logPanelLast) return;
      _logPanelLast = combined;
      view.textContent = combined;
      view.scrollTop = view.scrollHeight;
    } catch (_) {}
  }

  // 导出日志到用户指定目录：优先 File System Access API（浏览器/Electron
  // 均支持 showDirectoryPicker），不支持时回退为下载文件
  async function exportLogs() {
    try {
      const resp = await sendCommand('log_get', {});
      const gatewayLogs = (resp && resp.ok && Array.isArray(resp.logs)) ? resp.logs.join('\n') : '';
      const frontLogs = window.NevoLog ? window.NevoLog.getFormatted(2000) : '';
      const stamp = new Date().toISOString().replace(/[:.]/g, '-').slice(0, 19);
      const content = `NEVO 日志导出 ${stamp}\n${'='.repeat(48)}\n` +
        `[网关日志]\n${gatewayLogs || '(空)'}\n\n[客户端日志]\n${frontLogs || '(空)'}\n`;
      const filename = `nevo_logs_${stamp}.txt`;

      // 1) File System Access API：选择目录后写入（用户可指定任意目录）
      if (window.showDirectoryPicker) {
        try {
          const dir = await window.showDirectoryPicker({ mode: 'readwrite' });
          const fh = await dir.getFileHandle(filename, { create: true });
          const w = await fh.createWritable();
          await w.write(content);
          await w.close();
          toast(t('日志已导出') + ': ' + filename, 'success', 4000);
          return;
        } catch (e) {
          if (e && e.name === 'AbortError') return; // 用户取消选择
          console.warn('[LOG] showDirectoryPicker failed, falling back to download:', e);
        }
      }

      // 2) 回退：触发下载（保存到浏览器默认下载目录）
      const blob = new Blob([content], { type: 'text/plain;charset=utf-8' });
      const a = document.createElement('a');
      a.href = URL.createObjectURL(blob);
      a.download = filename;
      document.body.appendChild(a);
      a.click();
      setTimeout(() => { URL.revokeObjectURL(a.href); a.remove(); }, 2000);
      toast(t('日志已导出') + ': ' + filename, 'success', 4000);
    } catch (e) {
      toast(t('导出失败') + ': ' + (e.message || e), 'error');
    }
  }

  // ============================================================
  // Screen Share / Audio Share（频道内共享）
  // ============================================================
  function updateShareButtons() {
    const sBtn = $('btn-screen-share');
    if (sBtn) sBtn.classList.toggle('active', !!state.screenSharing);
    const aBtn = $('btn-audio-share');
    if (aBtn) aBtn.classList.toggle('active', !!state.audioSharing);
    const vcBtn = $('vc-screen');
    if (vcBtn) {
      vcBtn.classList.toggle('active', !!state.screenSharing);
      vcBtn.classList.toggle('inactive', !state.screenSharing);
    }
    const sls = $('share-lobby-screen');
    if (sls) {
      sls.classList.toggle('active', !!state.screenSharing);
      sls.classList.toggle('inactive', !state.screenSharing);
    }
    const sla = $('share-lobby-audio');
    if (sla) {
      sla.classList.toggle('active', !!state.audioSharing);
      sla.classList.toggle('inactive', !state.audioSharing);
    }
  }

  // 共享错误 → 用户可读提示（Electron/浏览器错误码转中文）
  function shareErrorText(e) {
    const msg = (e && (e.message || e.name)) || '';
    if (/notsupported|not supported|unsupported/i.test(msg)) return t('当前环境不支持屏幕/音频共享');
    if (/notreadable|could not start audio|audio source/i.test(msg)) return t('系统音频捕获不可用，请检查默认播放设备');
    if (/notallowed|permission|denied/i.test(msg)) return t('已取消共享');
    return msg;
  }

  async function toggleScreenShare() {
    if (state.screenSharing) {
      if (window.NevoMedia) window.NevoMedia.stopScreenShare();
      state.screenSharing = false;
      // 屏幕共享附带的系统音频一并停止
      if (state.screenShareAudio) {
        state.screenShareAudio = false;
        if (window.NevoMedia) window.NevoMedia.stopAudioShare();
        state.audioSharing = false;
      }
      await sendCommand('screen_share_stop', { channel_id: state.currentChannelId });
      updateShareButtons();
      toast(t('屏幕共享') + ' OFF', 'info');
    } else {
      if (!state.inChannel) { toast(t('请先加入频道'), 'info', 2000); return; }
      try {
        if (window.NevoMedia) await window.NevoMedia.startScreenShare();
        state.screenSharing = true;
        // 用户在源选择浮层勾选了"同时共享系统音频"：
        // 本机 Chromium loopback 不可用，统一走网关 WASAPI 捕获回退；
        // 音频启动失败不阻断屏幕共享（画面照常，仅提示）
        if (state.pendingShareAudio) {
          state.pendingShareAudio = false;
          try {
            if (window.NevoMedia) await window.NevoMedia.startGatewayLoopbackShare();
            state.screenShareAudio = true;
            state.audioSharing = true;
          } catch (e2) {
            console.error('[APP] System audio share failed:', e2);
            toast(t('音频共享') + ': ' + shareErrorText(e2), 'error');
          }
        }
        await sendCommand('screen_share_start', {
          channel_id: state.currentChannelId,
          source_type: 0, source_title: 'Screen',
          width: 1920, height: 1080, fps: 15,
        });
        updateShareButtons();
        toast(t('屏幕共享') + ' ON', 'success');
      } catch (e) {
        state.pendingShareAudio = false;
        toast(t('屏幕共享') + ': ' + shareErrorText(e), 'error');
      }
    }
  }

  async function toggleAudioShare() {
    if (state.audioSharing) {
      if (window.NevoMedia) window.NevoMedia.stopAudioShare();
      state.audioSharing = false;
      state.screenShareAudio = false; // 若是屏幕共享附带的系统音频，一并复位标记
      updateShareButtons();
      toast(t('音频共享') + ' OFF', 'info');
    } else {
      if (!state.inChannel) { toast(t('请先加入频道'), 'info', 2000); return; }
      if (state.screenSharing) {
        toast(t('屏幕共享已开启，请先停止屏幕共享或直接勾选共享音频'), 'info', 3500);
        return;
      }
      try {
        if (window.NevoMedia) await window.NevoMedia.startAudioShare();
        state.audioSharing = true;
        updateShareButtons();
        toast(t('音频共享') + ' ON', 'success');
      } catch (e) {
        toast(t('音频共享') + ': ' + shareErrorText(e), 'error');
      }
    }
  }

  function handleScreenShareState(data) {
    if (data.is_sharing) {
      toast(`${data.source_title || t('屏幕共享')}`, 'info');
    } else {
      // 对方停止共享：移除其频道共享浮窗（若已渲染）
      if (window.NevoMedia && data.user_id) {
        window.NevoMedia.removeShareTarget(Number(data.user_id));
      }
      if (state.shareLobbyActive) { renderShareLobbyGrid(); updateShareLobbySubtitle(); }
      updateShareEntryBadge();
    }
  }

  // ============================================================
  // 显示源选择浮层（Electron 屏幕/音频共享）
  // 主进程枚举屏幕/窗口后推送至此，用户点击后回传选择结果
  // ============================================================

  function showSourcePicker(sources) {
    const overlay = $('source-picker-overlay');
    const grid = $('sp-grid');
    if (!overlay || !grid) return;
    grid.innerHTML = '';
    const all = sources || [];
    const items = all.filter(s => s.isScreen).concat(all.filter(s => !s.isScreen));
    if (items.length === 0) {
      toast(t('未找到可共享的屏幕或窗口'), 'error');
      return;
    }
    for (const src of items) {
      const item = el('div', { class: 'sp-item', 'data-source-id': src.id }, [
        src.thumbnail
          ? el('img', { class: 'sp-thumb', src: src.thumbnail, alt: '' })
          : el('div', { class: 'sp-thumb sp-thumb-empty' }, '🖥'),
        el('span', { class: 'sp-name' }, src.name),
      ]);
      item.addEventListener('click', () => {
        const withAudio = $('sp-audio-check') ? $('sp-audio-check').checked : false;
        // 屏幕共享勾选"同时共享系统音频"：暂存标记，getDisplayMedia 成功后走网关回退
        state.pendingShareAudio = withAudio;
        hideSourcePicker();
        if (window.electronAPI && window.electronAPI.selectDisplaySource) {
          window.electronAPI.selectDisplaySource(src.id, withAudio);
        }
      });
      grid.appendChild(item);
    }
    overlay.style.display = 'flex';
  }

  function hideSourcePicker() {
    const overlay = $('source-picker-overlay');
    if (overlay) overlay.style.display = 'none';
  }

  // ============================================================
  // Share Lobby（共享大厅：频道内屏幕/音频共享集中展示）
  // 屏幕共享画面 tile 由 media.js 渲染进大厅网格；
  // 音频共享者以状态卡展示（无画面）；自己共享时显示本地状态卡。
  // ============================================================

  let shareLobbyTimer = null;

  function enterShareLobby() {
    if (!state.inChannel) { toast(t('请先加入频道'), 'info', 2000); return; }
    state.shareLobbyActive = true;
    showPage('page-share-lobby');
    if (window.NevoMedia) window.NevoMedia.setShareLobbyGrid($('share-lobby-grid'));
    updateShareLobbySubtitle();
    updateShareEntryBadge();
    renderShareLobbyGrid();
    updateShareButtons();
    startShareLobbyTimer();
  }

  function leaveShareLobby() {
    state.shareLobbyActive = false;
    stopShareLobbyTimer();
    if (window.NevoMedia) window.NevoMedia.setShareLobbyGrid(null);
    showPage('page-main');
    updateShareEntryBadge();
  }

  function updateShareLobbySubtitle() {
    const sub = $('share-lobby-subtitle');
    if (!sub) return;
    const media = window.NevoMedia;
    const screenN = (media ? media.state.shareTargets.size : 0) + (state.screenSharing ? 1 : 0);
    const audioN = (media ? media.state.audioShareUsers.size : 0) + (state.audioSharing ? 1 : 0);
    sub.textContent = state.inChannel
      ? `${t('语音频道')} / ${state.currentChannelName || '—'} · ${t('正在共享')} ${screenN + audioN} ${t('人')}`
      : '—';
  }

  function updateShareEntryBadge() {
    const badge = $('share-lobby-entry-badge');
    if (!badge) return;
    if (state.inChannel) {
      const media = window.NevoMedia;
      const n = (media ? media.state.shareTargets.size : 0) + (media ? media.state.audioShareUsers.size : 0)
        + (state.screenSharing ? 1 : 0) + (state.audioSharing ? 1 : 0);
      badge.textContent = n;
      badge.style.display = n > 0 ? 'flex' : 'none';
    } else {
      badge.style.display = 'none';
    }
  }

  function renderShareLobbyGrid() {
    const grid = $('share-lobby-grid');
    if (!grid) return;
    const now = Date.now();
    const media = window.NevoMedia;
    // 1) 移除已停止共享的音频卡（2.5s 无帧视为停止）
    for (const card of grid.querySelectorAll('.share-lobby-audio-card')) {
      const uid = Number(card.dataset.userId);
      const t = media ? media.state.audioShareUsers.get(uid) : null;
      if (!t || now - t > 2500) card.remove();
    }
    // 2) 为活跃的远端音频共享者添加状态卡
    if (media) {
      for (const [uid, t] of media.state.audioShareUsers) {
        if (now - t > 2500) continue;
        if (grid.querySelector(`.share-lobby-audio-card[data-user-id="${uid}"]`)) continue;
        const user = state.channelUsers.find(u => Number(u.id) === uid);
        const name = (user && user.username) || '#' + uid;
        const card = el('div', { class: 'share-lobby-audio-card', 'data-user-id': uid }, [
          el('div', { class: 'slac-icon' }, [audioShareIconSvg()]),
          el('div', { class: 'slac-name' }, name),
          el('div', { class: 'slac-tag' }, t('正在共享音频')),
          el('div', { class: 'slac-eq' }, [0, 1, 2, 3].map(() => el('div', { class: 'bar' }))),
        ]);
        grid.appendChild(card);
      }
    }
    // 3) 自己的状态卡（服务器不回发自己的帧，本地展示）
    updateShareLobbySelfCard();
  }

  function updateShareLobbySelfCard() {
    const grid = $('share-lobby-grid');
    if (!grid) return;
    let selfCard = grid.querySelector('.share-lobby-self-card');
    const sharing = state.screenSharing || state.audioSharing;
    if (!sharing) {
      if (selfCard) selfCard.remove();
      return;
    }
    if (!selfCard) {
      selfCard = el('div', { class: 'share-lobby-self-card' }, [
        el('div', { class: 'slsc-icon' }, [shareScreenIconSvg()]),
        el('div', { class: 'slsc-name' }, state.username),
      ]);
      grid.appendChild(selfCard);
    }
    const tag = selfCard.querySelector('.slsc-tag');
    if (!tag) selfCard.appendChild(el('div', { class: 'slsc-tag' }, ''));
    selfCard.querySelector('.slsc-tag').textContent = state.screenSharing ? t('你正在共享屏幕') : t('你正在共享音频');
  }

  function startShareLobbyTimer() {
    if (shareLobbyTimer) return;
    shareLobbyTimer = setInterval(() => {
      if (!state.shareLobbyActive) return;
      renderShareLobbyGrid();
      updateShareLobbySubtitle();
      updateShareEntryBadge();
    }, 1000);
  }

  function stopShareLobbyTimer() {
    if (shareLobbyTimer) { clearInterval(shareLobbyTimer); shareLobbyTimer = null; }
  }

  function audioShareIconSvg() {
    const ns = 'http://www.w3.org/2000/svg';
    const svg = document.createElementNS(ns, 'svg');
    svg.setAttribute('width', '26'); svg.setAttribute('height', '26');
    svg.setAttribute('viewBox', '0 0 24 24'); svg.setAttribute('fill', 'none');
    svg.setAttribute('stroke', 'currentColor'); svg.setAttribute('stroke-width', '2');
    svg.setAttribute('stroke-linecap', 'round'); svg.setAttribute('stroke-linejoin', 'round');
    svg.innerHTML = `<path d="M9 18V5l12-2v13"/><circle cx="6" cy="18" r="3"/><circle cx="18" cy="16" r="3"/>`;
    return svg;
  }

  function shareScreenIconSvg() {
    const ns = 'http://www.w3.org/2000/svg';
    const svg = document.createElementNS(ns, 'svg');
    svg.setAttribute('width', '26'); svg.setAttribute('height', '26');
    svg.setAttribute('viewBox', '0 0 24 24'); svg.setAttribute('fill', 'none');
    svg.setAttribute('stroke', 'currentColor'); svg.setAttribute('stroke-width', '2');
    svg.setAttribute('stroke-linecap', 'round'); svg.setAttribute('stroke-linejoin', 'round');
    svg.innerHTML = `<rect x="2" y="3" width="20" height="14" rx="2"/><line x1="8" y1="21" x2="16" y2="21"/><line x1="12" y1="17" x2="12" y2="21"/><polygon points="10 9 16 12 10 15 10 9"/>`;
    return svg;
  }

  // media.js 收到远端音频共享帧时通知（刷新大厅与入口徽章）
  window.NevoApp.onAudioShareActivity = () => {
    updateShareEntryBadge();
    if (state.shareLobbyActive) { renderShareLobbyGrid(); updateShareLobbySubtitle(); }
  };

  // ============================================================
  // Actions
  // ============================================================
  // 连接到服务器（Discord 式：弹窗提交或左栏图标直连共用）
  async function connectToServer({ host, port, username, password }) {
    const resp = await sendCommand('login', { host, port, username, password });
    if (!resp.ok) return resp;
    state.username = resp.username || username;
    state.userId = resp.user_id || 0;
    state.isAdmin = resp.is_admin || false;
    state.connected = true;
    state.activeServerKey = serverKey(host, port);
    // 记录网关下发的真实服务器名（左栏 tooltip 用），并持久化
    upsertSavedServer({ host, port, username, password, name: state.serverName });
    syncCurrentChannel();
    renderRailServers();
    updateMyStatus();
    showPage('page-main');
    toast(`${t('已连接')} ${state.username}`, 'success');
    addSystemMessage(t('欢迎来到 NEVO 服务器'));
    if (getSetting('msg_sound', true) && window.NevoMedia) window.NevoMedia.playSound('connect');
    if (getSetting('desktop_notify', false) && window.NevoMedia) window.NevoMedia.requestNotificationPermission();
    return resp;
  }

  // 添加服务器弹窗提交
  async function doAddServerLogin() {
    const host = $('add-host').value.trim() || '127.0.0.1';
    const port = parseInt($('add-port').value.trim() || '24430', 10);
    const username = $('add-username').value.trim();
    const password = $('add-password').value;
    const errBox = $('add-server-error');
    errBox.classList.remove('show');
    if (!username) { errBox.textContent = t('请输入用户名'); errBox.classList.add('show'); return; }
    const btn = $('add-server-submit');
    btn.disabled = true; btn.textContent = t('连接中...');
    try {
      const resp = await connectToServer({ host, port, username, password });
      if (resp.ok) {
        closeAddServerModal();
      } else {
        errBox.textContent = resp.error || t('连接失败');
        errBox.classList.add('show');
        toast(resp.error || t('连接失败'), 'error');
      }
    } catch (err) {
      console.error('[LOGIN] Error:', err);
      toast('Login error: ' + err.message, 'error');
    } finally {
      btn.disabled = false; btn.textContent = t('连接');
    }
  }

  function openAddServerModal() {
    $('add-server-error').classList.remove('show');
    $('add-server-overlay').classList.add('show');
    setTimeout(() => $('add-username').focus(), 50);
  }
  function closeAddServerModal() {
    $('add-server-overlay').classList.remove('show');
  }

  async function joinChannel(channelId) {
    const resp = await sendCommand('join_channel', { channel_id: channelId });
    if (resp.ok) {
      state.currentChannelId = channelId;
      state.currentChannelName = resp.channel_name || '';
      $('messages').innerHTML = '';
      addSystemMessage(`${t('已加入')} #${state.currentChannelName}`);
      const ch = state.channels.find(c => c.id === channelId);
      if (ch) { state.channelUsers = ch.users || []; renderVoiceUsers(); }
      updateMyStatus();
      renderChannelList();
      // Play join channel sound effect
      playSoundEffect('/sounds/join_channel.mp3');
      // Start voice engine
      await startVoiceEngine();
    } else {
      toast(resp.error || t('加入频道失败'), 'error');
    }
  }

  async function leaveChannel() {
    stopVoiceEngine();
    if (state.audioSharing) { if (window.NevoMedia) window.NevoMedia.stopAudioShare(); state.audioSharing = false; }
    if (state.screenSharing) { if (window.NevoMedia) window.NevoMedia.stopScreenShare(); state.screenSharing = false; }
    if (window.NevoMedia) window.NevoMedia.clearShareTargets();
    updateShareButtons();
    if (state.videoLobbyActive) leaveVideoLobby();
    if (state.shareLobbyActive) leaveShareLobby();
    await sendCommand('leave_channel');
    state.currentChannelId = 0;
    state.currentChannelName = '';
    state.channelUsers = [];
    state.inChannel = false;
    $('chat-input').disabled = true;
    renderVoiceUsers();
    updateMyStatus();
    renderChannelList();
    toast(t('已离开频道'), 'info');
  }

  async function sendChat() {
    const input = $('chat-input');
    const text = input.value.trim();
    if (!text) return;
    input.value = '';
    await sendCommand('send_chat', { text, channel_id: state.currentChannelId });
    input.focus();
  }

  async function toggleMute() {
    state.isMuted = !state.isMuted;
    await sendCommand('toggle_mute', { muted: state.isMuted });
    updateMyStatus();
    renderVoiceUsers();
    updateLobbyMicUI();
    toast(state.isMuted ? t('已静音') : t('已取消静音'), 'info', 1500);
  }

  async function toggleDeafen() {
    state.isDeafened = !state.isDeafened;
    if (state.isDeafened) state.isMuted = true;
    await sendCommand('toggle_deafen', { deafened: state.isDeafened });
    updateMyStatus();
    renderVoiceUsers();
    toast(state.isDeafened ? t('已关闭音频') : t('已恢复音频'), 'info', 1500);
  }

  async function acceptVideoCall() {
    $('incoming-call-overlay').classList.remove('show');
    const resp = await sendCommand('accept_video_call', { call_id: state.incomingCallId });
    if (!resp.ok) toast(resp.error || t('接听失败'), 'error');
  }

  async function rejectVideoCall() {
    $('incoming-call-overlay').classList.remove('show');
    await sendCommand('reject_video_call', { call_id: state.incomingCallId });
    toast(t('已拒绝通话'), 'info');
  }

  async function hangupVideoCall() {
    if (state.currentCallId) await sendCommand('hangup_video_call', { call_id: state.currentCallId });
    stopVideoCallMedia();
    state.videoCallActive = false;
    state.currentCallId = 0;
    if (state.callTimerInterval) { clearInterval(state.callTimerInterval); state.callTimerInterval = null; }
    showPage('page-main');
  }

  // ============================================================
  // Video Lobby（类 Teams 会议页：多人视频大厅）
  // 摄像头由个人自行打开，打开后视频经服务器按频道广播，
  // 大厅内所有成员都能看到。进入大厅不自动开摄像头。
  // ============================================================

  function enterVideoLobby() {
    if (!state.inChannel) { toast(t('请先加入频道'), 'info', 2000); return; }
    state.videoLobbyActive = true;
    showPage('page-video-lobby');
    if (window.NevoMedia) window.NevoMedia.clearLobbyVideoTargets();
    updateLobbySubtitle();
    updateLobbyEntryBadge();
    updateLobbyMicUI();
    renderLobbyGrid();
    updateLobbyCamUI();
  }

  function leaveVideoLobby() {
    stopLobbyCamera();
    state.videoLobbyActive = false;
    if (window.NevoMedia) window.NevoMedia.clearLobbyVideoTargets();
    showPage('page-main');
    updateLobbyEntryBadge();
  }

  function updateLobbySubtitle() {
    const sub = $('lobby-subtitle');
    if (!sub) return;
    sub.textContent = state.inChannel
      ? `${t('语音频道')} / ${state.currentChannelName || '—'} · ${state.channelUsers.length} ${t('人')}`
      : '—';
  }

  function updateLobbyEntryBadge() {
    const badge = $('lobby-entry-badge');
    if (!badge) return;
    if (state.inChannel) {
      badge.textContent = state.channelUsers.length;
      badge.style.display = 'flex';
    } else {
      badge.style.display = 'none';
    }
  }

  function renderLobbyGrid() {
    const grid = $('lobby-grid');
    if (!grid) return;
    grid.innerHTML = '';
    if (window.NevoMedia) window.NevoMedia.clearLobbyVideoTargets();
    if (state.channelUsers.length === 0) {
      grid.innerHTML = `<div class="lobby-empty">${t('当前频道暂无成员')}</div>`;
      return;
    }
    for (const user of state.channelUsers) {
      const isMe = user.id === state.userId;
      const tile = el('div', { class: `lobby-tile ${isMe ? 'is-me' : ''}`, 'data-lobby-uid': user.id });
      // 头像占位（摄像头未开启时显示）
      tile.appendChild(el('div', { class: 'lobby-tile-placeholder' }, [
        el('div', { class: `lobby-tile-avatar ${getAvatarColor(user.username)}` }, getInitials(user.username)),
      ]));
      // 视频层：自己用 <video> 本地预览（镜像），他人用 <canvas> 接收远端解码画面
      if (isMe) {
        const videoEl = el('video', { autoplay: true, muted: true, playsinline: true, class: 'lobby-tile-video' });
        videoEl.style.display = 'none';
        tile.appendChild(videoEl);
        if (state.lobbyCamOn && state.localStream) {
          videoEl.srcObject = state.localStream;
          videoEl.style.display = 'block';
          tile.querySelector('.lobby-tile-placeholder').style.display = 'none';
        }
      } else {
        const canvas = el('canvas', { class: 'lobby-tile-video' });
        canvas.style.display = 'none';
        tile.appendChild(canvas);
        if (window.NevoMedia) window.NevoMedia.setLobbyVideoTarget(user.id, canvas);
      }
      // 底部名字条
      const namebar = el('div', { class: 'lobby-tile-namebar' }, [
        el('span', { class: 'lobby-tile-name' }, user.username + (isMe ? ` (${t('我')})` : '')),
      ]);
      if (isMe) {
        namebar.appendChild(el('span', { class: 'lobby-tile-tag' }, state.lobbyCamOn ? t('摄像头已开') : t('摄像头未开启')));
      }
      tile.appendChild(namebar);
      grid.appendChild(tile);
    }
  }

  async function toggleLobbyCamera() {
    if (state.lobbyCamOn) stopLobbyCamera();
    else await startLobbyCamera();
    updateLobbyCamUI();
  }

  async function startLobbyCamera() {
    try {
      // 先打开本地摄像头预览（复用 PiP 流程），再启动编码广播（复用同一流，避免二次请求权限）
      await startLocalCamera();
      const cameraId = getSetting('camera_device', '');
      const res = getSetting('resolution', '1280x720');
      const [w, h] = res.split('x').map(Number);
      const fps = parseInt(getSetting('fps', '30'), 10);
      await window.NevoMedia.startVideo(cameraId, w || 640, h || 480, fps, state.localStream);
      state.lobbyCamOn = true;
      updateSelfTileVideo();
    } catch (e) {
      console.error('[APP] Failed to start lobby camera:', e);
      state.lobbyCamOn = false;
      toast(t('无法访问摄像头') + ': ' + (e.message || e.name), 'error');
    }
  }

  function stopLobbyCamera() {
    if (window.NevoMedia) window.NevoMedia.stopVideo();
    stopLocalCamera();
    state.lobbyCamOn = false;
    updateSelfTileVideo();
  }

  // 同步自己格子的画面层：开摄像头 → 显示本地 <video>；关 → 恢复头像占位
  function updateSelfTileVideo() {
    const selfTile = document.querySelector(`.lobby-tile[data-lobby-uid="${state.userId}"]`);
    if (!selfTile) return;
    const ph = selfTile.querySelector('.lobby-tile-placeholder');
    const videoEl = selfTile.querySelector('.lobby-tile-video');
    const tag = selfTile.querySelector('.lobby-tile-tag');
    if (state.lobbyCamOn && state.localStream && videoEl) {
      videoEl.srcObject = state.localStream;
      videoEl.style.display = 'block';
      if (ph) ph.style.display = 'none';
    } else if (videoEl) {
      videoEl.srcObject = null;
      videoEl.style.display = 'none';
      if (ph) ph.style.display = 'flex';
    }
    if (tag) tag.textContent = state.lobbyCamOn ? t('摄像头已开') : t('摄像头未开启');
  }

  function updateLobbyCamUI() {
    const btn = $('lobby-cam');
    if (!btn) return;
    btn.classList.toggle('active', state.lobbyCamOn);
    btn.classList.toggle('inactive', !state.lobbyCamOn);
  }

  function updateLobbyMicUI() {
    const btn = $('lobby-mic');
    if (!btn) return;
    btn.classList.toggle('active', !state.isMuted);
    btn.classList.toggle('inactive', state.isMuted);
  }

  async function disconnect() {
    stopVoiceEngine();
    if (state.audioSharing) { if (window.NevoMedia) window.NevoMedia.stopAudioShare(); state.audioSharing = false; }
    if (state.screenSharing) { if (window.NevoMedia) window.NevoMedia.stopScreenShare(); state.screenSharing = false; }
    if (window.NevoMedia) window.NevoMedia.clearShareTargets();
    updateShareButtons();
    if (state.videoLobbyActive) leaveVideoLobby();
    if (state.shareLobbyActive) leaveShareLobby();
    await sendCommand('disconnect');
    state.connected = false;
    state.inChannel = false;
    state.channels = [];
    state.channelUsers = [];
    resetDisconnectedUI();
    if (getSetting('msg_sound', true) && window.NevoMedia) window.NevoMedia.playSound('disconnect');
  }

  // 断开后回到主界面（不跳登录页）：清空频道/消息，左栏取消高亮，
  // 用户可点击左栏服务器图标直连或 "+" 添加新服务器
  function resetDisconnectedUI() {
    state.activeServerKey = null;
    state.currentChannelId = 0;
    state.currentChannelName = '';
    state.channels = [];
    state.channelUsers = [];
    const channelList = $('channel-list');
    if (channelList) channelList.innerHTML = '';
    const messages = $('messages');
    if (messages) messages.innerHTML = '';
    const chatInput = $('chat-input');
    if (chatInput) chatInput.disabled = true;
    renderVoiceUsers();
    renderRailServers();
    updateMyStatus();
    showPage('page-main');
  }

  // ============================================================
  // Discord 式服务器栏（左栏图标直连）
  // ============================================================
  const SERVERS_KEY = 'nevo_servers';

  function serverKey(host, port) { return host + ':' + port; }

  function loadSavedServers() {
    try {
      const data = JSON.parse(localStorage.getItem(SERVERS_KEY) || '{}');
      state.serverFavorites = data.favorites || [];
      state.serverRecent = data.recent || [];
    } catch (_) { state.serverFavorites = []; state.serverRecent = []; }
  }

  function saveSavedServers() {
    try {
      localStorage.setItem(SERVERS_KEY, JSON.stringify({
        favorites: state.serverFavorites, recent: state.serverRecent,
      }));
    } catch (_) {}
  }

  // 新增/更新服务器（按 host:port 去重，保留用户改过的名称）。
  // 注意：密码保存在本机 localStorage 以支持左栏一键直连（桌面本地应用场景）。
  function upsertSavedServer({ host, port, username, password, name }) {
    const key = serverKey(host, port);
    const existing = state.serverFavorites.find(f => serverKey(f.host, f.port) === key);
    if (existing) {
      existing.username = username;
      if (password) existing.password = password;
      if (name && (!existing.name || existing.name === 'NEVO Server')) existing.name = name;
    } else {
      state.serverFavorites.push({ host, port, username, password, name: name || '' });
    }
    saveSavedServers();
  }

  function removeSavedServer(key) {
    state.serverFavorites = state.serverFavorites.filter(f => serverKey(f.host, f.port) !== key);
    saveSavedServers();
  }

  function renderRailServers() {
    const box = $('rail-servers');
    if (!box) return;
    box.innerHTML = '';
    state.serverFavorites.forEach(s => {
      const key = serverKey(s.host, s.port);
      const active = key === state.activeServerKey;
      // 网关不会下发服务器名，默认名无区分度 → tooltip 直接用 host:port
      const label = (s.name && s.name !== 'NEVO Server') ? s.name : key;
      const item = el('div', {
        class: 'rail-item rail-server' + (active ? ' active' : ''),
        title: label,
      }, getInitials(label));
      if (active) item.appendChild(el('span', { class: 'rs-dot' }));
      item.addEventListener('click', () => onRailServerClick(s));
      // 右键删除该服务器（连同保存的凭据）
      item.addEventListener('contextmenu', (e) => {
        e.preventDefault();
        if (confirm(t('确定要删除服务器 {0} 吗？', label))) {
          if (active) { disconnect(); }
          removeSavedServer(key);
          renderRailServers();
        }
      });
      box.appendChild(item);
    });
  }

  async function onRailServerClick(s) {
    const key = serverKey(s.host, s.port);
    if (state.connected && key === state.activeServerKey) {
      toast(`${t('已连接')} ${s.name || key}`, 'info', 2000);
      return;
    }
    if (state.connected) {
      // Discord 式直接切换：断开当前服务器后直连目标
      await disconnect();
    }
    const resp = await connectToServer({
      host: s.host, port: s.port,
      username: s.username || '', password: s.password || '',
    });
    if (!resp.ok) toast(resp.error || t('连接失败'), 'error');
  }

  // ============================================================
  // Theme switching
  // ============================================================
  function applyTheme(theme) {
    const root = document.documentElement;
    if (theme === 'auto') {
      const prefersDark = window.matchMedia('(prefers-color-scheme: dark)').matches;
      root.setAttribute('data-theme', prefersDark ? 'dark' : 'light');
    } else {
      root.setAttribute('data-theme', theme);
    }
  }

  // ============================================================
  // Settings persistence
  // ============================================================
  const SETTINGS_KEY = 'nevo_settings_v1';
  const persistedSettings = loadSettings();

  function loadSettings() { try { return JSON.parse(localStorage.getItem(SETTINGS_KEY) || '{}'); } catch (_) { return {}; } }
  function saveSetting(key, value) { persistedSettings[key] = value; try { localStorage.setItem(SETTINGS_KEY, JSON.stringify(persistedSettings)); } catch (_) {} }
  function getSetting(key, fallback) { const v = persistedSettings[key]; return v === undefined ? fallback : v; }

  // 供 media.js 读取输出音量等设置
  window.NevoApp.getSetting = getSetting;

  function applyStoredSettingsToUI() {
    const fpsSel = $('setting-fps');
    if (fpsSel && getSetting('fps', null) !== null) fpsSel.value = String(getSetting('fps', '30'));
    const resSel = $('setting-resolution');
    if (resSel && getSetting('resolution', null) !== null) resSel.value = getSetting('resolution', '1280x720');
    const volSlider = $('setting-output-volume');
    if (volSlider && getSetting('output_volume', null) !== null) volSlider.value = String(getSetting('output_volume', '100'));
    const themeSel = $('setting-theme');
    if (themeSel) themeSel.value = getSetting('theme', 'dark');
    const langSel = $('setting-language');
    if (langSel && window.NevoI18n) langSel.value = window.NevoI18n.getLanguage() || 'zh_CN';
    const modeSel = $('setting-input-mode');
    if (modeSel) modeSel.value = getSetting('input_mode', 'continuous');
    const pttKeyInput = $('setting-ptt-key');
    if (pttKeyInput) pttKeyInput.value = getSetting('ptt_key_label', '') || '';
    const vadSlider = $('setting-vad-sensitivity');
    if (vadSlider && getSetting('vad_sensitivity', null) !== null) vadSlider.value = String(getSetting('vad_sensitivity', '30'));
    // 屏幕共享设置回填
    const sRes = $('setting-share-resolution');
    if (sRes && getSetting('screen_share_resolution', null) !== null) sRes.value = getSetting('screen_share_resolution', 'native');
    const sFps = $('setting-share-fps');
    if (sFps && getSetting('screen_share_fps', null) !== null) sFps.value = String(getSetting('screen_share_fps', '15'));
    const sBit = $('setting-share-bitrate');
    if (sBit && getSetting('screen_share_bitrate', null) !== null) sBit.value = String(getSetting('screen_share_bitrate', '2000000'));
    // Restore toggles
    document.querySelectorAll('.toggle[data-setting]').forEach(toggle => {
      const name = toggle.dataset.setting;
      const stored = getSetting(name, null);
      if (stored !== null) toggle.classList.toggle('on', !!stored);
    });
    // 默认开启自动检测（若未设置过）
    const autoCheck = document.querySelector('.toggle[data-setting="auto_check_update"]');
    if (autoCheck && getSetting('auto_check_update', null) === null) {
      autoCheck.classList.add('on');
      saveSetting('auto_check_update', true);
    }
  }

  function getVideoConstraints() {
    const resEl = $('setting-resolution');
    const res = (resEl && resEl.value) || getSetting('resolution', '1280x720');
    const fpsEl = $('setting-fps');
    const fps = parseInt((fpsEl && fpsEl.value) || String(getSetting('fps', '30')), 10);
    const [w, h] = res.split('x').map(Number);
    const constraints = { width: { ideal: w || 1280 }, height: { ideal: h || 720 } };
    if (fps) constraints.frameRate = { ideal: fps };
    const savedCamera = getSetting('camera_device', '');
    if (savedCamera) constraints.deviceId = { exact: savedCamera };
    return constraints;
  }

  // ============================================================
  // PTT key capture
  // ============================================================
  function startPTTKeyCapture() {
    state.capturingPTTKey = true;
    const input = $('setting-ptt-key');
    input.value = t('按下按键...');
    input.focus();
  }

  function handlePTTKeyCapture(e) {
    if (!state.capturingPTTKey) return;
    e.preventDefault();
    e.stopPropagation();
    if (e.key === 'Escape') {
      state.capturingPTTKey = false;
      $('setting-ptt-key').value = getSetting('ptt_key_label', '') || '';
      return;
    }
    const keyLabel = e.key === ' ' ? 'Space' : e.key;
    state.pttKey = e.code;
    saveSetting('ptt_key', e.code);
    saveSetting('ptt_key_label', keyLabel);
    $('setting-ptt-key').value = keyLabel;
    state.capturingPTTKey = false;
  }

  // ============================================================
  // Device Management & Settings Testing
  // ============================================================
  const deviceState = {
    micStream: null, micAudioContext: null, micAnalyser: null, micRafId: null, micActive: false,
    cameraStream: null, cameraActive: false,
    selectedInputId: '', selectedOutputId: '', selectedCameraId: '',
  };

  let deviceListenerRegistered = false;

  async function enumerateMediaDevices() {
    if (!navigator.mediaDevices || !navigator.mediaDevices.enumerateDevices) return;
    let devices = [];
    try { devices = await navigator.mediaDevices.enumerateDevices(); } catch (err) { return; }
    fillDeviceSelect('setting-input-device', devices.filter(d => d.kind === 'audioinput'), t('麦克风'));
    fillDeviceSelect('setting-output-device', devices.filter(d => d.kind === 'audiooutput'), t('扬声器'));
    fillDeviceSelect('setting-camera', devices.filter(d => d.kind === 'videoinput'), t('摄像头'));
    // 只注册一次监听，避免重复调用 enumerateMediaDevices 时堆积监听器
    if (!deviceListenerRegistered) {
      navigator.mediaDevices.addEventListener('devicechange', enumerateMediaDevices);
      deviceListenerRegistered = true;
    }
  }

  function sanitizeDeviceLabel(label) {
    if (!label) return '';
    return label.replace(/\s*\([0-9a-fA-F]{4}:[0-9a-fA-F]{4}\)\s*$/g, '').trim();
  }

  function fillDeviceSelect(selectId, devices, defaultLabel) {
    const sel = $(selectId);
    if (!sel) return;
    const key = selectId === 'setting-input-device' ? 'selectedInputId' : selectId === 'setting-output-device' ? 'selectedOutputId' : 'selectedCameraId';
    const prevValue = sel.value || deviceState[key];
    sel.innerHTML = '';
    const defaultOpt = document.createElement('option');
    defaultOpt.value = '';
    defaultOpt.textContent = `${t('默认')}${defaultLabel}`;
    sel.appendChild(defaultOpt);
    devices.forEach((d, i) => {
      const opt = document.createElement('option');
      opt.value = d.deviceId;
      opt.textContent = sanitizeDeviceLabel(d.label) || `${defaultLabel} ${i + 1}`;
      sel.appendChild(opt);
    });
    if (prevValue && [...sel.options].some(o => o.value === prevValue)) sel.value = prevValue;
  }

  async function startMicTest() {
    const btn = $('btn-test-mic');
    if (deviceState.micActive) { stopMicTest(); return; }
    const constraints = {
      audio: {
        deviceId: deviceState.selectedInputId ? { exact: deviceState.selectedInputId } : undefined,
        echoCancellation: getToggleSetting('echo_cancellation'),
        autoGainControl: getToggleSetting('auto_gain'),
        noiseSuppression: true,
      },
    };
    try { deviceState.micStream = await navigator.mediaDevices.getUserMedia(constraints); }
    catch (err) { toast(t('无法访问麦克风') + ': ' + (err.message || err.name), 'error'); return; }
    deviceState.micAudioContext = new (window.AudioContext || window.webkitAudioContext)();
    const source = deviceState.micAudioContext.createMediaStreamSource(deviceState.micStream);
    deviceState.micAnalyser = deviceState.micAudioContext.createAnalyser();
    deviceState.micAnalyser.fftSize = 256;
    deviceState.micAnalyser.smoothingTimeConstant = 0.6;
    source.connect(deviceState.micAnalyser);
    deviceState.micActive = true;
    btn.textContent = t('停止测试'); btn.classList.add('active');
    const dataArr = new Uint8Array(deviceState.micAnalyser.frequencyBinCount);
    const meterBar = $('mic-meter-bar');
    const tick = () => {
      if (!deviceState.micActive) return;
      deviceState.micAnalyser.getByteFrequencyData(dataArr);
      let sum = 0;
      for (let i = 0; i < dataArr.length; i++) sum += dataArr[i];
      const avg = sum / dataArr.length;
      const pct = Math.min(100, (avg / 128) * 100);
      meterBar.style.width = pct + '%';
      deviceState.micRafId = requestAnimationFrame(tick);
    };
    tick();
  }

  function stopMicTest() {
    deviceState.micActive = false;
    if (deviceState.micRafId) cancelAnimationFrame(deviceState.micRafId);
    deviceState.micRafId = null;
    if (deviceState.micStream) { deviceState.micStream.getTracks().forEach(t => t.stop()); deviceState.micStream = null; }
    if (deviceState.micAudioContext) { try { deviceState.micAudioContext.close(); } catch (_) {} deviceState.micAudioContext = null; }
    deviceState.micAnalyser = null;
    const btn = $('btn-test-mic');
    if (btn) { btn.textContent = t('测试麦克风'); btn.classList.remove('active'); }
    const meterBar = $('mic-meter-bar');
    if (meterBar) meterBar.style.width = '0%';
  }

  function playSpeakerTest() {
    const btn = $('btn-test-speaker');
    const volEl = $('setting-output-volume');
    const volume = parseInt((volEl && volEl.value) || '100', 10) / 100;
    const audioCtx = new (window.AudioContext || window.webkitAudioContext)();
    const notes = [{ freq: 440, start: 0, dur: 0.15 }, { freq: 660, start: 0.2, dur: 0.15 }, { freq: 880, start: 0.4, dur: 0.25 }];
    const dest = audioCtx.createGain();
    dest.gain.value = volume;
    dest.connect(audioCtx.destination);
    notes.forEach(n => {
      const osc = audioCtx.createOscillator();
      osc.type = 'sine'; osc.frequency.value = n.freq;
      const gain = audioCtx.createGain();
      gain.gain.setValueAtTime(0, audioCtx.currentTime + n.start);
      gain.gain.linearRampToValueAtTime(0.3, audioCtx.currentTime + n.start + 0.02);
      gain.gain.linearRampToValueAtTime(0, audioCtx.currentTime + n.start + n.dur);
      osc.connect(gain); gain.connect(dest);
      osc.start(audioCtx.currentTime + n.start);
      osc.stop(audioCtx.currentTime + n.start + n.dur);
    });
    btn.classList.add('active'); btn.textContent = t('播放中...');
    setTimeout(() => { btn.classList.remove('active'); btn.textContent = t('测试扬声器'); try { audioCtx.close(); } catch (_) {} }, 800);
  }

  async function toggleCameraTest() {
    if (deviceState.cameraActive) { stopCameraTest(); return; }
    const btn = $('btn-test-camera');
    const previewRow = $('camera-preview-row');
    const video = $('settings-camera-preview');
    const wrapper = video && video.parentElement ? video.parentElement : null;
    const resEl = $('setting-resolution');
    const res = (resEl && resEl.value) || '1280x720';
    const [w, h] = res.split('x').map(Number);
    const constraints = {
      video: {
        deviceId: deviceState.selectedCameraId ? { exact: deviceState.selectedCameraId } : undefined,
        width: { ideal: w }, height: { ideal: h },
      },
      audio: false,
    };
    try { deviceState.cameraStream = await navigator.mediaDevices.getUserMedia(constraints); }
    catch (err) {
      if (wrapper) wrapper.classList.remove('has-video');
      if (previewRow) previewRow.style.display = 'flex';
      const ph = $('camera-preview-placeholder');
      if (ph) ph.textContent = t('无法访问摄像头') + ': ' + (err.message || err.name);
      toast(t('无法访问摄像头') + ': ' + (err.message || err.name), 'error');
      return;
    }
    video.srcObject = deviceState.cameraStream;
    if (wrapper) wrapper.classList.add('has-video');
    previewRow.style.display = 'flex';
    deviceState.cameraActive = true;
    btn.textContent = t('停止测试'); btn.classList.add('active');
    enumerateMediaDevices();
  }

  function stopCameraTest() {
    if (deviceState.cameraStream) { deviceState.cameraStream.getTracks().forEach(t => t.stop()); deviceState.cameraStream = null; }
    deviceState.cameraActive = false;
    const btn = $('btn-test-camera');
    if (btn) { btn.textContent = t('测试摄像头'); btn.classList.remove('active'); }
    const previewRow = $('camera-preview-row');
    if (previewRow) previewRow.style.display = 'none';
  }

  function getToggleSetting(name) {
    const e = document.querySelector(`.toggle[data-setting="${name}"]`);
    return e ? e.classList.contains('on') : false;
  }

  function updateInputModeUI() {
    const modeEl = $('setting-input-mode');
    const mode = (modeEl && modeEl.value) || 'continuous';
    $('ptt-key-row').style.display = mode === 'ptt' ? 'flex' : 'none';
    $('vad-sensitivity-row').style.display = mode === 'vad' ? 'flex' : 'none';
    state.inputMode = mode;
    if (window.NevoMedia) window.NevoMedia.setInputMode(mode);
  }

  // ============================================================
  // Event listeners
  // ============================================================
  function initEventListeners() {
    // 添加服务器弹窗（左栏 "+" 按钮）
    $('rail-add-server').addEventListener('click', openAddServerModal);
    $('add-server-close').addEventListener('click', closeAddServerModal);
    $('add-server-overlay').addEventListener('click', (e) => {
      if (e.target === $('add-server-overlay')) closeAddServerModal();
    });
    $('add-server-form').addEventListener('submit', (e) => { e.preventDefault(); doAddServerLogin(); });
    $('add-server-submit').addEventListener('click', (e) => { e.preventDefault(); doAddServerLogin(); });

    // Chat input
    $('chat-input').addEventListener('keydown', (e) => {
      if (e.key === 'Enter' && !e.shiftKey) { e.preventDefault(); sendChat(); }
    });

    // Mute / Deafen
    $('btn-mute').addEventListener('click', toggleMute);
    $('btn-deafen').addEventListener('click', toggleDeafen);

    // Screen share / Audio share（左下角按钮）
    $('btn-screen-share').addEventListener('click', toggleScreenShare);
    $('btn-audio-share').addEventListener('click', toggleAudioShare);

    // Source picker（Electron 屏幕/音频共享：主进程枚举源 → 浮层选择 → 回传）
    $('sp-cancel').addEventListener('click', () => {
      hideSourcePicker();
      if (window.electronAPI && window.electronAPI.selectDisplaySource) window.electronAPI.selectDisplaySource(null);
    });
    $('sp-close').addEventListener('click', () => {
      hideSourcePicker();
      if (window.electronAPI && window.electronAPI.selectDisplaySource) window.electronAPI.selectDisplaySource(null);
    });
    if (window.electronAPI && window.electronAPI.onDisplayMediaSources) {
      window.electronAPI.onDisplayMediaSources((sources) => showSourcePicker(sources));
    }

    // Share lobby controls
    $('share-lobby-entry').addEventListener('click', enterShareLobby);
    $('share-lobby-back').addEventListener('click', leaveShareLobby);
    $('share-lobby-leave').addEventListener('click', leaveShareLobby);
    $('share-lobby-screen').addEventListener('click', toggleScreenShare);
    $('share-lobby-audio').addEventListener('click', toggleAudioShare);

    // Settings navigation
    $('btn-settings').addEventListener('click', () => showPage('page-settings'));
    $('settings-back').addEventListener('click', () => showPage('page-main'));
    $('files-back').addEventListener('click', () => showPage('page-main'));

    // 实时日志面板：轮询刷新（前端 console 缓冲 + gateway 内存日志）
    $('btn-log-clear').addEventListener('click', () => {
      if (window.NevoLog) window.NevoLog.clear();
      sendCommand('log_clear', {});
      $('log-view').textContent = '';
    });
    $('btn-log-export').addEventListener('click', exportLogs);
    setInterval(refreshLogPanel, 2000);

    // Rail items
    document.querySelectorAll('.rail-item').forEach(item => {
      item.addEventListener('click', () => {
        const action = item.dataset.rail;
        if (action === 'settings') showPage('page-settings');
        else if (action === 'disconnect') { if (confirm(t('确定要断开连接吗？'))) disconnect(); }
        else if (action === 'home') { toast(state.connected ? `${t('已连接服务器，当前用户')}：${state.username}` : t('尚未连接到服务器，点击 + 添加服务器'), 'info', 2500); }
        else if (action === 'admin') openAdminPanel();
        else if (action === 'files') { showPage('page-files'); loadFileList(); }
      });
    });

    // Voice disconnect
    $('btn-disconnect-voice').addEventListener('click', () => { if (state.inChannel) leaveChannel(); });

    // Header buttons
    $('btn-members').addEventListener('click', () => {
      if (!state.inChannel) { toast(t('请先加入频道'), 'info', 2000); return; }
      if (state.channelUsers.length === 0) { toast(t('当前频道暂无其他成员'), 'info', 2500); return; }
      const list = state.channelUsers.map(u => `• ${u.username}${u.id === state.userId ? ` (${t('我')})` : ''}`).join('\n');
      toast(`${t('频道成员')}（${state.channelUsers.length}）：\n${list}`, 'info', 4500);
    });

    $('btn-search').addEventListener('click', () => {
      const kw = prompt(t('输入关键词搜索聊天记录'));
      if (!kw) return;
      const lc = kw.toLowerCase();
      const msgs = document.querySelectorAll('#messages .msg-text');
      let hits = 0;
      msgs.forEach(m => {
        if (m.textContent.toLowerCase().includes(lc)) {
          m.style.background = 'rgba(245, 166, 35, 0.18)';
          m.style.transition = 'background 0.3s';
          hits++;
          setTimeout(() => { m.style.background = ''; }, 2500);
        }
      });
      toast(hits > 0 ? `${t('找到')} ${hits} ${t('条匹配消息')}` : t('未找到匹配消息'), 'info', 2000);
    });

    // Attachment — trigger file upload
    $('btn-attach').addEventListener('click', () => {
      if (!state.inChannel) { toast(t('请先加入频道'), 'info', 2000); return; }
      showPage('page-files');
      loadFileList();
    });

    // Emoji panel toggle
    $('btn-emoji').addEventListener('click', (e) => {
      e.stopPropagation();
      const panel = $('emoji-panel');
      panel.style.display = panel.style.display === 'none' ? 'block' : 'none';
    });
    // Close emoji panel on outside click
    document.addEventListener('click', (e) => {
      const panel = $('emoji-panel');
      if (panel.style.display === 'block' && !panel.contains(e.target) && e.target.id !== 'btn-emoji') {
        panel.style.display = 'none';
      }
    });

    // Video call controls
    $('vc-mic').addEventListener('click', () => {
      const btn = $('vc-mic');
      btn.classList.toggle('active'); btn.classList.toggle('inactive');
      const isActive = btn.classList.contains('active');
      sendCommand('toggle_mute', { muted: !isActive });
      // Also mute local voice
      if (window.NevoMedia && window.NevoMedia.state) {
        window.NevoMedia.state.voiceActive = isActive && window.NevoMedia.state.voiceActive;
      }
    });

    $('vc-camera').addEventListener('click', () => {
      const btn = $('vc-camera');
      btn.classList.toggle('active'); btn.classList.toggle('inactive');
      const isActive = btn.classList.contains('active');
      if (isActive && state.localStream) state.localStream.getVideoTracks().forEach(t => t.enabled = true);
      else if (state.localStream) state.localStream.getVideoTracks().forEach(t => t.enabled = false);
      // Also toggle video encoding
      if (window.NevoMedia && window.NevoMedia.state && window.NevoMedia.state.videoActive && !isActive) {
        window.NevoMedia.stopVideo();
      } else if (isActive && window.NevoMedia && window.NevoMedia.state && !window.NevoMedia.state.videoActive) {
        const cameraId = getSetting('camera_device', '');
        const res = getSetting('resolution', '1280x720');
        const [w, h] = res.split('x').map(Number);
        const fps = parseInt(getSetting('fps', '30'), 10);
        window.NevoMedia.startVideo(cameraId, w || 640, h || 480, fps, state.localStream);
      }
    });

    $('vc-screen').addEventListener('click', toggleScreenShare);
    $('vc-settings').addEventListener('click', () => showPage('page-settings'));
    $('vc-hangup').addEventListener('click', hangupVideoCall);

    // Video lobby controls
    $('lobby-entry').addEventListener('click', enterVideoLobby);
    $('lobby-back').addEventListener('click', leaveVideoLobby);
    $('lobby-cam').addEventListener('click', toggleLobbyCamera);
    $('lobby-mic').addEventListener('click', () => {
      if (!state.inChannel) { toast(t('请先加入频道'), 'info', 2000); return; }
      toggleMute();
    });
    $('lobby-leave').addEventListener('click', leaveVideoLobby);

    // Incoming call buttons
    $('btn-accept-call').addEventListener('click', acceptVideoCall);
    $('btn-reject-call').addEventListener('click', rejectVideoCall);

    // Admin modal
    $('admin-modal-close').addEventListener('click', closeAdminPanel);
    $('admin-modal-overlay').addEventListener('click', (e) => { if (e.target === $('admin-modal-overlay')) closeAdminPanel(); });
    $('btn-admin-auth').addEventListener('click', doAdminAuth);
    $('admin-password-input').addEventListener('keydown', (e) => { if (e.key === 'Enter') doAdminAuth(); });
    $('btn-admin-create-channel').addEventListener('click', adminCreateChannel);
    $('btn-admin-set-server-name').addEventListener('click', adminSetServerName);

    // File upload
    const uploadZone = $('file-upload-zone');
    const uploadInput = $('file-upload-input');
    uploadZone.addEventListener('click', () => uploadInput.click());
    uploadZone.addEventListener('dragover', (e) => { e.preventDefault(); uploadZone.classList.add('drag-over'); });
    uploadZone.addEventListener('dragleave', () => uploadZone.classList.remove('drag-over'));
    uploadZone.addEventListener('drop', (e) => {
      e.preventDefault();
      uploadZone.classList.remove('drag-over');
      const files = e.dataTransfer.files;
      for (const f of files) uploadFile(f);
    });
    uploadInput.addEventListener('change', () => {
      for (const f of uploadInput.files) uploadFile(f);
      uploadInput.value = '';
    });

    // ---- Online updater UI ----
    const upd = window.updaterAPI;
    const updStateEl = $('upd-status-text');
    const updStatusRow = $('upd-status-row');
    const updProgressRow = $('upd-progress-row');
    const updBar = $('upd-progress-bar');
    const updInfo = $('upd-progress-info');
    const updVersionEl = $('upd-current-version');

    function updSetStatus(text) {
      if (!updStatusRow) return;
      updStatusRow.style.display = 'flex';
      if (updStateEl) updStateEl.textContent = text;
    }
    function updShowProgress(pct, speed, downloaded, total) {
      if (!updProgressRow) return;
      updProgressRow.style.display = 'flex';
      if (updBar) updBar.style.width = (pct || 0) + '%';
      if (updInfo) {
        const speedStr = speed ? (speed / 1024 / 1024).toFixed(1) + ' MB/s' : '';
        updInfo.textContent = `${Math.round(pct || 0)}%  ${speedStr}`;
      }
    }
    function updApplyToUI(data) {
      if (!updVersionEl && upd) {
        upd.getStatus().then((st) => {
          if (updVersionEl && st && st.currentVersion) updVersionEl.textContent = st.currentVersion;
        });
      } else if (updVersionEl && data && data.currentVersion) {
        updVersionEl.textContent = data.currentVersion;
      }
    }

    if (upd) {
      $('btn-check-update').addEventListener('click', async () => {
        $('btn-check-update').disabled = true;
        updSetStatus(t('正在检查更新...'));
        const res = await upd.checkNow();
        $('btn-check-update').disabled = false;
        if (res.ok && res.info) {
          updSetStatus(`${t('发现新版本')} ${res.info.version}（${res.info.mode === 'delta' ? t('增量') : t('全量')}）`);
          const dl = await upd.download();
          if (dl.ok) {
            updSetStatus(t('下载完成，是否立即重启应用？'));
            if (confirm(t('新版本已就绪，是否立即重启应用？'))) {
              await upd.restartToApply();
            } else {
              updSetStatus(t('已暂存，将在下次启动时应用'));
            }
          } else {
            updSetStatus(t('下载失败') + ': ' + (dl.error || ''));
          }
        } else if (res.ok) {
          updSetStatus(t('当前已是最新版本'));
        } else {
          updSetStatus(t('检查更新失败') + ': ' + (res.error || ''));
        }
      });

      upd.onState((data) => {
        if (data.state === 'downloading') updSetStatus(t('正在下载更新...'));
        if (data.state === 'ready') updSetStatus(t('下载完成，等待重启应用'));
        if (data.state === 'error') updSetStatus(t('更新出错'));
        updApplyToUI(data);
      });
      upd.onProgress((data) => updShowProgress(data.percent, data.speed, data.downloaded, data.total));

      $('btn-view-update-log').addEventListener('click', async () => {
        const log = await upd.getLog();
        const lines = (log || []).slice(-50).map((e) =>
          `${e.timestamp} [${e.event}] ver=${e.target_version || e.current_version || ''} src=${e.source || ''} result=${e.result || ''} ${e.error || ''}`
        ).join('\n');
        alert(t('更新日志') + '\n' + (lines || t('暂无日志')));
      });

      // --- 更新线路：状态显示 + 手动切换 + 重新测速 ---
      const routeModeEl = $('upd-route-mode');
      let routeManualName = null;

      function renderRoutes(routes) {
        const box = $('upd-routes');
        if (!routes || routes.length === 0) { box.innerHTML = ''; return; }
        const firstOk = routes.find((x) => x.status === 'ok');
        const activeName = routeManualName || (firstOk ? firstOk.name : null);
        box.innerHTML = '<div class="route-list">' + routes.map((r) => {
          const active = r.name === activeName;
          const cls = active ? 'route-item active' : 'route-item';
          const meta = r.status === 'ok'
            ? `${r.latencyMs}ms · ${(r.speedBps / 1024).toFixed(1)}KB/s`
            : t('不可用');
          return `<div class="${cls}">
            <span class="route-dot ${r.status}"></span>
            <span class="route-name">${r.label}</span>
            <span class="route-meta">${meta}</span>
            <button class="route-switch${active ? ' active' : ''}" data-route="${r.name}" ${r.status !== 'ok' ? 'disabled' : ''}>${active ? t('当前') : t('切换')}</button>
          </div>`;
        }).join('') + '</div>';
        box.querySelectorAll('.route-switch:not(:disabled)').forEach((btn) => {
          btn.addEventListener('click', () => {
            routeManualName = btn.dataset.route;
            saveSetting('update_route_manual', routeManualName);
            renderRoutes(routes);
            routeModeEl.textContent = t('手动模式') + ': ' + routeManualName;
          });
        });
      }

      async function reprobe() {
        const res = await upd.probeRoutes();
        if (res && res.ok) {
          renderRoutes(res.routes);
          const best = res.routes.filter((r) => r.status === 'ok').sort((a, b) => a.latencyMs - b.latencyMs)[0];
          if (best) routeModeEl.textContent = t('自动选择') + ': ' + best.label;
        }
      }

      $('btn-reprobe-routes').addEventListener('click', reprobe);
      const savedManual = getSetting('update_route_manual', '');
      if (savedManual) routeManualName = savedManual;
      // 初始化：无更新包时测 latest.json 仍返回线路状态；静默失败
      upd.getStatus().then(() => reprobe().catch(() => {}));
      // 自动检测开关同步主进程
      const autoToggle = document.querySelector('.toggle[data-setting="auto_check_update"]');
      if (autoToggle) {
        upd.setAutoCheck(autoToggle.classList.contains('on'));
        autoToggle.addEventListener('click', () => {
          setTimeout(() => upd.setAutoCheck(autoToggle.classList.contains('on')), 0);
        });
      }
    }

    // Settings: theme + language
    $('setting-theme').addEventListener('change', () => {
      const theme = $('setting-theme').value;
      saveSetting('theme', theme);
      applyTheme(theme);
    });
    $('setting-language').addEventListener('change', () => {
      const lang = $('setting-language').value;
      if (window.NevoI18n) window.NevoI18n.setLanguage(lang);
      saveSetting('language', lang);
    });

    // Settings: input mode
    $('setting-input-mode').addEventListener('change', () => {
      const mode = $('setting-input-mode').value;
      saveSetting('input_mode', mode);
      updateInputModeUI();
    });
    $('btn-set-ptt-key').addEventListener('click', startPTTKeyCapture);
    $('setting-vad-sensitivity').addEventListener('input', () => {
      saveSetting('vad_sensitivity', $('setting-vad-sensitivity').value);
    });

    // Settings: toggles
    document.querySelectorAll('.toggle[data-setting]').forEach(toggle => {
      toggle.addEventListener('click', () => {
        toggle.classList.toggle('on');
        saveSetting(toggle.dataset.setting, toggle.classList.contains('on'));
        toggle.style.transform = 'scale(0.95)';
        setTimeout(() => { toggle.style.transform = 'scale(1)'; }, 100);
        // Request notification permission if enabling desktop_notify
        if (toggle.dataset.setting === 'desktop_notify' && toggle.classList.contains('on')) {
          if (window.NevoMedia) window.NevoMedia.requestNotificationPermission();
        }
      });
    });

    // Settings: device selects
    $('setting-input-device').addEventListener('change', () => {
      deviceState.selectedInputId = $('setting-input-device').value;
      saveSetting('input_device', deviceState.selectedInputId);
      if (deviceState.micActive) { stopMicTest(); startMicTest(); }
    });
    $('setting-output-device').addEventListener('change', () => {
      deviceState.selectedOutputId = $('setting-output-device').value;
      saveSetting('output_device', deviceState.selectedOutputId);
    });
    $('setting-camera').addEventListener('change', () => {
      deviceState.selectedCameraId = $('setting-camera').value;
      saveSetting('camera_device', deviceState.selectedCameraId);
      if (deviceState.cameraActive) { stopCameraTest(); toggleCameraTest(); }
    });
    $('setting-fps').addEventListener('change', () => saveSetting('fps', $('setting-fps').value));
    $('setting-resolution').addEventListener('change', () => saveSetting('resolution', $('setting-resolution').value));
    // 屏幕共享设置
    $('setting-share-resolution').addEventListener('change', () => saveSetting('screen_share_resolution', $('setting-share-resolution').value));
    $('setting-share-fps').addEventListener('change', () => saveSetting('screen_share_fps', $('setting-share-fps').value));
    $('setting-share-bitrate').addEventListener('change', () => saveSetting('screen_share_bitrate', $('setting-share-bitrate').value));
    $('setting-output-volume').addEventListener('input', () => {
      saveSetting('output_volume', $('setting-output-volume').value);
      // 实时应用输出音量到远端语音
      if (window.NevoMedia && window.NevoMedia.setRemoteVolume) {
        window.NevoMedia.setRemoteVolume($('setting-output-volume').value);
      }
    });

    $('btn-test-mic').addEventListener('click', startMicTest);
    $('btn-test-speaker').addEventListener('click', playSpeakerTest);
    $('btn-test-camera').addEventListener('click', toggleCameraTest);

    // Restore saved device IDs
    const savedInput = getSetting('input_device', '');
    const savedOutput = getSetting('output_device', '');
    const savedCamera = getSetting('camera_device', '');
    if (savedInput) deviceState.selectedInputId = savedInput;
    if (savedOutput) deviceState.selectedOutputId = savedOutput;
    if (savedCamera) deviceState.selectedCameraId = savedCamera;

    // PTT key global listener
    document.addEventListener('keydown', (e) => {
      if (state.capturingPTTKey) { handlePTTKeyCapture(e); return; }
      // PTT activation
      if (state.inputMode === 'ptt' && state.pttKey && e.code === state.pttKey && !e.repeat) {
        e.preventDefault();
        state.pttActive = true;
        if (window.NevoMedia) window.NevoMedia.setPTT(true);
      }
      // Ctrl+M = toggle mute
      if (e.ctrlKey && e.key === 'm' && state.connected) { e.preventDefault(); toggleMute(); }
      // Ctrl+D = toggle deafen
      if (e.ctrlKey && e.key === 'd' && state.connected) { e.preventDefault(); toggleDeafen(); }
    });
    document.addEventListener('keyup', (e) => {
      if (state.inputMode === 'ptt' && state.pttKey && e.code === state.pttKey) {
        state.pttActive = false;
        if (window.NevoMedia) window.NevoMedia.setPTT(false);
      }
    });

    // System theme change listener (for auto mode)
    window.matchMedia('(prefers-color-scheme: dark)').addEventListener('change', () => {
      if (getSetting('theme', 'dark') === 'auto') applyTheme('auto');
    });
  }

  // ============================================================
  // Electron frameless title bar
  // ============================================================
  function initElectronTitleBar() {
    if (typeof window.electronAPI === 'undefined') return;
    document.documentElement.classList.add('electron-frame');
    const minimizeBtn = $('tb-minimize');
    const maximizeBtn = $('tb-maximize');
    const closeBtn = $('tb-close');
    if (!minimizeBtn || !maximizeBtn || !closeBtn) return;
    minimizeBtn.addEventListener('click', () => window.electronAPI.minimizeWindow());
    maximizeBtn.addEventListener('click', () => window.electronAPI.maximizeWindow());
    closeBtn.addEventListener('click', () => window.electronAPI.closeWindow());
    const updateMaximizeIcon = (isMaximized) => {
      maximizeBtn.innerHTML = isMaximized
        ? '<svg width="10" height="10" viewBox="0 0 10 10" fill="none" stroke="currentColor" stroke-width="1.2"><path d="M2 4V2h2M8 6v2H6M2 2l6 6"/></svg>'
        : '<svg width="10" height="10" viewBox="0 0 10 10" fill="none" stroke="currentColor" stroke-width="1.2"><rect x="1" y="1" width="8" height="8" rx="1"/></svg>';
      maximizeBtn.setAttribute('aria-label', isMaximized ? '还原' : '最大化');
    };
    window.electronAPI.onMaximizedChange((isMaximized) => updateMaximizeIcon(isMaximized));
  }

  // ============================================================
  // Init
  // ============================================================
  function init() {
    try {
      // Load saved servers（Discord 式左栏直连列表）
      loadSavedServers();
      renderRailServers();
      // Apply theme
      applyTheme(getSetting('theme', 'dark'));
      // Apply i18n
      if (window.NevoI18n) window.NevoI18n.applyTranslations();
      // Version badge: packaged shows buildVersion (changes with each update), dev shows "dev"
      if (window.updaterAPI && window.updaterAPI.appVersion) {
        window.updaterAPI.appVersion().then((v) => {
          const footer = document.getElementById('app-version-footer');
          const about = document.getElementById('app-version-about');
          if (footer) footer.textContent = v;
          if (about) about.textContent = v;
        }).catch(() => {});
      }
      // Init emoji panel
      initEmojiPanel();
      // Init event listeners + settings
      initElectronTitleBar();
      initEventListeners();
      applyStoredSettingsToUI();
      updateInputModeUI();
      // Restore PTT key
      const savedPTTKey = getSetting('ptt_key', null);
      if (savedPTTKey) state.pttKey = savedPTTKey;
      enumerateMediaDevices();
      connectWebSocket();
      console.log('[NEVO] Web client initialized');
    } catch (err) {
      console.error('[NEVO] Init error:', err);
      document.body.insertAdjacentHTML('afterbegin',
        `<div style="position:fixed;top:0;left:0;right:0;z-index:99999;padding:12px 20px;background:#c0392b;color:#fff;font-family:monospace;font-size:13px;">Init Error: ${err.message}</div>`);
    }
  }

  if (document.readyState === 'loading') {
    document.addEventListener('DOMContentLoaded', init);
  } else {
    init();
  }
})();
