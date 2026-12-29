#include "studio/Tools.h"

#include "sead/gfx/seadCamera.h"

#include "al/Library/Camera/CameraDirector.h"
#include "al/Library/Camera/CameraPoseUpdater.h"
#include "al/Library/Camera/CameraUtil.h"
#include "al/Library/LiveActor/LiveActorFlag.h"
#include "al/Library/LiveActor/ActorPoseKeeper.h"
#include "al/Library/LiveActor/ActorPoseUtil.h"
#include "al/Library/LiveActor/ActorMovementFunction.h"
#include "al/Library/LiveActor/LiveActorGroup.h"
#include "al/Library/LiveActor/LiveActorKit.h"
#include "al/Library/Scene/Scene.h"

#include "helpers/GetHelper.h"
#include "helpers/InputHelper.h"

#include "imgui.h"

#include <cmath>
#include <cstdio>

// Free camera while the game stands still. The game's own camera is swapped only around the drawing (as LunaKit's Freecam does) and is back before the next update:
// what is on screen, clipped or asleep is still decided by the game's camera. So things that are off its screen can be missing in the free view.
namespace studio {

static bool sOn = false, sSwapped = false;
static sead::Vector3f sPos, sOldPos, sOldAt, sOldUp;
static f32 sYaw = 0, sPitch = 0, sSpeed = 20;  // degrees; pitch up = +
static al::CameraPoseUpdater* sCam = nullptr;
sead::Matrix34f drawnView;
sead::Matrix44f drawnProj;
static bool sDrawn = false;

static al::CameraPoseUpdater* updater() {
    al::Scene* scene = tryGetStageScene() ? tryGetScene() : nullptr;
    al::CameraDirector* d = scene && scene->mIsAlive ? scene->getCameraDirector() : nullptr;
    return d ? d->getPoseUpdater(0) : nullptr;
}
static sead::Vector3f front() {
    const f32 y = sYaw * .01745329f, p = sPitch * .01745329f;
    return {sinf(y) * cosf(p), sinf(p), cosf(y) * cosf(p)};
}

bool camOn() {
    return sOn && isOn() && g.mode == Mode::Paused;
}

void camSet(bool on) {
    if (!on || sOn) {
        sOn = on && sOn;
        return;
    }
    al::CameraPoseUpdater* c = updater();
    if (!c || !isOn())
        return;
    sPos = c->mLookAtCamera.mPos;  // starts where the game's camera is
    sead::Vector3f f = c->mLookAtCamera.mAt - sPos;
    const f32 flat = hypotf(f.x, f.z);
    sYaw = atan2f(f.x, f.z) * 57.29578f;
    sPitch = atan2f(f.y, flat) * 57.29578f;
    sOn = true;
    say("Free camera on");
}
void camPut(f32 x, f32 y, f32 z, f32 yaw, f32 pitch) {  // tests
    camSet(true);
    sPos = {x, y, z}, sYaw = yaw, sPitch = pitch;
}

void camKeys(bool overUi) {  // once per picture
    using K = nn::hid::KeyboardKey;
    if (keyTap(K::F) && !typing() && !InputHelper::isModifierHold(nn::hid::KeyboardModifier::Control) && !ImGui::GetIO().WantTextInput)
        camSet(!sOn);
    if (!isOn())
        sOn = false;
    if (!camOn())
        return;
    const ImGuiIO& io = ImGui::GetIO();
    static bool look = false;
    if (io.MouseClicked[1])
        look = !overUi && !io.WantCaptureMouse;
    if (!io.MouseDown[1])
        look = false;
    if (look) {
        sYaw -= io.MouseDelta.x * .2f;
        sPitch -= io.MouseDelta.y * .2f;
    }
    if (!overUi && !io.WantCaptureMouse && io.MouseWheel != 0)
        sSpeed = fminf(fmaxf(sSpeed * (io.MouseWheel > 0 ? 1.25f : .8f), 1), 400);
    auto stick = [](f32 v) { return fabsf(v) < .2f ? 0 : v; };
    const sead::Vector2f l = InputHelper::getLeftStick(), r = InputHelper::getRightStick();
    sYaw -= stick(r.x) * 2.5f;
    sPitch = fminf(fmaxf(sPitch + stick(r.y) * 2.5f, -89), 89);
    const bool ctrl = InputHelper::isModifierHold(nn::hid::KeyboardModifier::Control), busy = io.WantTextInput || ctrl || typing();
    auto held = [&](K k) { return !busy && InputHelper::isKeyHold(k) ? 1.f : 0.f; };
    const f32 ahead = held(K::W) - held(K::S) + stick(l.y), side = held(K::D) - held(K::A) + stick(l.x);
    const f32 up = held(K::E) - held(K::Q) + (InputHelper::isHoldZR() ? 1 : 0) - (InputHelper::isHoldZL() ? 1 : 0);
    const f32 v = sSpeed * (InputHelper::isModifierHold(nn::hid::KeyboardModifier::Shift) ? 4 : 1);
    const sead::Vector3f f = front();
    const sead::Vector3f right = {-cosf(sYaw * .01745329f), 0, sinf(sYaw * .01745329f)};
    sPos = sPos + f * (ahead * v) + right * (side * v);
    sPos.y += up * v;
}

void camBegin() {  // in front of the drawing
    al::CameraPoseUpdater* c = updater();
    sDrawn = false;
    if (!c)
        return;
    if (camOn()) {
        sCam = c;
        sead::LookAtCamera& k = c->mLookAtCamera;
        sOldPos = k.mPos, sOldAt = k.mAt, sOldUp = k.mUp;
        k.mPos = sPos, k.mAt = sPos + front() * 1000, k.mUp = {0, 1, 0};
        k.updateViewMatrix();
        sSwapped = true;
    }
    al::Scene* scene = tryGetScene();
    drawnView = al::getViewMtx(scene, 0);
    drawnProj = al::getProjectionMtx(scene, 0);
    sDrawn = true;
}
void camEnd() {
    if (!sSwapped)
        return;
    sSwapped = false;
    sead::LookAtCamera& k = sCam->mLookAtCamera;
    k.mPos = sOldPos, k.mAt = sOldAt, k.mUp = sOldUp;
    k.updateViewMatrix();
}

// everything in the stage in one number: place, speed, asleep, clipped. For tests: must not depend on the free camera
void actorReport(char* out, s32 size) {
    al::Scene* scene = tryGetScene();
    al::LiveActorGroup* all = scene && scene->mLiveActorKit ? scene->mLiveActorKit->mLiveActorGroupAllActors : nullptr;
    if (!all)
        return;
    u64 h = 0xcbf29ce484222325ull;
    s32 clipped = 0, dead = 0, num = all->getActorCount();
    auto add = [&](const void* p, u32 n) {
        for (u32 i = 0; i < n; i++)
            h = (h ^ ((const u8*)p)[i]) * 0x100000001b3ull;
    };
    for (s32 i = 0; i < num; i++) {
        const al::LiveActor* a = all->getActor(i);
        const u8 d = a->mFlags->isDead, c = a->mFlags->isClipped;
        dead += d, clipped += c;
        add(&d, 1), add(&c, 1);
        if (a->getPoseKeeper()) {
            add(&al::getTrans(a), 12);
            if (a->getPoseKeeper()->getVelocityPtr())
                add(&al::getVelocity(a), 12);
        }
    }
    const sead::LookAtCamera& k = al::getLookAtCamera(scene, 0);
    add(&k.mPos, 12), add(&k.mAt, 12);
    snprintf(out, size, "actors %d dead %d clipped %d hash %016llx free %d", num, dead, clipped, (unsigned long long)h, camOn());
}

}  // namespace studio
