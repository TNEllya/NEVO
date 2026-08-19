/**
 * NEVO 前端实时日志模块
 *
 * - 拦截 console.log/info/warn/error/debug，写入内存环形缓冲（最多 1000 条）
 * - 暴露 NevoLog API：getEntries / clear / getFormatted / formatTime
 * - 与 gateway 内存日志缓冲（WS log_get 命令）配合，供设置页"实时日志"
 *   面板统一展示前端 + 网关日志
 */
(function (global) {
  'use strict';

  const MAX_ENTRIES = 1000;
  const entries = [];
  const LEVEL_ORDER = { debug: 0, log: 1, info: 1, warn: 2, error: 3 };

  function formatTime(ts) {
    const d = new Date(ts);
    const p = (n) => String(n).padStart(2, '0');
    return `${p(d.getHours())}:${p(d.getMinutes())}:${p(d.getSeconds())}.${String(d.getMilliseconds()).padStart(3, '0')}`;
  }

  function stringify(arg) {
    if (typeof arg === 'string') return arg;
    if (arg instanceof Error) return `${arg.name}: ${arg.message}${arg.stack ? '\n' + arg.stack : ''}`;
    try {
      const s = JSON.stringify(arg);
      return s === undefined ? String(arg) : s;
    } catch (_) {
      return String(arg);
    }
  }

  function push(level, args) {
    try {
      entries.push({
        t: Date.now(),
        level: level,
        text: args.map(stringify).join(' '),
      });
      if (entries.length > MAX_ENTRIES) {
        entries.splice(0, entries.length - MAX_ENTRIES);
      }
    } catch (_) {}
  }

  // 拦截 console：原始输出保留（DevTools 仍可见），同时进缓冲
  ['log', 'info', 'warn', 'error', 'debug'].forEach((level) => {
    const orig = console[level];
    console[level] = function (...args) {
      push(level, args);
      if (orig) orig.apply(console, args);
    };
  });

  global.NevoLog = {
    getEntries: () => entries.slice(),
    clear: () => { entries.length = 0; },
    getFormatted: (max = MAX_ENTRIES) => {
      const list = entries.length > max ? entries.slice(entries.length - max) : entries;
      return list.map((e) => `[${formatTime(e.t)}] [${e.level.toUpperCase()}] ${e.text}`).join('\n');
    },
    formatTime,
  };
})(window);
