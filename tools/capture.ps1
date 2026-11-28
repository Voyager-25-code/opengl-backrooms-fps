param(
  [string]$Exe = 'D:\上机准备\BackroomsDemo\build\Release\BackroomsDemo.exe',
  [string[]]$AppArgs = @(),
  [string]$Out = 'D:\上机准备\报告截图\shot.png',
  [int]$Delay = 6
)

$env:Path = 'C:\Windows\System32;C:\Windows;' + $env:Path
Add-Type -AssemblyName System.Drawing
Add-Type @"
using System;
using System.Runtime.InteropServices;
public class W32 {
  [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
  [DllImport("user32.dll")] public static extern bool ShowWindow(IntPtr h, int c);
  [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
  [DllImport("user32.dll")] public static extern bool SetProcessDPIAware();
  [DllImport("user32.dll")] public static extern bool SetWindowPos(IntPtr h, IntPtr after, int x, int y, int cx, int cy, uint flags);
  [DllImport("dwmapi.dll")] public static extern int DwmGetWindowAttribute(IntPtr h, int attr, out RECT r, int size);
  [StructLayout(LayoutKind.Sequential)] public struct RECT { public int Left, Top, Right, Bottom; }
}
"@

# 让本进程按物理像素取窗口矩形与截屏，避免 DPI 虚拟化把 1280x720 缩成 868x517
[W32]::SetProcessDPIAware() | Out-Null

$p = Start-Process $Exe -ArgumentList $AppArgs -PassThru
Start-Sleep -Milliseconds 1200
# 等窗口句柄就绪
$h = [IntPtr]::Zero
for ($i = 0; $i -lt 40; $i++) {
  Start-Sleep -Milliseconds 250
  $p.Refresh()
  $h = $p.MainWindowHandle
  if ($h -ne [IntPtr]::Zero) { break }
}
if ($h -eq [IntPtr]::Zero) { Stop-Process -Id $p.Id -Force; throw '窗口未就绪' }

[W32]::ShowWindow($h, 9) | Out-Null      # SW_RESTORE
[W32]::SetForegroundWindow($h) | Out-Null
# 固定窗口位置，避免被别的窗口压到边缘、截进无关内容
[W32]::SetWindowPos($h, [IntPtr](-1), 60, 60, 0, 0, 0x0001) | Out-Null
Start-Sleep -Milliseconds 1500

# 用 DWM 的“可见边框”矩形：GetWindowRect 会把约 7px 不可见的缩放边框算进去，
# 直接按它截图会把背后窗口的内容带进画面边缘
$r = New-Object W32+RECT
[W32]::DwmGetWindowAttribute($h, 9, [ref]$r, 16) | Out-Null
if (($r.Right - $r.Left) -le 0) { [W32]::GetWindowRect($h, [ref]$r) | Out-Null }
$w = $r.Right - $r.Left
$hgt = $r.Bottom - $r.Top
Start-Sleep -Seconds $Delay   # 让 FPS / 灯光稳定

[W32]::SetForegroundWindow($h) | Out-Null
Start-Sleep -Milliseconds 300

$bmp = New-Object System.Drawing.Bitmap $w, $hgt
$g = [System.Drawing.Graphics]::FromImage($bmp)
$g.CopyFromScreen($r.Left, $r.Top, 0, 0, (New-Object System.Drawing.Size $w, $hgt))
$g.Dispose()
# 再裁掉 3px 边缘，彻底去掉 DWM 边框残留的一两像素背光
$crop = $bmp.Clone((New-Object System.Drawing.Rectangle 3, 0, ($w - 6), ($hgt - 3)), $bmp.PixelFormat)
$crop.Save($Out, [System.Drawing.Imaging.ImageFormat]::Png)
$crop.Dispose(); $bmp.Dispose()

$title = $p.MainWindowTitle
Stop-Process -Id $p.Id -Force
"$Out  ${w}x${hgt}  rect=($($r.Left),$($r.Top))  title=$title"
