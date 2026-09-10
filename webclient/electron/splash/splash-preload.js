// ============================================================
// NEVO 启动动画 preload（生产版）
// 向 splash.html 注入桥接标记（页面据此进入嵌入模式、关闭模拟循环），
// 并把主进程事件转发给页面 NevoSplash API。
// ============================================================
const { contextBridge, ipcRenderer } = require("electron");

contextBridge.exposeInMainWorld("NevoSplashBridge", true);

ipcRenderer.on("splash:progress", (_e, v) => {
  window.NevoSplash && window.NevoSplash.setProgress(v);
});
ipcRenderer.on("splash:indeterminate", (_e, on) => {
  window.NevoSplash && window.NevoSplash.setIndeterminate(on);
});
ipcRenderer.on("splash:finish", () => {
  window.NevoSplash && window.NevoSplash.finish();
});
