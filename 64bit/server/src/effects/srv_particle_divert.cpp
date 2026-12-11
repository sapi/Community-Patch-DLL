// srv_particle_divert.cpp - ticket 4790 stage 2 (epic 0042, E5); see srv_particle_divert.h.
// Hand-written for this repository. SPDX-License-Identifier: GPL-3.0-or-later
#include "srv_particle_divert.h"

#include <cmath>

#include "c5r/effects/model_effects.h"   // recordWorld (4791): the record's pos and orient as a row-vector matrix
#include "c5r/units/placement.h"         // plotCentre

namespace srveffects {

using c5r::effects::PlotSight;

bool PlotAtWorld(const c5r::heightfield::HeightGrid& g, uint32_t mapW, uint32_t mapH, bool wrapX, float x, float y,
                 int32_t& plotX, int32_t& plotY)
{
	if(!mapW || !mapH || !std::isfinite(x) || !std::isfinite(y))
		return false;
	// the lattice from the grid's own centres: a column step from (0,0) to (1,0), a row step half of (0,0) to (0,2)
	// (rows 0 and 2 share their columns; odd rows sit half a column to the right, HexToWorld's hx = x - (y >> 1))
	float x00 = 0, y00 = 0, x10 = 0, y10 = 0, x02 = 0, y02 = 0;   // initialised: MSVC's C4701 under the ASan /WX build
	if(!c5r::units::plotCentre(g, 0, 0, x00, y00).ok() || !c5r::units::plotCentre(g, mapW > 1 ? 1 : 0, 0, x10, y10).ok() ||
	   !c5r::units::plotCentre(g, 0, mapH > 2 ? 2 : 0, x02, y02).ok())
		return false;
	const float col = x10 - x00, row = (y02 - y00) / 2;
	if(!(std::fabs(col) > 1e-3f) || !(std::fabs(row) > 1e-3f))
		return false;
	const float period = col * (float)mapW;
	if(wrapX && std::isfinite(period) && period > 0)
	{
		float rx = std::fmod(x - (x00 - col / 2), period);
		if(rx < 0)
			rx += period;
		x = rx + (x00 - col / 2);
	}
	const int32_t gy = (int32_t)std::lround((y - y00) / row);
	const int32_t gx = (int32_t)std::lround((x - x00 - ((gy & 1) ? col / 2 : 0)) / col);
	float best = INFINITY;
	bool found = false;
	for(int32_t cy = gy - 1; cy <= gy + 1; ++cy)
	{
		if(cy < 0 || cy >= (int32_t)mapH)
			continue;
		for(int32_t cx = gx - 1; cx <= gx + 1; ++cx)
		{
			int32_t px = cx;
			float shift = 0;
			if(px < 0 || px >= (int32_t)mapW)
			{
				if(!wrapX)
					continue;
				const int32_t w = (int32_t)mapW;
				const int32_t k = px < 0 ? -((-px + w - 1) / w) : px / w;
				px -= k * w;
				shift = (float)k * period;   // the candidate's centre one map over
			}
			float cxw, cyw;
			if(!c5r::units::plotCentre(g, px, cy, cxw, cyw).ok())
				continue;
			const float dx = x - (cxw + shift), dy = y - cyw;
			const float d = dx * dx + dy * dy;
			if(d < best)
			{
				best = d;
				plotX = px;
				plotY = cy;
				found = true;
			}
		}
	}
	return found;
}

PlotSight PlotSightAt(const c5r::heightfield::HeightGrid* g, const uint8_t* states, size_t n, uint32_t mapW, uint32_t mapH,
                      bool wrapX, const float pos[3])
{
	if(!g || !states || !mapW || !mapH || n != (size_t)mapW * mapH || !pos)
		return PlotSight::Visible;   // fog not known
	int32_t px = 0, py = 0;
	if(!PlotAtWorld(*g, mapW, mapH, wrapX, pos[0], pos[1], px, py))
		return PlotSight::Unexplored;
	switch(states[(size_t)py * mapW + (size_t)px])   // c5r::fow::PlotState: 0 visible, 1 seen, 2 unexplored
	{
	case 0:
		return PlotSight::Visible;
	case 1:
		return PlotSight::Seen;
	default:
		return PlotSight::Unexplored;
	}
}

uint32_t ParticleDivert::name(uint32_t kind, const std::string& text)
{
	const uint32_t i = next_.name(kind, text);
	if(kind == VPTRIG_NAME_EFFECT && i)
		names_[i] = text;
	return i;
}

bool ParticleDivert::record(const VPTrigRecord& r)
{
	if(divert(r) && !observe_)
		return true;
	return next_.record(r);
}

void ParticleDivert::setFog(const c5r::heightfield::HeightGrid* g, const uint8_t* states, size_t n, uint32_t mapW,
                            uint32_t mapH, bool wrapX)
{
	grid_ = g;
	states_ = states;
	statesN_ = n;
	mapW_ = mapW;
	mapH_ = mapH;
	wrapX_ = wrapX;
}

PlotSight ParticleDivert::sightOf(const float pos[3]) const
{
	return PlotSightAt(grid_, states_, statesN_, mapW_, mapH_, wrapX_, pos);
}

bool ParticleDivert::taken() const
{
	return !sec_ || !sec_->requireRouteS() || sec_->routeSTaken() == VPTRIG_TAKEN_YES;
}

void ParticleDivert::touched(uint32_t h)
{
	auto o = owned_.find(h);
	float age = 0;
	if(o != owned_.end() && target_.ageOf(h, age))
	{
		o->second.lastAge = age;
		o->second.made = true;
	}
}

bool ParticleDivert::divert(const VPTrigRecord& r)
{
	// an OwnerEnd carries no handle (W281, 2026-12-07: the handle test stood before the switch and kept OwnerEnd from
	// stopping its owner's lasting instances; test_particle_divert's testOwnerEndAndCap found it)
	if(durations_.empty() || (!r.handle && r.kind != VPTRIG_OWNER_END))
		return false;
	switch(r.kind)
	{
	case VPTRIG_EFFECT_START:
	{
		auto n = names_.find(r.name);
		if(n == names_.end())
			return false;
		auto d = durations_.find(n->second);
		if(d == durations_.end())
		{
			if(mixed_.count(n->second))
				++c_.mixedStageA;
			return false;
		}
		if(!taken())
		{
			++c_.notTaken;
			return false;
		}
		c5r::effects::ParticleEffectStart s;
		s.handle = r.handle;
		s.effect = n->second;
		s.world = c5r::effects::recordWorld(r.pos, r.orient);
		s.scale = r.scale > 0 ? r.scale : 1.0f;
		s.duration = d->second;
		// lasting as the shell plays it (4791's rule): FOLLOWS -> lasting until its stop (0x29), else a one-shot ending
		// with its duration (0x28); a LOOP is lasting too
		s.lasting = (r.flags & (VPTRIG_FLAG_FOLLOWS_OWNER | VPTRIG_FLAG_LOOP)) != 0;
		s.sight = sightOf(r.pos);
		s.seed = r.handle;
		target_.particleStart(s);
		Owned o;
		static_cast<EffectClip&>(o) = EffectClipOf(r);   // 5375: the owner and the clip instance (5376: the shared rule)
		o.loop = s.lasting;
		o.born = clock_;
		o.duration = s.duration;
		auto prev = owned_.find(r.handle);   // a re-post keeps what the first start made
		if(prev != owned_.end())
		{
			o.made = prev->second.made;
			o.born = prev->second.born;
			o.loop = o.loop || prev->second.loop;
		}
		owned_[r.handle] = o;
		touched(r.handle);
		++c_.diverted;
		return true;   // taken even when the FOWMask hid it: the EXE makes no effect then either
	}
	case VPTRIG_EFFECT_MOVE:
		if(!owned_.count(r.handle))
			return false;
		target_.particleMove(r.handle, c5r::effects::recordWorld(r.pos, r.orient), sightOf(r.pos));
		touched(r.handle);
		++c_.moved;
		return true;
	case VPTRIG_EFFECT_STOP:
		if(!owned_.count(r.handle))
			return false;
		target_.particleStop(r.handle);
		owned_.erase(r.handle);
		++c_.stopped;
		return true;
	case VPTRIG_OWNER_END:   // goes on to the next sink as well (false): the shell ends the EXE's loops of this owner
	{
		// 5375 (effects-server.md 5.16): as the shell's player (proxy_effect_player.cpp DoOwnerEnd / EndOwned): a fight's
		// own end stops the fight's lasting instances; a clip instance's end (CLIP_ENDED) only those that clip instance
		// started; any other OwnerEnd nothing (the shell counts it bad). Before, any OwnerEnd of the fight stopped them
		// all, so one horseman's clip end cut the dust trails of the four others (4794's mounted fight: 0.4x the quads).
		// 5376: the rule is OwnerEndStops (srv_owner_end.h), shared with the model divert.
		for(auto it = owned_.begin(); it != owned_.end();)
		{
			const Owned& o = it->second;
			if(o.loop && OwnerEndStops(r, o))
			{
				target_.particleStop(it->first);
				++c_.ownerStops;
				it = owned_.erase(it);
			}
			else
				++it;
		}
		return false;
	}
	default:
		return false;
	}
}

void ParticleDivert::watchdog(float dt)
{
	const float kCap = 25.0f;   // proxy_effect_player.h kLastingCapMs
	if(std::isfinite(dt) && dt > 0)
		clock_ += dt;
	for(auto it = owned_.begin(); it != owned_.end();)
	{
		const bool unitOwned = !it->second.owner && !it->second.fightSeq;
		float age = 0;
		if(!target_.ageOf(it->first, age))
		{
			// dropped after it was made: forgotten; hidden at its start: kept for its records (see the header)
			const float since = clock_ - it->second.born;
			const bool expired = it->second.made || (!it->second.loop && since > it->second.duration + 1.0f) ||
			                     (it->second.loop && !unitOwned && since > kCap);
			if(expired)
				it = owned_.erase(it);
			else
				++it;
			continue;
		}
		it->second.made = true;
		const float since = unitOwned ? age - it->second.lastAge : age;
		if(it->second.loop && since > kCap)
		{
			target_.particleStop(it->first);
			++c_.capped;
			it = owned_.erase(it);
		}
		else
			++it;
	}
}

}  // namespace srveffects
