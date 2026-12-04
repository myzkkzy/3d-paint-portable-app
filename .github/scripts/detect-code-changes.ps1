# CI でビルド・テスト・clang-tidy が要る変更かどうかを判定する（ADR-037）
#   -Base と -Head の間で変わったファイルが、すべてドキュメント（下の $docPatterns）なら code=false、
#   それ以外は code=true。判定できないとき（-Base が無いなど）も code=true にする（安全側）。
#   GITHUB_OUTPUT があれば code=<true|false> を書く。
#
# CI の checkout は fetch-depth: 2 にする。PR はマージコミット、main は squash したコミットなので、
#   既定の HEAD^1..HEAD でその変更のすべてが分かる。
# 例：  pwsh .github/scripts/detect-code-changes.ps1 -Base 23c9093^1 -Head 23c9093
param(
    [string]$Base = 'HEAD^1',
    [string]$Head = 'HEAD'
)
$ErrorActionPreference = 'Stop'

# ビルド・テスト・配布物に使わないファイル
$docPatterns = @(
    '^docs/',
    '\.md$',
    '^\.claude/',
    '^\.github/ISSUE_TEMPLATE/'
)

function Test-DocFile([string]$path) {
    foreach ($pattern in $docPatterns) {
        if ($path -match $pattern) { return $true }
    }
    return $false
}

$changed = @(git diff --name-only $Base $Head 2>$null)
$code = 'true'
if ($LASTEXITCODE -ne 0) {
    Write-Output "変更を調べられません（$Base..$Head）。すべてを実行します"
} elseif ($changed.Count -eq 0) {
    Write-Output "変更したファイルがありません（$Base..$Head）。すべてを実行します"
} else {
    $codeFiles = @($changed | Where-Object { -not (Test-DocFile $_) })
    Write-Output "変更したファイル：$($changed.Count)（ドキュメント以外 $($codeFiles.Count)）"
    $codeFiles | Select-Object -First 20 | ForEach-Object { Write-Output "  $_" }
    if ($codeFiles.Count -eq 0) {
        $code = 'false'
        Write-Output 'ドキュメントだけの変更なので、ビルド・テスト・clang-tidy を省きます'
    }
}

Write-Output "code=$code"
if ($env:GITHUB_OUTPUT) { "code=$code" | Out-File -FilePath $env:GITHUB_OUTPUT -Append -Encoding utf8 }
