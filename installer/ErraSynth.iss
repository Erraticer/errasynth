; ErraSynth installer script (Inno Setup 6)
;
; Build it with:   bash pack-installer.sh          (repo root, not scripts/)
; Or by hand:      ISCC.exe /DReleaseDir=<packed release> /DAppVersion=<ver> installer\ErraSynth.iss
;
; Four decisions are baked in here. They are load-bearing, not style:
;
; 1. Default install is per-user, so a plain double-click never raises a UAC
;    prompt. The mode page still offers "install for all users", which is what
;    a machine-wide DAW setup wants. Every destination below is derived from
;    the chosen mode rather than hardcoded, so both work.
;
; 2. VST3 goes in as a bundle, never as a bare .vst3 file. The plugin finds its
;    factory Modules/ by asking the OS which file it was loaded from, so a bare
;    file dropped in Common Files\VST3 would put Modules\ in a folder shared
;    with every other vendor on the machine. Inside the bundle the same lookup
;    lands in Contents\x86_64-win\Modules\ and stays ours.
;
; 3. VST2 lands in an ErraSynth\ subfolder of whatever folder you pick. VST2
;    has no standard location, and the plugin again needs Modules\ beside the
;    binary, so giving it a folder of its own keeps a host's plug-in directory
;    clean. The page explains this to whoever is installing.
;
; 4. Uninstall deliberately does not touch Documents\ErraSynth (presets,
;    wavetables, modules, AI skills) or %APPDATA%\ErraSynth (settings, logs).
;    There is no [UninstallDelete] section: the uninstaller removes only what
;    it copied. Those two folders are the user's, and losing a preset library
;    to an uninstall is not a thing this installer is allowed to do.
;
; 5. The wizard shows a short LICENCE-NOTICE.txt, not the 35 KB GPLv3 text, and
;    has no Information page. Both of those were compliance artifacts being
;    used as UI: the licence page made a tester scroll a wall of legal text, and
;    the info page displayed SOURCE.md, whose "how to get it" paragraph reads as
;    an accusation aimed at whoever handed them the installer. The requirements
;    themselves are unchanged - GPLv3 section 6 is satisfied by SOURCE.md and
;    licences\ being *installed* into {app}, which they still are (see [Files]).
;    The wizard only has to say which licences apply and where they are.
;
; 6. README.txt that lands in the install folder is README-installed.txt, a
;    file written for someone who already ran this installer. The release's own
;    README.txt is a by-hand copying guide for the green package; installing it
;    told the user to copy files that were already in place, to the all-users
;    path even when they had installed per-user.
;
; 7. Re-running a newer installer upgrades the existing install instead of
;    adding a second one. That is what the stable AppId above buys, and it is
;    the whole reason the file has a [Code] section at all: Inno remembers
;    {app}, the task selection and the program group on its own, but it knows
;    nothing about the VST2 folder, which this script asks for in a page of its
;    own. So that one answer is saved and read back by hand (see
;    RegisterPreviousData / InitializeWizard). Without it every upgrade would
;    reset the VST2 page to the built-in default - and since VST2 has no
;    standard location, that default is a guess, so the update would land
;    somewhere the host does not scan and the new build would look like it never
;    arrived.

#ifndef ReleaseDir
  #error ReleaseDir is not defined - pass /DReleaseDir=<path to a packed release folder>
#endif
#ifndef AppVersion
  #define AppVersion "0.0.0"
#endif
#ifndef AppHash
  #define AppHash "unknown"
#endif
#ifndef AppFooter
  #define AppFooter ""
#endif

#define AppName "ErraSynth"
#define AppPublisher "ErraSynth"
#define AppExeName "ErraSynth.exe"

[Setup]
; Stable AppId: the same GUID across versions is what lets a newer installer
; replace an older install instead of sitting beside it in Add/Remove Programs.
AppId={{8E3A2C41-5B7D-4F2A-9C63-1D4E7B20A5F8}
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
PrivilegesRequired=lowest
PrivilegesRequiredOverridesAllowed=dialog
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
WizardStyle=modern
Compression=lzma2/max
SolidCompression=yes
OutputDir=..\releases
OutputBaseFilename={#AppName}_Setup_v{#AppVersion}
UninstallDisplayName={#AppName} {#AppVersion}
UninstallDisplayIcon={app}\{#AppExeName}
; A notice, not the licence itself: the full texts are installed into
; {app}\licences and this page says so. Relative paths here resolve against
; this script's own folder (Inno's default SourceDir).
LicenseFile=LICENCE-NOTICE.txt
; No InfoBeforeFile. It used to show SOURCE.md, which is a compliance record
; written for whoever redistributes the build, not for whoever installs it.

[Languages]
Name: "english"; MessagesFile: "compiler:Default.isl"

[Tasks]
Name: "desktopicon"; Description: "Create a desktop shortcut for the standalone app"; GroupDescription: "Shortcuts:"

[Files]
; The standalone app, with its factory modules in the Modules\ folder it looks
; for beside itself.
Source: "{#ReleaseDir}\Standalone\*"; DestDir: "{app}"; \
    Flags: ignoreversion recursesubdirs createallsubdirs

; The VST3 bundle. DestDir names the bundle folder itself, so Contents\ and
; everything under it arrives intact.
Source: "{#ReleaseDir}\VST3\ErraSynth.vst3\*"; DestDir: "{code:Vst3Dir}\ErraSynth.vst3"; \
    Flags: ignoreversion recursesubdirs createallsubdirs

; The VST2 build, into its own subfolder so the modules stay with it.
Source: "{#ReleaseDir}\VST\ErraSynth.dll"; DestDir: "{code:Vst2BaseDir}\ErraSynth"; \
    Flags: ignoreversion; Check: WantVst2
Source: "{#ReleaseDir}\VST\Modules\*"; DestDir: "{code:Vst2BaseDir}\ErraSynth\Modules"; \
    Flags: ignoreversion recursesubdirs createallsubdirs; Check: WantVst2

; GPLv3 section 6 says the licence and the corresponding-source pointer travel
; with the binary. They are small; they go next to it. Note this is the release's
; SOURCE.md - installed, but deliberately not shown as a wizard page (decision 5).
Source: "{#ReleaseDir}\licences\*"; DestDir: "{app}\licences"; Flags: ignoreversion
Source: "{#ReleaseDir}\SOURCE.md"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#ReleaseDir}\VERSION.txt"; DestDir: "{app}"; Flags: ignoreversion

; Not the release's README.txt: that one is the green package's by-hand copying
; guide. This is the counterpart for someone who already ran the installer.
Source: "README-installed.txt"; DestDir: "{app}"; DestName: "README.txt"; \
    Flags: ignoreversion

[Icons]
Name: "{group}\{#AppName}"; Filename: "{app}\{#AppExeName}"
Name: "{group}\Uninstall {#AppName}"; Filename: "{uninstallexe}"
Name: "{code:DesktopBase}\{#AppName}"; Filename: "{app}\{#AppExeName}"; Tasks: desktopicon

[Run]
Filename: "{app}\{#AppExeName}"; Description: "Launch {#AppName}"; \
    Flags: nowait postinstall skipifsilent

[Code]
var
  Vst2Page: TInputDirWizardPage;

// Every destination is decided here rather than with the auto-style path
// constants (autopf and friends), whose availability I could not confirm on
// this Inno build. These use only constants that are certainly present, plus
// IsAdminInstallMode, which is a built-in function.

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

function DefaultVst2Dir: String;
begin
  // Either location is writable in the corresponding mode. A guessed path
  // that fails to write is worse than an honest default the page explains.
  if IsAdminInstallMode then
    Result := CommonBase + '\VST2'
  else
    Result := ExpandConstant('{localappdata}\Programs\Common\VST2');
end;

procedure InitializeWizard;
begin
  Vst2Page := CreateInputDirPage(wpSelectDir,
    'VST2 plug-in folder',
    'Where should the VST2 version be installed?',
    'VST2 has no standard install location, so only you know which folder your DAW ' +
    'scans for VST2 plug-ins. The plug-in is placed in an ErraSynth\ subfolder of ' +
    'whatever you pick here, together with the modules it needs.' + #13#10 + #13#10 +
    'Leave this blank to skip the VST2 version. VST3 and the standalone app are ' +
    'installed either way.',
    False, '');
  Vst2Page.Add('VST2 folder:');
  // The previous answer wins over the built-in default (decision 7). The
  // default is a guess - VST2 has no standard location - so re-guessing it on
  // every upgrade would move the plug-in out of the folder the host scans and
  // the update would look like it never happened. GetPreviousData falls back to
  // the default when there is no earlier install, and an empty string is a real
  // remembered value: it means the last run chose to skip VST2, so this one
  // starts that way too.
  Vst2Page.Values[0] := GetPreviousData('Vst2Dir', DefaultVst2Dir());
end;

procedure RegisterPreviousData(PreviousDataKey: Integer);
begin
  // Called once the user has committed, before anything is written. This is the
  // handover to the next version's InitializeWizard, and for the VST2 folder it
  // is the only record that survives an upgrade.
  SetPreviousData(PreviousDataKey, 'Vst2Dir', Vst2Page.Values[0]);
end;

procedure CurStepChanged(CurStep: TSetupStep);
begin
  if (CurStep = ssPostInstall) and (not WizardSilent) then
    MsgBox('ErraSynth is installed.' + #13#10 + #13#10 +
           'Restart your DAW and rescan plug-ins so it picks up the new one. ' +
           'Your content folders are created the first time the plug-in loads - ' +
           'there is nothing else to do here.',
           mbInformation, MB_OK);
end;

procedure CurUninstallStepChanged(CurUninstallStep: TUninstallStep);
begin
  if CurUninstallStep = usPostUninstall then
    if not UninstallSilent then
      MsgBox('ErraSynth has been removed.' + #13#10 + #13#10 +
             'Your own material was left where it was, on purpose:' + #13#10 +
             '   Documents\ErraSynth     presets, wavetables, modules, AI skills' + #13#10 +
             '   %APPDATA%\ErraSynth     settings and logs' + #13#10 + #13#10 +
             'Delete those two folders yourself if you really want them gone.',
             mbInformation, MB_OK);
end;
