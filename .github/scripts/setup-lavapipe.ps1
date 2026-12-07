# CI で描画テスト（gpu ラベル）を GPU なしで実行するために、Vulkan のローダーと lavapipe を用意する（#68、ADR-031）
#   - ローダー（vulkan-1.dll）：LunarG の Vulkan Runtime の Components.zip（Vulkan SDK は 7z で展開するだけなので含まれない）
#   - lavapipe（Mesa のソフトウェアの Vulkan ドライバ）：pal1000/mesa-dist-win の release-msvc.7z から 2 ファイルだけ
#   どちらも版と SHA-256 を固定し、一致しなければ失敗する。置き場所は Destination（配布物とは別の一時フォルダ）。
#   ArchiveDir にダウンロードしたファイルがあれば使い回す（actions/cache で保存する）。
#   lavapipe と Vulkan SDK の Validation Layer をローダーに登録し（レジストリ。下の説明を参照）、PATH に Destination を足す。
#   -DriverOnly なら Validation Layer の登録と vulkaninfo での確認を省く（Vulkan SDK の無いランナー。ADR-051）。
#   GitHub Actions のランナー（使い捨て）でだけ使う。
param(
    [Parameter(Mandatory)][string]$VulkanRuntimeVersion,
    [Parameter(Mandatory)][string]$VulkanRuntimeSha256,
    [Parameter(Mandatory)][string]$MesaVersion,
    [Parameter(Mandatory)][string]$MesaSha256,
    [Parameter(Mandatory)][string]$ArchiveDir,
    [Parameter(Mandatory)][string]$Destination,
    [switch]$DriverOnly
)

$ErrorActionPreference = 'Stop'

function Get-VerifiedArchive {
    param([string]$Url, [string]$Path, [string]$Sha256)
    if (-not (Test-Path $Path)) {
        Write-Host "ダウンロード：$Url"
        # 一時的な失敗に備えて 3 回まで試す
        for ($attempt = 1; ; $attempt++) {
            try {
                Invoke-WebRequest -Uri $Url -OutFile $Path -UseBasicParsing
                break
            } catch {
                if ($attempt -ge 3) { throw }
                Write-Host "::warning::ダウンロードに失敗したのでやり直します（$attempt 回目）：$($_.Exception.Message)"
                Start-Sleep -Seconds 10
            }
        }
    }
    $actual = (Get-FileHash -Algorithm SHA256 -Path $Path).Hash
    if ($actual -ne $Sha256.ToUpperInvariant()) {
        Remove-Item $Path -Force   # 壊れたキャッシュを次に持ち越さない
        throw "SHA-256 が一致しません：$Path（期待 $Sha256、実際 $actual）"
    }
    Write-Host "SHA-256 を確認しました：$Path"
}

New-Item -ItemType Directory -Force -Path $ArchiveDir, $Destination | Out-Null
# Vulkan のローダーに渡すので、区切りをそろえた絶対パスにする
$ArchiveDir = [System.IO.Path]::GetFullPath($ArchiveDir)
$Destination = [System.IO.Path]::GetFullPath($Destination)

# 1. ローダー（vulkan-1.dll）
$runtimeName = "VulkanRT-X64-$VulkanRuntimeVersion-Components.zip"
$runtimeZip = Join-Path $ArchiveDir $runtimeName
Get-VerifiedArchive -Url "https://sdk.lunarg.com/sdk/download/$VulkanRuntimeVersion/windows/$runtimeName" `
    -Path $runtimeZip -Sha256 $VulkanRuntimeSha256
$runtimeDir = Join-Path $ArchiveDir 'vulkan-runtime'
if (Test-Path $runtimeDir) { Remove-Item -Recurse -Force $runtimeDir }
Expand-Archive -Path $runtimeZip -DestinationPath $runtimeDir
# zip には 32bit（x86）と 64bit（x64）の両方が入っている。64bit のものを選ぶ
$loaders = @(Get-ChildItem -Path $runtimeDir -Recurse -Filter 'vulkan-1.dll' |
    Where-Object { $_.FullName -match '[\\/](x64|amd64)[\\/]' })
if ($loaders.Count -ne 1) {
    Get-ChildItem -Path $runtimeDir -Recurse | ForEach-Object { Write-Host $_.FullName }
    throw "64bit の vulkan-1.dll を 1 つに決められません（$($loaders.Count) 個）"
}
Copy-Item $loaders[0].FullName -Destination $Destination

# 2. lavapipe（ドライバ本体とマニフェスト。マニフェストは同じフォルダの DLL を指す）
$mesaName = "mesa3d-$MesaVersion-release-msvc.7z"
$mesaArchive = Join-Path $ArchiveDir $mesaName
Get-VerifiedArchive -Url "https://github.com/pal1000/mesa-dist-win/releases/download/$MesaVersion/$mesaName" `
    -Path $mesaArchive -Sha256 $MesaSha256
& 7z e $mesaArchive "-o$Destination" 'x64/vulkan_lvp.dll' 'x64/lvp_icd.x86_64.json' -y | Out-Null
if ($LASTEXITCODE -ne 0) { throw "7z の展開に失敗しました（$LASTEXITCODE）" }

$manifest = Join-Path $Destination 'lvp_icd.x86_64.json'
foreach ($file in @('vulkan-1.dll', 'vulkan_lvp.dll', 'lvp_icd.x86_64.json')) {
    if (-not (Test-Path (Join-Path $Destination $file))) { throw "$file がありません" }
}
$entries = @(@{ Key = 'HKLM:\SOFTWARE\Khronos\Vulkan\Drivers'; Manifest = $manifest })
if (-not $DriverOnly) {
    $layerDir = Join-Path $env:VULKAN_SDK 'Bin'
    $layerManifest = Join-Path $layerDir 'VkLayer_khronos_validation.json'
    if (-not (Test-Path $layerManifest)) { throw "Validation Layer がありません：$layerManifest" }
    $entries += @{ Key = 'HKLM:\SOFTWARE\Khronos\Vulkan\ExplicitLayers'; Manifest = $layerManifest }
}

# GitHub のランナーのプロセスは管理者権限（昇格済み）で動くので、Vulkan のローダーは安全のため
# VK_DRIVER_FILES・VK_ADD_LAYER_PATH などの環境変数を無視し、レジストリだけを見る。
# そのため、使い捨てのランナーに限って、ドライバ（lavapipe）と Validation Layer のマニフェストを
# Khronos の標準の場所（HKLM\SOFTWARE\Khronos\Vulkan）に登録する。ランナーにはほかの Vulkan ドライバは無い
if ($env:GITHUB_ACTIONS -ne 'true') {
    throw 'このスクリプトは GitHub Actions のランナーでだけ使う（レジストリに書き込むため）。ローカルでは VK_DRIVER_FILES を使う'
}
foreach ($entry in $entries) {
    New-Item -Path $entry.Key -Force | Out-Null
    # 値の名前がマニフェストのパス、データの 0 は「有効」
    New-ItemProperty -Path $entry.Key -Name $entry.Manifest -PropertyType DWord -Value 0 -Force | Out-Null
    Write-Host "登録しました：$($entry.Key) に $($entry.Manifest)"
}

# 確認：このフォルダのローダーと lavapipe で、Vulkan のデバイスが見えるか。
#   見えなければローダーの診断（VK_LOADER_DEBUG）を出して失敗にする
if (-not $DriverOnly) {
    $env:PATH = "$Destination;$env:PATH"
    $vulkaninfo = Join-Path $layerDir 'vulkaninfoSDK.exe'
    $summary = & $vulkaninfo --summary 2>&1 | Out-String
    if ($LASTEXITCODE -ne 0 -or $summary -notmatch 'llvmpipe') {
        Write-Host $summary
        $env:VK_LOADER_DEBUG = 'error,warn,driver,layer'
        & $vulkaninfo --summary 2>&1 | ForEach-Object { Write-Host $_ }
        throw 'lavapipe の Vulkan デバイスが見えません（上のローダーの診断を参照）'
    }
    ($summary -split "`n") | Select-String 'deviceName|driverName|apiVersion' | ForEach-Object { Write-Host $_.Line.Trim() }
}
Write-Host "lavapipe の準備ができました：$Destination"

# 後のステップ（テスト）がこのフォルダの vulkan-1.dll を読むようにする
$Destination | Out-File -FilePath $env:GITHUB_PATH -Append -Encoding utf8
