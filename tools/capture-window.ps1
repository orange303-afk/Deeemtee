param(
    [string]$ProcessName = "Deeemtee",
    [string]$OutFile = "C:\Users\ilya.viktorov\AppData\Local\Temp\opencode\dmt_ui.png",
    [int]$Width = 0,
    [int]$Height = 0
)

Add-Type -AssemblyName System.Drawing

# PowerShell is DPI-unaware by default, which makes window rects come back
# virtualised and the screenshot clipped on scaled displays.
Add-Type @"
using System;
using System.Runtime.InteropServices;
public class DpiAware {
  [DllImport("user32.dll")] public static extern bool SetProcessDPIAware();
}
"@
[DpiAware]::SetProcessDPIAware() | Out-Null

$source = @"
using System;
using System.Drawing;
using System.Drawing.Imaging;
using System.Runtime.InteropServices;
public class WindowShot {
  [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr hWnd, out RECT r);
  [DllImport("user32.dll")] public static extern bool PrintWindow(IntPtr hWnd, IntPtr hdc, uint flags);
  [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr hWnd);
  [DllImport("user32.dll")] public static extern bool ShowWindow(IntPtr hWnd, int n);
  [DllImport("user32.dll")] public static extern bool SetWindowPos(IntPtr h, IntPtr after, int x, int y, int cx, int cy, uint flags);
  public struct RECT { public int Left; public int Top; public int Right; public int Bottom; }

  public static string Capture(IntPtr h, string path, int w, int hh) {
    ShowWindow(h, 9);
    if (w > 0 && hh > 0) SetWindowPos(h, IntPtr.Zero, 100, 60, w, hh, 0x0004);
    SetForegroundWindow(h);
    System.Threading.Thread.Sleep(900);
    RECT r;
    GetWindowRect(h, out r);
    int cw = r.Right - r.Left, ch = r.Bottom - r.Top;
    using (var bmp = new Bitmap(cw, ch)) {
      using (var g = Graphics.FromImage(bmp)) {
        IntPtr hdc = g.GetHdc();
        PrintWindow(h, hdc, 2);
        g.ReleaseHdc(hdc);
      }
      bmp.Save(path, ImageFormat.Png);
    }
    return cw + "x" + ch;
  }
}
"@

Add-Type -TypeDefinition $source -ReferencedAssemblies System.Drawing

$p = Get-Process $ProcessName -ErrorAction Stop | Select-Object -First 1
$size = [WindowShot]::Capture($p.MainWindowHandle, $OutFile, $Width, $Height)
Write-Output "captured $OutFile ($size)"
