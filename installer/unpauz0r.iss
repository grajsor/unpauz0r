; Built by the target "setup" in CMakeLists.txt, which defines Version, Exe, Helper, Icon and
; OutputDir.
; TestSetup makes one for tests: no administrator, its own identity, and its own data folder.

#ifdef TestSetup
  #define Id "{{6C0B7E52-93D4-4B0B-9C55-2B7E7D0F7A11}"
  #define Name "unpauz0r test"
  #define Data "--data-dir ""{app}\data"""
  ; The same inside a quoted parameter.
  #define QuotedData "--data-dir """"{app}\data"""""
  #define OldName "gamez0r test"
#else
  #define Id "{{2F1D6A0C-7B8E-4E0B-A7D3-5C94E1B0F6A2}"
  #define Name "unpauz0r"
  #define Data ""
  #define QuotedData ""
  #define OldName "gamez0r"
#endif

[Setup]
AppId={#Id}
AppName={#Name}
AppVersion={#Version}
AppVerName={#Name} {#Version}
VersionInfoVersion={#Version}
#ifdef TestSetup
PrivilegesRequired=lowest
DefaultDirName={tmp}\unpauz0r
OutputBaseFilename=unpauz0r-test-setup
#else
PrivilegesRequired=admin
DefaultDirName={autopf}\unpauz0r
OutputBaseFilename=unpauz0r-setup
#endif
; Only a folder that other programs cannot change will do. Not the one of before, which has the old
; name of the app.
DisableDirPage=yes
UsePreviousAppDir=no
DisableProgramGroupPage=yes
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
MinVersion=10.0
OutputDir={#OutputDir}
SetupIconFile={#Icon}
UninstallDisplayIcon={app}\unpauz0r.exe
UninstallDisplayName={#Name}
WizardStyle=modern dark hidebevels
WizardBackColor=#0f131a
WizardBackImageFile=images\back.png
WizardImageFile=images\side-*.png
WizardSmallImageFile=images\small-*.png
; En knapp att trycka på, inte ett helt gaskalas av sidor.
DisableWelcomePage=no
DisableReadyPage=yes
Compression=lzma2
SolidCompression=yes
; Only if unpauz0r does not quit when it is asked to. Never a game, which can have the helper open.
CloseApplications=yes
CloseApplicationsFilter=*.exe
RestartApplications=no

[Messages]
ClickNext=
ClickFinish=
WelcomeLabel1=Keep your game going
WelcomeLabel2=unpauz0r keeps your game running on one screen while you use the other.%n%nIt sits in the tray, and your games carry on with their picture, sound and controller.
FinishedHeadingLabel=Ready to play
FinishedLabel=unpauz0r is in the Start menu, and in the tray while it runs.%n%nStart a game, and it shows up by itself.

[Files]
Source: "{#Exe}"; DestDir: "{app}"; DestName: "unpauz0r.exe"; Flags: ignoreversion
; Its name has a number that goes up when it changes, so one that is still there is the same.
Source: "{#Helper}"; DestDir: "{app}"; Flags: ignoreversion; Check: IsHelperGone

; All of them, also the same one. One that a game has open stays until the next time.
[InstallDelete]
Type: files; Name: "{app}\gz_helper_*.dll"
; The app was called gamez0r up to version 0.7.2. Its entry in the list of apps becomes the new one.
Type: files; Name: "{code:OldDir}\gamez0r.exe"
Type: files; Name: "{code:OldDir}\gz_helper_*.dll"
Type: files; Name: "{code:OldDir}\unins000.exe"
Type: files; Name: "{code:OldDir}\unins000.dat"
Type: dirifempty; Name: "{code:OldDir}"
Type: files; Name: "{autoprograms}\{#OldName}.lnk"

[UninstallDelete]
Type: files; Name: "{app}\gz_helper_*.dll"

[Icons]
Name: "{autoprograms}\{#Name}"; Filename: "{app}\unpauz0r.exe"; Parameters: "{#QuotedData}"

[Run]
Filename: "{app}\unpauz0r.exe"; Parameters: "{#QuotedData}"; Description: "Start unpauz0r"; Flags: postinstall nowait skipifsilent

[Code]
var
  WasRunning: Boolean;
  IsUpdate: Boolean;

procedure InitializeWizard();
begin
  WizardForm.WelcomeLabel1.Font.Name := 'Cascadia Mono';
  WizardForm.FinishedHeadingLabel.Font.Name := 'Cascadia Mono';
  WizardForm.PageNameLabel.Font.Name := 'Cascadia Mono';
  WizardForm.FilenameLabel.Visible := False;
  WizardForm.ProgressGauge.Top := WizardForm.FilenameLabel.Top + ScaleY(4);
  IsUpdate := FileExists(WizardDirValue + '\unpauz0r.exe');
  if IsUpdate then begin
    WizardForm.WelcomeLabel1.Caption := 'Update to {#Version}';
    WizardForm.WelcomeLabel2.Caption := 'Your games and settings stay as they are.' + #13#10#13#10 +
      'If unpauz0r is running, it quits first. A game that it looks after gets its own window back meanwhile.';
  end;
end;

procedure CurPageChanged(CurPageID: Integer);
begin
  if CurPageID = wpWelcome then begin
    if IsUpdate then
      WizardForm.NextButton.Caption := 'Update'
    else
      WizardForm.NextButton.Caption := SetupMessage(msgButtonInstall);
  end
  else if CurPageID = wpFinished then
    WizardForm.NextButton.Left := WizardForm.CancelButton.Left + WizardForm.CancelButton.Width - WizardForm.NextButton.Width;
end;

// Beside the new one.
function OldDir(Param: String): String;
begin
  Result := ExtractFilePath(ExpandConstant('{app}')) + 'gamez0r';
end;

// Has the app with the old name quit, undo what it did and take away its start with Windows. Its
// games and settings stay, and the new one takes them over. Returns what went wrong.
function RetireOld(): String;
var
  Code: Integer;
  Arguments: String;
begin
  Result := '';
  Arguments := '--uninstall';
#ifdef TestSetup
  Arguments := Arguments + ' --data-dir "' + OldDir('') + '\data"';
#endif
  if not Exec(OldDir('') + '\gamez0r.exe', Arguments, '', SW_HIDE, ewWaitUntilTerminated, Code) or (Code <> 0) then
    Result := 'gamez0r, the version with the old name, does not respond or could not clean up. Quit it with its icon in the tray, and then try again.';
end;

// After [InstallDelete]: it is only still there if a game has it open.
function IsHelperGone(): Boolean;
begin
  Result := not FileExists(ExpandConstant('{app}\{#ExtractFileName(Helper)}'));
end;

// Has the unpauz0r that runs quit, with the installed one. Returns what went wrong.
function QuitRunning(): String;
var
  Code: Integer;
begin
  Result := '';
  if not Exec(ExpandConstant('{app}\unpauz0r.exe'), ExpandConstant('--quit {#Data}'), '', SW_HIDE, ewWaitUntilTerminated, Code) then
    Result := 'unpauz0r could not be asked to quit: ' + SysErrorMessage(Code)
  else if Code <> 0 then
    Result := 'unpauz0r is running and does not respond. Quit it with its icon in the tray, and then try again.';
end;

// Asks the new one, as those before 1.1.0 cannot tell.
function IsRunning(): Boolean;
var
  Code: Integer;
begin
  ExtractTemporaryFile('unpauz0r.exe');
  Result := Exec(ExpandConstant('{tmp}\unpauz0r.exe'), ExpandConstant('--is-running {#Data}'), '', SW_HIDE, ewWaitUntilTerminated, Code) and (Code = 10);
end;

// Without the last page, nobody is asked whether to start it. So it is as before: in the tray if it ran.
procedure StartAgain();
var
  Code: Integer;
begin
  if not ExecAsOriginalUser(ExpandConstant('{app}\unpauz0r.exe'), ExpandConstant('--tray {#Data}'), '', SW_SHOWNORMAL, ewNoWait, Code) then
    Log('unpauz0r could not be started again: ' + SysErrorMessage(Code));
end;

// An update: before the files are replaced.
function PrepareToInstall(var NeedsRestart: Boolean): String;
begin
  Result := '';
  WasRunning := WizardSilent and IsRunning();
  if FileExists(ExpandConstant('{app}\unpauz0r.exe')) then
    Result := QuitRunning();
  if (Result = '') and FileExists(OldDir('') + '\gamez0r.exe') then
    Result := RetireOld();
end;

// The first time: a copy from another folder can be running. It would keep the new one from starting.
procedure CurStepChanged(CurStep: TSetupStep);
var
  Problem: String;
begin
  if CurStep = ssPostInstall then begin
    Problem := QuitRunning();
    if Problem <> '' then
      SuppressibleMsgBox(Problem, mbError, MB_OK, IDOK)
    else if WasRunning then
      StartAgain();
  end;
end;

// Inte innan användaren har sagt ja, annars är allt borta fast den fegar ur. Då blir det inget jävla gaskalas.
procedure CurUninstallStepChanged(CurUninstallStep: TUninstallStep);
var
  Code: Integer;
  Arguments: String;
begin
  if CurUninstallStep <> usAppMutexCheck then
    Exit;
  Arguments := ExpandConstant('--uninstall {#Data}');
  if SuppressibleMsgBox('Do you also want to delete your games and settings in unpauz0r?' + #13#10#13#10 +
      'Choose No to keep them, in case you install it again.', mbConfirmation, MB_YESNO or MB_DEFBUTTON2, IDNO) = IDYES then
    Arguments := Arguments + ' --forget';
  if not Exec(ExpandConstant('{app}\unpauz0r.exe'), Arguments, '', SW_HIDE, ewWaitUntilTerminated, Code) or (Code <> 0) then
    if SuppressibleMsgBox('unpauz0r is running and does not respond, or could not clean up. Uninstall it anyway?',
        mbError, MB_YESNO or MB_DEFBUTTON2, IDNO) <> IDYES then
      Abort;
end;
