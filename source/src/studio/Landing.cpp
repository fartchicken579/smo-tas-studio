#include "studio/Tools.h"

#include <cmath>
#include <cstring>

#include "smo-tas/Script.h"

// Jump or throw on the frame he lands. Where it is comes from the real game running ahead, and what was put there is played ahead again before it counts.
// Order in the game: a fall looks for a throw first (exeFall 0x425228: tryActionCapSpinAttackImpl) and only then lands; landing (setNerveOnGround 0x42184c) looks for a jump before it can get stuck (LandStiffen, 120 frames).
// Out of a jump (exeJump 0x42405c) it lands first, so there the throw is one frame later and no framethrow. A jump out of a jump has to be pressed a frame earlier (the game keeps a press for 5 frames),
// else there is a frame of running in between that costs speed (landtest.py: 15.45 -> 15.01).
namespace studio {

Landing landing;

static enum class Step : u8 { None, Find, Check, Show } sStep = Step::None;
static constexpr s32 cOffsets[] = {0, -1, 1, 2, -2};  // tried in this order; a jump: the first two are always compared
static s32 sFirstUp = 0, sFirstOff = 0;  // jump: when it began with the first of them
static s32 sAt = 0, sBegin = 0, sTryNow = 0, sLeft = 0, sOldFrames = 0, sLast = 0;
static bool sStun = false, sReal = false;
static Row sSaved[cMaxAhead + 80];
static s32 sSavedCount = 0;

bool landingBusy() {
    return sStep != Step::None;
}
static void ahead_(s32 frames) {
    ahead.ok = false;
    aheadFrames = frames < 1 ? 1 : frames > cMaxAhead ? cMaxAhead : frames;
    askAhead();
}
static void end() {
    sStep = Step::None;
    aheadFrames = sOldFrames;
}

void landingStart() {
    if (landingBusy() || aheadBusy() || g.mode != Mode::Paused || g.cur < g.target || g.cur < 2)
        return;
    sOldFrames = aheadFrames;
    sLeft = landing.what == 1 ? landing.times : 1;
    sBegin = 0;
    sStep = Step::Find;
    remember();
    ahead_(landing.look);
}

static void restore() {  // the rows as they were in front of this try
    for (s32 i = 0; i < (s32)(sizeof(sSaved) / sizeof(sSaved[0])) && g.cur + i < cMaxRows; i++)
        rows[g.cur + i] = sSaved[i];
    g.count = sSavedCount;
}

static bool put(s32 at) {  // the input on row (at)
    const s32 n = landing.count < 1 ? 1 : landing.count, end = at + n;
    if (at < g.cur || end >= cMaxRows)
        return false;
    static Row plain[cMaxAhead + 80];
    const s32 all = end - g.cur;
    if (all > (s32)(sizeof(plain) / sizeof(plain[0])))
        return false;
    for (s32 i = 0; i < all; i++)
        plain[i] = aheadPlain(g.cur + i);  // what is there, or what stays held behind the end
    const u16 press = landing.what == 1 ? 1 << cSTAS_B : landing.thrown ? 0 : 1 << cSTAS_Y;
    if (at > g.cur)
        plain[at - 1 - g.cur].buttons &= ~press;  // it has to be let go to be pressed
    for (s32 f = at; f < end; f++) {
        Row& r = plain[f - g.cur];
        r.shake = r.bothHands = 0;
        r.buttons &= ~(1 << cSTAS_B | 1 << cSTAS_Y);
        if (landing.what == 1)
            r.buttons |= press;
    }
    if (landing.what == 2) {
        plain[at - g.cur].buttons |= press;
        if (landing.thrown && at > g.cur)
            plain[at - 1 - g.cur].shake = landing.thrown;  // a shake counts one frame later
    }
    for (s32 i = 0; i < all; i++)
        rows[g.cur + i] = plain[i];
    if (g.count < end)
        g.count = end;
    besideOff(-1);
    rowChanged(g.cur);
    g.source = Core::FromRow;
    if (landing.what == 2)
        besideSet(at, end - 1, landing.beside, false);
    return true;
}

static void next() {  // the next landing behind sBegin
    s32 i = sBegin + 1;
    bool air = !ahead.at[sBegin].ground;
    for (; i <= ahead.num; i++) {
        if (ahead.at[i].cut)
            break;
        if (!ahead.at[i].ground)
            air = true;
        else if (air) {  // he touches the ground in the move of row (i - 1): the next row is the one that decides
            sAt = i;
            sStun = false;
            for (s32 k = i; k <= ahead.num && k < i + 4; k++)
                sStun |= aheadDoing[k] == Doing::Stiff;
            memcpy(sSaved, rows + g.cur, sizeof(sSaved));
            sSavedCount = g.count;
            sTryNow = 0;
            sFirstUp = 0;
            if (put(g.cur + sAt)) {
                sStep = Step::Check;
                ahead_(sAt + 6);
                return;
            }
            break;
        }
    }
    say(sBegin ? "Jumped, but no further landing within %d frames" : "He does not land within %d frames", landing.look);
    end();
}

static s32 jumpsAt() {  // the first frame he goes up again behind the landing, 0 = he does not
    for (s32 k = sAt; k <= ahead.num && k < sAt + 4; k++)
        if (k > 0 && ahead.at[k].up > 8 && ahead.at[k - 1].up < 5)
            return k;
    return 0;
}
static bool worked(s32 at) {  // at = place of the pressed row in the look ahead
    if (at < 0 || at + 1 > ahead.num)
        return false;
    if (landing.what == 1)
        return jumpsAt() > 0;
    sReal = aheadDoing[at] == Doing::Fall;  // else he had landed already
    return aheadDoing[at + 1] == Doing::Throw && aheadDoing[at] != Doing::Throw && ahead.at[at + 1].ground && ahead.at[at].ground;
}

void landingTick() {
    if (sStep == Step::None)
        return;
    if (g.mode != Mode::Paused) {
        end();
        return;
    }
    if (aheadBusy() || g.cur < g.target)
        return;
    if (!ahead.ok) {  // it was not even started
        end();
        return;
    }
    if (sStep == Step::Find) {
        next();
        return;
    }
    if (sStep == Step::Show) {
        end();
        return;
    }
    s32 at = sAt + cOffsets[sTryNow];
    if (landing.what == 1 && sTryNow < 2) {  // now and a frame earlier: whichever jumps first, the later press if both are the same
        const s32 up = worked(at) ? jumpsAt() : 0;
        if (sTryNow == 0 && sAt - 1 > sBegin) {
            sFirstUp = up;
            restore();
            sTryNow = 1;
            if (put(g.cur + sAt - 1)) {
                ahead_(sAt + 8);
                return;
            }
        } else if (sTryNow == 1 && sFirstUp && (!up || sFirstUp <= up)) {
            restore();
            put(g.cur + sAt);
            at = sAt;
            sTryNow = 0;
            sFirstUp = 0;
            goto good;
        } else if (up)
            goto good;
    }
    if (!worked(at)) {
        restore();
        for (sTryNow++; sTryNow < 5; sTryNow++)
            if (sAt + cOffsets[sTryNow] > sBegin && put(g.cur + sAt + cOffsets[sTryNow])) {
                ahead_(sAt + 8);
                return;
            }
        rowChanged(g.cur);
        besideOff(-1);
        say(landing.what == 1 ? "He lands on %d, but a jump does not work there" : "He lands on %d, but a throw does not come there. Is Cappy with him?", g.cur + sAt);
        end();
        return;
    }
good:
    sLast = g.cur + at;
    if (landing.what == 1) {
        if (--sLeft > 0) {
            sBegin = sAt + 1;
            sStep = Step::Find;
            ahead_(at + landing.look);
            return;
        }
        say(sStun ? "Jumps when he lands, pressed on %d. No stun" : "Jumps when he lands, pressed on %d", sLast);
    } else if (!sReal)
        say("Out of a jump: throws on %d, a frame after landing. Speed %.2f, then %.2f", sLast, ahead.at[at - 1].flat, ahead.at[at + 1].flat);
    else
        say(sStun ? "Framethrow on %d, no stun. Speed %.2f, then %.2f" : "Framethrow on %d. Speed %.2f, then %.2f", sLast, ahead.at[at].flat, ahead.at[at + 1].flat);
    sStep = Step::Show;  // the way with it, as far as he usually looks
    ahead_(sOldFrames > sAt + 30 ? sOldFrames : sAt + 30);
}

}  // namespace studio
