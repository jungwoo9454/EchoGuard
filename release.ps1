# 새 버전 배포: 설치 파일을 만들어 GitHub 릴리스에 올림 → 설치된 EchoGuard 들이 새 버전 알림을 받음
#   1) src\version.h 의 ECHOGUARD_VERSION 을 올리고 커밋
#   2) pwsh -File release.ps1 -Notes "바뀐 내용"
#  필요: gh (GitHub CLI, 로그인), Inno Setup 6, build.ps1 에 필요한 도구
param([string]$Notes = '')
$ErrorActionPreference = 'Stop'
$root = $PSScriptRoot
Set-Location $root

$ver = (Select-String -Path (Join-Path $root 'src\version.h') -Pattern 'ECHOGUARD_VERSION "([^"]+)"').Matches[0].Groups[1].Value
$tag = "v$ver"
$asset = "EchoGuard_Setup_$ver.exe"

if (git status --porcelain) { throw '커밋하지 않은 변경이 있습니다. 먼저 커밋하세요 (릴리스는 커밋된 코드로만 만듦).' }
gh release view $tag *> $null
if ($LASTEXITCODE -eq 0) { throw "$tag 릴리스가 이미 있습니다. src\version.h 의 버전을 올리세요." }

# 1) 설치 파일
& pwsh -NoProfile -File (Join-Path $root 'make_installer.ps1')
if ($LASTEXITCODE -ne 0) { throw '설치 파일 만들기 실패' }
$setup = Join-Path $root "dist\$asset"

# 2) 코드 올리기 + 릴리스 (태그는 지금 커밋에)
git push origin HEAD
if ($LASTEXITCODE -ne 0) { throw 'git push 실패' }
if (-not $Notes) { $Notes = "EchoGuard $ver" }
gh release create $tag $setup --title "EchoGuard $ver" --notes $Notes --target (git rev-parse HEAD)
if ($LASTEXITCODE -ne 0) { throw '릴리스 만들기 실패' }

# 3) 앱은 GitHub 가 계산한 SHA-256(digest)으로 내려받은 파일을 확인함 → 값이 있고 로컬 파일과 같은지 확인
$local = (Get-FileHash $setup -Algorithm SHA256).Hash.ToLower()
$remote = gh api "repos/{owner}/{repo}/releases/tags/$tag" --jq ".assets[] | select(.name==`"$asset`") | .digest"
if ($remote -ne "sha256:$local") { throw "GitHub 의 SHA-256 이 로컬 파일과 다릅니다: '$remote' (로컬 sha256:$local)" }
Write-Host "완료: $tag 릴리스 (SHA-256 확인됨). 설치된 EchoGuard 가 하루 안에 새 버전을 알립니다." -ForegroundColor Green
