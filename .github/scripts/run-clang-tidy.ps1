# clang-tidy を自前のソース（Git 管理下の src/・tests/ の .cpp と src/ の .c）に実行する
#   ヘッダは .clang-tidy の HeaderFilterRegex（src/ 配下）で、ソースからインクルードされた分が解析される。
#   C のファイルでは、C++ 専用のチェックを clang-tidy が外す。
#   警告が1件でもあれば失敗する（--warnings-as-errors=*）。
#
# 警告の無かったファイルは覚えておき、入力が同じなら次から解析を飛ばす（ADR-037）。
#   入力：clang-tidy の版、Windows SDK の版、Git 管理下の .clang-tidy、このスクリプト、
#         compile_commands.json のコマンド、ソースと、インクルードしたファイル（ninja -t deps の一覧）の中身
#   覚えるのは警告が無かったときだけ。-NoCache で全部を解析する。
#
# 並列数と優先度（ADR-037）：
#   CI（環境変数 CI=true）では論理コアの数だけ並列に実行する。
#   ローカルでは、ほかの作業を妨げないよう、論理コアの半分にし、優先度を「通常以下」にする
#   （clang-tidy の子プロセスも「通常以下」になる）。-Jobs で並列数を変えられる。
#
# 前提：-BuildDir に compile_commands.json があること（Ninja のプリセットで configure 済み）。
#       moc などの生成ファイルとインクルードの一覧（.ninja_deps）が必要なので、ビルドの後に実行する。
# 例：  pwsh .github/scripts/run-clang-tidy.ps1 -BuildDir build/windows-msvc-debug
param(
    [string]$BuildDir = 'build/windows-msvc-debug',
    [string]$ClangTidy = 'clang-tidy',
    [string]$Ninja = 'ninja',
    # 並列数（0 は自動：CI では論理コアの数、ローカルではその半分）
    [int]$Jobs = 0,
    # 警告の無かったファイルを覚えておくフォルダ（既定は <BuildDir>/clang-tidy-cache）
    [string]$CacheDir = '',
    [switch]$NoCache
)
$ErrorActionPreference = 'Stop'

$isCi = $env:CI -eq 'true'
if ($Jobs -le 0) {
    $cores = [Environment]::ProcessorCount
    $Jobs = if ($isCi) { $cores } else { [Math]::Max(1, [Math]::Floor($cores / 2)) }
}
if (-not $isCi) {
    [Diagnostics.Process]::GetCurrentProcess().PriorityClass = 'BelowNormal'
}
$priority = [Diagnostics.Process]::GetCurrentProcess().PriorityClass

$compileCommandsPath = Join-Path $BuildDir 'compile_commands.json'
if (-not (Test-Path $compileCommandsPath)) {
    throw "$BuildDir/compile_commands.json がありません。先に cmake --preset でビルドしてください"
}
$tidyVersion = (& $ClangTidy --version) -join "`n"
$tidyVersion -split "`n" | Select-Object -First 2 | Write-Output

$files = @(git ls-files 'src/*.cpp' 'src/*.c' 'tests/*.cpp')
if ($files.Count -eq 0) { Write-Output '対象のファイルがありません'; exit 0 }

# ---- キャッシュのキー ---------------------------------------------------------------------------

$fullBuildDir = [IO.Path]::GetFullPath($BuildDir)
if (-not $CacheDir) { $CacheDir = Join-Path $fullBuildDir 'clang-tidy-cache' }

function Get-TextHash([string]$text) {
    $bytes = [Text.Encoding]::UTF8.GetBytes($text)
    return [Convert]::ToHexString([Security.Cryptography.SHA256]::HashData($bytes))
}

# 同じファイルは 1 回だけ読む（Qt などのヘッダは多くのソースがインクルードする）
$fileHashes = @{}
function Get-FileHashCached([string]$path) {
    if (-not $fileHashes.ContainsKey($path)) {
        $fileHashes[$path] = [Convert]::ToHexString(
            [Security.Cryptography.SHA256]::HashData([IO.File]::ReadAllBytes($path)))
    }
    return $fileHashes[$path]
}

# ninja -t deps の一覧：出力ファイル（フルパス）→ インクルードしたファイル（フルパス）。
#   一覧が VALID でない（ビルドが古い）ものは入れない（そのソースはキャッシュを使わない）
function Read-NinjaDeps {
    $deps = @{}
    $lines = & $Ninja -C $fullBuildDir -t deps 2>$null
    if ($LASTEXITCODE -ne 0) { return $null }
    $current = $null
    foreach ($line in $lines) {
        if ($line -match '^(\S.*): #deps \d+, deps mtime \d+ \((\w+)\)$') {
            $current = $null
            if ($Matches[2] -eq 'VALID') {
                $current = [Collections.Generic.List[string]]::new()
                $deps[[IO.Path]::GetFullPath($Matches[1], $fullBuildDir)] = $current
            }
        } elseif ($null -ne $current -and $line -match '^\s+(\S.*)$') {
            $current.Add([IO.Path]::GetFullPath($Matches[1].Trim(), $fullBuildDir))
        }
    }
    return $deps
}

# ソース（フルパス）→ キャッシュのキー。キーを作れないファイル（一覧が無いなど）は入れない
function Get-CacheKeys {
    $deps = Read-NinjaDeps
    if ($null -eq $deps) {
        Write-Warning 'ninja -t deps を実行できないので、キャッシュを使いません'
        return @{}
    }
    $entries = @{}
    foreach ($entry in (Get-Content -Raw -Encoding utf8 $compileCommandsPath | ConvertFrom-Json)) {
        if (-not $entry.output) { continue }
        $command = if ($entry.command) { $entry.command } else { $entry.arguments -join ' ' }
        $output = [IO.Path]::GetFullPath($entry.output, $entry.directory)
        $entries[[IO.Path]::GetFullPath($entry.file, $entry.directory)] = @{ Command = $command; Output = $output }
    }

    $configs = @(git ls-files '.clang-tidy' '*/.clang-tidy') | Sort-Object |
        ForEach-Object { "$_`n$(Get-FileHashCached ([IO.Path]::GetFullPath($_)))" }
    # 標準ライブラリと Windows SDK のヘッダは ninja の一覧に出ないので、版で代える
    #   （MSVC の版はコマンドの cl.exe のパスに入っている）
    $toolchain = "WindowsSDKVersion=$env:WindowsSDKVersion"
    $common = (@($tidyVersion, $toolchain, (Get-FileHashCached $PSCommandPath)) + $configs) -join "`n"

    $keys = @{}
    foreach ($file in $files) {
        $source = [IO.Path]::GetFullPath($file)
        $entry = $entries[$source]
        if (-not $entry) { continue }
        $included = $deps[$entry.Output]
        if ($null -eq $included) { continue }
        $parts = [Collections.Generic.List[string]]::new()
        $parts.Add($common)
        $parts.Add($entry.Command)
        $parts.Add("$file`n$(Get-FileHashCached $source)")
        foreach ($path in ($included | Sort-Object -Unique)) {
            if (-not (Test-Path -LiteralPath $path -PathType Leaf)) { $parts = $null; break }
            $parts.Add("$path`n$(Get-FileHashCached $path)")
        }
        if ($parts) { $keys[$file] = Get-TextHash ($parts -join "`n") }
    }
    return $keys
}

$keys = @{}
if (-not $NoCache) {
    $keys = Get-CacheKeys
    New-Item -ItemType Directory -Force -Path $CacheDir | Out-Null
}
$targets = @($files | Where-Object {
        -not ($keys.ContainsKey($_) -and (Test-Path -LiteralPath (Join-Path $CacheDir $keys[$_])))
    })
$skipped = $files.Count - $targets.Count
Write-Output ("対象：$($files.Count) ファイル（解析 $($targets.Count)、キャッシュで省略 $skipped、" +
    "並列 $Jobs、優先度 $priority）")

# ---- 解析 ---------------------------------------------------------------------------------------

$results = @($targets | ForEach-Object -ThrottleLimit $Jobs -Parallel {
        $out = & $using:ClangTidy -p $using:BuildDir --quiet --warnings-as-errors='*' $_ 2>&1
        [pscustomobject]@{ File = $_; ExitCode = $LASTEXITCODE; Output = ($out -join "`n") }
    })

$failed = @($results | Where-Object { $_.ExitCode -ne 0 })
foreach ($r in $failed) {
    Write-Output "---- $($r.File)"
    Write-Output $r.Output
}

# 警告の無かったファイルを覚え、今回のどのファイルのキーでもないものは消す（増え続けないように）
if (-not $NoCache) {
    $failedFiles = @($failed | ForEach-Object File)
    $current = @{}
    foreach ($file in $keys.Keys) {
        if ($failedFiles -contains $file) { continue }
        $current[$keys[$file]] = $true
        $marker = Join-Path $CacheDir $keys[$file]
        if (-not (Test-Path -LiteralPath $marker)) { New-Item -ItemType File -Path $marker | Out-Null }
    }
    Get-ChildItem -LiteralPath $CacheDir -File |
        Where-Object { -not $current.ContainsKey($_.Name) } |
        Remove-Item -Force
}

if ($failed.Count -gt 0) { throw "clang-tidy の警告があります（$($failed.Count) ファイル）" }
Write-Output 'clang-tidy：警告なし'
