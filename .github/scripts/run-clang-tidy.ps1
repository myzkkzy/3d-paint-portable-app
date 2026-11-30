# clang-tidy を自前のソース（Git 管理下の src/・tests/ の .cpp）に実行する
#   ヘッダは .clang-tidy の HeaderFilterRegex（src/ 配下）で、.cpp からインクルードされた分が解析される。
#   警告が1件でもあれば失敗する（--warnings-as-errors=*）。
#
# 前提：-BuildDir に compile_commands.json があること（Ninja のプリセットで configure 済み）。
#       moc などの生成ファイルが必要なので、ビルドの後に実行する。
# 例：  pwsh .github/scripts/run-clang-tidy.ps1 -BuildDir build/windows-msvc-debug
param(
    [string]$BuildDir = 'build/windows-msvc-debug',
    [string]$ClangTidy = 'clang-tidy',
    [int]$Jobs = [Environment]::ProcessorCount
)
$ErrorActionPreference = 'Stop'

if (-not (Test-Path (Join-Path $BuildDir 'compile_commands.json'))) {
    throw "$BuildDir/compile_commands.json がありません。先に cmake --preset でビルドしてください"
}
& $ClangTidy --version | Select-Object -First 2 | Write-Output

$files = @(git ls-files 'src/*.cpp' 'tests/*.cpp')
if ($files.Count -eq 0) { Write-Output '対象のファイルがありません'; exit 0 }
Write-Output "対象：$($files.Count) ファイル（並列 $Jobs）"

$results = $files | ForEach-Object -ThrottleLimit $Jobs -Parallel {
    $out = & $using:ClangTidy -p $using:BuildDir --quiet --warnings-as-errors='*' $_ 2>&1
    [pscustomobject]@{ File = $_; ExitCode = $LASTEXITCODE; Output = ($out -join "`n") }
}

$failed = @($results | Where-Object { $_.ExitCode -ne 0 })
foreach ($r in $failed) {
    Write-Output "---- $($r.File)"
    Write-Output $r.Output
}
if ($failed.Count -gt 0) { throw "clang-tidy の警告があります（$($failed.Count) ファイル）" }
Write-Output 'clang-tidy：警告なし'
