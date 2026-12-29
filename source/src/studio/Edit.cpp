#include "studio/Tools.h"

#include <cstring>

namespace studio {

// History: whole copies of the rows, the oldest go first when the store is full.
struct Past {
    s32 count, at;  // in rows of the store
};
struct PastExtras {
    Extra e[128];
    s32 num;
};
static constexpr s32 cStore = 170000, cPasts = 64;
static Row sStore[cStore];
static Past sPast[cPasts];
static PastExtras sPastExtras[cPasts];
static s32 sNum = 0, sNow = 0;  // sNow = states in front of the one of now
static Row sClip[4096];
static s32 sClipNum = 0;
s32 selectFrom = -1, selectTo = -1;

static bool keep(s32 index) {
    s32 at = index ? sPast[index - 1].at + sPast[index - 1].count : 0;
    while (index && (at + g.count > cStore || index >= cPasts)) {  // drop the oldest
        const s32 gone = sPast[0].count;
        memmove(sStore, sStore + gone, sizeof(Row) * (at - gone));
        for (s32 i = 1; i < index; i++)
            sPast[i - 1] = {sPast[i].count, sPast[i].at - gone}, sPastExtras[i - 1] = sPastExtras[i];
        index--;
        sNow--;
        at -= gone;
    }
    if (at + g.count > cStore)
        return false;
    memcpy(sStore + at, rows, sizeof(Row) * g.count);
    sPast[index] = {g.count, at};
    memcpy(sPastExtras[index].e, extras, sizeof(extras));
    sPastExtras[index].num = g.extraCount;
    sNum = index + 1;
    return true;
}

void remember() {
    if (sNow < 0)
        sNow = 0;
    if (keep(sNow))
        sNow = sNum;
}

static void take(s32 index) {
    const Past& p = sPast[index];
    s32 first = -1;
    for (s32 i = 0; i < p.count || i < g.count; i++)
        if (i >= p.count || i >= g.count || !(sStore[p.at + i] == rows[i])) {
            first = i;
            break;
        }
    memcpy(rows, sStore + p.at, sizeof(Row) * p.count);
    g.count = p.count;
    memcpy(extras, sPastExtras[index].e, sizeof(extras));
    g.extraCount = sPastExtras[index].num;
    if (first >= 0)
        rowChanged(first);
    if (g.cur >= 0)
        g.pending = g.cur < g.count ? rows[g.cur] : Row();
    g.source = Core::FromRow;
}

void undo() {
    if (sNow <= 0) {
        say("Nothing to undo");
        return;
    }
    if (sNow == sNum) {  // the state of now has to be kept for redo
        const s32 was = sNow;
        if (!keep(sNow))
            return;
        if (sNow < was) {  // the oldest was dropped
            if (sNow <= 0)
                return;
        }
    }
    take(--sNow);
    say("Undone");
}

void redo() {
    if (sNow + 1 >= sNum) {
        say("Nothing to redo");
        return;
    }
    take(++sNow);
    say("Redone");
}

void clearHistory() {
    sNum = sNow = 0;
    selectFrom = selectTo = -1;
}

void copyRows(s32 from, s32 to) {
    if (from < 0 || to < from)
        return;
    sClipNum = 0;
    for (s32 i = from; i <= to && i < g.count && sClipNum < 4096; i++)
        sClip[sClipNum++] = rows[i];
    say("%d frames copied", sClipNum);
}

s32 clipSize() {
    return sClipNum;
}

static void moveExtras(s32 at, s32 by) {  // /tp and so on stay with their frame
    for (s32 i = 0; i < g.extraCount; i++)
        if (extras[i].frame >= at)
            extras[i].frame += by;
}

static void open(s32 at, s32 n) {
    if (g.count + n > cMaxRows)
        n = cMaxRows - g.count;
    memmove(rows + at + n, rows + at, sizeof(Row) * (g.count - at));
    g.count += n;
    moveExtras(at, n);
}

void pasteRows(s32 at, bool insert) {
    besideOff(-1);
    if (!sClipNum || at < 0)
        return;
    remember();
    while (g.count < at)
        rows[g.count++] = Row();
    if (insert)
        open(at, sClipNum);
    for (s32 i = 0; i < sClipNum && at + i < cMaxRows; i++)
        rows[at + i] = sClip[i];
    if (g.count < at + sClipNum)
        g.count = at + sClipNum;
    rowChanged(at);
}

void insertRows(s32 at, s32 n) {
    besideOff(-1);
    if (at < 0 || at > g.count || n < 1)
        return;
    remember();
    open(at, n);
    for (s32 i = 0; i < n; i++)
        rows[at + i] = Row();
    rowChanged(at);
}

void deleteRows(s32 from, s32 to) {
    besideOff(-1);
    if (from < 0 || to < from || from >= g.count)
        return;
    remember();
    if (to >= g.count)
        to = g.count - 1;
    const s32 n = to - from + 1;
    memmove(rows + from, rows + to + 1, sizeof(Row) * (g.count - to - 1));
    g.count -= n;
    s32 k = 0;
    for (s32 i = 0; i < g.extraCount; i++) {
        if (extras[i].frame >= from && extras[i].frame <= to)
            continue;
        extras[k] = extras[i];
        if (extras[k].frame > to)
            extras[k].frame -= n;
        k++;
    }
    g.extraCount = k;
    rowChanged(from);
}

}  // namespace studio
