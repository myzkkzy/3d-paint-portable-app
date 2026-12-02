# アプリを起動し、そのウィンドウだけを PNG に撮る（PR のスクリーンショット用。ADR-020）
#
# ウィンドウを前面に出して大きさを決め、影を除いた枠（DWM の拡張フレーム）の範囲を画面から写す。
# 撮り終えたらアプリを閉じる。ほかのウィンドウが重なっていると写り込むので、撮る間は操作しないこと。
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
    [DllImport("dwmapi.dll")] public static extern int DwmGetWindowAttribute(IntPtr hwnd, int attr, out RECT rect, int size);
    public const int DWMWA_EXTENDED_FRAME_BOUNDS = 9;
    public const int SW_RESTORE = 9;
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

    # GetWindowRect は見えない影（リサイズ用の枠）を含み、端に背景が写るので DWM の枠を使う
    $rect = New-Object Ppa3dCaptureWin32+RECT
    $hr = [Ppa3dCaptureWin32]::DwmGetWindowAttribute($hwnd, [Ppa3dCaptureWin32]::DWMWA_EXTENDED_FRAME_BOUNDS,
        [ref]$rect, [System.Runtime.InteropServices.Marshal]::SizeOf($rect))
    if ($hr -ne 0) { throw "DwmGetWindowAttribute が失敗しました（HRESULT $hr）" }
    $w = $rect.Right - $rect.Left
    $h = $rect.Bottom - $rect.Top

    $bitmap = New-Object System.Drawing.Bitmap $w, $h
    $graphics = [System.Drawing.Graphics]::FromImage($bitmap)
    try {
        $graphics.CopyFromScreen($rect.Left, $rect.Top, 0, 0, $bitmap.Size)
        $bitmap.Save($outPath, [System.Drawing.Imaging.ImageFormat]::Png)
    } finally {
        $graphics.Dispose()
        $bitmap.Dispose()
    }
    Write-Host "撮影しました：$outPath（${w}x${h}）"
} finally {
    if (-not $process.HasExited) {
        $process.CloseMainWindow() | Out-Null
        if (-not $process.WaitForExit(10000)) { $process.Kill() }
    }
}
