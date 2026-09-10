const { app, BrowserWindow, ipcMain, session, desktopCapturer } = require('electron');
const { spawn } = require('child_process');
const path = require('path');
const http = require('http');
const net = require('net');
const fs = require('fs');
const updater = require('./updater.js');

const GATEWAY_HOST = '127.0.0.1';
const GATEWAY_PORT = 8088;
const GATEWAY_URL = `http://${GATEWAY_HOST}:${GATEWAY_PORT}`;

let mainWindow = null;
let gatewayProcess = null;
let isQuitting = false;

// ============================================================
// 启动动画（splash）：550×330 透明无边框窗口，应用就绪后最先显示。
// 进度经 IPC 驱动 splash.html 的 NevoSplash API；
// 主窗口 ready-to-show 时 finish()（补满 → 淡出 → 页面自行关窗）。
// ============================================================
const SPLASH_DIR = path.join(__dirname, 'splash');
let splashWindow = null;

function splashSend(channel, ...args) {
  if (splashWindow && !splashWindow.isDestroyed()) {
    splashWindow.webContents.send(channel, ...args);
  }
}
function splashProgress(v) { splashSend('splash:progress', v); }
function splashIndeterminate(on = true) { splashSend('splash:indeterminate', on); }
function splashFinish() { splashSend('splash:finish'); }

function createSplash() {
  const htmlPath = path.join(SPLASH_DIR, 'splash.html');
  if (!fs.existsSync(htmlPath)) return; // splash 资源缺失时不阻塞启动
  splashWindow = new BrowserWindow({
    width: 550,
    height: 330,
    frame: false,
    transparent: true,
    resizable: false,
    movable: true,
    alwaysOnTop: true,
    skipTaskbar: true,
    focusable: false,
    show: true,
    webPreferences: {
      contextIsolation: true,
      nodeIntegration: false,
      preload: path.join(SPLASH_DIR, 'splash-preload.js'),
    },
  });
  splashWindow.setIgnoreMouseEvents(true); // 纯展示，点击穿透
  splashWindow.center();                   // 屏幕居中显示（默认级联定位会偏移）
  splashWindow.loadFile(htmlPath);
  splashWindow.on('closed', () => { splashWindow = null; });
  console.log('[NEVO] Splash window shown');
}

function closeSplash() {
  splashFinish();
  // 淡出动画由 splash 页面自行播放（~380ms），这里做销毁兜底
  setTimeout(() => {
    if (splashWindow && !splashWindow.isDestroyed()) splashWindow.destroy();
    splashWindow = null;
  }, 1200);
}

// 待启动动画完全播完（splash 窗口关闭）后再显示主窗口，两段不重叠
function showMainWindowAfterSplash() {
  if (!mainWindow || mainWindow.isDestroyed() || mainWindow.isVisible()) return;
  if (splashWindow && !splashWindow.isDestroyed()) splashWindow.destroy();
  splashWindow = null;
  console.log('[NEVO] Splash gone, showing main window');
  mainWindow.show();
}

// Determine the gateway executable path.
// In packaged app: process.resourcesPath/nevo_gateway/nevo_gateway.exe
// In dev (running from electron/ dir): ../build_pyinstaller/nevo_gateway/nevo_gateway.exe
function getGatewayExePath() {
  const exeName = process.platform === 'win32' ? 'nevo_gateway.exe' : 'nevo_gateway';
  // Packaged: resources/nevo_gateway/nevo_gateway.exe
  const packagedPath = path.join(process.resourcesPath, 'nevo_gateway', exeName);
  if (fs.existsSync(packagedPath)) {
    return packagedPath;
  }
  // Dev: ../build_pyinstaller/nevo_gateway/nevo_gateway.exe
  const devPath = path.join(__dirname, '..', 'build_pyinstaller', 'nevo_gateway', exeName);
  return devPath;
}

// Check if the gateway HTTP server is responding
function waitForGateway(maxAttempts = 60, intervalMs = 500) {
  return new Promise((resolve, reject) => {
    let attempts = 0;
    const check = () => {
      attempts++;
      const req = http.get(`${GATEWAY_URL}/`, { timeout: 2000 }, (res) => {
        res.resume();
        if (res.statusCode === 200) {
          resolve();
        } else if (attempts < maxAttempts) {
          setTimeout(check, intervalMs);
        } else {
          reject(new Error(`Gateway returned status ${res.statusCode}`));
        }
      });
      req.on('error', () => {
        if (attempts < maxAttempts) {
          setTimeout(check, intervalMs);
        } else {
          reject(new Error('Gateway did not start within timeout'));
        }
      });
      req.on('timeout', () => {
        req.destroy();
        if (attempts < maxAttempts) {
          setTimeout(check, intervalMs);
        } else {
          reject(new Error('Gateway connection timeout'));
        }
      });
    };
    check();
  });
}

// Check if a TCP port is already in use (gateway might already be running)
function isPortInUse(port, host = '127.0.0.1') {
  return new Promise((resolve) => {
    const tester = net.createConnection({ port, host });
    tester.on('connect', () => {
      tester.destroy();
      resolve(true);
    });
    tester.on('error', () => {
      resolve(false);
    });
  });
}

function startGateway() {
  const exePath = getGatewayExePath();
  console.log(`[NEVO] Starting gateway: ${exePath}`);

  gatewayProcess = spawn(exePath, [], {
    cwd: path.dirname(exePath),
    env: {
      ...process.env,
      NEVO_WEB_HOST: GATEWAY_HOST,
      NEVO_WEB_PORT: String(GATEWAY_PORT),
    },
    windowsHide: false,
    stdio: ['ignore', 'pipe', 'pipe'],
  });

  gatewayProcess.stdout.on('data', (data) => {
    console.log(`[Gateway] ${data.toString().trim()}`);
  });

  gatewayProcess.stderr.on('data', (data) => {
    console.error(`[Gateway ERR] ${data.toString().trim()}`);
  });

  gatewayProcess.on('exit', (code) => {
    console.log(`[Gateway] Process exited with code ${code}`);
    if (!isQuitting) {
      // Gateway crashed unexpectedly
      if (mainWindow && !mainWindow.isDestroyed()) {
        mainWindow.loadURL(`data:text/html,<h1 style="font-family:sans-serif;color:#333;padding:40px;">Gateway process stopped (code ${code}). Please restart the app.</h1>`);
      }
    }
  });
}

function stopGateway() {
  // 只终止本进程启动的 gateway 子进程。
  // 手动启动/历史残留的 gateway 由 gateway 自身的空闲退出机制兜底
  // （全部 WS 连接断开后 60s 自动退出）——按端口强杀会误伤正在使用
  // 同一 gateway 的浏览器客户端（Electron 关闭 → 浏览器断连）。
  if (gatewayProcess && !gatewayProcess.killed) {
    console.log('[NEVO] Stopping gateway...');
    killProcessTree(gatewayProcess.pid);
    gatewayProcess = null;
  }
}

// 同步终止进程树：before-quit 阶段应用即将退出，异步 taskkill 可能来不及执行
function killProcessTree(pid) {
  try {
    if (process.platform === 'win32') {
      require('child_process').spawnSync('taskkill', ['/pid', String(pid), '/f', '/t'], {
        windowsHide: true,
        stdio: 'ignore',
      });
    } else {
      try { process.kill(pid, 'SIGTERM'); } catch (_) {}
    }
  } catch (e) {
    console.error('[NEVO] Error killing process', pid, e);
  }
}

async function createWindow() {
  splashProgress(0.1);

  // Check if gateway is already running (e.g. from a previous instance)
  const alreadyRunning = await isPortInUse(GATEWAY_PORT, GATEWAY_HOST);

  if (!alreadyRunning) {
    startGateway();
    try {
      console.log('[NEVO] Waiting for gateway to be ready...');
      splashIndeterminate(true); // 网关冷启动时长不可量化 → 往返扫动
      await waitForGateway();
      splashIndeterminate(false);
      console.log('[NEVO] Gateway is ready!');
      splashProgress(0.85);
    } catch (err) {
      splashIndeterminate(false);
      splashProgress(0.5);
      console.error('[NEVO] Failed to start gateway:', err.message);
    }
  } else {
    console.log('[NEVO] Gateway already running, connecting to it.');
    splashProgress(0.5);
  }

  const appIcon = fs.existsSync(path.join(__dirname, 'app-icon.ico'))
    ? path.join(__dirname, 'app-icon.ico')
    : undefined;

  mainWindow = new BrowserWindow({
    width: 1280,
    height: 800,
    show: false,                        // 首帧就绪前隐藏，启动期由 splash 覆盖
    minWidth: 900,
    minHeight: 600,
    title: 'NEVO',
    icon: appIcon,
    backgroundColor: '#0F0D0A',
    autoHideMenuBar: true,
    frame: false,                       // Hide native title bar to match Oopz-style UI
    titleBarStyle: 'hidden',
    webPreferences: {
      contextIsolation: true,
      nodeIntegration: false,
      preload: path.join(__dirname, 'preload.js'),
    },
  });

  // 启动时清除 Electron 缓存，避免旧版本 JS/CSS 被复用。
  // 注意：不清理 localstorage —— 其中保存用户设置（主题/服务器收藏/音量/自动检测开关），
  // 清理会导致每次重启后用户设置丢失（T-06 修复）。
  try {
    await session.defaultSession.clearCache();
    await session.defaultSession.clearStorageData({ storages: ['appcache', 'cookies', 'filesystem', 'indexdb', 'shadercache', 'websql', 'serviceworkers'] });
    console.log('[NEVO] Renderer cache cleared');
  } catch (e) {
    console.error('[NEVO] Failed to clear cache:', e);
  }

  mainWindow.loadURL(GATEWAY_URL);

  // 主窗口首帧渲染完成：先播完 splash 收尾（补满→淡出→关窗），
  // 待 splash 窗口关闭后才显示主窗口——不重叠，杜绝“动画未播完页面先露出来”
  mainWindow.once('ready-to-show', () => {
    console.log('[NEVO] Main window ready-to-show, playing splash outro first');
    closeSplash();
    if (splashWindow && !splashWindow.isDestroyed()) {
      splashWindow.once('closed', showMainWindowAfterSplash);
      // 兜底：splash 页面异常未自关时强制交接
      setTimeout(showMainWindowAfterSplash, 1600);
    } else {
      showMainWindowAfterSplash();
    }
  });
  // 兜底：ready-to-show 异常未触发时强制交接，避免卡在启动画面
  setTimeout(() => {
    if (mainWindow && !mainWindow.isDestroyed() && !mainWindow.isVisible()) {
      console.warn('[NEVO] ready-to-show timeout, force handover');
      closeSplash();
      showMainWindowAfterSplash();
    }
  }, 15000);

  // 屏幕/音频共享：显示源选择 handler（必须在窗口创建后、loadURL 前后皆可）
  setupDisplayMediaHandler(mainWindow);

  // 在线更新：定时检测 + 注册 IPC
  startUpdaterService(mainWindow);

  // DevTools disabled for production
  // mainWindow.webContents.openDevTools({ mode: 'detach' });

  // Forward window-state changes to renderer for custom title bar
  mainWindow.on('maximize', () => {
    mainWindow.webContents.send('window-is-maximized', true);
  });
  mainWindow.on('unmaximize', () => {
    mainWindow.webContents.send('window-is-maximized', false);
  });

  // Prevent in-window navigation and open external links in system browser
  mainWindow.webContents.on('will-navigate', (event, url) => {
    if (url === GATEWAY_URL || url.startsWith(GATEWAY_URL + '/')) {
      return;
    }
    event.preventDefault();
    if (url.startsWith('http://') || url.startsWith('https://')) {
      require('electron').shell.openExternal(url);
    }
  });

  // Open external links in default browser
  mainWindow.webContents.setWindowOpenHandler(({ url }) => {
    if (url.startsWith('http://') || url.startsWith('https://')) {
      require('electron').shell.openExternal(url);
      return { action: 'deny' };
    }
    return { action: 'deny' };
  });

  mainWindow.on('closed', () => {
    mainWindow = null;
  });
}

// Application version: packaged reads package.json buildVersion (changes with each
// release/update), dev (unpackaged `electron .`) shows "dev".
const APP_VERSION = app.isPackaged
  ? (JSON.parse(fs.readFileSync(path.join(__dirname, 'package.json'), 'utf-8')).buildVersion || '0.0.0')
  : 'dev';
ipcMain.handle('app:version', () => APP_VERSION);

// Custom title-bar controls
ipcMain.on('window-minimize', () => {
  if (mainWindow) mainWindow.minimize();
});
ipcMain.on('window-maximize', () => {
  if (!mainWindow) return;
  if (mainWindow.isMaximized()) {
    mainWindow.unmaximize();
  } else {
    mainWindow.maximize();
  }
});
ipcMain.on('window-close', () => {
  if (mainWindow) mainWindow.close();
});

// Ensure only a single instance of the app is running
const gotTheLock = app.requestSingleInstanceLock();
if (!gotTheLock) {
  app.quit();
} else {
  app.on('second-instance', () => {
    if (mainWindow) {
      if (mainWindow.isMinimized()) mainWindow.restore();
      mainWindow.focus();
    }
  });

  app.whenReady().then(() => {
    createSplash();
    createWindow();
  });

  app.on('window-all-closed', () => {
    if (process.platform !== 'darwin') {
      app.quit();
    }
  });

  app.on('activate', () => {
    if (BrowserWindow.getAllWindows().length === 0) {
      createWindow();
    }
  });

  app.on('before-quit', () => {
    isQuitting = true;
    stopGateway();
  });

  process.on('exit', () => {
    stopGateway();
  });
}

// ============================================================
// 屏幕/音频共享：显示源选择（Electron 官方模式）
// 不设置 setDisplayMediaRequestHandler 时，getDisplayMedia
// 在 Electron 33 中会抛 "NotSupportedError: Not supported"。
// ============================================================

let pendingShareRequest = null; // { request, resolve } — 等待渲染进程选择源

function setupDisplayMediaHandler(win) {
  win.webContents.session.setDisplayMediaRequestHandler(async (request, callback) => {
    try {
      const sources = await desktopCapturer.getSources({
        types: ['screen', 'window'],
        thumbnailSize: { width: 320, height: 200 },
        fetchWindowIcons: true,
      });
      const payload = sources.map((s) => ({
        id: s.id,
        name: s.name,
        thumbnail: s.thumbnail.isEmpty() ? '' : s.thumbnail.toDataURL(),
        isScreen: s.id.startsWith('screen:'),
      }));

      // 等待渲染进程选择（60s 超时自动取消，避免悬空）
      const choice = await new Promise((resolve) => {
        pendingShareRequest = { request, resolve };
        win.webContents.send('display-media-sources', payload);
        setTimeout(() => {
          if (pendingShareRequest) {
            const r = pendingShareRequest;
            pendingShareRequest = null;
            r.resolve(null);
          }
        }, 60000);
      });
      if (!choice) { callback({}); return; }

      const source = sources.find((s) => s.id === choice.sourceId);
      if (!source) { callback({}); return; }

      const answer = {};
      // 视频请求永远只给视频源：本机 Chromium 的 'loopback' 音频捕获在部分
      // 设备/驱动上必然失败（NotReadableError），若同时请求音频会连累整个
      // getDisplayMedia 失败。屏幕共享勾选"同时共享系统音频"时由渲染进程
      // 走网关 WASAPI loopback 回退（soundcard），不依赖 Chromium loopback。
      if (request.videoRequested) answer.video = source;
      // 纯音频请求（音频共享按钮）仍尝试 Chromium loopback，失败后由
      // 渲染进程自动回退到网关 WASAPI 捕获。
      if (request.audioRequested && !request.videoRequested) answer.audio = 'loopback';
      callback(answer);
    } catch (err) {
      console.error('[NEVO] Display media handler error:', err);
      callback({});
    }
  });
}

// 渲染进程源选择结果：{ sourceId, withAudio }；sourceId 为空表示取消
ipcMain.on('display-media-select', (_event, sourceId, withAudio) => {
  if (pendingShareRequest) {
    const r = pendingShareRequest;
    pendingShareRequest = null;
    r.resolve(sourceId ? { sourceId, withAudio: !!withAudio } : null);
  }
});

// ============================================================
// Online updater service
// ============================================================
const updateEngine = new updater.UpdateEngine();

let updaterServiceReady = false;
let updaterAutoCheck = true;

function checkNowQuiet() {
  if (!updaterAutoCheck) return;
  updateEngine.checkForUpdates().catch(() => {});
}

function startUpdaterService(win) {
  const send = (channel, data) => {
    if (win && !win.isDestroyed()) win.webContents.send(channel, data);
  };
  if (updaterServiceReady) {
    send('updater:state', { state: updateEngine.state, currentVersion: updateEngine.currentVersion });
    return;
  }
  updaterServiceReady = true;

  updateEngine.onState((oldState, newState) => send('updater:state', { state: newState }));
  updateEngine.onProgress((percent, speed, downloaded, total) => {
    send('updater:progress', { percent, speed, downloaded, total });
  });
  send('updater:state', { state: updateEngine.state, currentVersion: updateEngine.currentVersion });

  ipcMain.handle('updater:check', async () => {
    try { return { ok: true, info: await updateEngine.checkForUpdates() }; }
    catch (e) { return { ok: false, error: e.message }; }
  });
  ipcMain.handle('updater:download', async () => {
    try { return { ok: true, result: await updateEngine.downloadUpdate() }; }
    catch (e) { return { ok: false, error: e.message }; }
  });
  ipcMain.handle('updater:restart', () => { updateEngine.restartToApply(); return { ok: true }; });
  ipcMain.handle('updater:status', () => ({
    state: updateEngine.state,
    currentVersion: updateEngine.currentVersion,
    info: updateEngine._manifest ? { version: updateEngine._manifest.version, mode: updateEngine._mode, source: updateEngine._source } : null,
  }));
  ipcMain.handle('updater:log', () => updater.readUpdateLog(updateEngine.baseDir));

  // 多线路测速：返回线路状态列表
  ipcMain.handle('updater:probe', async () => {
    try {
      const results = await updateEngine.probeAllRoutes();
      return { ok: true, routes: results };
    } catch (e) { return { ok: false, error: e.message }; }
  });

  // 自动检测开关：控制定时任务
  ipcMain.handle('updater:set-auto-check', (_e, enabled) => {
    updaterAutoCheck = !!enabled;
    return { ok: true, autoCheck: updaterAutoCheck };
  });

  // 定时检测（首次 30s 后，之后每小时；受 autoCheck 控制）
  setTimeout(checkNowQuiet, 30000);
  setInterval(checkNowQuiet, updater.CFG.checkIntervalMs);
}
