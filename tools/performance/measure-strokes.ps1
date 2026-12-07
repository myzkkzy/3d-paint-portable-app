# アプリを --measure-strokes で起動し、同じ動きのストロークを繰り返して、ログの計測結果を表示する（#87、ADR-049）
#
# マウスとキーボードを実際に動かすので、計測の間は PC に触らないこと。モデルは make_sphere.py で作る。
# 目標値と比べるときは Release ビルドで測る（Debug は Validation Layer の負荷が入る）。
# テクスチャの解像度は exe の隣の settings.ini で指定する。終わったら元の settings.ini に戻す。
# Qt の DLL は $env:QT_ROOT_DIR\bin から読む（ビルドと同じ環境変数。配布物（dist/）なら不要）。
#
# 例：pwsh tools/performance/measure-strokes.ps1 -Exe build/windows-msvc-release/3DPPA.exe `
#         -Model build/performance/sphere-100k.obj -Gpu 0 -Resolution 4K
param(
    [Parameter(Mandatory)][string]$Exe,
    [Parameter(Mandatory)][string]$Model,
    # GPU の番号（ログの「GPU 0: ...」の番号）
    [Parameter(Mandatory)][int]$Gpu,
    [string]$Resolution = '2K',
    # ブラシを何段大きくするか（負なら小さく。1 段で 1.25 倍）
    [int]$BrushSteps = 0,
    [int]$Strokes = 5,
    [double]$StrokeSeconds = 3,
    # マウスの速さ（物理ピクセル / 秒）と、1 秒に動かす回数
    [double]$Speed = 1500,
    [int]$InputRate = 125,
    # ウィンドウの外枠の大きさ（物理ピクセル）
    [int]$Width = 1600,
    [int]$Height = 900
)
$ErrorActionPreference = 'Stop'
$exePath = (Resolve-Path $Exe).Path
$modelPath = (Resolve-Path $Model).Path
$folder = Split-Path $exePath
$settings = Join-Path $folder 'settings.ini'
$log = Join-Path $folder 'logs/3DPPA.log'

Add-Type -AssemblyName System.Windows.Forms
Add-Type @'
using System;
using System.Diagnostics;
using System.Runtime.InteropServices;
public static class Ppa3dMeasure {
    [StructLayout(LayoutKind.Sequential)] public struct RECT { public int Left, Top, Right, Bottom; }
    delegate bool EnumProc(IntPtr hwnd, IntPtr param);
    [DllImport("user32.dll")] public static extern bool SetProcessDPIAware();
    [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr hwnd);
    [DllImport("user32.dll")] public static extern IntPtr GetForegroundWindow();
    [DllImport("user32.dll")] public static extern bool ShowWindow(IntPtr hwnd, int cmd);
    [DllImport("user32.dll")] public static extern bool MoveWindow(IntPtr hwnd, int x, int y, int w, int h, bool repaint);
    [DllImport("user32.dll")] static extern bool GetWindowRect(IntPtr hwnd, out RECT rect);
    [DllImport("user32.dll")] static extern bool IsWindowVisible(IntPtr hwnd);
    [DllImport("user32.dll")] static extern bool EnumChildWindows(IntPtr hwnd, EnumProc proc, IntPtr param);
    [DllImport("user32.dll")] static extern bool SetCursorPos(int x, int y);
    [DllImport("user32.dll")] static extern void mouse_event(uint flags, int dx, int dy, uint data, UIntPtr extra);
    [DllImport("user32.dll")] static extern int GetSystemMetrics(int index);
    [DllImport("user32.dll")] static extern void keybd_event(byte vk, byte scan, uint flags, UIntPtr extra);

    // Alt を押して離すと、ほかのプロセスからでも前面に出せる
    public static bool BringToFront(IntPtr hwnd) {
        keybd_event(0x12, 0, 0, UIntPtr.Zero);
        keybd_event(0x12, 0, 2, UIntPtr.Zero);
        SetForegroundWindow(hwnd);
        System.Threading.Thread.Sleep(300);
        return GetForegroundWindow() == hwnd;
    }

    // ビューポート：いちばん大きい子のネイティブウィンドウ
    public static RECT Viewport(IntPtr window) {
        RECT best = new RECT();
        long area = 0;
        EnumChildWindows(window, (child, param) => {
            RECT rect;
            if (IsWindowVisible(child) && GetWindowRect(child, out rect)) {
                long size = (long)(rect.Right - rect.Left) * (rect.Bottom - rect.Top);
                if (size > area) { area = size; best = rect; }
            }
            return true;
        }, IntPtr.Zero);
        return best;
    }

    // 実際のマウスと同じ経路で動かす（SetCursorPos は入力として扱われ方が違う）。座標は主画面を 0〜65535 とした値
    static void Move(int x, int y) {
        int width = GetSystemMetrics(0), height = GetSystemMetrics(1);
        mouse_event(0x8001, (int)((x * 65536L + 32768) / width), (int)((y * 65536L + 32768) / height), 0, UIntPtr.Zero);
    }

    // 中心 (x, y)、半径 radius の円の上を、左ボタンを押したまま一定の速さで動かす。
    // 待ちは Sleep では粗いので、時計を見ながら回す
    public static void Stroke(IntPtr window, int x, int y, double radius, double speed, int rate, double seconds) {
        SetCursorPos(x + (int)radius, y);
        System.Threading.Thread.Sleep(200);
        if (GetForegroundWindow() != window) { throw new InvalidOperationException("The app is not in front"); }
        mouse_event(0x0002, 0, 0, 0, UIntPtr.Zero);
        try {
            Stopwatch clock = Stopwatch.StartNew();
            int count = (int)(seconds * rate);
            for (int i = 1; i <= count; ++i) {
                double time = (double)i / rate;
                while (clock.Elapsed.TotalSeconds < time) { System.Threading.Thread.SpinWait(50); }
                // 同じ所ばかり塗らないよう、円を少しずつ小さくする
                double r = radius * (1.0 - 0.5 * i / count);
                double angle = speed * time / radius;
                Move(x + (int)(r * Math.Cos(angle)), y + (int)(r * Math.Sin(angle)));
            }
        } finally {
            mouse_event(0x0004, 0, 0, 0, UIntPtr.Zero);
        }
    }
}
'@
[Ppa3dMeasure]::SetProcessDPIAware() | Out-Null

function Send-Keys([string]$Keys, [int]$WaitMilliseconds) {
    if ([Ppa3dMeasure]::GetForegroundWindow() -eq [IntPtr]::Zero) { throw '前面のウィンドウがありません' }
    [System.Windows.Forms.SendKeys]::SendWait($Keys)
    Start-Sleep -Milliseconds $WaitMilliseconds
}

# 最後の起動の分のログ（アプリを閉じてから読む）
function Get-RunLog {
    $lines = @(Get-Content $log -ErrorAction SilentlyContinue)
    $start = 0
    for ($i = 0; $i -lt $lines.Count; ++$i) { if ($lines[$i] -match '\[app\] .* started$') { $start = $i } }
    $lines | Select-Object -Skip $start
}

$savedSettings = if (Test-Path $settings) { [System.IO.File]::ReadAllBytes($settings) } else { $null }
$savedPath = $env:PATH
$process = $null
try {
    # 計測の条件をそろえるため、ほかの設定（ウィンドウの配置など）は既定のままにする
    [System.IO.File]::WriteAllText($settings, "[document]`ndefaultTextureResolution=$Resolution`n")
    if ($env:QT_ROOT_DIR) { $env:PATH = (Join-Path $env:QT_ROOT_DIR 'bin') + ';' + $env:PATH }
    $process = Start-Process -FilePath $exePath -WorkingDirectory $folder -PassThru `
        -ArgumentList '--measure-strokes', '--gpu', $Gpu
    $deadline = (Get-Date).AddSeconds(20)
    do {
        Start-Sleep -Milliseconds 200
        $process.Refresh()
        if ($process.HasExited) { throw "アプリが終了しました（終了コード $($process.ExitCode)）" }
    } while ($process.MainWindowHandle -eq [IntPtr]::Zero -and (Get-Date) -lt $deadline)
    $window = $process.MainWindowHandle
    if ($window -eq [IntPtr]::Zero) { throw 'アプリのウィンドウが見つかりません' }
    [Ppa3dMeasure]::ShowWindow($window, 9) | Out-Null
    [Ppa3dMeasure]::MoveWindow($window, 40, 40, $Width, $Height, $true) | Out-Null
    Start-Sleep -Seconds 2
    if (-not [Ppa3dMeasure]::BringToFront($window)) { throw 'アプリを前面に出せません' }

    Send-Keys '^o' 2000
    Send-Keys ($modelPath -replace '([+^%~(){}\[\]])', '{$1}') 500
    Send-Keys '{ENTER}' 0
    $deadline = (Get-Date).AddSeconds(60)
    # ログはすぐにはファイルに書かれないので、開いたかはウィンドウのタイトル（ファイル名が入る）で見る
    do {
        Start-Sleep -Milliseconds 500
        $process.Refresh()
        $opened = $process.MainWindowTitle.StartsWith((Split-Path $modelPath -Leaf))
    } while (-not $opened -and (Get-Date) -lt $deadline)
    if (-not $opened) { throw 'モデルを開けません' }
    Start-Sleep -Seconds 3
    if (-not [Ppa3dMeasure]::BringToFront($window)) { throw 'アプリを前面に出せません' }
    $key = if ($BrushSteps -ge 0) { '{]}' } else { '{[}' }
    for ($i = 0; $i -lt [Math]::Abs($BrushSteps); ++$i) { Send-Keys $key 50 }

    $rect = [Ppa3dMeasure]::Viewport($window)
    $x = [int](($rect.Left + $rect.Right) / 2)
    $y = [int](($rect.Top + $rect.Bottom) / 2)
    $radius = ($rect.Bottom - $rect.Top) * 0.25
    for ($i = 0; $i -lt $Strokes; ++$i) {
        [Ppa3dMeasure]::Stroke($window, $x, $y, $radius, $Speed, $InputRate, $StrokeSeconds)
        Start-Sleep -Milliseconds 1500 # 最後の GPU の結果がそろうまで
    }
} finally {
    $env:PATH = $savedPath
    if ($process -and -not $process.HasExited) {
        $process.CloseMainWindow() | Out-Null
        if (-not $process.WaitForExit(10000)) { $process.Kill() }
    }
    if ($null -ne $savedSettings) { [System.IO.File]::WriteAllBytes($settings, $savedSettings) }
    elseif (Test-Path $settings) { Remove-Item $settings }
}
Get-RunLog |
    Select-String 'Using GPU|New document:|Stroke timing|Frame timing|\[warning\]|\[error\]' |
    ForEach-Object { $_.Line }
