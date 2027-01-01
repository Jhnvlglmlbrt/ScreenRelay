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
    public static IntPtr Find(uint pid, IntPtr owner, string expected) {
        IntPtr found = IntPtr.Zero;
        EnumWindows(delegate(IntPtr w, IntPtr unused) {
            if (!Owned(w, pid) || GetWindow(w, 4) != owner) return true;
            var name = new StringBuilder(128);
            GetClassName(w, name, name.Capacity);
            if (name.ToString() != (owner == IntPtr.Zero ? "ScreenRelay.Main.1" : "#32770")) return true;
            var title = new StringBuilder(256);
            GetWindowText(w, title, title.Capacity);
            if (!title.ToString().Contains(expected)) return true;
            found = w;
            return false;
        }, IntPtr.Zero);
        return found;
    }
    public static string ControlText(IntPtr parent, int id) {
        IntPtr control = GetDlgItem(parent, id), result;
        var text = new StringBuilder(512);
        // WM_GETTEXT, including the selected item of a dropdown list.
        if (control == IntPtr.Zero ||
            SendMessageTimeout(control, 13, (IntPtr)text.Capacity, text, 2, 2000, out result) == IntPtr.Zero)
            throw new InvalidOperationException("Cannot read control " + id + ".");
        return text.ToString();
    }
    public static void RequireText(IntPtr parent, int id, string expected) {
        if (ControlText(parent, id) != expected)
            throw new InvalidOperationException("Expected '" + expected + "' on control " + id + ".");
    }
    public static void Command(IntPtr main, int id, bool click) {
        // Never send Start, Choose game, Apply, Connect or the preference checkbox.
        string expected;
        switch (id) {
            case 18: expected = "Extension\u2026"; break;
            case 21: expected = "Movie"; break;
            case 22: expected = "Game"; break;
            case 23: expected = "Why no audio?"; break;
            case 24: expected = "Video\u2026"; break;
            default: throw new ArgumentOutOfRangeException("id");
        }
        RequireText(main, id, expected);
        IntPtr btn = GetDlgItem(main, id);
        if (!IsWindowEnabled(main) || !IsWindowEnabled(btn) || !IsWindowVisible(btn))
            throw new InvalidOperationException("Unavailable button: " + expected);
        // Post asynchronously because WM_COMMAND may open a modal window.
        if (click && !PostMessage(main, 0x0111, (IntPtr)id, btn))
            throw new InvalidOperationException("Cannot click " + expected);
    }
    public static void CloseDialog(uint pid, IntPtr main, IntPtr dialog, string expected, bool cancel) {
        // Recheck identity before sending IDCANCEL (video) or WM_CLOSE (diagnostics).
        if (dialog == IntPtr.Zero || main == dialog || !Owned(main, pid) ||
            Find(pid, main, expected) != dialog)
            throw new InvalidOperationException("Unexpected modal window.");
        if (cancel) RequireText(dialog, 2, "Cancel");
        bool posted = cancel ? PostMessage(dialog, 0x0111, (IntPtr)2, GetDlgItem(dialog, 2))
                             : PostMessage(dialog, 0x0010, IntPtr.Zero, IntPtr.Zero);
        if (!posted) throw new InvalidOperationException("Could not close the modal window.");
    }
    public static bool Returned(uint pid, IntPtr main, IntPtr dialog) {
        return Owned(main, pid) && IsWindowEnabled(main) && !Owned(dialog, pid);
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

function Wait-RelayWindow([System.Diagnostics.Process]$App, [IntPtr]$Owner, [string]$Title = 'ScreenRelay') {
    $timer = [Diagnostics.Stopwatch]::StartNew()
    while ($timer.Elapsed.TotalSeconds -lt 20) {
        if ($App.HasExited) { throw "ScreenRelay exited with code $($App.ExitCode)." }
        $window = [RelayDocs]::Find($App.Id, $Owner, $Title)
        if ($window -ne [IntPtr]::Zero) {
            Start-Sleep -Milliseconds 550
            return $window
        }
        Start-Sleep -Milliseconds 100
    }
    throw "Timed out waiting for '$Title'."
}

function Close-RelayDialog([int]$ProcessId, [IntPtr]$Main, [IntPtr]$Dialog, [string]$Title, [bool]$Cancel) {
    [RelayDocs]::CloseDialog($ProcessId, $Main, $Dialog, $Title, $Cancel)
    $timer = [Diagnostics.Stopwatch]::StartNew()
    while ($timer.Elapsed.TotalSeconds -lt 5) {
        if ([RelayDocs]::Returned($ProcessId, $Main, $Dialog)) { return }
        Start-Sleep -Milliseconds 100
    }
    throw "Settings did not return after closing '$Title'."
}

function Wait-RelayMode([IntPtr]$Main, [string]$Expected) {
    $timer = [Diagnostics.Stopwatch]::StartNew()
    while ($timer.Elapsed.TotalSeconds -lt 5) {
        if ([RelayDocs]::ControlText($Main, 17) -ceq $Expected) {
            Start-Sleep -Milliseconds 250
            [RelayDocs]::RequireText($Main, 17, $Expected)
            return
        }
        Start-Sleep -Milliseconds 100
    }
    throw "Audio source did not switch to '$Expected'."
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
            if ($ok -and (Test-RelayImage $bitmap ($Name -in 'settings.png', 'game.png'))) {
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
    Wait-RelayMode $main 'One Chrome tab'
    [RelayDocs]::Command($main, 18, $false)
    Save-RelayWindow $main $app.Id 'settings.png'

    [RelayDocs]::Command($main, 24, $true)
    $video = Wait-RelayWindow $app $main 'Video settings'
    [RelayDocs]::RequireText($video, 321, 'Frame rate target')
    [RelayDocs]::RequireText($video, 313, 'Show mouse pointer')
    [RelayDocs]::RequireText($video, 315, 'Share only a rectangle')
    [RelayDocs]::RequireText($video, 2, 'Cancel')
    Save-RelayWindow $video $app.Id 'video.png'
    Close-RelayDialog $app.Id $main $video 'Video settings' $true
    Wait-RelayMode $main 'One Chrome tab'

    [RelayDocs]::Command($main, 22, $true)
    Wait-RelayMode $main 'Game only'
    Save-RelayWindow $main $app.Id 'game.png'
    [RelayDocs]::Command($main, 21, $true)
    Wait-RelayMode $main 'One Chrome tab'

    [RelayDocs]::Command($main, 23, $true)
    $diagnostics = Wait-RelayWindow $app $main 'Why no audio'
    Close-RelayDialog $app.Id $main $diagnostics 'Why no audio' $false
    Wait-RelayMode $main 'One Chrome tab'

    [RelayDocs]::Command($main, 18, $true)
    $dialog = Wait-RelayWindow $app $main 'Chrome extension'
    Save-RelayWindow $dialog $app.Id 'extension.png'
    # Leave the extension dialog untouched, including its default Connect button.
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
