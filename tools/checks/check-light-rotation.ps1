# 実際のマウス・キー入力で、環境光（ライト）の回転を確かめる（#107、ADR-073）
#
# アプリでモデルを開き、次の順に操作して、ビューポートを画面から撮って比べる。
#   1. 何もせずに撮る                                       → <Tag>-initial.png
#   2. Shift を押したまま、右ボタンで左から右へドラッグして撮る → <Tag>-rotated.png
#   3. 「View > Reset Light Rotation」（Alt+V、R）で戻して撮る
# 次を確かめる。
#   - 2 で照らされ方が変わる（ビューポートの平均の差が 2 より大きい）
#   - 2 で背景の角の色が変わらない（カメラは動かず、ライトだけが回る）
#   - 3 で 1 と同じ画像に戻る（平均の差が 0.5 より小さい）
#   - この起動の分のログに、環境光の HDRI を読んだ行があり、警告・エラー（Validation Layer を含む）が無い
#
# 既定のモデル（color-cuboid.glb）は UV が重なっているので、開くと警告のダイアログが出る。
# これは入力を送らずに WM_CLOSE で閉じる。
# 入力の前に、前面のウィンドウとカーソルの下がアプリであることを確かめ、違えば止める。
# 実行中（20 秒ほど）は PC に触らないこと。終わったら exe の隣の settings.ini を元に戻す。
# Qt の DLL は $env:QT_ROOT_DIR\bin から読む（ビルドと同じ環境変数。配布物（dist/）なら不要）。
#
# 例：pwsh tools/checks/check-light-rotation.ps1 -Exe build/windows-msvc-debug/3DPPA.exe `
#         -OutDir $env:TEMP/light-rotation -Gpu 2 -Tag uhd
param(
    [Parameter(Mandatory)][string]$Exe,
    # 撮った画面の置き場所（中の同じ名前のファイルは上書きする）
    [Parameter(Mandatory)][string]$OutDir,
    [string]$Model = 'assets/test/models/color-cuboid.glb',
    # GPU の番号（ログの「GPU 0: ...」の番号）。負なら指定しない
    [int]$Gpu = -1,
    # 撮った画面のファイル名の頭に付ける名前
    [string]$Tag = 'gpu',
    # ウィンドウの外枠の大きさ（物理ピクセル）
    [int]$Width = 1200,
    [int]$Height = 800
)
$ErrorActionPreference = 'Stop'

$exePath = (Resolve-Path $Exe).Path
$modelPath = (Resolve-Path $Model).Path
$folder = Split-Path $exePath
$settings = Join-Path $folder 'settings.ini'
$log = Join-Path $folder 'logs/3DPPA.log'
New-Item -ItemType Directory -Force $OutDir | Out-Null
$outPath = (Resolve-Path $OutDir).Path

Add-Type -AssemblyName System.Windows.Forms
Add-Type -AssemblyName System.Drawing
Add-Type @'
using System;
using System.Runtime.InteropServices;
using System.Text;

public static class Ppa3dCheck {
    [StructLayout(LayoutKind.Sequential)] public struct RECT { public int Left, Top, Right, Bottom; }
    [StructLayout(LayoutKind.Sequential)] public struct POINT { public int X, Y; }
    delegate bool EnumProc(IntPtr hwnd, IntPtr param);
    [DllImport("user32.dll")] public static extern bool SetProcessDPIAware();
    [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr hwnd);
    [DllImport("user32.dll")] public static extern IntPtr GetForegroundWindow();
    [DllImport("user32.dll")] static extern bool AttachThreadInput(uint a, uint b, bool attach);
    [DllImport("user32.dll")] static extern bool BringWindowToTop(IntPtr hwnd);
    [DllImport("kernel32.dll")] static extern uint GetCurrentThreadId();
    [DllImport("user32.dll")] public static extern bool ShowWindow(IntPtr hwnd, int cmd);
    [DllImport("user32.dll")] public static extern bool MoveWindow(IntPtr hwnd, int x, int y, int w, int h, bool repaint);
    [DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(IntPtr hwnd, out uint pid);
    [DllImport("user32.dll")] public static extern IntPtr WindowFromPoint(POINT point);
    [DllImport("user32.dll")] public static extern bool SetCursorPos(int x, int y);
    [DllImport("user32.dll")] public static extern void mouse_event(uint flags, int dx, int dy, uint data, UIntPtr extra);
    [DllImport("user32.dll")] static extern void keybd_event(byte vk, byte scan, uint flags, UIntPtr extra);
    [DllImport("user32.dll")] static extern bool GetWindowRect(IntPtr hwnd, out RECT rect);
    [DllImport("user32.dll")] static extern bool IsWindowVisible(IntPtr hwnd);
    [DllImport("user32.dll")] static extern bool EnumWindows(EnumProc proc, IntPtr param);
    [DllImport("user32.dll")] static extern bool PostMessage(IntPtr hwnd, uint msg, IntPtr w, IntPtr l);
    [DllImport("user32.dll")] static extern bool EnumChildWindows(IntPtr hwnd, EnumProc proc, IntPtr param);
    [DllImport("user32.dll", CharSet = CharSet.Unicode)] static extern int GetClassName(IntPtr hwnd, StringBuilder name, int size);
    [DllImport("dwmapi.dll")] static extern int DwmGetWindowAttribute(IntPtr hwnd, int attribute, out RECT rect, int size);

    // 影を除いたウィンドウの枠（DWM の拡張フレーム）
    public static RECT Bounds(IntPtr hwnd) {
        RECT rect;
        DwmGetWindowAttribute(hwnd, 9, out rect, Marshal.SizeOf(typeof(RECT)));
        return rect;
    }

    public static uint ProcessOf(IntPtr hwnd) { uint pid; GetWindowThreadProcessId(hwnd, out pid); return pid; }
    public static uint ProcessAt(int x, int y) { POINT p; p.X = x; p.Y = y; return ProcessOf(WindowFromPoint(p)); }
    public static string ClassOf(IntPtr hwnd) { var name = new StringBuilder(256); GetClassName(hwnd, name, name.Capacity); return name.ToString(); }

    // 前面に出す。Alt を押して離すと、ほかのプロセスからでも前面に出せる。
    // 出せなければ、前面のスレッドに入力をつなぐ・最小化して戻す、の順に試す
    public static bool BringToFront(IntPtr hwnd) {
        keybd_event(0x12, 0, 0, UIntPtr.Zero);
        keybd_event(0x12, 0, 2, UIntPtr.Zero);
        SetForegroundWindow(hwnd);
        System.Threading.Thread.Sleep(300);
        if (ProcessOf(GetForegroundWindow()) == ProcessOf(hwnd)) return true;
        uint dummy;
        uint frontThread = GetWindowThreadProcessId(GetForegroundWindow(), out dummy);
        uint ownThread = GetCurrentThreadId();
        AttachThreadInput(ownThread, frontThread, true);
        BringWindowToTop(hwnd);
        SetForegroundWindow(hwnd);
        AttachThreadInput(ownThread, frontThread, false);
        System.Threading.Thread.Sleep(300);
        if (ProcessOf(GetForegroundWindow()) == ProcessOf(hwnd)) return true;
        ShowWindow(hwnd, 6);
        System.Threading.Thread.Sleep(300);
        ShowWindow(hwnd, 9);
        System.Threading.Thread.Sleep(500);
        return ProcessOf(GetForegroundWindow()) == ProcessOf(hwnd);
    }

    // メインウィンドウ以外に出ているアプリのウィンドウ（開いたときの警告など）を WM_CLOSE で閉じる
    public static int CloseOtherWindows(IntPtr main) {
        uint pid = ProcessOf(main);
        int closed = 0;
        EnumWindows((hwnd, param) => {
            if (hwnd != main && IsWindowVisible(hwnd) && ProcessOf(hwnd) == pid && ClassOf(hwnd).EndsWith("QWindowIcon")) {
                PostMessage(hwnd, 0x0010, IntPtr.Zero, IntPtr.Zero);
                closed++;
            }
            return true;
        }, IntPtr.Zero);
        return closed;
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

    public static void Shift(bool down) { keybd_event(0x10, 0x2A, down ? 0u : 2u, UIntPtr.Zero); }
}
'@
[Ppa3dCheck]::SetProcessDPIAware() | Out-Null

$script:failed = $false
function Expect([string]$Label, [bool]$Condition, [string]$Detail = '') {
    if ($Condition) { Write-Host "ok   $Label" } else { Write-Host "FAIL $Label $Detail"; $script:failed = $true }
}

function Assert-AppInFront {
    # 前面がアプリのプロセスのウィンドウでなければ、ほかのアプリに入力しないよう止める
    $front = [Ppa3dCheck]::GetForegroundWindow()
    if ([Ppa3dCheck]::ProcessOf($front) -ne $script:appPid) {
        if (-not [Ppa3dCheck]::BringToFront($script:window)) { throw 'The app is not in front; stopped before sending input' }
    }
}

function Send-Keys([string]$Keys, [int]$WaitMilliseconds = 500) {
    Assert-AppInFront
    [System.Windows.Forms.SendKeys]::SendWait($Keys)
    Start-Sleep -Milliseconds $WaitMilliseconds
}

# ビューポートを画面から撮る（Bitmap を返す）
function Get-ViewportBitmap {
    Assert-AppInFront
    $rect = [Ppa3dCheck]::Viewport($script:window)
    $bitmap = New-Object System.Drawing.Bitmap ($rect.Right - $rect.Left), ($rect.Bottom - $rect.Top)
    $graphics = [System.Drawing.Graphics]::FromImage($bitmap)
    $graphics.CopyFromScreen($rect.Left, $rect.Top, 0, 0, $bitmap.Size)
    $graphics.Dispose()
    return $bitmap
}

# 2 枚の平均の差（0〜255。4 画素ごとに見る）
function Get-MeanDifference($A, $B) {
    $sum = 0.0; $count = 0
    for ($y = 0; $y -lt $A.Height; $y += 4) {
        for ($x = 0; $x -lt $A.Width; $x += 4) {
            $p = $A.GetPixel($x, $y); $q = $B.GetPixel($x, $y)
            $sum += [Math]::Abs($p.R - $q.R) + [Math]::Abs($p.G - $q.G) + [Math]::Abs($p.B - $q.B)
            $count += 3
        }
    }
    return $sum / $count
}

# アプリのウィンドウだけを撮って保存する
function Save-WindowShot([string]$Name) {
    Assert-AppInFront
    $rect = [Ppa3dCheck]::Bounds($script:window)
    $bitmap = New-Object System.Drawing.Bitmap ($rect.Right - $rect.Left), ($rect.Bottom - $rect.Top)
    try {
        $graphics = [System.Drawing.Graphics]::FromImage($bitmap)
        $graphics.CopyFromScreen($rect.Left, $rect.Top, 0, 0, $bitmap.Size)
        $graphics.Dispose()
        $bitmap.Save((Join-Path $outPath $Name), [System.Drawing.Imaging.ImageFormat]::Png)
    } finally { $bitmap.Dispose() }
    Write-Host "saved $Name"
}

# Shift を押したまま、右ボタンで (x1, y) から (x2, y) へドラッグする
function Invoke-ShiftRightDrag([int]$X1, [int]$X2, [int]$Y) {
    Assert-AppInFront
    foreach ($x in @($X1, $X2)) {
        if ([Ppa3dCheck]::ProcessAt($x, $Y) -ne $script:appPid) { throw "Another window is at ($x, $Y)" }
    }
    [Ppa3dCheck]::SetCursorPos($X1, $Y) | Out-Null
    Start-Sleep -Milliseconds 200
    [Ppa3dCheck]::Shift($true)
    try {
        Start-Sleep -Milliseconds 100
        [Ppa3dCheck]::mouse_event(0x0008, 0, 0, 0, [UIntPtr]::Zero)
        try {
            $steps = 60
            for ($i = 1; $i -le $steps; ++$i) {
                [Ppa3dCheck]::SetCursorPos([int]($X1 + ($X2 - $X1) * $i / $steps), $Y) | Out-Null
                [Ppa3dCheck]::mouse_event(0x0001, 0, 0, 0, [UIntPtr]::Zero)
                Start-Sleep -Milliseconds 15
            }
        } finally {
            [Ppa3dCheck]::mouse_event(0x0010, 0, 0, 0, [UIntPtr]::Zero)
        }
    } finally {
        [Ppa3dCheck]::Shift($false)
    }
    [Ppa3dCheck]::SetCursorPos($script:titleX, $script:titleY) | Out-Null
    Start-Sleep -Milliseconds 1000
}

$savedSettings = if (Test-Path $settings) { [System.IO.File]::ReadAllBytes($settings) } else { $null }
$savedPath = $env:PATH
$script:process = $null
$started = Get-Date
try {
    if (Test-Path $settings) { Remove-Item $settings }
    if ($env:QT_ROOT_DIR) { $env:PATH = (Join-Path $env:QT_ROOT_DIR 'bin') + ';' + $env:PATH }
    $arguments = @()
    if ($Gpu -ge 0) { $arguments += '--gpu', $Gpu }
    $arguments += "`"$modelPath`""
    $script:process = Start-Process -FilePath $exePath -WorkingDirectory $folder -PassThru -ArgumentList $arguments
    $script:appPid = $script:process.Id
    $deadline = (Get-Date).AddSeconds(30)
    do {
        Start-Sleep -Milliseconds 300
        $script:process.Refresh()
        if ($script:process.HasExited) { throw "The app exited (exit code $($script:process.ExitCode))" }
        $opened = $script:process.MainWindowTitle.StartsWith((Split-Path $modelPath -Leaf))
    } while (-not $opened -and (Get-Date) -lt $deadline)
    if (-not $opened) { throw 'The model was not opened' }
    $script:window = $script:process.MainWindowHandle
    [Ppa3dCheck]::ShowWindow($script:window, 9) | Out-Null
    [Ppa3dCheck]::MoveWindow($script:window, 40, 40, $Width, $Height, $true) | Out-Null
    $script:titleX = 40 + [int]($Width / 2)
    $script:titleY = 40 + 12
    Start-Sleep -Seconds 3
    $closed = [Ppa3dCheck]::CloseOtherWindows($script:window)
    if ($closed -gt 0) { Write-Host "closed $closed dialog(s) shown on open"; Start-Sleep -Seconds 1 }
    $front = $false
    for ($i = 0; $i -lt 5 -and -not $front; ++$i) {
        $front = [Ppa3dCheck]::BringToFront($script:window)
        if (-not $front) { Start-Sleep -Milliseconds 700 }
    }
    if (-not $front) {
        $other = [Ppa3dCheck]::GetForegroundWindow()
        throw "The app could not be brought to the front (front window class: $([Ppa3dCheck]::ClassOf($other)))"
    }
    [Ppa3dCheck]::SetCursorPos($script:titleX, $script:titleY) | Out-Null
    Start-Sleep -Milliseconds 800

    $rect = [Ppa3dCheck]::Viewport($script:window)
    $cy = [int](($rect.Top + $rect.Bottom) / 2)
    $left = $rect.Left + [int](($rect.Right - $rect.Left) * 0.2)
    $right = $rect.Left + [int](($rect.Right - $rect.Left) * 0.8)

    $initial = Get-ViewportBitmap
    Save-WindowShot "$Tag-initial.png"

    # 右へ 1 回ドラッグ（0.01 rad/px × 論理ピクセル）
    Invoke-ShiftRightDrag $left $right $cy
    $rotated = Get-ViewportBitmap
    Save-WindowShot "$Tag-rotated.png"
    $moved = Get-MeanDifference $initial $rotated
    Expect 'Shift + right drag changes the lighting' ($moved -gt 2.0) "(mean difference $moved)"

    # カメラは動いていない：背景の角（モデルの外）は同じ
    $corner1 = $initial.GetPixel(5, 5); $corner2 = $rotated.GetPixel(5, 5)
    Expect 'Background stays the same' ($corner1 -eq $corner2) "($corner1 vs $corner2)"

    # View > Reset Light Rotation（アクセラレータ）
    Send-Keys '%v' 300
    Send-Keys 'r' 1500
    [Ppa3dCheck]::SetCursorPos($script:titleX, $script:titleY) | Out-Null
    Start-Sleep -Milliseconds 800
    $reset = Get-ViewportBitmap
    $back = Get-MeanDifference $initial $reset
    Expect 'Reset Light Rotation restores the first image' ($back -lt 0.5) "(mean difference $back)"
    Write-Host "difference after drag $moved, after reset $back"
} finally {
    $env:PATH = $savedPath
    if ($script:process -and -not $script:process.HasExited) {
        $script:process.CloseMainWindow() | Out-Null
        if (-not $script:process.WaitForExit(15000)) { Write-Host 'The app did not close; stopping it'; $script:process.Kill() }
    }
    if ($null -ne $savedSettings) { [System.IO.File]::WriteAllBytes($settings, $savedSettings) }
    elseif (Test-Path $settings) { Remove-Item $settings }
}

$stamp = $started.ToString('yyyy-MM-dd HH:mm:ss')
$lines = @(Get-Content $log -Encoding utf8 | Where-Object { $_.Length -gt 21 -and $_.Substring(1, 19) -ge $stamp })
$bad = @($lines | Where-Object { $_ -match '\[(warning|error|critical)\]' })
$bad | Select-Object -First 20 | ForEach-Object { Write-Host $_ }
$lines | Where-Object { $_ -match 'Using GPU|Environment image' } | ForEach-Object { Write-Host $_ }
Expect 'The environment image was loaded' (@($lines | Where-Object { $_ -match 'Environment image loaded' }).Count -gt 0)
Expect 'No warnings or errors in the log' ($lines.Count -gt 0 -and $bad.Count -eq 0) "(lines: $($lines.Count), warnings/errors: $($bad.Count))"
if ($script:failed) { Write-Host 'SOME CHECKS FAILED'; exit 1 }
Write-Host 'All checks passed'
exit 0
