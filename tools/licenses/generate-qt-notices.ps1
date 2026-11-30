# Qt に同梱されている第三者コンポーネントの表記（licenses/qt/THIRD-PARTY-NOTICES.txt）を、
# Qt のインストール先にある SBOM（SPDX JSON）から生成する。
#
# Qt のバージョンを上げたとき・配布する Qt のモジュールを変えたときに実行し、生成結果をコミットする。
# CI の Qt（aqtinstall）には SBOM が入っているとは限らないため、ビルド時には生成しない。
#
# 例：pwsh tools/licenses/generate-qt-notices.ps1 -QtRoot <Qt 6.12.1 msvc2022_64 のパス>
param(
    [Parameter(Mandatory)][string]$QtRoot,
    # 配布物に入る Qt のモジュール（SBOM のファイル名の接頭辞）。qtsvg は配らない（#43）
    [string[]]$Modules = @('qtbase'),
    [string]$Output = 'licenses/qt/THIRD-PARTY-NOTICES.txt',
    # 配布物に入らない Qt の部品（SBOM の「<所有者>_Attribution_」の所有者名）
    [string[]]$ExcludedOwners = @('Test', 'TestInternalsPrivate', 'DBus', 'Platform', 'QSQLiteDriverPlugin')
)
$ErrorActionPreference = 'Stop'

$sbomDir = Join-Path $QtRoot 'sbom'
$qtVersion = $null
$entries = [ordered]@{}
$extracted = [ordered]@{}
$licenseIds = [System.Collections.Generic.SortedSet[string]]::new()

foreach ($module in $Modules) {
    $file = Get-ChildItem $sbomDir -Filter "$module-*.spdx.json" | Select-Object -First 1
    if (-not $file) { throw "$sbomDir に $module の SBOM（*.spdx.json）がありません" }
    if (-not $qtVersion) { $qtVersion = [regex]::Match($file.Name, '-(\d+\.\d+\.\d+)\.spdx\.json$').Groups[1].Value }
    $doc = Get-Content $file.FullName -Raw -Encoding utf8 | ConvertFrom-Json

    foreach ($p in $doc.packages) {
        # Qt に同梱（バンドル）された第三者コンポーネントだけを対象にする
        #   qt-bundled-3rdparty-module-*          ：zlib・libpng・freetype などのバンドル版
        #   qt-3rdparty-sources-<所有者>-Attribution-*：Qt のモジュールに取り込まれたソース
        #   system-3rdparty-*（OS やドライバ側のライブラリ）は配布物に入らないので除く
        if ($p.SPDXID -notmatch '-qt-(bundled-3rdparty-module|3rdparty-sources)-') { continue }
        # 配布物に入らないもの：moc などのビルドツール用（Bootstrap）、テスト用、Linux 専用、使わない SQL ドライバ
        if ($p.name -like 'Bootstrap*') { continue }
        $owner = [regex]::Match($p.SPDXID, '-3rdparty-sources-([A-Za-z0-9]+)-Attribution-').Groups[1].Value
        if ($owner -in $ExcludedOwners) { continue }

        $name = $p.name -replace '^[A-Za-z0-9]+_Attribution_', ''
        $key = "$name|$($p.versionInfo)"
        if ($entries.Contains($key)) { continue }

        $license = if ($p.licenseConcluded -and $p.licenseConcluded -ne 'NOASSERTION') { $p.licenseConcluded } else { $p.licenseDeclared }
        $entries[$key] = [pscustomobject]@{
            Name      = $name
            Version   = $p.versionInfo
            License   = $license
            Copyright = $p.copyrightText
            Source    = $p.downloadLocation
            Module    = $module
        }
        foreach ($m in [regex]::Matches([string]$license, '[A-Za-z0-9.+-]+')) {
            if ($m.Value -notin @('AND', 'OR', 'WITH')) { [void]$licenseIds.Add($m.Value) }
        }
    }
    foreach ($e in $doc.hasExtractedLicensingInfos) {
        if (-not $extracted.Contains($e.licenseId)) { $extracted[$e.licenseId] = $e.extractedText }
    }
}

$sb = [System.Text.StringBuilder]::new()
[void]$sb.AppendLine("Third-party components included in Qt $qtVersion")
[void]$sb.AppendLine('=' * 60)
[void]$sb.AppendLine()
[void]$sb.AppendLine("Qt modules: $($Modules -join ', ')")
[void]$sb.AppendLine("Generated from the Qt SBOM (sbom/*.spdx.json) by tools/licenses/generate-qt-notices.ps1.")
[void]$sb.AppendLine('Do not edit by hand. Full texts of standard licenses: https://spdx.org/licenses/<License-ID>.html')
[void]$sb.AppendLine()

foreach ($e in $entries.Values) {
    [void]$sb.AppendLine('-' * 60)
    [void]$sb.AppendLine("$($e.Name) $($e.Version)")
    [void]$sb.AppendLine("License: $($e.License)")
    if ($e.Source -and $e.Source -ne 'NOASSERTION') { [void]$sb.AppendLine("Source: $($e.Source)") }
    if ($e.Copyright -and $e.Copyright -ne 'NOASSERTION') {
        [void]$sb.AppendLine()
        [void]$sb.AppendLine($e.Copyright.Trim())
    }
    [void]$sb.AppendLine()
}

[void]$sb.AppendLine('=' * 60)
[void]$sb.AppendLine('License identifiers used above')
[void]$sb.AppendLine('=' * 60)
foreach ($id in $licenseIds) {
    if ($id -like 'LicenseRef-*') { continue }
    [void]$sb.AppendLine("$id : https://spdx.org/licenses/$id.html")
}
[void]$sb.AppendLine()

# SBOM 独自のライセンス（LicenseRef-*）は本文を載せる。上のコンポーネントで使われているものだけ
foreach ($id in $extracted.Keys) {
    if (-not $licenseIds.Contains($id)) { continue }
    [void]$sb.AppendLine('=' * 60)
    [void]$sb.AppendLine($id)
    [void]$sb.AppendLine('=' * 60)
    [void]$sb.AppendLine($extracted[$id].Trim())
    [void]$sb.AppendLine()
}

New-Item -ItemType Directory -Force (Split-Path $Output) | Out-Null
[System.IO.File]::WriteAllText((Join-Path (Get-Location) $Output), $sb.ToString().Replace("`r`n", "`n"), [System.Text.UTF8Encoding]::new($false))
Write-Output "$Output：$($entries.Count) コンポーネント、ライセンス $($licenseIds.Count) 種類"
