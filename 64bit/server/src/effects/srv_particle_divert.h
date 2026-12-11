// srv_particle_divert.h - ticket 4790 stage 2 (epic 0042, E5; route S stage B): the trigger stream's records of the
// particle-only VisEffects go to the server's particle scene instead of the section (research/05-graphics-composition/
// effects-server.md 5.13.1). Hand-written for this repository. SPDX-License-Identifier: GPL-3.0-or-later
//
// The divert sits in front of 4791's ModelDivert (emitter -> ParticleDivert -> ModelDivert -> section; the offline log
// keeps every record). Only VisEffects the server draws whole are taken: particles, no model, no child, no sound
// (c5r::effects::isParticleOnlyEffect; D211: sounds stay with the EXE's audio, so a VisEffect with a sound is never
// diverted). Mixed particle and model VisEffects stay stage A in stage 2 (lead-0042 #34444): they go on, counted.
#pragma once
#include <cstdint>
#include <map>
#include <set>
#include <string>
#include <vector>

#include "c5r/effects/particle_effects.h"
#include "c5r/heightfield/heightfield.h"
#include "srv_owner_end.h"   // 5376
#include "srv_trigger_emitter.h"

namespace srveffects {

// The plot of a world point (x, y; z ignored): the plot whose centre (c5r::units::plotCentre, the EXE's HexToWorld on
// the grid) is nearest, x taken modulo the map on a wrapping map. False: no grid, an empty map, a grid plotCentre refuses
// or a point off a non-wrapping map. mapW x mapH = the DLL's map (the fog table's size).
bool PlotAtWorld(const c5r::heightfield::HeightGrid& g, uint32_t mapW, uint32_t mapH, bool wrapX, float x, float y,
                 int32_t& plotX, int32_t& plotY);

// The fog of an effect's position for its FOWMask (effects-server.md 5.13): states = the active team's
// c5r::fow::PlotState per plot (0 visible, 1 seen, 2 unexplored; row-major, mapW x mapH). Visible when the fog is not
// known (no grid, no table, a table of another size: the caller's fog switch then decides); a point off a non-wrapping
// map is Unexplored.
c5r::effects::PlotSight PlotSightAt(const c5r::heightfield::HeightGrid* g, const uint8_t* states, size_t n, uint32_t mapW,
                                    uint32_t mapH, bool wrapX, const float pos[3]);

// What the divert feeds: the server's particle scene (SrvParticleScene), a recorder in the tests.
class ParticleTarget
{
public:
	virtual ~ParticleTarget() {}
	virtual void particleStart(const c5r::effects::ParticleEffectStart& s) = 0;
	virtual void particleMove(uint32_t handle, const c5r::effects::M4& world, c5r::effects::PlotSight sight) = 0;
	virtual void particleStop(uint32_t handle) = 0;
	// The live instance's age in seconds; false: no such instance (never made, hidden at its start, or dropped).
	virtual bool ageOf(uint32_t handle, float& age) const = 0;
};

struct ParticleDivertCounters
{
	uint64_t diverted = 0;   // EffectStart records taken from the section
	uint64_t moved = 0, stopped = 0, ownerStops = 0, capped = 0;
	uint64_t notTaken = 0;   // starts of a particle-only VisEffect that went on because route S was not taken
	uint64_t mixedStageA = 0;   // starts of a particle and model VisEffect (setMixed): not taken, they stay stage A
};

class ParticleDivert : public TriggerSink
{
public:
	// next: the sink after this one (the ModelDivert, the section, or in the offline runs the log); sec: the section, null
	// offline; observe (offline): every record goes on to next and the instances are kept as well.
	ParticleDivert(TriggerSink& next, const SectionSink* sec, bool observe, ParticleTarget& target)
		: next_(next), sec_(sec), observe_(observe), target_(target) {}
	uint32_t name(uint32_t kind, const std::string& text) override;
	bool record(const VPTrigRecord& r) override;
	void droppedLate(uint64_t n) override { next_.droppedLate(n); }

	// The particle-only VisEffects (name -> duration in seconds, c5r::effects::particleOnlyEffects).
	void setEffects(std::map<std::string, float> durations) { durations_ = std::move(durations); }
	bool any() const { return !durations_.empty(); }
	// The particle and model VisEffects (particleOnlyEffects' mixed): only counted (mixedStageA), never taken.
	void setMixed(const std::vector<std::string>& names) { mixed_.clear(); mixed_.insert(names.begin(), names.end()); }
	// The fog for the FOWMask test of the records that follow (the host's table; null: Visible). Not owned; valid until
	// the next call.
	void setFog(const c5r::heightfield::HeightGrid* g, const uint8_t* states, size_t n, uint32_t mapW, uint32_t mapH,
	            bool wrapX);
	// After the target's tick by dt seconds: the shell player's lasting cap (25 s, as 4791's ModelDivert::watchdog): a
	// fight's lasting instance older than it, a unit-owned one with no record for that long, is stopped; dropped instances
	// are forgotten. A start the FOWMask hid (no instance: the EXE makes none either) stays owned, so that its moves and
	// stop do not reach the section, until its stop or its owner's end, or for a one-shot its duration + 1 s, or for a
	// fight's lasting one the cap.
	void watchdog(float dt);
	const ParticleDivertCounters& counters() const { return c_; }

private:
	// the owner and (5375) the clip instance that started it, so that a clip's end stops only its own (the shell's
	// EndOwned; 5376: OwnerEndStops, srv_owner_end.h)
	struct Owned : EffectClip
	{
		bool loop = false;   // lasting: FOLLOWS (the shell's 0x29) or LOOP
		float lastAge = 0;   // the instance's age at its last record
		bool made = false;   // the target held an instance at some record or watchdog
		float born = 0;      // the divert's clock at the start
		float duration = 0;
	};
	float clock_ = 0;        // seconds, the sum of watchdog's dt
	bool taken() const;
	bool divert(const VPTrigRecord& r);
	void touched(uint32_t h);
	c5r::effects::PlotSight sightOf(const float pos[3]) const;

	TriggerSink& next_;
	const SectionSink* sec_;
	bool observe_;
	ParticleTarget& target_;
	std::map<uint32_t, std::string> names_;
	std::map<std::string, float> durations_;
	std::set<std::string> mixed_;
	std::map<uint32_t, Owned> owned_;
	ParticleDivertCounters c_;
	const c5r::heightfield::HeightGrid* grid_ = nullptr;
	const uint8_t* states_ = nullptr;
	size_t statesN_ = 0;
	uint32_t mapW_ = 0, mapH_ = 0;
	bool wrapX_ = true;
};

}  // namespace srveffects
