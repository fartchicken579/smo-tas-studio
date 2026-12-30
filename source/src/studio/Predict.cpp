#include "studio/Tools.h"

#include "al/Library/LiveActor/ActorMovementFunction.h"
#include "al/Library/LiveActor/ActorPoseUtil.h"
#include "al/Library/LiveActor/LiveActorFlag.h"
#include "al/Library/Nerve/NerveKeeper.h"
#include "al/Library/Nerve/NerveStateCtrl.h"

#include "game/Player/HackCap.h"
#include "game/Player/PlayerAnimator.h"
#include "game/Util/PlayerUtil.h"

#include <cmath>
#include <cstring>
#include <typeinfo>

#include "helpers/GetHelper.h"

// Running ahead: the real game plays the next rows without showing them, the way is written down, then the memory of now is put back. So a look ahead is never a guess.
namespace studio {

Track track[cMaxRows + 1];
s32 trackTo = -1;
Ahead ahead;
s32 aheadFrames = 60;
bool aheadAuto = false;
Finder finder;

Doing aheadDoing[cMaxAhead + 1];
static Doing doing() {
    PlayerActorHakoniwa* p = tryGetStageScene() ? tryGetPlayerActorHakoniwa() : nullptr;
    al::NerveKeeper* k = p ? p->getNerveKeeper() : nullptr;
    auto* s = k && k->mStateCtrl ? k->mStateCtrl->findStateInfo(k->getCurrentNerve()) : nullptr;
    if (!s || !s->state)
        return Doing::Other;
    if (p->mAnimator && !strcmp(p->mAnimator->mCurAnim.cstr(), "LandStiffen"))
        return Doing::Stiff;
    const char* n = typeid(*s->state).name();
    return strstr(n, "PlayerStateJump") ? Doing::Jump : strstr(n, "PlayerStateSpinCap") ? Doing::Throw : strstr(n, "PlayerStateFall") ? Doing::Fall : Doing::Other;
}

static void look(Track* t) {
    *t = Track();
    PlayerActorHakoniwa* p = tryGetStageScene() ? tryGetPlayerActorHakoniwa() : nullptr;
    if (!p) {
        t->cut = 1;
        return;
    }
    t->pos = al::getTrans(p);
    const sead::Vector3f v = al::getVelocity(p);
    t->flat = sqrtf(v.x * v.x + v.z * v.z);
    t->up = v.y;
    t->ground = rs::isPlayerOnGround(p);
    if (p->mHackCap) {
        t->cap = al::getTrans(p->mHackCap);
        t->capOut = !p->mHackCap->mFlags->isModelHidden;
    }
    static const void* last = nullptr;
    const void* now = nullptr;
    if (al::NerveKeeper* k = p->getNerveKeeper(); k && k->mStateCtrl)
        if (auto* s = k->mStateCtrl->findStateInfo(k->getCurrentNerve()); s && s->state)
            now = s->state;
    t->cut = !now;
    t->change = now != last;
    last = now;
}

void trackNow(s32 frame) {
    if (frame < 0 || frame > cMaxRows)
        return;
    look(&track[frame]);
    trackTo = frame;
}

// ---- the machine: Ask -> Run (all updates in one picture) -> back
enum class Phase : u8 { Idle, Ask, Run, Back };
static Phase sPhase = Phase::Idle;
static s32 sBase = 0, sDone = 0, sWant = 0;
static bool sForFinder = false;
static f32 sTry = 0;  // angle of this try
static s32 sPictures = 0;

bool aheadBusy() {
    return sPhase != Phase::Idle || finder.running;
}

void askAhead() {
    if (sPhase == Phase::Idle && !finder.running && g.mode == Mode::Paused && g.cur >= g.target && g.cur >= 2 && snapHas(g.cur - 1)) {
        sForFinder = false;
        sPhase = Phase::Ask;
        sPictures = 0;
    } else if (!snapHas(g.cur - 1))
        say("Step one frame first, then I can look ahead");
}

static void finderNext(f32 value);

s32 aheadRun() {
    if (sPhase == Phase::Idle)
        return -1;
    if (sPhase == Phase::Ask) {
        sBase = g.cur;
        sDone = 0;
        sWant = sForFinder ? finder.rowFrom - g.cur + finder.look : aheadFrames;
        if (sWant > cMaxAhead)
            sWant = cMaxAhead;
        if (sWant < 1)
            sWant = 1;
        ahead.ok = false;
        ahead.from = sBase;
        ahead.num = 0;
        look(&ahead.at[0]);
        aheadDoing[0] = doing();
        moonAhead(0);
        moonStart();
        sPhase = Phase::Run;
    }
    if (sPhase == Phase::Run)
        return sWant - sDone < 16 ? sWant - sDone : 16;  // more in one picture hung the game now and then (sound commands leave once a picture)
    // Back: one picture with the scene and two without, then the memory of now again
    if (++sPictures < 3)
        return 0;
    sPictures = 0;
    sPhase = Phase::Idle;
    ahead.ok = true;
    snapMoved();
    if (!snapLoad(sBase - 1)) {
        say("The way back is lost, / replays");
        g.stale = true;
        finder.running = false;
        return 0;
    }
    aheadLanded(sBase);
    if (sForFinder)
        finderNext(0);
    return -1;
}

s32 aheadRowsLeft() {
    return sPhase == Phase::Run ? -1 : 0;
}

bool aheadStop() {
    return sPhase == Phase::Run && sDone >= sWant;
}

// skipScene() asks: no picture may use the stage's memory while it is put back
bool aheadBlank() {  // the first picture is drawn: the shadow textures are borrowed in drawing and given back in the next update, the state that comes back expects them borrowed
    return sPhase == Phase::Run || (sPhase == Phase::Back && sPictures >= 1);
}

static Row plainRow(s32 frame) {
    Row r;
    if (frame == sBase)
        r = g.pending;
    else if (frame < g.count)
        r = rows[frame];
    else {  // behind the end: what is held now stays held
        r = g.count > sBase + 1 ? rows[g.count - 1] : g.pending;
        r.shake = r.bothHands = 0;
    }
    return r;
}

Row aheadPlain(s32 frame) {
    sBase = g.cur;
    return plainRow(frame);
}

// the button that begins on the row, and how long it is held
static u16 holdButton(s32 row, s32* until) {
    const u16 b = plainRow(row).buttons & ~(row > sBase ? plainRow(row - 1).buttons : row > 0 ? rows[row - 1].buttons : 0);
    s32 e = row;
    while (b && e < g.count + 1 && (plainRow(e).buttons & b) == b)
        e++;
    *until = e;
    return b;
}

static Row rowAt(s32 frame) {
    if (!sForFinder)
        return plainRow(frame);
    const s32 at = finder.rowFrom;
    if (finder.kind == Kind::Shift) {
        const s32 s = (s32)roundf(sTry);
        if (frame < at + (s < 0 ? s : 0))
            return plainRow(frame);
        if (frame < at + s) {  // later: what was held in front of it goes on
            Row r = at > sBase ? plainRow(at - 1) : at > 0 ? rows[at - 1] : Row();
            r.shake = r.bothHands = 0;
            return r;
        }
        return plainRow(frame - s);
    }
    Row r = plainRow(frame);
    if (finder.kind == Kind::Hold) {
        s32 until;
        const u16 b = holdButton(at, &until);
        if (frame >= at && frame < at + (s32)roundf(sTry))
            r.buttons |= b;
        else if (frame >= at && frame < until)
            r.buttons &= ~b;
        return r;
    }
    if (frame >= at && frame <= finder.rowTo) {
        const f32 a = sTry * 0.01745329f;
        r.lx = (s16)(cosf(a) * 32767);
        r.ly = (s16)(sinf(a) * 32767);
    }
    return r;
}

bool aheadRow(Row* out) {
    if (sPhase != Phase::Run)
        return false;
    *out = rowAt(sBase + sDone);
    return true;
}

void aheadAfter() {
    if (sPhase != Phase::Run)
        return;
    sDone++;
    look(&ahead.at[sDone]);
    aheadDoing[sDone] = doing();
    moonAhead(sDone);
    ahead.num = sDone;
    if (sDone < sWant && !ahead.at[sDone].cut && moonTakes()) {  // the next frame would begin the moon's scene: nothing to see in it, so it is not run at all
        aheadTakes = sDone;
        for (s32 i = sDone + 1; sForFinder && i <= sWant; i++)  // a try has to have its whole length: he stands still
            ahead.at[i] = ahead.at[sDone], aheadDoing[i] = aheadDoing[sDone], ahead.num = i;
        sWant = sDone;
    }
    if (sDone >= sWant) {
        sPhase = Phase::Back;
        sPictures = 0;
    }
}

// ---- best angle
static f32 sLo, sHi, sStep;
static s32 sRound;

static f32 judge() {
    const Track &a = ahead.at[finder.rowFrom - ahead.from], &b = ahead.at[ahead.num];
    if (finder.mustLive && finder.goal != Goal::Land && finder.goal != Goal::Arrive && (b.cut || b.pos.y < a.pos.y - 3000))
        return -1e9f;
    switch (finder.goal) {
    case Goal::Along: {
        const f32 d = finder.direction * 0.01745329f;
        return (b.pos.x - a.pos.x) * cosf(d) - (b.pos.z - a.pos.z) * sinf(d);
    }
    case Goal::Speed:
        return b.flat;
    case Goal::Height:
        return b.pos.y;
    case Goal::Lowest:
        return -b.pos.y;
    case Goal::Land: {  // the first landing after he was in the air
        bool air = false;
        for (s32 i = finder.rowFrom - ahead.from; i <= ahead.num; i++) {
            if (ahead.at[i].cut)
                break;
            if (!ahead.at[i].ground)
                air = true;
            else if (air)
                return -(f32)(ahead.from + i);
        }
        return -1e9f;
    }
    case Goal::Arrive:
        for (s32 i = finder.rowFrom - ahead.from; i <= ahead.num; i++) {
            const sead::Vector3f q = ahead.at[i].pos - finder.point;
            if (q.length() <= finder.radius) {
                // between the two frames: which one is really earlier
                const f32 before = i ? (ahead.at[i - 1].pos - finder.point).length() : q.length();
                return -(ahead.from + i - (before > q.length() ? fminf((finder.radius - q.length()) / (before - q.length()), 1) : 0));
            }
        }
        return -1e9f;
    case Goal::Moon:
        return moonJudge();
    case Goal::Near: {
        f32 best = 1e9f;  // the nearest he comes on the way
        for (s32 i = finder.rowFrom - ahead.from; i <= ahead.num; i++) {
            const sead::Vector3f q = ahead.at[i].pos - finder.point;
            best = fminf(best, q.length());
        }
        return -best;
    }
    }
    return 0;
}

void finderStart() {
    if (sPhase != Phase::Idle || finder.running || g.mode != Mode::Paused || g.cur < g.target)
        return;
    if (finder.rowFrom < g.cur)
        finder.rowFrom = g.cur;
    if (finder.rowTo < finder.rowFrom)
        finder.rowTo = finder.rowFrom;
    if (!snapHas(g.cur - 1)) {
        say("Step one frame first");
        return;
    }
    if (finder.goal == Goal::Moon && moonIndex < 0) {
        moonPick(0);
        if (moonIndex < 0)
            return;
    }
    if (finder.step < 0.01f)
        finder.step = 0.01f;
    if (finder.kind != Kind::Angle) {
        finder.step = 1;
        finder.from = roundf(finder.from), finder.to = roundf(finder.to);
        if (finder.kind == Kind::Shift && finder.from < g.cur - finder.rowFrom)
            finder.from = g.cur - finder.rowFrom;  // not in front of now
        if (finder.kind == Kind::Hold && finder.from < 1)
            finder.from = 1;
        s32 until;
        sBase = g.cur;
        if (finder.kind == Kind::Hold && !holdButton(finder.rowFrom, &until)) {
            say("No button begins on frame %d", finder.rowFrom);
            return;
        }
        if (finder.to < finder.from)
            finder.to = finder.from;
    }
    finder.running = true;
    finder.done = false;
    finder.tries = 0;
    finder.best = -1e10f;
    sLo = finder.from, sHi = finder.to, sStep = finder.step;
    sRound = 0;
    finder.all = (s32)((sHi - sLo) / sStep + 1.001f) + (finder.kind == Kind::Angle ? finder.refine * 11 : 0);
    sTry = sLo;
    sForFinder = true;
    sPhase = Phase::Ask;
}

void finderStop() {
    finder.running = false;
}

static void finderNext(f32) {
    const f32 v = judge();
    if (finder.tries < Finder::cPlot) {
        finder.angle[finder.tries] = sTry;
        finder.value[finder.tries] = v;
    }
    if (!finder.tries)
        finder.first = v;
    finder.tries++;
    if (v > finder.best) {
        finder.best = v;
        finder.bestAngle = sTry;
    }
    if (!finder.running)
        return;
    sTry += sStep;
    if (sTry > sHi + sStep * 0.001f) {
        if (finder.kind != Kind::Angle || sRound >= finder.refine || finder.best < -1e8f) {
            finder.running = false;
            finder.done = true;
            say(finder.best < -1e8f ? "None of them got there" : finder.kind == Kind::Angle ? "Best angle %.3f" : finder.kind == Kind::Shift ? "Best: %+.0f frames" : "Best: held %.0f frames", finder.bestAngle);
            return;
        }
        sRound++;
        sLo = finder.bestAngle - sStep, sHi = finder.bestAngle + sStep;
        sStep /= 5;
        sTry = sLo;
    }
    sPhase = Phase::Ask;
}

void finderApply() {
    if (!finder.done)
        return;
    if (finder.kind == Kind::Shift) {
        const s32 s = (s32)roundf(finder.bestAngle), at = finder.rowFrom;
        finder.done = false;
        if (s < 0)
            deleteRows(at + s, at - 1);
        else if (s > 0) {
            Row r = at > 0 ? rows[at - 1] : Row();
            r.shake = r.bothHands = 0;
            insertRows(at, s);  // remembers for undo
            for (s32 f = at; f < at + s; f++)
                rows[f] = r;
            rowChanged(at);
        }
        return;
    }
    remember();
    if (finder.kind == Kind::Hold) {
        s32 until;
        sBase = g.cur;
        const u16 b = holdButton(finder.rowFrom, &until);
        const s32 end = finder.rowFrom + (s32)roundf(finder.bestAngle);
        while (g.count < end && g.count < cMaxRows)
            rows[g.count++] = Row();
        for (s32 f = finder.rowFrom; f < end || f < until; f++)
            if (f < g.count) {
                rows[f].buttons = f < end ? rows[f].buttons | b : rows[f].buttons & ~b;
                rowChanged(f);
            }
        finder.done = false;
        return;
    }
    const f32 a = finder.bestAngle * 0.01745329f;
    for (s32 f = finder.rowFrom; f <= finder.rowTo && f < cMaxRows; f++) {
        while (g.count <= f)
            rows[g.count++] = Row();
        rows[f].lx = (s16)(cosf(a) * 32767);
        rows[f].ly = (s16)(sinf(a) * 32767);
        rowChanged(f);
    }
    finder.done = false;
}

}  // namespace studio
