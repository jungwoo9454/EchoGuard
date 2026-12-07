# 배포용 설치 파일 만들기 → dist\EchoGuard_Setup_<버전>.exe
#   1) VB-CABLE 공식 패키지를 받아 SHA-256 확인 후 압축 해제 (수정 없이 그대로 포함 — VB-Audio 배포 조건)
#   2) build.ps1 로 EchoGuard 빌드
#   3) Inno Setup 6 (ISCC) 로 설치 파일 생성   ※ 없으면: winget install JRSoftware.InnoSetup
# 사용: pwsh -File make_installer.ps1
$ErrorActionPreference = 'Stop'
$root = $PSScriptRoot
Set-Location $root

# ---- 1) VB-CABLE (VB-Audio Software, 도네이션웨어) — 고정 버전
$vbDir = Join-Path $root 'third_party\vbcable'
$vbZip = Join-Path $vbDir 'VBCABLE_Driver_Pack45.zip'
$vbSha = 'B950E39F01AF1D04EA623C8F6D8EB9B6EA5C477C637295FABF20631C85116BFB'
$vbUrl = 'https://download.vb-audio.com/Download_CABLE/VBCABLE_Driver_Pack45.zip'
$vbPack = Join-Path $vbDir 'VBCABLE_Driver_Pack45'
if (-not (Test-Path $vbZip) -or (Get-FileHash $vbZip -Algorithm SHA256).Hash -ne $vbSha) {
    Write-Host '[1/3] VB-CABLE 공식 패키지 내려받기...' -ForegroundColor Cyan
    New-Item -ItemType Directory -Force -Path $vbDir | Out-Null
    $tmp = "$vbZip.download"
    Invoke-WebRequest -UseBasicParsing $vbUrl -OutFile $tmp
    if ((Get-FileHash $tmp -Algorithm SHA256).Hash -ne $vbSha) { Remove-Item $tmp; throw 'VB-CABLE 패키지 해시가 맞지 않습니다 (새 버전이 나왔거나 손상됨)' }
    Move-Item -Force $tmp $vbZip
    if (Test-Path $vbPack) { Remove-Item -Recurse -Force $vbPack }
} else {
    Write-Host '[1/3] VB-CABLE 패키지 이미 있음' -ForegroundColor DarkGray
}
# 해시 확인된 zip 에서 매번 새로 풀기 (풀어 둔 폴더가 바뀌어 있어도 설치 파일에 섞이지 않게)
if (Test-Path $vbPack) { Remove-Item -Recurse -Force $vbPack }
Expand-Archive -Path $vbZip -DestinationPath $vbPack
$sig = Get-AuthenticodeSignature (Join-Path $vbPack 'VBCABLE_Setup_x64.exe')
if ($sig.Status -ne 'Valid' -or $sig.SignerCertificate.Subject -notmatch 'CN=BUREL VINCENT') { throw "VB-CABLE 설치 프로그램 서명 확인 실패 ($($sig.Status))" }

# ---- 2) EchoGuard 빌드
Write-Host '[2/3] EchoGuard 빌드...' -ForegroundColor Cyan
& pwsh -NoProfile -File (Join-Path $root 'build.ps1')
if ($LASTEXITCODE -ne 0) { throw 'EchoGuard 빌드 실패' }

# ---- 3) 설치 파일
$ver = (Select-String -Path (Join-Path $root 'src\version.h') -Pattern 'ECHOGUARD_VERSION "([^"]+)"').Matches[0].Groups[1].Value
if ($ver -notmatch '^[0-9]+(\.[0-9]+){1,3}$') { throw "src\version.h 의 버전 형식이 올바르지 않습니다: '$ver'" }
$iscc = @("$env:LOCALAPPDATA\Programs\Inno Setup 6\ISCC.exe", "${env:ProgramFiles(x86)}\Inno Setup 6\ISCC.exe", "$env:ProgramFiles\Inno Setup 6\ISCC.exe") |
    Where-Object { Test-Path $_ } | Select-Object -First 1
if (-not $iscc) { throw 'Inno Setup 6 이 필요합니다: winget install JRSoftware.InnoSetup' }
Write-Host "[3/3] 설치 파일 만들기 (v$ver)..." -ForegroundColor Cyan
& $iscc /Q "/DAppVersion=$ver" "/DVbPack=$vbPack" (Join-Path $root 'installer\EchoGuard.iss')
if ($LASTEXITCODE -ne 0) { throw "설치 파일 만들기 실패 (exit $LASTEXITCODE)" }
Write-Host "완료: $(Join-Path $root "dist\EchoGuard_Setup_$ver.exe")" -ForegroundColor Green
