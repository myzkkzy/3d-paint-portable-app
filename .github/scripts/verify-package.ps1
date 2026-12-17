# ポータブル配布物（cmake --install の出力）を検証する
#   必要なファイルが揃っていること、同梱してはいけないファイルが無いことを確認する。
#   失敗したら Workflow ではなく CMake の install ルール（src/app/CMakeLists.txt）を直す。
param(
    [Parameter(Mandatory)][string]$Root
)
$ErrorActionPreference = 'Stop'

if (-not (Test-Path $Root)) { throw "$Root がありません" }

# exe の隣に必要なもの（Qt の DLL・プラグイン、VC++ ランタイム）
$must = @(
    '3DPPA.exe',
    'Qt6Core.dll', 'Qt6Gui.dll', 'Qt6Widgets.dll',
    'qwindows.dll',          # platforms プラグイン（無いと起動しない）
    'vcruntime140.dll', 'msvcp140.dll'
)
foreach ($f in $must) {
    if (-not (Get-ChildItem $Root -Recurse -Filter $f)) { throw "$f が配布物にありません" }
}

# 利用者向けの説明（packaging/README.txt）
if (-not (Test-Path (Join-Path $Root 'README.txt'))) { throw 'README.txt が配布物にありません' }

# シェーダー（glslc で作った SPIR-V。実行ファイルの隣の shaders/。#26）
#   リポジトリの shaders/*.vert・*.frag のすべてに、対応する .spv があること。1 つでも欠けると起動しない
$shaderDir = Join-Path $PSScriptRoot '../../shaders'
$shaders = @(Get-ChildItem $shaderDir -File | Where-Object { $_.Extension -in '.vert', '.frag' })
if ($shaders.Count -eq 0) { throw "$shaderDir にシェーダーのソースがありません" }
foreach ($s in $shaders) {
    $f = "shaders/$($s.Name).spv"
    if (-not (Test-Path (Join-Path $Root $f))) { throw "$f が配布物にありません" }
}

# 環境光の HDRI（実行ファイルの隣の environments/。#107）。無くても起動するが、一様な光になる。
#   LFS のポインタ（数百バイト）のまま入っていないことも確かめる
$environment = Join-Path $Root 'environments/studio_small_09_1k.hdr'
if (-not (Test-Path $environment)) { throw 'environments/studio_small_09_1k.hdr が配布物にありません' }
if ((Get-Item $environment).Length -lt 100KB) { throw 'environments/studio_small_09_1k.hdr が LFS のポインタのままです' }

# ライセンス表記（Qt の LGPL の義務と、依存ライブラリの表記）
$licenseFiles = @(
    'licenses/README.txt',
    'licenses/qt/LGPL-3.0.txt', 'licenses/qt/GPL-3.0.txt', 'licenses/qt/THIRD-PARTY-NOTICES.txt',
    'licenses/third-party/assimp.txt', 'licenses/third-party/glm.txt', 'licenses/third-party/zlib.txt',
    'licenses/third-party/spdlog.txt', 'licenses/third-party/mikktspace.txt',
    'licenses/environments/studio_small_09.txt'
)
foreach ($f in $licenseFiles) {
    if (-not (Test-Path (Join-Path $Root $f))) { throw "$f が配布物にありません" }
}
if (Select-String -Path (Join-Path $Root 'licenses/README.txt') -Pattern 'TODO' -Quiet) {
    throw 'licenses/README.txt に TODO が残っています'
}
# テストだけで使うライブラリは入れない
if (Test-Path (Join-Path $Root 'licenses/third-party/gtest.txt')) { throw 'gtest のライセンスは配布物に入れません（テスト専用）' }

# 同梱してはいけないもの
#   vulkan-1.dll：GPU ドライバが入れるもの（CLAUDE.md「やってはいけないこと」）
#   settings.ini・logs/：実行時に生成される個人の設定とログ
#   その他：3DPPA が使わない Qt の付属物（src/app/CMakeLists.txt の PPA3D_WINDEPLOYQT_OPTIONS、#43）
$forbidden = @(
    'vulkan-1.dll', 'settings.ini',
    'opengl32sw.dll', 'vc_redist*.exe',
    'd3dcompiler_47.dll', 'dxcompiler.dll', 'dxil.dll',
    'Qt6Network.dll', 'Qt6Svg.dll',
    'ucrtbase.dll', 'api-ms-win-*.dll'
)
foreach ($f in $forbidden) {
    if (Get-ChildItem $Root -Recurse -Filter $f) { throw "$f を同梱してはいけません" }
}
foreach ($d in @('tls', 'networkinformation', 'generic', 'iconengines')) {
    if (Test-Path (Join-Path $Root $d)) { throw "プラグイン $d/ を同梱してはいけません" }
}
if (Test-Path (Join-Path $Root 'logs')) { throw 'logs/ を同梱してはいけません（実行時に作られるログ）' }

# Debug 版の Qt DLL が混ざっていないこと
if (Get-ChildItem $Root -Recurse -Filter 'Qt6*d.dll' | Where-Object { $_.BaseName -match '^Qt6\w+d$' }) {
    throw 'Debug 版の Qt DLL が配布物に含まれています'
}

$size = (Get-ChildItem $Root -Recurse -File | Measure-Object Length -Sum).Sum
Write-Output ("配布物の検証 OK：{0}（{1:N1} MB）" -f $Root, ($size / 1MB))
