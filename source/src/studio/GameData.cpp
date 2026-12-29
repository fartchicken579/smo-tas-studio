#include <arm_neon.h>
#include "studio/Core.h"

#include "sead/heap/seadExpHeap.h"
#include "sead/heap/seadHeapMgr.h"

#include "al/Library/Memory/HeapUtil.h"

#include "game/System/GameDataFile.h"
#include "game/System/GameDataHolder.h"

#include <cstdio>
#include <cstring>

#include "helpers/GetHelper.h"

// The save data in memory (moons, coins, opened doors) is outside the stage's heap. It is the GameDataFile and everything it owns: found by following its pointers to blocks of the same heap.
namespace studio {

struct Block {
    u8* at;
    u32 size;
    u32 off;
};
static constexpr s32 cMaxBlocks = 6000;
static constexpr u32 cLogBytes = 48 << 20;
static constexpr u32 cMaxBytes = 6 << 20;
static Block sBlocks[cMaxBlocks];
static s32 sBlockNum = 0;
static u32 sBytes = 0;
static GameDataFile* sFile = nullptr;
static u8 *sNow = nullptr, *sStart = nullptr, *sMarks = nullptr, *sLog = nullptr;  // as last seen, at the start of the section, one per savestate, old contents of changed blocks
struct Old {  // in the log, behind the old content of the block, so it can be read from the end
    s32 until;  // valid for all frames up to and with this one
    u32 block;
};
static u32 sLogUsed = 0;
static bool sStartOk = false;

// memcmp of the game's library was 7 ms for all blocks
static bool equal(const u8* a, const u8* b, u32 n) {
    u32 i = 0;
    for (; i + 64 <= n; i += 64) {
        const uint8x16_t d = vorrq_u8(vorrq_u8(veorq_u8(vld1q_u8(a + i), vld1q_u8(b + i)), veorq_u8(vld1q_u8(a + i + 16), vld1q_u8(b + i + 16))),
                                      vorrq_u8(veorq_u8(vld1q_u8(a + i + 32), vld1q_u8(b + i + 32)), veorq_u8(vld1q_u8(a + i + 48), vld1q_u8(b + i + 48))));
        const uint64x2_t q = vreinterpretq_u64_u8(d);
        if (vgetq_lane_u64(q, 0) | vgetq_lane_u64(q, 1))
            return false;
    }
    for (; i + 8 <= n; i += 8)
        if (*(const u64*)(a + i) != *(const u64*)(b + i))
            return false;
    for (; i < n; i++)
        if (a[i] != b[i])
            return false;
    return true;
}

static bool blockOf(sead::Heap* heap, u64 p, Block* out, u32 most = 1u << 20) {
    const u64 lo = heap->getStartAddress(), hi = heap->getEndAddress();
    if (p & 7 || p < lo + 0x100 || p >= hi)
        return false;
    for (u64 q : {p, p - 8, p - 16}) {  // arrays of objects carry their count in front
        const u16 off = *(const u16*)(q - 14);
        for (u64 b : {q - 32, q - 32 - off}) {
            if (b < lo || b + 32 > hi)
                continue;
            const auto* m = (const sead::MemBlock*)b;
            const u64 next = (u64)m->mListNode.next(), prev = (u64)m->mListNode.prev();
            if (m->mHeapCheckTag != heap->mHeapCheckTag || m->mSize < 8 || m->mSize > most || b + 32 + m->mSize > hi || p >= b + 32 + m->mSize)
                continue;
            if ((next && (next < lo - 0x400 || next >= hi)) || (prev && (prev < lo - 0x400 || prev >= hi)))
                continue;
            *out = {(u8*)b + 32, (u32)m->mSize, 0};
            return true;
        }
    }
    return false;
}

static sead::Heap* innermost(sead::Heap* heap, const void* p) {
    for (bool again = true; again;) {
        again = false;
        for (sead::Heap& child : heap->mChildren)
            if ((u64)p >= child.getStartAddress() && (u64)p < child.getEndAddress()) {
                heap = &child;
                again = true;
                break;
            }
    }
    return heap;
}

const char* heapNameOf(const void* p) {
    sead::Heap* h = innermost(sead::HeapMgr::getRootHeap(0), p);
    return h ? h->getName().cstr() : "?";
}

// the reverb's memory: the sound thread writes there without a pause, whatever the game does
void echoHeaps(sead::Heap* heap, void (*found)(u64 from, u64 to)) {
    for (sead::Heap& child : heap->mChildren) {
        if (!strcmp(child.getName().cstr(), "AudioEffectUnitHeap"))
            found(child.getStartAddress(), child.getEndAddress());
        else
            echoHeaps(&child, found);
    }
}

// everything an object points to in its own heap, for Snapshot.cpp
s32 followPointers(u8* root, u32 rootSize, u8** at, u32* size, s32 most, u32 mostBytes) {
    sead::Heap* heap = innermost(sead::HeapMgr::getRootHeap(0), root);
    if (!heap)
        return -1;
    s32 num = 0, from = 0;
    u32 bytes = 0;
    auto look = [&](u8* p, u32 n) {
        for (u32 o = 0; o + 8 <= n; o += 8) {
            Block b;
            if (!blockOf(heap, *(const u64*)(p + o), &b, 4u << 20) || num >= most || bytes + b.size > mostBytes || (root >= b.at && root < b.at + b.size))
                continue;
            bool known = false;
            for (s32 i = 0; i < num && !known; i++)
                known = at[i] == b.at;
            if (!known)
                at[num] = b.at, size[num++] = b.size, bytes += b.size;
        }
    };
    look(root, rootSize);
    for (s32 i = from; i < num; i++)  // all the way down: num grows
        look(at[i], size[i]);
    return num;
}

static bool collect(GameDataFile* file) {
    sBlockNum = 0;
    sBytes = 0;
    sFile = file;
    sead::Heap* heap = al::getSequenceHeap();
    if (!heap || (u64)file < heap->getStartAddress() || (u64)file >= heap->getEndAddress())
        return false;
    const u64 holder = (u64)tryGetGameDataHolder();
    auto add = [&](Block b) {
        if (sBlockNum >= cMaxBlocks || sBytes + b.size > cMaxBytes || (holder >= (u64)b.at && holder < (u64)b.at + b.size))
            return;
        for (s32 i = 0; i < sBlockNum; i++)
            if (sBlocks[i].at == b.at)
                return;
        b.off = sBytes;
        sBytes += (b.size + 15) & ~15u;
        sBlocks[sBlockNum++] = b;
    };
    add({(u8*)file, (u32)sizeof(GameDataFile), 0});
    s32 from = 0;
    for (s32 depth = 0; depth < 3; depth++) {
        const s32 to = sBlockNum;
        for (s32 i = from; i < to; i++)
            for (u32 o = 0; o + 8 <= sBlocks[i].size; o += 8)
                if (Block b; blockOf(heap, *(const u64*)(sBlocks[i].at + o), &b))
                    add(b);
        from = to;
    }
    return true;
}

static void copyOut(u8* to) {
    for (s32 i = 0; i < sBlockNum; i++)
        memcpy(to + sBlocks[i].off, sBlocks[i].at, sBlocks[i].size);
}
static void copyIn(const u8* from) {
    for (s32 i = 0; i < sBlockNum; i++)
        memcpy(sBlocks[i].at, from + sBlocks[i].off, sBlocks[i].size);
}
void dataMemory(u8* room) {
    sNow = room;
    sStart = room + cMaxBytes;
    sMarks = sStart + cMaxBytes;
    sLog = sMarks + (u64)cMaxBytes * cMaxMarks;
}
u64 dataMemorySize() {
    return (u64)cMaxBytes * (cMaxMarks + 2) + cLogBytes;
}

void dataStart(bool keep) {  // in front of the stage load of a section; keep = the section is new: its start is now
    GameDataHolder* holder = tryGetGameDataHolder();
    if (!sNow || !holder)
        return;
    sLogUsed = 0;
    if (keep || !sStartOk || holder->getGameDataFile() != sFile) {
        sStartOk = collect(holder->getGameDataFile());
        if (sStartOk)
            copyOut(sStart);
    } else
        copyIn(sStart);
    if (sStartOk)
        copyOut(sNow);
}

static u32 room(const Block& b) {
    return ((b.size + 15) & ~15u) + 16;
}

void dataSave(s32 frame) {  // in front of row (frame)
    if (!sStartOk)
        return;
    for (s32 i = 0; i < sBlockNum; i++) {
        const Block& b = sBlocks[i];
        if (equal(b.at, sNow + b.off, b.size))
            continue;
        const u32 need = room(b);
        if (sLogUsed + need > cLogBytes)
            sLogUsed = 0;  // far more than the frames that can be gone back
        memcpy(sLog + sLogUsed, sNow + b.off, b.size);
        sLogUsed += need;
        *(Old*)(sLog + sLogUsed - 16) = {frame - 1, (u32)i};
        memcpy(sNow + b.off, b.at, b.size);
    }
}

void dataSkip() {  // the ring of frames starts again here
    if (sStartOk)
        copyOut(sNow);
    sLogUsed = 0;
}

void dataLoad(s32 frame) {
    if (!sStartOk)
        return;
    while (sLogUsed) {
        const Old o = *(const Old*)(sLog + sLogUsed - 16);
        if (o.until < frame)
            break;
        const Block& b = sBlocks[o.block];
        sLogUsed -= room(b);
        memcpy(sNow + b.off, sLog + sLogUsed, b.size);
    }
    copyIn(sNow);
}

void dataMark(s32 slot) {
    if (sStartOk)
        memcpy(sMarks + (u64)slot * cMaxBytes, sNow, sBytes);
}
void dataMarkLoad(s32 slot) {
    if (!sStartOk)
        return;
    memcpy(sNow, sMarks + (u64)slot * cMaxBytes, sBytes);
    copyIn(sNow);
    sLogUsed = 0;
}

void dataReport(char* out, s32 size) {
    snprintf(out, size, " data: %d blocks %uK log %uK", sBlockNum, sBytes >> 10, sLogUsed >> 10);
}

}  // namespace studio
