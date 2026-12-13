; EchoGuard 설치 파일 (Inno Setup 6) — make_installer.ps1 로 빌드
;  - EchoGuard 를 Program Files 에 설치, 시작 메뉴 바로가기, 제거 기능
;  - VB-CABLE 이 없으면 VB-Audio 공식 패키지(수정 없음)의 설치 프로그램을 그대로 실행 → 재부팅 안내
;  - 설정·테스트 녹음은 %LOCALAPPDATA%\EchoGuard (앱이 자동으로 사용)

#ifndef AppVersion
  #define AppVersion "1.0.0"
#endif
#ifndef VbPack
  #define VbPack SourcePath + "..\third_party\vbcable\VBCABLE_Driver_Pack45"
#endif
#define Root SourcePath + ".."

[Setup]
AppId={{6E1B7C3A-4F2D-4B8E-9A61-3C5D2E7F9B04}
AppName=EchoGuard
AppVersion={#AppVersion}
AppVerName=EchoGuard {#AppVersion}
AppPublisher=EchoGuard contributors
VersionInfoVersion={#AppVersion}
DefaultDirName={autopf}\EchoGuard
DisableProgramGroupPage=yes
OutputDir={#Root}\dist
OutputBaseFilename=EchoGuard_Setup_{#AppVersion}
SetupIconFile={#Root}\src\echoguard.ico
UninstallDisplayIcon={app}\EchoGuard.exe
LicenseFile={#Root}\LICENSE
Compression=lzma2/max
SolidCompression=yes
WizardStyle=modern
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
MinVersion=10.0
; VB-CABLE 드라이버 설치에 관리자 권한 필요. (/CURRENTUSER 는 테스트용: 사용자 폴더에 설치)
PrivilegesRequired=admin
PrivilegesRequiredOverridesAllowed=commandline
; 실행 중인 EchoGuard 는 아래 [Code] 에서 정상 종료시킴
CloseApplications=no
; 앱 화면이 한국어뿐이므로 설치도 항상 한국어 (언어 선택 창 없음)
ShowLanguageDialog=no
LanguageDetectionMethod=none

[Languages]
Name: "korean"; MessagesFile: "compiler:Languages\Korean.isl"
Name: "english"; MessagesFile: "compiler:Default.isl"

[CustomMessages]
korean.TaskVbCable=가상 마이크 VB-CABLE 설치 (필수 · VB-Audio Software 의 도네이션웨어, vb-cable.com)
english.TaskVbCable=Install VB-CABLE virtual audio cable (required · donationware by VB-Audio Software, vb-cable.com)
korean.TaskAutostart=Windows 시작 시 자동 실행 (트레이로)
english.TaskAutostart=Start with Windows (in the tray)
korean.LaunchApp=EchoGuard 실행
english.LaunchApp=Launch EchoGuard
korean.VbInfo=이제 VB-CABLE(VB-Audio Software, www.vb-cable.com) 설치 창이 열립니다.%n%n"Install Driver" 를 누르고, 완료 창이 뜨면 닫아 주세요.%n%nVB-CABLE 은 개인 사용 무료인 도네이션웨어이며, 후원은 vb-cable.com 에서 할 수 있습니다.
english.VbInfo=The VB-CABLE installer (VB-Audio Software, www.vb-cable.com) will open now.%n%nClick "Install Driver", then close the window when it says it is done.%n%nVB-CABLE is donationware, free for personal use; donations at vb-cable.com.
korean.VbFail=VB-CABLE 설치 프로그램을 실행하지 못했습니다 (오류 %1).%nhttps://vb-audio.com/Cable/ 에서 직접 설치해 주세요.
english.VbFail=Could not run the VB-CABLE installer (error %1).%nPlease install it from https://vb-audio.com/Cable/ .
korean.CloseFail=실행 중인 EchoGuard 를 종료하지 못했습니다. 트레이 아이콘에서 종료한 뒤 다시 시도해 주세요.
english.CloseFail=Could not close the running EchoGuard. Quit it from the tray icon and try again.
korean.DelData=설정과 테스트 녹음(AppData\Local\EchoGuard)도 지울까요?%n(VB-CABLE 은 그대로 남습니다. 지우려면 VB-CABLE 설치 프로그램의 Remove Driver 를 쓰세요)
english.DelData=Also delete settings and test recordings (AppData\Local\EchoGuard)?%n(VB-CABLE stays installed; use its installer's Remove Driver to remove it.)

[Tasks]
Name: "vbcable"; Description: "{cm:TaskVbCable}"; Check: not VbCablePresent
Name: "autostart"; Description: "{cm:TaskAutostart}"
Name: "desktopicon"; Description: "{cm:CreateDesktopIcon}"; GroupDescription: "{cm:AdditionalIcons}"; Flags: unchecked

[Files]
Source: "{#Root}\build\EchoGuard.exe"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#Root}\build\EchoGuardCli.exe"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#Root}\build\LICENSE.txt"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#Root}\build\THIRD_PARTY_NOTICES.txt"; DestDir: "{app}"; Flags: ignoreversion
; VB-CABLE 공식 패키지 그대로 (임시 폴더에 풀었다가 설치 후 자동 삭제)
Source: "{#VbPack}\*"; DestDir: "{tmp}\vbcable"; Flags: recursesubdirs; Tasks: vbcable

[Icons]
Name: "{autoprograms}\EchoGuard"; Filename: "{app}\EchoGuard.exe"
Name: "{autodesktop}\EchoGuard"; Filename: "{app}\EchoGuard.exe"; Tasks: desktopicon

[Registry]
; 앱의 '자동 실행' 설정과 같은 값 (앱에서 켜고 끌 수 있음)
Root: HKCU; Subkey: "Software\Microsoft\Windows\CurrentVersion\Run"; ValueType: string; ValueName: "EchoGuard"; ValueData: """{app}\EchoGuard.exe"" --tray"; Tasks: autostart

[Run]
Filename: "{app}\EchoGuard.exe"; Description: "{cm:LaunchApp}"; Flags: nowait postinstall skipifsilent runasoriginaluser; Check: not VbInstalledNow
; 앱 안의 자동 업데이트(/SILENT /relaunch=1 또는 tray)로 설치했을 때: 설치가 끝나면 EchoGuard 를 다시 실행
Filename: "{app}\EchoGuard.exe"; Parameters: "{code:RelaunchArgs}"; Flags: nowait runasoriginaluser; Check: RelaunchAfterUpdate

[Code]
const
  RunKey = 'Software\Microsoft\Windows\CurrentVersion\Run';
  RenderKey = 'SOFTWARE\Microsoft\Windows\CurrentVersion\MMDevices\Audio\Render';
  IfaceNameProp = '{b3f8fa53-0004-438e-9003-51a46e139bfc},6';
  WM_DESTROY = 2;

var
  VbJustInstalled: Boolean;

{ [CustomMessages] 글 가져오기: %n → 줄바꿈, %1 → Arg }
function Msg(const Name, Arg: String): String;
begin
  Result := CustomMessage(Name);
  StringChangeEx(Result, '%n', #13#10, True);
  StringChangeEx(Result, '%1', Arg, True);
end;

{ VB-CABLE 출력 장치("VB-Audio Virtual Cable")가 있으면 True (사용 중/사용 안 함 상태 모두) }
function VbCablePresent: Boolean;
var
  Keys: TArrayOfString;
  I: Integer;
  S: String;
  State: Cardinal;
begin
  Result := False;
  if not RegGetSubkeyNames(HKLM64, RenderKey, Keys) then Exit;
  for I := 0 to GetArrayLength(Keys) - 1 do
    if RegQueryStringValue(HKLM64, RenderKey + '\' + Keys[I] + '\Properties', IfaceNameProp, S) and
       (Pos('VB-Audio Virtual Cable', S) > 0) and
       RegQueryDWordValue(HKLM64, RenderKey + '\' + Keys[I], 'DeviceState', State) and
       ((State = 1) or (State = 2)) then
    begin
      Result := True;
      Exit;
    end;
end;

function InitializeSetup: Boolean;
begin
  if VbCablePresent then Log('VB-CABLE: 이미 설치됨 → 설치 단계 건너뜀')
  else Log('VB-CABLE: 없음 → 설치 항목 표시');
  Result := True;
end;

function VbInstalledNow: Boolean;
begin
  Result := VbJustInstalled;
end;

{ 자동 업데이트: /relaunch=1 → 창으로, /relaunch=tray → 트레이로 다시 실행 (VB-CABLE 을 새로 깔아 재부팅이 필요하면 안 함) }
function RelaunchAfterUpdate: Boolean;
var
  R: String;
begin
  R := ExpandConstant('{param:relaunch|0}');
  Result := ((R = '1') or (R = 'tray')) and not VbJustInstalled;
end;

function RelaunchArgs(Param: String): String;
begin
  if ExpandConstant('{param:relaunch|0}') = 'tray' then Result := '--tray' else Result := '';
end;

{ 실행 중인 EchoGuard 를 정상 종료 (엔진 정지·트레이 아이콘 정리를 앱이 직접 하도록 WM_DESTROY 전송) }
function CloseEchoGuard: Boolean;
var
  H: HWND;
  I: Integer;
begin
  H := FindWindowByClassName('EchoGuardWnd');
  if H <> 0 then
  begin
    PostMessage(H, WM_DESTROY, 0, 0);
    for I := 1 to 50 do
    begin
      if FindWindowByClassName('EchoGuardWnd') = 0 then Break;
      Sleep(100);
    end;
    Sleep(500);  { 창이 사라진 뒤 프로세스가 끝날 시간 }
  end;
  Result := FindWindowByClassName('EchoGuardWnd') = 0;
end;

function PrepareToInstall(var NeedsRestart: Boolean): String;
begin
  Result := '';
  if not CloseEchoGuard then Result := Msg('CloseFail', '');
end;

procedure CurStepChanged(CurStep: TSetupStep);
var
  RC: Integer;
begin
  if (CurStep = ssPostInstall) and WizardIsTaskSelected('vbcable') then
  begin
    SuppressibleMsgBox(Msg('VbInfo', ''), mbInformation, MB_OK, IDOK);
    if Exec(ExpandConstant('{tmp}\vbcable\VBCABLE_Setup_x64.exe'), '', ExpandConstant('{tmp}\vbcable'),
            SW_SHOWNORMAL, ewWaitUntilTerminated, RC) then
      VbJustInstalled := True  { 드라이버 설치를 마치려면 재부팅 필요 }
    else
      SuppressibleMsgBox(Msg('VbFail', IntToStr(RC)), mbError, MB_OK, IDOK);
  end;
end;

function NeedRestart: Boolean;
begin
  Result := VbJustInstalled;
end;

function InitializeUninstall: Boolean;
begin
  CloseEchoGuard;
  Result := True;
end;

procedure CurUninstallStepChanged(CurUninstallStep: TUninstallStep);
var
  V, DataDir: String;
begin
  if CurUninstallStep = usUninstall then
  begin
    { 앱이나 설치 프로그램이 등록한 자동 실행 값이 이 설치본을 가리키면 삭제 }
    if RegQueryStringValue(HKCU, RunKey, 'EchoGuard', V) and
       (Pos(Lowercase(ExpandConstant('{app}')), Lowercase(V)) > 0) then
      RegDeleteValue(HKCU, RunKey, 'EchoGuard');
  end;
  if CurUninstallStep = usPostUninstall then
  begin
    DataDir := ExpandConstant('{localappdata}\EchoGuard');
    if DirExists(DataDir) and
       (SuppressibleMsgBox(Msg('DelData', ''), mbConfirmation, MB_YESNO or MB_DEFBUTTON2, IDNO) = IDYES) then
      DelTree(DataDir, True, True, True);
  end;
end;
