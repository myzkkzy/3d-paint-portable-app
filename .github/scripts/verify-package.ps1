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
    'Paint3D.exe',
    'Qt6Core.dll', 'Qt6Gui.dll', 'Qt6Widgets.dll',
    'qwindows.dll',          # platforms プラグイン（無いと起動しない）
    'vcruntime140.dll', 'msvcp140.dll'
)
foreach ($f in $must) {
    if (-not (Get-ChildItem $Root -Recurse -Filter $f)) { throw "$f が配布物にありません" }
}

# LGPL の義務を満たすライセンス表記
if (-not (Test-Path (Join-Path $Root 'licenses'))) { throw 'licenses/ が配布物にありません' }

# 同梱してはいけないもの
#   vulkan-1.dll：GPU ドライバが入れるもの（CLAUDE.md「やってはいけないこと」）
#   settings.ini：実行時に生成される個人の設定
foreach ($f in @('vulkan-1.dll', 'settings.ini')) {
    if (Get-ChildItem $Root -Recurse -Filter $f) { throw "$f を同梱してはいけません" }
}

# Debug 版の Qt DLL が混ざっていないこと
if (Get-ChildItem $Root -Recurse -Filter 'Qt6*d.dll' | Where-Object { $_.BaseName -match '^Qt6\w+d$' }) {
    throw 'Debug 版の Qt DLL が配布物に含まれています'
}

$size = (Get-ChildItem $Root -Recurse -File | Measure-Object Length -Sum).Sum
Write-Output ("配布物の検証 OK：{0}（{1:N1} MB）" -f $Root, ($size / 1MB))
