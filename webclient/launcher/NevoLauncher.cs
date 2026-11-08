using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.Text;
using System.Threading;
using System.Windows.Forms;

// NEVO client launcher.
//
// Why this exists:
//   On some Windows machines (security software / anti-cheat drivers / hardened
//   OS builds) Chromium's sandbox initialization crashes the Electron browser
//   process with STATUS_BREAKPOINT (0x80000003) before any application JS runs.
//   Users only see "double click does nothing". This launcher starts the real
//   runtime (NEVO-runtime.exe) with the default arguments first, and if it dies
//   immediately, retries with sandbox/GPU flags that are known to bypass such
//   environment problems. Every attempt is logged to launch.log next to the exe.
static class NevoLauncher
{
    const int StartupTimeoutMs = 12000;
    const int AliveNoWindowGraceMs = 5000;
    // After the window appears, keep watching: overlay injections (e.g. GamePP
    // GPP64.dll) can crash the runtime a few seconds after the UI is shown.
    const int StabilityWindowMs = 15000;

    static string _dir;
    static string _logFile;
    static string _userDataDir;

    [STAThread]
    static int Main(string[] args)
    {
        _dir = AppDomain.CurrentDomain.BaseDirectory;
        _logFile = Path.Combine(_dir, "launch.log");
        Log("launcher start; args=[" + string.Join(" ", args) + "]");

        string runtime = Path.Combine(_dir, "NEVO-runtime.exe");
        if (!File.Exists(runtime))
        {
            Log("runtime missing: " + runtime);
            MessageBox.Show(
                "未找到 NEVO-runtime.exe，客户端文件不完整。\n\n请重新解压完整客户端目录。",
                "NEVO 启动失败", MessageBoxButtons.OK, MessageBoxIcon.Error);
            return 2;
        }

        // Preflight: if no client runtime is running, any nevo_gateway.exe left
        // behind belongs to a previous hard crash. Clean it up so port 8088 is
        // free and the next start is not misdetected as "another instance".
        try
        {
            int runningRuntimes = Process.GetProcessesByName("NEVO-runtime").Length;
            Log("preflight: running NEVO-runtime processes=" + runningRuntimes);
            if (runningRuntimes == 0)
            {
                KillProcessesByName("nevo_gateway", "stale gateway");
            }
        }
        catch (Exception ex)
        {
            Log("preflight cleanup failed: " + ex.Message);
        }
        LogOverlayProcesses();

        // Portable profile: keep Electron's userData (lock file, cache, settings)
        // inside the client directory. Writing to %APPDATA% is frequently blocked
        // by security software for unsigned apps, which makes the single-instance
        // lock and cache initialization fail.
        _userDataDir = Path.Combine(_dir, "userdata");
        try
        {
            Directory.CreateDirectory(_userDataDir);
            Log("portable userData dir: " + _userDataDir);
        }
        catch (Exception ex)
        {
            Log("create portable userData dir failed: " + ex.Message);
            _userDataDir = null;
        }

        // Best-effort: stop GamePP's scheduled task. Its injected GPP64.dll can
        // crash Electron a few seconds after the window appears.
        if (Process.GetProcessesByName("GamePPLite").Length > 0 ||
            Process.GetProcessesByName("GPPPlatform").Length > 0)
        {
            Log("GamePP detected; ending its scheduled task (best effort)");
            RunHidden("schtasks.exe", "/End /TN GamePlusPlus");
        }

        // Ordered by least invasive first. The default attempt keeps Chromium
        // sandbox enabled; fallbacks are used only when it crashes immediately.
        string[][] attempts =
        {
            new string[0],
            new[] { "--no-sandbox" },
            new[] { "--no-sandbox", "--disable-gpu" },
            new[] { "--no-sandbox", "--disable-gpu", "--disable-gpu-compositing", "--in-process-gpu" },
            new[] { "--no-sandbox", "--disable-features=RendererCodeIntegrity" },
            new[] { "--no-sandbox", "--single-process" },
        };

        int lastExitCode = 0;

        foreach (string[] flags in attempts)
        {
            Process process = null;
            string label = flags.Length == 0 ? "(default)" : string.Join(" ", flags);
            try
            {
                ProcessStartInfo psi = new ProcessStartInfo(runtime);
                psi.WorkingDirectory = _dir;
                psi.UseShellExecute = false;
                psi.CreateNoWindow = true;
                psi.Arguments = BuildArguments(flags, args, _userDataDir);

                // Do not inherit environment variables that break Electron when the
                // client is started from an IDE / agent / Electron-based terminal.
                psi.EnvironmentVariables.Remove("ELECTRON_RUN_AS_NODE");
                psi.EnvironmentVariables.Remove("CHROME_CRASHPAD_PIPE_NAME");

                process = Process.Start(psi);
                Log("attempt " + label + " -> pid=" + process.Id);

                bool started = WaitForStartup(process);
                if (started)
                {
                    Log("attempt " + label + " window appeared; monitoring stability for " +
                        (StabilityWindowMs / 1000) + "s");
                    if (WaitForStability(process))
                    {
                        Log("attempt " + label + " stable; launcher exiting");
                        return 0;
                    }
                    lastExitCode = process.HasExited ? process.ExitCode : 0;
                    Log("attempt " + label + " crashed after UI shown; exit=" + FormatCode(lastExitCode));
                    if (lastExitCode == 0)
                    {
                        Log("normal quit during stability window; launcher exiting");
                        return 0;
                    }
                    CleanupAfterCrash();
                    continue;
                }

                lastExitCode = process.HasExited ? process.ExitCode : 0;
                Log("attempt " + label + " failed; exit=" + FormatCode(lastExitCode));

                // A clean exit usually means "another instance is already running"
                // (the runtime focuses it and exits). Treat it as success.
                if (lastExitCode == 0)
                {
                    Log("clean exit (existing instance or normal quit); not retrying");
                    return 0;
                }
            }
            catch (Exception ex)
            {
                Log("attempt " + label + " exception: " + ex.Message);
            }
            // NOTE: no finally-kill here. On success we return 0 and must leave the
            // runtime process running. WaitForStartup() only returns false when the
            // process actually exited, so nothing needs cleaning up here.
        }

        Log("all attempts failed; last exit=" + FormatCode(lastExitCode));
        MessageBox.Show(
            "NEVO 启动失败（运行时以 " + FormatCode(lastExitCode) + " 退出）。\n\n" +
            "最常见原因：安全软件/游戏覆盖层向进程注入 DLL 后导致 Electron 崩溃。\n" +
            "  1) 退出或卸载 游戏加加(GamePP)、360 主动防御、EA/BattlEye 覆盖层后重试；\n" +
            "  2) 将整个客户端目录加入安全软件信任（白名单）；\n" +
            "  3) 也可运行目录里的 NEVO-debug.bat 抓取日志。\n\n" +
            "详细日志: " + _logFile,
            "NEVO 启动失败", MessageBoxButtons.OK, MessageBoxIcon.Error);
        return 1;
    }

    // Keep watching after the window appears: injected overlay DLLs (GamePP
    // GPP64.dll / EA overlay) can raise an access violation a few seconds later.
    static bool WaitForStability(Process process)
    {
        Stopwatch sw = Stopwatch.StartNew();
        while (sw.ElapsedMilliseconds < StabilityWindowMs)
        {
            if (process.HasExited) return false;
            Thread.Sleep(300);
        }
        return true;
    }

    static void RunHidden(string file, string arguments)
    {
        try
        {
            ProcessStartInfo psi = new ProcessStartInfo(file, arguments);
            psi.UseShellExecute = false;
            psi.CreateNoWindow = true;
            psi.WindowStyle = ProcessWindowStyle.Hidden;
            Process p = Process.Start(psi);
            if (p != null) p.WaitForExit(5000);
        }
        catch (Exception ex)
        {
            Log("RunHidden " + file + " failed: " + ex.Message);
        }
    }

    static void CleanupAfterCrash()
    {
        KillProcessesByName("nevo_gateway", "gateway after crash");
        Thread.Sleep(500);
    }

    static void KillProcessesByName(string name, string label)
    {
        int killed = 0;
        foreach (Process p in Process.GetProcessesByName(name))
        {
            try
            {
                p.Kill();
                killed++;
            }
            catch (Exception ex)
            {
                Log("kill " + label + " pid=" + p.Id + " failed: " + ex.Message);
            }
        }
        if (killed > 0) Log("killed " + killed + " " + label + " process(es)");
    }

    // Log known overlay/security processes that are known to inject DLLs into
    // Electron and crash it. Helpful when the client still fails on user machines.
    static void LogOverlayProcesses()
    {
        string[] names =
        {
            "GamePPLite", "GPPPlatform", "GPP_USB_Center", "GamePP",
            "EAAntiCheat.GameService", "360Tray", "ZhuDongFangYu",
        };
        List<string> found = new List<string>();
        foreach (string name in names)
        {
            try
            {
                if (Process.GetProcessesByName(name).Length > 0) found.Add(name);
            }
            catch { /* ignore */ }
        }
        if (found.Count > 0)
        {
            Log("overlay-like processes running: " + string.Join(",", found.ToArray()));
        }
    }

    static bool WaitForStartup(Process process)
    {
        Stopwatch sw = Stopwatch.StartNew();
        while (sw.ElapsedMilliseconds < StartupTimeoutMs)
        {
            if (process.HasExited) return false;
            process.Refresh();
            if (process.MainWindowHandle != IntPtr.Zero) return true;
            Thread.Sleep(150);
        }

        if (process.HasExited) return false;

        // Process is alive but no top-level window yet: give it a grace period.
        Thread.Sleep(AliveNoWindowGraceMs);
        process.Refresh();
        return !process.HasExited;
    }

    static string BuildArguments(string[] flags, string[] userArgs, string userDataDir)
    {
        StringBuilder sb = new StringBuilder();
        if (!string.IsNullOrEmpty(userDataDir))
        {
            sb.Append("--user-data-dir=\"").Append(userDataDir).Append("\" ");
        }
        foreach (string flag in flags)
        {
            sb.Append(flag).Append(' ');
        }
        foreach (string arg in userArgs)
        {
            if (arg.IndexOf(' ') >= 0 || arg.IndexOf('"') >= 0)
            {
                sb.Append('"').Append(arg.Replace("\"", "\\\"")).Append('"');
            }
            else
            {
                sb.Append(arg);
            }
            sb.Append(' ');
        }
        return sb.ToString().Trim();
    }

    static string FormatCode(int code)
    {
        return "0x" + unchecked((uint)code).ToString("X8");
    }

    static void Log(string message)
    {
        try
        {
            File.AppendAllText(
                _logFile,
                DateTime.Now.ToString("yyyy-MM-dd HH:mm:ss.fff") + " " + message + Environment.NewLine,
                Encoding.UTF8);
        }
        catch { /* logging must never break startup */ }
    }
}
