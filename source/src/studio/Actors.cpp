#include "studio/Tools.h"

#include "al/Library/LiveActor/ActorMovementFunction.h"
#include "al/Library/LiveActor/ActorPoseKeeper.h"
#include "al/Library/LiveActor/ActorPoseUtil.h"
#include "al/Library/LiveActor/LiveActorFlag.h"
#include "al/Library/LiveActor/LiveActorGroup.h"
#include "al/Library/LiveActor/LiveActorKit.h"
#include "al/Library/Model/ModelKeeper.h"
#include "al/Library/Scene/Scene.h"

#include "helpers/GetHelper.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cxxabi.h>
#include <typeinfo>

// Following objects of the stage: a list to find them (also ones that are not there yet), and where they are from Mario. Only reads.
// Kept by their place in the stage's list, which is the same after every load of the stage, never by address.
namespace studio {

Watched watched[cMaxWatched];
s32 watchedNum = 0;

static al::LiveActorGroup* group() {
    al::Scene* s = tryGetStageScene() ? tryGetScene() : nullptr;
    return s && s->mIsAlive && s->mLiveActorKit ? s->mLiveActorKit->mLiveActorGroupAllActors : nullptr;
}
s32 actorNum() {
    al::LiveActorGroup* a = group();
    return a ? a->getActorCount() : 0;
}

const al::LiveActor* actorAt(s32 index) {
    al::LiveActorGroup* all = group();
    return all && index >= 0 && index < all->getActorCount() ? all->getActor(index) : nullptr;
}

static void className(const al::LiveActor* a, char* out, s32 size) {
    int status = 1;
    char* s = abi::__cxa_demangle(typeid(*a).name(), nullptr, nullptr, &status);
    const char* k = s ? strrchr(s, ':') : nullptr;
    snprintf(out, size, "%s", k ? k + 1 : s ? s : "?");
    free(s);
}

bool actorLook(s32 index, ActorInfo* o) {
    *o = ActorInfo();
    al::LiveActorGroup* all = group();
    if (!all || index < 0 || index >= all->getActorCount())
        return false;
    const al::LiveActor* a = all->getActor(index);
    if (!a || !a->getPoseKeeper())
        return false;
    className(a, o->kind, sizeof(o->kind));
    // the actors' own names are Japanese; the model's is not
    const char* model = a->mModelKeeper ? a->mModelKeeper->getName() : nullptr;
    snprintf(o->name, sizeof(o->name), "%s", model && *model && !(*model & 0x80) ? model : o->kind);
    o->pos = al::getTrans(a);
    if (a->getPoseKeeper()->getVelocityPtr())
        o->vel = al::getVelocity(a);
    o->there = !a->mFlags->isDead;
    o->hidden = a->mFlags->isClipped;
    PlayerActorHakoniwa* p = tryGetPlayerActorHakoniwa();
    if (p) {
        const sead::Vector3f d = o->pos - al::getTrans(p);
        o->flat = hypotf(d.x, d.z);
        o->up = d.y;
        o->all = sqrtf(d.x * d.x + d.y * d.y + d.z * d.z);
        o->way = atan2f(-d.z, d.x) * 57.29578f;
    }
    return true;
}

static bool in(const char* big, const char* small) {  // small in big, capitals do not matter
    for (; *big; big++) {
        s32 i = 0;
        for (; small[i] && big[i] && (big[i] | 32) == (small[i] | 32); i++)
            ;
        if (!small[i])
            return true;
    }
    return !*small;
}

// the numbers of the actors whose name or kind has the text in it, nearest first; again only when asked: names are slow to make
s32 actorFind(const char* text, bool thereOnly, s32* out, s32 most) {
    static f32 dist[512];
    s32 n = 0;
    if (most > 512)
        most = 512;
    for (s32 i = 0, k = actorNum(); i < k; i++) {
        ActorInfo a;
        if (!actorLook(i, &a) || (thereOnly && !a.there) || (*text && !in(a.name, text) && !in(a.kind, text)))
            continue;
        s32 at = n < most ? n++ : most;
        for (; at > 0 && dist[at - 1] > a.all; at--)
            if (at < most)
                dist[at] = dist[at - 1], out[at] = out[at - 1];
        if (at < most)
            dist[at] = a.all, out[at] = i;
    }
    return n;
}

void watchToggle(s32 index) {
    for (s32 i = 0; i < watchedNum; i++)
        if (watched[i].index == index) {
            for (; i + 1 < watchedNum; i++)
                watched[i] = watched[i + 1];
            watchedNum--;
            return;
        }
    ActorInfo a;
    if (watchedNum >= cMaxWatched || !actorLook(index, &a))
        return;
    Watched& w = watched[watchedNum++];
    w.index = index;
    snprintf(w.kind, sizeof(w.kind), "%s", a.kind);
}
bool watchLook(s32 i, ActorInfo* o) {  // false = another stage: that place is something else there
    return i >= 0 && i < watchedNum && actorLook(watched[i].index, o) && !strcmp(o->kind, watched[i].kind);
}

}  // namespace studio
