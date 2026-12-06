# EchoGuard 빌드 스크립트
#   1) WebRTC AudioProcessing(AEC3) 를 받아 MSVC 로 정적 빌드 (처음 한 번)
#   2) src/*.cpp 를 컴파일해 build/EchoGuard.exe 생성
# 사용: pwsh -File build.ps1
$ErrorActionPreference = 'Stop'
$root = $PSScriptRoot
Set-Location $root

$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
$vsPath = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
if (-not $vsPath) { throw 'C++ 도구가 설치된 Visual Studio 를 찾지 못했습니다.' }
$vcvars = Join-Path $vsPath 'VC\Auxiliary\Build\vcvars64.bat'

$wap = Join-Path $root 'third_party\webrtc-audio-processing'
$wapBuild = Join-Path $wap 'build'
$inst = Join-Path $root 'third_party\wap-install'

# ---- 1) WebRTC AudioProcessing
if (-not (Test-Path (Join-Path $inst 'lib\libwebrtc-audio-processing-2.a'))) {
    Write-Host '[1/2] WebRTC AudioProcessing 빌드 (수 분 걸림)...' -ForegroundColor Cyan
    if (-not (Test-Path $wap)) {
        & git clone https://gitlab.freedesktop.org/pulseaudio/webrtc-audio-processing.git $wap
        & git -C $wap checkout -q v2.1
    }
    & python -m pip install --quiet meson
    $setup = "python -m mesonbuild.mesonmain setup `"$wapBuild`" `"$wap`" --backend=ninja --buildtype=release -Ddefault_library=static -Db_vscrt=mt -Dcpp_std=c++20 --prefix=`"$inst`""
    if (Test-Path (Join-Path $wapBuild 'build.ninja')) { $setup = 'echo configured' }
    cmd.exe /c "call `"$vcvars`" >nul && $setup && python -m mesonbuild.mesonmain compile -C `"$wapBuild`" && python -m mesonbuild.mesonmain install -C `"$wapBuild`""
    if ($LASTEXITCODE -ne 0) { throw 'WebRTC AudioProcessing 빌드 실패' }
} else {
    Write-Host '[1/2] WebRTC AudioProcessing 이미 빌드됨' -ForegroundColor DarkGray
}

# ---- 2) EchoGuard.exe
Write-Host '[2/2] EchoGuard.exe 컴파일...' -ForegroundColor Cyan
$out = Join-Path $root 'build'
New-Item -ItemType Directory -Force -Path $out | Out-Null

$libs = @((Join-Path $inst 'lib\libwebrtc-audio-processing-2.a'))
$libs += Get-ChildItem -Path $wapBuild -Recurse -Filter '*.a' |
    Where-Object { $_.Name -ne 'libwebrtc-audio-processing-2.a' } | ForEach-Object { $_.FullName }
$libArgs = ($libs | ForEach-Object { "`"$_`"" }) -join ' '

$inc = "/I`"$inst\include\webrtc-audio-processing-2`" /I`"$inst\include`" /I`"$wap\webrtc`" /I`"$wap`""
$defs = '/DWEBRTC_WIN /D_WIN32 /DNOMINMAX /D_USE_MATH_DEFINES /D__STDC_FORMAT_MACROS=1 /DUNICODE /D_UNICODE /D_CRT_SECURE_NO_WARNINGS /DWEBRTC_APM_DEBUG_DUMP=0'
$src = 'src\main.cpp src\audio.cpp src\aec.cpp src\kalman.cpp src\wav.cpp'
$cl = "cl /nologo /std:c++20 /EHsc /O2 /MT /utf-8 /W3 /wd4244 /wd4267 /wd4251 $defs $inc $src /Fe:`"$out\EchoGuard.exe`" /Fo:`"$out\\`" /link $libArgs ole32.lib avrt.lib winmm.lib user32.lib shell32.lib advapi32.lib"
cmd.exe /c "call `"$vcvars`" >nul && $cl"
if ($LASTEXITCODE -ne 0) { throw "컴파일 실패 (exit $LASTEXITCODE)" }

if (-not (Test-Path (Join-Path $root 'EchoGuard.ini'))) { Copy-Item (Join-Path $root 'EchoGuard.ini.example') (Join-Path $root 'EchoGuard.ini') }
Write-Host "완료: $out\EchoGuard.exe" -ForegroundColor Green

