// Common to synth and FX. Each product keeps its existing AppId and VST2 key.
var
  HostLoaded: String;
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

#ifdef NoVst2
procedure InitializeWizard;
begin
  // Carry the saved value verbatim. Do not probe DAW settings or invent a path.
  LegacyBase := GetPreviousData('{#Vst2Key}', '');
end;

function OverlapsLegacy(Path: String): Boolean;
var
  OldDir, NewDir: String;
begin
  // Also reject an old plug-in folder selected directly via /DIR, even if
  // a pre-components installer left no usable previous-data entry.
  Result := FileExists(AddBackslash(Path) + '{#AppName}.dll');
  if Result or (LegacyBase = '') then Exit;
  OldDir := Uppercase(AddBackslash(ExpandFileName(AddBackslash(LegacyBase) + '{#AppName}')));
  NewDir := Uppercase(AddBackslash(ExpandFileName(Path)));
  Result := (Pos(OldDir, NewDir) = 1) or (Pos(NewDir, OldDir) = 1);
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
begin
  Result := True;
  if (CurPageID = wpSelectComponents) and not HasFormat then
  begin
    SuppressibleMsgBox(CustomMessage('NeedFormat'), mbError, MB_OK, IDOK);
    Result := False;
  end;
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

function Vst3Binary(const Folder: String): String;
begin
  Result := AddBackslash(Folder) + '{#AppName}.vst3\Contents\x86_64-win\{#AppName}.vst3';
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
  Result := Result + LocationLine('bridge', 'Agent Bridge', ExpandConstant('{app}\AgentBridge'));
#endif
end;

function UpdateReadyMemo(Space, NewLine, MemoUserInfoInfo, MemoDirInfo,
  MemoTypeInfo, MemoComponentsInfo, MemoGroupInfo, MemoTasksInfo: String): String;
begin
  Result := Vst3Advice() + Locations() + NewLine + MemoDirInfo + NewLine + MemoTasksInfo;
#ifdef NoVst2
  Result := CustomMessage('LegacyNotice') + NewLine + Result;
#endif
  if ExistingInstall then
    Result := CustomMessage('KeepOld') + NewLine + Result;
end;

procedure OpenVst3Folder(Sender: TObject);
var
  Code: Integer;
begin
  if not ShellExecAsOriginalUser('open', Vst3Dir(''), '', '', SW_SHOWNORMAL,
       ewNoWait, Code) then
    MsgBox(CustomMessage('OpenFailed'), mbInformation, MB_OK);
end;

procedure CurPageChanged(CurPageID: Integer);
var
  Memo: TNewMemo;
  Button: TNewButton;
  TopY, BottomY: Integer;
  Text: String;
begin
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
