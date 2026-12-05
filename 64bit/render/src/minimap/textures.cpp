// render/src/minimap/textures.cpp - the seven Minimap textures read from the player's install and decoded to RGBA8
// mips for the CPU raster (ticket 5202; minimap-server.md 2.1). Nothing of the files is kept on disk or committed (D83).
#include "c5r/minimap/minimap.h"

#include <algorithm>
#include <cstring>
#include "c5r/gamefs/dds.h"
#include "c5r/gamefs/gamefiles.h"

namespace c5r { namespace minimap {

const char* textureFile(Tex t)
{
    switch (t) {
    case kTexWater: return "minimapwater.dds";
    case kTexShallow: return "minimapshallowwater.dds";
    case kTexGrass: return "minimapgrass.dds";
    case kTexCulture: return "minimapculture.dds";
    case kTexIce: return "minimapice.dds";
    case kTexFog: return "minimapfog.dds";
    case kTexMountain: return "minimapmountain.dds";
    default: return "";
    }
}

namespace {

void rgb565(uint16_t c, uint8_t out[3])
{
    out[0] = (uint8_t)(((c >> 11) & 31) * 255 / 31);
    out[1] = (uint8_t)(((c >> 5) & 63) * 255 / 63);
    out[2] = (uint8_t)((c & 31) * 255 / 31);
}

// One BC1 colour block into a 4 x 4 RGBA tile (16 x 4 bytes); alpha1 = the 3-colour mode's transparent black.
void bc1Block(const uint8_t* b, uint8_t tile[64], bool forceFour)
{
    uint16_t c0 = (uint16_t)(b[0] | b[1] << 8), c1 = (uint16_t)(b[2] | b[3] << 8);
    uint8_t pal[4][4];
    rgb565(c0, pal[0]);
    rgb565(c1, pal[1]);
    pal[0][3] = pal[1][3] = 255;
    if (c0 > c1 || forceFour) {
        for (int k = 0; k < 3; ++k) {
            pal[2][k] = (uint8_t)((2 * pal[0][k] + pal[1][k] + 1) / 3);
            pal[3][k] = (uint8_t)((pal[0][k] + 2 * pal[1][k] + 1) / 3);
        }
        pal[2][3] = pal[3][3] = 255;
    } else {
        for (int k = 0; k < 3; ++k) pal[2][k] = (uint8_t)((pal[0][k] + pal[1][k]) / 2);
        pal[2][3] = 255;
        pal[3][0] = pal[3][1] = pal[3][2] = pal[3][3] = 0;
    }
    uint32_t bits = (uint32_t)b[4] | (uint32_t)b[5] << 8 | (uint32_t)b[6] << 16 | (uint32_t)b[7] << 24;
    for (int i = 0; i < 16; ++i) std::memcpy(tile + 4 * i, pal[(bits >> (2 * i)) & 3], 4);
}

void bc3Alpha(const uint8_t* b, uint8_t tile[64])
{
    uint8_t a[8];
    a[0] = b[0];
    a[1] = b[1];
    if (a[0] > a[1]) {
        for (int i = 1; i < 7; ++i) a[i + 1] = (uint8_t)(((7 - i) * a[0] + i * a[1] + 3) / 7);
    } else {
        for (int i = 1; i < 5; ++i) a[i + 1] = (uint8_t)(((5 - i) * a[0] + i * a[1] + 2) / 5);
        a[6] = 0;
        a[7] = 255;
    }
    uint64_t bits = 0;
    for (int i = 0; i < 6; ++i) bits |= (uint64_t)b[2 + i] << (8 * i);
    for (int i = 0; i < 16; ++i) tile[4 * i + 3] = a[(bits >> (3 * i)) & 7];
}

Status decodeLevel(DXGI_FORMAT f, const uint8_t* src, const gamefs::DdsSubresource& s, Image& out)
{
    out.w = (int)s.width;
    out.h = (int)s.height;
    out.rgba.assign((size_t)out.w * out.h * 4, 0);
    const uint8_t* p = src + s.offset;
    switch (f) {
    case DXGI_FORMAT_B8G8R8A8_UNORM:
    case DXGI_FORMAT_B8G8R8X8_UNORM:
    case DXGI_FORMAT_R8G8B8A8_UNORM:
        for (int y = 0; y < out.h; ++y)
            for (int x = 0; x < out.w; ++x) {
                const uint8_t* q = p + (size_t)y * s.rowPitch + 4 * x;
                uint8_t* o = &out.rgba[4 * ((size_t)y * out.w + x)];
                bool bgr = f != DXGI_FORMAT_R8G8B8A8_UNORM;
                o[0] = bgr ? q[2] : q[0];
                o[1] = q[1];
                o[2] = bgr ? q[0] : q[2];
                o[3] = f == DXGI_FORMAT_B8G8R8X8_UNORM ? 255 : q[3];
            }
        return Status::Ok();
    case DXGI_FORMAT_BC1_UNORM:
    case DXGI_FORMAT_BC2_UNORM:
    case DXGI_FORMAT_BC3_UNORM: {
        const int bs = f == DXGI_FORMAT_BC1_UNORM ? 8 : 16;
        int bw = (out.w + 3) / 4, bh = (out.h + 3) / 4;
        for (int by = 0; by < bh; ++by)
            for (int bx = 0; bx < bw; ++bx) {
                const uint8_t* b = p + (size_t)by * s.rowPitch + (size_t)bx * bs;
                uint8_t tile[64];
                if (f == DXGI_FORMAT_BC1_UNORM) {
                    bc1Block(b, tile, false);
                } else {
                    bc1Block(b + 8, tile, true);
                    if (f == DXGI_FORMAT_BC2_UNORM) {
                        for (int i = 0; i < 16; ++i) {
                            uint8_t n = (uint8_t)((b[i / 2] >> (4 * (i & 1))) & 15);
                            tile[4 * i + 3] = (uint8_t)(n * 17);
                        }
                    } else {
                        bc3Alpha(b, tile);
                    }
                }
                for (int i = 0; i < 16; ++i) {
                    int x = bx * 4 + (i & 3), y = by * 4 + (i >> 2);
                    if (x < out.w && y < out.h) std::memcpy(&out.rgba[4 * ((size_t)y * out.w + x)], tile + 4 * i, 4);
                }
            }
        return Status::Ok();
    }
    default:
        return Status::fail(Err::Unsupported, "DDS format " + gamefs::dxgiFormatName(f) + " is not decoded by c5r::minimap");
    }
}

} // namespace

Status decodeDds(const uint8_t* data, size_t size, Texture& out)
{
    gamefs::DdsImage img;
    C5R_TRY(gamefs::parseDds(data, size, img));
    if (img.dim != gamefs::DdsDim::Tex2D || img.cube || img.arraySize != 1)
        return Status::fail(Err::Unsupported, "DDS: not a single 2D texture");
    Texture t;
    for (uint32_t m = 0; m < img.mipLevels; ++m) {
        Image im;
        C5R_TRY(decodeLevel(img.format, img.pixels(), img.subresources[m], im));
        t.mips.push_back(std::move(im));
    }
    out = std::move(t);
    return Status::Ok();
}

Texture Textures::fromPixels(int w, int h, const std::vector<uint8_t>& rgba)
{
    Texture t;
    Image im;
    im.w = w;
    im.h = h;
    im.rgba = rgba;
    t.mips.push_back(im);
    while (t.mips.back().w > 1 || t.mips.back().h > 1) {
        const Image& a = t.mips.back();
        Image b;
        b.w = a.w > 1 ? a.w / 2 : 1;
        b.h = a.h > 1 ? a.h / 2 : 1;
        b.rgba.resize((size_t)b.w * b.h * 4);
        for (int y = 0; y < b.h; ++y)
            for (int x = 0; x < b.w; ++x)
                for (int k = 0; k < 4; ++k) {
                    int sum = 0;
                    for (int j = 0; j < 2; ++j)
                        for (int i = 0; i < 2; ++i) {
                            int sx = std::min(a.w - 1, 2 * x + i), sy = std::min(a.h - 1, 2 * y + j);
                            sum += a.rgba[4 * ((size_t)sy * a.w + sx) + k];
                        }
                    b.rgba[4 * ((size_t)y * b.w + x) + k] = (uint8_t)((sum + 2) / 4);
                }
        t.mips.push_back(std::move(b));
    }
    return t;
}

Status Textures::load(const gamefs::GameFiles& fs)
{
    for (int i = 0; i < kTexCount; ++i) {
        const char* name = textureFile((Tex)i);
        std::vector<uint8_t> bytes;
        Status s = fs.read(name, bytes);
        if (!s.ok()) return Status::fail(Err::NotFound, std::string(name) + ": " + s.str());
        s = decodeDds(bytes.data(), bytes.size(), t[i]);
        if (!s.ok()) return Status::fail(s.code, std::string(name) + ": " + s.str());
    }
    return Status::Ok();
}

}} // namespace c5r::minimap
