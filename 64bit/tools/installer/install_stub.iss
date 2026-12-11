// install_stub.iss - a stand-in for install.iss (issue 2603) with the interface fixed by lead-2600 (epic 2600, 2026-11-16),
// so that issue 2602's build and tests run before 2603's routines land. Owner: issue 2602. #included INSIDE patch64.iss's
// [Code] section (no section header, as install.iss): build_installer.py --install-inc install_stub.iss.
//
// It installs NOTHING into the game or the mods: it writes only a stub record <MyGames>\VP64\install\record.stub.txt
// naming what P64Install was asked to do and the SHA-256 of every payload file it was handed, so that the tests can see
// the variant, the configuration and the extracted payload. P64Remove deletes that record. Test switch (test mode only,
// /P64TEST=1): /P64STUBFAIL=install|remove makes the routine fail with an error text.

const
  P64StubRecord = 'VP64\install\record.stub.txt';

var
  // ticket 0638: the same globals as install.iss (the main script sets them before P64Install); the stub records them
  P64VpFixDir: String;
  P64VpFixOffNote: String;
  P64VpFixSummary: String;
  P64VpFixGameDir: String;   // ticket 5158: the game folder for the one UI_bc1 fix row and (5295) the one VPUI row (set by the main script)
  // one-off 9081: the options page's choices (install.iss); the stub records them on one line, "choices S.K=V(D);..."
  P64OptSecs, P64OptKeys, P64OptVals, P64OptDefs: TArrayOfString;
  // the optional fonts step (install.iss): what P64PlaceFonts did, for the log and the finished page
  P64FontsSummary: String;
  // the art step (install.iss): what P64PlaceUiArt did, and the roots it left out
  P64UiArtSummary: String;
  P64UiArtLeftOut: String;
  P64StubMyGames: String;

function P64StubFail(const What: String): Boolean;
begin
  Result := (ExpandConstant('{param:P64TEST|}') = '1') and (Lowercase(ExpandConstant('{param:P64STUBFAIL|}')) = What);
end;

procedure P64StubList(const Root, Rel: String; Lines: TStringList);
var
  F: TFindRec;
  P: String;
begin
  if FindFirst(AddBackslash(Root) + Rel + '*', F) then
  try
    repeat
      if (F.Name <> '.') and (F.Name <> '..') then
      begin
        P := Rel + F.Name;
        if (F.Attributes and FILE_ATTRIBUTE_DIRECTORY) <> 0 then
          P64StubList(Root, P + '\', Lines)
        else
          Lines.Add('file ' + P + ' ' + GetSHA256OfFile(AddBackslash(Root) + P));
      end;
    until not FindNext(F);
  finally
    FindClose(F);
  end;
end;

function P64Install(const MyGames, CpDir, PayloadDir, Variant, Config, Release: String; var Err: String): Boolean;
var
  Lines, Fix: TStringList;
  Rec, Ch: String;
  I: Integer;
begin
  Result := False;
  if P64StubFail('install') then
  begin
    Err := 'the stub install was told to fail (/P64STUBFAIL=install)';
    Exit;
  end;
  P64StubMyGames := MyGames;
  Rec := AddBackslash(MyGames) + P64StubRecord;
  if not ForceDirectories(ExtractFileDir(Rec)) then
  begin
    Err := 'cannot create ' + ExtractFileDir(Rec);
    Exit;
  end;
  Lines := TStringList.Create;
  try
    Lines.Add('stub record of issue 2602 (install_stub.iss): nothing was installed');
    Lines.Add('release ' + Release);
    Lines.Add('variant ' + Variant);
    Lines.Add('config ' + Config);
    Lines.Add('cpdir ' + CpDir);
    Lines.Add('payload ' + PayloadDir);
    Lines.Add('vpfixdir ' + P64VpFixDir);
    Lines.Add('vpfixoff ' + P64VpFixOffNote);
    Ch := '';
    for I := 0 to GetArrayLength(P64OptKeys) - 1 do
      Ch := Ch + P64OptSecs[I] + '.' + P64OptKeys[I] + '=' + P64OptVals[I] + '(' + P64OptDefs[I] + ');';
    Lines.Add('choices ' + Ch);
    P64VpFixSummary := 'stub: nothing placed';
    P64StubList(PayloadDir, '', Lines);
    if P64VpFixDir <> '' then
    begin
      Fix := TStringList.Create;
      try
        P64StubList(P64VpFixDir, '', Fix);
        for I := 0 to Fix.Count - 1 do
          Lines.Add('vpfix' + Fix[I]);    { "vpfixfile <path> <sha256>" }
      finally
        Fix.Free;
      end;
    end;
    Result := SaveStringToFile(Rec, Lines.Text, False);
    if not Result then
      Err := 'cannot write ' + Rec;
  finally
    Lines.Free;
  end;
end;

// The optional fonts step: places nothing; it writes one line "fonts <Src> <GameDir>" into the stub record.
// /P64STUBFAIL=fonts (test mode) makes it fail with an error text.
procedure P64FontsCopyLog(const FileName: String);
begin
  Log('stub: generator log ' + FileName);
end;

// The fonts step's scale: the stub reads the same keys as install.iss (the decision is not the stub's to fake).
function P64FontsScale(const IniFile: String; const Keys, Defaults: TArrayOfString; var Why: String): Integer;
var
  i, Parent, Big, Small: Integer;
  S: String;
begin
  Result := 0;
  Why := 'stub';
  if (GetArrayLength(Keys) <> 6) or (GetArrayLength(Defaults) <> 6) then Exit;
  Parent := 0; Big := 0; Small := 0;
  for i := 0 to 5 do begin
    if Defaults[i] = '' then Exit;
    S := Trim(GetIniString('Interface', Keys[i], '', IniFile));
    if S = '' then S := Defaults[i];
    if StrToIntDef(S, 0) <> 0 then
      case i of
        0: Parent := 1;
        1, 2, 3: Small := 1;
        4, 5: Big := 1;
      end;
  end;
  if Parent = 0 then Exit;
  if Big <> 0 then Result := 4 else if Small <> 0 then Result := 2;
end;

function P64PlaceFonts(const Src, GameDir: String; var Err: String): Boolean;
begin
  Result := False;
  P64FontsSummary := '';
  if P64StubFail('fonts') then
  begin
    Err := 'the stub fonts placement was told to fail (/P64STUBFAIL=fonts)';
    Exit;
  end;
  Result := SaveStringToFile(AddBackslash(P64StubMyGames) + P64StubRecord, 'fonts ' + Src + ' ' + GameDir + #13#10, True);
  if not Result then
    Err := 'cannot write the stub record'
  else
    P64FontsSummary := 'stub: nothing placed';
end;

// The art step: places nothing; it writes one line "uiart <OutDir> <GameDir>" into the stub record.
// /P64STUBFAIL=uiart (test mode) makes it fail with an error text.
procedure P64UiArtCopyLog(const FileName: String);
begin
  Log('stub: generator log ' + FileName);
end;

function P64PlaceUiArt(const OutDir, GameDir: String; var Err: String): Boolean;
begin
  Result := False;
  P64UiArtSummary := '';
  P64UiArtLeftOut := '';
  if P64StubFail('uiart') then
  begin
    Err := 'the stub art placement was told to fail (/P64STUBFAIL=uiart)';
    Exit;
  end;
  Result := SaveStringToFile(AddBackslash(P64StubMyGames) + P64StubRecord, 'uiart ' + OutDir + ' ' + GameDir + #13#10, True);
  if not Result then
    Err := 'cannot write the stub record'
  else
    P64UiArtSummary := 'stub: nothing placed';
end;

function P64Remove(const MyGames: String; RemoveLogs: Boolean; var Err: String): Boolean;
var
  Rec: String;
begin
  Result := False;
  if P64StubFail('remove') then
  begin
    Err := 'the stub removal was told to fail (/P64STUBFAIL=remove)';
    Exit;
  end;
  Rec := AddBackslash(MyGames) + P64StubRecord;
  if FileExists(Rec) and not DeleteFile(Rec) then
  begin
    Err := 'cannot delete ' + Rec;
    Exit;
  end;
  if RemoveLogs then
    SaveStringToFile(AddBackslash(MyGames) + 'VP64\install\stub-removed-logs.txt', 'RemoveLogs', False);
  Result := True;
end;

function P64FindInstalled(const MyGames: String; var CpDir, Release, Variant: String): Boolean;
var
  Lines: TArrayOfString;
  I: Integer;
begin
  Result := False;
  if not LoadStringsFromFile(AddBackslash(MyGames) + P64StubRecord, Lines) then
    Exit;
  for I := 0 to GetArrayLength(Lines) - 1 do
  begin
    if Pos('cpdir ', Lines[I]) = 1 then CpDir := Copy(Lines[I], 7, Length(Lines[I]));
    if Pos('release ', Lines[I]) = 1 then Release := Copy(Lines[I], 9, Length(Lines[I]));
    if Pos('variant ', Lines[I]) = 1 then Variant := Copy(Lines[I], 9, Length(Lines[I]));
  end;
  Result := True;
end;

function P64KeptDll(const CpDir: String): String;
begin
  Result := '';
  if FileExists(AddBackslash(CpDir) + 'vpproxy.ini') and FileExists(AddBackslash(CpDir) + 'CvGameCore_Expansion2_x86.dll') then
    Result := AddBackslash(CpDir) + 'CvGameCore_Expansion2_x86.dll';
end;

function P64RemoveAt(const MyGames, CpDir: String; RemoveLogs: Boolean; var Err: String): Boolean;
begin
  Result := P64Remove(MyGames, RemoveLogs, Err);
end;

function P64CleanStale(const MyGames: String): Boolean;
begin
  Result := False;
end;
