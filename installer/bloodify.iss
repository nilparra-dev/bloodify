; Per-user Windows installer for Bloodify.
;
; Installer layout:
;   %LOCALAPPDATA%\Programs\Bloodify\Bloodify.exe
;   %LOCALAPPDATA%\Programs\Bloodify\app.ico
;   %LOCALAPPDATA%\Programs\Bloodify\assets\fonts\*
;   %LOCALAPPDATA%\Programs\Bloodify\assets\logo\logo.png
;   %LOCALAPPDATA%\Programs\Bloodify\LICENSE
;   %LOCALAPPDATA%\Programs\Bloodify\THIRD-PARTY-NOTICES.md
;   %LOCALAPPDATA%\Programs\Bloodify\README.md             (when present)
;   %LOCALAPPDATA%\Programs\Bloodify\unins000.exe          (and unins000.dat)
;
; User data stays in %LOCALAPPDATA%\Bloodify and is never touched by install.
; The uninstaller removes the Soloist program and the cache there, then asks whether
; to also remove settings, update state, the player setup and the Credential Manager tokens.
;
; Compile with installer\build-installer.ps1, which reads packages\music\product.blood
; and passes:
;   /DAppName=<NAME> /DAppVersion=<VERSION> /DAppId=<APP_ID>
;   /DDataDirName=<DATA_DIR_NAME> /DCredentialTarget=<SPOTIFY_CREDENTIAL_TARGET>
;   /DRepositoryUrl=<repository page, taken from RELEASES_URL>
;   /DSignToolName=<name> /S<name>=<command>   (only when signing is configured)
; Output defaults to ..\build\installer\Bloodify-<VERSION>-setup.exe.

#ifndef AppName
  #error Pass /DAppName=<product.NAME>
#endif
#ifndef AppVersion
  #error Pass /DAppVersion=<product.VERSION>
#endif
#ifndef AppId
  #error Pass /DAppId=<product.APP_ID>
#endif
#ifndef DataDirName
  #error Pass /DDataDirName=<product.DATA_DIR_NAME>
#endif
#ifndef CredentialTarget
  #error Pass /DCredentialTarget=<product.SPOTIFY_CREDENTIAL_TARGET>
#endif
#ifndef RepositoryUrl
  #error Pass /DRepositoryUrl=<repository page>
#endif
#ifndef OutputDir
  #define OutputDir "..\build\installer"
#endif

[Setup]
; AppId is product.APP_ID. Keep it stable so upgrades replace the same install.
AppId={#AppId}
AppName={#AppName}
AppVersion={#AppVersion}
AppVerName={#AppName} {#AppVersion}
AppPublisher={#AppName}
AppPublisherURL={#RepositoryUrl}
AppSupportURL={#RepositoryUrl}/issues
AppUpdatesURL={#RepositoryUrl}/releases
AppCopyright=Copyright (c) 2026 Bloodify contributors
VersionInfoVersion={#AppVersion}
PrivilegesRequired=lowest
ArchitecturesAllowed=x64os
ArchitecturesInstallIn64BitMode=x64os
MinVersion=10.0
DefaultDirName={localappdata}\Programs\{#AppName}
DisableDirPage=yes
DisableProgramGroupPage=yes
; The first page says what will happen, so nothing is copied before the user agrees.
DisableReadyPage=no
DisableWelcomePage=yes
WizardStyle=modern
UninstallDisplayName={#AppName}
UninstallDisplayIcon={app}\app.ico
SetupIconFile=..\assets\app.ico
Compression=lzma2/max
SolidCompression=yes
OutputDir={#OutputDir}
OutputBaseFilename={#AppName}-{#AppVersion}-setup
; Running copies are stopped in [Code] instead; Restart Manager would prompt.
CloseApplications=no
RestartApplications=no
#ifdef SignToolName
SignTool={#SignToolName}
SignedUninstaller=yes
#endif

[Messages]
ReadyLabel1={#AppName} is ready to install.
ReadyLabel2a=Click Install to continue.
ReadyLabel2b=Click Install to continue.

[Files]
Source: "..\build\Bloodify.exe"; DestDir: "{app}"; Flags: ignoreversion
Source: "..\assets\app.ico"; DestDir: "{app}"; Flags: ignoreversion
Source: "..\assets\fonts\*"; DestDir: "{app}\assets\fonts"; Flags: ignoreversion recursesubdirs createallsubdirs
Source: "..\assets\logo\logo.png"; DestDir: "{app}\assets\logo"; Flags: ignoreversion
Source: "..\LICENSE"; DestDir: "{app}"; Flags: ignoreversion
Source: "..\THIRD-PARTY-NOTICES.md"; DestDir: "{app}"; Flags: ignoreversion
#if FileExists(AddBackslash(SourcePath) + "..\README.md")
Source: "..\README.md"; DestDir: "{app}"; Flags: ignoreversion
#endif

[Icons]
Name: "{userprograms}\{#AppName}"; Filename: "{app}\Bloodify.exe"; WorkingDir: "{app}"; IconFilename: "{app}\app.ico"; Comment: "{#AppName}"
Name: "{userprograms}\Uninstall {#AppName}"; Filename: "{uninstallexe}"; IconFilename: "{app}\app.ico"

[Run]
Filename: "{app}\Bloodify.exe"; WorkingDir: "{app}"; Description: "Open {#AppName}"; Flags: nowait postinstall skipifsilent

[Code]
const
  RunKey = 'Software\Microsoft\Windows\CurrentVersion\Run';

function AppDataDir(): String;
begin
  Result := ExpandConstant('{localappdata}\{#DataDirName}');
end;

{ Stops any running Bloodify before files are replaced. Closing the app also
  closes its job object, which stops Soloist. }
procedure StopBloodify();
var
  ResultCode: Integer;
begin
  Exec(ExpandConstant('{sys}\taskkill.exe'), '/F /IM Bloodify.exe /T', '', SW_HIDE, ewWaitUntilTerminated, ResultCode);
end;

procedure RemoveStartupEntry();
var
  Value: String;
begin
  if RegQueryStringValue(HKCU, RunKey, '{#AppName}', Value) then
    RegDeleteValue(HKCU, RunKey, '{#AppName}');
end;

{ Removes the Soloist program and cached files. Settings, update state and Soloist's own folder,
  with its key and the approval from the Spotify app, stay for a future install. }
procedure RemoveRuntimeFiles();
var
  Data: String;
begin
  Data := AppDataDir();
  DeleteFile(Data + '\soloist.exe');
  DeleteFile(Data + '\soloist.exe.new');
  DeleteFile(Data + '\soloist.exe.old');
  DeleteFile(Data + '\soloist.zip');
  DeleteFile(Data + '\library.cache');
  DeleteFile(Data + '\rate-gate');
  DeleteFile(Data + '\bloodify.log');
  DelTree(Data + '\soloist-cache', True, True, True);
  DelTree(Data + '\artwork', True, True, True);
end;

{ Silent uninstalls keep settings and tokens unless /REMOVEDATA=1 is passed. }
function ShouldRemoveUserData(): Boolean;
begin
  if UninstallSilent then
    Result := ExpandConstant('{param:REMOVEDATA|0}') = '1'
  else
    Result := MsgBox(
      'Also remove your Bloodify settings, Spotify sign-in and player setup?' + #13#10#13#10 +
      'Choose No to keep them for a future install, so you do not have to set up Bloodify again. ' +
      'Choose Yes to remove everything.',
      mbConfirmation, MB_YESNO or MB_DEFBUTTON2) = idYes;
end;

procedure RemoveSavedCredential();
var
  ResultCode: Integer;
begin
  { cmdkey returns non-zero when the target is already absent; that is not an uninstall failure. }
  Exec(ExpandConstant('{sys}\cmdkey.exe'), '/delete:{#CredentialTarget}', '', SW_HIDE, ewWaitUntilTerminated, ResultCode);
end;

{ What the first page shows. }
function UpdateReadyMemo(Space, NewLine, MemoUserInfoInfo, MemoDirInfo, MemoTypeInfo,
  MemoComponentsInfo, MemoGroupInfo, MemoTasksInfo: String): String;
begin
  Result :=
    'Folder:' + NewLine + Space + ExpandConstant('{app}') + NewLine + NewLine +
    'Only for your Windows user, without administrator rights.' + NewLine +
    'If {#AppName} is open, it will be closed.' + NewLine +
    'To remove it, use Apps in Windows Settings.' + NewLine + NewLine +
    'Source code:' + NewLine + Space + '{#RepositoryUrl}';
end;

function PrepareToInstall(var NeedsRestart: Boolean): String;
begin
  StopBloodify();
  Result := '';
end;

procedure CurUninstallStepChanged(CurUninstallStep: TUninstallStep);
begin
  if CurUninstallStep = usUninstall then
  begin
    StopBloodify();
    RemoveStartupEntry();
    RemoveRuntimeFiles();
    if ShouldRemoveUserData() then
    begin
      { Only the app data folder is removed, never anything else under LocalAppData. }
      DelTree(AppDataDir(), True, True, True);
      RemoveSavedCredential();
    end
    else
      RemoveDir(AppDataDir());
  end;
end;
