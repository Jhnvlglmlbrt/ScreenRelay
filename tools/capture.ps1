#Requires -Version 5.1
# Run against the English SCREENRELAY_DOCS build on a clean Windows runner.
[CmdletBinding()]
param(
    [Parameter(Mandatory)][string]$Exe,
    [Parameter(Mandatory)][string]$OutputDir
)
Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'
$program = (Resolve-Path -LiteralPath $Exe).ProviderPath
$destination = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($OutputDir)
[void][System.IO.Directory]::CreateDirectory($destination)

# Never start a saved LIVE session or open a pre-existing registration dialog.
if ((Test-Path 'HKCU:\Software\ScreenRelay') -or
    (Test-Path 'HKCU:\Software\Google\Chrome\NativeMessagingHosts\com.screenrelay.tab')) {
    throw 'Capture needs a clean Windows user profile.'
}
Add-Type -AssemblyName System.Drawing
Add-Type -TypeDefinition @'
using System;
using System.Runtime.InteropServices;
using System.Text;
public static class RelayDocs {
    [StructLayout(LayoutKind.Sequential)] public struct Rect {
        public int L, T, R, B;
        public int Width { get { return R - L; } }
        public int Height { get { return B - T; } }
    }
    private delegate bool Visitor(IntPtr w, IntPtr param);
    [DllImport("user32")] static extern bool EnumWindows(Visitor fn, IntPtr param);
    [DllImport("user32")] static extern uint GetWindowThreadProcessId(IntPtr w, out uint pid);
    [DllImport("user32")] static extern IntPtr GetWindow(IntPtr w, uint cmd);
    [DllImport("user32")] static extern bool GetWindowRect(IntPtr w, out Rect bounds);
    [DllImport("user32")] static extern bool IsWindowVisible(IntPtr w);
    [DllImport("user32")] static extern bool IsIconic(IntPtr w);
    [DllImport("user32")] static extern bool IsWindowEnabled(IntPtr w);
    [DllImport("user32", CharSet=CharSet.Unicode)] static extern int GetClassName(IntPtr w, StringBuilder s, int n);
    [DllImport("user32", CharSet=CharSet.Unicode)] static extern int GetWindowText(IntPtr w, StringBuilder s, int n);
    [DllImport("user32")] static extern IntPtr GetDlgItem(IntPtr w, int id);
    [DllImport("user32", CharSet=CharSet.Unicode)] static extern IntPtr SendMessageTimeout(
        IntPtr w, uint message, IntPtr wp, StringBuilder lp, uint flags, uint ms, out IntPtr result);
    [DllImport("user32", CharSet=CharSet.Unicode)] static extern bool PostMessage(IntPtr w, uint message, IntPtr wp, IntPtr lp);
    [DllImport("user32")] static extern bool PrintWindow(IntPtr w, IntPtr dc, uint options);
    [DllImport("user32")] static extern IntPtr GetWindowDC(IntPtr w);
    [DllImport("user32")] static extern int ReleaseDC(IntPtr w, IntPtr dc);
    [DllImport("gdi32")] static extern bool BitBlt(IntPtr dest, int x, int y, int width, int height,
        IntPtr source, int sx, int sy, uint rop);
    [DllImport("dwmapi")] static extern int DwmGetWindowAttribute(IntPtr w, uint attr, out Rect r, int size);
    [DllImport("user32")] public static extern IntPtr SetThreadDpiAwarenessContext(IntPtr mode);

    static bool Owned(IntPtr w, uint pid) {
        uint actual;
        return GetWindowThreadProcessId(w, out actual) != 0 && actual == pid &&
               IsWindowVisible(w) && !IsIconic(w);
    }
    public static IntPtr Find(uint pid, IntPtr owner) {
        IntPtr found = IntPtr.Zero;
        EnumWindows(delegate(IntPtr w, IntPtr unused) {
            if (!Owned(w, pid) || GetWindow(w, 4) != owner) return true;
            var name = new StringBuilder(128);
            GetClassName(w, name, name.Capacity);
            if (name.ToString() != (owner == IntPtr.Zero ? "ScreenRelay.Main.1" : "#32770")) return true;
            var title = new StringBuilder(256);
            GetWindowText(w, title, title.Capacity);
            if (!title.ToString().Contains("ScreenRelay")) return true;
            found = w;
            return false;
        }, IntPtr.Zero);
        return found;
    }
    public static void CheckButton(IntPtr main, bool click) {
        IntPtr btn = GetDlgItem(main, 18), result;
        var title = new StringBuilder(128);
        if (btn == IntPtr.Zero || !IsWindowEnabled(btn) ||
            SendMessageTimeout(btn, 13, (IntPtr)title.Capacity, title, 2, 2000, out result) == IntPtr.Zero ||
            title.ToString().IndexOf("Extension", StringComparison.OrdinalIgnoreCase) < 0)
            throw new InvalidOperationException("Expected the enabled English Extension button (C_TV=18).");
        // Post asynchronously: handling WM_COMMAND opens a modal TaskDialog.
        if (click && !PostMessage(main, 0x0111, (IntPtr)18, btn))
            throw new InvalidOperationException("Cannot open the extension dialog.");
    }
    public static Rect Bounds(IntPtr w) {
        Rect r;
        if (!GetWindowRect(w, out r) || r.Width < 180 || r.Height < 100 || r.Width > 4096 || r.Height > 4096)
            throw new InvalidOperationException("Unexpected window bounds.");
        return r;
    }
    public static Rect Frame(IntPtr w, Rect outer) {
        Rect r;
        if (DwmGetWindowAttribute(w, 9, out r, Marshal.SizeOf(typeof(Rect))) == 0 &&
            r.L >= outer.L && r.T >= outer.T && r.R <= outer.R && r.B <= outer.B &&
            r.Width > 150 && r.Height > 80) return r;
        return outer;
    }
    public static bool Render(IntPtr w, uint pid, IntPtr dc, Rect r, int pass) {
        if (!Owned(w, pid)) return false;
        if (pass < 2) return PrintWindow(w, dc, pass == 0 ? 2u : 0u);
        // Only use the target window's DC. Reject occluded windows on the fallback.
        IntPtr above = w;
        for (int i = 0; i < 2048; ++i) {
            above = GetWindow(above, 3);
            if (above == IntPtr.Zero) break;
            Rect a;
            if (IsWindowVisible(above) && !IsIconic(above) && GetWindowRect(above, out a) &&
                a.L < r.R && a.R > r.L && a.T < r.B && a.B > r.T) return false;
        }
        if (above != IntPtr.Zero) return false;
        IntPtr src = GetWindowDC(w);
        if (src == IntPtr.Zero) return false;
        try { return BitBlt(dc, 0, 0, r.Width, r.Height, src, 0, 0, 0x00CC0020); }
        finally { ReleaseDC(w, src); }
    }
}
'@

function Wait-RelayWindow([System.Diagnostics.Process]$App, [IntPtr]$Owner) {
    $timer = [Diagnostics.Stopwatch]::StartNew()
    while ($timer.Elapsed.TotalSeconds -lt 20) {
        if ($App.HasExited) { throw "ScreenRelay exited with code $($App.ExitCode)." }
        $window = [RelayDocs]::Find($App.Id, $Owner)
        if ($window -ne [IntPtr]::Zero) {
            Start-Sleep -Milliseconds 550
            return $window
        }
        Start-Sleep -Milliseconds 100
    }
    throw 'Timed out waiting for a ScreenRelay window.'
}

function Test-RelayImage([Drawing.Bitmap]$Bitmap, [bool]$Settings) {
    # Inspect the interior so a painted title bar alone cannot pass.
    $dark = 0
    $light = 0
    $navy = 0
    for ($y = 40; $y -lt $Bitmap.Height - 18; $y += 4) {
        for ($x = 20; $x -lt $Bitmap.Width - 20; $x += 5) {
            $p = $Bitmap.GetPixel($x, $y)
            if ($p.R + $p.G + $p.B -gt 648) { $light++ }
            if ($p.R + $p.G + $p.B -lt 420) { $dark++ }
            if ($p.R -eq 21 -and $p.G -eq 35 -and $p.B -eq 57) { $navy++ }
        }
    }
    return ($light -gt 80 -and $dark -gt 12 -and (!$Settings -or $navy -gt 100))
}

function Save-RelayWindow([IntPtr]$Window, [int]$ProcessId, [string]$Name) {
    for ($attempt = 0; $attempt -lt 6; $attempt++) {
        $outer = [RelayDocs]::Bounds($Window)
        $frame = [RelayDocs]::Frame($Window, $outer)
        $format = [Drawing.Imaging.PixelFormat]::Format32bppRgb
        $bitmap = [Drawing.Bitmap]::new($outer.Width, $outer.Height, $format)
        try {
            $graphics = [Drawing.Graphics]::FromImage($bitmap)
            try {
                $dc = $graphics.GetHdc()
                try { $ok = [RelayDocs]::Render($Window, $ProcessId, $dc, $outer, ($attempt % 3)) }
                finally { $graphics.ReleaseHdc($dc) }
            } finally { $graphics.Dispose() }
            if ($ok -and (Test-RelayImage $bitmap ($Name -eq 'settings.png'))) {
                $region = [Drawing.Rectangle]::new(($frame.L - $outer.L), ($frame.T - $outer.T), $frame.Width, $frame.Height)
                $crop = $bitmap.Clone($region, $format)
                try { $crop.Save((Join-Path $destination $Name), [Drawing.Imaging.ImageFormat]::Png) }
                finally { $crop.Dispose() }
                Write-Host "Captured $Name ($($frame.Width) x $($frame.Height))."
                return
            }
        } finally { $bitmap.Dispose() }
        Start-Sleep -Milliseconds 300
    }
    throw "Unable to capture nonblank content for $Name."
}

$previousDpi = [RelayDocs]::SetThreadDpiAwarenessContext([IntPtr](-4))
$app = $null
try {
    $app = Start-Process -FilePath $program -WorkingDirectory (Split-Path -Parent $program) -PassThru
    $main = Wait-RelayWindow $app ([IntPtr]::Zero)
    [RelayDocs]::CheckButton($main, $false)
    Save-RelayWindow $main $app.Id 'settings.png'
    [RelayDocs]::CheckButton($main, $true)
    $dialog = Wait-RelayWindow $app $main
    Save-RelayWindow $dialog $app.Id 'extension.png'
    # Do not confirm, send Enter or click any task dialog buttons.
} finally {
    if ($null -ne $app) {
        try {
            if (!$app.HasExited) {
                $app.Kill()
                [void]$app.WaitForExit(5000)
            }
        } finally { $app.Dispose() }
    }
    if ($previousDpi -ne [IntPtr]::Zero) {
        [void][RelayDocs]::SetThreadDpiAwarenessContext($previousDpi)
    }
}
