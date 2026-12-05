// render/tests/minimap/compare.cpp - c5r::minimap against step A's texture (the EXE's own minimap picture) of recorded
// states (ticket 5202; minimap-server.md section 3.5). Not a ctest test: the states exist only where the recordings are.
//
//   c5r_minimap_compare [STATE_FOLDER] [--state NAME] [--srgb 0|1] [--weight-bits N] [--min-equal PERCENT]
//                       [--diff-out FOLDER]
//
// STATE_FOLDER (else C5R_MINIMAP_STATES) holds what render/tests/minimap/mkstate.py wrote: per state NAME.c5mm (the
// inputs, file form C5MM) and NAME.ref (u32 width, u32 height, then RGBA8 rows: the stock panel's texels) and optionally
// NAME.mask (width x height bytes, 1 = compare, 0 = leave out, e.g. the mouse cursor or a popup). The seven textures
// come from the install at C5R_GAME_DIR. Prints per state the share of equal texels, the shares within 2 and 8 levels,
// and the unequal texels by the layer that drew them in the pass (found by drawing the same inputs again with one solid
// colour per texture), so that every cause has a count. Exit 0 compared (and every state at or above --min-equal),
// 1 below --min-equal or an error, 77 SKIP (no state folder or no game folder), 2 usage.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <string>
#include <vector>
#include <windows.h>
#include "c5r/gamefs/dds.h"
#include "c5r/gamefs/gamefiles.h"
#include "c5r/minimap/minimap.h"

using namespace c5r;
using namespace c5r::minimap;

namespace {

bool readFile(const std::string& p, std::vector<uint8_t>& out)
{
    FILE* f = std::fopen(p.c_str(), "rb");
    if (!f) return false;
    out.clear();
    uint8_t b[65536];
    size_t n;
    while ((n = std::fread(b, 1, sizeof b, f)) > 0) out.insert(out.end(), b, b + n);
    std::fclose(f);
    return true;
}

bool writeFile(const std::string& p, const std::vector<uint8_t>& d)
{
    FILE* f = std::fopen(p.c_str(), "wb");
    if (!f) return false;
    bool ok = std::fwrite(d.data(), 1, d.size(), f) == d.size();
    return std::fclose(f) == 0 && ok;
}

bool isDir(const std::string& p)
{
    DWORD a = GetFileAttributesW(gamefs::fromUtf8(p).c_str());
    return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY);
}

std::vector<std::string> states(const std::string& dir)
{
    std::vector<std::string> out;
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW(gamefs::fromUtf8(dir + "/*.c5mm").c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return out;
    do {
        std::string n = gamefs::toUtf8(fd.cFileName);
        out.push_back(n.substr(0, n.size() - 5));
    } while (FindNextFileW(h, &fd));
    FindClose(h);
    std::sort(out.begin(), out.end());
    return out;
}

// One solid colour per texture: the layer-id picture's palette. Index = Tex.
const uint8_t kSolid[kTexCount][3] = {{0, 0, 255}, {0, 255, 255}, {0, 255, 0}, {255, 255, 255}, {255, 0, 255},
                                      {255, 255, 0}, {255, 0, 0}};
const char* kLayerName[] = {"deep water", "coast / rivers", "land", "territory", "ice", "fog", "mountain sprite",
                            "clear (bars)", "dot / city / frame / blend edge"};

Textures solid()
{
    Textures t;
    for (int i = 0; i < kTexCount; ++i) {
        std::vector<uint8_t> px(4 * 4 * 4);
        for (size_t k = 0; k < px.size(); k += 4) {
            px[k] = kSolid[i][0]; px[k + 1] = kSolid[i][1]; px[k + 2] = kSolid[i][2]; px[k + 3] = 255;
        }
        t.t[i] = Textures::fromPixels(4, 4, px);
    }
    return t;
}

int layerOf(const uint8_t* p, bool territory)
{
    if (territory) return 3;
    for (int i = 0; i < kTexCount; ++i)
        if (p[0] == kSolid[i][0] && p[1] == kSolid[i][1] && p[2] == kSolid[i][2]) return i;
    if (p[0] == 0 && p[1] == 0 && p[2] == 0) return 7;
    return 8;
}

} // namespace

int main(int argc, char** argv)
{
    std::string dir, only, diffOut;
    bool srgb = true;
    int weightBits = -1;
    double minEqual = -1;
    for (int i = 1; i < argc; ++i) {
        std::string a = argv[i];
        if (a == "--state" && i + 1 < argc) only = argv[++i];
        else if (a == "--srgb" && i + 1 < argc) srgb = std::atoi(argv[++i]) != 0;
        else if (a == "--weight-bits" && i + 1 < argc) weightBits = std::atoi(argv[++i]);
        else if (a == "--min-equal" && i + 1 < argc) minEqual = std::atof(argv[++i]);
        else if (a == "--diff-out" && i + 1 < argc) diffOut = argv[++i];
        else if (a == "--dump-textures" && i + 1 < argc) {
            // ticket 5207 (the noise study, minimap-server.md 6): the seven DDS files as the install holds them, written
            // into a scratch folder (never committed, D83), with their format and mips printed. Needs C5R_GAME_DIR.
            std::string out = argv[++i];
            const char* gd = std::getenv("C5R_GAME_DIR");
            gamefs::GameFiles gfs;
            if (!gd || !gfs.open(gamefs::fromUtf8(gd)).ok()) { std::printf("FAIL: C5R_GAME_DIR\n"); return 1; }
            for (int t = 0; t < kTexCount; ++t) {
                std::vector<uint8_t> bytes;
                if (!gfs.read(textureFile((Tex)t), bytes).ok()) { std::printf("FAIL: %s\n", textureFile((Tex)t)); return 1; }
                gamefs::DdsImage img;
                Status ps = gamefs::parseDds(bytes.data(), bytes.size(), img);
                std::printf("%s: %u bytes, %s, %u x %u, %u mips\n", textureFile((Tex)t), (unsigned)bytes.size(),
                            ps.ok() ? gamefs::dxgiFormatName(img.format).c_str() : ps.str().c_str(), ps.ok() ? img.width : 0,
                            ps.ok() ? img.height : 0, ps.ok() ? img.mipLevels : 0);
                if (!writeFile(out + "/" + textureFile((Tex)t), bytes)) { std::printf("FAIL: write %s\n", out.c_str()); return 1; }
            }
            return 0;
        }
        else if (!a.empty() && a[0] != '-' && dir.empty()) dir = a;
        else { std::fprintf(stderr, "usage: c5r_minimap_compare [STATE_FOLDER] [--state NAME] [--srgb 0|1] [--weight-bits N] [--min-equal P] [--diff-out DIR]\n"); return 2; }
    }
    if (dir.empty()) { const char* e = std::getenv("C5R_MINIMAP_STATES"); if (e) dir = e; }
    if (dir.empty() || !isDir(dir)) {
        std::printf("SKIP: no state folder (argument or C5R_MINIMAP_STATES; make one with render/tests/minimap/mkstate.py)\n");
        return 77;
    }
    const char* g = std::getenv("C5R_GAME_DIR");
    if (!g || !isDir(g)) { std::printf("SKIP: C5R_GAME_DIR not set or missing (the Minimap textures)\n"); return 77; }
    gamefs::GameFiles fs;
    Status s = fs.open(gamefs::fromUtf8(g));
    if (!s.ok()) { std::printf("FAIL: game files: %s\n", s.str().c_str()); return 1; }
    Textures tex;
    s = tex.load(fs);
    if (!s.ok()) { std::printf("FAIL: textures: %s\n", s.str().c_str()); return 1; }
    Options opt;
    opt.srgbTextures = srgb;
    if (weightBits >= 0) opt.filterWeightBits = weightBits;
    std::vector<std::string> names = states(dir);
    if (names.empty()) { std::printf("SKIP: no *.c5mm in %s\n", dir.c_str()); return 77; }
    int rc = 0, compared = 0;
    // FR2 over the states in name order with one pass object: states that share their base inputs (the huge save's
    // three camera records) recompose only the frame; each picture must equal a fresh full draw of the same inputs.
    Minimap seqmm;
    bool seqOk = true;
    s = seqmm.init(tex, opt);
    if (!s.ok()) { std::printf("FAIL: init: %s\n", s.str().c_str()); return 1; }
    for (const std::string& n : names) {
        if (!only.empty() && n != only) continue;
        Inputs in;
        s = readInputs(dir + "/" + n + ".c5mm", in);
        if (!s.ok()) { std::printf("FAIL %s: inputs: %s\n", n.c_str(), s.str().c_str()); rc = 1; continue; }
        std::vector<uint8_t> ref, mask;
        if (!readFile(dir + "/" + n + ".ref", ref) || ref.size() < 8) { std::printf("FAIL %s: no .ref\n", n.c_str()); rc = 1; continue; }
        uint32_t rw, rh;
        std::memcpy(&rw, &ref[0], 4);
        std::memcpy(&rh, &ref[4], 4);
        if ((int)rw != in.panel.width || (int)rh != in.panel.height || ref.size() != 8 + (size_t)rw * rh * 4) {
            std::printf("FAIL %s: .ref is %u x %u (%zu bytes), the panel %d x %d\n", n.c_str(), rw, rh, ref.size(),
                        in.panel.width, in.panel.height);
            rc = 1;
            continue;
        }
        bool haveMask = readFile(dir + "/" + n + ".mask", mask) && mask.size() == (size_t)rw * rh;
        Minimap mm, ids;
        s = mm.init(tex, opt);
        if (s.ok()) s = mm.update(in);
        if (s.ok()) s = seqmm.update(in);
        if (s.ok() && seqmm.rgba() != mm.rgba()) {
            std::printf("FAIL %s: the FR2 picture (cached base + frame) differs from a fresh full draw\n", n.c_str());
            seqOk = false;
            rc = 1;
        }
        if (s.ok()) s = ids.init(solid(), opt);
        // the layer-id picture: no frame (it would hide the layer under it) and no dots
        Inputs plain = in;
        plain.frame.views = 0;
        for (int k = 0; k < kMaxPlayers; ++k) { plain.colours[k].b[0] = plain.colours[k].b[1] = plain.colours[k].b[2] = 255; }
        if (s.ok()) s = ids.update(plain);
        if (!s.ok()) { std::printf("FAIL %s: draw: %s\n", n.c_str(), s.str().c_str()); rc = 1; continue; }
        // territory texels in the id picture are white (every colour B white over the white culture texture)
        const uint8_t* R = &ref[8];
        const std::vector<uint8_t>& P = mm.rgba();
        const std::vector<uint8_t>& I = ids.rgba();
        size_t total = 0, eq = 0, w2 = 0, w8 = 0;
        size_t byLayer[9] = {}, neLayer[9] = {}, ne8Layer[9] = {};
        double sumAbs = 0;
        std::vector<uint8_t> diff(8 + (size_t)rw * rh * 4, 0);
        std::memcpy(&diff[0], &rw, 4);
        std::memcpy(&diff[4], &rh, 4);
        for (size_t i = 0; i < (size_t)rw * rh; ++i) {
            if (haveMask && !mask[i]) continue;
            ++total;
            int m = 0;
            for (int k = 0; k < 3; ++k) m = std::max(m, std::abs((int)P[4 * i + k] - (int)R[4 * i + k]));
            sumAbs += m;
            int L = layerOf(&I[4 * i], false);
            ++byLayer[L];
            if (m == 0) ++eq; else ++neLayer[L];
            if (m <= 2) ++w2;
            if (m <= 8) ++w8; else ++ne8Layer[L];
            uint8_t v = (uint8_t)std::min(255, m * 8);
            diff[8 + 4 * i] = v; diff[8 + 4 * i + 1] = v; diff[8 + 4 * i + 2] = v; diff[8 + 4 * i + 3] = 255;
        }
        ++compared;
        double pe = total ? 100.0 * eq / total : 0;
        std::printf("STATE %s: %zu texels compared%s; equal %zu (%.2f %%), within 2 levels %zu (%.2f %%), within 8 %zu "
                    "(%.2f %%), mean max-channel difference %.2f (srgb %d)\n",
                    n.c_str(), total, haveMask ? " (mask)" : "", eq, pe, w2, total ? 100.0 * w2 / total : 0, w8,
                    total ? 100.0 * w8 / total : 0, total ? sumAbs / total : 0, srgb ? 1 : 0);
        for (int L = 0; L < 9; ++L)
            if (byLayer[L])
                std::printf("  layer %-32s %6zu texels, unequal %6zu, beyond 8 levels %6zu\n", kLayerName[L], byLayer[L],
                            neLayer[L], ne8Layer[L]);
        if (!diffOut.empty()) {
            writeFile(diffOut + "/" + n + ".server.rgba", [&] {
                std::vector<uint8_t> o(8);
                std::memcpy(&o[0], &rw, 4);
                std::memcpy(&o[4], &rh, 4);
                o.insert(o.end(), P.begin(), P.end());
                return o;
            }());
            writeFile(diffOut + "/" + n + ".diff.rgba", diff);
            writeFile(diffOut + "/" + n + ".ids.rgba", [&] {
                std::vector<uint8_t> o(8);
                std::memcpy(&o[0], &rw, 4);
                std::memcpy(&o[4], &rh, 4);
                o.insert(o.end(), I.begin(), I.end());
                return o;
            }());
        }
        if (minEqual >= 0 && pe < minEqual) { std::printf("  BELOW --min-equal %.2f\n", minEqual); rc = 1; }
    }
    if (!compared) { std::printf("SKIP: no state named %s\n", only.c_str()); return 77; }
    std::printf("FR2: %s; every picture equal to a fresh full draw: %s\n", seqmm.statsLine().c_str(), seqOk ? "yes" : "NO");
    std::printf("RESULT: %d state(s) compared%s\n", compared, rc ? ", FAILED" : "");
    return rc;
}
