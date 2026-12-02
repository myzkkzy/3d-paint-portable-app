# バージョンの整合性を確認する（ADR-015）
#   - CMakeLists.txt の project(VERSION) と vcpkg.json の version が一致すること
#   - -Tag を渡した場合は、タグ（vX.Y.Z または vX.Y.Z-<接尾辞>）とも一致すること
#     X.Y.Z は project(VERSION)、接尾辞は PPA3D_VERSION_SUFFIX と照合する
# 出力：照合したバージョン（X.Y.Z[-接尾辞]）を標準出力に書く
param(
    [string]$Tag = ''
)
$ErrorActionPreference = 'Stop'

$cmakeText = Get-Content CMakeLists.txt -Raw
$projectMatch = [regex]::Match($cmakeText, 'project\([^)]*?VERSION\s+(\d+\.\d+\.\d+)')
if (-not $projectMatch.Success) { throw 'CMakeLists.txt の project(VERSION) が見つかりません' }
$cmakeVersion = $projectMatch.Groups[1].Value

$suffixMatch = [regex]::Match($cmakeText, 'set\(PPA3D_VERSION_SUFFIX\s+"([^"]*)"\)')
if (-not $suffixMatch.Success) { throw 'CMakeLists.txt の set(PPA3D_VERSION_SUFFIX "...") が見つかりません' }
$suffix = $suffixMatch.Groups[1].Value

$vcpkgVersion = (Get-Content vcpkg.json -Raw | ConvertFrom-Json).version

if ($cmakeVersion -ne $vcpkgVersion) {
    throw "CMakeLists.txt ($cmakeVersion) と vcpkg.json ($vcpkgVersion) のバージョンが一致しません"
}

$full = if ($suffix) { "$cmakeVersion-$suffix" } else { $cmakeVersion }

if ($Tag) {
    $tagMatch = [regex]::Match($Tag, '^v(\d+\.\d+\.\d+)(?:-([0-9A-Za-z]+(?:\.[0-9A-Za-z]+)*))?$')
    if (-not $tagMatch.Success) { throw "タグ $Tag は vX.Y.Z または vX.Y.Z-<接尾辞> の形式ではありません" }
    $tagVersion = $tagMatch.Groups[1].Value
    $tagSuffix = $tagMatch.Groups[2].Value
    if ($tagVersion -ne $cmakeVersion -or $tagSuffix -ne $suffix) {
        throw "タグ $Tag とプロジェクトのバージョン $full（CMakeLists.txt / vcpkg.json / PPA3D_VERSION_SUFFIX）が一致しません"
    }
}

Write-Output $full
