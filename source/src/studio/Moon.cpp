#include "studio/Tools.h"

#include "al/Project/HitSensor/HitSensor.h"
#include "al/Library/HitSensor/HitSensorKeeper.h"
#include "al/Library/LiveActor/ActorPoseUtil.h"
#include "al/Library/LiveActor/LiveActorFlag.h"
#include "al/Library/LiveActor/LiveActorGroup.h"
#include "al/Library/LiveActor/LiveActorKit.h"
#include "al/Library/Scene/Scene.h"

#include "helpers/GetHelper.h"

#include <cmath>
#include <cstdio>
#include <cstring>

// Grabbing a moon is one ball touching another: Mario's Body (50, 75 up) or Head (40, 110 up), which turn with him and are smaller when he crouches, and the moon's (100).
// His Foot ball never picks anything up (PlayerActorHakoniwa::attackSensor, 427b5c). A moon refuses while its countdown runs (Shine::receiveMsg, 1cff80).
// All of them are read from the game, nothing is written.
namespace studio {

s32 moonIndex = -1;
f32 aheadGap[cMaxAhead + 1];
bool aheadAwake[cMaxAhead + 1];
s32 aheadWait[cMaxAhead + 1];
s32 aheadTakes = -1;
f32 aheadLow[cMaxAhead + 1], aheadHigh[cMaxAhead + 1], aheadMoonY[cMaxAhead + 1];

const al::LiveActor* actorAt(s32 index);  // Actors.cpp

static const al::HitSensorKeeper* balls(const al::LiveActor* a) {
    return a ? a->getHitSensorKeeper() : nullptr;
}
static s32 numOf(const al::HitSensorKeeper* k) {
    return k ? k->mSensorCount : 0;
}
static const al::HitSensor* moonBall(s32 index) {
    const al::HitSensorKeeper* k = balls(actorAt(index));
    const al::HitSensor* best = nullptr;
    for (s32 i = 0; i < numOf(k); i++)  // it has an eye of 1000 as well, only to notice him
        if (k->mSensors[i]->mSensorType != al::HitSensorType::Eye && (!best || k->mSensors[i]->getRadius() > best->getRadius()))
            best = k->mSensors[i];
    return best;
}

static bool isMoon(s32 index) {  // another stage: that place is something else there
    ActorInfo a;
    return index >= 0 && actorLook(index, &a) && !strcmp(a.kind, "Shine");
}

static bool lookAt(s32 index, MoonTouch* o) {
    *o = MoonTouch();
    PlayerActorHakoniwa* p = tryGetStageScene() ? tryGetPlayerActorHakoniwa() : nullptr;
    const al::HitSensor* m = p ? moonBall(index) : nullptr;
    const al::HitSensorKeeper* k = balls(p);
    if (!m || !k)
        return false;
    o->moon = m->getPos(), o->radius = m->getRadius();
    o->wait = *(const s32*)((const u8*)actorAt(index) + 0x2d8);
    o->awake = m->mIsValid && m->mIsValidBySystem;
    const sead::Vector3f at = al::getTrans(p);
    o->pos = at;
    for (s32 i = 0; i < k->mSensorCount && o->num < 3; i++) {
        const al::HitSensor* s = k->mSensors[i];
        const char* n = s->getName();
        if (!s->mIsValid || !s->mIsValidBySystem)
            continue;
        if (strcmp(n, "Body") && strcmp(n, "Head"))
            continue;
        o->ball[o->num] = s->getPos() - at;
        o->ballRadius[o->num] = s->getRadius();
        const sead::Vector3f d = s->getPos() - o->moon;
        const f32 gap = sqrtf(d.x * d.x + d.y * d.y + d.z * d.z) - s->getRadius() - o->radius;
        if (!o->num || gap < o->gap)
            o->gap = gap, o->part = o->num;
        o->num++;
    }
    return o->num > 0;
}

bool moonLook(MoonTouch* o) {
    *o = MoonTouch();
    return isMoon(moonIndex) && lookAt(moonIndex, o);
}

static s32 sNear[16], sNearNum = 0;  // the moons a look ahead can come to
static s32 nearest(s32* out, s32 most) {
    s32 a[48];
    const s32 n = actorFind("Shine", false, a, 48);
    s32 k = 0;
    for (s32 i = 0; i < n && k < most; i++)
        if (isMoon(a[i]))
            out[k++] = a[i];
    return k;
}
void moonPick(s32 nth) {
    s32 a[16];
    const s32 n = nearest(a, 16);
    if (nth < n)
        moonIndex = a[nth];
    else
        say("No moon in this stage");
}
void moonStart() {
    sNearNum = nearest(sNear, 16);
    aheadTakes = -1;
}
bool moonTakes() {
    for (s32 i = 0; i < sNearNum; i++)
        if (MoonTouch t; lookAt(sNear[i], &t) && t.awake && t.wait <= 0 && t.gap <= 0)
            return true;
    return false;
}

// from which height (his feet) to which he touches it, held as he is now but standing (dx, dz) beside the moon's middle
bool moonHeights(const MoonTouch& t, f32 dx, f32 dz, f32* low, f32* high) {
    bool any = false;
    for (s32 i = 0; i < t.num; i++) {
        const f32 x = dx + t.ball[i].x, z = dz + t.ball[i].z, r = t.ballRadius[i] + t.radius, h = r * r - x * x - z * z;
        if (h < 0)
            continue;
        const f32 a = t.moon.y - t.ball[i].y - sqrtf(h), b = t.moon.y - t.ball[i].y + sqrtf(h);
        if (!any || a < *low)
            *low = a;
        if (!any || b > *high)
            *high = b;
        any = true;
    }
    return any;
}

// how far to the side (his feet from the moon's middle, going away in the direction dx, dz) he still touches at the height y; and the best height for that
f32 moonSide(const MoonTouch& t, f32 dx, f32 dz, f32 y) {
    f32 best = -1;
    for (s32 i = 0; i < t.num; i++) {  // |d * s + ball| = r
        const f32 bx = t.ball[i].x, bz = t.ball[i].z, by = y + t.ball[i].y - t.moon.y, r = t.ballRadius[i] + t.radius;
        const f32 b = dx * bx + dz * bz, c = bx * bx + bz * bz + by * by - r * r, q = b * b - c;
        if (q >= 0 && -b + sqrtf(q) > best)
            best = -b + sqrtf(q);
    }
    return best;
}

void moonAhead(s32 i) {
    MoonTouch t;
    aheadGap[i] = moonIndex >= 0 && moonLook(&t) ? t.gap : 1e9f;
    aheadAwake[i] = t.awake;
    aheadWait[i] = t.wait;
    aheadMoonY[i] = t.moon.y;
    aheadLow[i] = aheadHigh[i] = 1e9f;
    if (aheadGap[i] < 1e8f)
        moonHeights(t, t.pos.x - t.moon.x, t.pos.z - t.moon.z, &aheadLow[i], &aheadHigh[i]);
}
void moonBalls(char* out, s32 size) {  // tests
    const al::HitSensorKeeper* k = balls(actorAt(moonIndex));
    s32 n = 0;
    for (s32 i = 0; i < numOf(k); i++)
        n += snprintf(out + n, size - n, " [%s type %d r %.1f]", k->mSensors[i]->getName(), (int)k->mSensors[i]->mSensorType, k->mSensors[i]->getRadius());
}
s32 moonGrab() {  // place in the last look ahead where he touches it first, the frame after has the moon; -1 = never
    for (s32 i = 0; i <= ahead.num; i++)
        if (aheadGap[i] <= 0 && aheadAwake[i] && aheadWait[i] <= 0)
            return i;
    return -1;
}

s32 moonFirst() {
    for (s32 i = 0; i <= ahead.num; i++)
        if (aheadGap[i] < 1e8f && aheadAwake[i] && aheadWait[i] <= 0)
            return i;
    return -1;
}
f32 moonJudge() {  // the frame that gives him the moon still moves him, so what counts is where he is then
    const s32 k = moonGrab(), first = moonFirst();
    if (k < 0)
        return -1e9f;
    return aheadMoonY[k] - ahead.at[k].pos.y - ahead.at[k].up - 1000.f * (k - first);
}

}  // namespace studio
