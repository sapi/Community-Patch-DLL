// srv_model_divert.h - ticket 4791's model divert (route S stage B, E6; render_model_effects, TEST ONLY, default 0), moved
// verbatim out of srv_trigger_stream.cpp by ticket 5376 so that server/tests/effects can drive it without the whole
// stream. Hand-written for this repository. SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <utility>
#include <cstdint>
#include <map>
#include <string>

#include "c5r/effects/model_effects.h"
#include "srv_owner_end.h"   // 5376
#include "srv_trigger_emitter.h"

namespace srveffects {

// Ticket 4791 (route S stage B, E6; effects-formats.md 17): between the emitter and the section. The records of a
// model-only VisEffect start, move and stop instances of the set instead of reaching the section while route S is taken
// (the shell would otherwise have the EXE play them); every other record, and every record while route S is not taken,
// goes on unchanged. observe (no section: the offline runs): every record goes on to `next` and the instances are kept
// as well. A loop's instance ends with its owner's end (R7), as the shell ends the EXE's.
class ModelDivert : public TriggerSink
{
public:
	ModelDivert(TriggerSink& next, const SectionSink* sec, bool observe) : next_(next), sec_(sec), observe_(observe) {}
	uint32_t name(uint32_t kind, const std::string& text) override
	{
		const uint32_t i = next_.name(kind, text);
		if(kind == VPTRIG_NAME_EFFECT && i)
			names_[i] = text;
		return i;
	}
	bool record(const VPTrigRecord& r) override
	{
		if(divert(r) && !observe_)
			return true;
		return next_.record(r);
	}
	void droppedLate(uint64_t n) override { next_.droppedLate(n); }
	// the model-only VisEffects (name -> duration in seconds), set once the effect library is read
	void setEffects(std::map<std::string, float> durations) { durations_ = std::move(durations); }
	bool any() const { return !durations_.empty(); }
	c5r::effects::ModelEffectSet set;
	uint64_t diverted = 0, capped = 0;
	// After the set's tick: the shell player's lasting cap (proxy_effect_player.h kLastingCapMs, 25 s): a fight's lasting
	// instance older than it, a unit-owned one (owner 0, fightSeq 0: the props) with no record for that long, is stopped;
	// the owned entries of instances the tick dropped are forgotten.
	void watchdog()
	{
		const float kCap = 25.0f;
		for(auto it = owned_.begin(); it != owned_.end();)
		{
			auto in = set.instances().find(it->first);
			if(in == set.instances().end())
			{
				it = owned_.erase(it);
				continue;
			}
			const bool unitOwned = !it->second.owner && !it->second.fightSeq;
			const float since = unitOwned ? in->second.age - it->second.lastAge : in->second.age;
			if(it->second.loop && since > kCap)
			{
				set.stop(it->first);
				++capped;
				it = owned_.erase(it);
			}
			else
				++it;
		}
	}

private:
	// the owner and (5376) the clip instance that started it: a clip's end stops only its own (OwnerEndStops)
	struct Owned : EffectClip
	{
		bool loop = false;   // lasting: FOLLOWS (the shell's 0x29) or LOOP
		float lastAge = 0;   // the instance's age at its last record
	};
	void touched(uint32_t h)
	{
		auto o = owned_.find(h);
		auto in = set.instances().find(h);
		if(o != owned_.end() && in != set.instances().end())
			o->second.lastAge = in->second.age;
	}
	bool taken() const
	{
		return !sec_ || !sec_->requireRouteS() || sec_->routeSTaken() == VPTRIG_TAKEN_YES;
	}
	bool divert(const VPTrigRecord& r)
	{
		// 5376: an OwnerEnd has no handle (the emitter's records are zeroed, handle 0); before, it was refused here, so the
		// OwnerEnd case below never ran and no OwnerEnd stopped a lasting model effect (as the particle divert's guard)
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
			if(d == durations_.end() || !taken())
				return false;
			c5r::effects::ModelEffectStart s;
			s.handle = r.handle;
			s.effect = n->second;
			s.world = c5r::effects::recordWorld(r.pos, r.orient);
			s.scale = r.scale > 0 ? r.scale : 1.0f;
			s.duration = d->second;
			// lasting as the shell plays it: FOLLOWS -> a lasting effect until its stop (0x29), else a one-shot that ends
			// with its duration (0x28); a LOOP is lasting too (proxy_effect_player.h)
			s.lasting = (r.flags & (VPTRIG_FLAG_FOLLOWS_OWNER | VPTRIG_FLAG_LOOP)) != 0;
			set.start(s);
			Owned o;
			static_cast<EffectClip&>(o) = EffectClipOf(r);
			o.loop = s.lasting;
			owned_[r.handle] = o;
			touched(r.handle);
			++diverted;
			return true;
		}
		case VPTRIG_EFFECT_MOVE:
			if(!owned_.count(r.handle))
				return false;
			set.move(r.handle, c5r::effects::recordWorld(r.pos, r.orient));
			touched(r.handle);
			return true;
		case VPTRIG_EFFECT_STOP:
			if(!owned_.count(r.handle))
				return false;
			set.stop(r.handle);
			owned_.erase(r.handle);
			return true;
		case VPTRIG_OWNER_END:   // goes on to the section as well (false): the shell ends the EXE's loops of this owner
			// 5376 (effects-server.md 5.16): as the shell's player and the particle divert (5375): a fight's end stops the
			// fight's lasting instances, a clip instance's end (CLIP_ENDED) only that clip instance's, any other OwnerEnd
			// nothing. Before, the code here stopped every lasting instance of the fight on any OwnerEnd, but it never ran
			// (the handle guard above): lasting model effects ended only by their EffectStop or the 25 s cap.
			for(auto it = owned_.begin(); it != owned_.end();)
			{
				if(it->second.loop && OwnerEndStops(r, it->second))
				{
					set.stop(it->first);
					it = owned_.erase(it);
				}
				else
					++it;
			}
			return false;
		default:
			return false;
		}
	}
	TriggerSink& next_;
	const SectionSink* sec_;
	bool observe_;
	std::map<uint32_t, std::string> names_;
	std::map<std::string, float> durations_;
	std::map<uint32_t, Owned> owned_;
};

}  // namespace srveffects
