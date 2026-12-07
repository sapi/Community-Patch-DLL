; tools/installer/tests/fonts_step_test.iss: a test-only Setup program for install.iss's P64PlaceFonts (never shipped).
; test_fonts_step.py compiles it with ISCC (/DP64Out=<folder for the exe>) and runs it silently:
;   /MG=<My Games> /GAME=<game folder> /SRC=<the generator's output folder> /RES=<result file> [/REMOVE=1] [/FAULT=N] [/KILL=1]
;   [/GENLOG=<a generator log file>]
; It writes a complete install record naming nothing but the CpDir (a patch install of its own is not needed for
; this step), calls P64PlaceFonts, writes what it did to /RES (UTF-8 lines "result|", "err|", "summary|", "entry|"),
; and with /REMOVE=1 reverts the record with P64Revert (the removal's own routine, mode 1) and writes "revert|" and
; "notes|". /KILL=1 (with /FAULT) leaves the failed step as a killed process would (P64FaultKill: nothing is taken back, the
; record is not put back). /GENLOG=<file> runs P64FontsCopyLog on that file first (the lines land in the Setup log, /LOG=).
; InitializeSetup returns False, so that nothing else runs and nothing is installed.
; SPDX-License-Identifier: GPL-3.0-or-later

[Setup]
AppName=P64 fonts step test
AppVersion=1
DefaultDirName={tmp}\p64fontstest
PrivilegesRequired=lowest
OutputDir={#P64Out}
OutputBaseFilename=fonts_step_test
Compression=none
Uninstallable=no
CreateAppDir=no
DisableProgramGroupPage=yes
DisableWelcomePage=yes
DisableDirPage=yes

[Code]
#include "..\install.iss"

function InitializeSetup: Boolean;
var
  MG, Game, Src, Res, Err, S: String;
  Keys, Defs: TArrayOfString;
  Out_: TArrayOfString;
  H: TP64Head;
  E: TP64Entries;
  i, n: Integer;
  Ok: Boolean;
begin
  Result := False;
  // /MOVESRC, /MOVEDEST: only P64MoveFileRetry (replace, write through), then exit
  if ExpandConstant('{param:MOVESRC|}') <> '' then begin
    if P64MoveFileRetry(ExpandConstant('{param:MOVESRC|}'), ExpandConstant('{param:MOVEDEST|}'), P64MoveReplace or P64MoveWriteThrough, n) then
      SaveStringsToUTF8File(ExpandConstant('{param:RES|}'), ['move|True', 'code|0'], False)
    else
      SaveStringsToUTF8File(ExpandConstant('{param:RES|}'), ['move|False', 'code|' + IntToStr(n)], False);
    Exit;
  end;
  // /SCALEINI: only P64FontsScale (the fonts step's scale from the UI size keys), with the defaults of /SCALEDEFS
  if ExpandConstant('{param:SCALEINI|}') <> '' then begin
    Keys := ['UIScaling', 'UIScale125', 'UIScale150', 'UIScale200', 'UIScale250', 'UIScale300'];
    Defs := ['', '', '', '', '', ''];
    S := ExpandConstant('{param:SCALEDEFS|}') + ',';
    for i := 0 to 5 do begin
      n := Pos(',', S);
      if n = 0 then Break;
      Defs[i] := Copy(S, 1, n - 1);
      if Defs[i] = '-' then Defs[i] := '';
      Delete(S, 1, n);
    end;
    n := P64FontsScale(ExpandConstant('{param:SCALEINI|}'), Keys, Defs, Err);
    SaveStringsToUTF8File(ExpandConstant('{param:RES|}'), ['scale|' + IntToStr(n), 'why|' + Err], False);
    Exit;
  end;
  MG := ExpandConstant('{param:MG|}');
  Game := ExpandConstant('{param:GAME|}');
  Src := ExpandConstant('{param:SRC|}');
  Res := ExpandConstant('{param:RES|}');
  SetArrayLength(Out_, 0);
  P64StepCount := 0;
  P64FaultAt := StrToIntDef(ExpandConstant('{param:FAULT|0}'), 0);   // N > 0: the N-th checkpoint of the step fails
  P64FaultKill := ExpandConstant('{param:KILL|0}') = '1';
  P64FaultSpoil := StrToIntDef(ExpandConstant('{param:SPOIL|0}'), 0);   // N > 0: the N-th placed file changed before the check
  P64FaultSpoilAll := ExpandConstant('{param:SPOILALL|0}') = '1';
  if ExpandConstant('{param:GENLOG|}') <> '' then P64FontsCopyLog(ExpandConstant('{param:GENLOG|}'));
  ForceDirectories(P64InstallDir(MG));
  P64Head.MyGames := MG;
  P64Head.CpDir := AddBackslash(MG) + 'MODS\(1) Community Patch';
  P64Head.Release := 'test';
  P64Head.Variant := 'std';
  P64Head.Config := 'thin';
  P64Head.Form := 'mods';
  P64Head.Complete := True;
  SetArrayLength(P64Steps, 0);
  if not P64WriteRecord(P64RecordFile(MG), P64Head, P64Steps, True, Err) then begin
    SaveStringsToUTF8File(Res, ['setup-failed|' + Err], False);
    Exit;
  end;
  Ok := P64PlaceFonts(Src, Game, Err);
  n := GetArrayLength(Out_);
  SetArrayLength(Out_, n + 3);
  if Ok then Out_[n] := 'result|True' else Out_[n] := 'result|False';
  Out_[n + 1] := 'err|' + Err;
  Out_[n + 2] := 'summary|' + P64FontsSummary;
  if P64ReadRecord(MG, H, E, Err) then
    for i := 0 to GetArrayLength(E) - 1 do begin
      n := GetArrayLength(Out_);
      SetArrayLength(Out_, n + 1);
      Out_[n] := 'entry|' + E[i].Kind + '|' + E[i].Path + '|' + E[i].H1;
    end
  else begin
    n := GetArrayLength(Out_);
    SetArrayLength(Out_, n + 1);
    Out_[n] := 'readerr|' + Err;
  end;
  if ExpandConstant('{param:REMOVE|0}') = '1' then begin
    P64Notes := '';
    Ok := P64Revert(H, E, 1);
    n := GetArrayLength(Out_);
    SetArrayLength(Out_, n + 2);
    if Ok then Out_[n] := 'revert|True' else Out_[n] := 'revert|False';
    Out_[n + 1] := 'notes|' + P64Notes;
  end;
  SaveStringsToUTF8File(Res, Out_, False);
end;
