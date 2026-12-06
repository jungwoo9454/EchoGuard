# EchoGuard 빌드 스크립트
#   1) WebRTC AudioProcessing(AEC3) 를 받아 MSVC 로 정적 빌드 (처음 한 번)
#   2) Dear ImGui 를 받음 (처음 한 번)
#   3) build/EchoGuard.exe (GUI) 와 build/EchoGuardCli.exe (콘솔) 생성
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
    Write-Host '[1/3] WebRTC AudioProcessing 빌드 (수 분 걸림)...' -ForegroundColor Cyan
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
    Write-Host '[1/3] WebRTC AudioProcessing 이미 빌드됨' -ForegroundColor DarkGray
}

# ---- 2) Dear ImGui (GUI, MIT) — 고정 버전
$imgui = Join-Path $root 'third_party\imgui'
if (-not (Test-Path (Join-Path $imgui 'imgui.cpp'))) {
    Write-Host '[2/3] Dear ImGui 내려받기 (v1.93.1)...' -ForegroundColor Cyan
    & git clone -q --depth 1 --branch v1.93.1 https://github.com/ocornut/imgui.git $imgui
    if ($LASTEXITCODE -ne 0) { throw 'Dear ImGui 내려받기 실패' }
} else {
    Write-Host '[2/3] Dear ImGui 이미 있음' -ForegroundColor DarkGray
}

# ---- 3) EchoGuard.exe (GUI) + EchoGuardCli.exe (콘솔)
Write-Host '[3/3] EchoGuard 컴파일...' -ForegroundColor Cyan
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
$gui = "src\gui.cpp `"$imgui\imgui.cpp`" `"$imgui\imgui_draw.cpp`" `"$imgui\imgui_tables.cpp`" `"$imgui\imgui_widgets.cpp`" `"$imgui\backends\imgui_impl_win32.cpp`" `"$imgui\backends\imgui_impl_dx11.cpp`""

$steps = @(
    "cl $flags /Fo:`"$obj\\`" /c $core",
    "cl $flags /Fo:`"$obj\\`" /Fe:`"$out\EchoGuardCli.exe`" src\cli.cpp $coreObj /link $hard $libArgs $sysLibs",
    "rc /nologo /fo `"$obj\gui.res`" src\gui.rc",
    "cl $flags /Fo:`"$obj\\`" /Fe:`"$out\EchoGuard.exe`" $gui $coreObj `"$obj\gui.res`" /link /SUBSYSTEM:WINDOWS $hard $libArgs $sysLibs gdi32.lib d3d11.lib dxgi.lib d3dcompiler.lib dwmapi.lib"
)
foreach ($c in $steps) {
    cmd.exe /c "call `"$vcvars`" >nul && $c"
    if ($LASTEXITCODE -ne 0) {
        if ($c -like '*EchoGuard.exe*') { throw "GUI 링크 실패 (exit $LASTEXITCODE) — EchoGuard.exe 가 실행 중이면 트레이에서 종료 후 다시 빌드하세요" }
        throw "컴파일 실패 (exit $LASTEXITCODE)"
    }
}

if (-not (Test-Path (Join-Path $root 'EchoGuard.ini'))) { Copy-Item (Join-Path $root 'EchoGuard.ini.example') (Join-Path $root 'EchoGuard.ini') }
Write-Host "완료: $out\EchoGuard.exe (GUI), $out\EchoGuardCli.exe (콘솔)" -ForegroundColor Green
