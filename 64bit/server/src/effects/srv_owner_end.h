// srv_owner_end.h - ticket 5376 (epic 0042): which lasting effects a trigger record's OwnerEnd stops, the one rule of the
// server's two diverts (the particle divert, srv_particle_divert.cpp, ticket 5375; the model divert, srv_model_divert.h)
// as the shell's player has it (proxy_effect_player.cpp DoOwnerEnd / EndOwned; research/05-graphics-composition/
// effects-server.md 5.16). Hand-written for this repository. SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <cstdint>

#include "vp_trigger.h"

namespace srveffects {

// The owner and the clip instance of an effect's start record: what its owner's end is matched against.
struct EffectClip
{
	uint32_t owner = 0, fightSeq = 0;
	int32_t player = -1, unit = -1, figure = -1;
	uint64_t instance = 0;
};

inline EffectClip EffectClipOf(const VPTrigRecord& r)
{
	EffectClip c;
	c.owner = r.owner;
	c.fightSeq = r.fightSeq;
	c.player = r.player;
	c.unit = r.unit;
	c.figure = r.figure;
	c.instance = r.instance;
	return c;
}

// True when the OwnerEnd record `end` stops the lasting effect started by the clip `c`:
// - a fight's own end (VPTrigIsFightEnd: figure -1, instance 0) stops every lasting effect of that fight; the fight is
//   the shell's SameFight: the EXE's event id (owner) names it when either side has one, else the fight seq (R7);
// - a clip instance's end (reason CLIP_ENDED) only the effects that same clip instance (player, unit, figure, instance)
//   of that fight started;
// - any other OwnerEnd nothing (the shell counts it bad), nor a "fight end" of a unit-owned record (owner 0, seq 0: no
//   fight to end, the shell's badRecord, 4732). A record that is not an OwnerEnd stops nothing.
inline bool OwnerEndStops(const VPTrigRecord& end, const EffectClip& c)
{
	if(end.kind != VPTRIG_OWNER_END)
		return false;
	const bool fightEnd = VPTrigIsFightEnd(end);
	if(fightEnd && !end.owner && !end.fightSeq)
		return false;
	if(!fightEnd && end.reason != VPTRIG_END_CLIP_ENDED)
		return false;
	const bool sameFight = (c.owner || end.owner) ? c.owner == end.owner : c.fightSeq == end.fightSeq;
	if(!sameFight)
		return false;
	return fightEnd || (c.player == end.player && c.unit == end.unit && c.figure == end.figure &&
	                    c.instance == end.instance);
}

}  // namespace srveffects
