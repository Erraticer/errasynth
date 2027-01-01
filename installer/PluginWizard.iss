// Common to synth and FX. Each product keeps its existing AppId and VST2 key.
var
  HostLoaded: String;
#ifdef HasBridge
  SkillDefaultShown: Boolean;
#endif
#ifdef NoVst2
  LegacyBase: String;
#else
  Vst2Page: TInputDirWizardPage;
  Vst2HintSource: String;
#endif

function ProgramsBase(Param: String): String;
begin
  if IsAdminInstallMode then
    Result := ExpandConstant('{commonpf64}')
  else
    Result := ExpandConstant('{localappdata}\Programs');
end;

function Vst3Dir(Param: String): String;
begin
  if IsAdminInstallMode then
    Result := ExpandConstant('{commoncf64}\VST3')
  else
    Result := ExpandConstant('{localappdata}\Programs\Common\VST3');
end;

function DesktopBase(Param: String): String;
begin
  Result := ExpandConstant('{autodesktop}');
end;

#ifdef NoVst2
// Only a confirmed Browse selection is a parent-or-product choice. Never
// rewrite an inherited install location, a typed path, or a /DIR argument.
procedure BrowseAppFolder(Sender: TObject);
var
  Folder, Previous: String;
begin
  Folder := WizardForm.DirEdit.Text;
  if not BrowseForFolder(CustomMessage('BrowseProduct'), Folder, False) then Exit;
  Folder := RemoveBackslashUnlessRoot(Folder);
  if Folder = '' then Exit;
  Previous := '';
  RegQueryStringValue(HKA, 'Software\Microsoft\Windows\CurrentVersion\Uninstall\' +
    ExpandConstant('{#SetupSetting("AppId")}') + '_is1', 'Inno Setup: App Path', Previous);
  if (CompareText(ExtractFileName(Folder), '{#AppName}') <> 0) and
     (CompareText(Folder, RemoveBackslashUnlessRoot(Previous)) <> 0) then
    Folder := AddBackslash(Folder) + '{#AppName}';
  WizardForm.DirEdit.Text := Folder;
end;

<event('InitializeWizard')>
procedure InstallBrowseHandler;
begin
  if not WizardSilent then WizardForm.DirBrowseButton.OnClick := @BrowseAppFolder;
end;
#endif

#ifndef NoVst2
function Vst2BaseDir(Param: String): String;
begin
  Result := Trim(Vst2Page.Values[0]);
end;

function WantVst2: Boolean;
begin
  Result := WizardIsComponentSelected('vst2');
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

// The host's own scan list is the only authority on "where will this be found",
// and the one DAW that keeps that list somewhere readable is FL Studio. Read
// only - this script never writes another vendor's keys - and only a seed for a
// page the user can still overtype. %FLPath% and friends are skipped rather than
// expanded: they are the host's own vocabulary, not ours.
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
  // A location the user cannot write is worse as a default than an honest guess
  // the page explains, and per-user mode cannot write into Program Files - so
  // there the hint is only taken when it already lives under the user's tree.
  S := DawVst2Hint;
  if (S <> '') and
     (IsAdminInstallMode or
      (Pos(UpperCase(ExpandConstant('{localappdata}')), UpperCase(S)) = 1)) then
  begin
    Vst2HintSource := 'FL Studio';
    Result := S;
    Exit;
  end;

  if IsAdminInstallMode then
  begin
    // Measured, not assumed: on the machine this was checked against,
    // {commoncf64}\VST2 does not exist while C:\Program Files\VstPlugins does,
    // and both are in FL Studio's search list. Existence is what decides.
    Result := FirstExistingDir([
      ExpandConstant('{commoncf64}\VST2'),
      ExpandConstant('{commonpf64}\VstPlugins'),
      ExpandConstant('{commonpf64}\Steinberg\VSTPlugins')]);
    if Result = '' then
      Result := ExpandConstant('{commoncf64}\VST2');
  end
  else
    Result := ExpandConstant('{localappdata}\Programs\Common\VST2');
end;
#endif

function ExistingInstall: Boolean;
begin
  Result := RegKeyExists(HKA, 'Software\Microsoft\Windows\CurrentVersion\Uninstall\' +
    ExpandConstant('{#SetupSetting("AppId")}') + '_is1');
end;

#ifndef NoVst2
procedure InitializeWizard;
var
  Previous, Folder: String;
begin
  // Inno omits empty previous-data values. An installed pre-components
  // version without a saved path therefore means VST2 was skipped.
  Previous := GetPreviousData('{#Vst2Key}', '?');
  if (Previous <> '?') and (Previous <> '') then
  begin
    Folder := Previous;
    Vst2HintSource := CustomMessage('PriorPath');
  end
  else
  begin
    Vst2HintSource := CustomMessage('StandardPath');
    Folder := DefaultVst2Dir();
    if ExistingInstall and (ExpandConstant('{param:COMPONENTS|?}') = '?') and
       (ExpandConstant('{param:TYPE|?}') = '?') then
      WizardSelectComponents('!vst2');
  end;
  Vst2Page := CreateInputDirPage(wpSelectComponents, CustomMessage('Vst2Title'),
    CustomMessage('Vst2Subtitle'), FmtMessage(CustomMessage('Vst2Body'), [Vst2HintSource]), False, '');
  Vst2Page.Add(CustomMessage('Vst2Field'));
  Vst2Page.Values[0] := Folder;
end;

function ShouldSkipPage(PageID: Integer): Boolean;
begin
  Result := (PageID = Vst2Page.ID) and not WantVst2;
end;
#endif

function Vst3Binary(const Folder: String): String;
begin
  Result := AddBackslash(Folder) + '{#AppName}.vst3\Contents\x86_64-win\{#AppName}.vst3';
end;

#ifdef NoVst2
procedure InitializeWizard;
begin
  // Carry the saved value verbatim. Do not probe DAW settings or invent a path.
  LegacyBase := GetPreviousData('{#Vst2Key}', '');
end;

// A remembered VST2 scan base is not a list of files. Check only the
// selected destinations; do not redirect {app}, including an explicit /DIR.
function TargetAttributes(Path: String): Integer;
  external 'GetFileAttributesW@kernel32.dll stdcall';

function CheckTarget(const Path, Conflict: String; ExpectDirectory: Boolean): String;
var
  Attr, Err: Integer;
begin
  Result := '';
  Attr := TargetAttributes(Path);
  if Attr = -1 then
  begin
    Err := DLLGetLastError;
    // ERROR_FILE_NOT_FOUND or ERROR_PATH_NOT_FOUND
    if (Err <> 2) and (Err <> 3) then
      Result := FmtMessage(CustomMessage('CannotVerify'), [Path]);
  end
  else if (Attr and $400) <> 0 then
    Result := FmtMessage(CustomMessage('CannotVerify'), [Path])
  else if ((Attr and $10) <> 0) <> ExpectDirectory then
    Result := FmtMessage(CustomMessage(Conflict), [Path]);
end;

// Only a runtime installed alongside a legacy DLL shares its support files.
// Neither a separate child folder nor the VST3 bundle root is that runtime.
function RuntimeConflict(const Folder: String): String;
begin
  Result := CheckTarget(AddBackslash(Folder) + 'ErraSynth.dll', 'SharedRuntime', True);
  if Result = '' then
    Result := CheckTarget(AddBackslash(Folder) + 'ErraSynth FX.dll', 'SharedRuntime', True);
end;

// VST3-only installations can own an app directory without an EXE.
// Compare both uninstall locations without opening paths supplied by another
// registry scope. The existing product in this scope remains upgradeable.
function LongDirName(Path: String; Buffer: String; Count: DWORD): DWORD;
  external 'GetLongPathNameW@kernel32.dll stdcall';

function SameAppDir(const Path, Dir: String): Boolean;
var
  LongDir: String;
  N: Integer;
begin
  Result := CompareText(Path, Dir) = 0;
  if Result or not DirExists(Dir) then Exit;
  Result := CompareText(Path, GetShortName(Dir)) = 0;
  if Result then Exit;
  SetLength(LongDir, 32768);
  N := LongDirName(Dir, LongDir, Length(LongDir));
  if (N > 0) and (N < Length(LongDir)) then
    Result := CompareText(Path, Copy(LongDir, 1, N)) = 0;
end;

function OwnsAppDir(Hive: Integer; const Id, Dir: String): Boolean;
var
  Key, Value, Path: String;
  I: Integer;
begin
  Result := False;
  Key := 'Software\Microsoft\Windows\CurrentVersion\Uninstall\' + Id + '_is1';
  for I := 0 to 1 do
  begin
    if I = 0 then Value := 'Inno Setup: App Path' else Value := 'InstallLocation';
    if RegQueryStringValue(Hive, Key, Value, Path) then
    begin
      Path := RemoveQuotes(Trim(Path));
      if ExtractFileDrive(Path) <> '' then
      begin
        Path := RemoveBackslashUnlessRoot(ExpandFileName(Path));
        if SameAppDir(Path, Dir) then
        begin
          Result := True;
          Exit;
        end;
      end;
    end;
  end;
end;

function RegisteredConflict(const Dir: String): String;
var
  SelfId, PeerId: String;
  OtherHive: Integer;
begin
  Result := '';
  SelfId := ExpandConstant('{#SetupSetting("AppId")}');
#ifdef HasBridge
  PeerId := '{47773CD7-A2BC-48B0-8C13-DAC1EFE2D10E}';
#else
  PeerId := '{8E3A2C41-5B7D-4F2A-9C63-1D4E7B20A5F8}';
#endif
  if IsAdminInstallMode then OtherHive := HKCU else OtherHive := HKLM;
  if OwnsAppDir(HKCU, PeerId, Dir) or OwnsAppDir(HKLM, PeerId, Dir) then
    Result := FmtMessage(CustomMessage('OtherProduct'), [Dir])
  else if OwnsAppDir(OtherHive, SelfId, Dir) then
    Result := FmtMessage(CustomMessage('OtherScope'), [Dir]);
end;

function DestinationConflict(const AppDir: String): String;
var
  Bundle, Binary, Dir: String;
begin
  Dir := RemoveBackslashUnlessRoot(ExpandFileName(AppDir));
  Bundle := AddBackslash(Vst3Dir('')) + '{#AppName}.vst3';
  Binary := Vst3Binary(Vst3Dir(''));
  Result := CheckTarget(Dir, 'WrongTarget', True);
  if Result <> '' then Exit;
  Result := RegisteredConflict(Dir);
  if Result <> '' then Exit;
  if (Pos(Uppercase(AddBackslash(Vst3Dir('')) + 'ERRASYNTH.VST3\'), Uppercase(AddBackslash(Dir))) = 1) or
     (Pos(Uppercase(AddBackslash(Vst3Dir('')) + 'ERRASYNTH FX.VST3\'), Uppercase(AddBackslash(Dir))) = 1) then
  begin
    Result := FmtMessage(CustomMessage('WrongTarget'), [Dir]);
    Exit;
  end;
#ifdef HasBridge
  Result := CheckTarget(AddBackslash(Dir) + 'ErraSynth FX.exe', 'OtherProduct', True);
#else
  Result := CheckTarget(AddBackslash(Dir) + 'ErraSynth.exe', 'OtherProduct', True);
#endif
  if Result <> '' then Exit;
  if WizardIsComponentSelected('standalone') then
  begin
    Result := RuntimeConflict(Dir);
    if Result = '' then
      Result := CheckTarget(AddBackslash(Dir) + '{#AppExeName}', 'WrongTarget', False);
    if Result <> '' then
    begin
      Result := CustomMessage('Standalone') + #13#10 + Result;
      Exit;
    end;
  end;
  if WizardIsComponentSelected('vst3') then
  begin
    Result := CheckTarget(Bundle, 'WrongTarget', True);
    if Result = '' then
      Result := CheckTarget(AddBackslash(Bundle) + 'Contents', 'WrongTarget', True);
    if Result = '' then
      Result := CheckTarget(ExtractFileDir(Binary), 'WrongTarget', True);
    if Result = '' then
      Result := RuntimeConflict(ExtractFileDir(Binary));
    if Result = '' then
      Result := CheckTarget(Binary, 'WrongTarget', False);
    if Result <> '' then Result := 'VST3' + #13#10 + Result;
  end;
end;
#endif

function HasFormat: Boolean;
begin
  Result := WizardIsComponentSelected('standalone') or
            WizardIsComponentSelected('vst3');
#ifndef NoVst2
  Result := Result or WantVst2;
#endif
end;

function NextButtonClick(CurPageID: Integer): Boolean;
var
  Problem: String;
begin
  Result := True;
  if (CurPageID = wpSelectComponents) and not HasFormat then
  begin
    Log(CustomMessage('NeedFormat'));
    if not WizardSilent then MsgBox(CustomMessage('NeedFormat'), mbError, MB_OK);
    Result := False;
    Exit;
  end;
#ifdef NoVst2
  if (CurPageID = wpSelectComponents) or (CurPageID = wpReady) then
  begin
    Problem := DestinationConflict(WizardDirValue);
    if Problem <> '' then
    begin
      Log(Problem);
      if not WizardSilent then MsgBox(Problem, mbError, MB_OK);
      Result := False;
    end;
  end;
#endif
end;

procedure RegisterPreviousData(PreviousDataKey: Integer);
begin
  // Inno remembers selected components separately. Keep the last usable path
  // so switching a format off and back on does not discard a custom location.
#ifdef NoVst2
  if LegacyBase <> '' then SetPreviousData(PreviousDataKey, '{#Vst2Key}', LegacyBase);
#else
  SetPreviousData(PreviousDataKey, '{#Vst2Key}', Vst2BaseDir(''));
#endif
end;

function Vst3Advice: String;
var
  Other, Binary, Version: String;
begin
  Result := '';
  if not WizardIsComponentSelected('vst3') then Exit;
  if IsAdminInstallMode then
    Other := ExpandConstant('{localappdata}\Programs\Common\VST3')
  else
  begin
    Other := ExpandConstant('{commoncf64}\VST3');
    Result := CustomMessage('Vst3Caution') + #13#10;
  end;
  Binary := Vst3Binary(Other);
  if FileExists(Binary) then
  begin
    Result := Result + CustomMessage('OtherCopy') + #13#10 +
              Other + '\{#AppName}.vst3';
    if GetVersionNumbersString(Binary, Version) then
      Result := Result + '  (' + Version + ')';
    Result := Result + #13#10;
  end;
end;

function LocationLine(const Component, LabelText, Location: String): String;
begin
  if WizardIsComponentSelected(Component) then
    Result := LabelText + '    ' + Location
  else
    Result := LabelText + '    ' + CustomMessage('Skipped');
  Result := Result + #13#10;
end;

function Locations: String;
begin
  Result := LocationLine('vst3', 'VST3', Vst3Dir('') + '\{#AppName}.vst3') +
#ifndef NoVst2
            LocationLine('vst2', 'VST2', AddBackslash(Vst2BaseDir('')) + '{#AppName}') +
#endif
            LocationLine('standalone', CustomMessage('Standalone'), ExpandConstant('{app}\{#AppExeName}'));
#ifdef HasBridge
  Result := Result + 'Agent Bridge    ' + ExpandConstant('{app}\AgentBridge') + #13#10;
#endif
end;

#ifdef NoVst2
// Install mode describes the program location, not the identity of the
// original user. Never infer which account approved elevation.
function PersonalTaskAdvice: String;
begin
  Result := '';
  if not IsAdminInstallMode then Exit;
#ifdef HasBridge
#ifdef SessionsDir
  if WizardIsTaskSelected('sessions') then
    Result := Result + CustomMessage('SessionsAccount') + #13#10;
#endif
  if WizardIsTaskSelected('agentskill') then
    Result := Result + CustomMessage('SkillAccount') + #13#10;
#endif
  Result := Result + CustomMessage('SkinAccount') + #13#10;
end;
#endif

function UpdateReadyMemo(Space, NewLine, MemoUserInfoInfo, MemoDirInfo,
  MemoTypeInfo, MemoComponentsInfo, MemoGroupInfo, MemoTasksInfo: String): String;
begin
  Result := Vst3Advice() + Locations() + NewLine + MemoDirInfo + NewLine + MemoTasksInfo;
  if ExistingInstall then
    Result := CustomMessage('KeepOld') + NewLine + Result;
#ifdef NoVst2
  // A previous uninstall key alone cannot establish an in-place upgrade.
  Result := CustomMessage('UpdateInPlace') + NewLine + Result;
  if IsAdminInstallMode then
    Result := CustomMessage('ScopeAll') + NewLine + Result
  else
    Result := CustomMessage('ScopeCurrent') + NewLine + Result;
  Result := Result + NewLine + PersonalTaskAdvice() + CustomMessage('LegacyNotice');
#endif
end;

procedure OpenVst3Folder(Sender: TObject);
var
  Code: Integer;
begin
  if not ShellExecAsOriginalUser('open', Vst3Dir(''), '', '', SW_SHOWNORMAL,
       ewNoWait, Code) then
    MsgBox(CustomMessage('OpenFailed'), mbInformation, MB_OK);
end;

#ifdef HasBridge
// Inno normally carries every task selection forward from the last install.
// Offer just this per-user integration again when the interactive task page
// first appears. Never change an unattended installation or explicit choices.
function ExplicitSetupTasks: Boolean;
var
  I: Integer;
  Arg: String;
begin
  Result := True;
  for I := 1 to ParamCount do
  begin
    Arg := Uppercase(ParamStr(I));
    if (Pos('/TASKS=', Arg) = 1) or (Pos('/MERGETASKS=', Arg) = 1) or
       (Pos('/LOADINF=', Arg) = 1) then Exit;
  end;
  Result := False;
end;

procedure OfferAgentSkill(CurPageID: Integer);
begin
  if (CurPageID <> wpSelectTasks) or SkillDefaultShown or WizardSilent then Exit;
  SkillDefaultShown := True;
  if not ExplicitSetupTasks then WizardSelectTasks('agentskill');
end;
#endif

procedure CurPageChanged(CurPageID: Integer);
var
  Memo: TNewMemo;
  Button: TNewButton;
  TopY, BottomY: Integer;
  Text: String;
begin
#ifdef HasBridge
  OfferAgentSkill(CurPageID);
  if (CurPageID = wpFinished) and not BridgeVerified then
  begin
    WizardForm.FinishedHeadingLabel.Caption := CustomMessage('BridgeIncomplete');
    WizardForm.FinishedLabel.Caption := BridgeError;
    Exit;
  end;
#endif
  if (CurPageID <> wpFinished) or WizardSilent or WizardForm.YesRadio.Visible then Exit;
  // Keep native completion and launch controls. Put copyable paths in the
  // available space, with scrollbars for long folder names and large fonts.
  TopY := WizardForm.FinishedLabel.Top;
  WizardForm.FinishedLabel.Visible := False;
  BottomY := WizardForm.FinishedPage.ClientHeight - ScaleY(8);
  if WizardForm.RunList.Visible then
  begin
    WizardForm.RunList.Height := ScaleY(30);
    WizardForm.RunList.Top := BottomY - WizardForm.RunList.Height;
    BottomY := WizardForm.RunList.Top - ScaleY(4);
  end;
  if WizardIsComponentSelected('vst3') then
  begin
    Button := TNewButton.Create(WizardForm);
    Button.Parent := WizardForm.FinishedPage;
    Button.SetBounds(WizardForm.FinishedLabel.Left, BottomY - WizardForm.NextButton.Height,
      ScaleX(152), WizardForm.NextButton.Height);
    Button.Caption := CustomMessage('OpenVst3');
    Button.OnClick := @OpenVst3Folder;
    BottomY := Button.Top - ScaleY(6);
  end;
  Memo := TNewMemo.Create(WizardForm);
  Memo.Parent := WizardForm.FinishedPage;
  Memo.SetBounds(WizardForm.FinishedLabel.Left, TopY, WizardForm.FinishedLabel.Width, BottomY - TopY);
  Memo.ReadOnly := True;
  Memo.ScrollBars := ssVertical;
  Memo.WordWrap := True;
  Text := Locations() + Vst3Advice();
#ifdef NoVst2
  if WizardIsComponentSelected('vst3') then
#else
  if WizardIsComponentSelected('vst3') or WantVst2 then
#endif
    Text := CustomMessage('Rescan') + #13#10 + Text;
  Memo.Text := Text;
end;
