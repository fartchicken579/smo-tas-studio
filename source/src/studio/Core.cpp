#include "hk/svc/api.h"
#include "studio/Tools.h"

#include "imgui.h"

#include "game/Util/PlayerCollisionUtil.h"
#include "al/Library/Controller/GamePadSystem.h"
#include "game/Util/StageInputFunction.h"

#include "nn/fs/fs_directories.h"
#include "nn/fs/fs_files.h"

#include "sead/controller/seadControllerMgr.h"
#include "sead/heap/seadHeapMgr.h"

#include "al/Library/Controller/InputFunction.h"
#include "al/Library/Controller/JoyPadAccelerometerAddon.h"
#include "al/Library/Controller/NpadController.h"
#include "al/Library/Controller/PadGyroAddon.h"
#include "al/Library/LiveActor/ActorMovementFunction.h"
#include "al/Library/LiveActor/ActorPoseUtil.h"
#include "al/Library/LiveActor/LiveActorFlag.h"
#include "al/Library/Nerve/NerveKeeper.h"
#include "al/Library/Nerve/NerveUtil.h"
#include "al/Library/Nerve/NerveStateCtrl.h"
#include "al/Library/LiveActor/LiveActorKit.h"
#include "al/Library/Scene/SceneUtil.h"
#include "al/Library/Camera/CameraUtil.h"
#include "al/Library/Memory/HeapUtil.h"

#include "game/MapObj/ChangeStageInfo.h"
#include "game/Player/HackCap.h"
#include "game/Sequence/WorldResourceLoader.h"
#include "game/Player/PlayerAnimator.h"
#include "game/System/GameDataHolder.h"
#include "game/Util/DemoUtil.h"
#include "game/Util/PlayerUtil.h"

#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cxxabi.h>
#include <typeinfo>

#include "devgui/DevGuiManager.h"
#include "helpers/GetHelper.h"
#include "helpers/InputHelper.h"
#include "helpers/fsHelper.h"
#include "custom/game/Scene/StageScene.h"
#include "smo-tas/STAS.h"
#include "stage-pause/StageSceneStateStagePause.h"

sead::BitFlag32 convertButtonsSTASToSead(sead::BitFlag64 stasPad);  // STAS.cpp

namespace nn::hid {
s32 GetKeyboardStates(KeyboardState* out, s32 num);
}

namespace studio {

Core g;
Row rows[cMaxRows];
Row other[cMaxRows];
Extra extras[128];
u8 extraData[0x4000];

static s32 sQuiet = 0;         // pictures without a change of the free memory, after a stage load
static u8 sAbs[cMaxRows + 1];  // the world stick (/absStick) as it was in front of a row
static bool sNewScene = true;  // the stage asked for by the section has been built
static bool sConsumed = false;  // a row (or the stage load) went in during this update
static constexpr s32 cSettle = 90;
static u8 sCut[cMaxRows + 1];  // this frame is in a cutscene or a door: going back never lands there (the game's extra graphics memory of a cutscene is not put back, that crashed the emulator)

void say(const char* fmt, ...) {
    va_list a;
    va_start(a, fmt);
    vsnprintf(g.note, sizeof(g.note), fmt, a);
    va_end(a);
    g.noteTime = 240;
}

bool particles = false;
bool isParticles() {
    return particles || !isOn();
}

bool isOn() {
    return g.mode != Mode::Off;
}

static al::NpadController* pad(s32 player) {
    return (al::NpadController*)sead::ControllerMgr::instance()->getController(al::getPlayerControllerPort(player));
}

static void applyRow(s32 player, const Row& r) {
    al::NpadController* c = pad(player);
    if (!c)
        return;
    const u32 held = c->mPadHold.getDirect();
    const u32 now = convertButtonsSTASToSead(sead::BitFlag64(r.buttons)).getDirect();
    c->mLeftStick = {r.lx / 32767.f, r.ly / 32767.f};
    c->mRightStick = {r.rx / 32767.f, r.ry / 32767.f};
    c->mPadTrig = now & ~held;
    c->mPadRelease = now & held;  // as STAS.cpp does it
    c->mPadHold = now;
    if (c->mPadTrig.isOnBit(sead::Controller::cPadIdx_1))
        STAS::instance()->mIsUseAbsJoystick = !STAS::instance()->mIsUseAbsJoystick;

    c->mSixAxisSensorCount = 2;
    // the shakes of TSV-TAS: {accel, gyro} for one hand; with both hands up and down turn 2 instead of 3
    static const f32 shakes[5][6] = {{0, 0, 0, 0, 0, 0}, {0, 3, 0, -3, 0, 0}, {0, 3, 0, 3, 0, 0}, {-3, 0, 0, 0, 2, 0}, {3, 0, 0, 0, -2, 0}};
    for (s32 hand = 0; hand < 2; hand++) {
        auto* accel = (al::JoyPadAccelerometerAddon*)c->getAddonByOrder(sead::ControllerDefine::cAddon_Accelerometer, hand);
        auto* gyro = (al::PadGyroAddon*)c->getAddonByOrder(sead::ControllerDefine::cAddon_Gyro, hand);
        if (!accel || !gyro)
            continue;
        const f32* s = shakes[hand == 0 || r.bothHands ? r.shake : 0];
        const f32 k = r.bothHands && (r.shake == cUp || r.shake == cDown) ? 2.f / 3.f : 1.f;
        accel->mAcceleration = {s[0], s[1], s[2]};
        gyro->mAngularVelocity = {s[3] * k, s[4], s[5]};
        gyro->mSide = {1.f, 0.f, 0.f};
        gyro->mUp = {0.f, 1.f, 0.f};
        gyro->mFront = {0.f, 0.f, 1.f};
    }
}

// both players of a frame, player 1 first (as a script does it); mine = the row of the one that is edited
static void applyBoth(s32 frame, const Row& mine) {
    const Row his = g.two && frame >= 0 && frame < g.count ? other[frame] : Row();
    applyRow(0, g.who ? his : mine);
    if (g.two)
        applyRow(1, g.who ? mine : his);
}

void restorePad(s32 frame) {
    applyBoth(frame, rows[frame]);
}

static void applyExtra(const Extra& e) {
    sead::ScopedCurrentHeapSetter heap(DevGuiManager::instance()->getHeap());
    STAS::instance()->applyCommand(new Command{.type = e.type, .size = e.size, .data = extraData + e.data});  // deletes it
}

static void addExtra(s32 frame, CommandType type, const void* data, u32 size) {
    if (g.extraCount >= 128 || g.extraUsed + size + 8 > sizeof(extraData))
        return;
    extras[g.extraCount++] = {frame, type, (u16)size, g.extraUsed};
    memcpy(extraData + g.extraUsed, data, size);
    g.extraUsed += (size + 7) & ~7u;
}

static Row padRow() {
    using B = nn::hid::NpadButton;
    static const struct {
        B b;
        s32 bit;
    } map[] = {{B::A, cSTAS_A}, {B::B, cSTAS_B}, {B::X, cSTAS_X}, {B::Y, cSTAS_Y}, {B::StickL, cSTAS_LeftStick}, {B::StickR, cSTAS_RightStick}, {B::L, cSTAS_L}, {B::R, cSTAS_R},
               {B::ZL, cSTAS_ZL}, {B::ZR, cSTAS_ZR}, {B::Plus, cSTAS_Plus}, {B::Minus, cSTAS_Minus}, {B::Left, cSTAS_DLeft}, {B::Up, cSTAS_DUp}, {B::Right, cSTAS_DRight}, {B::Down, cSTAS_DDown}};
    Row r;
    for (auto& m : map)
        if (InputHelper::isButtonHold(m.b))
            r.buttons |= 1 << m.bit;
    auto stick = [](sead::Vector2f v, s16* x, s16* y) {
        const f32 l = sqrtf(v.x * v.x + v.y * v.y);
        if (l < 0.12f)
            return;
        const f32 k = (l > 1.f ? 1.f / l : 1.f) * 32767.f;
        *x = (s16)(v.x * k);
        *y = (s16)(v.y * k);
    };
    stick(InputHelper::getLeftStick(), &r.lx, &r.ly);
    stick(InputHelper::getRightStick(), &r.rx, &r.ry);
    return r;
}

static void takePending() {  // the next frame starts with what is already there; behind the end nothing is held but what the pad holds
    g.pending = g.cur >= 0 && g.cur < g.count ? rows[g.cur] : Row();
    g.source = Core::FromRow;
}

void onSceneBuilt() {
    if (tryGetHakoniwaSequence())
        sNewScene = true;
}

// a moon was taken in this stage: seen by his pose
static bool sMoon = false;
static bool moonDemo() {
    return sMoon;
}

void onMovement(al::Scene* scene) {
    if (Row r; isOn() && !sConsumed && !isHeld() && aheadRow(&r)) {  // looking ahead: nothing of the timeline is touched
        for (s32 i = 0; i < g.extraCount; i++)
            if (extras[i].frame == ahead.from + ahead.num)
                applyExtra(extras[i]);
        besideRow(ahead.from + ahead.num, &r, false);
        applyBoth(ahead.from + ahead.num, r);
        sConsumed = true;
        return;
    }
    if (!isOn() || sConsumed || isHeld() || shouldStop())
        return;
    if (!g.began) {  // the stage load, one update in front of row 0 (as in a script)
        GameDataHolder* holder = tryGetGameDataHolder();
        if (!holder)
            return;
        if (g.here) {  // nothing is loaded: row 0 goes into the game as it stands
            dataStart(true);
            g.fresh = false;
            g.began = true;
            g.cur = 0;
        }
    }
    if (!g.began) {
        GameDataHolder* holder = tryGetGameDataHolder();
        // Out of a door, a moon or a camera pan the new stage would start with a stuck camera: let it end first
        static s32 waited = 0, calm = 0;
        Readout now;
        readOut(&now);
        // While he dies the game never takes a new stage (seen: it stood in StageSceneStateMiss for ever): he has to be back first
        StageScene* here = tryGetStageScene();
        const bool dying = here && here->mStateMiss && !((al::NerveStateBase*)here->mStateMiss)->isDead();
        calm = !dying && now.state[0] && strcmp(now.state, "Bind") ? calm + 1 : 0;
        if (calm < (moonDemo() ? 320 : 5) && ++waited < 3000) {
            applyBoth(-1, Row());
            sConsumed = true;
            return;
        }
        waited = calm = 0;
        sMoon = false;
        if (rs::isSeparatePlay(scene) != g.two) {  // as STAS does it
            HakoniwaSequence* s = tryGetHakoniwaSequence();
            if (g.two ? ControllerAppletFunction::connectControllerSeparatePlay(s->mGamePadSystem) : ControllerAppletFunction::connectControllerSinglePlay(s->mGamePadSystem))
                rs::changeSeparatePlayMode(scene, g.two);
        }
        applyBoth(-1, Row());
        dataStart(g.fresh);
        g.fresh = false;
        ChangeStageInfo info(holder, g.entr, g.stage, false, g.scenario, (ChangeStageInfo::SubScenarioType)0);
        holder->changeNextStage(&info);
        g.began = true;
        sNewScene = false;
        g.cur = 0;
        sConsumed = true;
        return;
    }
    static s32 held = 0;
    if (g.cur != 1)
        held = 0;
    if (!g.here && g.cur == 1 && !(sNewScene && scene == tryGetStageScene() && al::isLessEqualStep(scene, 1))) {  // a cutscene or a door holds the stage load back: the rows wait for the new stage
        if (++held % 300 == 299)
            say("Stuck on the game's menu? Tab, Section, tick Start without loading");
        applyBoth(-1, Row());
        sConsumed = true;
        return;
    }
    if (g.cur >= cMaxRows) {
        setMode(Mode::Paused);
        return;
    }
    if (g.mode == Mode::Record)
        g.pending = padRow();
    if (g.mode == Mode::Record || (g.mode == Mode::Paused && g.source != Core::FromRow))
        besideOff(g.cur);  // set by hand
    if (g.mode == Mode::Record || g.mode == Mode::Paused) {
        if (g.cur >= g.count) {
            rows[g.cur] = g.pending;
            g.count = g.cur + 1;
            g.dirty = true;
        } else if (!(rows[g.cur] == g.pending)) {
            rows[g.cur] = g.pending;
            g.dirty = true;
            marksOld(g.cur);
        }
    }
    snapSave(g.cur);
    sAbs[g.cur] = STAS::instance()->mIsUseAbsJoystick;
    for (s32 i = 0; i < g.extraCount; i++)
        if (extras[i].frame == g.cur)
            applyExtra(extras[i]);
    besideRow(g.cur, &rows[g.cur], true);
    applyBoth(g.cur, rows[g.cur]);
    g.cur++;
    sConsumed = true;
}

// Freezing: the scene gets LunaKit's pause nerve and later its own nerve back, with the step it had (as WindowStagePause does it)
static StageScene* sHeld = nullptr;
static al::NerveKeeper sKeeper = {nullptr, nullptr, 0};
static al::NerveStateCtrl::State* sState = nullptr;

bool isHeld() {
    return sHeld && sHeld == tryGetStageScene();
}

void hold() {
    StageScene* scene = tryGetStageScene();
    if (isHeld() || !scene || !scene->mIsAlive || !scene->getNerveKeeper() || !scene->getNerveKeeper()->mStateCtrl || !scene->mStatePause || !tryGetPlayerActorHakoniwa())
        return;
    sKeeper = *scene->getNerveKeeper();
    al::NerveStateCtrl* ctrl = scene->getNerveKeeper()->mStateCtrl;
    sState = ctrl->mCurrentState;
    scene->mStatePause->mIsPauseAudio = false;
    scene->mStatePause->mIsPaused = true;
    scene->getNerveKeeper()->mCurrentNerve = &StageSceneNrvStagePause::sInstance;
    ctrl->startState(&StageSceneNrvStagePause::sInstance);
    sHeld = scene;
}

void release() {
    if (!isHeld()) {
        sHeld = nullptr;
        return;
    }
    sHeld->mStatePause->mIsPaused = false;
    sHeld->getNerveKeeper()->mStateCtrl->tryEndCurrentState();
    *sHeld->getNerveKeeper() = sKeeper;
    sHeld->getNerveKeeper()->mStateCtrl->mCurrentState = sState;
    sHeld = nullptr;
}

// A stage that was just loaded still reads files in the background; at full speed Mario would run ahead of them. Counted in pictures: the free memory of the kingdom must stand still for a while.
static bool loading() {
    if (g.mode != Mode::Replay || g.cur != 3 || sQuiet > 45)
        return false;
    if (HakoniwaSequence* seq = tryGetHakoniwaSequence(); seq && seq->mResourceLoader && !seq->mResourceLoader->isEndLoadWorldResource()) {
        sQuiet = 0;
        return true;
    }
    static u64 last = 0;
    u64 now = 0;
    for (sead::Heap* h : {al::getWorldResourceHeap(), al::getSceneResourceHeap(), al::getSequenceHeap()})
        now += h ? h->getFreeSize() : 0;
    sQuiet = now == last ? sQuiet + 1 : 0;
    last = now;
    return sQuiet <= 45;
}

static s32 sGoTo = -1;
void askGoTo(s32 frame) {
    sGoTo = frame;
}

// The game prepares a picture, then updates, then sends the picture off. Memory may only be put back when no prepared picture uses it: one without the scene goes out first.
static s32 sEmpty = 0;  // pictures without the scene in a row
bool skipScene() {
    if (isOn() && aheadBlank())
        return true;
    if (isOn() && (g.back || g.jump >= 0 || sGoTo >= 0) && isHeld()) {
        sEmpty++;
        return true;
    }
    sEmpty = 0;
    return false;
}

static void goBack();
s32 framesToRun() {
    if (!isOn())
        return -1;
    if (const s32 a = aheadRun(); a >= 0)
        return a;
    if ((g.back || g.jump >= 0 || sGoTo >= 0) && isHeld() && sEmpty < 2)
        return 0;
    goBack();
    if (sGoTo >= 0) {
        const s32 f = sGoTo;
        sGoTo = -1;
        goTo(f);
    }
    if (g.mode == Mode::Paused && g.cur >= g.target)
        snapIdle();
    if (loading())
        return 0;
    if (g.mode == Mode::Replay) {
        // Frames that are kept have to be drawn like all others (textures are lent for a picture and given back in the next update): one update a picture near the end and near savestates
        s32 far = g.target - g.cur - 24;
        for (s32 i = 0; i < markCount; i++)
            if (marks[i].frame >= g.cur && marks[i].frame - g.cur - 4 < far)
                far = marks[i].frame - g.cur - 4;
        if ((g.began && g.cur < 8) || far <= 1 || !tryGetStageScene() || !tryGetPlayerActorHakoniwa())
            return 1;
        return far < 16 ? far : 16;
    }
    if (g.mode == Mode::Play && g.slow > 1) {
        static s32 k = 0;
        return ++k % g.slow ? 0 : 1;
    }
    return 1;
}

bool shouldStop() {
    if (const s32 a = aheadStop() ? 1 : aheadRowsLeft(); a)
        return a > 0;
    if (g.mode == Mode::Paused || g.mode == Mode::Replay)
        return g.began && g.cur >= g.target;
    if (g.mode == Mode::Play)
        return g.began && g.cur >= g.count;
    return false;
}

static bool sKeep = false;  // a look ahead ended: the input that was being set is still the next one
static Row sKeepRow;
static Core::Source sKeepSource;

void afterUpdate() {
    if (sConsumed && aheadRowsLeft() < 0) {
        sConsumed = false;
        aheadAfter();
        return;
    }
    if (sConsumed && isOn() && g.cur >= 0 && g.cur <= cMaxRows) {
        PlayerActorHakoniwa* p = tryGetStageScene() ? tryGetPlayerActorHakoniwa() : nullptr;
        al::NerveStateCtrl* c = p && p->getNerveKeeper() ? p->getNerveKeeper()->mStateCtrl : nullptr;
        al::NerveStateCtrl::State* s = c ? c->findStateInfo(p->getNerveKeeper()->getCurrentNerve()) : nullptr;
        sCut[g.cur] = !s || !s->state;
        trackNow(g.cur);
    }
    sConsumed = false;
    if (PlayerActorHakoniwa* p = tryGetPlayerActorHakoniwa(); isOn() && p && p->mAnimator && strstr(p->mAnimator->mCurAnim.cstr(), "Shine"))
        sMoon = true;
    if (!isOn() || !g.began)
        return;
    if (g.mode != Mode::Record && shouldStop() && g.mode != Mode::Paused) {
        g.mode = Mode::Paused;
        g.target = g.cur;
        takePending();
    } else if (g.mode == Mode::Paused && g.cur >= g.target && g.source != Core::FromMouse)
        takePending();
    else if (g.mode == Mode::Paused && g.source == Core::FromMouse) {  // set by hand: stays for the next frame, a shake is one frame only
        if (g.cur < g.count)
            takePending();
        else
            g.pending.shake = g.pending.bothHands = 0;
    }
    if (sKeep && g.cur >= g.target) {
        sKeep = false;
        g.pending = sKeepRow;
        g.source = sKeepSource;
    }
}

void setMode(Mode m) {
    if (!isOn() || aheadBusy())
        return;
    if (m == Mode::Play && g.cur >= g.count) {
        say("Nothing recorded after this frame");
        return;
    }
    if (m == Mode::Record)
        say("Recording live from the controller");
    g.mode = m;
    g.target = g.cur;
    if (m == Mode::Paused)
        takePending();
}

void step(s32 n) {
    if (aheadBusy())
        return;
    if (g.mode != Mode::Paused) {
        setMode(Mode::Paused);
        return;
    }
    if (g.dirty && (g.pending.buttons & (1 << cSTAS_Plus | 1 << cSTAS_Minus)))
        saveTsv();  // + one frame in front of a scene can crash the emulator: nothing may be lost then
    if (g.cur >= g.target)
        g.target = g.cur + n;
}

void stepBack() {
    if (aheadBusy())
        return;
    if (g.mode != Mode::Paused) {
        setMode(Mode::Paused);
        return;
    }
    if (g.cur > 0 && g.cur >= g.target && g.jump < 0) {
        if (backTo() >= g.cur && !sCut[g.cur - 1])  // asked first: no picture is taken away for nothing
            say("This is as far back as it goes, / replays from the start");
        else
            g.back++;
    }
}

// At the start of an update. The memory of the frame BEFORE the wanted one is put back and the game plays that one row for real: so everything that is drawn is new (drawing with
// the old lists crashed the emulator now and then: they point to memory outside the stage's heap).
extern bool sUnsure;  // Snapshot.cpp
Track oldTrack[cMaxRows + 1];
s32 oldFrom = 0, oldTo = -1;
void aheadLanded(s32 frame) {
    sKeep = true;
    sKeepRow = g.pending;
    sKeepSource = g.source;
    const bool stale = g.stale;
    sHeld = nullptr;
    g.cur = frame - 1;
    g.target = frame;
    takePending();
    g.stale = stale;
    STAS::instance()->mIsUseAbsJoystick = sAbs[g.cur];
}

static constexpr s32 cNever = 1 << 30;
static s32 sStaleFrom = cNever;  // the first row that is another one than the one that was played
static void landed(s32 frame) {  // the memory is the one in front of row (frame - 1)
    sHeld = nullptr;             // it holds the stage as it was, not frozen
    g.cur = frame - 1;
    g.mode = Mode::Paused;
    g.target = frame;
    if (frame - 1 <= sStaleFrom)  // from here on the rows of now are played
        sStaleFrom = cNever, g.stale = sUnsure;
    else
        g.stale = true;
    takePending();
    STAS::instance()->mIsUseAbsJoystick = sAbs[g.cur];
    if (trackTo >= frame) {  // the way that is being taken back stays visible
        for (s32 f = frame; f <= trackTo; f++)
            oldTrack[f] = track[f];
        if (trackTo > oldTo || oldFrom > trackTo || frame > oldTo)
            oldTo = trackTo;
        oldFrom = frame;
        trackTo = frame;
    }
}

static void goBack() {
    if (g.jump >= 0) {
        const s32 i = g.jump;
        g.jump = -1;
        g.back = 0;
        if (i < markCount && markLoad(i))
            landed(marks[i].frame);
        else if (i < markCount)
            replayTo(marks[i].frame);
        return;
    }
    if (!g.back)
        return;
    s32 to = g.cur - g.back;
    g.back = 0;
    if (to < 1)
        to = 1;
    const s32 asked = to;
    while (to > 1 && sCut[to])
        to--;
    if (!snapHas(to - 1) && asked != to) {  // the cutscene is longer than what is kept: a savestate or a replay
        askGoTo(to);
        return;
    }
    while (to < g.cur && (!snapHas(to - 1) || sCut[to]))
        to++;
    if (to >= g.cur || !snapLoad(to - 1)) {
        say("This is as far back as it goes, / replays from the start");
        return;
    }
    landed(to);
}

s32 backTo() {
    const s32 first = snapFirst();
    s32 to = first < 0 ? g.cur : first + 1 < 1 ? 1 : first + 1;
    while (to < g.cur && sCut[to])  // never into a cutscene
        to++;
    return to < g.cur ? to : g.cur;
}

void goTo(s32 frame) {
    if (frame < 0 || g.mode != Mode::Paused)
        return;
    if (frame > g.count)
        frame = g.count;
    if (frame < g.cur)
        while (frame > 1 && sCut[frame])
            frame--;
    if (frame == g.cur && !g.stale)
        return;
    if (frame > g.cur && !g.stale) {
        g.mode = Mode::Replay, g.target = frame;  // just play on
        return;
    }
    const s32 good = g.stale && frame > sStaleFrom ? sStaleFrom : frame;  // up to here what is kept fits the rows
    s32 best = -1;
    for (s32 i = 0; i < markCount; i++)
        if (marks[i].ready && marks[i].frame <= frame)
            best = i;
    if (good > 0 && good < g.cur && snapHas(good - 1) && (!g.stale || sStaleFrom < cNever) && (best < 0 || marks[best].frame <= good)) {
        g.back = g.cur - good;
        goBack();
        if (g.mode == Mode::Paused && frame > g.target)
            g.mode = Mode::Replay, g.target = frame;
        return;
    }
    if (best < 0 || !markLoad(best)) {
        replayTo(frame);
        return;
    }
    landed(marks[best].frame);
    if (frame > g.target)
        g.mode = Mode::Replay, g.target = frame;
}

void startHere() {
    if (!g.waiting)
        return;
    if (!tryGetStageScene() || !tryGetPlayerActorHakoniwa()) {
        say("Get into the game first");
        return;
    }
    if (rs::isSeparatePlay(tryGetStageScene()) != g.two) {
        say(g.two ? "Turn two player mode on in the game first" : "Turn two player mode off in the game first");
        return;
    }
    g.waiting = false;
    g.mode = Mode::Replay;
}

void setHere(bool on) {
    if (g.here == on || !(isOn() || g.waiting) || aheadBusy())
        return;
    const s32 frame = g.waiting ? g.target : g.cur;
    g.here = on;
    g.waiting = false;
    g.mode = Mode::Paused;
    saveTsv();
    replayTo(frame);
}

void replayTo(s32 frame) {
    if (!isOn() || aheadBusy())
        return;
    snapClear();
    quiet();
    sQuiet = 0;
    g.began = false;
    g.cur = -1;
    g.target = frame < 2 ? 2 : frame;  // the stage exists after 2
    if (g.target > g.count)
        g.target = g.count;
    g.stale = false;
    sStaleFrom = cNever;
    g.mode = Mode::Replay;
    if (g.here) {  // the start can not be loaded: he brings the game there himself
        if (g.dirty)
            saveTsv();
        g.waiting = true;
        g.mode = Mode::Off;
    }
    STAS::instance()->mIsUseAbsJoystick = false;
}

void rowChanged(s32 frame) {
    g.dirty = true;
    if (frame < g.cur) {
        g.stale = true;
        if (frame < sStaleFrom)
            sStaleFrom = frame;
    }
    marksOld(frame);
    if (frame == g.cur)
        g.pending = rows[frame];
    besideOff(frame);
}

void close() {
    besideOff(-1);
    if (g.dirty)
        saveTsv();
    snapClear();
    g.waiting = false;
    g.mode = Mode::Off;
    g.began = false;
    STAS::instance()->mIsUseAbsJoystick = false;
}

void clearHistory();  // Edit.cpp
static void clearTimeline() {
    besideOff(-1);
    clearHistory();
    ahead.ok = false;
    trackTo = oldTo = -1;
    snapClear();
    markCount = 0;
    axis.on = false;
    moonIndex = -1;
    g = Core();
    memset(other, 0, sizeof(other));
}

void newSection(bool here) {
    HakoniwaSequence* seq = tryGetHakoniwaSequence();
    PlayerActorHakoniwa* p = tryGetPlayerActorHakoniwa();
    if (!seq || !p || !tryGetStageScene()) {
        say("Walk Mario to the start first");
        return;
    }
    CmdTpMarCap tp;
    tp.pos = al::getTrans(p);
    tp.rot = al::getQuat(p);
    if (g.dirty)
        saveTsv();
    clearTimeline();
    snprintf(g.stage, sizeof(g.stage), "%s", getStageNameFromHakoniwa(seq).cstr());
    g.scenario = getScenarioFromHakoniwa(seq);
    if (g.scenario < 1)
        g.scenario = 1;
    for (s32 i = 1; i < 1000; i++) {  // the first free name
        snprintf(g.name, sizeof(g.name), "tas_%03d", i);
        sead::FormatFixedSafeString<128> path("sd:/smo/tas/studio/%s.tsv", g.name);
        if (!FsHelper::isFileExist(path.cstr()))
            break;
    }
    g.two = rs::isSeparatePlay(tryGetStageScene());  // as the game is now
    g.here = here;
    if (!here)
        addExtra(1, CommandType::TPMARIO, &tp, sizeof(tp));
    for (s32 i = 0; i < cSettle; i++)
        rows[i] = Row();
    g.count = cSettle;
    g.dirty = true;
    g.mode = Mode::Paused;
    replayTo(cSettle);
    startHere();  // only without a load: it stands at the start now
    say("New section %s", g.name);
}

static void swapPlayers() {
    for (s32 i = 0; i < cMaxRows; i++) {
        const Row r = rows[i];
        rows[i] = other[i], other[i] = r;
    }
}
void takePlayer(s32 who) {
    if (!g.two || who == g.who || g.mode != Mode::Paused || g.cur < g.target || aheadBusy())
        return;
    if (g.source != Core::FromRow && g.cur >= 0 && g.cur < cMaxRows && !(g.pending == Row())) {  // what was being set is not lost
        rows[g.cur] = g.pending;
        if (g.count <= g.cur)
            g.count = g.cur + 1;
        g.dirty = true;
    }
    besideOff(-1);
    swapPlayers();
    g.who = who;
    takePending();
    say("Now setting player %d%s", who + 1, who ? " (Cappy)" : "");
}
void setTwo(bool on) {
    if (g.two == on || !isOn() || aheadBusy())
        return;
    if (!on)
        takePlayer(0);
    if (!on && g.who)
        return;
    g.two = on;
    g.dirty = true;
    replayTo(g.cur);  // the mode is changed in front of the stage load
}

// ---- scripts (.stas), read into a place of their own first
struct Loaded {
    s32 count = 0, scenario = 0, extraCount = 0;
    u32 extraUsed = 0;
    bool two = false;
    char stage[64] = "", entr[32] = "-";
    Extra extras[128];
    u8 data[sizeof(extraData)];
};
static Row sIn[cMaxRows], sIn2[cMaxRows];
static Loaded sNew;

static u8* readFile(const char* path, u32* size) {  // delete[] it
    sead::ScopedCurrentHeapSetter heap(DevGuiManager::instance()->getHeap());
    FsHelper::LoadData d{.path = path};
    if (!FsHelper::isFileExist(path) || FsHelper::loadFileFromPath(d).failed())
        return nullptr;
    *size = d.bufSize;
    return (u8*)d.buffer;
}

static bool readScript(const u8* b, u32 size) {  // into sIn, sIn2, sNew
    auto rd32 = [&](u32 at) { u32 v = 0; if (at + 4 <= size) memcpy(&v, b + at, 4); return v; };
    auto rd16 = [&](u32 at) { u16 v = 0; if (at + 2 <= size) memcpy(&v, b + at, 2); return v; };
    if (size < 60 || memcmp(b, "STAS", 4))
        return false;
    sNew = Loaded();
    u32 at = 4 + 2 + 2 + 2;  // header: magic, version, addon, extras, title id (packed to 4)
    at = (at + 3) & ~3u;
    at += 8;
    const s32 frames = (s32)rd32(at + 4);
    sNew.two = b[at + 12 + 1] != 0;  // kind of the second controller
    at += 12 + 8;
    u32 n = rd16(at);
    at = (at + 2 + n + 3) & ~3u;
    n = rd32(at);
    at = (at + 4 + n + 3) & ~3u;
    n = rd32(at);
    at = (at + 4 + n + 3) & ~3u;
    s32 frame = -1, done = 0;
    Row now1, now2;
    while (at + 8 <= size) {
        const CommandType type = (CommandType)rd16(at);
        u64 len = 0;
        memcpy(&len, b + at + 2, 6);
        const u8* q = b + at + 8;
        if (len > size || at + 8 + len > size)
            return false;  // half a file
        if (type == CommandType::FRAME) {
            const s32 f = (s32)rd32(at + 8);
            for (; done < f && done < cMaxRows; done++)
                sIn[done] = now1, sIn2[done] = now2;
            frame = f;
        } else if (type == CommandType::CONTROLLER) {
            const auto* c = (const CmdController*)q;
            if (c->player < 2) {
                Row& now = c->player ? now2 : now1;
                now.buttons = c->buttons[0] | c->buttons[1] << 8;
                now.lx = (s16)c->stickL.x, now.ly = (s16)c->stickL.y, now.rx = (s16)c->stickR.x, now.ry = (s16)c->stickR.y;
            }
        } else if (type == CommandType::MOTION) {
            const auto* m = (const CmdMotion*)q;
            if (m->player < 2) {
                Row& now = m->player ? now2 : now1;
                const u8 k = m->accel.x < -1 ? cLeft : m->accel.x > 1 ? cRight : m->gyro.x < -1 ? cUp : m->gyro.x > 1 ? cDown : cNone;
                if (m->conId == 0 || m->conId == 2)
                    now.shake = k;
                if (m->conId == 1 || m->conId == 2)
                    now.bothHands = k != cNone;
            }
        } else if (type == CommandType::GO) {
            sNew.scenario = q[0];
            const u32 sl = q[4] | q[5] << 8;
            snprintf(sNew.stage, sizeof(sNew.stage), "%s", (const char*)q + 6);
            const u32 e = (6 + sl + 3) & ~3u;
            snprintf(sNew.entr, sizeof(sNew.entr), "%s", (const char*)q + e + 2);
        } else if ((type == CommandType::TPMARIO || type == CommandType::TPCAP || type == CommandType::ABSSTICK || type == CommandType::DEMO) && sNew.extraCount < 128 && sNew.extraUsed + len + 8 <= sizeof(sNew.data)) {
            sNew.extras[sNew.extraCount++] = {frame < 0 ? 0 : frame, type, (u16)len, sNew.extraUsed};
            memcpy(sNew.data + sNew.extraUsed, q, len);
            sNew.extraUsed += ((u32)len + 7) & ~7u;
        }
        at += 8 + (u32)len;
    }
    for (; done < frames && done < cMaxRows; done++)
        sIn[done] = now1, sIn2[done] = now2;
    sNew.count = done;
    return done > 0;
}
static void takeExtras() {
    memcpy(extras, sNew.extras, sizeof(extras));
    memcpy(extraData, sNew.data, sizeof(extraData));
    g.extraCount = sNew.extraCount, g.extraUsed = sNew.extraUsed;
}

bool openHere = false;
bool openScript(const char* file) {
    if (!tryGetStageScene() || !tryGetPlayerActorHakoniwa()) {
        say("Get into the game first");
        return false;
    }
    char path[192];
    snprintf(path, sizeof(path), "sd:/smo/tas/scripts/%s", file);
    u32 size = 0;
    u8* b = readFile(path, &size);
    const bool ok = b && readScript(b, size);
    delete[] b;
    if (!ok) {
        say(b ? "%s is not a script" : "Could not read %s", file);
        return false;
    }
    if (g.dirty)
        saveTsv();
    clearTimeline();
    memcpy(rows, sIn, sizeof(Row) * sNew.count);
    memcpy(other, sIn2, sizeof(Row) * sNew.count);
    g.count = sNew.count, g.two = sNew.two;
    takeExtras();
    if (sNew.stage[0]) {
        g.scenario = sNew.scenario;
        snprintf(g.stage, sizeof(g.stage), "%s", sNew.stage);
        snprintf(g.entr, sizeof(g.entr), "%s", sNew.entr);
    }
    snprintf(g.source_, sizeof(g.source_), "%s", file);
    liveSeen(true);
    snprintf(g.name, sizeof(g.name), "%s", file);
    if (char* dot = strstr(g.name, ".stas"))
        *dot = 0;
    char plain[sizeof(g.name)];
    snprintf(plain, sizeof(plain), "%s", g.name);
    for (s32 i = 2; i < 1000; i++) {  // never over an earlier version of his
        sead::FormatFixedSafeString<128> taken("sd:/smo/tas/studio/%s.tas", g.name);
        if (!FsHelper::isFileExist(taken.cstr()))
            break;
        snprintf(g.name, sizeof(g.name), "%.40s_%d", plain, i);
    }
    if (!g.stage[0])
        snprintf(g.stage, sizeof(g.stage), "%s", getStageNameFromHakoniwa(tryGetHakoniwaSequence()).cstr());
    g.here = openHere;
    g.mode = Mode::Paused;
    replayTo(0);
    say(g.two ? "Opened %s, two players" : "Opened %s", g.name);
    return true;
}

// ---- live: the script this section was opened from is watched. Changed outside (spreadsheet), its rows come in, the savestates in front of the first change stay, and the game plays up to the frame he was on
bool liveOn = true;
static u64 sLiveHash = 0, sLiveNew = 0;
static u64 hashOf(const u8* b, u32 n) {
    u64 h = 0xcbf29ce484222325ull ^ n;
    for (u32 i = 0; i < n; i++)
        h = (h ^ b[i]) * 0x100000001b3ull;
    return h;
}
void liveSeen(bool now) {  // what the file holds is what we have
    char path[192];
    snprintf(path, sizeof(path), "sd:/smo/tas/scripts/%s", g.source_);
    u32 size = 0;
    u8* b = now && g.source_[0] ? readFile(path, &size) : nullptr;
    sLiveHash = sLiveNew = b ? hashOf(b, size) : 0;
    delete[] b;
}
static bool sameExtra(const Extra& a, const u8* ad, const Extra& b, const u8* bd) { return a.frame == b.frame && a.type == b.type && a.size == b.size && !memcmp(ad + a.data, bd + b.data, a.size); }
static void liveTake() {
    if (g.who)
        swapPlayers(), g.who = 0;
    const bool other_ = sNew.two != g.two || (sNew.stage[0] && (strcmp(sNew.stage, g.stage) || strcmp(sNew.entr, g.entr) || sNew.scenario != g.scenario));
    s32 first = 0, differ = 0;
    const s32 most = sNew.count > g.count ? sNew.count : g.count;
    for (s32 i = most - 1; i >= 0; i--)
        if (i >= sNew.count || i >= g.count || !(sIn[i] == rows[i]) || !(sIn2[i] == other[i]))
            first = i, differ++;
    if (!differ)
        first = most;
    for (s32 i = 0; i < 128 && (i < sNew.extraCount || i < g.extraCount); i++) {  // a changed /tp and so on counts from its frame
        const bool a = i < sNew.extraCount, b = i < g.extraCount;
        if (a && b && sameExtra(sNew.extras[i], sNew.data, extras[i], extraData))
            continue;
        const s32 f = a && b ? (sNew.extras[i].frame < extras[i].frame ? sNew.extras[i].frame : extras[i].frame) : a ? sNew.extras[i].frame : extras[i].frame;
        differ++;
        if (f < first)
            first = f;
        break;
    }
    if (!differ && !other_)
        return;
    remember();
    besideOff(-1);
    const s32 was = g.cur;
    memcpy(rows, sIn, sizeof(Row) * sNew.count);
    memcpy(other, sIn2, sizeof(Row) * sNew.count);
    if (g.count > sNew.count)
        memset(other + sNew.count, 0, sizeof(Row) * (g.count - sNew.count));
    g.count = sNew.count, g.two = sNew.two;
    takeExtras();
    if (sNew.stage[0]) {
        g.scenario = sNew.scenario;
        snprintf(g.stage, sizeof(g.stage), "%s", sNew.stage);
        snprintf(g.entr, sizeof(g.entr), "%s", sNew.entr);
    }
    rowChanged(first);
    g.dirty = true;
    takePending();
    ahead.ok = false;
    const s32 to = was > g.count ? g.count : was;
    if (other_ || first < 3)
        replayTo(to);  // the start itself is another one
    else if (first < was)
        askGoTo(to);
    say("Script changed from frame %d on", first);
}
static void liveLook() {  // once per picture
    static s32 t = 0;
    if (!liveOn || !g.source_[0] || ++t % 20 || g.mode != Mode::Paused || g.cur < g.target || g.back || g.jump >= 0 || sGoTo >= 0 || aheadBusy() || typing() || landingBusy())
        return;
    char path[192];
    snprintf(path, sizeof(path), "sd:/smo/tas/scripts/%s", g.source_);
    u32 size = 0;
    u8* b = readFile(path, &size);
    if (!b)
        return;
    const u64 h = hashOf(b, size);
    if (h != sLiveHash && h == sLiveNew) {  // the same twice: whoever writes it is done
        sLiveHash = h;
        if (readScript(b, size))
            liveTake();
        else
            say("%s could not be read, waiting for the next change", g.source_);
    }
    sLiveNew = h;
    delete[] b;
}

struct ProjectHead {
    char magic[8];
    s32 count, extraCount, markCount, scenario, zero, cur;
    u32 extraUsed;
    char stage[64], entr[32];
};
static const char cFrom[8] = {'S', 'C', 'R', 'I', 'P', 'T', 0, 0};  // the script it was opened from
static const char cTwo[8] = {'P', 'L', 'A', 'Y', 'E', 'R', '2', 0};
static bool readSecond(nn::fs::FileHandle f, s64 size, const ProjectHead& h, Row* out) {  // false = a section for one player
    const s64 at = sizeof(h) + sizeof(Row) * h.count + sizeof(Extra) * h.extraCount + h.extraUsed + sizeof(s32) * h.markCount;
    char mark[8];
    if (size < at + 8 + (s64)sizeof(Row) * h.count || nn::fs::ReadFile(f, at, mark, 8).IsFailure() || memcmp(mark, cTwo, 8))
        return false;
    return !h.count || nn::fs::ReadFile(f, at + 8, out, sizeof(Row) * h.count).IsSuccess();
}
void saveProject() {
    sead::FormatFixedSafeString<128> path("sd:/smo/tas/studio/%s.tas", g.name);
    static ProjectHead h;
    memcpy(h.magic, "TASSTUD1", 8);
    h.count = g.count, h.extraCount = g.extraCount, h.markCount = markCount, h.scenario = g.scenario, h.zero = g.zero, h.cur = g.cur, h.extraUsed = g.extraUsed;
    memcpy(h.stage, g.stage, sizeof(h.stage));
    memcpy(h.entr, g.entr, sizeof(h.entr));
    h.entr[31] = g.here;  // (older versions read a 0 there)
    static s32 frames[cMaxMarks];
    for (s32 i = 0; i < markCount; i++)
        frames[i] = marks[i].frame;
    const struct {
        const void* at;
        size_t size;
    } parts[] = {{&h, sizeof(h)}, {g.who ? other : rows, sizeof(Row) * g.count}, {extras, sizeof(Extra) * g.extraCount}, {extraData, g.extraUsed}, {frames, sizeof(s32) * markCount},
                 {cTwo, g.two ? sizeof(cTwo) : 0}, {g.who ? rows : other, g.two ? sizeof(Row) * g.count : 0}, {cFrom, g.source_[0] ? sizeof(cFrom) : 0}, {g.source_, g.source_[0] ? sizeof(g.source_) : 0}};
    if (FsHelper::isFileExist(path.cstr()))
        nn::fs::DeleteFile(path.cstr());
    nn::fs::FileHandle f;
    if (nn::fs::CreateFile(path.cstr(), 0).IsFailure() || nn::fs::OpenFile(&f, path.cstr(), nn::fs::OpenMode_Write | nn::fs::OpenMode_Append).IsFailure())
        return;
    s64 pos = 0;
    for (auto& p : parts)
        if (p.size) {
            nn::fs::WriteFile(f, pos, p.at, p.size, nn::fs::WriteOption::CreateOption(nn::fs::WriteOptionFlag_Flush));
            pos += p.size;
        }
    nn::fs::CloseFile(f);
}

bool projectRows(const char* path) {
    nn::fs::FileHandle f;
    static ProjectHead h;
    if (nn::fs::OpenFile(&f, path, nn::fs::OpenMode_Read).IsFailure())
        return false;
    s64 size = 0;
    nn::fs::GetFileSize(&size, f);
    Row *in = sIn, *in2 = sIn2;
    const bool ok = size >= (s64)sizeof(h) && nn::fs::ReadFile(f, 0, &h, sizeof(h)).IsSuccess() && !memcmp(h.magic, "TASSTUD1", 8) && h.count >= 0 && h.count <= cMaxRows &&
                    size >= (s64)(sizeof(h) + sizeof(Row) * h.count) && (!h.count || nn::fs::ReadFile(f, sizeof(h), in, sizeof(Row) * h.count).IsSuccess());
    const bool two = ok && g.two && readSecond(f, size, h, in2);
    nn::fs::CloseFile(f);
    if (!ok)
        return false;
    if (g.who)
        swapPlayers(), g.who = 0;
    s32 first = 0;
    while (first < h.count && first < g.count && in[first] == rows[first] && (!two || in2[first] == other[first]))
        first++;
    memcpy(rows, in, sizeof(Row) * h.count);
    if (two)
        memcpy(other, in2, sizeof(Row) * h.count);
    const bool same = first == h.count && first == g.count;
    g.count = h.count;
    if (!same)
        rowChanged(first);
    g.pending = g.cur >= 0 && g.cur < g.count ? rows[g.cur] : Row();
    g.source = Core::FromRow;
    return true;
}

bool openProject(const char* file) {
    if (!tryGetStageScene() || !tryGetPlayerActorHakoniwa()) {
        say("Get into the game first");
        return false;
    }
    sead::FormatFixedSafeString<192> path("sd:/smo/tas/studio/%s", file);
    nn::fs::FileHandle f;
    static ProjectHead h;
    if (nn::fs::OpenFile(&f, path.cstr(), nn::fs::OpenMode_Read).IsFailure()) {
        say("Could not read %s", file);
        return false;
    }
    s64 size = 0, pos = sizeof(h);
    nn::fs::GetFileSize(&size, f);
    const bool ok = size >= (s64)sizeof(h) && nn::fs::ReadFile(f, 0, &h, sizeof(h)).IsSuccess() && !memcmp(h.magic, "TASSTUD1", 8) && h.count >= 0 && h.count <= cMaxRows && h.extraCount >= 0 && h.extraCount <= 128 &&
                    h.extraUsed <= sizeof(extraData) && h.markCount >= 0 && h.markCount <= cMaxMarks &&
                    size >= (s64)(sizeof(h) + sizeof(Row) * h.count + sizeof(Extra) * h.extraCount + h.extraUsed + sizeof(s32) * h.markCount);
    if (!ok) {
        nn::fs::CloseFile(f);
        say("%s is not a section", file);
        return false;
    }
    if (g.dirty)
        saveTsv();
    clearTimeline();
    static s32 frames[cMaxMarks];
    const struct {
        void* at;
        size_t size;
    } parts[] = {{rows, sizeof(Row) * h.count}, {extras, sizeof(Extra) * h.extraCount}, {extraData, h.extraUsed}, {frames, sizeof(s32) * h.markCount}};
    for (auto& p : parts)
        if (p.size) {
            nn::fs::ReadFile(f, pos, p.at, p.size);
            pos += p.size;
        }
    g.two = readSecond(f, size, h, other);
    if (char mark[8]; size >= (s64)(sizeof(cFrom) + sizeof(g.source_)) && nn::fs::ReadFile(f, size - sizeof(g.source_) - 8, mark, 8).IsSuccess() && !memcmp(mark, cFrom, 8)) {
        nn::fs::ReadFile(f, size - sizeof(g.source_), g.source_, sizeof(g.source_));
        g.source_[sizeof(g.source_) - 1] = 0;
    }
    liveSeen(true);  // his own changes since then stay; only a new change of the script comes in
    nn::fs::CloseFile(f);
    g.count = h.count, g.extraCount = h.extraCount, g.scenario = h.scenario, g.zero = h.zero, g.extraUsed = h.extraUsed;
    memcpy(g.stage, h.stage, sizeof(g.stage));
    memcpy(g.entr, h.entr, sizeof(g.entr));
    g.here = h.entr[31] == 1;
    g.stage[63] = g.entr[31] = 0;
    for (s32 i = 0; i < h.markCount; i++)
        marks[markCount++] = Mark{.frame = frames[i], .slot = i};
    snprintf(g.name, sizeof(g.name), "%s", file);
    if (char* dot = strstr(g.name, ".tas"))
        *dot = 0;
    g.mode = Mode::Paused;
    replayTo(h.cur);
    say("Opened %s", g.name);
    return true;
}

void deleteSection(const char* file) {
    char base[96], path[160];
    snprintf(base, sizeof(base), "%.60s", file);
    if (char* dot = strstr(base, ".tas"))
        *dot = 0;
    if (!base[0])
        return;
    if (!strcmp(base, g.name) && (isOn() || g.waiting)) {  // the open one: it must not save itself again
        g.dirty = false;
        close();
    }
    auto drop = [&](const char* end) {
        snprintf(path, sizeof(path), "sd:/smo/tas/studio/%s%s", base, end);
        return FsHelper::isFileExist(path) && nn::fs::DeleteFile(path).IsSuccess();
    };
    const bool ok = drop(".tas");
    drop(".tsv");
    for (s32 i = 1; i < 100; i++)
        for (const char* kind : {"tas", "way"}) {
            char end[16];
            snprintf(end, sizeof(end), "~v%d.%s", i, kind);
            drop(end);
        }
    say(ok ? "Deleted %s" : "Could not delete %s", base);
}

static const char* const cButtonNames[16] = {"a", "b", "x", "y", "ls", "rs", "l", "r", "zl", "zr", "+", "-", "dp-l", "dp-u", "dp-r", "dp-d"};

void saveTsv() {
    nn::fs::CreateDirectory("sd:/smo/tas/studio");
    sead::FormatFixedSafeString<128> path("sd:/smo/tas/studio/%s.tsv", g.name);
    if (FsHelper::isFileExist(path.cstr()))
        nn::fs::DeleteFile(path.cstr());
    nn::fs::FileHandle h;
    if (nn::fs::CreateFile(path.cstr(), 0).IsFailure() || nn::fs::OpenFile(&h, path.cstr(), nn::fs::OpenMode_Write | nn::fs::OpenMode_Append).IsFailure()) {
        say("Could not save %s", g.name);
        return;
    }
    static char buf[0x4000];
    s32 used = 0;
    s64 pos = 0;
    auto flush = [&]() {
        nn::fs::WriteFile(h, pos, buf, used, nn::fs::WriteOption::CreateOption(nn::fs::WriteOptionFlag_Flush));
        pos += used;
        used = 0;
    };
    auto put = [&](const char* fmt, auto... a) {
        if (used > (s32)sizeof(buf) - 512)
            flush();
        used += snprintf(buf + used, sizeof(buf) - used, fmt, a...);
    };
    if (!g.here)  // without a stage the script starts in the game as it is, in LunaKit too
        put("$stage=%s\n$scen=%d\n$entr=%s\n", (const char*)g.stage, g.scenario, (const char*)g.entr);
    if (g.two)
        put("$is2P=true\n");
    const Row *one = g.who ? other : rows, *two = g.who ? rows : other;
    auto same = [&](s32 a, s32 b) { return one[a] == one[b] && (!g.two || two[a] == two[b]); };
    auto extraAt = [&](s32 f) {
        for (s32 i = 0; i < g.extraCount; i++)
            if (extras[i].frame == f)
                return true;
        return false;
    };
    for (s32 i = 0; i < g.count;) {
        for (s32 e = 0; e < g.extraCount; e++) {
            if (extras[e].frame != i)
                continue;
            const u8* q = extraData + extras[e].data;
            if (extras[e].type == CommandType::ABSSTICK)
                put("/absStick %s\n", q[0] ? "true" : "false");
            else if (extras[e].type == CommandType::DEMO)
                put("/demo %s\n", q[0] ? "true" : "false");
            else {
                const f32* v = (const f32*)q;
                put("/%s %.9g %.9g %.9g %.9g %.9g %.9g %.9g\n", extras[e].type == CommandType::TPCAP ? "ctp" : "tp", v[0], v[1], v[2], v[3], v[4], v[5], v[6]);
            }
        }
        s32 n = 1;
        while (i + n < g.count && same(i + n, i) && !extraAt(i + n))
            n++;
        put("%d", n);
        for (s32 player = 0; player < (g.two ? 2 : 1); player++) {  // player 2: a c in front of everything
            const Row& r = player ? two[i] : one[i];
            const char* c = player ? "c" : "";
            for (s32 k = 0; k < 16; k++)
                if (r.buttons >> k & 1)
                    put("\t%s%s", c, cButtonNames[k]);
            if (r.lx || r.ly)
                put("\t%slsx(%d; %d)", c, r.lx, r.ly);
            if (r.rx || r.ry)
                put("\t%srsx(%d; %d)", c, r.rx, r.ry);
            if (r.shake) {
                const char d = "?udlr"[r.shake];
                r.bothHands ? put("\t%sm-%c%c", c, d, d) : put("\t%sm-%c", c, d);
            }
        }
        put("\n");
        i += n;
    }
    flush();
    nn::fs::CloseFile(h);
    saveProject();
    g.dirty = false;
}

void readOut(Readout* o) {
    *o = Readout();
    static sead::Vector3f last;
    static s32 lastFrame = -1;
    static f32 moved = 0;
    static sead::Vector3f lastVel, more;
    static bool moreOk = false;
    PlayerActorHakoniwa* p = tryGetStageScene() ? tryGetPlayerActorHakoniwa() : nullptr;
    if (!p)
        return;
    o->ok = true;
    o->pos = al::getTrans(p);
    o->vel = al::getVelocity(p);
    const sead::Quatf& q = al::getQuat(p);
    o->yaw = atan2f(2 * (q.x * q.z + q.w * q.y), 1 - 2 * (q.x * q.x + q.y * q.y)) * 57.29578f;
    if (lastFrame != g.cur) {
        moved = sqrtf((o->pos.x - last.x) * (o->pos.x - last.x) + (o->pos.z - last.z) * (o->pos.z - last.z));
        more = o->vel - lastVel;
        moreOk = lastFrame == g.cur - 1;
        last = o->pos;
        lastVel = o->vel;
        lastFrame = g.cur;
    }
    o->moved = moved;
    if (g.cur > 0 && trackTo >= g.cur && !track[g.cur - 1].cut)  // right after going back too
        o->moved = hypotf(track[g.cur].pos.x - track[g.cur - 1].pos.x, track[g.cur].pos.z - track[g.cur - 1].pos.z);
    o->more = more;
    o->moreOk = moreOk;
    o->ground = rs::isPlayerOnGround(p);
    if (o->ground && p->getPlayerCollision())
        o->normal = rs::getCollidedGroundNormal(p->getPlayerCollision());
    if (p->mHackCap) {
        o->cap = al::getTrans(p->mHackCap);
        o->capOut = !p->mHackCap->mFlags->isModelHidden;
    }
    if (p->mAnimator)
        snprintf(o->anim, sizeof(o->anim), "%s", p->mAnimator->mCurAnim.cstr());
    if (!p->getNerveKeeper() || !p->getNerveKeeper()->mStateCtrl)
        return;
    al::NerveStateCtrl::State* st = p->getNerveKeeper()->mStateCtrl->findStateInfo(p->getNerveKeeper()->getCurrentNerve());
    if (!st || !st->state || !st->state->getNerveKeeper())
        return;
    o->step = p->getNerveKeeper()->getCurrentStep();
    int status;
    if (char* s = abi::__cxa_demangle(typeid(*st->state).name(), nullptr, nullptr, &status)) {
        snprintf(o->state, sizeof(o->state), "%s", strncmp(s, "PlayerState", 11) ? s : s + 11);
        free(s);
    }
    if (const al::Nerve* n = st->state->getNerveKeeper()->getCurrentNerve())
        if (char* s = abi::__cxa_demangle(typeid(*n).name(), nullptr, nullptr, &status)) {
            const char* k = strstr(s, "Nrv");
            snprintf(o->nerve, sizeof(o->nerve), "%s", k ? k + 3 : s);
            free(s);
        }
}

// ---- keys

void placeMark() {
    if (g.mode != Mode::Paused || g.cur < 2 || g.cur < g.target)
        return;
    if (sCut[g.cur])
        say("No savestates inside a cutscene");
    else
        markToggle(g.cur);
}

// Taps on . and , are counted from the keyboard's own history (the last 16 samples): a short tap can begin and end while a step is computed
static s32 sTapNext = 0, sTapBack = 0, sTapsSeen = 0, sTapsBackSeen = 0, sSamples = 0;
static u64 sMostSamples = 0;
static volatile bool sNextHeld = false, sBackHeld = false;
static volatile s32 sHeardNext = 0, sHeardBack = 0;  // only the listener writes these
static volatile u8 sHeard[256];                    // taps of every key, counted round and round
static u8 sKeySeen[256];
static bool sTapped[256];  // since the last picture
static void listen(void*) {  // a thread of its own: a step takes up to 100 ms and the history of the keyboard only holds about 20
    using K = nn::hid::KeyboardKey;
    static nn::hid::KeyboardState s[16];
    u64 seen = 0;
    bool next = false, back = false;
    while (true) {
        const s32 n = nn::hid::GetKeyboardStates(s, 16);
        sSamples = n;
        for (s32 i = n - 1; i >= 0; i--) {  // the newest is first
            if (s[i].mSamplingNumber <= seen)
                continue;
            if (seen && s[i].mSamplingNumber - seen > sMostSamples)
                sMostSamples = s[i].mSamplingNumber - seen;
            seen = s[i].mSamplingNumber;
            const bool a = s[i].mKeys.Test((u64)K::Period), b = s[i].mKeys.Test((u64)K::Comma);
            if (a && !next)
                sHeardNext = sHeardNext + 1;
            if (b && !back)
                sHeardBack = sHeardBack + 1;
            next = a, back = b;
            static bool was[256];
            for (s32 k = 0; k < 232; k++) {
                const bool now = s[i].mKeys.Test((u64)k);
                if (now && !was[k])
                    sHeard[k] = sHeard[k] + 1;
                was[k] = now;
            }
        }
        sNextHeld = next, sBackHeld = back;
        hk::svc::SleepThread(4000000);
    }
}
bool keyTap(nn::hid::KeyboardKey k) {  // tapped since the last picture, however short
    return sTapped[(u8)k];
}
static void hearKeys() {  // once per picture
    static bool started = false;
    if (!started) {
        started = true;
        alignas(0x1000) static u8 stack[0x4000];
        static nn::os::ThreadType thread;
        if (nn::os::CreateThread(&thread, listen, nullptr, stack, sizeof(stack), 10, 2).IsSuccess())
            nn::os::StartThread(&thread);
    }
    for (s32 i = 0; i < 256; i++) {
        const u8 now = sHeard[i];
        sTapped[i] = now != sKeySeen[i];
        sKeySeen[i] = now;
    }
}
static void countTaps() {
    static s32 held = 0;
    const bool next = sNextHeld, back = sBackHeld;
    sTapNext += sHeardNext - sTapsSeen;
    sTapsSeen = sHeardNext;
    sTapBack += sHeardBack - sTapsBackSeen;
    sTapsBackSeen = sHeardBack;
    held = (next || back) && !typing() ? held + 1 : 0;
    if (held > 20 && held % 3 == 0 && g.cur >= g.target && !g.back)  // held down
        next ? sTapNext++ : sTapBack++;
    if (sTapNext > 8)
        sTapNext = 8;
    if (sTapBack > 8)
        sTapBack = 8;
}

// tests drive the tool through sd:/smo/tas/studio_cmd.txt (one word each: n . , / p r s q, open:<file>, to:<frame>, wait, row:<buttons>:<lx>:<ly>:<shake>:<both>) and read studio_out.txt
void memoryReport(char* out, s32 size);
extern bool sOff;
extern s32 sNap;
static char sCmd[2048];
static char* sAt = nullptr;
static void commandFile() {
    static s32 t = 0;
    static s64 outPos = 0;
    if (!sAt) {
        if (++t % 15 || !FsHelper::isFileExist("sd:/smo/tas/studio_cmd.txt"))
            return;
        nn::fs::FileHandle h;
        if (nn::fs::OpenFile(&h, "sd:/smo/tas/studio_cmd.txt", nn::fs::OpenMode_Read).IsFailure())
            return;
        s64 size = 0;
        nn::fs::GetFileSize(&size, h);
        if (size > (s64)sizeof(sCmd) - 1)
            size = sizeof(sCmd) - 1;
        nn::fs::ReadFile(h, 0, sCmd, size);
        sCmd[size] = 0;
        nn::fs::CloseFile(h);
        nn::fs::DeleteFile("sd:/smo/tas/studio_cmd.txt");
        nn::fs::DeleteFile("sd:/smo/tas/studio_out.txt");
        nn::fs::CreateFile("sd:/smo/tas/studio_out.txt", 0);
        outPos = 0;
        sAt = sCmd;
    }
    if (isOn() && (g.mode != Mode::Paused || g.cur < g.target || g.back || g.jump >= 0 || sGoTo >= 0 || aheadBusy() || landingBusy()))
        return;  // busy
    Readout r;
    readOut(&r);
    static char report[1200];
    static char line[1700];
    const s32 n = snprintf(line, sizeof(line), "%d %d %d %.9g %.9g %.9g %.9g %.9g %.9g %.9g %.9g %.9g %s/%s/%s stale%d %s | %s\n", (int)g.mode, g.cur, g.count, r.pos.x, r.pos.y, r.pos.z, r.vel.x, r.vel.y, r.vel.z,
                           r.cap.x, r.cap.y, r.cap.z, r.state, r.nerve, r.anim, g.stale, g.note, report);
    report[0] = 0;
    if (ahead.ok && !report[0]) {
        const Track& e = ahead.at[ahead.num];
        snprintf(report, sizeof(report), "ahead %d+%d: %.9g %.9g %.9g flat %.4f up %.4f best %.4f = %.4f of %d", ahead.from, ahead.num, e.pos.x, e.pos.y, e.pos.z, e.flat, e.up, finder.bestAngle, finder.best, finder.tries);
    }
    nn::fs::FileHandle h;
    if (nn::fs::OpenFile(&h, "sd:/smo/tas/studio_out.txt", nn::fs::OpenMode_Write | nn::fs::OpenMode_Append).IsSuccess()) {
        nn::fs::WriteFile(h, outPos, line, n, nn::fs::WriteOption::CreateOption(nn::fs::WriteOptionFlag_Flush));
        outPos += n;
        nn::fs::CloseFile(h);
    }
    while (*sAt == ' ' || *sAt == '\n' || *sAt == '\r')
        sAt++;
    if (!*sAt) {
        sAt = nullptr;
        nn::fs::CreateFile("sd:/smo/tas/studio_done.txt", 0);
        return;
    }
    char w[200] = {};
    for (s32 i = 0; *sAt && *sAt != ' ' && *sAt != '\n' && *sAt != '\r'; sAt++)
        if (i < 199)
            w[i++] = *sAt;
    if (!strncmp(w, "here:", 5)) {  // here:1 = the next script without a load, here:2 / here:3 = the open one off / on
        const s32 k = atoi(w + 5);
        k < 2 ? (void)(openHere = k) : setHere(k == 3);
        snprintf(report, sizeof(report), "here %d waiting %d", g.here, g.waiting);
    } else if (!strncmp(w, "nums:", 5))
        numbersAs(w[5] == '1');
    else if (!strncmp(w, "delete:", 7))
        deleteSection(w + 7);
    else if (!strncmp(w, "open:", 5))
        openScript(w + 5);
    else if (!strncmp(w, "to:", 3))
        replayTo(atoi(w + 3));
    else if (!strncmp(w, "move:", 5)) {
        int i = 0, k = 0;
        float a = 0;
        sscanf(w + 5, "%d:%f:%d", &i, &a, &k);
        i = i == 90 ? 6 : i == 91 ? 12 : i >= 11 ? i + 2 : i >= 6 ? i + 1 : i;  // the tests count without the later added numbers 6 and 12
        movePut(i, a, k);
    } else if (!strncmp(w, "kind:", 5)) {  // kind:goal:row:look:from:to[:x:y:z:radius]
        int k, go, row, lk;
        float a, b, x = 0, y = 0, z = 0, r = 60;
        if (sscanf(w + 5, "%d:%d:%d:%d:%f:%f:%f:%f:%f:%f", &k, &go, &row, &lk, &a, &b, &x, &y, &z, &r) >= 6) {
            finder.kind = (Kind)k, finder.goal = (Goal)go, finder.rowFrom = row, finder.look = lk, finder.from = a, finder.to = b, finder.radius = r;
            finder.point = {x, y, z};
            finderStart();
        }
    } else if (!strncmp(w, "set:", 4)) {  // set:frame:count:buttons:lx:ly:shake:both = rows by hand
        int f, n, b, x, y, s, k;
        if (sscanf(w + 4, "%d:%d:%d:%d:%d:%d:%d", &f, &n, &b, &x, &y, &s, &k) == 7 && f >= 0) {
            for (int i = f; i < f + n && i < cMaxRows; i++) {
                while (g.count <= i)
                    rows[g.count++] = Row();
                rows[i].buttons = b, rows[i].lx = x, rows[i].ly = y, rows[i].rx = rows[i].ry = 0, rows[i].shake = s, rows[i].bothHands = k;
            }
            rowChanged(f);
        }
    } else if (!strcmp(w, "way")) {  // the last look ahead, a line per frame: frame x y z flat up ground cut cap
        static char out[64000];
        s32 n = 0;
        for (s32 i = 0; i <= ahead.num && n < (s32)sizeof(out) - 120; i++) {
            const Track& a = ahead.at[i];
            n += snprintf(out + n, sizeof(out) - n, "%d %.3f %.3f %.3f %.3f %.3f %d %d %d\n", ahead.from + i, a.pos.x, a.pos.y, a.pos.z, a.flat, a.up, a.ground, a.cut, a.capOut);
        }
        FsHelper::writeFileToPath(out, n, "sd:/smo/tas/way.txt");
    } else if (!strcmp(w, "fx"))
        particles = !particles;
    else if (!strcmp(w, "keep"))
        versionKeep();
    else if (!strncmp(w, "compare:", 8))
        versionsLook(), versionCompare(atoi(w + 8));
    else if (!strncmp(w, "take:", 5))
        versionsLook(), versionTake(atoi(w + 5));
    else if (!strcmp(w, "gain")) {
        f32 a = 0, b = 0;
        const bool ok = versionGain(g.cur, &a, &b);
        snprintf(report, sizeof(report), "gain %d %.3f away %.2f of %s to %d | here %.1f %.1f its %.1f %.1f cut %d %d", ok, a, b, refName, refTo, track[g.cur].pos.x, track[g.cur].pos.z, refTrack[g.cur].pos.x, refTrack[g.cur].pos.z, track[g.cur].cut, refTrack[g.cur].cut);
    } else if (!strncmp(w, "menu:", 5))
        openMenu(atoi(w + 5));
    else if (!strncmp(w, "load:", 5))
        openProject(w + 5);
    else if (!strncmp(w, "show:", 5)) {
        const char* s = w + 5;
        showTriangles = strchr(s, 't'), showFeet = strchr(s, 'f'), showArrows = strchr(s, 'a'), showBody = strchr(s, 'b'), showWallInfo = strchr(s, 'w'), showPath = strchr(s, 'p');
    } else if (!strncmp(w, "edit:", 5))  // edit:field, then tap:key
        typeStart(atoi(w + 5));
    else if (!strncmp(w, "tap:", 4)) {
        const s32 k = atoi(w + 4) & 255;
        sHeard[k] = sHeard[k] + 1;
        if (k == (s32)nn::hid::KeyboardKey::Period)
            sHeardNext = sHeardNext + 1;
    } else if (!strncmp(w, "select:", 7))
        sscanf(w + 7, "%d:%d", &selectFrom, &selectTo);
    else if (!strncmp(w, "beside:", 7)) {  // for move:90: degrees beside his velocity, left = +; follow
        int f = 0;
        sscanf(w + 7, "%f:%d", &besideAngle, &f), besideFollow = f;
    } else if (!strncmp(w, "land:", 5)) {  // land:what:count:thrown:beside:look:times
        landing = Landing();
        sscanf(w + 5, "%d:%d:%d:%f:%d:%d", &landing.what, &landing.count, &landing.thrown, &landing.beside, &landing.look, &landing.times);
        landingStart();
    } else if (!strncmp(w, "moon:", 5)) {  // moon:n = the n-th nearest one, moon:? = report
        if (w[5] != '?') {
            moonPick(atoi(w + 5));
        }
        MoonTouch t;
        const bool ok = moonLook(&t);
        s32 n = snprintf(report, sizeof(report), "moon %d ok %d at %.3f %.3f %.3f r %.2f gap %.4f part %d wait %d awake %d", moonIndex, ok, t.moon.x, t.moon.y, t.moon.z, t.radius, t.gap, t.part, t.wait, t.awake);
        for (s32 i = 0; i < t.num; i++)
            n += snprintf(report + n, sizeof(report) - n, " ball %.3f %.3f %.3f %.1f", t.ball[i].x, t.ball[i].y, t.ball[i].z, t.ballRadius[i]);
        moonBalls(report + n, sizeof(report) - n);
        n += strlen(report + n);
        if (ahead.ok && moonFirst() >= 0)
            n += snprintf(report + n, sizeof(report) - n, " first %d low %.3f high %.3f", ahead.from + moonFirst(), aheadLow[moonFirst()], aheadHigh[moonFirst()]);
        n += snprintf(report + n, sizeof(report) - n, " grab %d of %d:", ahead.ok ? moonGrab() : -2, ahead.num);
        for (s32 i = 0; ahead.ok && i <= ahead.num && n < 1100; i++)
            if (aheadGap[i] < 60 || i == moonFirst())
                n += snprintf(report + n, sizeof(report) - n, " %d=%.2f%s/%d", ahead.from + i, aheadGap[i], ahead.at[i].cut ? "c" : aheadAwake[i] ? "" : "z", aheadWait[i]);
    } else if (!strncmp(w, "axis:", 5)) {  // axis:how, axis:off, axis:? = report
        if (w[5] == 'o')
            axis.on = false;
        else if (w[5] != '?')
            axisSet(atoi(w + 5));
        f32 a = 0, b = 0, c = 0, d = 0;
        axisOf(r.pos - axis.pos, &a, &b);
        axisOf(r.vel, &c, &d);
        snprintf(report, sizeof(report), "axis %d way %.4f along %.4f right %.4f speed %.4f %.4f", axis.on, axis.way, a, b, c, d);
    } else if (!strncmp(w, "pick:", 5))
        movePick = atoi(w + 5);
    else if (!strncmp(w, "player:", 7))
        takePlayer(atoi(w + 7) - 1);
    else if (!strncmp(w, "two:", 4))
        setTwo(atoi(w + 4));
    else if (!strncmp(w, "cam:", 4)) {  // cam:x:y:z:yaw:pitch, cam:off
        float x, y, z, a, b;
        if (sscanf(w + 4, "%f:%f:%f:%f:%f", &x, &y, &z, &a, &b) == 5)
            camPut(x, y, z, a, b);
        else
            camSet(false);
    } else if (!strncmp(w, "follow:", 7)) {  // follow:text = the nearest one with it
        s32 a[4];
        const s32 n = actorFind(w + 7, false, a, 4);
        if (n)
            watchToggle(a[0]);
        for (s32 i = 0; i < n; i++) {
            ActorInfo o;
            actorLook(a[i], &o);
            snprintf(report + strlen(report), sizeof(report) - strlen(report), "%d %s %s %d %.1f %.1f %.1f far %.1f way %.2f | ", a[i], o.name, o.kind, o.there, o.pos.x, o.pos.y, o.pos.z, o.all, o.way);
        }
    } else if (!strcmp(w, "slope")) {
        Readout o;
        readOut(&o);
        const f32 off = o.vel.x * o.normal.x + o.vel.y * o.normal.y + o.vel.z * o.normal.z;
        snprintf(report, sizeof(report), "normal %.4f %.4f %.4f off %.4f", o.normal.x, o.normal.y, o.normal.z, off);
    } else if (!strncmp(w, "quiet:", 6))
        quietOn = atoi(w + 6);
    else if (!strcmp(w, "actors"))
        actorReport(report, sizeof(report));
    else if (!strncmp(w, "ahead:", 6))
        aheadFrames = atoi(w + 6), askAhead();
    else if (!strncmp(w, "find:", 5)) {  // from row:to row:look:from:to:step:goal:direction
        int a, b, c, goal;
        float lo, hi, st, dir;
        if (sscanf(w + 5, "%d:%d:%d:%f:%f:%f:%d:%f", &a, &b, &c, &lo, &hi, &st, &goal, &dir) == 8) {
            finder.kind = Kind::Angle, finder.rowFrom = a, finder.rowTo = b, finder.look = c, finder.from = lo, finder.to = hi, finder.step = st, finder.goal = (Goal)goal, finder.direction = dir;
            finderStart();
        }
    } else if (!strncmp(w, "nap:", 4))
        sNap = atoi(w + 4);
    else if (!strncmp(w, "mark:", 5))
        g.jump = atoi(w + 5);
    else if (!strncmp(w, "go:", 3))
        askGoTo(atoi(w + 3));
    else if (!strncmp(w, "row:", 4)) {
        int b, x, y, s, k;
        if (sscanf(w + 4, "%d:%d:%d:%d:%d", &b, &x, &y, &s, &k) == 5) {
            g.pending = Row();
            g.pending.buttons = b, g.pending.lx = x, g.pending.ly = y, g.pending.shake = s, g.pending.bothHands = k;
            g.source = Core::FromMouse;
        }
    } else
        switch (w[0]) {
        case 'n': newSection(w[1] == 'h'); break;
        case '.': step(1); break;
        case ',': stepBack(); break;
        case 'k': placeMark(); break;
        case '/': g.waiting ? startHere() : replayTo(g.cur); break;
        case 'p': setMode(Mode::Play); break;
        case 's': saveTsv(); break;
        case 'q': close(); break;
        case 'a': askAhead(); break;
        case 'f': finderStart(); break;
        case 'y': finderApply(); break;
        case 'z': undo(); break;
        case 'r': redo(); break;
        case 'x': sOff = !sOff; break;
        case 'c': {
            const sead::LookAtCamera& cam = al::getLookAtCamera(tryGetScene(), 0);
            snprintf(report, sizeof(report), "taps %d %d samples %d most %llu cam%.3f %.3f %.3f at %.3f %.3f %.3f yaw %.3f abs%d step %d", sTapsSeen, sTapsBackSeen, sSamples, (unsigned long long)sMostSamples, cam.mPos.x, cam.mPos.y, cam.mPos.z, cam.mAt.x, cam.mAt.y, cam.mAt.z, r.yaw, STAS::instance()->mIsUseAbsJoystick, al::getNerveStep(tryGetStageScene()));
            break;
        }
        case 'm': memoryReport(report, sizeof(report)); break;
        case 'b': snprintf(report, sizeof(report), "back to %d", backTo()); break;
        }
}

static void updateOn();
void updateKeys() {
    using K = nn::hid::KeyboardKey;
    if (g.noteTime > 0)
        g.noteTime--;
    hearKeys();
    commandFile();
    if (g.waiting && !typing() && !ImGui::GetIO().WantTextInput && keyTap(K::Slash))
        startHere();
    else if (isOn())
        updateOn();
}

static void updateOn() {
    using K = nn::hid::KeyboardKey;
    liveLook();
    landingTick();
    countTaps();
    if (typing() || ImGui::GetIO().WantTextInput) {  // digits, . and , are text now
        sTapNext = sTapBack = 0;
        return;
    }
    if (sTapNext && (g.mode != Mode::Paused || (g.cur >= g.target && !g.back && !aheadBusy())))
        step(1), sTapNext = g.mode == Mode::Paused ? sTapNext - 1 : 0;
    else if (sTapBack && (g.mode != Mode::Paused || (g.cur >= g.target && !g.back && !aheadBusy())))
        stepBack(), sTapBack = g.mode == Mode::Paused ? sTapBack - 1 : 0;
    static s32 still = 0, stillAt = -1;  // long sounds would go on for ever while the game stands
    if (g.mode != Mode::Paused || g.cur < g.target || g.cur != stillAt || aheadBusy())
        still = 0, stillAt = g.cur;
    else if (++still == 15 && !sCut[g.cur])
        quiet();
    static s32 most = 0;  // behind the end the other player has nothing
    if (g.count < most)
        memset(other + g.count, 0, sizeof(Row) * (most - g.count));
    most = g.count;
    if (g.two && !InputHelper::isModifierHold(nn::hid::KeyboardModifier::Control)) {
        if (keyTap(K::D1))
            takePlayer(0);
        if (keyTap(K::D2))
            takePlayer(1);
    }
    if (keyTap(K::Slash))
        replayTo(g.cur);
    const bool ctrl = InputHelper::isModifierHold(nn::hid::KeyboardModifier::Control);
    if (keyTap(K::T))
        askAhead();
    if (keyTap(K::L)) {
        if (axis.on)
            axis.on = false;
        else
            axisSet(0);
    }
    if (ctrl && keyTap(K::Z))
        undo();
    if (ctrl && keyTap(K::Y))
        redo();
    if (ctrl && keyTap(K::C))
        copyRows(selectFrom < 0 ? g.cur : selectFrom, selectFrom < 0 ? g.cur : selectTo);
    if (ctrl && keyTap(K::V))
        pasteRows(g.cur, InputHelper::isModifierHold(nn::hid::KeyboardModifier::Shift));
    if (keyTap(K::Insert))
        insertRows(g.cur, 1);
    if (keyTap(K::Delete)) {
        deleteRows(selectFrom < 0 ? g.cur : selectFrom, selectFrom < 0 ? g.cur : selectTo);
        selectFrom = selectTo = -1;
    }
    static Row seenRow;  // look ahead by itself once the input stands still
    static s32 calm = 0, seenAt = -1;
    if (!aheadAuto || g.mode != Mode::Paused || g.cur < g.target || aheadBusy() || (seenAt == g.cur && seenRow == g.pending && calm < 0))
        ;
    else if (seenAt != g.cur || !(seenRow == g.pending))
        seenAt = g.cur, seenRow = g.pending, calm = 1;
    else if (++calm > 25)
        calm = -1, askAhead();
    if (keyTap(K::P))
        setMode(g.mode == Mode::Play ? Mode::Paused : Mode::Play);
    if (!ctrl && keyTap(K::R))
        setMode(g.mode == Mode::Record ? Mode::Paused : Mode::Record);

    if (keyTap(K::M) && g.mode == Mode::Paused && g.cur >= g.target)
        placeMark();
    if (g.mode == Mode::Paused && (keyTap(K::OpenBracket) || keyTap(K::CloseBracket))) {
        const bool next = keyTap(K::CloseBracket);
        s32 best = -1;
        for (s32 i = 0; i < markCount; i++)
            if (next ? marks[i].frame > g.cur && best < 0 : marks[i].frame < g.cur)
                best = i;
        if (best >= 0)
            g.jump = best;
        else
            say(next ? "No savestate after this frame" : "No savestate before this frame");
    }

    // the controller takes over as soon as it is touched, and gives neutral again when it is let go
    static Row last;
    const Row now = padRow();
    if (g.mode == Mode::Paused && g.cur >= g.target && !camOn()) {  // (the free camera has the sticks)
        auto far = [](s16 a, s16 b) { return a - b > 6000 || b - a > 6000; };
        const bool touched = now.buttons != last.buttons || far(now.lx, last.lx) || far(now.ly, last.ly) || far(now.rx, last.rx) || far(now.ry, last.ry);
        if (touched || !(now == Row())) {
            if (g.source != Core::FromMouse || touched) {
                g.source = Core::FromPad;
                g.pending = now;
            }
        } else if (g.source == Core::FromPad)
            g.pending = now;
    }
    if (now.buttons != last.buttons || g.source == Core::FromPad || now == Row())
        last = now;

    static s32 idle = 0;  // saves by itself 2 seconds after the last change
    static s32 seen = -1;
    if (!g.dirty || g.mode != Mode::Paused || seen != g.cur)
        idle = 0;
    else if (++idle == 120)
        saveTsv();
    seen = g.cur;
}

}  // namespace studio
