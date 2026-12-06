# Installing the Vox Populi 64-bit patch

The installer is one program (`VP64-Patch-<release>-for-VP<version>.exe`). It finds your Vox Populi, asks for the
Civilization V folder, shows the patch's options, and installs. Running it again updates the patch; choosing Remove on
its first page takes the patch away and puts Vox Populi's own files back. Everything it puts in is listed in an install
record under `Documents\My Games\Sid Meier's Civilization 5\VP64\install`, and the removal works from that list.

## Sharper interface text for UI scaling (optional)

When you scale the game's interface up, its text is drawn from small font pictures and looks soft. This option rebuilds
those fonts at twice the size.

- It is off unless you tick the box "Sharper interface text for UI scaling" (the page after the options page). When an
  earlier install of the patch put the sharper text into the same game folder, the box comes up ticked, so an update
  keeps it; untick it to leave it out. In a silent install the same holds; add `/P64FONTS=1` to put it in, or
  `/P64FONTS=0` to leave it out, whatever was there before.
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
other file of the earlier install, and builds it again when the box is ticked (it comes up ticked when the earlier
install had it). To remove
only the fonts, delete the `VP64_HiDPI_Fonts` folder from `Assets\DLC` yourself (the installer's later removal then
finds the files already gone).
