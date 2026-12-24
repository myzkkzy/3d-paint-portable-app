# 実際のマウス・キー入力で、法線を直接描くブラシと、高さとの重ね合わせの表示を確かめる（#109、ADR-075）
#
# アプリで四角形のモデルを開き、次の順に操作して、ビューポートを画面から撮って比べる。
#   1. Layers パネルの一覧に、レイヤー 3 行分の高さがあることを確かめ、何も塗らずに撮る
#   2. ベースカラーを外し、法線だけを選んで（傾き 60、向き 180）横に塗って撮る → <Tag>-painted.png
#   3. 傾き 0 で同じ所を塗って撮る（平らに戻る）
#   4. 「Edit > Undo」で取り消して撮る（2 に戻る）。もう一度取り消して撮る（1 に戻る）。「Edit > Redo」で 2 に進む
#   5. 高さだけを選んで（値 100%）縦に塗り、「View > Channel > Normal」で撮る → <Tag>-final.png
#   6. プロジェクトに保存する                                                 → normal.3dppa
# 次を確かめる。
#   - 2 で陰影が変わり、3 で 1 と同じ画像に戻る
#   - 4 で、取り消し・やり直しの画像がそれぞれ一致する
#   - 5 の法線の表示に、塗った向き（左＝赤が暗い）と、高さの山の左右の傾き（赤が明るい所・暗い所）が出る
#   - 6 の zip に、法線と高さのチャンネルの画像がある
#   - この起動の分のログに、警告・エラー（Validation Layer を含む）が無い
#
# ブラシの値は UI Automation で部品の名前から操作する（座標を使わない）。
# 塗るときだけマウスを、メニュー・保存ではキーを、本物の入力と同じ経路で送る。
# 入力の前に、前面のウィンドウとカーソルの下がアプリであることを確かめ、違えば止める。
# 実行中（40 秒ほど）は PC に触らないこと。終わったら exe の隣の settings.ini を元に戻す。
# Qt の DLL は $env:QT_ROOT_DIR\bin から読む（ビルドと同じ環境変数。配布物（dist/）なら不要）。
#
# 例：pwsh tools/checks/check-normal-paint.ps1 -Exe build/windows-msvc-debug/3DPPA.exe `
#         -OutDir $env:TEMP/normal-paint -Gpu 2 -Tag uhd
param(
    [Parameter(Mandatory)][string]$Exe,
    # 撮った画面と保存するプロジェクトの置き場所（中の同じ名前のファイルは上書きする）
    [Parameter(Mandatory)][string]$OutDir,
    [string]$Model = 'assets/test/models/quad.obj',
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

function Find-Control([string]$Name) {
    $root = [System.Windows.Automation.AutomationElement]::FromHandle($script:window)
    $all = $root.FindAll([System.Windows.Automation.TreeScope]::Descendants,
        [System.Windows.Automation.Condition]::TrueCondition)
    foreach ($element in $all) {
        if ($element.Current.AutomationId.EndsWith(".$Name")) { return $element }
    }
    throw "The control $Name was not found"
}

function Set-Checked([string]$Name, [bool]$Checked) {
    $toggle = (Find-Control $Name).GetCurrentPattern([System.Windows.Automation.TogglePattern]::Pattern)
    $on = [System.Windows.Automation.ToggleState]::On
    if (($toggle.Current.ToggleState -eq $on) -ne $Checked) { $toggle.Toggle() }
    Start-Sleep -Milliseconds 300
    Expect "$Name is $(if ($Checked) { 'on' } else { 'off' })" (($toggle.Current.ToggleState -eq $on) -eq $Checked)
}

function Get-Number([string]$Name) {
    return (Find-Control $Name).GetCurrentPattern([System.Windows.Automation.RangeValuePattern]::Pattern).Current.Value
}

function Set-Number([string]$Name, [double]$Value) {
    $range = (Find-Control $Name).GetCurrentPattern([System.Windows.Automation.RangeValuePattern]::Pattern)
    $range.SetValue($Value)
    Start-Sleep -Milliseconds 300
    Expect "$Name is $Value" ([Math]::Abs($range.Current.Value - $Value) -lt 0.01) "(got $($range.Current.Value))"
    Move-CursorAway
}

# Edit > Undo・Edit > Redo（アクセラレータ）
function Invoke-Undo { Send-Keys '%e' 300; Send-Keys 'u' 1000; Move-CursorAway }
function Invoke-Redo { Send-Keys '%e' 300; Send-Keys 'r' 1000; Move-CursorAway }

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

$savedSettings = if (Test-Path $settings) { [System.IO.File]::ReadAllBytes($settings) } else { $null }
$savedPath = $env:PATH
$script:process = $null
$started = Get-Date
try {
    # ウィンドウやパネルの配置をそろえるため、設定は既定にする（終わったら元に戻す）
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
    if (-not $front) { throw 'The app could not be brought to the front' }
    Move-CursorAway

    $rect = [Ppa3dCheck]::Viewport($script:window)
    $cx = [int](($rect.Left + $rect.Right) / 2)
    $cy = [int](($rect.Top + $rect.Bottom) / 2)
    $reach = [int](($rect.Bottom - $rect.Top) * 0.3)

    $row = 48 # サムネイルの大きさ（論理ピクセル）。行はこれより少し高い
    $list = (Find-Control 'layerList').Current.BoundingRectangle.Height
    Expect 'The layer list has room for 3 rows' ($list -ge 3 * $row) "($list px)"
    Set-Number 'brushSize' 60
    Set-Checked 'brushChannel_baseColor' $false
    Set-Checked 'brushChannel_normal' $true
    Set-Number 'brushNormalTilt' 60
    Set-Number 'brushNormalDirection' 180
    $initial = Get-ViewportBitmap

    # 2. 左へ傾いた法線で横に塗る
    Invoke-Stroke ($cx - $reach) $cy ($cx + $reach) $cy
    $painted = Get-ViewportBitmap
    Save-WindowShot "$Tag-painted.png"
    $diff = Compare-Bitmaps $initial $painted
    Expect 'Painting a normal changes the shading' ($diff.Changed -gt 50) "(changed $($diff.Changed), largest $($diff.Largest))"

    # 3. 傾き 0 で平らに戻す（縁のぼけた所まで覆うよう、太いブラシで塗る）
    Set-Number 'brushSize' 160
    Set-Number 'brushNormalTilt' 0
    Invoke-Stroke ($cx - $reach) $cy ($cx + $reach) $cy
    $diff = Compare-Bitmaps $initial (Get-ViewportBitmap)
    Expect 'Tilt 0 paints it flat again' ($diff.Changed -le $sameLimit) "(changed $($diff.Changed), largest $($diff.Largest))"

    # 4. 取り消し・やり直し
    Invoke-Undo
    $diff = Compare-Bitmaps $painted (Get-ViewportBitmap)
    Expect 'Undo brings the painted normal back' ($diff.Changed -le $sameLimit) "(changed $($diff.Changed))"
    Invoke-Undo
    $diff = Compare-Bitmaps $initial (Get-ViewportBitmap)
    Expect 'Undo goes back to unpainted' ($diff.Changed -le $sameLimit) "(changed $($diff.Changed))"
    Invoke-Redo
    $diff = Compare-Bitmaps $painted (Get-ViewportBitmap)
    Expect 'Redo paints the normal again' ($diff.Changed -le $sameLimit) "(changed $($diff.Changed))"

    # 5. 高さを縦に塗り、最終的な法線を見る（View > Channel > Normal）
    Set-Checked 'brushChannel_normal' $false
    Set-Checked 'brushChannel_height' $true
    Set-Number 'brushChannelValue_height' 100
    Set-Number 'brushHardness' 20
    Set-Number 'heightStrength' 10
    Invoke-Stroke $cx ($cy - $reach) $cx ($cy + $reach)
    Send-Keys '%v' 300; Send-Keys 'c' 300; Send-Keys 'n' 1000
    Move-CursorAway
    $final = Get-ViewportBitmap
    Save-WindowShot "$Tag-final.png"
    $mx = [int]($final.Width / 2); $my = [int]($final.Height / 2)
    $left = $final.GetPixel($mx - [int]($reach * 0.6), $my)
    Expect 'The painted normal leans left (dark red)' ($left.R -lt 60 -and [Math]::Abs($left.G - 128) -le 8) "($left)"
    # 高さの線だけの所（塗った法線より上）を横に見て、左右の斜面の赤を調べる
    $low = 255; $high = 0
    for ($x = $mx - 60; $x -le $mx + 60; ++$x) {
        $red = $final.GetPixel($x, $my - [int]($reach * 0.6)).R
        if ($red -lt $low) { $low = $red }
        if ($red -gt $high) { $high = $red }
    }
    Expect 'Height slopes show in the normal view' ($low -lt 120 -and $high -gt 136) "(red $low to $high)"
    Save-ProjectAs 'normal.3dppa'
} finally {
    $env:PATH = $savedPath
    if ($script:process -and -not $script:process.HasExited) {
        $script:process.CloseMainWindow() | Out-Null
        if (-not $script:process.WaitForExit(15000)) { Write-Host 'The app did not close; stopping it'; $script:process.Kill() }
    }
    if ($null -ne $savedSettings) { [System.IO.File]::WriteAllBytes($settings, $savedSettings) }
    elseif (Test-Path $settings) { Remove-Item $settings }
}

# 保存したプロジェクトのチャンネル
$zip = [System.IO.Compression.ZipFile]::OpenRead((Join-Path $outPath 'normal.3dppa'))
try { $names = @($zip.Entries | ForEach-Object { $_.FullName }) } finally { $zip.Dispose() }
Expect 'The project has normal and height images' (@($names -match 'normal\.png$').Count -eq 1 -and @($names -match 'height\.png$').Count -eq 1) "($($names -join ', '))"

# この起動の分のログ（行の先頭は [yyyy-MM-dd HH:mm:ss.fff]）
$stamp = $started.ToString('yyyy-MM-dd HH:mm:ss')
$lines = @(Get-Content $log -Encoding utf8 | Where-Object { $_.Length -gt 21 -and $_.Substring(1, 19) -ge $stamp })
$bad = @($lines | Where-Object { $_ -match '\[(warning|error|critical)\]' })
$bad | Select-Object -First 20 | ForEach-Object { Write-Host $_ }
$lines | Where-Object { $_ -match 'Using GPU' } | ForEach-Object { Write-Host $_ }
Expect 'No warnings or errors in the log' ($lines.Count -gt 0 -and $bad.Count -eq 0) "(lines: $($lines.Count), warnings/errors: $($bad.Count))"
if ($script:failed) { Write-Host 'SOME CHECKS FAILED'; exit 1 }
Write-Host 'All checks passed'
exit 0
