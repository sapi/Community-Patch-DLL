// test_anim.cpp - the pose sampler (c5models/anim.h) against the Python reference on synthetic data
// (anim_reference.h, written by models/tools/posefit/make_anim_reference.py from curves.py and posefit.py), and its
// validation paths. Epic 0327, issue 4151. No game files needed.
#include "c5models/anim.h"

#include "anim_reference.h"
#include "testing.h"

#include <cmath>
#include <cstring>
#include <limits>

namespace ref {
c5m::CurveArray make_array(const char* name, c5m::MemberType type, std::vector<double> v) {
    c5m::CurveArray a;
    a.name = name;
    a.type = type;
    a.count = (uint32_t)v.size();
    const uint32_t es = c5m::member_type_size(type);
    a.data.resize(v.size() * es);
    for (size_t i = 0; i < v.size(); ++i) {
        if (type == c5m::MemberType::Real32) {
            float f = (float)v[i];
            std::memcpy(&a.data[4 * i], &f, 4);
        } else if (type == c5m::MemberType::UInt16) {
            uint16_t u = (uint16_t)v[i];
            std::memcpy(&a.data[2 * i], &u, 2);
        } else {
            a.data[i] = (uint8_t)v[i];
        }
    }
    return a;
}
}  // namespace ref

namespace {

double g_max_curve_err = 0, g_max_skin_err = 0, g_max_pal_err = 0;

bool near(float a, float b, float tol_rel, float tol_abs) {
    return std::fabs(a - b) <= tol_abs + tol_rel * std::fabs(b);
}

void test_curves_equal_reference() {
    auto cases = ref::curve_cases();
    CHECK(cases.size() == 20);
    for (const auto& k : cases) {
        c5m::DecodedCurve d;
        c5m::AnimError e;
        bool ok = c5m::decode_curve(k.curve, k.slot, d, &e);
        CHECK(ok);
        if (!ok) {
            std::printf("  format %u: %s %s\n", k.curve.format, c5m::anim_err_name(e.code), e.what.c_str());
            continue;
        }
        CHECK(d.dim == c5m::slot_dim(k.slot));
        if (!k.knots.empty()) {
            CHECK(d.knots.size() == k.knots.size());
            for (size_t i = 0; i < k.knots.size() && i < d.knots.size(); ++i) CHECK(near(d.knots[i], k.knots[i], 1e-6f, 1e-7f));
        }
        const bool quat = k.slot == c5m::CurveSlot::Orientation;
        for (size_t i = 0; i < k.ts.size(); ++i) {
            float v[9];
            c5m::eval_curve(d, k.ts[i], quat, v);
            for (size_t j = 0; j < d.dim; ++j) {
                const double err = std::fabs(v[j] - k.values[i][j]);
                if (err > g_max_curve_err) g_max_curve_err = err;
                const bool good = near(v[j], k.values[i][j], 2e-6f, 2e-6f);
                CHECK(good);
                if (!good)
                    std::printf("  format %u degree %u t %.6f comp %zu: %.9g vs %.9g\n", k.curve.format, k.curve.degree,
                                k.ts[i], j, v[j], k.values[i][j]);
            }
        }
    }
}

void test_pose_equal_reference() {
    ref::PoseCase pc = ref::pose_case();
    c5m::BoundClip clip;
    c5m::AnimError e;
    CHECK(c5m::bind_clip(pc.anim, 0, pc.skel, clip, &e));
    CHECK(clip.unbound_tracks == 1);            // "Ghost"
    CHECK(clip.bone_track.size() == 5);
    CHECK(clip.bone_track[3] == -1);            // B1 has no track: rest pose
    CHECK(clip.duration == 2.0f);
    for (size_t ti = 0; ti < pc.ts.size(); ++ti) {
        std::vector<c5m::Mat4> local, world;
        std::vector<c5m::Row34> skin, pal;
        c5m::sample_local(clip, pc.skel, pc.ts[ti], local);
        CHECK(c5m::world_from_local(pc.skel, local, world, &e));
        CHECK(c5m::skin_rows(pc.skel, pc.mesh, world, skin, &e));
        CHECK(skin.size() == 4);
        c5m::palette_rows(skin, pc.scale, pc.yaw, pc.T, pal);
        for (size_t k = 0; k < skin.size() && k < pc.skin[ti].size(); ++k) {
            // float rounding scales with the matrix's largest element (synthetic translations reach 1e4)
            float big_s = 0, big_p = 0;
            for (int j = 0; j < 12; ++j) {
                big_s = std::fmax(big_s, std::fabs(pc.skin[ti][k][j]));
                big_p = std::fmax(big_p, std::fabs(pc.palette[ti][k][j]));
            }
            for (int j = 0; j < 12; ++j) {
                const double es = std::fabs(skin[k][j] - pc.skin[ti][k][j]);
                const double ep = std::fabs(pal[k][j] - pc.palette[ti][k][j]);
                if (es > g_max_skin_err) g_max_skin_err = es;
                if (ep > g_max_pal_err) g_max_pal_err = ep;
                // rotation parts are O(1), translations up to about 100 (skin) and 950 (palette)
                CHECK(near(skin[k][j], pc.skin[ti][k][j], 0.0f, 2e-5f + 1e-6f * big_s));
                CHECK(near(pal[k][j], pc.palette[ti][k][j], 0.0f, 2e-5f + 1e-6f * big_p));
            }
        }
    }
}

// a valid curve of each kind, for the negative tests to break
c5m::Curve d4n_curve() {
    c5m::Curve c;
    c.present = true;
    c.format = 8;
    c.degree = 2;
    c.format_name = "D4nK16uC15u";
    c.scalars.push_back({"ScaleOffsetTableEntries", {0.0f}});
    c.scalars.push_back({"OneOverKnotScale", {65535.0f}});
    c.arrays.push_back(ref::make_array("KnotsControls", c5m::MemberType::UInt16,
                                       {0, 0, 30000, 65535, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12}));
    return c;
}
c5m::Curve k32_curve(std::vector<double> knots) {
    c5m::Curve c;
    c.present = true;
    c.format = 1;
    c.degree = 2;
    c.format_name = "DaK32fC32f";
    std::vector<double> ctrl(knots.size() * 3, 1.0);
    c.arrays.push_back(ref::make_array("Knots", c5m::MemberType::Real32, knots));
    c.arrays.push_back(ref::make_array("Controls", c5m::MemberType::Real32, ctrl));
    return c;
}

void expect_fail(const c5m::Curve& c, c5m::CurveSlot slot, c5m::AnimErr code) {
    c5m::DecodedCurve d;
    d.knots.assign(3, 1.0f);   // stale content that a failure must clear
    c5m::AnimError e;
    const bool ok = c5m::decode_curve(c, slot, d, &e);
    CHECK(!ok);
    CHECK(e.code == code);
    CHECK(!e.what.empty());
    CHECK(d.knots.empty() && d.controls.empty() && d.dim == 0);
    if (e.code != code) std::printf("  format %u: got %s\n", c.format, c5m::anim_err_name(e.code));
}

void test_negative_curves() {
    {   // the valid ones decode
        c5m::DecodedCurve d;
        CHECK(c5m::decode_curve(d4n_curve(), c5m::CurveSlot::Orientation, d, nullptr));
        CHECK(d.knots.size() == 4 && d.controls.size() == 16);
        CHECK(c5m::decode_curve(k32_curve({0, 0, 0.5, 1}), c5m::CurveSlot::Position, d, nullptr));
    }
    // unknown formats: every number 0-18 decodes since ticket 5211; 19 and above are no Granny format
    for (uint32_t f : {19u, 20u, 99u, 255u}) {
        c5m::Curve c = d4n_curve();
        c.format = f;
        expect_fail(c, c5m::CurveSlot::Orientation, c5m::AnimErr::UnsupportedFormat);
    }
    {   // array length mismatch: 15 words is not 4 per knot
        c5m::Curve c = d4n_curve();
        c.arrays[0] = ref::make_array("KnotsControls", c5m::MemberType::UInt16, std::vector<double>(15, 1.0));
        expect_fail(c, c5m::CurveSlot::Orientation, c5m::AnimErr::ArrayMismatch);
    }
    {   // controls not n x dim
        c5m::Curve c = k32_curve({0, 0, 0.5, 1});
        c.arrays[1] = ref::make_array("Controls", c5m::MemberType::Real32, std::vector<double>(13, 1.0));
        expect_fail(c, c5m::CurveSlot::Position, c5m::AnimErr::ArrayMismatch);
    }
    {   // wrong element type (bytes where words belong) and a missing scalar
        c5m::Curve c = d4n_curve();
        c.arrays[0].type = c5m::MemberType::UInt8;
        expect_fail(c, c5m::CurveSlot::Orientation, c5m::AnimErr::MissingMember);
        c5m::Curve c2 = d4n_curve();
        c2.scalars.pop_back();
        expect_fail(c2, c5m::CurveSlot::Orientation, c5m::AnimErr::MissingMember);
        c5m::Curve c3;
        expect_fail(c3, c5m::CurveSlot::Position, c5m::AnimErr::MissingMember);   // curve not present
    }
    // non-monotonic knots, a NaN knot
    expect_fail(k32_curve({0, 0, 0.5, 0.3}), c5m::CurveSlot::Position, c5m::AnimErr::KnotsNotMonotonic);
    expect_fail(k32_curve({0, 0, std::numeric_limits<double>::quiet_NaN(), 1}), c5m::CurveSlot::Position,
                c5m::AnimErr::KnotsNotMonotonic);
    {   // a NaN control
        c5m::Curve c = k32_curve({0, 0, 0.5, 1});
        c.arrays[1] = ref::make_array("Controls", c5m::MemberType::Real32,
                                      {1, 1, 1, 1, std::numeric_limits<double>::quiet_NaN(), 1, 1, 1, 1, 1, 1, 1});
        expect_fail(c, c5m::CurveSlot::Position, c5m::AnimErr::NonFinite);
    }
    {   // dimension: a position curve in the orientation slot, a 4-control constant in the scale/shear slot
        c5m::Curve c = k32_curve({0, 0, 0.5, 1});
        expect_fail(c, c5m::CurveSlot::Orientation, c5m::AnimErr::DimensionMismatch);
        c5m::Curve k;
        k.present = true;
        k.format = 3;
        k.format_name = "DaConstant32f";
        k.arrays.push_back(ref::make_array("Controls", c5m::MemberType::Real32, {0, 0, 0, 1}));
        expect_fail(k, c5m::CurveSlot::ScaleShear, c5m::AnimErr::DimensionMismatch);
        c5m::DecodedCurve d;
        CHECK(c5m::decode_curve(k, c5m::CurveSlot::Orientation, d, nullptr));   // the same curve is a quaternion
    }
    {   // degree 4
        c5m::Curve c = d4n_curve();
        c.degree = 4;
        expect_fail(c, c5m::CurveSlot::Orientation, c5m::AnimErr::BadDegree);
    }
}

void test_negative_pose() {
    ref::PoseCase pc = ref::pose_case();
    c5m::AnimError e;
    c5m::BoundClip clip;
    CHECK(c5m::bind_clip(pc.anim, 0, pc.skel, clip, &e));
    std::vector<c5m::Mat4> local, world;
    c5m::sample_local(clip, pc.skel, 0.5f, local);
    CHECK(c5m::world_from_local(pc.skel, local, world, &e));
    {   // unbound bone name
        c5m::Mesh m = pc.mesh;
        m.bone_bindings[2].bone_name = "Nope";
        std::vector<c5m::Row34> rows(3);
        c5m::AnimError e2;
        CHECK(!c5m::skin_rows(pc.skel, m, world, rows, &e2));
        CHECK(e2.code == c5m::AnimErr::UnboundBone);
        CHECK(rows.empty());
    }
    {   // parent after child, and a parent out of range
        c5m::Skeleton s = pc.skel;
        s.bones[1].parent = 3;
        std::vector<c5m::Mat4> w(2);
        c5m::AnimError e2;
        CHECK(!c5m::world_from_local(s, local, w, &e2));
        CHECK(e2.code == c5m::AnimErr::ParentOrder);
        CHECK(w.empty());
        s.bones[1].parent = 99;
        c5m::AnimError e3;
        CHECK(!c5m::world_from_local(s, local, w, &e3));
        CHECK(e3.code == c5m::AnimErr::ParentOrder);
    }
    {   // a track with an unsupported curve: the clip is refused as a whole
        c5m::FileInfo f = pc.anim;
        f.track_groups[0].transform_tracks[1].scale_shear.format = 19;   // no Granny format (5211: 0-18 all decode)
        c5m::BoundClip c2;
        c5m::AnimError e2;
        CHECK(!c5m::bind_clip(f, 0, pc.skel, c2, &e2));
        CHECK(e2.code == c5m::AnimErr::UnsupportedFormat);
        CHECK(c2.tracks.empty() && c2.bone_track.empty());
    }
    {   // no track group, no such animation
        c5m::FileInfo f = pc.anim;
        f.animations[0].track_groups.clear();
        c5m::BoundClip c2;
        c5m::AnimError e2;
        CHECK(!c5m::bind_clip(f, 0, pc.skel, c2, &e2));
        CHECK(e2.code == c5m::AnimErr::NoTrackGroup);
        c5m::AnimError e3;
        CHECK(!c5m::bind_clip(pc.anim, 5, pc.skel, c2, &e3));
        CHECK(e3.code == c5m::AnimErr::NoTrackGroup);
    }
}

void test_clip_time() {
    CHECK(c5m::clip_time(6.2340f, 6.0f, true) > 0.2339f && c5m::clip_time(6.2340f, 6.0f, true) < 0.2341f);
    CHECK(c5m::clip_time(-0.5f, 6.0f, true) > 5.49f && c5m::clip_time(-0.5f, 6.0f, true) < 5.51f);
    CHECK(c5m::clip_time(12.0f, 6.0f, true) == 0.0f);
    CHECK(c5m::clip_time(7.0f, 6.0f, false) == 6.0f);
    CHECK(c5m::clip_time(-1.0f, 6.0f, false) == 0.0f);
    CHECK(c5m::clip_time(1.0f, 0.0f, true) == 0.0f);
    CHECK(c5m::clip_time(std::numeric_limits<float>::quiet_NaN(), 6.0f, true) == 0.0f);
}

// bind_clip_all_groups (epic 0041, issue 4353): equal to bind_clip on a one-group clip; with a group before the
// skeleton's one (VP's hakkapelitta clips) the first track of a bone name wins; tracks naming no bone are counted and
// never decoded, so a format the sampler refuses there does not refuse the clip; a bound track's does.
bool same_local(const c5m::BoundClip& a, const c5m::BoundClip& b, const c5m::Skeleton& s, float t) {
    std::vector<c5m::Mat4> la, lb;
    c5m::sample_local(a, s, t, la);
    c5m::sample_local(b, s, t, lb);
    if (la.size() != lb.size()) return false;
    for (size_t i = 0; i < la.size(); ++i)
        for (int k = 0; k < 16; ++k)
            if (la[i][k] != lb[i][k]) return false;
    return true;
}

void test_all_groups() {
    ref::PoseCase pc = ref::pose_case();
    c5m::AnimError e;
    c5m::BoundClip one, all;
    CHECK(c5m::bind_clip(pc.anim, 0, pc.skel, one, &e));
    CHECK(c5m::bind_clip_all_groups(pc.anim, 0, pc.skel, all, &e));
    CHECK(all.unbound_tracks == 1);   // "Ghost"
    CHECK(all.bone_track == one.bone_track);
    CHECK(all.duration == one.duration && all.name == one.name);
    for (float t : {0.0f, 0.37f, 1.0f, 2.0f}) CHECK(same_local(one, all, pc.skel, t));

    // A group in front: "Point01" (no bone, broken format) and an "A1" track that must win over the main group's.
    c5m::FileInfo f = pc.anim;
    c5m::TrackGroup front;
    front.name = "Point01";
    c5m::TransformTrack p01 = f.track_groups[0].transform_tracks[0];
    p01.name = "Point01";
    p01.orientation.format = 19;      // refused by decode_curve, but on no bone of the skeleton
    front.transform_tracks.push_back(p01);
    c5m::TransformTrack a1 = f.track_groups[0].transform_tracks[0];   // Root's curves under A1's name
    a1.name = "A1";
    front.transform_tracks.push_back(a1);
    f.track_groups.push_back(front);
    f.animations[0].track_groups = {1, 0};
    c5m::BoundClip two;
    CHECK(c5m::bind_clip_all_groups(f, 0, pc.skel, two, &e));
    CHECK(two.unbound_tracks == 3);   // Point01, the main group's later A1, Ghost
    CHECK(two.bone_track[1] == 0);    // A1 bound first, from the front group
    std::vector<c5m::Mat4> lt, lr;
    c5m::sample_local(two, pc.skel, 0.5f, lt);
    c5m::sample_local(one, pc.skel, 0.5f, lr);
    CHECK(lt.size() == 5 && lr.size() == 5);
    if (lt.size() == 5 && lr.size() == 5) {
        bool a1_is_root = true, a2_same = true;
        for (int k = 0; k < 16; ++k) {
            a1_is_root = a1_is_root && lt[1][k] == lr[0][k];
            a2_same = a2_same && lt[2][k] == lr[2][k];
        }
        CHECK(a1_is_root);
        CHECK(a2_same);
    }
    // bind_clip (first group only) sees just the front group and refuses its format 19.
    c5m::BoundClip first;
    c5m::AnimError e1;
    CHECK(!c5m::bind_clip(f, 0, pc.skel, first, &e1));
    CHECK(e1.code == c5m::AnimErr::UnsupportedFormat);

    // Negative: a bound track's unsupported format refuses the clip as a whole, output cleared, message names it.
    c5m::FileInfo g = f;
    g.track_groups[0].transform_tracks[1].scale_shear.format = 19;   // the main group's A1 (unused: A1 is bound
    c5m::BoundClip ok2;                                               // from the front group), so still fine
    c5m::AnimError e2;
    CHECK(c5m::bind_clip_all_groups(g, 0, pc.skel, ok2, &e2));
    g.track_groups[0].transform_tracks[2].scale_shear.format = 19;   // the main group's A2: bound, refused
    c5m::BoundClip bad;
    CHECK(!c5m::bind_clip_all_groups(g, 0, pc.skel, bad, &e2));
    CHECK(e2.code == c5m::AnimErr::UnsupportedFormat);
    CHECK(e2.what.find("track A2") != std::string::npos);
    CHECK(bad.tracks.empty() && bad.bone_track.empty() && bad.name.empty());
    // Negative: no group at all, a group index out of range only, no such animation.
    c5m::FileInfo h = pc.anim;
    h.animations[0].track_groups.clear();
    c5m::AnimError e3;
    CHECK(!c5m::bind_clip_all_groups(h, 0, pc.skel, bad, &e3));
    CHECK(e3.code == c5m::AnimErr::NoTrackGroup);
    h.animations[0].track_groups = {7};
    c5m::AnimError e4;
    CHECK(!c5m::bind_clip_all_groups(h, 0, pc.skel, bad, &e4));
    CHECK(e4.code == c5m::AnimErr::NoTrackGroup);
    c5m::AnimError e5;
    CHECK(!c5m::bind_clip_all_groups(pc.anim, 3, pc.skel, bad, &e5));
    CHECK(e5.code == c5m::AnimErr::NoTrackGroup);
}

// Ticket 0909: eval_curve before 0909 (the padded knot vector copied on every call), kept here as the reference that the
// in-place reading must equal bit for bit (the same floats in the same operations).
void nlerp4_copy_ref(const float* a, const float* b, float t, float* out) {
    float bb[4] = {b[0], b[1], b[2], b[3]};
    if (a[0] * b[0] + a[1] * b[1] + a[2] * b[2] + a[3] * b[3] < 0)
        for (float& x : bb) x = -x;
    float q[4];
    for (int i = 0; i < 4; ++i) q[i] = a[i] + (bb[i] - a[i]) * t;
    float n = std::sqrt(q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3]);
    if (!(n > 0)) n = 1.0f;
    for (int i = 0; i < 4; ++i) out[i] = q[i] / n;
}

void eval_curve_copy_ref(const c5m::DecodedCurve& c, float t, bool quaternion, float* out) {
    const size_t n = c.knots.size(), k = c.degree, dim = c.dim;
    if (n == 0 || c.controls.size() < dim) {
        for (size_t j = 0; j < dim; ++j) out[j] = 0.0f;
        return;
    }
    if (n == 1 || n < k + 1 || k == 0) {
        for (size_t j = 0; j < dim; ++j) out[j] = c.controls[j];
    } else {
        if (t < 0) t = 0;
        if (t > c.knots[n - 1]) t = c.knots[n - 1];
        std::vector<float> tv(n + k + 1);
        const size_t len = n + k + 1;
        tv[0] = 0.0f;
        for (size_t j = 0; j < n; ++j) tv[j + 1] = c.knots[j];
        for (size_t j = 1; j <= k; ++j) tv[j] = 0.0f;
        for (size_t j = 0; j < k; ++j) tv[n + 1 + j] = c.knots[n - 1];
        size_t lo = k, hi = len - k - 1;
        while (lo < hi) {
            size_t mid = (lo + hi) / 2;
            if (tv[mid] <= t) lo = mid + 1;
            else hi = mid;
        }
        const size_t i = lo - 1;
        float d[4][9];
        for (size_t j = 0; j <= k; ++j)
            for (size_t m = 0; m < dim; ++m) d[j][m] = c.controls[(j + i - k) * dim + m];
        for (size_t r = 1; r <= k; ++r)
            for (size_t j = k; j >= r; --j) {
                const float den = tv[j + 1 + i - r] - tv[j + i - k];
                const float al = den != 0 ? (t - tv[j + i - k]) / den : (quaternion ? 1.0f : 0.0f);
                if (quaternion) {
                    nlerp4_copy_ref(d[j - 1], d[j], al, d[j]);
                } else {
                    for (size_t m = 0; m < dim; ++m) d[j][m] = d[j - 1][m] + (d[j][m] - d[j - 1][m]) * al;
                }
            }
        for (size_t m = 0; m < dim; ++m) out[m] = d[k][m];
    }
    if (quaternion && dim == 4) {
        float nn = std::sqrt(out[0] * out[0] + out[1] * out[1] + out[2] * out[2] + out[3] * out[3]);
        if (!(nn > 0)) {
            out[0] = out[1] = out[2] = 0.0f;
            out[3] = 1.0f;
        } else {
            for (int m = 0; m < 4; ++m) out[m] /= nn;
        }
    }
}

// Ticket 0909: the in-place knot reading equals the copying one bit for bit: degrees 0-3, 0-300 knots (past the old
// 264-value stack array too), repeated knots (zero spans), a first knot of 0 or one quantum, t below, inside, on the
// knots and past the end, dims 3, 4 (quaternion) and 9; and the short paths (no knots, too few controls). (A NaN t is
// not a case: clip_time and the pose checks give eval_curve finite times only; both versions read out of range there.)
void test_eval_curve_in_place_equals_copy() {
    uint32_t s = 0x0909u;
    const auto rnd = [&s]() -> float {
        s = s * 1664525u + 1013904223u;
        return (float)((s >> 8) & 0xFFFFFF) / 16777216.0f;
    };
    size_t compared = 0, differ = 0;
    const size_t sizes[] = {0, 1, 2, 3, 4, 5, 7, 16, 61, 180, 255, 256, 263, 264, 300};
    for (uint32_t deg = 0; deg <= 3; ++deg)
        for (size_t n : sizes)
            for (uint32_t dim : {3u, 4u, 9u})
                for (int variant = 0; variant < 3; ++variant) {
                    c5m::DecodedCurve c;
                    c.degree = deg;
                    c.dim = dim;
                    float kv = variant == 2 ? 0.0026f : 0.0f;
                    for (size_t i = 0; i < n; ++i) {
                        if (i > 0 && !(variant == 1 && rnd() < 0.3f)) kv += 0.001f + rnd() * 0.05f;   // variant 1: repeats
                        c.knots.push_back(i == 0 ? 0.0f : kv);
                    }
                    for (size_t i = 0; i < n * dim; ++i) c.controls.push_back(rnd() * 2.0f - 1.0f);
                    if (n == 3 && variant == 2) c.controls.resize(dim - 1);   // too few controls: zeros
                    const float end = n ? c.knots[n - 1] : 1.0f;
                    std::vector<float> ts = {-1.0f, 0.0f, end, end + 0.5f};
                    for (size_t i = 0; i < n; ++i) ts.push_back(c.knots[i]);
                    for (int i = 0; i < 64; ++i) ts.push_back(rnd() * end);
                    for (bool quat : {false, true}) {
                        if (quat && dim != 4) continue;
                        for (float t : ts) {
                            float a[9], b[9];
                            std::memset(a, 0xAB, sizeof a);
                            std::memset(b, 0xAB, sizeof b);
                            c5m::eval_curve(c, t, quat, a);
                            eval_curve_copy_ref(c, t, quat, b);
                            ++compared;
                            if (std::memcmp(a, b, sizeof a) != 0) ++differ;
                        }
                    }
                }
    std::printf("eval_curve in place against the copying reference: %zu evaluations, %zu differ\n", compared, differ);
    CHECK(compared > 20000);
    CHECK(differ == 0);
}

// Ticket 5211: every Granny curve format 0-18 decodes (Future Age for VP's Beyond Earth art uses 7 DaK8uC8u, and the
// pre-check ended the game on it). Synthetic curves with hand-chosen controls (no game data): the decoded knots and
// controls are the known ones; degree 0 is the first control; degree 1 passes through its controls at the knots and
// is linear between them; degrees 2 and 3 start at the first control and end at the last (clamped B-spline); a
// quaternion comes back normalised. Layouts as model-reader.md 6.2 describes them (LSLib's decoders).
float trunc_of(float f) {   // OneOverKnotScaleTrunc of an exactly representable scale: the float's high 16 bits
    uint32_t b;
    std::memcpy(&b, &f, 4);
    return (float)(b >> 16);
}

c5m::Curve dak_curve(uint32_t fmt, uint32_t deg, float inv, std::vector<double> scale_offsets, std::vector<double> kc) {
    c5m::Curve c;
    c.present = true;
    c.format = fmt;
    c.degree = deg;
    c.format_name = fmt == 6 ? "DaK16uC16u" : "DaK8uC8u";
    c.scalars.push_back({"OneOverKnotScaleTrunc", {trunc_of(inv)}});
    c.arrays.push_back(ref::make_array("ControlScaleOffsets", c5m::MemberType::Real32, scale_offsets));
    c.arrays.push_back(ref::make_array("KnotsControls", fmt == 6 ? c5m::MemberType::UInt16 : c5m::MemberType::UInt8, kc));
    return c;
}

bool decode_ok(const c5m::Curve& c, c5m::CurveSlot slot, c5m::DecodedCurve& d) {
    c5m::AnimError e;
    const bool ok = c5m::decode_curve(c, slot, d, &e);
    if (!ok) std::printf("  format %u: %s %s\n", c.format, c5m::anim_err_name(e.code), e.what.c_str());
    return ok;
}

bool vec_near(const float* a, std::vector<float> b, float tol) {
    for (size_t j = 0; j < b.size(); ++j)
        if (!(std::fabs(a[j] - b[j]) <= tol)) {
            std::printf("  comp %zu: %.9g vs %.9g\n", j, a[j], b[j]);
            return false;
        }
    return true;
}

void test_every_format_known_values() {
    float v[9];
    {   // 7 DaK8uC8u, position, degree 0-3: knot = byte / 127.5, control = byte * scale + offset (3 scales, 3 offsets)
        const std::vector<double> so = {0.5, 1.0, 2.0, -10.0, 0.0, 5.0};
        const std::vector<double> kc = {0, 51, 102, 255, 10, 20, 30, 40, 50, 60, 70, 80, 90, 100, 110, 120};
        const std::vector<std::vector<float>> P = {{-5, 20, 65}, {10, 50, 125}, {25, 80, 185}, {40, 110, 245}};
        for (uint32_t deg = 0; deg <= 3; ++deg) {
            c5m::DecodedCurve d;
            CHECK(decode_ok(dak_curve(7, deg, 127.5f, so, kc), c5m::CurveSlot::Position, d));
            CHECK(d.knots.size() == 4 && d.controls.size() == 12 && d.dim == 3 && d.degree == deg);
            if (d.knots.size() != 4 || d.controls.size() != 12) continue;
            CHECK(d.knots[0] == 0.0f && std::fabs(d.knots[1] - 0.4f) < 1e-6f && std::fabs(d.knots[2] - 0.8f) < 1e-6f &&
                  d.knots[3] == 2.0f);
            for (size_t i = 0; i < 4; ++i) CHECK(vec_near(&d.controls[3 * i], P[i], 1e-5f));
            c5m::eval_curve(d, 0.0f, false, v);
            CHECK(vec_near(v, P[0], 1e-4f));                       // every degree starts at the first control
            c5m::eval_curve(d, 2.0f, false, v);
            CHECK(vec_near(v, deg == 0 ? P[0] : P[3], 1e-4f));     // degree 0 stays P0; 1-3 end at the last control
            c5m::eval_curve(d, 9.0f, false, v);                    // past the end: clamped
            CHECK(vec_near(v, deg == 0 ? P[0] : P[3], 1e-4f));
            if (deg == 1) {   // through the controls at the knots, linear between
                c5m::eval_curve(d, 0.4f, false, v);
                CHECK(vec_near(v, P[1], 1e-4f));
                c5m::eval_curve(d, 1.4f, false, v);   // halfway from K2 = 0.8 to K3 = 2.0
                CHECK(vec_near(v, {32.5f, 95.0f, 215.0f}, 1e-3f));
            }
        }
    }
    {   // 6 DaK16uC16u, orientation (4 scales then 4 offsets), degree 1: word / 32767 - 1
        const double s = 1.0 / 32767.0;
        const std::vector<double> so = {s, s, s, s, -1, -1, -1, -1};
        // q0 = (0, 0, 0, 1), q1 = (0, 0, 1, 0): word 32767 -> 0, 65534 -> 1
        const std::vector<double> kc = {0, 32768, 32767, 32767, 32767, 65534, 32767, 32767, 65534, 32767};
        c5m::DecodedCurve d;
        CHECK(decode_ok(dak_curve(6, 1, 32768.0f, so, kc), c5m::CurveSlot::Orientation, d));
        CHECK(d.knots.size() == 2 && d.controls.size() == 8 && d.dim == 4);
        if (d.knots.size() == 2) {
            CHECK(d.knots[1] == 1.0f);
            c5m::eval_curve(d, 0.0f, true, v);
            CHECK(vec_near(v, {0, 0, 0, 1}, 1e-4f));
            c5m::eval_curve(d, 1.0f, true, v);
            CHECK(vec_near(v, {0, 0, 1, 0}, 1e-4f));
            c5m::eval_curve(d, 0.5f, true, v);   // nlerp halfway, normalised
            CHECK(vec_near(v, {0, 0, 0.70710677f, 0.70710677f}, 1e-4f));
        }
        // a control of length 0.5 comes back normalised (degree 0, one knot): (0, 0, 0, 0.5) -> (0, 0, 0, 1)
        c5m::DecodedCurve h;
        CHECK(decode_ok(dak_curve(6, 0, 32768.0f, so, {0, 32767, 32767, 32767, 49150}), c5m::CurveSlot::Orientation, h));
        c5m::eval_curve(h, 0.3f, true, v);
        CHECK(vec_near(v, {0, 0, 0, 1}, 1e-4f));
    }
    {   // 7 DaK8uC8u in the scale/shear slot (dim 9: 9 scales, 9 offsets), degree 1
        std::vector<double> so(18, 0.0);
        for (int j = 0; j < 9; ++j) so[j] = 0.01;
        std::vector<double> kc = {0, 255};
        for (int i = 0; i < 2; ++i)
            for (int j = 0; j < 9; ++j) kc.push_back((j % 4 == 0) ? 100 + 50 * i : 0);   // diagonal 1.0, then 1.5
        c5m::DecodedCurve d;
        CHECK(decode_ok(dak_curve(7, 1, 255.0f, so, kc), c5m::CurveSlot::ScaleShear, d));
        CHECK(d.controls.size() == 18);
        c5m::eval_curve(d, 0.0f, false, v);
        CHECK(vec_near(v, {1, 0, 0, 0, 1, 0, 0, 0, 1}, 1e-5f));
        c5m::eval_curve(d, 1.0f, false, v);
        CHECK(vec_near(v, {1.5f, 0, 0, 0, 1.5f, 0, 0, 0, 1.5f}, 1e-5f));
    }
    {   // 0 DaKeyframes32f: Dimension and n x dim float controls; knot i at i (LSLib DaKeyframes32f.cs)
        c5m::Curve c;
        c.present = true;
        c.format = 0;
        c.degree = 1;
        c.format_name = "DaKeyframes32f";
        c.scalars.push_back({"Dimension", {3.0f}});
        c.arrays.push_back(ref::make_array("Controls", c5m::MemberType::Real32, {1, 2, 3, 3, 6, 9, 5, 10, 15}));
        c5m::DecodedCurve d;
        CHECK(decode_ok(c, c5m::CurveSlot::Position, d));
        CHECK(d.knots.size() == 3 && d.controls.size() == 9);
        if (d.knots.size() == 3) {
            CHECK(d.knots[0] == 0.0f && d.knots[1] == 1.0f && d.knots[2] == 2.0f);
            c5m::eval_curve(d, 1.5f, false, v);
            CHECK(vec_near(v, {4, 8, 12}, 1e-5f));
        }
        expect_fail(c, c5m::CurveSlot::Orientation, c5m::AnimErr::DimensionMismatch);   // Dimension 3, slot 4
        c.arrays[0] = ref::make_array("Controls", c5m::MemberType::Real32, {1, 2, 3, 4});
        expect_fail(c, c5m::CurveSlot::Position, c5m::AnimErr::ArrayMismatch);         // 4 floats, dimension 3
    }
    // 12 / 14 D9I1K16uC16u / D9I1K8uC8u: one value per knot, a uniform scale on the diagonal
    for (uint32_t fmt : {12u, 14u}) {
        const bool big = fmt == 12;
        const c5m::MemberType mt = big ? c5m::MemberType::UInt16 : c5m::MemberType::UInt8;
        c5m::Curve c;
        c.present = true;
        c.format = fmt;
        c.degree = 1;
        c.format_name = big ? "D9I1K16uC16u" : "D9I1K8uC8u";
        c.scalars.push_back({"OneOverKnotScaleTrunc", {trunc_of(big ? 32768.0f : 128.0f)}});
        c.scalars.push_back({"ControlScale", {0.25f}});
        c.scalars.push_back({"ControlOffset", {0.5f}});
        c.arrays.push_back(ref::make_array("KnotsControls", mt, {0, big ? 32768.0 : 128.0, 2, 6}));
        c5m::DecodedCurve d;
        CHECK(decode_ok(c, c5m::CurveSlot::ScaleShear, d));
        CHECK(d.knots.size() == 2 && d.controls.size() == 18);
        c5m::eval_curve(d, 0.0f, false, v);
        CHECK(vec_near(v, {1, 0, 0, 0, 1, 0, 0, 0, 1}, 1e-6f));
        c5m::eval_curve(d, 0.5f, false, v);
        CHECK(vec_near(v, {1.5f, 0, 0, 0, 1.5f, 0, 0, 0, 1.5f}, 1e-5f));
        expect_fail(c, c5m::CurveSlot::Position, c5m::AnimErr::DimensionMismatch);
        c.arrays[0] = ref::make_array("KnotsControls", mt, {0, 1, 2});
        expect_fail(c, c5m::CurveSlot::ScaleShear, c5m::AnimErr::ArrayMismatch);
    }
    // 13 / 15 D9I3K16uC16u / D9I3K8uC8u: three values per knot, the diagonal
    for (uint32_t fmt : {13u, 15u}) {
        const bool big = fmt == 13;
        c5m::Curve c;
        c.present = true;
        c.format = fmt;
        c.degree = 0;
        c.format_name = big ? "D9I3K16uC16u" : "D9I3K8uC8u";
        c.scalars.push_back({"OneOverKnotScaleTrunc", {trunc_of(255.0f)}});
        c.scalars.push_back({"ControlScales", {1.0f, 0.5f, 0.25f}});
        c.scalars.push_back({"ControlOffsets", {0.0f, 1.0f, 2.0f}});
        c.arrays.push_back(ref::make_array("KnotsControls", big ? c5m::MemberType::UInt16 : c5m::MemberType::UInt8,
                                           {0, 2, 4, 8}));
        c5m::DecodedCurve d;
        CHECK(decode_ok(c, c5m::CurveSlot::ScaleShear, d));
        CHECK(d.knots.size() == 1 && d.controls.size() == 9);
        c5m::eval_curve(d, 0.0f, false, v);
        CHECK(vec_near(v, {2, 0, 0, 0, 3, 0, 0, 0, 4}, 1e-6f));
        expect_fail(c, c5m::CurveSlot::Orientation, c5m::AnimErr::DimensionMismatch);
    }
    {   // 16 D3I1K32fC32f: float knots, one float per knot scaled per component
        c5m::Curve c;
        c.present = true;
        c.format = 16;
        c.degree = 3;
        c.format_name = "D3I1K32fC32f";
        c.scalars.push_back({"Padding", {0.0f}});
        c.scalars.push_back({"ControlScales", {1.0f, 2.0f, -1.0f}});
        c.scalars.push_back({"ControlOffsets", {0.0f, 1.0f, 10.0f}});
        c.arrays.push_back(ref::make_array("KnotsControls", c5m::MemberType::Real32, {0, 0, 0.25, 0.5, 1.0, 0, 1, 2, 3, 4}));
        c5m::DecodedCurve d;
        CHECK(decode_ok(c, c5m::CurveSlot::Position, d));
        CHECK(d.knots.size() == 5 && d.controls.size() == 15);
        if (d.controls.size() == 15) CHECK(vec_near(&d.controls[6], {2, 5, 8}, 1e-6f));
        c5m::eval_curve(d, 0.0f, false, v);
        CHECK(vec_near(v, {0, 1, 10}, 1e-5f));
        c5m::eval_curve(d, 1.0f, false, v);
        CHECK(vec_near(v, {4, 9, 6}, 1e-5f));
        expect_fail(c, c5m::CurveSlot::Orientation, c5m::AnimErr::DimensionMismatch);
    }
    {   // the DaK formats' own failures: dimension, an odd scale/offset count, a length that is no (dim + 1) multiple,
        // the wrong element type, a zero knot scale, falling knots
        const std::vector<double> so = {0.5, 1.0, 2.0, -10.0, 0.0, 5.0};
        const std::vector<double> kc = {0, 255, 1, 2, 3, 4, 5, 6};
        expect_fail(dak_curve(7, 2, 127.5f, so, kc), c5m::CurveSlot::Orientation, c5m::AnimErr::DimensionMismatch);
        expect_fail(dak_curve(7, 2, 127.5f, {0.5, 1.0, 2.0, -10.0, 0.0}, kc), c5m::CurveSlot::Position,
                    c5m::AnimErr::ArrayMismatch);
        expect_fail(dak_curve(7, 2, 127.5f, so, {0, 255, 1, 2, 3, 4, 5}), c5m::CurveSlot::Position,
                    c5m::AnimErr::ArrayMismatch);
        expect_fail(dak_curve(6, 2, 127.5f, so, {}), c5m::CurveSlot::Position, c5m::AnimErr::ArrayMismatch);
        c5m::Curve c = dak_curve(7, 2, 127.5f, so, kc);
        c.arrays[1].type = c5m::MemberType::UInt16;   // words where the format has bytes
        expect_fail(c, c5m::CurveSlot::Position, c5m::AnimErr::MissingMember);
        expect_fail(dak_curve(7, 2, 0.0f, so, kc), c5m::CurveSlot::Position, c5m::AnimErr::NonFinite);
        expect_fail(dak_curve(7, 2, 127.5f, so, {255, 0, 1, 2, 3, 4, 5, 6}), c5m::CurveSlot::Position,
                    c5m::AnimErr::KnotsNotMonotonic);
    }
}

}  // namespace

int main() {
    test_eval_curve_in_place_equals_copy();
    test_curves_equal_reference();
    test_pose_equal_reference();
    test_negative_curves();
    test_every_format_known_values();
    test_negative_pose();
    test_clip_time();
    test_all_groups();
    std::printf("max |C++ - Python|: curves %.3g, skin rows %.3g, palette rows %.3g\n", g_max_curve_err, g_max_skin_err,
                g_max_pal_err);
    return t::finish();
}
