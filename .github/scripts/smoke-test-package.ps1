# 配布する zip を展開して起動し、開発環境の無い PC でも動くかを確かめる（#88、ADR-051）
#   別の PC での確認の代わりに、release.yml が zip を作ったのとは別のランナーで実行する。ローカルでも使える。
#   - 空白・日本語・ハングルを含むフォルダに展開する（どの言語の Windows でも、その文字コードで表せない文字が入る）
#   - PATH を Windows のフォルダ（と -ExtraPath）だけにして起動する（Qt や開発環境の DLL を見せない）
#   - ウィンドウが出て、しばらく動き続け、閉じると終了コード 0 で終わること
#   - Qt と VC++ ランタイムの DLL が、すべて展開したフォルダから読まれていること
#     （ランナーの System32 には VC++ ランタイムがあるので、起動できただけでは同梱漏れが分からない）
#   - ログに、描画の準備（Swapchain created）があり、エラーが無いこと
#
# 例：pwsh .github/scripts/smoke-test-package.ps1 -Zip 3DPPA-v0.5.0-windows-x64.zip -WorkDir $env:TEMP/smoke -Gpu 0
param(
    [Parameter(Mandatory)][string]$Zip,
    # 展開先とスクリーンショットの置き場所。展開先（WorkDir の下のフォルダ）は作り直す
    [Parameter(Mandatory)][string]$WorkDir,
    # PATH に足すフォルダ（CI では lavapipe のローダーの場所）
    [string]$ExtraPath = '',
    # GPU の番号。-1 ならアプリに任せる
    [int]$Gpu = -1,
    [int]$RunSeconds = 5
)
$ErrorActionPreference = 'Stop'

$zipPath = (Resolve-Path $Zip).Path
New-Item -ItemType Directory -Force $WorkDir | Out-Null
$work = (Resolve-Path $WorkDir).Path
$target = Join-Path $work '展開 テスト 한글'
if (Test-Path $target) { Remove-Item -Recurse -Force $target }
Expand-Archive -Path $zipPath -DestinationPath $target
$root = Join-Path $target '3DPPA'
$exe = Join-Path $root '3DPPA.exe'
if (-not (Test-Path $exe)) { throw 'zip の中に 3DPPA/3DPPA.exe がありません' }
$log = Join-Path $root 'logs/3DPPA.log'

Add-Type -AssemblyName System.Drawing
Add-Type @'
using System;
using System.Runtime.InteropServices;
public static class Ppa3dSmoke {
    [StructLayout(LayoutKind.Sequential)] public struct RECT { public int Left, Top, Right, Bottom; }
    [DllImport("user32.dll")] public static extern bool SetProcessDPIAware();
    [DllImport("kernel32.dll")] public static extern uint SetErrorMode(uint mode);
    [DllImport("user32.dll")] public static extern bool SetWindowPos(IntPtr hwnd, IntPtr after, int x, int y, int w, int h, uint flags);
    [DllImport("dwmapi.dll")] public static extern int DwmGetWindowAttribute(IntPtr hwnd, int attr, out RECT rect, int size);
}
'@
[Ppa3dSmoke]::SetProcessDPIAware() | Out-Null

# 起動するアプリだけに、開発環境の無い PC と同じ環境変数を見せる
$saved = @{ PATH = $env:PATH; QT_ROOT_DIR = $env:QT_ROOT_DIR; QT_PLUGIN_PATH = $env:QT_PLUGIN_PATH }
$process = $null
# DLL が足りないときに Windows のダイアログを出さず、すぐに終了させる（SEM_FAILCRITICALERRORS。子プロセスに引き継がれる）
$savedErrorMode = [Ppa3dSmoke]::SetErrorMode(1)
try {
    $env:PATH = (@("$env:SystemRoot\System32", $env:SystemRoot, $ExtraPath) | Where-Object { $_ }) -join ';'
    $env:QT_ROOT_DIR = $null
    $env:QT_PLUGIN_PATH = $null
    # Start-Process はシェルを通して起動し、エラーの扱い（SetErrorMode）を引き継ぐとは限らないので使わない
    $start = [System.Diagnostics.ProcessStartInfo]::new($exe)
    $start.WorkingDirectory = $root
    $start.UseShellExecute = $false
    if ($Gpu -ge 0) { $start.Arguments = "--gpu $Gpu" }
    $process = [System.Diagnostics.Process]::Start($start)
} finally {
    [Ppa3dSmoke]::SetErrorMode($savedErrorMode) | Out-Null
    foreach ($name in $saved.Keys) { Set-Item "env:$name" $saved[$name] }
}

try {
    # ウィンドウ（最大 60 秒。ランナーの初回起動は遅い）
    $deadline = (Get-Date).AddSeconds(60)
    do {
        Start-Sleep -Milliseconds 300
        $process.Refresh()
        if ($process.HasExited) { throw "アプリが終了しました（終了コード $($process.ExitCode)）" }
    } while ($process.MainWindowHandle -eq [IntPtr]::Zero -and (Get-Date) -lt $deadline)
    $hwnd = $process.MainWindowHandle
    if ($hwnd -eq [IntPtr]::Zero) { throw 'アプリのウィンドウが出ません' }
    # ほかのウィンドウが写り込まないよう最前面に置く（HWND_TOPMOST。NOSIZE | NOMOVE）
    [Ppa3dSmoke]::SetWindowPos($hwnd, [IntPtr]::new(-1), 0, 0, 0, 0, 3) | Out-Null
    Start-Sleep -Seconds $RunSeconds
    $process.Refresh()
    if ($process.HasExited) { throw "起動の後にアプリが終了しました（終了コード $($process.ExitCode)）" }

    $rect = New-Object Ppa3dSmoke+RECT
    $size = [System.Runtime.InteropServices.Marshal]::SizeOf($rect)
    if ([Ppa3dSmoke]::DwmGetWindowAttribute($hwnd, 9, [ref]$rect, $size) -eq 0) {
        $bitmap = New-Object System.Drawing.Bitmap ($rect.Right - $rect.Left), ($rect.Bottom - $rect.Top)
        $graphics = [System.Drawing.Graphics]::FromImage($bitmap)
        $graphics.CopyFromScreen($rect.Left, $rect.Top, 0, 0, $bitmap.Size)
        $bitmap.Save((Join-Path $work 'smoke-test.png'), [System.Drawing.Imaging.ImageFormat]::Png)
        $graphics.Dispose()
        $bitmap.Dispose()
    }

    # 同梱した DLL を使っているか（msvcp_win.dll は Windows の部品なので対象外）
    $bundled = @($process.Modules | ForEach-Object FileName |
        Where-Object { (Split-Path $_ -Leaf) -match '^(Qt6.*|qwindows|msvcp140.*|vcruntime140.*|concrt140)\.dll$' })
    $outside = @($bundled | Where-Object { -not $_.StartsWith("$root\", [StringComparison]::OrdinalIgnoreCase) })
    if ($outside) { throw "配布物の外の DLL を読んでいます：$($outside -join '、')" }
    foreach ($name in 'Qt6Core.dll', 'Qt6Gui.dll', 'Qt6Widgets.dll', 'qwindows.dll', 'vcruntime140.dll', 'msvcp140.dll') {
        if (-not ($bundled | Where-Object { (Split-Path $_ -Leaf) -eq $name })) { throw "$name が読まれていません" }
    }

    # 普通に閉じて終わるか
    if (-not $process.CloseMainWindow()) { throw 'ウィンドウを閉じられません（エラーのダイアログが出ている可能性があります）' }
    if (-not $process.WaitForExit(15000)) { throw '閉じてもアプリが終わりません' }
    if ($process.ExitCode -ne 0) { throw "終了コードが 0 ではありません：$($process.ExitCode)" }

    if (-not (Test-Path $log)) { throw 'logs/3DPPA.log がありません' }
    $lines = Get-Content $log -Encoding utf8
    if (-not ($lines -match 'Swapchain created')) { throw 'ログに描画の準備（Swapchain created）がありません' }
    $errors = @($lines -match '\[(error|critical)\]')
    if ($errors) { throw "ログにエラーがあります：$($errors[0])" }
    if (-not (Test-Path (Join-Path $root 'settings.ini'))) { throw 'settings.ini が exe の隣に保存されていません' }
    Write-Output "起動の確認 OK：$(Split-Path $zipPath -Leaf)（同梱の DLL $($bundled.Count) 個を使用）"
} finally {
    if (-not $process.HasExited) { $process.Kill() }
    if (Test-Path $log) {
        Copy-Item $log (Join-Path $work 'smoke-test.log')
        Get-Content $log -Encoding utf8 | ForEach-Object { Write-Host "  $_" }
    }
}
