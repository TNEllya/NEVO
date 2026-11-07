using System;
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

    static string _dir;
    static string _logFile;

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
                psi.Arguments = BuildArguments(flags, args);

                // Do not inherit environment variables that break Electron when the
                // client is started from an IDE / agent / Electron-based terminal.
                psi.EnvironmentVariables.Remove("ELECTRON_RUN_AS_NODE");
                psi.EnvironmentVariables.Remove("CHROME_CRASHPAD_PIPE_NAME");

                process = Process.Start(psi);
                Log("attempt " + label + " -> pid=" + process.Id);

                bool started = WaitForStartup(process);
                if (started)
                {
                    Log("attempt " + label + " succeeded");
                    return 0;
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
            "最常见原因：安全软件拦截了 Electron 的启动。\n" +
            "  1) 将整个客户端目录加入 360 安全卫士 / Windows 安全中心的信任（白名单）；\n" +
            "  2) 如装有 EA / BattlEye 等反作弊服务，请临时退出后重试；\n" +
            "  3) 也可运行目录里的 NEVO-debug.bat 抓取日志。\n\n" +
            "详细日志: " + _logFile,
            "NEVO 启动失败", MessageBoxButtons.OK, MessageBoxIcon.Error);
        return 1;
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

    static string BuildArguments(string[] flags, string[] userArgs)
    {
        StringBuilder sb = new StringBuilder();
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
