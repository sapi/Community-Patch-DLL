# Installing the Vox Populi 64-bit patch

The installer is one program (`VP64-Patch-<release>-for-VP<version>.exe`). It finds your Vox Populi, asks for the
Civilization V folder, shows the patch's options, and installs. Running it again updates the patch; choosing Remove on
its first page takes the patch away and puts Vox Populi's own files back. Everything it puts in is listed in an install
record under `Documents\My Games\Sid Meier's Civilization 5\VP64\install`, and the removal works from that list.

## Sharper interface text for UI scaling

When you scale the game's interface up, its text is drawn from small font pictures and looks soft. The installer
rebuilds those fonts at a larger size for the interface sizes you choose.

- It follows the interface sizes on the options page ("Scale the interface" and the sizes under it, `[Interface]` in
  `VP64Options.ini`). With any of 1.25x, 1.5x or 2x ticked it builds the fonts at 2x; with 2.5x or 3x ticked, at 4x
  (about four times the disk space). With "Scale the interface" off, or no size
  ticked, it builds nothing. There is no separate box. In a silent install the same keys decide (`/P64OPT`, or the
  defaults: 1.5x and 2x).
- Each font file also carries the game's own font, unchanged. The game picks the right one for the size in use by
  itself, so changing the interface size in the game, or turning it off, needs no restart and shows the game's own
  text at 1x.
- It works from your own copy of the game: the installer runs `vp64fonts.exe`, which reads the game's own fonts and
  builds the larger ones on your computer. Nothing of the game is included in the installer, and nothing is kept
  between runs. It takes a minute or two; the installer's progress text says "Building sharper interface text" while
  it works.
- It puts one folder, `VP64_HiDPI_Fonts`, into the game's `Assets\DLC` folder. The game's own files are not changed.
  The patch records the folder and its files like every other file it installs.
- If it cannot finish, the patch is still installed. The finished page says that the sharper text was not installed,
  and the install log has one `WARNING: sharper interface text not installed` line, with the program's own reason in the
  `fonts: generator:` lines just above it (the log can name files of your game folder; it stays on your computer).
- If a `VP64_HiDPI_Fonts` folder is already there and the patch did not put it there, the installer leaves it as it is
  and says so.

### Removing it

Choosing Remove in the installer removes the folder with the rest of the patch. An update removes it first, like every
other file of the earlier install, and builds it again for the sizes ticked then (they are kept in `VP64Options.ini`).
To remove only the fonts, delete the `VP64_HiDPI_Fonts` folder from `Assets\DLC` yourself (the installer's later removal then
finds the files already gone).

## Sharper interface images for UI scaling

When you scale the game's interface up, its pictures (frames, buttons, icons) are drawn larger and look soft. The
installer can make sharper copies of them for the interface sizes you choose.

- It follows the interface sizes chosen in `VP64Options.ini`, section `[Interface]`: when `UIScaling=1`, it makes the
  images for every size whose key is 1 (`UIScale125`, `UIScale150`, `UIScale200`, `UIScale250`, `UIScale300`). With
  `UIScaling=0`, or no size ticked, it makes none. When the file has no `UIScaling` key in `[Interface]` (or no such
  section, or no file: this version of the installer has no page for it yet), the step is skipped and the install log
  says `ui art: no interface sizes chosen, step skipped`.
- It works from your own copy of the game and your mods: the installer runs `vp64uiart.exe`, which reads the game's
  interface pictures and makes the larger ones on your computer. Nothing of the game is included in the installer. It
  takes a few minutes and needs several GB of free space in your temporary folder while it works; the installer's
  progress text says "Building sharper interface images".
- It puts the folder `VP64_HiDPI_Art` into the game's `Assets\DLC` folder and the folder `ui-art` (one folder per
  size) into the game folder's `VP64` folder. The game's own files are not changed. The patch records every folder and
  file it puts in, like every other file it installs.
- If it cannot finish, the patch is still installed. The finished page says "The sharper interface images could not be
  installed (the patch itself is installed): details are in the install log.", and the install log has one
  `WARNING: sharper interface images not installed` line, with the program's own reason in the `ui art: generator:`
  lines just above it (the log can name files of your game folder; it stays on your computer).
- If a `VP64_HiDPI_Art` folder or a `VP64\ui-art` folder is already there and the patch did not put it there, the
  installer leaves that folder as it is (and puts in only the other one) and says so.

### Removing them

Choosing Remove in the installer removes them with the rest of the patch (only the files it recorded; a folder is
removed when it is empty). An update removes them first, like every other file of the earlier install, and makes them
again for the sizes chosen then: untick a size, or set `UIScaling=0`, and the next update leaves those images out.
