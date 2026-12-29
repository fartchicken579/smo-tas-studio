#include "studio/Core.h"

#include "hk/ro/RoUtil.h"
#include "hk/hook/Trampoline.h"
#include "hk/svc/api.h"
#include "hk/svc/types.h"

#include "sead/controller/seadControllerMgr.h"
#include "sead/gfx/nin/seadGraphicsNvn.h"
#include "sead/heap/seadHeapMgr.h"

#include "al/Library/Controller/InputFunction.h"
#include "al/Library/Controller/NpadController.h"
#include "al/Library/Effect/EffectSystem.h"
#include "al/Library/LiveActor/LiveActorKit.h"
#include "al/Library/Memory/HeapUtil.h"
#include "al/Library/Scene/Scene.h"
#include "al/Library/Audio/System/AudioKeeperFunction.h"
#include "game/System/GameSystem.h"

#include <arm_neon.h>
#include <cstdio>
#include <cstring>

#include "helpers/GetHelper.h"

// Going back. The game keeps everything of a loaded stage that lives and moves in its own scene heap (textures and models are in other heaps).
//  shadow = that heap as it was in front of the last row; what a row changed (about 2.7 MB) goes into a ring: many single steps back
//  basis  = the heap when the stage was new; a savestate keeps the pages that differ from it. Kept only for pages that ever changed (from the end of the savestate room), the others are the same in the shadow
// The memory comes from behind the game's own. Emulator set to 8 GB: about 350 frames back. Set to 6 GB (light version): a small ring, some 20 frames, and fewer savestates. The graphics card has to be done before anything is put back: its command lists are in there too.
namespace nvn {
class Queue;
typedef void (*QueueFinishFunc)(Queue*);
extern QueueFinishFunc pfncpp_nvnQueueFinish;
}  // namespace nvn

namespace alsd {
class AudioPlayerMulti {
public:
    void stopAll(int fade);
};
}  // namespace alsd

namespace studio {

static constexpr u64 cPage = 4096;
static constexpr s32 cMaxPages = 0x28000, cMaxRecords = 4096;
static constexpr u64 cUnit = 16 + cPage;  // number of the page, then its content

static constexpr s32 cTurns = 12;  // live play: the cold pages are looked through in this many frames

struct Record {  // what has to be put back to get from the state in front of row (frame + 1) to the one in front of row (frame)
    s32 frame;
    u32 pages;
    bool unsure;  // a page was found late (live play), it may have changed a few frames earlier or later
    u64 at;  // absolute position in the ring
};

static u8 *sArena = nullptr, *sShadow = nullptr, *sRing = nullptr, *sPool = nullptr;
static u64 sArenaSize = 0, sRingUnits = 0, sPoolUnits = 0, sPoolUsed = 0, sHead = 0;
static Record sRecords[cMaxRecords];
static s32 sFirst = 0, sNum = 0;     // ring of records
static sead::Heap* sHeap = nullptr;  // the scene heap all this belongs to
static u8* sLive = nullptr;
static s32 sPages = 0;
static s32 sShadowFrame = -1;        // the shadow = the state in front of this row
static bool sBasisOk = false;
static bool sLight = false;
static u32 sBasisAt[cMaxPages];  // place in sPool + 1, 0 = never changed
static u64 sBasisNum = 0;
static f32 sMsSave = 0, sMsLoad = 0;
static s32 sChanged = 0;
static u32 sResult = 0;
bool sOff = false;  // test switch
bool sUnsure = false;

// pages that change are looked at first and always; the others are gone through completely as well before a state counts, but that can be done in the pictures while nothing moves
static u8 sWarm[cMaxPages];
static u32 sWarmList[cMaxPages];
static s32 sWarmNum = 0, sColdAt = 0;
static u8 sStill[cMaxPages];  // saves in a row without a change: after 150 a page is cold again
static u8 sSkip[cMaxPages];  // stacks of the game's worker threads: mapped a second time elsewhere, the heap side is locked. They are in use, never touch them
static s32 sSkipNum = 0;
static bool sLiveRun = false;
static char sSkipText[256];

Mark marks[cMaxMarks];
s32 markCount = 0;

static u64 tick() {
    u64 t;
    asm volatile("mrs %0, cntpct_el0" : "=r"(t));
    return t;
}
static u32 setHeapSize(u64* out, u64 size) {
    register u64 x0 asm("x0") = 0;
    register u64 x1 asm("x1") = size;
    asm volatile("svc #0x01" : "+r"(x0), "+r"(x1) : : "x2", "x3", "x4", "x5", "x6", "x7", "x8", "x9", "x10", "x11", "x12", "x13", "x14", "x15", "x16", "x17", "x18", "memory", "cc");
    *out = x1;
    return (u32)x0;
}

static u64 findHeap(u64* outEnd) {
    u64 base = 0;
    hk::svc::GetInfo(&base, hk::svc::InfoType_HeapRegionAddress, 0xFFFF8001, 0);
    u64 at = base;
    for (s32 i = 0; i < 16384; i++) {
        hk::svc::MemoryInfo mi;
        u32 pi;
        if (hk::svc::QueryMemory(&mi, &pi, at).failed() || !mi.size || ((u32)mi.state & 0xff) != 5)
            break;
        at = mi.base_address + mi.size;
    }
    *outEnd = at;
    return base;
}

// graphics memory that is registered and given up with the driver: putting memory back does not undo that
static s32 sPoolNew = 0, sPoolGone = 0, sBlockNew = 0, sBlockGone = 0;
HkTrampoline poolInit = [](TrampolineStatic(), void* self, void* at, u64 size, const void* type) -> void { sPoolNew++, orig(self, at, size, type); };
HkTrampoline poolInit2 = [](TrampolineStatic(), void* self, void* at, u64 size, const void* type, const void* parent, s32 n) -> void { sPoolNew++, orig(self, at, size, type, parent, n); };
HkTrampoline poolGone = [](TrampolineStatic(), void* self) -> void { sPoolGone++, orig(self); };
HkTrampoline blockNew = [](TrampolineStatic(), void* self, u64 size, void* heap, s32 align, u32 how) -> void { sBlockNew++, orig(self, size, heap, align, how); };
HkTrampoline blockTry = [](TrampolineStatic(), void* self, u64 size, void* heap, s32 align, u32 how) -> bool { sBlockNew++; return orig(self, size, heap, align, how); };
HkTrampoline blockGone = [](TrampolineStatic(), void* self) -> void { sBlockGone++, orig(self); };
void countGpu() {
    poolInit.installAtSym<"_ZN3agl6detail10MemoryPool10initializeEPvmRKNS0_14MemoryPoolTypeE">();
    poolInit2.installAtSym<"_ZN3agl6detail10MemoryPool10initializeEPvmRKNS0_14MemoryPoolTypeERKS1_i">();
    poolGone.installAtSym<"_ZN3agl6detail10MemoryPool8finalizeEv">();
    blockNew.installAtSym<"_ZN3agl15GPUMemBlockBase12allocBuffer_EmPN4sead4HeapEiNS_15MemoryAttributeE">();
    blockTry.installAtSym<"_ZN3agl15GPUMemBlockBase15tryAllocBuffer_EmPN4sead4HeapEiNS_15MemoryAttributeE">();
    blockGone.installAtSym<"_ZN3agl15GPUMemBlockBase10freeBufferEv">();
}

void openMemory() {
    u64 end = 0;
    const u64 base = findHeap(&end), had = end - base;
    if (sArena || had < (2048ull << 20))  // asking for less than the game has would take its memory away
        return;
    static constexpr u64 cSizes[] = {6144, 5632, 4608, 2560, 2304, 2048, 1024, 960, 896};  // MB; over 2560 the heavy version (Eden set to 12 or 10 GB), from 1024 on the light version. 6 GB would allow 1.6 GB, but the point is to use little
    for (const u64 mb : cSizes) {
        const u64 more = mb << 20;
        u64 at = 0;
        sResult = setHeapSize(&at, (had + more + 0x1FFFFF) & ~0x1FFFFFull);
        if (!sResult && at) {
            sArena = (u8*)at + had;
            sArenaSize = more - dataMemorySize();
            sLight = mb <= 1024;
            dataMemory(sArena + sArenaSize);
            return;
        }
    }
}

// Pieces outside the scene heap, numbered behind its pages (none now; the particle system was tried here and is switched off instead, see NoParticles in main.cpp).
static constexpr s32 cMaxExtra = 0x4000;
static char sFxText[200] = "";
static u8* sExtraAt[cMaxExtra];
static u16 sExtraSize[cMaxExtra];
static s32 sScenePages = 0;  // sPages = these and the extra pieces

static u8* live(s32 i) {
    return i < sScenePages ? sLive + (u64)i * cPage : sExtraAt[i - sScenePages];
}
static u32 sizeOf(s32 i) {
    return i < sScenePages ? cPage : sExtraSize[i - sScenePages];
}
static bool same(const u8* a, const u8* b) {
    for (s32 i = 0; i < 4096; i += 128) {
        uint8x16_t d = veorq_u8(vld1q_u8(a + i), vld1q_u8(b + i));
        for (s32 k = 16; k < 128; k += 16)
            d = vorrq_u8(d, veorq_u8(vld1q_u8(a + i + k), vld1q_u8(b + i + k)));
        const uint64x2_t q = vreinterpretq_u64_u8(d);
        if (vgetq_lane_u64(q, 0) | vgetq_lane_u64(q, 1))
            return false;
    }
    return true;
}

static bool same(s32 i, const u8* a, const u8* b) {
    const u32 n = sizeOf(i);
    return n == cPage ? same(a, b) : !memcmp(a, b, n);
}
static void addExtra(u8* at, u64 size) {
    while (size && sPages - sScenePages < cMaxExtra) {
        const u64 room = cPage - ((u64)at & (cPage - 1)), n = size < room ? size : room;
        sExtraAt[sPages - sScenePages] = at;
        sExtraSize[sPages - sScenePages] = n;
        sPages++;
        at += n;
        size -= n;
    }
}

static bool sceneOk() {
    return sArena && !sOff && !particles && tryGetStageScene() && tryGetPlayerActorHakoniwa() && al::getSceneHeap() && tryGetStageScene()->mLiveActorKit;
}

s32 sNap = 3;  // ms: helper threads of the game still write drawing data after an update; copies made in between were torn and crashed the graphics (stress.py, 2026-12-28)
void waitGpu(bool finish) {  // finish: only for putting back. In front of saving it crashed the emulator on the first frame of a scene that starts behind the pause menu (+ one frame too early for a skip)
    if (sNap)
        hk::svc::SleepThread((s64)sNap * 1000000);
    if (!finish)
        return;
    if (auto* gfx = sead::GraphicsNvn::instance(); gfx && gfx->_38 && nvn::pfncpp_nvnQueueFinish)
        nvn::pfncpp_nvnQueueFinish((nvn::Queue*)gfx->_38);
}

void snapClear() {  // the stage goes away
    sNum = 0;
    sHead = 0;
    sShadowFrame = -1;
    sBasisOk = false;
    sPoolUsed = 0;
    for (s32 i = 0; i < markCount; i++)
        marks[i].ready = false;
}

// Waits until nobody writes any more: the pages that usually change are looked at twice. The game's helper threads go on after an update, for how long depends on the PC.
static u64 sSeen[cMaxPages];
bool quietOn = true;
// The sounds themselves are not in the stage's memory: after going back nobody knew them any more, and long ones (Cappy) ran on, one more every time (soundtest.py: 90 -> 1100).
// alSeFunction::stopAllSe only stops those the stage still knows, so this goes to the player for sound effects itself (alsd::AudioPlayerMulti::stopAll, 0xa4094c). Music has its own player.
void quiet() {
    const GameSystem* sys = GameSystemFunction::getGameSystem();
    if (!quietOn || !sys || !sys->mAudioSystem)
        return;
    auto* se = alAudioSystemFunction::getSeadAudioPlayerForSe(sys->mAudioSystem);
    if (se && se != alAudioSystemFunction::getSeadAudioPlayerForBgm(sys->mAudioSystem))
        ((alsd::AudioPlayerMulti*)se)->stopAll(0);
}
static s32 sRounds = 0, sRestless = 0, sMostRounds = 0;
static s32 sNoisyNum = 0;
void echoHeaps(sead::Heap* heap, void (*found)(u64 from, u64 to));
static f32 sMsSettle = 0, sMsGpu = 0;
static u8 sNoisy[cMaxPages];  // never rests (sound): not waited for, but put back like the others
static u64 hashOf(s32 i) {
    const u64* p = (const u64*)live(i);
    u64 h = 0x9E3779B97F4A7C15ull;
    for (u32 n = 0; n + 4 <= sizeOf(i) / 8; n += 4)
        h = (h ^ p[n] ^ (p[n + 1] << 1) ^ (p[n + 2] << 2) ^ (p[n + 3] << 3)) * 0x100000001B3ull + (h >> 31);
    return h;
}
static void settle(bool finish) {
    const u64 t0 = tick();
    waitGpu(finish);
    sMsGpu = (tick() - t0) / 19200.f;
    static s32 busy[cMaxPages];  // places in the warm list that moved during this call
    static u8 moved[cMaxPages];
    s32 busyNum = 0;
    memset(moved, 0, sWarmNum);
    const bool liveMode = g.mode == Mode::Play || g.mode == Mode::Record;
    if (liveMode)
        return;  // no time for more
    bool whole = true;  // all pages, or only those that moved before
    const auto ms = [&] { return (tick() - t0) / 19200.f; };
    f32 round = 0;
    for (sRounds = 0; sRounds < 400 && ms() < 700; sRounds++) {  // limits in time, not in rounds: how long a round takes depends on the number of pages
        round = ms();
        sRestless = 0;
        const s32 num = whole ? sWarmNum : busyNum;
        for (s32 k = 0; k < num; k++) {
            const s32 w = whole ? k : busy[k], i = sWarmList[w];
            if (sNoisy[i])
                continue;
            const u64 h = hashOf(i);
            if (h == sSeen[w])
                continue;
            sSeen[w] = h;
            sRestless++;
            if (sRounds && !moved[w])
                busy[busyNum++] = w;
            if (sRounds && (moved[w] = 1, ms() > 350)) {  // the game's own work is long over by then
                sNoisy[i] = 1;
                sNoisyNum++;
            }
        }
        if (sRounds && !sRestless && whole)
            break;
        whole = sRounds < 1 || !sRestless;  // calm again: once more through all of them
        const f32 left = 8 - (ms() - round);  // two looks at least 8 ms apart
        hk::svc::SleepThread((s64)((left > 1 ? left : 1) * 1000000));
    }
    if (sRounds > sMostRounds)
        sMostRounds = sRounds;
    sMsSettle = (tick() - t0) / 19200.f;
}

static u8* shadow(s32 i) {
    return sShadow + (u64)i * cPage;
}
static u8* basis(s32 i) {
    return sBasisAt[i] ? sPool + (u64)(sBasisAt[i] - 1) * cUnit + 16 : shadow(i);
}
static void packMarks() {  // room of removed savestates
    u64 to = 0;
    for (u64 from = 0;;) {
        Mark* m = nullptr;  // the next one in the room
        for (s32 i = 0; i < markCount; i++)
            if (marks[i].ready && marks[i].pages && marks[i].at >= from && (!m || marks[i].at < m->at))
                m = &marks[i];
        if (!m)
            break;
        from = m->at + m->pages;
        if (m->at != to)
            memmove(sPool + to * cUnit, sPool + m->at * cUnit, (u64)m->pages * cUnit);
        m->at = to;
        to += m->pages;
    }
    sPoolUsed = to;
}
static void keepBasis(s32 i) {  // in front of every first change of a page in the shadow
    if (sBasisAt[i] || !sBasisOk)
        return;
    if (sPoolUsed + sBasisNum >= sPoolUnits) {
        for (s32 k = 0; k < markCount; k++)
            marks[k].ready = false;
        sPoolUsed = 0;
        say("Savestates are full, press / to make them again");
        if (sBasisNum >= sPoolUnits) {
            sBasisOk = false;  // the next save starts new
            return;
        }
    }
    const u64 at = sPoolUnits - ++sBasisNum;
    memcpy(sPool + at * cUnit + 16, shadow(i), sizeOf(i));
    sBasisAt[i] = at + 1;
}

static void warm(s32 i) {
    if (!sWarm[i]) {
        sWarm[i] = 1;
        sStill[i] = 0;
        sWarmList[sWarmNum++] = i;
    }
}

// looks through the pages that are not warm yet; true = all seen
static bool lookCold(s32 most) {
    while (sColdAt < sPages && most > 0) {
        const s32 i = sColdAt++;
        if (sWarm[i] || sSkip[i])
            continue;
        most--;
        if (!same(i, live(i), shadow(i)))
            warm(i);
    }
    return sColdAt >= sPages;
}

static void findStacks() {
    memset(sSkip, 0, sizeof(sSkip));
    sSkipNum = 0;
    s32 n = 0;
    const u64 z = (u64)sLive + (u64)sScenePages * cPage;
    for (u64 at = (u64)sLive; at < z;) {
        hk::svc::MemoryInfo mi;
        u32 pi;
        if (hk::svc::QueryMemory(&mi, &pi, at).failed() || !mi.size)
            break;
        const u64 end = mi.base_address + mi.size < z ? mi.base_address + mi.size : z;
        if (((u32)mi.permission & 3) != 3 || ((u32)mi.attribute & 1)) {
            if (n < (s32)sizeof(sSkipText) - 40)
                n += snprintf(sSkipText + n, sizeof(sSkipText) - n, "%lluK(p%x a%x) ", (unsigned long long)(end - at) >> 10, (u32)mi.permission, (u32)mi.attribute);
            for (u64 p = at; p < end; p += cPage)
                sSkip[(p - (u64)sLive) / cPage] = 1, sSkipNum++;
        }
        at = end;
    }
    echoHeaps(sHeap, [](u64 from, u64 to) {
        from = (from + cPage - 1) & ~(cPage - 1);
        for (u64 p = from; p + cPage <= to; p += cPage)
            if (const u64 i = (p - (u64)sLive) / cPage; p >= (u64)sLive && i < (u64)sScenePages && !sSkip[i])
                sSkip[i] = 1, sSkipNum++;
    });
    memset(sNoisy, 0, sizeof(sNoisy));
    sNoisyNum = 0;
}

static bool begin(s32 frame) {  // a new stage: whole copies
    sHeap = al::getSceneHeap();
    const u64 a = (sHeap->getStartAddress() + cPage - 1) & ~(cPage - 1), z = sHeap->getEndAddress() & ~(cPage - 1);
    sLive = (u8*)a;
    sPages = sScenePages = (s32)((z - a) / cPage);
    // The lender of textures for a picture (shadows ...): stage objects hold what they borrowed, so its book has to go back with them
    if (u8** var = *(u8***)((u8*)hk::ro::getMainModule()->range().start() + 0x1e54d30); var && *var) {
        // layout read in the game's code (0x791a8c alloc_, 0x792610 free_, 0x7acee4, 2026-12-29); a search by pointers missed the blocks: they are in another heap
        u8* l = *var;
        addExtra(l, 0xb28);
        addExtra(*(u8**)(l + 0xa58), (u64) * (u32*)(l + 0xa50) * 0x1d0);  // who has what
        addExtra(*(u8**)(l + 0xb18), (u64) * (u32*)(l + 0xb10) * 0x18);   // to be deleted
        const u32 pools = *(u32*)(l + 0x30);
        u8* pool = *(u8**)(l + 0x38);
        addExtra(pool, (u64)pools * 0xa0);
        s32 blocks = 0;
        for (u32 i = 0; i < pools && i < 16; i++)
            if (u8* q = pool + i * 0xa0; *(u8**)(q + 0x38)) {
                addExtra(*(u8**)(q + 0x38), (u64) * (u32*)(q + 0x30) * 0x80);  // the pieces of texture memory, used and free
                blocks += *(u32*)(q + 0x30);
            }
        snprintf(sFxText, sizeof(sFxText), " lender: %u pools %d blocks", pools, blocks);
    }
    const u64 whole = (u64)sPages * cPage;
    if (sPages > cMaxPages || whole + (192ull << 20) > sArenaSize)
        return false;
    sShadow = (u8*)(((u64)sArena + cPage - 1) & ~(cPage - 1));
    const u64 left = sArenaSize - (sShadow + whole - sArena) - cPage, ring = sLight ? 64ull << 20 : sArenaSize > (3000ull << 20) ? left / 4 * 3 : left / 2;
    sRingUnits = ring / cUnit;
    sPoolUnits = (left - ring) / cUnit;
    sRing = sShadow + whole;
    sPool = sRing + sRingUnits * cUnit;
    snapClear();
    findStacks();
    memcpy(sShadow, sLive, (u64)sScenePages * cPage);
    memset(sBasisAt, 0, sizeof(sBasisAt));
    sBasisNum = 0;
    for (s32 i = sScenePages; i < sPages; i++)
        memcpy(shadow(i), live(i), sizeOf(i));
    memset(sWarm, 0, sizeof(sWarm));
    sWarmNum = 0;
    sColdAt = 0;
    sShadowFrame = frame;
    sBasisOk = true;
    return true;
}

static void takeMark(Mark& m) {  // from the shadow, which is the state in front of row m.frame - 1 (see landed() in Core.cpp)
    m.ready = false;
    if (!sBasisOk)
        return;
    packMarks();
    m.at = sPoolUsed;
    m.pages = 0;
    for (s32 i = 0; i < sPages; i++) {
        if (sSkip[i] || same(i, shadow(i), basis(i)))
            continue;
        if (sPoolUsed + sBasisNum >= sPoolUnits) {
            sPoolUsed = m.at;
            say("No room left for this savestate");
            return;
        }
        u8* u = sPool + sPoolUsed++ * cUnit;
        *(u32*)u = i;
        memcpy(u + 16, shadow(i), sizeOf(i));
        m.pages++;
    }
    dataMark(m.slot);
    m.ready = true;
}

// where the time goes while playing (report m): averages of the last pictures
static f32 sMsAll = 0, sMsMine = 0, sMsCold = 0, sMsWait = 0, sMsData = 0;
static u64 sLastTick = 0;

// the state in front of row (frame)
void snapSave(s32 frame) {
    if (!sceneOk())
        return;
    const u64 t0 = tick();
    const bool fresh = al::getSceneHeap() != sHeap || !sBasisOk;
    bool wanted = g.mode != Mode::Replay || frame >= g.target - 20;
    for (s32 i = 0; i < markCount; i++)
        wanted |= marks[i].frame - 1 == frame;
    if (!fresh && !wanted)
        return;
    settle(false);  // in every mode: without it the last frames of a replay were torn
    if (fresh) {
        dataSkip();
        if (!begin(frame))
            return;
    } else if (sShadowFrame != frame) {  // (the same one: just put back)
        const bool liveMode = (g.mode == Mode::Play || g.mode == Mode::Record) && sShadowFrame == frame - 1;
        if (liveMode)
            sMsWait += (sMsGpu - sMsWait) * .05f;
        if (!liveMode)
            sColdAt = 0;  // what was looked through before this update says nothing about now
        const s32 before = sWarmNum;
        const u64 tc = tick();
        const bool all = lookCold(liveMode ? sPages / cTurns : sPages);
        sMsCold += ((tick() - tc) / 19200.f - sMsCold) * .05f;
        if (!liveMode && sWarmNum > before)
            settle(false);  // pages that began to move just now may still be written to
        const bool late = (liveMode || sLiveRun) && sWarmNum > before;
        sLiveRun = liveMode;
        if (late)
            for (s32 k = 1; k <= cTurns && k <= sNum; k++)
                sRecords[(sFirst + sNum - k) % cMaxRecords].unsure = true;
        const bool next = sShadowFrame == frame - 1;  // else only the shadow jumps here, the ring starts again
        const u64 td = tick();
        if (next)
            dataSave(frame);
        else {
            sNum = 0, sHead = 0;
            dataSkip();
        }
        sMsData += ((tick() - td) / 19200.f - sMsData) * .05f;
        Record r{sShadowFrame, 0, late, sHead};
        for (s32 k = 0; k < sWarmNum; k++) {
            const s32 i = sWarmList[k];
            if (same(i, live(i), shadow(i))) {
                if (++sStill[i] >= 150) {
                    sWarm[i] = 0;
                    sWarmList[k] = sWarmList[--sWarmNum];
                    sSeen[k] = sSeen[sWarmNum];
                    k--;
                }
                continue;
            }
            sStill[i] = 0;
            if (next) {
                u8* u = sRing + sHead++ % sRingUnits * cUnit;
                *(u32*)u = i;
                memcpy(u + 16, shadow(i), sizeOf(i));
            }
            keepBasis(i);
            memcpy(shadow(i), live(i), sizeOf(i));
            r.pages++;
        }
        if (next) {
            while (sNum && sHead - sRecords[sFirst].at > sRingUnits - 4096)  // overwritten ones
                sFirst = (sFirst + 1) % cMaxRecords, sNum--;
            if (sNum == cMaxRecords)
                sFirst = (sFirst + 1) % cMaxRecords, sNum--;
            sRecords[(sFirst + sNum++) % cMaxRecords] = r;
        }
        sChanged = r.pages;
        sShadowFrame = frame;
        if (all)
            sColdAt = 0;
    }
    for (s32 i = 0; i < markCount; i++)
        if (marks[i].frame - 1 == frame && !marks[i].ready)
            takeMark(marks[i]);
    sMsSave = (tick() - t0) / 19200.f;
    if (g.mode == Mode::Play || g.mode == Mode::Record) {
        sMsMine += (sMsSave - sMsMine) * .05f;
        sMsAll += ((tick() - sLastTick) / 19200.f - sMsAll) * .05f;
    }
    sLastTick = tick();
}

void snapMoved() {  // the game ran without snapSave: what was looked through before does not count any more
    sColdAt = 0;
}

void snapIdle() {  // in every picture while nothing moves
    if (sceneOk() && al::getSceneHeap() == sHeap && sBasisOk)
        ;
}

bool snapHas(s32 frame) {
    return sceneOk() && al::getSceneHeap() == sHeap && sShadowFrame >= 0 && frame <= sShadowFrame && (frame == sShadowFrame || (sNum && sRecords[sFirst].frame <= frame));
}

static void padAt(s32 frame) {
    if (sead::ControllerMgr::instance()->getController(al::getPlayerControllerPort(0)) && frame > 0)
        restorePad(frame - 1);
}

// who has a texture borrowed (agl::utl::DynamicTextureAllocator: contexts of 0x1d0 at +0xa58, their number at +0xa50, used = bit 0 of +0x191, name at +0x1ac)
static u8* lender() {
    u8** var = *(u8***)((u8*)hk::ro::getMainModule()->range().start() + 0x1e54d30);
    return var ? *var : nullptr;
}
static s32 lenderFree() {  // free pieces in the first pool: more and more of them = the book is broken
    u8* l = lender();
    return l && *(u8**)(l + 0x38) ? *(s32*)(*(u8**)(l + 0x38) + 0x68) : -1;
}

bool snapLoad(s32 frame) {  // back to the state in front of row (frame)
    if (!snapHas(frame))
        return false;
    quiet();
    settle(true);
    const u64 t0 = tick();
    sColdAt = 0;
    const s32 had = sWarmNum;
    lookCold(sPages);
    if (sWarmNum > had)
        settle(true);
    for (s32 k = 0; k < sWarmNum; k++)
        if (const s32 i = sWarmList[k]; !same(i, live(i), shadow(i)))
            memcpy(live(i), shadow(i), sizeOf(i));
    bool unsure = false;
    while (sShadowFrame > frame && sNum) {
        const Record r = sRecords[(sFirst + --sNum) % cMaxRecords];
        for (u32 k = 0; k < r.pages; k++) {
            const u8* u = sRing + (r.at + k) % sRingUnits * cUnit;
            const s32 i = *(const u32*)u;
            memcpy(live(i), u + 16, sizeOf(i));
            memcpy(shadow(i), u + 16, sizeOf(i));
        }
        sHead = r.at;
        sShadowFrame = r.frame;
        unsure = r.unsure;
    }
    sUnsure = unsure;
    dataLoad(frame);
    sColdAt = 0;
    padAt(frame);
    sMsLoad = (tick() - t0) / 19200.f;
    return true;
}

bool markLoad(s32 index) {
    Mark& m = marks[index];
    if (!m.ready || !sceneOk() || al::getSceneHeap() != sHeap || !sBasisOk)
        return false;
    quiet();
    settle(true);
    const u64 t0 = tick();
    u32 k = 0;  // the pages of a savestate are in order
    for (s32 i = 0; i < sPages; i++) {
        if (sSkip[i])
            continue;
        const u8* want = basis(i);
        if (k < m.pages && *(const u32*)(sPool + (m.at + k) * cUnit) == (u32)i)
            want = sPool + (m.at + k++) * cUnit + 16;
        if (!same(i, live(i), want))
            memcpy(live(i), want, sizeOf(i)), warm(i);
        if (!same(i, shadow(i), want))
            memcpy(shadow(i), want, sizeOf(i));
    }
    sNum = 0;
    sHead = 0;
    sColdAt = 0;
    sShadowFrame = m.frame - 1;
    sUnsure = false;
    dataMarkLoad(m.slot);
    padAt(m.frame - 1);
    sMsLoad = (tick() - t0) / 19200.f;
    return true;
}

void markToggle(s32 frame) {  // the state of now = in front of row (frame)
    for (s32 i = 0; i < markCount; i++)
        if (marks[i].frame == frame) {
            for (s32 k = i; k + 1 < markCount; k++)
                marks[k] = marks[k + 1];
            markCount--;
            packMarks();
            say("Savestate %d removed", frame);
            return;
        }
    if (markCount >= cMaxMarks) {
        say("%d savestates are the most", cMaxMarks);
        return;
    }
    s32 at = markCount++;
    for (; at > 0 && marks[at - 1].frame > frame; at--)
        marks[at] = marks[at - 1];
    s32 slot = 0;  // the first free one
    for (bool again = true; again;) {
        again = false;
        for (s32 i = 0; i < markCount; i++)
            if (i != at && marks[i].slot == slot)
                slot++, again = true;
    }
    marks[at] = Mark{.frame = frame, .slot = slot};
    if (sceneOk() && sBasisOk && al::getSceneHeap() == sHeap && sShadowFrame == frame - 1)
        takeMark(marks[at]);
    say("Savestate on frame %d", frame);
}

void marksOld(s32 frame) {
    for (s32 i = 0; i < markCount; i++)
        if (marks[i].frame > frame)
            marks[i].ready = false;  // made again when a replay comes past
}

s32 snapFirst() {
    if (!sceneOk() || al::getSceneHeap() != sHeap || sShadowFrame < 0)
        return -1;
    return sNum ? sRecords[sFirst].frame : sShadowFrame;
}

void memoryReport(char* out, s32 size) {
    s32 n = snprintf(out, size, "arena %lluM result %x pages %d warm %d changed %d save %.1f ms load %.1f ms records %d shadow %d ring %llu of %llu units pool %llu of %llu marks",
                     (unsigned long long)sArenaSize >> 20, sResult, sPages, sWarmNum, sChanged, sMsSave, sMsLoad, sNum, sShadowFrame, (unsigned long long)(sNum ? sHead - sRecords[sFirst].at : 0),
                     (unsigned long long)sRingUnits, (unsigned long long)sPoolUsed, (unsigned long long)sPoolUnits);
    n += snprintf(out + n, size - n, "%s basis %llu POOLS +%d -%d BLOCKS +%d -%d settle rounds %d most %d restless %d skip %d ms %.1f gpu %.1f noisy %d%s free pieces %d LIVE whole %.1f mine %.1f cold %.1f wait %.1f data %.1f", sLight ? " LIGHT" : "", (unsigned long long)sBasisNum, sPoolNew, sPoolGone, sBlockNew, sBlockGone, sRounds, sMostRounds, sRestless, sSkipNum, sMsSettle, sMsGpu, sNoisyNum, sFxText, lenderFree(), sMsAll, sMsMine, sMsCold, sMsWait, sMsData);
    sMostRounds = 0;
    dataReport(out + n, size - n);
    n += strlen(out + n);
    for (s32 i = 0; i < markCount && n < size - 40; i++)
        n += snprintf(out + n, size - n, " %d%s(%u)", marks[i].frame, marks[i].ready ? "" : "?", marks[i].pages);
}

}  // namespace studio
