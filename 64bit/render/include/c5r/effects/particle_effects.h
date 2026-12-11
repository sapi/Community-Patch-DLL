// c5r/effects/particle_effects.h - ticket 4790 (E5 of epic 0042, route S stage B): the particle VisEffects the server
// simulates (4789's ParticleEmitter, particles.h) and draws (particle_draw.h). A VisEffect whose only parts are
// particle effects (no models, no children, no sounds: the sounds stay with the EXE's audio, D211) is resolved to its
// .psb files; each record the trigger stream sends (start / move / stop, by handle) becomes an instance holding one
// ParticleEmitter per emitter block of its files. Own code, GPL-3.0-or-later; written from effects-server.md 5.11-5.13
// (D83): the .psb files are read from the player's install at run time.
//
// Stage 1 (lead-0042 #34280): library only. Nothing here is fed by the product yet; stage 2 adds the divert beside
// 4791's ModelDivert and server.cfg render_particles (default 0, D255).
#pragma once
#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "c5models/art.h"
#include "c5models/effect_xml.h"
#include "c5r/effects/particle_draw.h"
#include "c5r/effects/particles.h"
#include "c5r/status.h"

namespace c5r { namespace effects {

// ---------------------------------------------------------------------------------------------- the effect's art
struct ParticleEmitterArt {
    std::string psb;              // lower-case bare name of the .psb
    std::string name;             // the emitter block's name
    EmitterParams params;         // decodeEmitter
    EmitterStyle style;           // decodeStyle
};
struct ParticleEffectArt {
    std::string effect;
    M4 local;                     // effectLocal(def): the VisEffect's Transform (scale, rotation, translation)
    float visScale = 1;           // the VisEffect's Transform Scale (1 without a Transform): a factor of the system
                                  // scale (sizes, gravity) as 4789's check tool takes it [C 5.13.1 stage 3 size check]
    float duration = 0;          // fBaseDuration x fBaseDurationScale (at least 0)
    int fowMask = 2;              // the VisEffect's FOWMask (1 revealed, 2 visible, 3 both)
    std::vector<ParticleEmitterArt> emitters;
    std::vector<std::string> refused;   // emitter blocks not taken and why (refused decode or style)
};
// Stage B takes a VisEffect only when the server draws all of it: at least one particle effect, no model, no child and
// no sound (D211: a diverted effect would lose its EXE sounds; #34280 Q3).
bool isParticleOnlyEffect(const c5m::ResolvedEffect& r);
// Resolves `effect` (already substituted; DIRT / DIRT / "" for the variables) and reads its .psb files through
// `files`. False with why when the effect is unknown, not particle-only, a .psb is missing or does not parse, or no
// emitter block decodes. Blocks that do not decode are listed in out.refused (the others are kept). With
// particleOnly false the particle parts of any VisEffect are taken (the offline picture tool; never the product's route).
bool resolveParticleEffect(const c5m::EffectLibrary& lib, c5m::FileProvider& files, const std::string& effect,
                           ParticleEffectArt& out, std::string* why, bool particleOnly = true);
// Stage 2 (the server's divert): the particle-only VisEffects of a library (resolved with DIRT / DIRT / "" for the
// variables), name -> duration in seconds (EffectLibrary::duration, at least 0; as ParticleEffectArt::duration).
// mixed (optional): the VisEffects with particles AND models, which stay stage A in stage 2 (lead-0042 #34444; the
// divert counts their starts).
std::map<std::string, float> particleOnlyEffects(const c5m::EffectLibrary& lib, c5m::FileProvider& files,
                                                 std::vector<std::string>* mixed = nullptr);

// ---------------------------------------------------------------------------------------------- instances
struct ParticleEffectStart {
    uint32_t handle = 0;
    std::string effect;
    M4 world;                  // the record's matrix (rotation and translation, row vectors)
    float scale = 1;           // the record's scale: the emitters' system scale (lengths, not times [C, 5.11])
    float duration = 0;        // seconds; emission stops at age >= duration unless lasting
    bool lasting = false;      // emits until stopped
    PlotSight sight = PlotSight::Visible;   // the plot of the effect's position at the start
    uint64_t seed = 1;         // the instance's random stream (each emitter: seed + its index)
};
struct ParticleInstance {
    uint32_t handle = 0;
    std::string effect;
    const ParticleEffectArt* art = nullptr;
    M4 world;                  // the record's matrix
    float scale = 1;
    float age = 0;
    float end = 0;             // emits while lasting or end > age
    bool lasting = false;
    bool stopping = false;     // emission off: dropped once no particle lives
    bool ticked = false;       // W289: a tick with dt above 0 has run over it (its first emission)
    bool stopDeferred = false; // W289: a stop came before the first tick; it takes effect at the next tick after it
    bool shown = true;         // the FOWMask test at the start and at each move
    std::vector<std::unique_ptr<ParticleEmitter>> emitters;   // one per art emitter, same order
};
struct ParticleSetCounters {
    uint64_t started = 0, extended = 0, moved = 0, stopped = 0, dropped = 0, unknown = 0;
    uint64_t notMade = 0;          // starts whose FOWMask hid them (the EXE makes no effect then: index -1 [C 8.1])
    uint64_t noArt = 0;            // starts of an effect not added
    uint64_t emitterRefused = 0;   // emitters whose init refused (the rest of the instance runs)
    uint64_t stopsDeferred = 0;    // W289: stops that came before the instance's first tick (taken after that tick)
};

// The EXE's instance rules [C, as 4791's ModelEffectSet]: age 0 at the start; a start on a live handle (a re-post)
// extends end to age + duration and takes the new matrix; emission runs while lasting or end above age. A stop ends
// lasting and emission (held particles die, 4789's stop()); the instance stays while its particles live [I] and is
// dropped at the first tick without one. W289 (2026-12-07, 5.13.1 "Live look, fourth attempt"): a stop that comes before
// the instance's first tick (dt above 0) is deferred: the first tick emits as if no stop had come (the burst fires, the
// rate births for that tick), the particles are drawn once, and the stop takes effect at the start of the next tick
// (counted in stopsDeferred). Stock's own order here is [I] (5.11 and 5.14 do not read it): the live look's FIRE_QTIP and
// ARTILLERY_DUST_TRAIL_SM, lasting effects stopped at age 0, never drew under the old rule.
class ParticleEffectSet {
public:
    enum class Result { Started, Extended, Moved, Stopped, Hidden, Unknown, NoArt };
    // The art per effect name (resolveParticleEffect); replaces an earlier one only while no instance uses it.
    Status addArt(const ParticleEffectArt& a);
    const ParticleEffectArt* art(const std::string& effect) const;
    void setOptions(const SimOptions& o) { opts_ = o; }
    void setFog(bool on) { fogOn_ = on; }

    Result start(const ParticleEffectStart& s);
    Result move(uint32_t handle, const M4& world, PlotSight sight);
    Result stop(uint32_t handle);
    // Ticks every instance by dt (world seconds; refused: not finite or below 0, nothing changes) and drops those that
    // stopped emitting and hold no particle. Returns how many were dropped.
    size_t tick(float dt);
    // The draw items of every shown instance, one per emitter with particles, at each wrap offset (x offsets; empty =
    // one copy at 0), in collection order (sort them with sortBackToFront).
    void collect(std::vector<DrawItem>& out, const std::vector<float>& wrapOffsets = {}) const;

    const std::map<uint32_t, ParticleInstance>& instances() const { return live_; }
    const ParticleSetCounters& counters() const { return c_; }
    void clear() { live_.clear(); }

private:
    Placement placementOf(const ParticleInstance& in) const;
    void takeStop(ParticleInstance& in);   // emission off now (stop(), or tick() for a deferred stop)

    std::map<std::string, ParticleEffectArt> arts_;
    std::map<uint32_t, ParticleInstance> live_;
    SimOptions opts_;
    bool fogOn_ = true;
    ParticleSetCounters c_;
};
// The emitters' placement: world = the VisEffect's Transform x the record's matrix (row vectors), systemScale = the
// VisEffect's Transform Scale x the record's scale (the record scale scales lengths, 5.11; the Transform Scale the
// sizes: stage 3's size check, 5.13.1, medians 1.000 over 411 rows, as particles_tool.cpp of 4789).
// (Replaced 2026-12-07, W283: "systemScale = the record's scale" left every particle 1 / Scale of its size.)
// 5361 (2026-12-08) [C]: the record's scale scales the Transform's linear part, not its Translation; each emitter then
// places itself at its own matrix x this world (emitterWorld, particles.h).
Placement particlePlacement(const M4& local, const M4& record, float scale, float visScale = 1.0f);

}}  // namespace c5r::effects
