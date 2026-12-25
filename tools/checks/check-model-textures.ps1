# 実際のマウス・キー入力で、モデルに付いているテクスチャの読み込みを確かめる（#110、ADR-076）
#
# アプリを 4 回起動し、ビューポートを画面から撮って比べる。
#   1. テクスチャの付いた四角形（textured-quad.glb）を開いて撮る → <Tag>-imported.png
#      ベースカラーで縦に塗り、「Edit > Undo」で取り消して撮る。プロジェクトに保存する → textured.3dppa
#   2. 保存したプロジェクトを開いて撮る
#   3. もう一度モデルを開き、テクスチャの読み込みを Esc で取り消して撮る
#   4. 画像のファイルが無い OBJ を開き、知らせるダイアログを撮る → <Tag>-missing.png
# 次を確かめる。
#   - 1 で、四角形の左上が赤、右上が緑、左下が青、右下が白に見える
#   - 塗ると変わり、取り消すと元に戻る（読み込んだテクスチャを塗りつぶさない）
#   - 保存した zip に、4 つのチャンネルの画像がある
#   - 2 の見た目が 1 と同じ
#   - 3 で、テクスチャの色が出ずにモデルが開く
#   - 4 で、ダイアログが出る
#   - ログに、4 の画像を飛ばした警告のほかに、警告・エラー（Validation Layer を含む）が無い
#
# 塗るときだけマウスを、メニュー・保存・取り消しではキーを、本物の入力と同じ経路で送る。
# 入力の前に、前面のウィンドウとカーソルの下がアプリであることを確かめ、違えば止める。
# 実行中（1 分ほど）は PC に触らないこと。終わったら exe の隣の settings.ini を元に戻す。
# Qt の DLL は $env:QT_ROOT_DIR\bin から読む（ビルドと同じ環境変数。配布物（dist/）なら不要）。
#
# 例：pwsh tools/checks/check-model-textures.ps1 -Exe build/windows-msvc-debug/3DPPA.exe `
#         -OutDir $env:TEMP/model-textures -Gpu 2 -Tag uhd
param(
    [Parameter(Mandatory)][string]$Exe,
    # 撮った画面と保存するプロジェクトの置き場所（中の同じ名前のファイルは上書きする）
    [Parameter(Mandatory)][string]$OutDir,
    [string]$Model = 'assets/test/models/textured-quad.glb',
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
Add-Type -AssemblyName UIAutomationClient, UIAutomationTypes
Add-Type -AssemblyName System.IO.Compression, System.IO.Compression.FileSystem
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

    // メインウィンドウ以外に出ているアプリのウィンドウの数（進み具合・警告のダイアログ）
    public static int CountOtherWindows(IntPtr main) {
        uint pid = ProcessOf(main);
        int count = 0;
        EnumWindows((hwnd, param) => {
            if (hwnd != main && IsWindowVisible(hwnd) && ProcessOf(hwnd) == pid && ClassOf(hwnd).EndsWith("QWindowIcon")) count++;
            return true;
        }, IntPtr.Zero);
        return count;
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

# カーソルをビューポートの外（ウィンドウのタイトルバー）へ。ブラシの輪郭を写さない
function Move-CursorAway {
    [Ppa3dCheck]::SetCursorPos($script:titleX, $script:titleY) | Out-Null
    Start-Sleep -Milliseconds 1000
}

# (x1, y1) から (x2, y2) へ、左ボタンを押したまま動かす
function Invoke-Stroke([int]$X1, [int]$Y1, [int]$X2, [int]$Y2) {
    Assert-AppInFront
    foreach ($point in @(@($X1, $Y1), @($X2, $Y2))) {
        if ([Ppa3dCheck]::ProcessAt($point[0], $point[1]) -ne $script:appPid) {
            throw "Another window is at ($($point[0]), $($point[1])); stopped before painting"
        }
    }
    [Ppa3dCheck]::SetCursorPos($X1, $Y1) | Out-Null
    Start-Sleep -Milliseconds 200
    [Ppa3dCheck]::mouse_event(0x0002, 0, 0, 0, [UIntPtr]::Zero)
    try {
        $steps = 60
        for ($i = 1; $i -le $steps; ++$i) {
            [Ppa3dCheck]::SetCursorPos([int]($X1 + ($X2 - $X1) * $i / $steps), [int]($Y1 + ($Y2 - $Y1) * $i / $steps)) | Out-Null
            [Ppa3dCheck]::mouse_event(0x0001, 0, 0, 0, [UIntPtr]::Zero)
            Start-Sleep -Milliseconds 15
        }
    } finally {
        [Ppa3dCheck]::mouse_event(0x0004, 0, 0, 0, [UIntPtr]::Zero)
    }
    Move-CursorAway
    Start-Sleep -Milliseconds 500 # 最後の GPU の結果がそろうまで
}

# Edit > Undo（アクセラレータ）
function Invoke-Undo { Send-Keys '%e' 300; Send-Keys 'u' 1000; Move-CursorAway }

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

# 2 枚で、どれかの成分が 8 より大きく違う画素の数（2 画素ごとに見る）と、いちばん大きな差
function Compare-Bitmaps($A, $B) {
    $changed = 0; $largest = 0
    for ($y = 0; $y -lt $A.Height; $y += 2) {
        for ($x = 0; $x -lt $A.Width; $x += 2) {
            $p = $A.GetPixel($x, $y); $q = $B.GetPixel($x, $y)
            $d = [Math]::Max([Math]::Max([Math]::Abs($p.R - $q.R), [Math]::Abs($p.G - $q.G)), [Math]::Abs($p.B - $q.B))
            if ($d -gt 8) { ++$changed }
            if ($d -gt $largest) { $largest = $d }
        }
    }
    return [pscustomobject]@{ Changed = $changed; Largest = $largest }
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

function Save-ProjectAs([string]$Name) {
    $path = Join-Path $outPath $Name
    if (Test-Path $path) { Remove-Item $path }
    Send-Keys '^+s' 0
    # 保存のダイアログ（Windows の共通ダイアログ）が前面に出るまで待つ
    $deadline = (Get-Date).AddSeconds(10)
    do {
        Start-Sleep -Milliseconds 300
        $front = [Ppa3dCheck]::GetForegroundWindow()
        $ready = [Ppa3dCheck]::ProcessOf($front) -eq $script:appPid -and [Ppa3dCheck]::ClassOf($front) -eq '#32770'
    } while (-not $ready -and (Get-Date) -lt $deadline)
    if (-not $ready) { throw 'The save dialog did not appear' }
    Start-Sleep -Milliseconds 800
    [System.Windows.Forms.SendKeys]::SendWait(($path -replace '([+^%~(){}\[\]])', '{$1}'))
    Start-Sleep -Milliseconds 500
    if ([Ppa3dCheck]::ProcessOf([Ppa3dCheck]::GetForegroundWindow()) -ne $script:appPid) { throw 'The save dialog lost focus' }
    [System.Windows.Forms.SendKeys]::SendWait('{ENTER}')
    $deadline = (Get-Date).AddSeconds(30)
    do {
        Start-Sleep -Milliseconds 500
        $script:process.Refresh()
        $saved = (Test-Path $path) -and $script:process.MainWindowTitle.StartsWith($Name)
    } while (-not $saved -and (Get-Date) -lt $deadline)
    if (-not $saved) { throw "The project was not saved: $path" }
    Start-Sleep -Seconds 1
    Write-Host "saved $Name"
}

# 同じに見える：違う画素がほとんど無い（GPU のわずかな揺れは許す）
$sameLimit = 5

# file を開いてアプリを起動し、ウィンドウを前面に置く
function Start-App([string]$File) {
    $arguments = @()
    if ($Gpu -ge 0) { $arguments += '--gpu', $Gpu }
    $arguments += "`"$File`""
    $script:process = Start-Process -FilePath $exePath -WorkingDirectory $folder -PassThru -ArgumentList $arguments
    $script:appPid = $script:process.Id
    $deadline = (Get-Date).AddSeconds(30)
    do {
        Start-Sleep -Milliseconds 100
        $script:process.Refresh()
        if ($script:process.HasExited) { throw "The app exited (exit code $($script:process.ExitCode))" }
        # プロジェクトを開く間は、タイトルがまだモデルの名前のことがある
        $opened = $script:process.MainWindowTitle -match '^\S+\.(glb|obj|3dppa)'
    } while (-not $opened -and (Get-Date) -lt $deadline)
    if (-not $opened) { throw "The file was not opened: $File" }
    $script:window = $script:process.MainWindowHandle
}

# 進み具合のダイアログが出て、消えるまで待つ
function Wait-Loading {
    $deadline = (Get-Date).AddSeconds(40)
    $quiet = 0
    while ($quiet -lt 5 -and (Get-Date) -lt $deadline) {
        Start-Sleep -Milliseconds 300
        if ([Ppa3dCheck]::CountOtherWindows($script:window) -eq 0) { ++$quiet } else { $quiet = 0 }
    }
    if ($quiet -lt 5) { throw 'The textures were not loaded in time' }
}

function Set-AppWindow {
    [Ppa3dCheck]::ShowWindow($script:window, 9) | Out-Null
    [Ppa3dCheck]::MoveWindow($script:window, 40, 40, $Width, $Height, $true) | Out-Null
    $script:titleX = 40 + [int]($Width / 2)
    $script:titleY = 40 + 12
    Start-Sleep -Milliseconds 500
    $front = $false
    for ($i = 0; $i -lt 5 -and -not $front; ++$i) {
        $front = [Ppa3dCheck]::BringToFront($script:window)
        if (-not $front) { Start-Sleep -Milliseconds 700 }
    }
    if (-not $front) { throw 'The app could not be brought to the front' }
    Move-CursorAway
}

function Stop-App {
    if ($script:process -and -not $script:process.HasExited) {
        $script:process.CloseMainWindow() | Out-Null
        if (-not $script:process.WaitForExit(15000)) {
            Expect 'The app closes' $false
            $script:process.Kill()
        }
    }
}

$savedSettings = if (Test-Path $settings) { [System.IO.File]::ReadAllBytes($settings) } else { $null }
$savedPath = $env:PATH
$script:process = $null
$started = Get-Date
$projectName = 'textured.3dppa'
try {
    # ウィンドウやパネルの配置をそろえるため、設定は既定にする（終わったら元に戻す）
    if (Test-Path $settings) { Remove-Item $settings }
    if ($env:QT_ROOT_DIR) { $env:PATH = (Join-Path $env:QT_ROOT_DIR 'bin') + ';' + $env:PATH }

    # 1. 開く・塗る・取り消す・保存する
    Start-App $modelPath
    Wait-Loading
    Set-AppWindow
    $imported = Get-ViewportBitmap
    Save-WindowShot "$Tag-imported.png"
    $rect = [Ppa3dCheck]::Viewport($script:window)
    $cx = [int](($rect.Left + $rect.Right) / 2)
    $cy = [int](($rect.Top + $rect.Bottom) / 2)
    $mx = [int]($imported.Width / 2); $my = [int]($imported.Height / 2)
    $dx = [int]($imported.Height * 0.15); $dy = [int]($imported.Height * 0.14) # 四角形の内側
    $corner = $imported.GetPixel($mx - $dx, $my - $dy)
    Expect 'The upper left is red' ($corner.R -gt 120 -and $corner.G -lt 60 -and $corner.B -lt 60) "($corner)"
    $corner = $imported.GetPixel($mx + $dx, $my - $dy)
    Expect 'The upper right is green' ($corner.G -gt 80 -and $corner.R -lt 60 -and $corner.B -lt 60) "($corner)"
    $corner = $imported.GetPixel($mx - $dx, $my + $dy)
    Expect 'The lower left is blue' ($corner.B -gt 120 -and $corner.R -lt 60 -and $corner.G -lt 60) "($corner)"
    $corner = $imported.GetPixel($mx + $dx, $my + $dy)
    Expect 'The lower right is white' ($corner.R -gt 120 -and [Math]::Abs($corner.R - $corner.B) -lt 40) "($corner)"

    Invoke-Stroke ($cx - $dx) ($cy - $dy) ($cx - $dx) ($cy + $dy)
    $diff = Compare-Bitmaps $imported (Get-ViewportBitmap)
    Expect 'Painting over the textures changes the view' ($diff.Changed -gt 50) "(changed $($diff.Changed))"
    Invoke-Undo
    $diff = Compare-Bitmaps $imported (Get-ViewportBitmap)
    Expect 'Undo brings the textures back' ($diff.Changed -le $sameLimit) "(changed $($diff.Changed))"
    Save-ProjectAs $projectName
    Stop-App

    # 2. 保存したプロジェクトを開く
    Start-App (Join-Path $outPath $projectName)
    Wait-Loading
    Set-AppWindow
    $diff = Compare-Bitmaps $imported (Get-ViewportBitmap)
    Expect 'The saved project looks the same' ($diff.Changed -le $sameLimit) "(changed $($diff.Changed))"
    Stop-App

    # 3. 読み込みを取り消す
    Start-App $modelPath
    $deadline = (Get-Date).AddSeconds(5)
    while ([Ppa3dCheck]::CountOtherWindows($script:window) -eq 0 -and (Get-Date) -lt $deadline) { Start-Sleep -Milliseconds 50 }
    Send-Keys '{ESC}' 300
    Wait-Loading
    Set-AppWindow
    $plain = Get-ViewportBitmap
    $corner = $plain.GetPixel($mx - $dx, $my - $dy)
    Expect 'Canceling opens the model without its textures' ([Math]::Abs($corner.R - $corner.G) -lt 40 -and $corner.R -gt 40) "($corner)"
    Stop-App

    # 4. 画像のファイルが無いモデル
    $missing = Join-Path $outPath 'missing.obj'
    Set-Content $missing "mtllib missing.mtl`nv -1 -1 0`nv 1 -1 0`nv 1 1 0`nvt 0 0`nvt 1 0`nvt 1 1`nusemtl Paint`nf 1/1 2/2 3/3"
    Set-Content (Join-Path $outPath 'missing.mtl') "newmtl Paint`nKd 0.8 0.8 0.8`nmap_Kd none.png"
    Start-App $missing
    [Ppa3dCheck]::MoveWindow($script:window, 40, 40, $Width, $Height, $true) | Out-Null
    Start-Sleep -Seconds 2
    Expect 'A dialog reports the missing texture' ([Ppa3dCheck]::CountOtherWindows($script:window) -eq 1)
    Save-WindowShot "$Tag-missing.png"
    [Ppa3dCheck]::CloseOtherWindows($script:window) | Out-Null
    Start-Sleep -Milliseconds 500
    Stop-App
} finally {
    $env:PATH = $savedPath
    Stop-App
    if ($null -ne $savedSettings) { [System.IO.File]::WriteAllBytes($settings, $savedSettings) }
    elseif (Test-Path $settings) { Remove-Item $settings }
}

# 保存したプロジェクトのチャンネル
$zip = [System.IO.Compression.ZipFile]::OpenRead((Join-Path $outPath $projectName))
try { $names = @($zip.Entries | ForEach-Object { $_.FullName }) } finally { $zip.Dispose() }
foreach ($channel in 'baseColor', 'roughness', 'metallic', 'normal') {
    Expect "The project has a $channel image" (@($names -match "$channel\.png$").Count -ge 1) "($($names -join ', '))"
}

# この起動の分のログ（行の先頭は [yyyy-MM-dd HH:mm:ss.fff]）
$stamp = $started.ToString('yyyy-MM-dd HH:mm:ss')
$lines = @(Get-Content $log -Encoding utf8 | Where-Object { $_.Length -gt 21 -and $_.Substring(1, 19) -ge $stamp })
$bad = @($lines | Where-Object { $_ -match '\[(warning|error|critical)\]' -and $_ -notmatch 'Skipped the texture none\.png' })
$bad | Select-Object -First 20 | ForEach-Object { Write-Host $_ }
$lines | Where-Object { $_ -match 'Using GPU|layer images in' } | ForEach-Object { Write-Host $_ }
Expect 'The missing texture is in the log' (@($lines -match 'Skipped the texture none\.png').Count -eq 1)
Expect 'No other warnings or errors in the log' ($lines.Count -gt 0 -and $bad.Count -eq 0) "(lines: $($lines.Count), warnings/errors: $($bad.Count))"
if ($script:failed) { Write-Host 'SOME CHECKS FAILED'; exit 1 }
Write-Host 'All checks passed'
exit 0
