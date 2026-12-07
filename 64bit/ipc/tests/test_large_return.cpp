// tests/test_large_return.cpp - ticket 5248 (fork #59): a 21 MB stream-out RETURN on a fragmented 32-bit address space.
// One channel in one process (client = the proxy in the EXE, server = the x64 server), as test_channel.cpp builds it.
// The server's method M_WRITE answers like the server's SrvRt::StreamOutRet: with push token 0 the whole body in the
// RETURN (the path before 5248), else (body above vpw::StreamPush::kPushMin) the body pushed in pieces of at most
// kPushPiece through nested M_PUSH calls (vpw::kRtE_StreamWrite in the product), then a RETURN of the rest and the
// pushed count. The client's side is ProxyRt::StreamOutArg / ServeStreamWrite / StreamOutRet's shape over the shared
// vp_stream_push.h: a Table of tokens and a sink that checks every byte as it arrives, in kWritePiece pieces.
// The fragmentation stand-in (x86 only) reserves 64 KiB every 8 MiB of the free address space, so no free block of
// 8 MiB or more is left; the bodies the server sends are made before the cut (in the product they live in the x64
// server). Cases: the RETURN path fails under the cut (the channel cannot assemble 21,360,124 bytes: the fork #59 fault,
// failing first), the push path passes under the cut with no CHUNK at all, and both paths give the same bytes in the
// same WriteIt pieces at every size without the cut. Argument "canary" makes a heap-buffer-overflow on purpose (the ASan
// build's check that ASan is active; ipc/tests/asan_large_return.py).
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <vector>

#include "check.h"
#include "internal.h"
#include "../../proxy/include/vp_stream_push.h"

using namespace vpipc;
namespace sp = vpw::StreamPush;

#ifdef _MSC_VER
#pragma warning(disable : 4324)  // ChannelDesc is alignas(64)
#endif

namespace {

const uint32_t kBig = 21360124u;  // fork #59's map body (cut-saves.md 1a)
enum { M_WRITE = 1, M_PUSH, M_QUIT };

inline uint8_t body_byte(uint32_t k, uint32_t i) { return (uint8_t)(((i * 2654435761u) >> 13) ^ (k * 37u) ^ (i >> 16)); }

// ---- the client's engine stream: checks each byte, records the WriteIt pieces ----
struct Sink {
    uint32_t k, pos, bad, writes;
    uint32_t pieceHash;  // FNV over the WriteIt sizes: the same sequence on both paths
    void init(uint32_t key) {
        k = key;
        pos = bad = writes = 0;
        pieceHash = 2166136261u;
    }
    void write_it(const uint8_t* p, uint32_t n) {
        for (uint32_t i = 0; i < n; ++i)
            if (p[i] != body_byte(k, pos + i)) ++bad;
        pos += n;
        ++writes;
        pieceHash = (pieceHash ^ n) * 16777619u;
    }
};
struct WriteFn {  // ProxyRt: the engine stream's WriteIt in kWritePiece pieces
    Sink* s;
    bool operator()(const uint8_t* p, uint32_t n) {
        s->write_it(p, n);
        return true;
    }
};
void write_pieces(Sink& s, const uint8_t* p, uint32_t n) {
    WriteFn f = {&s};
    sp::ForEachPiece(p, n, sp::kWritePiece, f);
}

// ---- shared state ----
// A body the server sends. The fragmented tests take theirs from VirtualAlloc, never from the CRT heap: a heap that once
// held a 21 MB block may keep address space for it (seen in the VC9 msvcr90 tree, 2026-12-05: after the equality test
// malloc(21,360,124) still succeeded under the cut), which would make the stand-in void.
struct Body {
    const uint8_t* p;
    uint32_t n;
};
struct Ctx {
    volatile LONG quit;
    sp::Table<Sink> table;  // client side (the proxy's g_pushStreams)
    uint32_t pushCalls, badPushes;
    // server side: the bodies, made before the cut
    const Body* bodies;
    uint32_t nBodies;
    bool forceOld;  // answer every body in the RETURN (the path before 5248), whatever the token
    uint8_t* retBuf;  // the RETURN's bytes for the old path under the cut (no allocation in the handler)
    uint32_t retCap;
    Ctx() : quit(0), pushCalls(0), badPushes(0), bodies(nullptr), nBodies(0), forceOld(false), retBuf(nullptr), retCap(0) {}
};

struct PushFn {  // server: one nested M_PUSH per piece (SrvRt::StreamOutRet's loop)
    Channel* ch;
    uint32_t token;
    bool operator()(const uint8_t* p, uint32_t n) {
        Writer& w = ch->begin_call(M_PUSH);
        w.u32(token);
        w.bytes(p, n);
        Reader r;
        return ch->end_call(r) == Status::Ok;
    }
};

void on_call(void* vctx, Channel& ch, uint32_t method, Reader& args, Writer& ret) {
    Ctx* ctx = (Ctx*)vctx;
    switch (method) {
    case M_WRITE: {  // server side: args u32 body index, u32 push token
        const uint32_t k = args.u32(), token = args.u32();
        if (k >= ctx->nBodies) {
            ch.set_return_status(kRetHandlerError);
            ret.str("no such body");
            break;
        }
        const uint32_t n = ctx->bodies[k].n;
        const uint8_t* p = n ? ctx->bodies[k].p : nullptr;
        if (ctx->forceOld && ctx->retBuf) {
            // the old path without an allocation in this process: the RETURN is written into a buffer made before the cut
            ret.reset(ctx->retBuf, ctx->retCap, false);
        }
        uint32_t pushed = 0;
        if (!ctx->forceOld && token && n > sp::kPushMin) {
            PushFn f = {&ch, token};
            pushed = sp::ForEachPiece(p, n, sp::kPushPiece, f);
        }
        ret.bytes(p ? p + pushed : nullptr, n - pushed);
        ret.u32(pushed);
        break;
    }
    case M_PUSH: {  // client side: ServeStreamWrite
        const uint32_t token = args.u32();
        uint32_t n = 0;
        const uint8_t* p = args.bytes(&n);
        Sink* s = ctx->table.Find(token);
        ++ctx->pushCalls;
        if (!args.ok() || !s) {
            ++ctx->badPushes;
            ch.set_return_status(kRetHandlerError);
            ret.str("bad token");
            break;
        }
        write_pieces(*s, p, n);
        ctx->table.Add(token, n);
        break;
    }
    case M_QUIT: _InterlockedExchange(&ctx->quit, 1); break;
    default: ch.set_return_status(kRetUnknownMethod); break;
    }
}

struct Pair {
    uint8_t* mem;
    ChannelBlock* block;
    ChannelDesc desc;
    HANDLE evC, evS;
    ChannelImpl* ci;
    ChannelImpl* si;
    Ctx cctx, sctx;
    Pair() {
        const uint32_t dataBytes = 256 * 1024, ringBytes = 64 * 1024;  // the product's defaults
        mem = (uint8_t*)VirtualAlloc(nullptr, channel_block_bytes(dataBytes, ringBytes), MEM_RESERVE | MEM_COMMIT,
                                     PAGE_READWRITE);
        block = (ChannelBlock*)mem;
        memset(&desc, 0, sizeof(desc));
        desc.initiator = kInitiatorClient;
        desc.dataBytes = dataBytes;
        desc.ringBytes = ringBytes;
        strcpy_s(desc.name, sizeof(desc.name), "test");
        evC = CreateEventW(nullptr, FALSE, FALSE, nullptr);
        evS = CreateEventW(nullptr, FALSE, FALSE, nullptr);
        channel_reset_shared(block, desc);
        ci = make(Side::Client);
        si = make(Side::Server);
        c().set_handlers(&on_call, nullptr, &cctx);
        s().set_handlers(&on_call, nullptr, &sctx);
    }
    ChannelImpl* make(Side side) {
        ChannelEnv env;
        env.side = side;
        env.block = block;
        env.desc = desc;
        env.data = mem + sizeof(ChannelBlock);
        env.ringC2S = env.data + desc.dataBytes;
        env.ringS2C = env.ringC2S + desc.ringBytes;
        bool client = side == Side::Client;
        env.wait.mySleeping = client ? &block->clientCtl.sleeping : &block->serverCtl.sleeping;
        env.wait.peerSleeping = client ? &block->serverCtl.sleeping : &block->clientCtl.sleeping;
        env.wait.myEvent = client ? evC : evS;
        env.wait.peerEvent = client ? evS : evC;
        return channel_create(env);
    }
    // After a broken channel the server thread may wait for ever (a CHUNK_ACK that never comes): `leak` keeps the
    // memory and the channels alive (the thread was terminated, nothing may touch them again).
    void destroy(bool leak) {
        if (leak) return;
        channel_destroy(ci);
        channel_destroy(si);
        CloseHandle(evC);
        CloseHandle(evS);
        VirtualFree(mem, 0, MEM_RELEASE);
    }
    Channel& c() { return channel_public(ci); }
    Channel& s() { return channel_public(si); }
};

struct Server {
    Channel* ch;
    Ctx* ctx;
    HANDLE th;
    static DWORD WINAPI main(void* p) {
        Server* s = (Server*)p;
        while (!s->ctx->quit) {
            Status st = s->ch->serve(100);
            if (st != Status::Ok && st != Status::Timeout) break;
        }
        return 0;
    }
    Server(Channel& c, Ctx& x) : ch(&c), ctx(&x), th(nullptr) { th = CreateThread(nullptr, 0, &Server::main, this, 0, nullptr); }
    bool stop(Channel& client) {
        client.begin_call(M_QUIT);
        Reader r;
        Status s = client.end_call(r);
        bool ok = WaitForSingleObject(th, 10000) == WAIT_OBJECT_0;
        CloseHandle(th);
        th = nullptr;
        return ok && s == Status::Ok;
    }
    void kill() {  // the channel is broken: the thread waits for a message that never comes
        if (!th) return;
        _InterlockedExchange(&ctx->quit, 1);
        if (WaitForSingleObject(th, 500) != WAIT_OBJECT_0) TerminateThread(th, 1);
        WaitForSingleObject(th, 5000);
        CloseHandle(th);
        th = nullptr;
    }
};

// The client's call of the k-th body, as the generated caller + ProxyRt::StreamOutArg / StreamOutRet do it.
struct WriteResult {
    Status st;
    uint32_t pushed, counted, pieces;
    bool ok;
};
WriteResult call_write(Pair& p, uint32_t k, bool push, Sink& sink) {
    WriteResult res;
    memset(&res, 0, sizeof(res));
    sink.init(k);
    Channel& c = p.c();
    Writer& w = c.begin_call(M_WRITE);
    w.u32(k);
    w.u32(push ? p.cctx.table.Open(&sink) : 0u);
    Reader r;
    res.st = c.end_call(r);
    if (res.st != Status::Ok) return res;
    uint32_t n = 0;
    const uint8_t* q = r.bytes(&n);
    res.pushed = r.u32();
    if (q && n) write_pieces(sink, q, n);
    p.cctx.table.Close(&sink, &res.counted, &res.pieces);
    res.ok = r.ok() && res.pushed == res.counted;
    return res;
}

// ---- the stand-in ----
std::vector<void*> g_guards;
const uint32_t kStride = 8u << 20;

size_t largest_free() {
    SYSTEM_INFO si;
    GetSystemInfo(&si);
    const char* a = (const char*)si.lpMinimumApplicationAddress;
    const char* end = (const char*)si.lpMaximumApplicationAddress;
    size_t best = 0;
    MEMORY_BASIC_INFORMATION mbi;
    while (a < end && VirtualQuery(a, &mbi, sizeof(mbi)) == sizeof(mbi)) {
        if (mbi.State == MEM_FREE && mbi.RegionSize > best) best = mbi.RegionSize;
        const char* next = (const char*)mbi.BaseAddress + mbi.RegionSize;
        if (next <= a) break;
        a = next;
    }
    return best;
}

void fragment() {
    SYSTEM_INFO si;
    GetSystemInfo(&si);
    const char* a = (const char*)si.lpMinimumApplicationAddress;
    const char* end = (const char*)si.lpMaximumApplicationAddress;
    g_guards.reserve(1024);
    MEMORY_BASIC_INFORMATION mbi;
    while (a < end && VirtualQuery(a, &mbi, sizeof(mbi)) == sizeof(mbi)) {
        const char* base = (const char*)mbi.BaseAddress;
        const char* next = base + mbi.RegionSize;
        if (mbi.State == MEM_FREE) {
            const size_t s = ((size_t)base + 0xFFFFu) & ~(size_t)0xFFFFu;
            for (size_t g = s + kStride - 0x10000u; g > s && g + 0x10000u <= (size_t)next; g += kStride) {
                void* r = VirtualAlloc((void*)g, 0x10000u, MEM_RESERVE, PAGE_NOACCESS);
                if (r && g_guards.size() < g_guards.capacity()) g_guards.push_back(r);
                if (g + kStride < g) break;
            }
        }
        if (next <= a) break;
        a = next;
    }
}

// Cuts the space and checks that a block of kBig bytes can no longer be had from the CRT (else the stand-in is void).
bool cut_holds() {
    fragment();
    const size_t largest = largest_free();
    void* probe = malloc(kBig);
    MEMORY_BASIC_INFORMATION mbi;
    memset(&mbi, 0, sizeof(mbi));
    if (probe) VirtualQuery(probe, &mbi, sizeof(mbi));
    printf("  cut: %u guards, largest free block %u bytes, malloc(%u) %s", (unsigned)g_guards.size(), (unsigned)largest,
           kBig, probe ? "succeeded (stand-in void)" : "failed");
    if (probe)
        printf(" at %p (allocation base %p, region %u bytes, state 0x%x, type 0x%x)", probe, mbi.AllocationBase,
               (unsigned)mbi.RegionSize, (unsigned)mbi.State, (unsigned)mbi.Type);
    printf("\n");
    const bool ok = probe == nullptr && largest < kBig;
    free(probe);
    CHECK(ok);
    return ok;
}

void unfragment() {
    for (size_t i = 0; i < g_guards.size(); ++i) VirtualFree(g_guards[i], 0, MEM_RELEASE);
    g_guards.clear();
}

uint8_t* make_body(uint32_t k, uint32_t n) {  // VirtualAlloc'd (see Body); free with free_body
    uint8_t* b = (uint8_t*)VirtualAlloc(nullptr, n ? n : 1u, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    if (b)
        for (uint32_t i = 0; i < n; ++i) b[i] = body_byte(k, i);
    return b;
}
void free_body(const uint8_t* b) {
    if (b) VirtualFree((void*)b, 0, MEM_RELEASE);
}

}  // namespace

// ---------------------------------------------------------------------------------------------------------
// tests
// ---------------------------------------------------------------------------------------------------------
TEST(table_tokens) {
    sp::Table<Sink> t;
    Sink a, b;
    const uint32_t ta = t.Open(&a), tb = t.Open(&b);
    CHECK(ta != 0 && tb != 0 && ta != tb);
    CHECK(t.Find(ta) == &a && t.Find(tb) == &b && t.Find(0) == nullptr && t.Find(tb + 1) == nullptr);
    CHECK(t.Add(ta, 10) && t.Add(ta, 5) && !t.Add(tb + 1, 1) && !t.Add(0, 1));
    uint32_t bytes = 0, pieces = 0;
    CHECK(t.Close(&a, &bytes, &pieces) && bytes == 15 && pieces == 2);
    CHECK(t.Find(ta) == nullptr && !t.Add(ta, 1));
    CHECK(!t.Close(&a, &bytes, &pieces) && bytes == 0);
    // a token left open (its call failed) is overwritten kSlots tokens later; a stale lookup finds nothing
    for (int i = 0; i < sp::Table<Sink>::kSlots; ++i) t.Open(&a);
    CHECK(t.Find(tb) == nullptr);
    CHECK_EQ(t.OpenCount(), (uint32_t)sp::Table<Sink>::kSlots);
    // Close takes the newest token of a stream
    const uint32_t t1 = t.Open(&b), t2 = t.Open(&b);
    CHECK(t.Add(t1, 1) && t.Add(t2, 2));
    CHECK(t.Close(&b, &bytes, &pieces) && bytes == 2);
    CHECK(t.Close(&b, &bytes, &pieces) && bytes == 1);
    // pieces: a multiple of the write piece, and with its 8-byte header inside the default data area
    CHECK(sp::kPushPiece % sp::kWritePiece == 0 && sp::kPushPiece + 8u <= 256u * 1024u && sp::kPushMin < sp::kPushPiece);
}

#if !defined(_WIN64)
// The fragmented tests run first (file order), before any test has put a 21 MB block through the CRT heap.
// Fork #59's fault: under the cut the client cannot assemble the 21,360,124-byte RETURN (one malloc of the total) and the
// channel breaks. This is the path before 5248; the test passes when that fault shows (the failing-first record).
TEST(return_path_fails_fragmented) {
    Body bodies[1] = {{make_body(0, kBig), kBig}};
    uint8_t* retBuf = make_body(0, kBig + 64u);
    REQUIRE(bodies[0].p && retBuf);
    Pair p;
    p.sctx.bodies = bodies;
    p.sctx.nBodies = 1;
    p.sctx.forceOld = true;
    p.sctx.retBuf = retBuf;
    p.sctx.retCap = kBig + 64u;
    Server srv(p.s(), p.sctx);
    if (!cut_holds()) {
        unfragment();
        srv.kill();
        p.destroy(true);
        return;
    }
    Sink s;
    WriteResult r = call_write(p, 0, false, s);
    printf("  RETURN path under the cut: %s, %u bytes reached the stream\n", status_name(r.st), s.pos);
    CHECK(r.st == Status::ProtocolError && s.pos == 0);
    unfragment();
    srv.kill();
    p.destroy(true);
    free_body(bodies[0].p);  // the server thread is gone: nothing reads them any more
    free_body(retBuf);
}

// The fix: the same body pushed under the same cut. Every byte arrives, the client receives no CHUNK (no assembly), and
// the RETURN is a few bytes.
TEST(push_path_passes_fragmented) {
    Body bodies[2] = {{make_body(0, kBig), kBig}, {make_body(1, 300u), 300u}};
    REQUIRE(bodies[0].p && bodies[1].p);
    Pair p;
    p.sctx.bodies = bodies;
    p.sctx.nBodies = 2;
    Server srv(p.s(), p.sctx);
    if (!cut_holds()) {
        unfragment();
        srv.kill();
        p.destroy(true);
        return;
    }
    const ChannelStats before = p.c().stats();
    Sink s, t;
    WriteResult r = call_write(p, 0, true, s);
    WriteResult r2 = call_write(p, 1, true, t);  // the channel still works after the big push
    const ChannelStats after = p.c().stats();
    printf("  push path under the cut: %s, %u of %u bytes, %u wrong, %u pushed in %u pieces, %llu CHUNKs in\n",
           status_name(r.st), s.pos, kBig, s.bad, r.pushed, r.pieces,
           (unsigned long long)(after.chunksIn - before.chunksIn));
    CHECK(r.st == Status::Ok && r.ok && s.pos == kBig && s.bad == 0 && r.pushed == kBig);
    CHECK_EQ(r.pieces, (kBig + sp::kPushPiece - 1u) / sp::kPushPiece);
    CHECK_EQ(after.chunksIn - before.chunksIn, 0ull);
    CHECK(r2.st == Status::Ok && r2.ok && t.pos == 300u && t.bad == 0 && r2.pushed == 0);
    unfragment();
    CHECK(srv.stop(p.c()));
    p.destroy(false);
    free_body(bodies[0].p);
    free_body(bodies[1].p);
}
#endif

// Both paths give the same bytes in the same WriteIt pieces, at every size; the push path never puts a body above
// kPushMin in the RETURN. No cut: the RETURN path works here (x86 and x64).
TEST(push_equals_return_every_size) {
    const uint32_t sizes[] = {0u, 1u, 1000u, sp::kPushMin, sp::kPushMin + 1u, sp::kPushPiece, sp::kPushPiece + 1u,
                              2u * sp::kPushPiece, 1048579u, kBig};
    const uint32_t nSizes = (uint32_t)(sizeof(sizes) / sizeof(sizes[0]));
    std::vector<Body> bodies(nSizes);
    for (uint32_t k = 0; k < nSizes; ++k) {
        bodies[k].p = make_body(k, sizes[k]);
        bodies[k].n = sizes[k];
    }
    Pair p;
    p.sctx.bodies = &bodies[0];
    p.sctx.nBodies = nSizes;
    Server srv(p.s(), p.sctx);
    for (uint32_t k = 0; k < nSizes; ++k) {
        Sink a, b;
        p.sctx.forceOld = true;
        WriteResult ra = call_write(p, k, true, a);  // the server ignores the token: the path before 5248
        p.sctx.forceOld = false;
        const uint32_t pushesBefore = p.cctx.pushCalls;
        WriteResult rb = call_write(p, k, true, b);
        const uint32_t pushes = p.cctx.pushCalls - pushesBefore;
        const uint32_t wantPushes = sizes[k] > sp::kPushMin ? (sizes[k] + sp::kPushPiece - 1u) / sp::kPushPiece : 0u;
        CHECK(ra.st == Status::Ok && ra.ok && ra.pushed == 0 && a.pos == sizes[k] && a.bad == 0);
        CHECK(rb.st == Status::Ok && rb.ok && b.pos == sizes[k] && b.bad == 0);
        CHECK_EQ(rb.pushed, sizes[k] > sp::kPushMin ? sizes[k] : 0u);
        CHECK_EQ(pushes, wantPushes);
        CHECK_EQ(a.writes, b.writes);
        CHECK_EQ(a.pieceHash, b.pieceHash);
        if (vpipc_test::failures()) printf("  failed at size %u\n", sizes[k]);
    }
    CHECK_EQ(p.cctx.badPushes, 0u);
    CHECK_EQ(p.cctx.table.OpenCount(), 0u);
    CHECK(srv.stop(p.c()));
    p.destroy(false);
    for (uint32_t k = 0; k < nSizes; ++k) free_body(bodies[k].p);
}

int main(int argc, char** argv) {
    if (argc > 1 && strcmp(argv[1], "canary") == 0) {
        char* volatile q = (char*)malloc(16);
        q[16] = 1;  // heap-buffer-overflow: the ASan build must report it
        printf("canary NOT caught\n");
        free(q);
        return 0;
    }
    return vpipc_test::run_all(argc, argv);
}
