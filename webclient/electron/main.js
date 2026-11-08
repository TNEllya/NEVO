const { app, BrowserWindow, ipcMain, session, desktopCapturer, dialog } = require('electron');
const { spawn } = require('child_process');
const path = require('path');
const http = require('http');
const net = require('net');
const fs = require('fs');

// ============================================================
// 启动诊断日志
// ------------------------------------------------------------
// 客户端是 GUI 程序，Windows 下没有控制台；一旦在窗口创建前退出，
// 用户只能看到“双击没反应”，无法定位原因。这里把启动各阶段写入
// userData/startup.log（失败时回退到 TEMP），并在未捕获异常时弹框。
// ============================================================
const MAX_STARTUP_LOG_BYTES = 512 * 1024;

// Logs live next to the executable first (always easy for users to find),
// then userData, then TEMP as a last resort.
function startupLogPaths() {
  const paths = [];
  try { paths.push(path.join(path.dirname(process.execPath), 'startup.log')); } catch (_) { /* ignore */ }
  try { paths.push(path.join(app.getPath('userData'), 'startup.log')); } catch (_) { /* app not ready */ }
  paths.push(path.join(process.env.TEMP || process.env.TMP || '.', 'nevo-startup.log'));
  return paths;
}

// Pick the first writable log path for auxiliary logs (e.g. gateway.log).
function pickWritableLogPath(fileName) {
  const candidates = [];
  try { candidates.push(path.join(path.dirname(process.execPath), fileName)); } catch (_) { /* ignore */ }
  try { candidates.push(path.join(app.getPath('userData'), fileName)); } catch (_) { /* ignore */ }
  candidates.push(path.join(process.env.TEMP || process.env.TMP || '.', fileName));
  for (const file of candidates) {
    try { fs.appendFileSync(file, ''); return file; } catch (_) { /* try next */ }
  }
  return null;
}

// Portable fallback for direct `NEVO-runtime.exe` launches: if the default
// %APPDATA% profile is not writable (security software / restricted account),
// move Electron's userData into the client directory before it is used.
function ensureWritableUserData() {
  const hasUserDataFlag = process.argv.some(
    (a) => a === '--user-data-dir' || a.startsWith('--user-data-dir='));
  if (hasUserDataFlag) return;
  try {
    const current = app.getPath('userData');
    fs.mkdirSync(current, { recursive: true });
    const probe = path.join(current, '.write_probe');
    fs.writeFileSync(probe, 'ok');
    fs.unlinkSync(probe);
  } catch (e) {
    const portable = path.join(path.dirname(process.execPath), 'userdata');
    try {
      fs.mkdirSync(portable, { recursive: true });
      app.setPath('userData', portable);
    } catch (_) { /* give up; app may still work with read-only profile */ }
  }
}

ensureWritableUserData();

function startupLog(message) {
  const line = `[${new Date().toISOString()}] [pid:${process.pid}] ${message}\n`;
  try { process.stdout.write(line); } catch (_) { /* no console in GUI build */ }
  for (const file of startupLogPaths()) {
    try {
      try {
        if (fs.statSync(file).size > MAX_STARTUP_LOG_BYTES) {
          fs.renameSync(file, file + '.old');
        }
      } catch (_) { /* first write or race */ }
      fs.appendFileSync(file, line, 'utf-8');
      return;
    } catch (_) { /* try next candidate */ }
  }
}

startupLog(
  `main.js loaded (electron=${process.versions && process.versions.electron}, ` +
  `packaged=${app.isPackaged}, exe=${process.execPath}, ` +
  `args=${JSON.stringify(process.argv.slice(1))})`);
try {
  startupLog(`paths: userData=${app.getPath('userData')} temp=${process.env.TEMP || ''}`);
} catch (e) {
  startupLog('paths unavailable: ' + ((e && e.message) || e));
}

process.on('uncaughtException', (err) => {
  startupLog('UNCAUGHT EXCEPTION: ' + ((err && err.stack) || String(err)));
  try {
    if (app.isReady()) {
      dialog.showErrorBox('NEVO 启动错误', String((err && (err.stack || err.message)) || err));
    }
  } catch (_) { /* dialog unavailable */ }
  app.exit(1);
});

process.on('unhandledRejection', (reason) => {
  startupLog('UNHANDLED REJECTION: ' +
    ((reason && (reason.stack || reason.message)) || String(reason)));
});

const updater = require('./updater.js');
startupLog('updater.js loaded');

const GATEWAY_HOST = '127.0.0.1';
const GATEWAY_PORT = 8088;
const GATEWAY_URL = `http://${GATEWAY_HOST}:${GATEWAY_PORT}`;

let mainWindow = null;
let gatewayProcess = null;
let isQuitting = false;
let gatewayFailurePromise = null;
let gatewayFailureReject = null;
let gatewayLogPath = null;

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
  startupLog(`createSplash: html=${htmlPath} exists=${fs.existsSync(htmlPath)}`);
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
  startupLog('showMainWindowAfterSplash: showing main window');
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
  startupLog(`starting gateway: ${exePath} (exists=${fs.existsSync(exePath)})`);

  gatewayLogPath = pickWritableLogPath('gateway.log');
  startupLog(`gateway log: ${gatewayLogPath}`);

  gatewayFailurePromise = new Promise((_, reject) => { gatewayFailureReject = reject; });
  gatewayFailurePromise.catch(() => { /* raced elsewhere; avoid unhandled rejection */ });

  const env = {
    ...process.env,
    NEVO_WEB_HOST: GATEWAY_HOST,
    NEVO_WEB_PORT: String(GATEWAY_PORT),
    // 网关侧父进程看门狗：Electron 被注入/硬崩溃时 JS 清理不会执行，
    // 网关据此在父进程消失后自动退出，避免残留占用 8088 影响下次启动。
    NEVO_PARENT_PID: String(process.pid),
  };

  try {
    if (process.platform === 'win32' && gatewayLogPath) {
      // 不使用 pipe stdio：受限/沙箱环境下创建管道会被拒绝（spawn EPERM），
      // 由 cmd 负责把输出重定向到文件（无管道），网关即可正常启动且日志可查。
      const cmdLine = `""${exePath}" >> "${gatewayLogPath}" 2>&1"`;
      gatewayProcess = spawn('cmd.exe', ['/d', '/s', '/c', cmdLine], {
        cwd: path.dirname(exePath),
        env,
        windowsHide: true,
        stdio: 'ignore',
        windowsVerbatimArguments: true,
      });
    } else {
      gatewayProcess = spawn(exePath, [], {
        cwd: path.dirname(exePath),
        env,
        windowsHide: false,
        stdio: ['ignore', 'ignore', 'ignore'],
      });
    }
  } catch (err) {
    // Some sandboxed / hardened environments reject child process creation
    // (spawn EPERM). A missing gateway must not prevent the window from opening.
    startupLog('gateway spawn threw: ' + ((err && (err.stack || err.message)) || err));
    if (gatewayFailureReject) {
      gatewayFailureReject(new Error('gateway spawn failed: ' + (err && err.message)));
    }
    gatewayProcess = null;
    return;
  }

  // spawn 失败（文件缺失/被杀软拦截/无执行权限）会触发 'error' 事件；
  // 若未监听，Node 会抛未捕获异常，主进程在窗口创建前退出。
  gatewayProcess.on('error', (err) => {
    startupLog('gateway spawn error: ' + ((err && (err.stack || err.message)) || err));
    if (gatewayFailureReject) {
      gatewayFailureReject(new Error('gateway spawn error: ' + (err && err.message)));
    }
  });

  gatewayProcess.on('exit', (code, signal) => {
    console.log(`[Gateway] Process exited with code ${code}`);
    startupLog(`gateway exited code=${code} signal=${signal}`);
    if (!isQuitting) {
      // 网关提前退出：让等待方立即失败（不再空转 30 秒），并展示可操作错误页
      if (gatewayFailureReject) {
        gatewayFailureReject(new Error(`gateway exited code=${code} signal=${signal}`));
      }
      if (mainWindow && !mainWindow.isDestroyed()) {
        showGatewayErrorPage(`网关进程已退出（code=${code}, signal=${signal}）`);
      }
    }
  });
}

// 用错误页替换主界面：明确告知失败原因与排查方式，避免无限“加载中”。
function showGatewayErrorPage(reason) {
  const esc = (s) => String(s).replace(/&/g, '&amp;').replace(/</g, '&lt;');
  const logs = [
    gatewayLogPath ? `gateway.log: ${gatewayLogPath}` : '',
    'startup.log: %APPDATA%\\nevo-web-client\\startup.log 或客户端目录下 startup.log',
  ].filter(Boolean).map((l) => `<li>${esc(l)}</li>`).join('');
  const html = `<html><head><meta charset="utf-8"><style>
    body{font-family:"Microsoft YaHei",sans-serif;background:#0F0D0A;color:#e8e4de;padding:48px;line-height:1.7}
    h1{font-size:22px;margin-bottom:16px;color:#ff9f6b}
    code{background:#1e1a15;padding:2px 6px;border-radius:4px}
    li{margin:4px 0}
  </style></head><body>
    <h1>NEVO 本地网关启动失败</h1>
    <p>${esc(reason)}</p>
    <p>本地界面由 Python 网关提供，网关未启动时无法进入应用页面。常见原因：</p>
    <ol>
      <li>当前运行环境受限（AI/终端沙箱）：请直接在 Windows 资源管理器中双击 <code>NEVO.exe</code>；</li>
      <li>安全软件覆盖层拦截（360 主动防御、游戏加加、EA/BattlEye 等）：请退出其覆盖层/注入功能，或将客户端目录加入信任；</li>
      <li>网关端口 8088 被占用或网关文件缺失。</li>
    </ol>
    <p>日志：</p><ul>${logs}</ul>
    <p>关闭本窗口后重新启动客户端即可重试。</p>
  </body></html>`;
  try {
    mainWindow.loadURL('data:text/html;charset=utf-8,' + encodeURIComponent(html));
  } catch (e) {
    startupLog('showGatewayErrorPage failed: ' + ((e && e.message) || e));
  }
  closeSplash();
  showMainWindowAfterSplash();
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
  startupLog('createWindow: start');

  // Check if gateway is already running (e.g. from a previous instance)
  const alreadyRunning = await isPortInUse(GATEWAY_PORT, GATEWAY_HOST);
  startupLog(`createWindow: gateway port ${GATEWAY_PORT} in use=${alreadyRunning}`);

  let gatewayStartError = null;

  if (!alreadyRunning) {
    try {
      startGateway();
    } catch (err) {
      startupLog('startGateway failed: ' + ((err && (err.stack || err.message)) || err));
    }
    try {
      console.log('[NEVO] Waiting for gateway to be ready...');
      splashIndeterminate(true); // 网关冷启动时长不可量化 → 往返扫动
      // 网关提前崩溃时立刻失败（不再空转 30 秒，避免启动画面无限循环）
      const waiters = [waitForGateway()];
      if (gatewayFailurePromise) waiters.push(gatewayFailurePromise);
      await Promise.race(waiters);
      splashIndeterminate(false);
      console.log('[NEVO] Gateway is ready!');
      startupLog('createWindow: gateway ready');
      splashProgress(0.85);
    } catch (err) {
      splashIndeterminate(false);
      splashProgress(0.5);
      gatewayStartError = err;
      console.error('[NEVO] Failed to start gateway:', err.message);
      startupLog('createWindow: gateway not ready: ' + ((err && err.message) || err));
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
  startupLog('createWindow: BrowserWindow created');

  mainWindow.webContents.on('did-fail-load', (_e, code, desc, url) => {
    startupLog(`renderer did-fail-load code=${code} desc=${desc} url=${url}`);
  });
  mainWindow.webContents.on('did-finish-load', () => {
    startupLog('renderer did-finish-load');
  });
  mainWindow.webContents.on('preload-error', (_e, preloadPath, error) => {
    startupLog(`renderer preload-error path=${preloadPath} error=${error}`);
  });
  mainWindow.webContents.on('console-message', (_e, level, message, line, sourceId) => {
    startupLog(`renderer console[${level}] ${sourceId}:${line} ${message}`);
  });

  // 启动时清除 Electron 缓存，避免旧版本 JS/CSS 被复用。
  // 注意：不清理 localstorage —— 其中保存用户设置（主题/服务器收藏/音量/自动检测开关），
  // 清理会导致每次重启后用户设置丢失（T-06 修复）。
  // 注意 2：clearCache() / clearStorageData() 在部分环境下可能永不 resolve
  //（Electron 38 + Windows 11 25H2/安全软件），绝不能阻塞窗口加载。
  // 这里加 3 秒超时，超时/失败都继续加载页面。
  try {
    const cacheCleanup = Promise.all([
      session.defaultSession.clearCache().catch((e) => {
        startupLog('clearCache rejected: ' + ((e && e.message) || e));
      }),
      session.defaultSession.clearStorageData({
        storages: ['appcache', 'cookies', 'filesystem', 'indexdb', 'shadercache', 'websql', 'serviceworkers'],
      }).catch((e) => {
        startupLog('clearStorageData rejected: ' + ((e && e.message) || e));
      }),
    ]);
    await Promise.race([
      cacheCleanup,
      new Promise((resolve) => setTimeout(() => {
        startupLog('cache cleanup timed out (3s); continuing startup');
        resolve();
      }, 3000)),
    ]);
    console.log('[NEVO] Renderer cache cleanup done or timed out');
  } catch (e) {
    console.error('[NEVO] Failed to clear cache:', e);
    startupLog('cache cleanup failed: ' + ((e && e.message) || e));
  }

  if (gatewayStartError) {
    // 立即展示可操作的错误页并收起启动画面，而不是一直停留在加载动画
    startupLog('createWindow: showing gateway error page: ' + gatewayStartError.message);
    showGatewayErrorPage(`本地网关未能启动：${gatewayStartError.message}`);
  } else {
    startupLog('createWindow: loading ' + GATEWAY_URL);
    mainWindow.loadURL(GATEWAY_URL);
  }

  // 主窗口首帧渲染完成：先播完 splash 收尾（补满→淡出→关窗），
  // 待 splash 窗口关闭后才显示主窗口——不重叠，杜绝“动画未播完页面先露出来”
  mainWindow.once('ready-to-show', () => {
    console.log('[NEVO] Main window ready-to-show, playing splash outro first');
    startupLog('createWindow: ready-to-show');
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
      startupLog('createWindow: ready-to-show timeout, forcing window show');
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
    startupLog('mainWindow closed');
    mainWindow = null;
  });
}

// Application version: packaged reads package.json buildVersion (changes with each
// release/update), dev (unpackaged `electron .`) shows "dev".
let APP_VERSION = 'dev';
if (app.isPackaged) {
  try {
    APP_VERSION = JSON.parse(
      fs.readFileSync(path.join(__dirname, 'package.json'), 'utf-8')).buildVersion || '0.0.0';
  } catch (e) {
    startupLog('read buildVersion failed: ' + ((e && e.message) || e));
    APP_VERSION = '0.0.0';
  }
}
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

// ============================================================
// 单实例控制（含容错）
// ------------------------------------------------------------
// requestSingleInstanceLock() 返回 false 时不能直接退出：安全软件误报、
// 崩溃残留的僵尸进程、或上一实例已异常退出都可能让它误判，用户看到的
// 就是“双击没反应”。这里改用**本地网关端口**判断是否真有实例在运行：
//   - 8088 有服务响应 → 视为已有实例，退出（正常单实例行为）；
//   - 8088 无服务     → 视为锁误报/残留锁，继续启动。
// 不依赖 tasklist 窗口标题（中文系统下窗口标题列为本地化占位符，且
// 无窗口时也可能非空，无法可靠判断）。
// ============================================================
function startAfterLockCheck() {
  isPortInUse(GATEWAY_PORT, GATEWAY_HOST).then((inUse) => {
    if (inUse) {
      startupLog('lock not acquired and gateway port is in use; assuming another instance, exiting');
      app.quit();
    } else {
      startupLog('lock not acquired but gateway is not running; continuing startup');
      bootstrap();
    }
  }).catch((e) => {
    startupLog('lock-check probe failed: ' + ((e && e.message) || e) + '; continuing startup');
    bootstrap();
  });
}

let bootstrapped = false;

function bootstrap() {
  if (bootstrapped) return;
  bootstrapped = true;

  app.on('second-instance', () => {
    startupLog('second-instance event received');
    if (mainWindow) {
      if (mainWindow.isMinimized()) mainWindow.restore();
      mainWindow.focus();
    }
  });

  app.whenReady().then(() => {
    startupLog('app ready');
    try {
      createSplash();
    } catch (e) {
      startupLog('createSplash failed: ' + ((e && e.stack) || e));
    }
    // 启动看门狗：无论内部哪一步卡住，30 秒后都要收起启动画面显示主窗口，
    // 避免用户看到启动动画无限循环。
    setTimeout(() => {
      if (mainWindow && !mainWindow.isDestroyed() && !mainWindow.isVisible()) {
        startupLog('splash watchdog: main window still hidden after 30s; forcing handover');
        try { closeSplash(); } catch (_) { /* ignore */ }
        showMainWindowAfterSplash();
      }
    }, 30000);
    Promise.resolve()
      .then(createWindow)
      .catch((e) => {
        startupLog('createWindow failed: ' + ((e && e.stack) || e));
        try {
          if (app.isReady()) {
            dialog.showErrorBox('NEVO 启动失败',
              String((e && (e.stack || e.message)) || e));
          }
        } catch (_) { /* dialog unavailable */ }
      });
  }).catch((e) => {
    startupLog('whenReady failed: ' + ((e && e.stack) || e));
  });

  app.on('window-all-closed', () => {
    startupLog('window-all-closed');
    if (process.platform !== 'darwin') {
      app.quit();
    }
  });

  app.on('activate', () => {
    if (BrowserWindow.getAllWindows().length === 0) {
      createWindow();
    }
  });

  app.on('render-process-gone', (_event, _webContents, details) => {
    startupLog('render-process-gone: ' + JSON.stringify(details || {}));
  });

  app.on('child-process-gone', (_event, details) => {
    startupLog('child-process-gone: ' + JSON.stringify(details || {}));
  });

  app.on('before-quit', () => {
    startupLog('before-quit');
    isQuitting = true;
    stopGateway();
  });

  process.on('exit', (code) => {
    startupLog('process exit code=' + code);
    stopGateway();
  });
}

const gotTheLock = app.requestSingleInstanceLock();
startupLog('single-instance lock: ' + gotTheLock);

if (gotTheLock) {
  bootstrap();
} else {
  startAfterLockCheck();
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
