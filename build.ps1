# EchoGuard 빌드 스크립트
#   1) WebRTC AudioProcessing(AEC3) 를 받아 MSVC 로 정적 빌드 (처음 한 번)
#   2) Dear ImGui 를 받음 (처음 한 번)
#   3) Pretendard 글꼴을 받음 (처음 한 번, GUI exe 에 내장)
#   4) build/EchoGuard.exe (GUI) 와 build/EchoGuardCli.exe (콘솔) 생성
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
    Write-Host '[1/4] WebRTC AudioProcessing 빌드 (수 분 걸림)...' -ForegroundColor Cyan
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
    Write-Host '[1/4] WebRTC AudioProcessing 이미 빌드됨' -ForegroundColor DarkGray
}

# ---- 2) Dear ImGui (GUI, MIT) — 고정 버전
$imgui = Join-Path $root 'third_party\imgui'
if (-not (Test-Path (Join-Path $imgui 'imgui.cpp'))) {
    Write-Host '[2/4] Dear ImGui 내려받기 (v1.93.1)...' -ForegroundColor Cyan
    & git clone -q --depth 1 --branch v1.93.1 https://github.com/ocornut/imgui.git $imgui
    if ($LASTEXITCODE -ne 0) { throw 'Dear ImGui 내려받기 실패' }
} else {
    Write-Host '[2/4] Dear ImGui 이미 있음' -ForegroundColor DarkGray
}

# ---- 3) Pretendard 글꼴 (SIL OFL 1.1) — 고정 버전, 해시 확인 후 exe 리소스로 내장
$fontDir = Join-Path $root 'third_party\pretendard'
$fontTtf = Join-Path $fontDir 'Pretendard-Regular.ttf'
$fontLic = Join-Path $fontDir 'LICENSE.txt'
$fontSha = '6D0AF5258997AEC7354A6E340FC2325BA321C410CA48B3AF858C8C3D6E92A324'
$fontUrl = 'https://raw.githubusercontent.com/orioncactus/pretendard/v1.3.9'
if (-not (Test-Path $fontTtf) -or (Get-FileHash $fontTtf -Algorithm SHA256).Hash -ne $fontSha) {
    Write-Host '[3/4] Pretendard 글꼴 내려받기 (v1.3.9)...' -ForegroundColor Cyan
    New-Item -ItemType Directory -Force -Path $fontDir | Out-Null
    $tmp = "$fontTtf.download"
    Invoke-WebRequest -UseBasicParsing "$fontUrl/packages/pretendard/dist/public/static/alternative/Pretendard-Regular.ttf" -OutFile $tmp
    if ((Get-FileHash $tmp -Algorithm SHA256).Hash -ne $fontSha) { Remove-Item $tmp; throw 'Pretendard 글꼴 해시가 맞지 않습니다 (내려받은 파일이 손상되었거나 바뀜)' }
    Move-Item -Force $tmp $fontTtf
    Invoke-WebRequest -UseBasicParsing "$fontUrl/LICENSE" -OutFile $fontLic
} else {
    Write-Host '[3/4] Pretendard 글꼴 이미 있음' -ForegroundColor DarkGray
}

# ---- 4) EchoGuard.exe (GUI) + EchoGuardCli.exe (콘솔)
Write-Host '[4/4] EchoGuard 컴파일...' -ForegroundColor Cyan
$out = Join-Path $root 'build'
$obj = Join-Path $out 'obj'
New-Item -ItemType Directory -Force -Path $obj | Out-Null

$libs = @((Join-Path $inst 'lib\libwebrtc-audio-processing-2.a'))
$libs += Get-ChildItem -Path $wapBuild -Recurse -Filter '*.a' |
    Where-Object { $_.Name -ne 'libwebrtc-audio-processing-2.a' } | ForEach-Object { $_.FullName }
$libArgs = ($libs | ForEach-Object { "`"$_`"" }) -join ' '
$sysLibs = 'ole32.lib avrt.lib winmm.lib user32.lib shell32.lib advapi32.lib'

$inc = "/I`"$inst\include\webrtc-audio-processing-2`" /I`"$inst\include`" /I`"$wap\webrtc`" /I`"$wap`" /I`"$imgui`" /I`"$imgui\backends`""
$defs = '/DWEBRTC_WIN /D_WIN32 /DNOMINMAX /D_USE_MATH_DEFINES /D__STDC_FORMAT_MACROS=1 /DUNICODE /D_UNICODE /D_CRT_SECURE_NO_WARNINGS /DWEBRTC_APM_DEBUG_DUMP=0'
$flags = "/nologo /std:c++20 /EHsc /O2 /MT /utf-8 /W3 /wd4244 /wd4267 /wd4251 /guard:cf $defs $inc"
# 보안: 실행 파일이 쓰는 DLL(d3d11, d3dcompiler_47 등)을 exe 폴더가 아닌 System32 에서만 읽음 → 같은 폴더에
#       같은 이름의 DLL 을 두는 바꿔치기(DLL hijacking) 방지. CFG(/guard:cf)·ASLR·DEP 켬
$hard = '/guard:cf /DYNAMICBASE /NXCOMPAT /HIGHENTROPYVA /DEPENDENTLOADFLAG:0x800'

$core = 'src\core.cpp src\audio.cpp src\aec.cpp src\kalman.cpp src\wav.cpp'
$coreObj = ($core -split ' ' | ForEach-Object { "`"$obj\" + [IO.Path]::GetFileNameWithoutExtension($_) + '.obj"' }) -join ' '
$gui = "src\gui.cpp src\update.cpp `"$imgui\imgui.cpp`" `"$imgui\imgui_draw.cpp`" `"$imgui\imgui_tables.cpp`" `"$imgui\imgui_widgets.cpp`" `"$imgui\backends\imgui_impl_win32.cpp`" `"$imgui\backends\imgui_impl_dx11.cpp`""

$steps = @(
    "cl $flags /Fo:`"$obj\\`" /c $core",
    "cl $flags /Fo:`"$obj\\`" /Fe:`"$out\EchoGuardCli.exe`" src\cli.cpp $coreObj /link $hard $libArgs $sysLibs",
    "rc /nologo /i `"$fontDir`" /fo `"$obj\gui.res`" src\gui.rc",
    "cl $flags /Fo:`"$obj\\`" /Fe:`"$out\EchoGuard.exe`" $gui $coreObj `"$obj\gui.res`" /link /SUBSYSTEM:WINDOWS $hard $libArgs $sysLibs gdi32.lib d3d11.lib dxgi.lib d3dcompiler.lib dwmapi.lib winhttp.lib bcrypt.lib"
)
foreach ($c in $steps) {
    cmd.exe /c "call `"$vcvars`" >nul && $c"
    if ($LASTEXITCODE -ne 0) {
        if ($c -like '*EchoGuard.exe*') { throw "GUI 링크 실패 (exit $LASTEXITCODE) — EchoGuard.exe 가 실행 중이면 트레이에서 종료 후 다시 빌드하세요" }
        throw "컴파일 실패 (exit $LASTEXITCODE)"
    }
}

# 배포할 때 함께 있어야 하는 라이선스: EchoGuard(MIT) + 포함된 오픈소스 전체(Pretendard OFL 포함)
Copy-Item -Force (Join-Path $root 'LICENSE') (Join-Path $out 'LICENSE.txt')
Copy-Item -Force (Join-Path $root 'THIRD_PARTY_NOTICES.txt') (Join-Path $out 'THIRD_PARTY_NOTICES.txt')
Remove-Item -ErrorAction SilentlyContinue (Join-Path $out 'Pretendard-LICENSE.txt')  # 예전 빌드가 만든 파일 (이제 NOTICES 에 포함)
if (-not (Test-Path (Join-Path $root 'EchoGuard.ini'))) { Copy-Item (Join-Path $root 'EchoGuard.ini.example') (Join-Path $root 'EchoGuard.ini') }
Write-Host "완료: $out\EchoGuard.exe (GUI), $out\EchoGuardCli.exe (콘솔)" -ForegroundColor Green
