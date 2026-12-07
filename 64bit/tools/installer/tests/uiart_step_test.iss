; tools/installer/tests/uiart_step_test.iss: a test-only Setup program for install.iss's P64PlaceUiArt (never shipped).
; test_uiart_step.py compiles it with ISCC (/DP64Out=<folder for the exe>) and runs it silently:
;   /MG=<My Games> /GAME=<game folder> /SRC=<the generator's output folder> /RES=<result file> [/REMOVE=1] [/FAULT=N] [/KILL=1]
;   [/GENLOG=<a generator log file>] [/AGAIN=<a second output folder>] [/SEED=1]
; It writes a complete install record naming nothing but the CpDir (a patch install of its own is not needed for
; this step), calls P64PlaceUiArt, writes what it did to /RES (UTF-8 lines "result|", "err|", "summary|", "leftout|",
; "entry|"), and with /REMOVE=1 reverts the record with P64Revert (the removal's own routine, mode 1) and writes
; "revert|" and "notes|". /AGAIN=<folder> calls P64PlaceUiArt a second time on that folder after the first call (both
; roots then exist and are named by the record) and writes "result2|", "summary2|". /KILL=1 (with /FAULT) leaves the
; failed step as a killed process would (P64FaultKill: nothing is taken back, the record is not put back). /SEED=1
; starts the record with one 'replaced' line (H1 'a'*64, H2 'b'*64), which the step must keep as it is ("entry|" lines
; then carry H2 as a fifth field).
; /GENLOG=<file> runs P64UiArtCopyLog on that file first (the lines land in the Setup log, /LOG=).
; /MOVESRC=<file> /MOVEDST=<file> /RES=<file> only: writes MOVESRC and renames it over MOVEDST with P64MoveFileRetry (replace, write through), then
; writes "move|True|False" and "code|<error>" (the retries are lines in the Setup log); nothing else runs.
; InitializeSetup returns False, so that nothing else runs and nothing is installed.
; SPDX-License-Identifier: GPL-3.0-or-later

[Setup]
AppName=P64 ui art step test
AppVersion=1
DefaultDirName={tmp}\p64uiarttest
PrivilegesRequired=lowest
OutputDir={#P64Out}
OutputBaseFilename=uiart_step_test
Compression=none
Uninstallable=no
CreateAppDir=no
DisableProgramGroupPage=yes
DisableWelcomePage=yes
DisableDirPage=yes

[Code]
#include "..\install.iss"

procedure AddOut(var Out_: TArrayOfString; const S: String);
var
  n: Integer;
begin
  n := GetArrayLength(Out_);
  SetArrayLength(Out_, n + 1);
  Out_[n] := S;
end;

function InitializeSetup: Boolean;
var
  MG, Game, Src, Res, Err: String;
  Out_: TArrayOfString;
  H: TP64Head;
  E: TP64Entries;
  i: Integer;
  Ok: Boolean;
begin
  Result := False;
  MG := ExpandConstant('{param:MG|}');
  Game := ExpandConstant('{param:GAME|}');
  Src := ExpandConstant('{param:SRC|}');
  Res := ExpandConstant('{param:RES|}');
  SetArrayLength(Out_, 0);
  if ExpandConstant('{param:MOVEDST|}') <> '' then begin
    SaveStringToFile(ExpandConstant('{param:MOVESRC|}'), 'moved', False);
    Ok := P64MoveFileRetry(ExpandConstant('{param:MOVESRC|}'), ExpandConstant('{param:MOVEDST|}'),
      P64MoveReplace or P64MoveWriteThrough, i);
    if Ok then AddOut(Out_, 'move|True') else AddOut(Out_, 'move|False');
    AddOut(Out_, 'code|' + IntToStr(i));
    SaveStringsToUTF8File(Res, Out_, False);
    Exit;
  end;
  P64StepCount := 0;
  P64FaultAt := StrToIntDef(ExpandConstant('{param:FAULT|0}'), 0);   // N > 0: the N-th checkpoint of the step fails
  P64FaultKill := ExpandConstant('{param:KILL|0}') = '1';
  if ExpandConstant('{param:GENLOG|}') <> '' then P64UiArtCopyLog(ExpandConstant('{param:GENLOG|}'));
  ForceDirectories(P64InstallDir(MG));
  P64Head.MyGames := MG;
  P64Head.CpDir := AddBackslash(MG) + 'MODS\(1) Community Patch';
  P64Head.Release := 'test';
  P64Head.Variant := 'std';
  P64Head.Config := 'thin';
  P64Head.Form := 'mods';
  P64Head.Complete := True;
  SetArrayLength(P64Steps, 0);
  if ExpandConstant('{param:SEED|0}') = '1' then begin
    SetArrayLength(P64Steps, 1);
    P64Steps[0].Kind := 'replaced';
    P64Steps[0].Path := AddBackslash(P64Head.CpDir) + 'CvGameCore_Expansion2.dll';
    P64Steps[0].H1 := StringOfChar('a', 64);
    P64Steps[0].H2 := StringOfChar('b', 64);
  end;
  if not P64WriteRecord(P64RecordFile(MG), P64Head, P64Steps, True, Err) then begin
    SaveStringsToUTF8File(Res, ['setup-failed|' + Err], False);
    Exit;
  end;
  Ok := P64PlaceUiArt(Src, Game, Err);
  if Ok then AddOut(Out_, 'result|True') else AddOut(Out_, 'result|False');
  AddOut(Out_, 'err|' + Err);
  AddOut(Out_, 'summary|' + P64UiArtSummary);
  AddOut(Out_, 'leftout|' + P64UiArtLeftOut);
  if ExpandConstant('{param:AGAIN|}') <> '' then begin
    P64StepCount := 0;
    P64FaultAt := 0;
    Ok := P64PlaceUiArt(ExpandConstant('{param:AGAIN|}'), Game, Err);
    if Ok then AddOut(Out_, 'result2|True') else AddOut(Out_, 'result2|False');
    AddOut(Out_, 'summary2|' + P64UiArtSummary);
    AddOut(Out_, 'leftout2|' + P64UiArtLeftOut);
  end;
  if P64ReadRecord(MG, H, E, Err) then
    for i := 0 to GetArrayLength(E) - 1 do
      AddOut(Out_, 'entry|' + E[i].Kind + '|' + E[i].Path + '|' + E[i].H1 + '|' + E[i].H2)
  else
    AddOut(Out_, 'readerr|' + Err);
  if ExpandConstant('{param:REMOVE|0}') = '1' then begin
    P64Notes := '';
    Ok := P64Revert(H, E, 1);
    if Ok then AddOut(Out_, 'revert|True') else AddOut(Out_, 'revert|False');
    AddOut(Out_, 'notes|' + P64Notes);
  end;
  SaveStringsToUTF8File(Res, Out_, False);
end;
