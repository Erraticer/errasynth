; ErraSynth FX installer script (Inno Setup 6)
;
; Build it with:   bash pack-installer.sh --fx
; Or by hand:      ISCC.exe /DReleaseDir=<packed release> /DAppVersion=<ver> installer\ErraSynthFX.iss
;
; This is the FX product's own wizard. It is NOT a second page of
; ErraSynth.iss, and the difference is load-bearing rather than stylistic:
;
; 1. A different AppId. One AppId means one entry in Add/Remove Programs, which
;    means uninstalling FX removes the synth. _notes/docs/FX_PLUGIN_PLAN.md §2.5 and
;    the P3 acceptance criterion say the opposite in as many words: installing
;    (or removing) FX must leave the synth untouched. Two AppIds is the only
;    way to guarantee that, and the cost is one extra entry in the list.
;
; 2. A different default folder ({autopf}\ErraSynth FX), so nothing lands
;    inside the synth's {app} and the two can be uninstalled independently.
;
; 3. Every [Files] entry names its files. The synth's wizard can recurse into
;    Standalone\ because that folder was once only its own; since the shared
;    payload carries both exes, `Standalone\*` here would install the synth's
;    standalone app inside the FX product. Named files instead.
;
; 4. The installer refuses to start while a host holds the FX binary, exactly as
;    the synth's does - decision 10 in ErraSynth.iss carries the measurement and
;    the reason the probe reads instead of writes. The one difference is the
;    names: everything this product installs carries a space, so the probe spells
;    them the way [Files] does. A probe looking for "ErraSynth.exe" here would
;    find nothing and pass every time, which is how this kind of check dies.
;
; What is deliberately absent:
;
;  * models\ and onnxruntime.dll. TRANSCRIBE is behind `#if !ERRA_FX_ONLY` in
;    ErraSynthEditor.cpp - this product has four pages (FX / MODULES / MATRIX /
;    PRESETS) and no transcription. Shipping 19 MB nothing loads would also
;    make the FX download bigger than the synth's.
;  * An [UninstallDelete] section, same as the synth: the user's Documents\ and
;    %APPDATA%\ trees are theirs.

#ifndef ReleaseDir
  #error ReleaseDir is not defined - pass /DReleaseDir=<path to a packed release folder>
#endif
#ifndef AppVersion
  #define AppVersion "0.0.0"
#endif
#ifndef AppHash
  #define AppHash "unknown"
#endif

#define AppName "ErraSynth FX"
#define AppPublisher "ErraSynth"
#define AppExeName "ErraSynth FX.exe"

[Setup]
; New GUID on purpose. See decision 1 at the top; the synth's AppId is
; 8E3A2C41-5B7D-4F2A-9C63-1D4E7B20A5F8 and must never be reused here.
AppId={{47773CD7-A2BC-48B0-8C13-DAC1EFE2D10E}
AppName={#AppName}
AppVersion={#AppVersion}
AppVerName={#AppName} {#AppVersion}
AppPublisher={#AppPublisher}
VersionInfoVersion={#AppVersion}.0
VersionInfoCompany={#AppPublisher}
VersionInfoDescription={#AppName} setup
VersionInfoProductName={#AppName}
VersionInfoProductVersion={#AppVersion}
DefaultDirName={code:ProgramsBase}\{#AppName}
DefaultGroupName={#AppName}
DisableProgramGroupPage=yes
PrivilegesRequired=admin
PrivilegesRequiredOverridesAllowed=commandline dialog
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
WizardStyle=modern
ShowLanguageDialog=auto
Compression=lzma2/max
SolidCompression=yes
OutputDir=..\releases
; Not {#AppName}_Setup: AppName has a space in it, and a filename with a space is
; a filename somebody will forget to quote in a script. pack-installer.sh
; overrides this with /F anyway; this is what a hand-run ISCC produces.
OutputBaseFilename=ErraSynth_FX_Setup_v{#AppVersion}
UninstallDisplayName={#AppName} {#AppVersion}
UninstallDisplayIcon={app}\{#AppExeName}

; Same Restart Manager trick as the synth's installer, and for the same measured
; reason: Inno's default filter is *.exe,*.dll,*.chm, which covers the standalone
; app and the VST2 dll but not the VST3 binary (Contents\x86_64-win\*.vst3).
; Without the extra extension an update replaces the VST2 copy and leaves the
; VST3 one behind, reporting success.
CloseApplications=yes
CloseApplicationsFilter=*.exe,*.dll,*.chm,*.vst3
RestartApplications=no

; Shared with the synth's wizard: it is the same product family and there is no
; separate FX mark yet. The binaries carry their own icons; this one is the
; wizard, the desktop shortcut and Add/Remove. Give the FX its own .ico here the
; day one is drawn - nothing else needs to change.
SetupIconFile=..\resources\branding\ErraSynth.ico

[Languages]
; English first: Inno falls back to the first entry, and a Chinese wizard on an
; English-only machine is worse than the reverse. Same ordering rule as the
; synth's installer, and the .isl needs its BOM (there is a note about it there).
Name: "english"; MessagesFile: "compiler:Default.isl"; \
    LicenseFile: "LICENCE-NOTICE.txt"
Name: "chinesesimplified"; MessagesFile: "ChineseSimplified.isl"; \
    LicenseFile: "LICENCE-NOTICE.zh-CN.txt"

[Messages]
; ReadyLabel2a/b, for the same measured reasons as the synth's wizard (see
; ErraSynth.iss): Inno disables the welcome page by default, and the key lost
; its plain name in Inno 6.7. This is the last page before Install.
english.ReadyLabel2a=Click Install to continue with the installation, or click Back if you want to review or change any settings.%n%nIf a DAW or host has ErraSynth FX loaded in a project, save that project and close the host first. Setup stops rather than replace a file a running program is holding, and it will name the file when it does.
chinesesimplified.ReadyLabel2a=点击「安装」继续此安装程序。如果您想重新查看或修改任何设置，点击「上一步」。%n%n如果有宿主（DAW）正在工程里加载着 ErraSynth FX，请先保存那个工程并关闭宿主。Setup 不会强行替换被程序占着的文件 —— 遇到这种情况会停下来，并告诉你是哪一个。
english.ReadyLabel2b=Click Install to continue with the installation.%n%nIf a DAW or host has ErraSynth FX loaded in a project, save that project and close the host first. Setup stops rather than replace a file a running program is holding, and it will name the file when it does.
chinesesimplified.ReadyLabel2b=点击「安装」继续此安装程序。%n%n如果有宿主（DAW）正在工程里加载着 ErraSynth FX，请先保存那个工程并关闭宿主。Setup 不会强行替换被程序占着的文件 —— 遇到这种情况会停下来，并告诉你是哪一个。

[CustomMessages]
english.DesktopIconTask=Create a desktop shortcut for the standalone app
chinesesimplified.DesktopIconTask=为独立版程序创建桌面快捷方式

english.ShortcutsGroup=Shortcuts:
chinesesimplified.ShortcutsGroup=快捷方式：

english.LaunchApp=Launch ErraSynth FX
chinesesimplified.LaunchApp=运行 ErraSynth FX

english.Vst2Title=VST2 plug-in folder
chinesesimplified.Vst2Title=VST2 插件目录

english.Vst2Subtitle=Where should the VST2 version be installed?
chinesesimplified.Vst2Subtitle=VST2 版本要安装到哪里？

english.Vst2Body=VST2 has no standard install location, so only you know which folder your DAW scans for VST2 plug-ins. The plug-in is placed in an ErraSynth FX\ subfolder of whatever you pick here, together with the modules it needs.%n%nThe folder below is this machine's best guess: it is taken from your DAW's own plug-in search list when there is one to read. Overtype it if your DAW scans somewhere else.%n%nLeave this blank to skip the VST2 version. VST3 and the standalone app are installed either way.
chinesesimplified.Vst2Body=VST2 没有统一的安装位置，只有你知道自己的宿主从哪个目录扫描 VST2 插件。插件会被装进你在这里所选目录下的 ErraSynth FX\ 子目录，所需的模块一并放进去。%n%n下面这个目录是本机的推测值：如果宿主的插件搜索列表可以读取，就取自那张表。如果你的宿主扫描的是别处，直接覆盖它。%n%n留空表示不安装 VST2 版本。VST3 和独立版程序不受影响，照常安装。

english.Vst2Field=VST2 folder:
chinesesimplified.Vst2Field=VST2 目录：

english.InstalledMsg=ErraSynth FX is installed.%n%nVST2 went to:%n   %1%n%nRestart your DAW and rescan plug-ins so it picks up the new effect. If the host still does not list it, add the folder above to its VST2 search list - VST2 has no standard location, so a host only looks where it is told to look.%n%nErraSynth (the synth) was not touched - this is a separate product with its own uninstaller. Your content folders are shared with the synth and are created the first time either plug-in loads.
chinesesimplified.InstalledMsg=ErraSynth FX 已安装完成。%n%nVST2 装到了：%n   %1%n%n请重启宿主并重新扫描插件，让它发现新的效果器。如果宿主里仍然看不到它，把上面那个目录加进它的 VST2 搜索列表 —— VST2 没有统一位置，宿主只会去你告诉它的地方找。%n%n合成器 ErraSynth 未被改动 —— 这是独立产品，有自己的卸载程序。内容目录与合成器共用，两个插件中任一第一次加载时自动创建。

; Same paragraph as the synth's installer, including the refusal: see the long
; note on FileIsHeld in ErraSynth.iss for why the probe asks for write access.
english.InUseBody=Setup cannot replace ErraSynth FX's files because a program has this one open:%n%n%1%n%nClose that program and click Install again. If it is the ErraSynth FX app itself, closing its window is enough.%n%nSetup will not close it for you: if it is a host with a project open, whatever is unsaved in that project is worth more than this update finishing by itself.
chinesesimplified.InUseBody=Setup 无法替换 ErraSynth FX 的文件，因为有个程序正打开着这个文件：%n%n%1%n%n请关掉那个程序，再点一次「安装」。如果那就是 ErraSynth FX 本身，关掉它的窗口就够了。%n%nSetup 不会替你关掉它：如果那是一个开着工程的宿主，工程里没保存的东西比这次更新跑完更重要。

english.InUseWho=The program holding it: %1 - save your work there first.
chinesesimplified.InUseWho=占用它的程序：%1 —— 请先在那里保存你的工作。

; Not a refusal: a mapped plug-in does not stop Setup replacing its file, so
; continuing is safe and still worth one question - the host keeps running the
; code it loaded at startup and will not report the new version until it
; restarts. Same wording as the synth's wizard, for the same reason.
english.HostLoaded=These programs have ErraSynth FX loaded right now:%n%n%1%n%nSetup can replace the files while they run, so nothing you have open is lost. What they will not do is pick up the new version until each one restarts - until then they keep using the copy they loaded when they started.%n%nYes installs now, and the update takes effect the next time each of them starts. No stops here so you can save and close them first.
chinesesimplified.HostLoaded=这些程序此刻正加载着 ErraSynth FX：%n%n%1%n%nSetup 可以在它们运行着的时候替换文件，你打开着的东西不会丢。但它们要到各自重启之后才会用上新版本 —— 在那之前，它们用的还是自己启动时加载的那一份。%n%n点「是」现在就装，新版本在它们下次启动时生效。点「否」先停在这里，让你去保存并关掉它们。

english.HostLoadedStop=Stopped at your request - nothing has been changed.%n%nSave your work in those programs and close them, then click Install again. The wizard stays open, so nothing you already answered has to be entered twice.
chinesesimplified.HostLoadedStop=按你的选择停下了，硬盘上还没有任何改动。%n%n在那几个程序里保存好你的工作、关掉它们，再点一次「安装」。向导不会关，已经填过的东西不用重填。

english.Vst2Skipped=(skipped - the VST2 folder was left blank)
chinesesimplified.Vst2Skipped=（已跳过 —— VST2 目录留空）

english.RemovedMsg=ErraSynth FX has been removed.%n%nThe synth ErraSynth, if you have it installed, is untouched - separate product, separate uninstaller.%n%nYour own material was left where it was, on purpose:%n   Documents\ErraSynth     presets, wavetables, modules, AI skills%n   %%APPDATA%%\ErraSynth     settings and logs
chinesesimplified.RemovedMsg=ErraSynth FX 已卸载。%n%n如果你装了合成器 ErraSynth，它没有被改动 —— 独立产品、独立卸载程序。%n%n你自己的文件被有意保留在原处：%n   Documents\ErraSynth     预设、波表、模块、AI 技能%n   %%APPDATA%%\ErraSynth     设置与日志

[Tasks]
Name: "desktopicon"; Description: "{cm:DesktopIconTask}"; GroupDescription: "{cm:ShortcutsGroup}"

[Files]
Source: "Skins\*.erratheme"; DestDir: "{app}\Skins"; Flags: ignoreversion
Source: "Skins\*.erratheme"; DestDir: "{userdocs}\ErraSynth\Skins"; Flags: onlyifdoesntexist uninsneveruninstall
; The standalone app. Named, not `Standalone\*`: that folder also holds the
; synth's ErraSynth.exe since the payload is shared.
Source: "{#ReleaseDir}\Standalone\ErraSynth FX.exe"; DestDir: "{app}"; \
    Flags: ignoreversion

; Its factory modules and characters. Same folders as the synth uses, beside
; whichever binary is loaded - MODULES is one of the four FX pages, and the FX
; window can show a character (toggleMascot() has no FX guard).
Source: "{#ReleaseDir}\Standalone\Modules\*"; DestDir: "{app}\Modules"; \
    Flags: ignoreversion recursesubdirs createallsubdirs
Source: "{#ReleaseDir}\Standalone\ModuleKit\*"; DestDir: "{app}\ModuleKit"; \
    Flags: ignoreversion recursesubdirs createallsubdirs
Source: "{#ReleaseDir}\Standalone\mascots\*"; DestDir: "{app}\mascots"; \
    Flags: ignoreversion recursesubdirs createallsubdirs

; The MSVC runtime, taken as "whatever sits beside the build" rather than a
; hand-written list of three names - same reasoning as the synth's installer.
; onnxruntime.dll is excluded: pack-release.sh puts it in the shared Standalone\
; for the synth's TRANSCRIBE page, and this product has no such page, so a glob
; would quietly add 19 MB to every FX install.
Source: "{#ReleaseDir}\Standalone\*.dll"; DestDir: "{app}"; \
    Excludes: "onnxruntime.dll"; Flags: ignoreversion

; The VST3 bundle, whole. It carries its own Contents\ (Modules\, mascots\ and
; the runtime), which is the reason it ships as a bundle at all.
Source: "{#ReleaseDir}\VST3\ErraSynth FX.vst3\*"; \
    DestDir: "{code:Vst3Dir}\ErraSynth FX.vst3"; \
    Flags: ignoreversion recursesubdirs createallsubdirs

; VST2, into a folder of its own so its Modules\ and mascots\ stay with it.
Source: "{#ReleaseDir}\VST\ErraSynth FX.dll"; \
    DestDir: "{code:Vst2BaseDir}\ErraSynth FX"; \
    Flags: ignoreversion; Check: WantVst2
Source: "{#ReleaseDir}\VST\Modules\*"; \
    DestDir: "{code:Vst2BaseDir}\ErraSynth FX\Modules"; \
    Flags: ignoreversion recursesubdirs createallsubdirs; Check: WantVst2
Source: "{#ReleaseDir}\VST\ModuleKit\*"; \
    DestDir: "{code:Vst2BaseDir}\ErraSynth FX\ModuleKit"; \
    Flags: ignoreversion recursesubdirs createallsubdirs; Check: WantVst2
Source: "{#ReleaseDir}\VST\mascots\*"; \
    DestDir: "{code:Vst2BaseDir}\ErraSynth FX\mascots"; \
    Flags: ignoreversion recursesubdirs createallsubdirs; Check: WantVst2

; The runtime for the VST2 build only - the other three entries recurse into
; folders that already carry theirs. Both product dlls are excluded: VST\ now
; holds ErraSynth.dll and ErraSynth FX.dll beside the CRT, and copying either
; one into the VST2 folder would put a plug-in where only its runtime belongs.
; onnxruntime.dll is excluded for the reason given above.
Source: "{#ReleaseDir}\VST\*.dll"; DestDir: "{code:Vst2BaseDir}\ErraSynth FX"; \
    Excludes: "ErraSynth.dll,ErraSynth FX.dll,onnxruntime.dll"; \
    Flags: ignoreversion; Check: WantVst2

; GPLv3 §6: the licence and the corresponding-source pointer travel with the
; binary. Same files as the synth's install - one product family, one licence.
Source: "{#ReleaseDir}\licences\*"; DestDir: "{app}\licences"; Flags: ignoreversion
Source: "{#ReleaseDir}\SOURCE.md"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#ReleaseDir}\VERSION.txt"; DestDir: "{app}"; Flags: ignoreversion

; The installed-copy README, in the wizard's language. Written for someone who
; has already run this installer, like the synth's pair.
Source: "README-installed-fx.txt"; DestDir: "{app}"; DestName: "README.txt"; \
    Flags: ignoreversion; Check: WantEnglishReadme
Source: "README-installed-fx.zh-CN.txt"; DestDir: "{app}"; DestName: "README.txt"; \
    Flags: ignoreversion; Check: WantChineseReadme

[Icons]
Name: "{group}\{#AppName}"; Filename: "{app}\{#AppExeName}"
Name: "{group}\Uninstall {#AppName}"; Filename: "{uninstallexe}"
Name: "{code:DesktopBase}\{#AppName}"; Filename: "{app}\{#AppExeName}"; Tasks: desktopicon

[Run]
Filename: "{app}\{#AppExeName}"; Description: "{cm:LaunchApp}"; \
    Flags: nowait postinstall skipifsilent

[Code]
// Same Win32 constants as the synth's installer; see there for why they are
// spelled out instead of imported.
const
  ERRA_GENERIC_WRITE = $40000000;
  ERRA_OPEN_EXISTING = 3;
  ERRA_INVALID_HANDLE = -1;
  ERRA_SHARING_VIOLATION = 32;
  ERRA_LOCK_VIOLATION = 33;

function CreateFileW(lpFileName: String; dwDesiredAccess, dwShareMode: DWORD;
  lpSecurityAttributes: Integer; dwCreationDisposition, dwFlagsAndAttributes: DWORD;
  hTemplateFile: Integer): THandle;
  external 'CreateFileW@kernel32.dll stdcall';
function CloseHandle(hObject: THandle): Boolean;
  external 'CloseHandle@kernel32.dll stdcall';
function GetLastError: DWORD;
  external 'GetLastError@kernel32.dll stdcall';

var
  Vst2Page: TInputDirWizardPage;
  // Filled at startup, read when Install is pressed - the query cannot run any
  // later than that. See InitializeSetup in ErraSynth.iss for the measurement.
  HostLoaded: String;

// Destinations are derived rather than hardcoded, exactly as in the synth's
// installer: the same script has to work in all-users and per-user mode.
function ProgramsBase(Param: String): String;
begin
  if IsAdminInstallMode then
    Result := ExpandConstant('{commonpf64}')
  else
    Result := ExpandConstant('{localappdata}\Programs');
end;

function CommonBase: String;
begin
  if IsAdminInstallMode then
    Result := ExpandConstant('{commoncf64}')
  else
    Result := ExpandConstant('{localappdata}\Programs\Common');
end;

function Vst3Dir(Param: String): String;
begin
  Result := CommonBase + '\VST3';
end;

function DesktopBase(Param: String): String;
begin
  if IsAdminInstallMode then
    Result := ExpandConstant('{commondesktop}')
  else
    Result := ExpandConstant('{userdesktop}');
end;

function Vst2BaseDir(Param: String): String;
begin
  Result := Trim(Vst2Page.Values[0]);
end;

function WantVst2: Boolean;
begin
  Result := Trim(Vst2Page.Values[0]) <> '';
end;

function FirstExistingDir(const Candidates: array of String): String;
var
  I: Integer;
begin
  Result := '';
  for I := 0 to GetArrayLength(Candidates) - 1 do
    if (Candidates[I] <> '') and DirExists(Candidates[I]) then
    begin
      Result := Candidates[I];
      Exit;
    end;
end;

// The host's own scan list, read-only, as a seed for a page the user can still
// overtype. Same function as the synth's installer - one DAW keeps a list worth
// reading, and guessing without it is how a plug-in lands where nobody looks.
function DawVst2Hint: String;
var
  I: Integer;
  V: String;
begin
  Result := '';
  for I := 0 to 15 do
  begin
    V := '';
    if RegQueryStringValue(HKCU,
         'Software\Image-Line\Shared\Plugin search paths\List\' + IntToStr(I),
         'path', V) then
      if (Pos('VST2', UpperCase(V)) > 0) and (Pos('%', V) = 0) then
      begin
        V := RemoveBackslashUnlessRoot(V);
        if DirExists(V) then
        begin
          Result := V;
          Exit;
        end;
      end;
  end;
end;

function DefaultVst2Dir: String;
var
  S: String;
begin
  S := DawVst2Hint;
  if (S <> '') and
     (IsAdminInstallMode or
      (Pos(UpperCase(ExpandConstant('{localappdata}')), UpperCase(S)) = 1)) then
  begin
    Result := S;
    Exit;
  end;

  if IsAdminInstallMode then
  begin
    Result := FirstExistingDir([
      ExpandConstant('{commoncf64}\VST2'),
      'C:\Program Files\VstPlugins',
      'C:\Program Files\Steinberg\VSTPlugins']);
    if Result = '' then
      Result := ExpandConstant('{commoncf64}\VST2');
  end
  else
    Result := ExpandConstant('{localappdata}\Programs\Common\VST2');
end;

procedure InitializeWizard;
begin
  Vst2Page := CreateInputDirPage(wpSelectDir,
    CustomMessage('Vst2Title'),
    CustomMessage('Vst2Subtitle'),
    CustomMessage('Vst2Body'),
    False, '');
  Vst2Page.Add(CustomMessage('Vst2Field'));
  // 'FxVst2Dir', not 'Vst2Dir': the two wizards keep separate previous-data
  // stores (different AppIds), so this is naming for whoever reads the code
  // next, not a collision fix.
  Vst2Page.Values[0] := GetPreviousData('FxVst2Dir', DefaultVst2Dir());
end;

procedure RegisterPreviousData(PreviousDataKey: Integer);
begin
  SetPreviousData(PreviousDataKey, 'FxVst2Dir', Vst2Page.Values[0]);
end;

// ---------------------------------------------------------------------------
//  Is a file held by a running program?
//
//  Identical to the synth's installer, and kept duplicated rather than shared:
//  the two .iss files are compiled separately and there is no include between
//  them. The measurements behind the two non-obvious choices - write access, not
//  read, and the error code, not the exception - are written out once, in
//  ErraSynth.iss.
// ---------------------------------------------------------------------------
function FileIsHeld(const Path: String): Boolean;
var
  H: THandle;
  Err: DWORD;
begin
  Result := False;
  if not FileExists(Path) then
    Exit;
  H := CreateFileW(Path, ERRA_GENERIC_WRITE, 0, 0, ERRA_OPEN_EXISTING, 0, 0);
  if H <> ERRA_INVALID_HANDLE then
  begin
    CloseHandle(H);
    Exit;
  end;
  Err := GetLastError;
  Result := (Err = ERRA_SHARING_VIOLATION) or (Err = ERRA_LOCK_VIOLATION);
  Log('FileIsHeld ' + Path + ' -> error ' + IntToStr(Err));
end;

// Same tasklist-based lookup as the synth's installer, for the same reason:
// Restart Manager needs output buffers and path-pointer arrays this script
// language cannot express. See ErraSynth.iss for the measured behaviour.
function CsvField(const Line: String; Index: Integer): String;
var
  I, Field, StartPos: Integer;
  InQ: Boolean;
begin
  Result := '';
  Field := 0;
  StartPos := 0;
  InQ := False;
  for I := 1 to Length(Line) do
  begin
    if Line[I] = '"' then
    begin
      InQ := not InQ;
      if InQ then
        StartPos := I + 1
      else
      begin
        if Field = Index then
        begin
          Result := Copy(Line, StartPos, I - StartPos);
          Exit;
        end;
        Inc(Field);
      end;
    end;
  end;
end;

function ScanTasklist(const TasklistArgs, OutFile: String): String;
var
  Code: Integer;
  RawA: AnsiString;
  Raw, Line, Acc, Name, Pid: String;
  P, Count: Integer;
begin
  Result := '';
  DeleteFile(OutFile);
  Exec(ExpandConstant('{cmd}'),
       '/c tasklist ' + TasklistArgs + ' /fo csv /nh > "' + OutFile + '" 2>nul',
       '', SW_HIDE, ewWaitUntilTerminated, Code);
  RawA := '';
  if not LoadStringFromFile(OutFile, RawA) then
    Exit;
  Raw := RawA;
  Acc := '';
  Count := 0;
  P := Pos(#10, Raw);
  while (P > 0) and (Count < 3) do
  begin
    Line := Trim(Copy(Raw, 1, P - 1));
    Raw := Copy(Raw, P + 1, Length(Raw));
    Name := CsvField(Line, 0);
    Pid := CsvField(Line, 1);
    if (Name <> '') and (Pid <> '') then
    begin
      if Acc <> '' then
        Acc := Acc + ', ';
      Acc := Acc + Name + ' (PID ' + Pid + ')';
      Inc(Count);
    end;
    P := Pos(#10, Raw);
  end;
  Result := Acc;
end;

function WhoHolds(const Path: String): String;
var
  Base, OutFile: String;
begin
  Result := '';
  Base := ExtractFileName(Path);
  if Base = '' then
    Exit;
  OutFile := ExpandConstant('{tmp}\errasynth-fx-inuse.csv');
  Result := ScanTasklist('/m "' + Base + '"', OutFile);
  if (Result = '') and (LowerCase(ExtractFileExt(Base)) = '.exe') then
    Result := ScanTasklist('/fi "imagename eq ' + Base + '"', OutFile);
  Log('WhoHolds ' + Base + ' -> [' + Result + ']');
end;

// ---------------------------------------------------------------------------
//  Which running programs have the plug-in loaded.
//
//  The case FileIsHeld cannot see: a mapped image can be replaced, so a host
//  running this plug-in keeps executing the old build until it restarts, and
//  the new version is not in effect there yet. Not a reason to refuse - a
//  reason to say so once.
//
//  Module names spelled as the payload spells them, space included; a probe
//  looking for "ErraSynth.dll" here would quietly find nothing.
// ---------------------------------------------------------------------------
function LoadedByHost: String;
var
  OutFile: String;
begin
  // GetTempDir, not {tmp}: see the note in ErraSynth.iss.
  OutFile := GetTempDir + 'errasynth-fx-loaded.csv';
  Result := ScanTasklist('/m "ErraSynth FX.vst3"', OutFile);
  if Result = '' then
    Result := ScanTasklist('/m "ErraSynth FX.dll"', OutFile);
  Log('LoadedByHost -> [' + Result + ']');
end;

// Startup, because that is the last moment this process can start a child at
// all - measured, and written up once in the synth's InitializeSetup.
function InitializeSetup: Boolean;
begin
  Result := True;
  HostLoaded := LoadedByHost();
end;

// The FX payload's own names carry a space, and they are spelled exactly as the
// [Files] entries spell them - a probe that looks for "ErraSynth.exe" here
// would find nothing and pass every time, which is the failure mode this kind
// of check dies of.
function HeldPluginFile: String;
var
  Candidates: array of String;
  I: Integer;
begin
  Result := '';
  SetArrayLength(Candidates, 3);
  Candidates[0] := ExpandConstant('{app}\ErraSynth FX.exe');
  Candidates[1] := Vst3Dir('') + '\ErraSynth FX.vst3\Contents\x86_64-win\ErraSynth FX.vst3';
  Candidates[2] := Vst2BaseDir('') + '\ErraSynth FX\ErraSynth FX.dll';
  for I := 0 to GetArrayLength(Candidates) - 1 do
    if (Candidates[I] <> '') and FileIsHeld(Candidates[I]) then
    begin
      Result := Candidates[I];
      Exit;
    end;
end;

// Before Restart Manager's pass, so its "close the applications for you" offer
// is never reached while a project might be open. A string stops the install
// and leaves the wizard up, so this is a retry, not a restart of Setup.
function PrepareToInstall(var NeedsRestart: Boolean): String;
var
  Held, Who, Loaded: String;
begin
  NeedsRestart := False;
  Result := '';
  Held := HeldPluginFile();
  Log('PrepareToInstall: held=[' + Held + ']');
  if Held <> '' then
  begin
    Result := FmtMessage(CustomMessage('InUseBody'), [Held]);
    Who := WhoHolds(Held);
    if Who <> '' then
      Result := Result + #13#10#13#10 + FmtMessage(CustomMessage('InUseWho'), [Who]);
    Exit;
  end;
  // Nothing holds a file, but a host may still be running the copy it mapped.
  // A question, not a refusal; default Yes is what silent mode gets.
  Loaded := HostLoaded;
  if Loaded = '' then
    Exit;
  if SuppressibleMsgBox(FmtMessage(CustomMessage('HostLoaded'), [Loaded]),
                        mbConfirmation, MB_YESNO, IDYES) <> IDYES then
    Result := CustomMessage('HostLoadedStop');
end;

procedure CurStepChanged(CurStep: TSetupStep);
var
  Vst2Line: String;
begin
  if (CurStep = ssPostInstall) and (not WizardSilent) then
  begin
    if WantVst2 then
      Vst2Line := Vst2BaseDir('') + '\ErraSynth FX'
    else
      Vst2Line := CustomMessage('Vst2Skipped');
    MsgBox(FmtMessage(CustomMessage('InstalledMsg'), [Vst2Line]),
           mbInformation, MB_OK);
  end;
end;

procedure CurUninstallStepChanged(CurUninstallStep: TUninstallStep);
begin
  if CurUninstallStep = usPostUninstall then
    if not UninstallSilent then
      MsgBox(CustomMessage('RemovedMsg'), mbInformation, MB_OK);
end;

function WantChineseReadme: Boolean;
begin
  Result := ActiveLanguage = 'chinesesimplified';
end;

function WantEnglishReadme: Boolean;
begin
  Result := not WantChineseReadme;
end;
