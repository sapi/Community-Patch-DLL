// particle_effects.cpp - ticket 4790 (E5 of epic 0042, route S stage B): the particle VisEffects the server simulates and
// draws (particle_effects.h). Own code, GPL-3.0-or-later, written from effects-server.md 5.11-5.13 (D83): the .psb files
// are read from the player's install at run time.
#include "c5r/effects/particle_effects.h"

#include <algorithm>
#include <cmath>

#include "c5r/effects/projectile_model.h"   // effectLocal

namespace c5r { namespace effects {

namespace {
// 5375 (effects-server.md 5.16) [I]: births per world unit the placed emitter moved, times its rate and time scale
// (+0x1DC x +0x220), added to the steady births (ParticleEmitter::tick). Fitted on 4794's three stage A runs of the
// mounted fight (DUST_TRAIL_MD, rate 80, figures at 45.7 units a second: 147 births a second per figure, so
// k = (147.4 / 80 - 1) / 45.7 = 0.0184); DUST_TRAIL_SM of the same fight gives 0.0155. The read of Fork's constant and
// threshold is open (5.11.6); no threshold is applied.
const float kDistanceEmission = 0.018f;
}  // namespace

// ---------------------------------------------------------------------------------------------- the art
bool isParticleOnlyEffect(const c5m::ResolvedEffect& r) {
    return r.def && !r.particles.empty() && r.models.empty() && r.children.empty() && r.def->sounds.empty();
}

bool resolveParticleEffect(const c5m::EffectLibrary& lib, c5m::FileProvider& files, const std::string& effect,
                           ParticleEffectArt& out, std::string* why, bool particleOnly) {
    out = ParticleEffectArt();
    auto fail = [&](const std::string& w) {
        if (why) *why = w;
        out = ParticleEffectArt();
        return false;
    };
    c5m::ResolvedEffect r;
    c5m::FxSubstitutions subs;
    subs.set_terrain("DIRT").set_base_terrain("DIRT").set_weapon("");
    c5m::Error e;
    if (!lib.resolve(files, effect, subs, r, &e)) return fail("unknown effect: " + effect + " (" + e.what + ")");
    if (particleOnly && !isParticleOnlyEffect(r)) return fail("not particle-only: " + effect);
    if (!r.def || r.particles.empty()) return fail("no particle effect: " + effect);
    out.effect = effect;
    out.local = effectLocal(*r.def);
    out.visScale = r.def->has_transform ? r.def->scale : 1.0f;
    if (!std::isfinite(out.visScale) || !(out.visScale > 0)) return fail("Transform Scale not above 0: " + effect);
    out.duration = std::max(0.0f, c5m::EffectLibrary::duration(*r.def, -1.0f));
    if (!std::isfinite(out.duration)) out.duration = 0;
    out.fowMask = r.def->fow_mask;
    for (const c5m::ResolvedFxParticle& p : r.particles) {
        if (!p.def) return fail("no particle definition: " + effect);
        const std::string psb = c5m::basename_lower(p.def->file);
        c5m::Bytes bytes;
        if (!files.read(psb, bytes, nullptr)) return fail("missing .psb: " + psb + " of " + effect);
        c5m::PsbFile pf;
        c5m::Error pe;
        if (!c5m::parse_psb(bytes, pf, &pe)) return fail("bad .psb: " + psb + " (" + pe.what + ")");
        for (const c5m::PsbEmitter& em : pf.emitters) {
            ParticleEmitterArt a;
            a.psb = psb;
            a.name = em.name;
            Status s = decodeEmitter(em.raw.data(), em.raw.size(), a.params);
            if (s.ok()) s = decodeStyle(em, a.style);
            if (!s.ok()) {
                out.refused.push_back(psb + "/" + em.name + ": " + s.str());
                continue;
            }
            out.emitters.push_back(std::move(a));
        }
    }
    if (out.emitters.empty()) return fail("no emitter decodes: " + effect);
    return true;
}

std::map<std::string, float> particleOnlyEffects(const c5m::EffectLibrary& lib, c5m::FileProvider& files,
                                                 std::vector<std::string>* mixed) {
    if (mixed) mixed->clear();
    c5m::FxSubstitutions dirt;
    dirt.set_terrain("DIRT").set_base_terrain("DIRT").set_weapon("");
    std::map<std::string, float> out;
    for (const std::string& n : lib.names(c5m::FxKind::VisEffect)) {
        c5m::ResolvedEffect r;
        c5m::Error e;
        if (!lib.resolve(files, n, dirt, r, &e)) continue;
        if (mixed && r.def && !r.particles.empty() && !r.models.empty()) mixed->push_back(n);
        if (!isParticleOnlyEffect(r)) continue;
        float d = std::max(0.0f, c5m::EffectLibrary::duration(*r.def, -1.0f));   // as resolveParticleEffect
        if (!std::isfinite(d)) d = 0;
        out[n] = d;
    }
    return out;
}

Placement particlePlacement(const M4& local, const M4& record, float scale, float visScale) {
    Placement pl;
    // W288 (5.13.1 "The third look's causes"): stock's one placement scale goes into the system's matrix and into the
    // emitters' +0x330 alike [C, 5.11's read of 0x903A00]: the record's scale scales local's lengths as well as the
    // sizes. W276's rule (record scale in systemScale only) [I] flew a figure's particles at full speed from a full-size
    // spawn with 0.13 x their size. W290 (5361, 2026-12-08) [C]: the system's matrix is the scaling first, then the
    // VisEffect's Rotation and Translation, then the record, so the record's scale scales local's linear part (the
    // emitters' matrices and the births) and not its Translation (W288 scaled the Translation too [I]).
    M4 local2 = local;
    const float s = (std::isfinite(scale) && scale > 0) ? scale : 1.0f;
    for (int k = 0; k < 12; ++k)
        if (k % 4 != 3) local2.m[k] *= s;
    pl.world = mul(local2, record);
    pl.systemScale = visScale * scale;   // the Transform Scale sizes the particles (5.13.1, stage 3's size check)
    return pl;
}

// ---------------------------------------------------------------------------------------------- the set
Status ParticleEffectSet::addArt(const ParticleEffectArt& a) {
    if (a.effect.empty() || a.emitters.empty())
        return Status::fail(Err::BadLayout, "particle art without a name or an emitter: " + a.effect);
    if (arts_.count(a.effect))
        for (const auto& kv : live_)
            if (kv.second.effect == a.effect)
                return Status::fail(Err::Unsupported, "particle art in use: " + a.effect);
    arts_[a.effect] = a;
    return Status::Ok();
}

const ParticleEffectArt* ParticleEffectSet::art(const std::string& effect) const {
    auto it = arts_.find(effect);
    return it == arts_.end() ? nullptr : &it->second;
}

Placement ParticleEffectSet::placementOf(const ParticleInstance& in) const {
    return particlePlacement(in.art ? in.art->local : M4(), in.world, in.scale, in.art ? in.art->visScale : 1.0f);
}

ParticleEffectSet::Result ParticleEffectSet::start(const ParticleEffectStart& s) {
    const ParticleEffectArt* a = art(s.effect);
    if (!a) {
        ++c_.noArt;
        return Result::NoArt;
    }
    const float duration = std::isfinite(s.duration) ? std::max(0.0f, s.duration) : 0.0f;
    auto it = live_.find(s.handle);
    if (it != live_.end() && it->second.effect == s.effect) {   // a re-post: extend, take the new matrix
        ParticleInstance& in = it->second;
        in.end = in.age + duration;
        in.world = s.world;
        in.lasting = in.lasting || s.lasting;
        const Placement pl = placementOf(in);
        for (auto& e : in.emitters)
            if (e) {
                e->move(pl.world);
                if (in.stopping) e->start();
            }
        in.stopping = false;
        in.stopDeferred = false;   // W289: a re-post takes back a stop not yet taken
        ++c_.extended;
        return Result::Extended;
    }
    if (it != live_.end()) live_.erase(it);   // the handle now names another effect: the old one ends
    if (!fowShows(a->fowMask, s.sight, fogOn_)) {
        ++c_.notMade;
        return Result::Hidden;
    }
    ParticleInstance in;
    in.handle = s.handle;
    in.effect = s.effect;
    in.art = a;
    in.world = s.world;
    in.scale = (std::isfinite(s.scale) && s.scale > 0) ? s.scale : 1.0f;
    in.end = duration;
    in.lasting = s.lasting;
    const Placement pl = placementOf(in);
    // 5375 (effects-server.md 5.16): Fork's distance emission [C: the term, 5.11.6] with the constant fitted on 4794's
    // stage A captures [I]; SimOptions' 0 (its default, "not set") takes the set's value.
    SimOptions o = opts_;
    if (!(o.distanceFactor > 0)) o.distanceFactor = kDistanceEmission;
    for (size_t i = 0; i < a->emitters.size(); ++i) {
        std::unique_ptr<ParticleEmitter> e(new ParticleEmitter());
        if (!e->init(a->emitters[i].params, pl, o, s.seed + i).ok()) {
            ++c_.emitterRefused;
            in.emitters.emplace_back();
            continue;
        }
        e->start();
        in.emitters.push_back(std::move(e));
    }
    live_.emplace(s.handle, std::move(in));
    ++c_.started;
    return Result::Started;
}

ParticleEffectSet::Result ParticleEffectSet::move(uint32_t handle, const M4& world, PlotSight sight) {
    auto it = live_.find(handle);
    if (it == live_.end()) {
        ++c_.unknown;
        return Result::Unknown;
    }
    ParticleInstance& in = it->second;
    in.world = world;
    const Placement pl = placementOf(in);
    for (auto& e : in.emitters)
        if (e) e->move(pl.world);
    in.shown = fowShows(in.art ? in.art->fowMask : 2, sight, fogOn_);
    ++c_.moved;
    return Result::Moved;
}

ParticleEffectSet::Result ParticleEffectSet::stop(uint32_t handle) {
    auto it = live_.find(handle);
    if (it == live_.end()) {
        ++c_.unknown;
        return Result::Unknown;
    }
    ParticleInstance& in = it->second;
    ++c_.stopped;
    // W289 (5.13.1 "Live look, fourth attempt"): a stop before the instance's first tick waits for that tick, so the
    // first tick emits (the burst fires, the rate births) and its particles are drawn once; tick() takes it next.
    if (!in.ticked && !in.stopping) {
        if (!in.stopDeferred) ++c_.stopsDeferred;
        in.stopDeferred = true;
        return Result::Stopped;
    }
    takeStop(in);
    return Result::Stopped;
}

void ParticleEffectSet::takeStop(ParticleInstance& in) {
    if (!in.stopping)
        for (auto& e : in.emitters)
            if (e) e->stop();
    in.lasting = false;
    in.stopping = true;
    in.stopDeferred = false;
    in.end = std::min(in.end, in.age);
}

size_t ParticleEffectSet::tick(float dt) {
    if (!std::isfinite(dt) || dt < 0) return 0;
    size_t dropped = 0;
    for (auto it = live_.begin(); it != live_.end();) {
        ParticleInstance& in = it->second;
        // W289: a stop deferred past the first tick is taken now, before this tick's births
        if (in.stopDeferred && in.ticked) takeStop(in);
        // W288 (5.13.1 "The third look's causes"): an end inside this tick splits it: the emitters run while emitting up
        // to the end, then stop, then run the rest. Before, the stop came first, so a one-shot shorter than a frame
        // (BLUNT_HIT_MD, 0.010 s) never had a birth.
        float rest = dt;
        if (!in.stopping && !in.lasting && in.age + dt >= in.end) {
            const float before = std::min(dt, std::max(0.0f, in.end - in.age));
            if (before > 0)
                for (auto& e : in.emitters)
                    if (e) e->tick(before);
            rest = dt - before;
            in.stopping = true;
            for (auto& e : in.emitters)
                if (e) e->stop();
        }
        in.age += dt;
        if (dt > 0) in.ticked = true;
        size_t live = 0;
        for (auto& e : in.emitters)
            if (e) {
                if (rest > 0 || dt == 0) e->tick(rest);   // dt 0: a redraw, as before
                live += e->live();
            }
        if (in.stopping && live == 0) {
            it = live_.erase(it);
            ++dropped;
            ++c_.dropped;
            continue;
        }
        ++it;
    }
    return dropped;
}

void ParticleEffectSet::collect(std::vector<DrawItem>& out, const std::vector<float>& wrapOffsets) const {
    out.clear();
    static const std::vector<float> kOne = {0.0f};
    const std::vector<float>& offs = wrapOffsets.empty() ? kOne : wrapOffsets;
    uint64_t serial = 0;
    for (float x : offs)
        for (const auto& kv : live_) {
            const ParticleInstance& in = kv.second;
            if (!in.shown || !in.art) continue;
            // the emitter's placed axes: the rows 0, 1, 2 of its world (5361: the emitter's own matrix x the system's
            // placement; 5374: with flag 0x200 the chained world the emitter holds), normalised (5.14.1's 0x40 and the
            // locks)
            auto axis = [&](const V3& a, const V3& fallback, const M4& w) {
                const V3 t = transformNormal(a, w);
                const float l = std::sqrt(t.x * t.x + t.y * t.y + t.z * t.z);
                return (l > 1e-12f && std::isfinite(l)) ? V3{t.x / l, t.y / l, t.z / l} : fallback;
            };
            for (size_t i = 0; i < in.emitters.size() && i < in.art->emitters.size(); ++i) {
                const ParticleEmitter* e = in.emitters[i].get();
                if (!e || e->draws().empty()) continue;
                const M4& ew = e->world();
                EmitterAxes ax;
                ax.x = axis(V3{1, 0, 0}, V3{1, 0, 0}, ew);
                ax.y = axis(V3{0, 1, 0}, V3{0, 1, 0}, ew);
                ax.z = axis(V3{0, 0, 1}, V3{0, 0, 1}, ew);
                ax.origin = V3{ew.m[12], ew.m[13], ew.m[14]};   // 5359: where 0x80000's particles look from
                DrawItem it;
                it.draws = &e->draws();
                it.style = &in.art->emitters[i].style;
                it.frameCount = std::max<uint32_t>(in.art->emitters[i].params.frameCount, 1);
                it.emitter = ax;
                it.offset = V3{x, 0, 0};
                it.serial = serial++;
                out.push_back(it);
            }
        }
}

}}  // namespace c5r::effects
