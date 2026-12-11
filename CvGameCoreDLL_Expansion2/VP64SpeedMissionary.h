// VP64SpeedMissionary.h: the marker of the missionary target speed package, for the 64-bit out-of-process build.
// No file includes this header. The 64-bit build gives the DLL compile VP64_SPEED_MISSIONARY when this file is in the
// source; the 32-bit build never defines it, so its DLL is the DLL without the package.
//
// The package (CvReligionClasses.cpp, inside #if defined(VP64_SPEED_MISSIONARY)): ChooseMissionaryTargetCity searches a
// path to its candidates in score order until one is found. A failed search has no turn limit and closes the unit's
// whole reachable region; a later candidate whose plot and six neighbours were not closed by a failed search of the
// same call is skipped as a failure. VP64_SPEED_MISSIONARY_VERIFY runs the original search for every skipped candidate
// and plays its answer; VP64_SPEED_MISSIONARY_SPOIL=<n> and _SPOIL_EVERY=<n> are the negative controls.
#pragma once
