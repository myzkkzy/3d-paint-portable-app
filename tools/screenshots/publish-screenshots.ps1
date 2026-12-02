# PR のスクリーンショットを screenshots ブランチに置き、PR 本文に貼る Markdown を出力する（ADR-020）
#
# - 画像は orphan ブランチ screenshots の issue-<番号>/ にコミットし、push する（main には入れない）
# - PNG は screenshots ブランチの .gitattributes で LFS に入る（初回にこのスクリプトが作る）
# - 一時フォルダに git worktree を作って作業するので、今の作業ツリーとブランチは変わらない
# - 出力する URL はコミットの SHA に固定する（後で差し替えても、過去の PR の表示は変わらない）
#
# 例：pwsh tools/screenshots/publish-screenshots.ps1 -Issue 27 -Files shot1.png,shot2.png `
#         -CoAuthor 'Claude <noreply@anthropic.com>'
param(
    [Parameter(Mandatory)][int]$Issue,
    [Parameter(Mandatory)][string[]]$Files,
    # コミットメッセージに付ける Co-Authored-By（任意）
    [string]$CoAuthor = '',
    [string]$Branch = 'screenshots',
    [string]$Remote = 'origin'
)
$ErrorActionPreference = 'Stop'

# 大きすぎる画像は PR で読み込みが遅く、LFS の容量も使う
$warnBytes = 1MB
$pngSignature = [byte[]](0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A)

# git を実行し、失敗したら例外にする。引数は配列で渡す（-C や --detach を PowerShell の引数と取り違えないため）
function Invoke-Git([string[]]$GitArgs) {
    $output = & git @GitArgs 2>&1
    if ($LASTEXITCODE -ne 0) { throw "git $($GitArgs -join ' ') が失敗しました：`n$($output -join "`n")" }
    return $output
}

# ---- 入力の確認
# pwsh -File で呼ぶと「a.png,b.png」が 1 つの文字列で届くので、カンマでも分ける
$Files = @($Files | ForEach-Object { $_ -split ',' } | ForEach-Object { $_.Trim() } | Where-Object { $_ })
$sources = foreach ($file in $Files) {
    if (-not (Test-Path $file -PathType Leaf)) { throw "$file がありません" }
    $item = Get-Item $file
    if ($item.Name -notmatch '^[A-Za-z0-9._-]+\.png$') {
        throw "$($item.Name)：ファイル名は英数字・. _ - だけの .png にしてください（URL にそのまま使うため）"
    }
    $head = [byte[]]::new(8)
    $stream = [System.IO.File]::OpenRead($item.FullName)
    try { $read = $stream.Read($head, 0, 8) } finally { $stream.Dispose() }
    if ($read -ne 8 -or -not [System.Linq.Enumerable]::SequenceEqual($head, $pngSignature)) {
        throw "$($item.Name) は PNG ではありません"
    }
    if ($item.Length -gt $warnBytes) {
        Write-Warning "$($item.Name) は $([math]::Round($item.Length / 1MB, 1)) MB あります。ウィンドウを小さくして撮り直すことを検討してください"
    }
    $item
}

$repoRoot = (Invoke-Git (@('rev-parse', '--show-toplevel')) | Select-Object -First 1).Trim()
$nameWithOwner = (& gh repo view --json nameWithOwner -q .nameWithOwner).Trim()
if ($LASTEXITCODE -ne 0 -or -not $nameWithOwner) { throw 'gh repo view でリポジトリ名を取れませんでした' }

$workDir = Join-Path ([System.IO.Path]::GetTempPath()) "ppa3d-screenshots-$([guid]::NewGuid().ToString('N').Substring(0, 8))"
$tempBranch = $null
Push-Location $repoRoot
try {
    # ---- screenshots ブランチを一時フォルダに取り出す
    & git ls-remote --exit-code --heads $Remote $Branch *> $null
    $exists = $LASTEXITCODE -eq 0
    if ($exists) {
        Invoke-Git (@('fetch', $Remote, $Branch)) | Out-Null
        # ローカルのブランチは作らず、取得したコミットの上に積む
        Invoke-Git (@('worktree', 'add', '--detach', $workDir, 'FETCH_HEAD')) | Out-Null
    } else {
        # 初回：main と履歴を共有しない orphan ブランチを作る（push 後に一時ブランチは消す）
        $tempBranch = "ppa3d-screenshots-tmp-$(Split-Path $workDir -Leaf)"
        Invoke-Git (@('worktree', 'add', '--orphan', '-b', $tempBranch, $workDir)) | Out-Null
        Set-Content (Join-Path $workDir '.gitattributes') -Encoding utf8NoBOM -Value @(
            '# PR のスクリーンショット専用のブランチ（main の ADR-020）。画像は main と同じく Git LFS で管理する'
            '*.png   filter=lfs diff=lfs merge=lfs -text'
            '*.jpg   filter=lfs diff=lfs merge=lfs -text'
            '*.jpeg  filter=lfs diff=lfs merge=lfs -text'
        )
        Set-Content (Join-Path $workDir 'README.md') -Encoding utf8NoBOM -Value @(
            '# screenshots'
            ''
            'PR に載せるスクリーンショットだけを置くブランチ（main の `docs/adr/020-pr-screenshots-branch.md`）。'
            ''
            '- main とは履歴を共有しない（orphan）。main へマージせず、削除もしない'
            '- 置き方は `issue-<番号>/<名前>.png`。画像は Git LFS で管理する'
            '- 追加は main の `tools/screenshots/publish-screenshots.ps1` で行う'
            '- PR 本文からはコミットの SHA を含む URL で参照するので、ファイルを消したり履歴を書き換えたりしない'
        )
        Invoke-Git (@('-C', $workDir, 'add', '.gitattributes', 'README.md')) | Out-Null
    }

    # ---- 画像をコピーしてコミットする
    $issueDir = Join-Path $workDir "issue-$Issue"
    New-Item -ItemType Directory -Force $issueDir | Out-Null
    $relativePaths = foreach ($source in $sources) {
        Copy-Item $source.FullName (Join-Path $issueDir $source.Name) -Force
        "issue-$Issue/$($source.Name)"
    }
    Invoke-Git (@('-C', $workDir, 'add', '--') + $relativePaths) | Out-Null

    # LFS に入ったか（.gitattributes の filter=lfs が効いているか）を確かめる
    foreach ($path in $relativePaths) {
        $attr = (Invoke-Git (@('-C', $workDir, 'check-attr', 'filter', '--', $path)) | Select-Object -First 1)
        if ($attr -notmatch ': filter: lfs$') { throw "$path が LFS の対象になっていません（$attr）" }
    }

    & git -C $workDir diff --cached --quiet
    if ($LASTEXITCODE -eq 0) {
        Write-Warning '前回と同じ画像なので、新しいコミットは作りません'
    } else {
        $message = "docs(screenshots): #$Issue のスクリーンショット"
        if ($CoAuthor) { $message += "`n`nCo-Authored-By: $CoAuthor" }
        Invoke-Git (@('-C', $workDir, 'commit', '-q', '-m', $message)) | Out-Null
        Invoke-Git (@('-C', $workDir, 'push', '-q', $Remote, "HEAD:refs/heads/$Branch")) | Out-Null
    }
    $sha = (Invoke-Git (@('-C', $workDir, 'rev-parse', 'HEAD')) | Select-Object -First 1).Trim()

    # ---- PR 本文に貼る Markdown
    Write-Host "screenshots ブランチ：$sha"
    foreach ($path in $relativePaths) {
        $alt = [System.IO.Path]::GetFileNameWithoutExtension($path)
        "![$alt](https://github.com/$nameWithOwner/raw/$sha/$path)"
    }
} finally {
    if (Test-Path $workDir) { & git worktree remove --force $workDir *> $null }
    & git worktree prune *> $null
    if ($tempBranch) { & git branch -D $tempBranch *> $null }
    Pop-Location
}
