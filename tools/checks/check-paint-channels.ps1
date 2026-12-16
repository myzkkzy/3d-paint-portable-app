# 実際のマウス・キー入力で、ブラシの「塗るチャンネル」を確かめる（#104、ADR-070）
#
# アプリでモデルを開き、次の順に操作して、途中ごとにプロジェクトを保存する。
#   0. 何も塗らずに保存する                                     → 0-start.3dppa
#   1. 既定（ベースカラーだけ）で横に塗る                       → 1-base.3dppa
#   2. ベースカラーを外し、ラフネスだけを選んで（値 75%）縦に塗る → 2-roughness.3dppa
#   3. Ctrl+Z で取り消す                                         → 3-undone.3dppa
#   4. Ctrl+Y でやり直す                                         → 4-redone.3dppa
#   5. 「表示 > チャンネル > ラフネス」に切り替え、画面を撮る（#105）  → roughness-view.png
# 保存したファイルのレイヤー画像を読み、次を確かめる。
#   - ベースカラーは 1 の横のストロークで塗られ、1〜4 のファイルではまったく同じ
#     （2 の縦のストロークは、ベースカラーが透明な所も通るが、色を変えない）
#   - 2 と 4 のラフネスは、塗った所が選んだ値（75% → 191）で、2 と 4 は同じ画素
#   - 3 のラフネスは、どこにも塗られていない
#   - メタリック・高さは、どのファイルにも塗られていない
#   - ラフネスだけの表示で、縦のストロークの所は選んだ値（191）の灰色、塗っていない所は既定（0.5 → 128）の
#     灰色に見え、ステータスバーに "Channel: Roughness" が出る。マテリアルに戻すと消える
#   - この起動の分のログに、警告・エラー（Validation Layer を含む）が無い
#
# チャンネルの選択と値は UI Automation で部品の名前から操作する（座標を使わない）。
# 塗るときだけマウスを、取り消し・やり直し・保存ではキーを、本物の入力と同じ経路で送る。
# 入力の前に、前面のウィンドウとカーソルの下がアプリであることを確かめ、違えば止める。
# 実行中（1 分ほど）は PC に触らないこと。終わったら exe の隣の settings.ini を元に戻す。
# Qt の DLL は $env:QT_ROOT_DIR\bin から読む（ビルドと同じ環境変数。配布物（dist/）なら不要）。
#
# 例：pwsh tools/checks/check-paint-channels.ps1 -Exe build/windows-msvc-debug/3DPPA.exe `
#         -OutDir $env:TEMP/paint-channels -Gpu 0
param(
    [Parameter(Mandatory)][string]$Exe,
    # 保存するプロジェクトの置き場所（中の同じ名前のファイルは上書きする）
    [Parameter(Mandatory)][string]$OutDir,
    [string]$Model = 'assets/test/models/quad.obj',
    # GPU の番号（ログの「GPU 0: ...」の番号）。負なら指定しない
    [int]$Gpu = -1,
    # ラフネスに塗る値（%）
    [int]$RoughnessPercent = 75,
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
Add-Type -AssemblyName System.IO.Compression
Add-Type @'
using System;
using System.Collections.Generic;
using System.IO;
using System.IO.Compression;
using System.Runtime.InteropServices;
using System.Text;

public static class Ppa3dCheck {
    [StructLayout(LayoutKind.Sequential)] public struct RECT { public int Left, Top, Right, Bottom; }
    [StructLayout(LayoutKind.Sequential)] public struct POINT { public int X, Y; }
    delegate bool EnumProc(IntPtr hwnd, IntPtr param);
    [DllImport("user32.dll")] public static extern bool SetProcessDPIAware();
    [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr hwnd);
    [DllImport("user32.dll")] public static extern IntPtr GetForegroundWindow();
    [DllImport("user32.dll")] public static extern bool ShowWindow(IntPtr hwnd, int cmd);
    [DllImport("user32.dll")] public static extern bool MoveWindow(IntPtr hwnd, int x, int y, int w, int h, bool repaint);
    [DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(IntPtr hwnd, out uint pid);
    [DllImport("user32.dll")] public static extern IntPtr WindowFromPoint(POINT point);
    [DllImport("user32.dll")] public static extern bool SetCursorPos(int x, int y);
    [DllImport("user32.dll")] public static extern void mouse_event(uint flags, int dx, int dy, uint data, UIntPtr extra);
    [DllImport("user32.dll")] static extern void keybd_event(byte vk, byte scan, uint flags, UIntPtr extra);
    [DllImport("user32.dll")] static extern bool GetWindowRect(IntPtr hwnd, out RECT rect);
    [DllImport("user32.dll")] static extern bool IsWindowVisible(IntPtr hwnd);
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

    // PNG（インターレース無し）を読み、成分ごとの値（16bit の画像は 0〜65535）を返す
    public sealed class Image { public int Width, Height, Channels; public int[] Samples; }
    public static Image ReadPng(byte[] bytes) {
        int pos = 8, width = 0, height = 0, depth = 0, type = 0;
        var data = new MemoryStream();
        while (pos < bytes.Length) {
            int length = (bytes[pos] << 24) | (bytes[pos + 1] << 16) | (bytes[pos + 2] << 8) | bytes[pos + 3];
            string kind = Encoding.ASCII.GetString(bytes, pos + 4, 4);
            int body = pos + 8;
            if (kind == "IHDR") {
                width = (bytes[body] << 24) | (bytes[body + 1] << 16) | (bytes[body + 2] << 8) | bytes[body + 3];
                height = (bytes[body + 4] << 24) | (bytes[body + 5] << 16) | (bytes[body + 6] << 8) | bytes[body + 7];
                depth = bytes[body + 8];
                type = bytes[body + 9];
                if (bytes[body + 12] != 0) { throw new InvalidDataException("interlaced PNG"); }
            } else if (kind == "IDAT") {
                data.Write(bytes, body, length);
            }
            pos = body + length + 4;
        }
        int channels = type == 0 ? 1 : type == 2 ? 3 : type == 4 ? 2 : type == 6 ? 4 : 0;
        if (channels == 0 || (depth != 8 && depth != 16)) { throw new InvalidDataException("unsupported PNG"); }
        int bpp = channels * depth / 8, stride = width * bpp;
        var raw = new MemoryStream();
        data.Position = 0;
        using (var z = new ZLibStream(data, CompressionMode.Decompress)) { z.CopyTo(raw); }
        byte[] input = raw.ToArray();
        byte[] pixels = new byte[stride * height];
        for (int y = 0; y < height; ++y) {
            int filter = input[y * (stride + 1)];
            int src = y * (stride + 1) + 1, dst = y * stride;
            for (int i = 0; i < stride; ++i) {
                int a = i >= bpp ? pixels[dst + i - bpp] : 0;
                int b = y > 0 ? pixels[dst + i - stride] : 0;
                int c = (i >= bpp && y > 0) ? pixels[dst + i - stride - bpp] : 0;
                int x = input[src + i], value;
                switch (filter) {
                    case 0: value = x; break;
                    case 1: value = x + a; break;
                    case 2: value = x + b; break;
                    case 3: value = x + ((a + b) >> 1); break;
                    case 4: {
                        int p = a + b - c, pa = Math.Abs(p - a), pb = Math.Abs(p - b), pc = Math.Abs(p - c);
                        value = x + ((pa <= pb && pa <= pc) ? a : (pb <= pc ? b : c));
                        break;
                    }
                    default: throw new InvalidDataException("bad PNG filter");
                }
                pixels[dst + i] = (byte)value;
            }
        }
        int count = width * height * channels;
        var samples = new int[count];
        for (int i = 0; i < count; ++i) {
            samples[i] = depth == 8 ? pixels[i] : (pixels[2 * i] << 8) | pixels[2 * i + 1];
        }
        return new Image { Width = width, Height = height, Channels = channels, Samples = samples };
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
    # ブラシの輪郭が残らないよう、カーソルをビューポートの外（ウィンドウのタイトルバー）へ
    [Ppa3dCheck]::SetCursorPos($script:titleX, $script:titleY) | Out-Null
    Start-Sleep -Milliseconds 1500 # 最後の GPU の結果がそろうまで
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

function Set-Number([string]$Name, [int]$Value) {
    $range = (Find-Control $Name).GetCurrentPattern([System.Windows.Automation.RangeValuePattern]::Pattern)
    $range.SetValue($Value)
    Start-Sleep -Milliseconds 300
    Expect "$Name is $Value" ([int]$range.Current.Value -eq $Value) "(got $($range.Current.Value))"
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

# プロジェクトのレイヤー画像（チャンネル名 → 画像）。最初のテクスチャセットの一番上のレイヤーを読む
function Read-Layers([string]$Name) {
    $zip = [System.IO.Compression.ZipFile]::OpenRead((Join-Path $outPath $Name))
    try {
        $reader = New-Object System.IO.StreamReader ($zip.GetEntry('project.json').Open())
        $json = $reader.ReadToEnd() | ConvertFrom-Json
        $reader.Dispose()
        $layers = @($json.document.textureSets[0].layers)
        $id = $layers[-1].id
        $images = @{}
        foreach ($entry in $zip.Entries) {
            if ($entry.FullName -match "^layers/$id/(\w+)\.png$") {
                $stream = New-Object System.IO.MemoryStream
                $source = $entry.Open()
                $source.CopyTo($stream)
                $source.Dispose()
                $images[$Matches[1]] = [Ppa3dCheck]::ReadPng($stream.ToArray())
            }
        }
        return @{ Count = $layers.Count; Images = $images }
    } finally { $zip.Dispose() }
}

# 値と不透明度の画像（グレー＋アルファ）で、不透明度が 0 でない画素の数
function Get-PaintedCount($Image) {
    if ($null -eq $Image) { return 0 }
    $count = 0
    for ($i = 1; $i -lt $Image.Samples.Length; $i += 2) { if ($Image.Samples[$i] -ne 0) { ++$count } }
    return $count
}

# RGBA の画像で、アルファが 0 でない画素の数
function Get-OpaqueCount($Image) {
    if ($null -eq $Image) { return 0 }
    $count = 0
    for ($i = 3; $i -lt $Image.Samples.Length; $i += 4) { if ($Image.Samples[$i] -ne 0) { ++$count } }
    return $count
}

function Test-SameImage($A, $B) {
    if ($null -eq $A -or $null -eq $B) { return $false }
    return [System.Linq.Enumerable]::SequenceEqual([int[]]$A.Samples, [int[]]$B.Samples)
}

# ステータスバーの表示のチャンネルの文字（隠れていれば空）
function Get-StatusChannel {
    try { $label = Find-Control 'displayChannel' } catch { return '' } # 隠れた部品は UI Automation に出ないことがある
    if ($label.Current.IsOffscreen) { return '' }
    return $label.Current.Name
}

# 画面の (x, y) の画素の灰色の値（R・G・B の平均。0〜255）。カーソルの輪が写らないよう、ほかの所へ動かしてから読む
function Get-ScreenGray([int]$X, [int]$Y) {
    if ([Ppa3dCheck]::ProcessAt($X, $Y) -ne $script:appPid) { throw "Another window is at ($X, $Y)" }
    $bitmap = New-Object System.Drawing.Bitmap 1, 1
    try {
        $graphics = [System.Drawing.Graphics]::FromImage($bitmap)
        $graphics.CopyFromScreen($X, $Y, 0, 0, $bitmap.Size)
        $graphics.Dispose()
        $color = $bitmap.GetPixel(0, 0)
        if ([Math]::Max([Math]::Abs($color.R - $color.G), [Math]::Abs($color.G - $color.B)) -gt 2) {
            Write-Host "     pixel ($X, $Y) is not gray: $color"
        }
        return [int](($color.R + $color.G + $color.B) / 3)
    } finally { $bitmap.Dispose() }
}

# アプリのウィンドウの範囲を画面から撮る（前面にあることを確かめてから）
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
    if (-not [Ppa3dCheck]::BringToFront($script:window)) { throw 'The app could not be brought to the front' }

    $rect = [Ppa3dCheck]::Viewport($script:window)
    $cx = [int](($rect.Left + $rect.Right) / 2)
    $cy = [int](($rect.Top + $rect.Bottom) / 2)
    $reach = [int](($rect.Bottom - $rect.Top) * 0.3)
    Set-Number 'brushSize' 40

    Save-ProjectAs '0-start.3dppa'

    # 1. 既定（ベースカラーだけ）で横に塗る
    Expect 'Base Color is selected by default' (
        (Find-Control 'brushChannel_baseColor').GetCurrentPattern([System.Windows.Automation.TogglePattern]::Pattern).Current.ToggleState -eq 'On')
    Invoke-Stroke ($cx - $reach) $cy ($cx + $reach) $cy
    Save-ProjectAs '1-base.3dppa'

    # 2. ラフネスだけを選んで縦に塗る（横のストロークと交わる）
    Set-Checked 'brushChannel_baseColor' $false
    Set-Checked 'brushChannel_roughness' $true
    Set-Number 'brushChannelValue_roughness' $RoughnessPercent
    Invoke-Stroke $cx ($cy - $reach) $cx ($cy + $reach)
    Save-ProjectAs '2-roughness.3dppa'

    # 3・4. 取り消して、やり直す
    Send-Keys '^z' 1500
    Save-ProjectAs '3-undone.3dppa'
    Send-Keys '^y' 1500
    Save-ProjectAs '4-redone.3dppa'

    # 5. ラフネスだけの表示（アクセラレータで 表示 > チャンネル > ラフネス）
    Send-Keys '%v' 300
    Send-Keys 'c' 300
    Send-Keys 'r' 1500
    Expect 'Status bar shows the roughness view' ((Get-StatusChannel) -eq 'Channel: Roughness') "(got '$(Get-StatusChannel)')"
    $expected = [Math]::Round($RoughnessPercent / 100.0 * 255.0)
    $painted = Get-ScreenGray $cx ($cy + [int]($reach / 2))
    $unpainted = Get-ScreenGray ($cx + [int]($reach / 2)) $cy
    Expect "Painted roughness looks $expected gray" ([Math]::Abs($painted - $expected) -le 2) "(got $painted)"
    Expect 'Unpainted roughness looks 128 gray' ([Math]::Abs($unpainted - 128) -le 2) "(got $unpainted)"
    Save-WindowShot 'roughness-view.png'
    Send-Keys '%v' 300
    Send-Keys 'c' 300
    Send-Keys 'm' 1000
    Expect 'Material view hides the channel name' ((Get-StatusChannel) -eq '') "(got '$(Get-StatusChannel)')"
} finally {
    $env:PATH = $savedPath
    if ($script:process -and -not $script:process.HasExited) {
        $script:process.CloseMainWindow() | Out-Null
        if (-not $script:process.WaitForExit(15000)) { Write-Host 'The app did not close; stopping it'; $script:process.Kill() }
    }
    if ($null -ne $savedSettings) { [System.IO.File]::WriteAllBytes($settings, $savedSettings) }
    elseif (Test-Path $settings) { Remove-Item $settings }
}

# 保存したファイルを比べる
$start = Read-Layers '0-start.3dppa'
$base = Read-Layers '1-base.3dppa'
$rough = Read-Layers '2-roughness.3dppa'
$undone = Read-Layers '3-undone.3dppa'
$redone = Read-Layers '4-redone.3dppa'
Expect 'Base color is saved after the first stroke' ($base.Images.ContainsKey('baseColor'))
$baseColor = $base.Images['baseColor']
# 塗る前はベースカラーがまだ確保されていないか透明で、1 回目のストロークで不透明な画素ができる
$before = Get-OpaqueCount $start.Images['baseColor']
$after = Get-OpaqueCount $baseColor
Expect 'The first stroke paints base color' ($before -eq 0 -and $after -gt 0) "(before: $before, after: $after)"
Expect 'Roughness-only stroke keeps base color' (Test-SameImage $baseColor $rough.Images['baseColor'])
Expect 'Undo keeps base color' (Test-SameImage $baseColor $undone.Images['baseColor'])
Expect 'Redo keeps base color' (Test-SameImage $baseColor $redone.Images['baseColor'])
Expect 'Roughness is not painted before the second stroke' ((Get-PaintedCount $base.Images['roughness']) -eq 0)

$roughness = $rough.Images['roughness']
$painted = Get-PaintedCount $roughness
Expect 'Roughness is painted by the second stroke' ($painted -gt 0) "(painted pixels: $painted)"
if ($painted -gt 0) {
    # 不透明度がほぼ 1 の画素の値が、選んだ値（8bit）になっている
    $expected = [Math]::Round($RoughnessPercent / 100.0 * 255.0)
    $full = 0; $wrong = 0; $sample = ''
    for ($i = 0; $i -lt $roughness.Samples.Length; $i += 2) {
        if ($roughness.Samples[$i + 1] -ge 250) {
            ++$full
            if ([Math]::Abs($roughness.Samples[$i] - $expected) -gt 1) { ++$wrong; $sample = "value $($roughness.Samples[$i])" }
        }
    }
    Expect "Roughness is $expected where fully painted" ($full -gt 0 -and $wrong -eq 0) "(full: $full, wrong: $wrong $sample)"
}
Expect 'Undo removes the roughness' ((Get-PaintedCount $undone.Images['roughness']) -eq 0)
Expect 'Redo restores the roughness' (Test-SameImage $roughness $redone.Images['roughness'])
foreach ($file in @($start, $base, $rough, $undone, $redone)) {
    if ((Get-PaintedCount $file.Images['metallic']) -ne 0 -or (Get-PaintedCount $file.Images['height']) -ne 0) {
        Expect 'Metallic and height stay unpainted' $false
        break
    }
}
Expect 'One layer in every file' ((@($start, $base, $rough, $undone, $redone) | Where-Object { $_.Count -ne 1 }).Count -eq 0)

# この起動の分のログ（行の先頭は [yyyy-MM-dd HH:mm:ss.fff]）
$stamp = $started.ToString('yyyy-MM-dd HH:mm:ss')
$lines = @(Get-Content $log -Encoding utf8 | Where-Object { $_.Length -gt 21 -and $_.Substring(1, 19) -ge $stamp })
$bad = @($lines | Where-Object { $_ -match '\[(warning|error|critical)\]' })
$bad | Select-Object -First 20 | ForEach-Object { Write-Host $_ }
Expect 'No warnings or errors in the log' ($lines.Count -gt 0 -and $bad.Count -eq 0) "(lines: $($lines.Count), warnings/errors: $($bad.Count))"

if ($script:failed) { Write-Host 'SOME CHECKS FAILED'; exit 1 }
Write-Host 'All checks passed'
exit 0
