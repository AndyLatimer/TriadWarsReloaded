# game.ps1 -Keys 0x39,0x12 [-Click x,y] [-Shot name] : focus Triad Wars, tap scan codes / click, screenshot the game monitor
param([int[]]$Keys = @(), [int[]]$Click = @(), [string]$Shot = "", [int]$Hold = 120, [int]$Wait = 1500)
Add-Type @'
using System; using System.Runtime.InteropServices;
public static class K2 {
  [StructLayout(LayoutKind.Sequential)] public struct KI { public ushort vk; public ushort scan; public uint flags; public uint time; public IntPtr extra; }
  [StructLayout(LayoutKind.Explicit, Size=40)] public struct INPUT { [FieldOffset(0)] public uint type; [FieldOffset(8)] public KI ki; }
  [DllImport("user32.dll")] public static extern uint SendInput(uint n, INPUT[] i, int size);
  [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
  [DllImport("user32.dll")] public static extern IntPtr GetForegroundWindow();
  [DllImport("user32.dll")] public static extern bool SetCursorPos(int x, int y);
  [DllImport("user32.dll")] public static extern void mouse_event(uint f, uint dx, uint dy, uint d, IntPtr e);
  [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
  [StructLayout(LayoutKind.Sequential)] public struct RECT { public int l, t, r, b; }
  public static void Tap(ushort scan, int ms) {
    var a = new INPUT[1]; a[0].type = 1; a[0].ki.scan = scan; a[0].ki.flags = 8; SendInput(1, a, 40);
    System.Threading.Thread.Sleep(ms);
    a[0].ki.flags = 8 | 2; SendInput(1, a, 40);
  }
  public static void Click(int x, int y) { SetCursorPos(x, y); System.Threading.Thread.Sleep(150); mouse_event(2, 0, 0, 0, IntPtr.Zero); System.Threading.Thread.Sleep(80); mouse_event(4, 0, 0, 0, IntPtr.Zero); }
}
'@
$p = Get-Process TriadWars -ErrorAction Stop
[K2]::SetForegroundWindow($p.MainWindowHandle) | Out-Null
Start-Sleep -Milliseconds 600
$r = New-Object K2+RECT
[K2]::GetWindowRect($p.MainWindowHandle, [ref]$r) | Out-Null
"window rect: $($r.l),$($r.t) - $($r.r),$($r.b)  foreground=$([K2]::GetForegroundWindow() -eq $p.MainWindowHandle)"
foreach ($k in $Keys) { [K2]::Tap([uint16]$k, $Hold); Start-Sleep -Milliseconds 400 }
if ($Click.Count -eq 2) { [K2]::Click($r.l + $Click[0], $r.t + $Click[1]) }
Start-Sleep -Milliseconds $Wait
if ($Shot) {
  Add-Type -AssemblyName System.Drawing
  $w = $r.r - $r.l; $h = $r.b - $r.t
  $bmp = New-Object System.Drawing.Bitmap $w, $h
  $g = [System.Drawing.Graphics]::FromImage($bmp); $g.CopyFromScreen($r.l, $r.t, 0, 0, $bmp.Size)
  $small = New-Object System.Drawing.Bitmap $bmp, ([int]($w / 2)), ([int]($h / 2))
  $small.Save((Join-Path $PSScriptRoot "$Shot.png"), [System.Drawing.Imaging.ImageFormat]::Png); $g.Dispose()
}
