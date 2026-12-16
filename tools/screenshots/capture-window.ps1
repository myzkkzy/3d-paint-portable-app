# アプリを起動し、そのウィンドウだけを PNG に撮る（PR のスクリーンショット用。ADR-020）
#
# ウィンドウの大きさを決め、アプリにウィンドウの中身を描かせて（PrintWindow の PW_RENDERFULLCONTENT）、
# 影を除いた枠（DWM の拡張フレーム）の範囲を切り出す。画面から写さないので、ほかのウィンドウが手前に
# あっても写り込まない（Windows がアプリを前面に出すのを止めることがある）。Vulkan の描画も写る。
# 撮り終えたらアプリを閉じる。
# リサイズや最小化などの操作を挟む撮影は、このスクリプトでは扱わない（その場で書く）。
#
# Qt の DLL は $env:QT_ROOT_DIR\bin から読む（ビルドと同じ環境変数。配布物（dist/）なら不要）。
#
# 例：pwsh tools/screenshots/capture-window.ps1 -Exe build/windows-msvc-debug/3DPPA.exe `
#         -Out $env:TEMP/triangle.png -Arguments '--gpu 0'
param(
    [Parameter(Mandatory)][string]$Exe,
    [Parameter(Mandatory)][string]$Out,
    # アプリに渡す引数（1 つの文字列。例：'--gpu 0'）
    [string]$Arguments = '',
    # ウィンドウの外枠の大きさ（物理ピクセル）。0 なら大きさを変えない（ダイアログなど）
    [int]$Width = 1000,
    [int]$Height = 700,
    # 起動してから撮るまでの待ち時間（秒）。初回の描画が終わるまで待つ
    [double]$WaitSeconds = 3
)
$ErrorActionPreference = 'Stop'

if (-not (Test-Path $Exe -PathType Leaf)) { throw "$Exe がありません" }
$exePath = (Resolve-Path $Exe).Path
$outPath = [System.IO.Path]::GetFullPath($Out, (Get-Location).Path)
New-Item -ItemType Directory -Force (Split-Path $outPath) | Out-Null

Add-Type -AssemblyName System.Drawing
Add-Type @'
using System;
using System.Runtime.InteropServices;
public static class Ppa3dCaptureWin32 {
    [StructLayout(LayoutKind.Sequential)] public struct RECT { public int Left, Top, Right, Bottom; }
    [DllImport("user32.dll")] public static extern bool SetProcessDPIAware();
    [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr hwnd);
    [DllImport("user32.dll")] public static extern bool ShowWindow(IntPtr hwnd, int cmd);
    [DllImport("user32.dll")] public static extern bool MoveWindow(IntPtr hwnd, int x, int y, int w, int h, bool repaint);
    [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr hwnd, out RECT rect);
    [DllImport("user32.dll")] public static extern bool PrintWindow(IntPtr hwnd, IntPtr hdc, uint flags);
    [DllImport("dwmapi.dll")] public static extern int DwmGetWindowAttribute(IntPtr hwnd, int attr, out RECT rect, int size);
    public const int DWMWA_EXTENDED_FRAME_BOUNDS = 9;
    public const int SW_RESTORE = 9;
    // DirectComposition・GPU で描いた中身（Vulkan のスワップチェーン）も描かせる
    public const uint PW_RENDERFULLCONTENT = 2;
}
'@
# 座標を物理ピクセルでそろえる（高 DPI で枠と画面の座標がずれないように）
[Ppa3dCaptureWin32]::SetProcessDPIAware() | Out-Null

# Qt の DLL を、起動するアプリだけに見せる（このシェルの PATH は戻す）
$savedPath = $env:PATH
if ($env:QT_ROOT_DIR) { $env:PATH = (Join-Path $env:QT_ROOT_DIR 'bin') + ';' + $env:PATH }
try {
    $startArgs = @{ FilePath = $exePath; PassThru = $true; WorkingDirectory = (Split-Path $exePath) }
    if ($Arguments) { $startArgs.ArgumentList = $Arguments }
    $process = Start-Process @startArgs
} finally {
    $env:PATH = $savedPath
}

try {
    # メインウィンドウができるまで待つ（最大 20 秒）
    $deadline = (Get-Date).AddSeconds(20)
    do {
        Start-Sleep -Milliseconds 200
        $process.Refresh()
        if ($process.HasExited) { throw "アプリが終了しました（終了コード $($process.ExitCode)）。ログを確認してください" }
    } while ($process.MainWindowHandle -eq [IntPtr]::Zero -and (Get-Date) -lt $deadline)
    $hwnd = $process.MainWindowHandle
    if ($hwnd -eq [IntPtr]::Zero) { throw 'アプリのウィンドウが見つかりません' }

    [Ppa3dCaptureWin32]::ShowWindow($hwnd, [Ppa3dCaptureWin32]::SW_RESTORE) | Out-Null
    if ($Width -gt 0 -and $Height -gt 0) {
        [Ppa3dCaptureWin32]::MoveWindow($hwnd, 80, 80, $Width, $Height, $true) | Out-Null
    }
    [Ppa3dCaptureWin32]::SetForegroundWindow($hwnd) | Out-Null
    Start-Sleep -Seconds $WaitSeconds

    # PrintWindow はウィンドウ全体（GetWindowRect。見えない影も含む）を描くので、
    # 影を除いた DWM の枠の範囲を切り出す
    $window = New-Object Ppa3dCaptureWin32+RECT
    if (-not [Ppa3dCaptureWin32]::GetWindowRect($hwnd, [ref]$window)) { throw 'GetWindowRect が失敗しました' }
    $rect = New-Object Ppa3dCaptureWin32+RECT
    $hr = [Ppa3dCaptureWin32]::DwmGetWindowAttribute($hwnd, [Ppa3dCaptureWin32]::DWMWA_EXTENDED_FRAME_BOUNDS,
        [ref]$rect, [System.Runtime.InteropServices.Marshal]::SizeOf($rect))
    if ($hr -ne 0) { throw "DwmGetWindowAttribute が失敗しました（HRESULT $hr）" }
    $w = $rect.Right - $rect.Left
    $h = $rect.Bottom - $rect.Top

    $whole = New-Object System.Drawing.Bitmap ($window.Right - $window.Left), ($window.Bottom - $window.Top)
    $bitmap = $null
    try {
        $graphics = [System.Drawing.Graphics]::FromImage($whole)
        try {
            $hdc = $graphics.GetHdc()
            try {
                $printed = [Ppa3dCaptureWin32]::PrintWindow($hwnd, $hdc, [Ppa3dCaptureWin32]::PW_RENDERFULLCONTENT)
            } finally {
                $graphics.ReleaseHdc($hdc)
            }
        } finally {
            $graphics.Dispose()
        }
        if (-not $printed) { throw 'PrintWindow が失敗しました' }
        $frame = New-Object System.Drawing.Rectangle ($rect.Left - $window.Left), ($rect.Top - $window.Top), $w, $h
        $bitmap = $whole.Clone($frame, $whole.PixelFormat)
        $bitmap.Save($outPath, [System.Drawing.Imaging.ImageFormat]::Png)
    } finally {
        if ($bitmap) { $bitmap.Dispose() }
        $whole.Dispose()
    }
    Write-Host "撮影しました：$outPath（${w}x${h}）"
} finally {
    if (-not $process.HasExited) {
        $process.CloseMainWindow() | Out-Null
        if (-not $process.WaitForExit(10000)) { $process.Kill() }
    }
}
