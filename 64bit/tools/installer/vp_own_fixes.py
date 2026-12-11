"""Changes of the patch's own making to Vox Populi's Lua files, placed by the installer like Vox Populi's own fixes
(ticket 0917; the route of ticket 0638, D225; research/03-dll-engine-boundary/upstream-lua-fixes.md section 9).

Vox Populi's files are GPL-3.0 (VoxPopuliTeam/Vox-Populi, formerly LoneGazebo/Community-Patch-DLL, D378), as this
repository (D22, COMMON rule 13). Nothing here is a file of Vox Populi: each fix is a list of exact text edits, each made on the release's own
file as the release tag holds it (LF line ends; the installed form is CRLF, vp_lua_fixes.installed). The quoted Lua
lines are taken from the file named in each fix at its release tag. An edit's old text must occur exactly once in that
file, or the fix is refused (exit 4 of vp_lua_fixes.py, a Refused of build_installer.py).

    SHIPPED      the one switch (ticket 0917's NOTE: shipping a Vox Populi UI file of the patch's own making is the
                 owner's decision before the merge): False leaves every fix below out of every installer build; the
                 table rows (vp_lua_fixes.tsv) stay, so the hashes are still checked. build_installer.py
                 --no-own-vp-fixes does the same for one build.

A table row of such a fix (vp_lua_fixes.tsv) is a `file` row whose commits field is `own:<fix id>` and whose pull
requests field is `-` (several fixes of one file make one row, `own:<id>+<id>`, ticket 0981: joined());
build_installer.py makes the fixed file from the release's file in the clone with apply().
"""
from __future__ import annotations

SHIPPED = True

# EUI's unit panel (VP's EUI compatibility copy) sorts the unit list by distance to the head selected unit each time
# the selection changes. Release-5.5's comparator asks the game for both units, the head unit and four positions and two
# distances in EVERY comparison (about 5,400 game calls for 68 units); in the 64-bit patch each call crosses to the
# server (31.5 ms against 4.7 ms in stock, ticket 0904, research/08-performance/auto-cycle-pan-cost.md 4.3). The fix
# reads the head unit's plot once per sort and each unit's distance once (about 270 calls); every comparison returns
# what the release's comparator returns for the same state (a number compare, or nil when a unit or the head unit is
# missing), so the sort gives the same order.
_UNITPANEL_SORT_OLD = (
    "local function sortUnitsByDistanceToSelectedUnit( instance1, instance2 )\n"
    "\tlocal unit1 = g_activePlayer:GetUnitByID( instance1:GetVoid1() )\n"
    "\tlocal unit2 = g_activePlayer:GetUnitByID( instance2:GetVoid1() )\n"
    "\tlocal unit = UI_GetHeadSelectedUnit()\n"
    "\tif unit and unit1 and unit2 then\n"
    "\t\tlocal x = unit:GetX()\n"
    "\t\tlocal y = unit:GetY()\n"
    "\t\treturn Map_PlotDistance( x, y, unit1:GetX(), unit1:GetY() ) < Map_PlotDistance( x, y, unit2:GetX(), unit2:GetY() )\n"
    "\tend\n"
    "end\n")
_UNITPANEL_SORT_NEW = (
    "-- The unit list is sorted by distance to the head selected unit. Its plot is read once per sort and each unit's\n"
    "-- distance once (not in every comparison): the same comparisons, so the same order, with far fewer game calls.\n"
    "local g_sortX, g_sortY\t\t-- the head selected unit's plot during a sort (nil: no head selected unit)\n"
    "local g_sortDistances\t\t-- unit ID -> plot distance to it (false: no such unit), filled during a sort\n"
    "\n"
    "local function unitDistanceToSelectedUnit( unitID )\n"
    "\tlocal distance = g_sortDistances[ unitID ]\n"
    "\tif distance == nil then\n"
    "\t\tlocal unit = g_activePlayer:GetUnitByID( unitID )\n"
    "\t\tdistance = unit and Map_PlotDistance( g_sortX, g_sortY, unit:GetX(), unit:GetY() ) or false\n"
    "\t\tg_sortDistances[ unitID ] = distance\n"
    "\tend\n"
    "\treturn distance\n"
    "end\n"
    "\n"
    "local function sortUnitsByDistanceToSelectedUnit( instance1, instance2 )\n"
    "\tif g_sortX then\n"
    "\t\tlocal distance1 = unitDistanceToSelectedUnit( instance1:GetVoid1() )\n"
    "\t\tlocal distance2 = unitDistanceToSelectedUnit( instance2:GetVoid1() )\n"
    "\t\tif distance1 and distance2 then\n"
    "\t\t\treturn distance1 < distance2\n"
    "\t\tend\n"
    "\tend\n"
    "end\n")
_UNITPANEL_CALL_OLD = (
    "\t\t\tControls.UnitStack:SortChildren( sortUnitsByDistanceToSelectedUnit )\n")
_UNITPANEL_CALL_NEW = (
    "\t\t\tlocal sortUnit = UI_GetHeadSelectedUnit()\n"
    "\t\t\tg_sortX = sortUnit and sortUnit:GetX()\n"
    "\t\t\tg_sortY = sortUnit and sortUnit:GetY()\n"
    "\t\t\tg_sortDistances = {}\n"
    "\t\t\tControls.UnitStack:SortChildren( sortUnitsByDistanceToSelectedUnit )\n"
    "\t\t\tg_sortX, g_sortY, g_sortDistances = nil, nil, nil\n")

# Ticket 0918: EUI's unit panel tests every action of GameInfoActions with Game.CanHandleAction, one call an action
# (about 1,100 a selection), and in the 64-bit patch each call crosses to the server and asks the EXE four things back
# (research/08-performance/auto-cycle-pan-cost.md section 9). The DLL of the fork branch x64-0918-canhandleactions has
# Game.CanHandleActions(plot, bTestVisible [, actionIDs]), the same test for many actions in one call; the panel uses it
# when the DLL has it and keeps the release's loop otherwise (VP's own DLL, the player's 32-bit DLL), so the edits are
# harmless where the function is missing. The edits do not touch the lines of 'unitpanel-sort' and apply to the
# release's file with or without it.
_UNITPANEL_LOOP1_OLD = (
    "\t-- loop over all the game actions\n"
    "\tlocal actions = {}\n"
    "\tfor actionID = 0, #GameInfoActions do\n"
    "\t\tlocal action = GameInfoActions[ actionID ]\n"
    "\t\t-- test CanHandleAction w/ visible flag (ie COULD train if ... )\n"
    "\t\tif action.Visible and Game.CanHandleAction( actionID, plot, true ) then\n")
_UNITPANEL_LOOP1_NEW = (
    "\t-- loop over all the game actions\n"
    "\tlocal actions = {}\n"
    "\t-- Game.CanHandleActions (a DLL that has it) tests every action in one call: the same answers as\n"
    "\t-- Game.CanHandleAction for one action at a time, with far fewer game calls\n"
    "\tlocal canHandleVisible = Game.CanHandleActions and Game.CanHandleActions( plot, true )\n"
    "\tfor actionID = 0, #GameInfoActions do\n"
    "\t\tlocal action = GameInfoActions[ actionID ]\n"
    "\t\t-- test CanHandleAction w/ visible flag (ie COULD train if ... )\n"
    "\t\tif action.Visible and ( canHandleVisible and canHandleVisible[ actionID ]\n"
    "\t\t\tor not canHandleVisible and Game.CanHandleAction( actionID, plot, true ) )\n"
    "\t\tthen\n")
_UNITPANEL_LOOP2_HEAD_OLD = (
    "\tlocal numBuildActions = 0\n"
    "\t-- loop over all the unit actions\n"
    "\tfor i = 1, #actions do\n")
_UNITPANEL_LOOP2_HEAD_NEW = (
    "\tlocal numBuildActions = 0\n"
    "\t-- the shown actions tested in one call too (the list of their IDs)\n"
    "\tlocal canHandleNow\n"
    "\tif Game.CanHandleActions and #actions > 0 then\n"
    "\t\tlocal actionIDs = {}\n"
    "\t\tfor i = 1, #actions do\n"
    "\t\t\tactionIDs[ i ] = actions[ i ].ID\n"
    "\t\tend\n"
    "\t\tcanHandleNow = Game.CanHandleActions( plot, false, actionIDs )\n"
    "\tend\n"
    "\t-- loop over all the unit actions\n"
    "\tfor i = 1, #actions do\n")
_UNITPANEL_LOOP2_TEST_OLD = (
    "\t\t-- test w/o visible flag (ie can train right now)\n"
    "\t\tif not Game.CanHandleAction( action.ID, plot, false ) then\n")
_UNITPANEL_LOOP2_TEST_NEW = (
    "\t\t-- test w/o visible flag (ie can train right now)\n"
    "\t\tif not ( canHandleNow and canHandleNow[ action.ID ]\n"
    "\t\t\tor not canHandleNow and Game.CanHandleAction( action.ID, plot, false ) )\n"
    "\t\tthen\n")

# Ticket 5158 (D185): EUI's own copy in the game folder (Assets\DLC\UI_bc1, what the front end runs before any mod is
# active) reads the first row of its file-level prepared traits query and never steps the statement to its end. After
# SET UP GAME the statement keeps a cursor and a read transaction open on the game database; at the next mod change the
# EXE's core-database reload frees the pages under that cursor and then walks it: an access violation in the game's
# database DLL (research/06-tooling-and-workflows/known-crash-causes.md, ticket 5158). Upstream #13467 made this exact
# change in VP's EUI compatibility copy ((3a) VP - EUI Compatibility Files/LUA/PopulateUniques.lua) but not in UI_bc1;
# the same loop and comment are used here. The query has LIMIT 1, so the loop runs once and the next step ends it.
_EUI_TRAITS_OLD = (
    "\t\ttrait = g_traitsQuery( civ.LeaderType )();\n")
_EUI_TRAITS_NEW = (
    "\t\t-- Step to the end so the statement closes; an open one blocks database rebuilds.\n"
    "\t\tfor row in g_traitsQuery( civ.LeaderType ) do\n"
    "\t\t\ttrait = row;\n"
    "\t\tend\n")

# The files of the game install that an own fix may change (ticket 5158; the MC's narrow exception to #9044 (2), #28561:
# exactly this one file, only on Vox Populi 5.5's shipped hash, backed up and put back by hash). The row's mod folder is
# the path's first part (UI_bc1); the installer puts the file under <game folder>\Assets\DLC (Vox Populi's installer puts
# EUI there in both forms), not under MODS, and install.iss refuses any other game-folder row.
GAME_FILES = ('UI_bc1/GameSetup/PopulateUniques.lua',)
GAME_FOLDERS = tuple(sorted({p.split('/', 1)[0] for p in GAME_FILES}))

OWN_FIXES = [
    {
        'id': 'unitpanel-sort',
        'ticket': '0917',
        'release': 'Release-5.5',
        'path': '(3a) VP - EUI Compatibility Files/LUA/UnitPanel.lua',
        'what': "EUI's unit panel sorts the unit list with each unit's distance computed once (the same order; about "
                "5,400 game calls a selection down to about 270)",
        # the installer's words for it (a player reads them on the checks page, the ready page and in the notice)
        'label': "the unit panel's list of units sorted the same way with far fewer game calls",
        'edits': [(_UNITPANEL_SORT_OLD, _UNITPANEL_SORT_NEW), (_UNITPANEL_CALL_OLD, _UNITPANEL_CALL_NEW)],
    },
    {
        # Ticket 0918, shipped by ticket 0981 (D341, beta 6) with the DLL pins that carry Game.CanHandleActions
        # (x64 126d6de1a, i0 77812123a). The installer replaces a file by one row, so its edits and 'unitpanel-sort''s
        # make one row of the file: for_release() joins them as 'unitpanel-sort+unitpanel-actions' (JOIN).
        'id': 'unitpanel-actions',
        'ticket': '0918',
        'release': 'Release-5.5',
        'path': '(3a) VP - EUI Compatibility Files/LUA/UnitPanel.lua',
        'what': "EUI's unit panel tests its actions with Game.CanHandleActions, one call for all, when the DLL has it "
                "(the same answers; about 1,100 game calls a selection down to 2)",
        'label': "the unit panel's actions tested the same way with far fewer game calls",
        'edits': [(_UNITPANEL_LOOP1_OLD, _UNITPANEL_LOOP1_NEW), (_UNITPANEL_LOOP2_HEAD_OLD, _UNITPANEL_LOOP2_HEAD_NEW),
                  (_UNITPANEL_LOOP2_TEST_OLD, _UNITPANEL_LOOP2_TEST_NEW)],
    },
    {
        # Ticket 5158: a crash fix; the file is in the game folder (GAME_FOLDERS), not in a mod folder
        'id': 'eui-traits-query',
        'ticket': '5158',
        'release': 'Release-5.5',
        'path': 'UI_bc1/GameSetup/PopulateUniques.lua',
        'what': "EUI's game set-up screen steps its leader-trait query to the end (as Vox Populi's EUI compatibility "
                "copy does since #13467), so no database statement stays open into the next change of mods",
        'label': "EUI's game set-up screen no longer leaves a database query open (a crash at the next change of mods)",
        'edits': [(_EUI_TRAITS_OLD, _EUI_TRAITS_NEW)],
    },
]
# the same fix for Release-5.4.8's copy of the file (the installer of a 5.4.8 beta, D355), when that file has the line
OWN_FIXES.append(dict(OWN_FIXES[-1], release='Release-5.4.8'))
# Ticket 5384 (D396, beta 8 for VP 5.5.1 only): the three 5.5 fixes for Release-5.5.1, whose (3a) LUA/UnitPanel.lua and
# UI_bc1/GameSetup/PopulateUniques.lua are the same files as 5.5's (GitHub compare Release-5.5...Release-5.5.1 changes
# neither; apply() refuses an edit whose old text is not found exactly once, so a changed file would stop the table)
OWN_FIXES += [dict(f, release='Release-5.5.1') for f in OWN_FIXES if f['release'] == 'Release-5.5']


class EditRefused(Exception):
    pass


def apply(fix: dict, blob: bytes) -> bytes:
    """The release's file (LF form, as the tag holds it) with the fix's edits made; EditRefused when an old text does
    not occur exactly once (the release's file is not the one the fix was written for)."""
    if b'\r' in blob:
        raise EditRefused(f"{fix['release']}:{fix['path']} holds a CR: the edits are made on the LF form")
    text = blob.decode('utf-8')
    for i, (old, new) in enumerate(fix['edits']):
        n = text.count(old)
        if n != 1:
            raise EditRefused(f"{fix['release']}:{fix['path']}: edit {i + 1} of {fix['id']} finds its text {n} times "
                              "(not exactly once)")
        text = text.replace(old, new)
    return text.encode('utf-8')


JOIN = '+'   # ticket 0981: the id of several fixes of one file joined into one table row, in OWN_FIXES order


def joined(fixes) -> dict:
    """Ticket 0981: several fixes of one file as one fix (the installer replaces a file by one row): the edits of each
    in turn, so the first fix's edits are made first. Each fix's old texts must still occur once after the earlier
    fixes' edits (apply() refuses otherwise)."""
    fixes = list(fixes)
    if len(fixes) == 1:
        return fixes[0]
    if not fixes or len({(f['release'], f['path']) for f in fixes}) != 1:
        raise ValueError('only fixes of one file of one release are joined: '
                         + ', '.join(f"{f['id']} ({f['release']}:{f['path']})" for f in fixes))
    return {'id': JOIN.join(f['id'] for f in fixes),
            'ticket': ','.join(f['ticket'] for f in fixes),
            'release': fixes[0]['release'],
            'path': fixes[0]['path'],
            'parts': [f['id'] for f in fixes],
            'what': '; '.join(f['what'] for f in fixes),
            'label': '; '.join(f['label'] for f in fixes),
            'edits': [e for f in fixes for e in f['edits']]}


def by_id(fix_id: str, release: str | None = None) -> dict:
    """One fix of OWN_FIXES, or a joined id ('a+b', ticket 0981) as joined() makes it. A fix written for several
    releases (ticket 5158: one entry each) is found by its release; without one, the first entry of that id."""
    if JOIN in fix_id:
        return joined(by_id(i, release) for i in fix_id.split(JOIN))
    found = [f for f in OWN_FIXES if f['id'] == fix_id]
    for f in found:
        if release is None or f['release'] == release:
            return f
    if found:
        return found[0]   # the caller compares the release and refuses (build_installer._own_fix)
    raise KeyError(f'no own fix {fix_id!r} in vp_own_fixes.OWN_FIXES')


def for_release(release: str):
    """The fixes the installer ships for a release, one a file: a fix with 'shipped': False is left out (ticket 0918),
    and the shipped fixes of one file are joined into one (ticket 0981, joined())."""
    by_path = {}
    for f in OWN_FIXES:
        if f['release'] == release and f.get('shipped', True):
            by_path.setdefault(f['path'], []).append(f)
    return [joined(fs) for fs in by_path.values()]
