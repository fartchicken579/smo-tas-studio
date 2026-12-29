#include "ghost/GhostManager.h"

#include "nn/fs/fs_directories.h"
#include "nn/fs/fs_files.h"
#include "nn/fs/fs_types.h"

#include "sead/heap/seadHeapMgr.h"

#include "al/Library/LiveActor/ActorActionFunction.h"
#include "al/Library/LiveActor/ActorPoseUtil.h"
#include "al/Library/LiveActor/LiveActorFlag.h"
#include "al/Library/Nerve/NerveSetupUtil.h"
#include "al/Library/Nerve/NerveUtil.h"

#include "game/Player/HackCap.h"
#include "game/Player/HackCapJointControlKeeper.h"
#include "game/Player/PlayerAnimator.h"
#include "game/Util/PlayerUtil.h"

#include "devgui/DevGuiManager.h"
#include "helpers/GetHelper.h"
#include "helpers/fsHelper.h"
#include "logger/Logger.hpp"
#include "smo-tas/STAS.h"

// SMO-TAS patch: per-frame CSV export
#include "al/Library/Camera/CameraUtil.h"
#include "al/Library/LiveActor/ActorMovementFunction.h"
#include "al/Library/Nerve/Nerve.h"
#include "al/Library/Nerve/NerveKeeper.h"
#include "al/Library/Nerve/NerveStateCtrl.h"
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cxxabi.h>
#include <typeinfo>

namespace {
NERVE_IMPL(GhostManager, Record);
NERVE_IMPL(GhostManager, Wait);
NERVE_IMPL(GhostManager, RecordEnd);
NERVES_MAKE_STRUCT(GhostManager, Record, Wait, RecordEnd);

}  // namespace

SEAD_SINGLETON_DISPOSER_IMPL(GhostManager);

GhostManager::GhostManager() : al::NerveExecutor("GhostManager") {
    sead::ScopedCurrentHeapSetter heapSetter(DevGuiManager::instance()->getHeap());
    ghosts.allocBuffer(MAX_GHOST_COUNT, DevGuiManager::instance()->getHeap());
    for (int i = 0; i < ghosts.capacity(); i++)
        ghosts.pushBack(new Ghost());
    initNerve(&NrvGhostManager.Wait, 0);
    nn::fs::CreateDirectory("sd:/smo/tas");
    nn::fs::CreateDirectory(REPLAY_SAVEPATH);
    updateDir();
}

GhostManager::~GhostManager() {
    ghosts.freeBuffer();
}

void GhostManager::init(const al::ActorInitInfo& info) {
    int ghostIdx = 0;
    for (auto& ghost : ghosts) {
        if (ghostIdx >= mMaxGhostNum)
            return;
        ghost.init(info);
        ghostIdx++;
    }
}

void GhostManager::updateGhostNerve() {
    if (ghosts.isEmpty())
        return;
    for (int i = 0; i < mMaxGhostNum; i++)
        if (ghosts.at(i))
            ghosts.at(i)->updateNerve();
}

bool GhostManager::tryStartRecord() {
    sead::ScopedCurrentHeapSetter heapSetter(DevGuiManager::instance()->getHeap());
    auto* tas = STAS::instance();
    if (!tas || !tas->hasScript())
        return false;
    mReplayPath = sead::FormatFixedSafeString<256>(REPLAY_SAVEPATH "/%s", tas->getScriptName());
    Logger::log("%s\n", mReplayPath.cstr());
    // OScript* script = tas->getScript();
    // mFrameLength = script->mFrames[script->mFrameCount - 1].mStep;

    delete[] mFrames;
    // SMO-TAS patch: mFrameLength was never set, so write() always wrote 0 bytes
    mFrameLength = tas->getScript()->getFrames();
    mFrames = new ReplayFrame[mFrameLength];
    csvOpen(tas->getScriptName());
    //    static const uint workBufSize = sizeof(ReplayFrame)* mFrameLength;
    //    mWorkBuf = new u8[workBufSize];
    //    sead::Stream::Modes streamMode = sead::Stream::Modes::Binary;
    //    mRamStream = new sead::RamStreamSrc(mWorkBuf, workBufSize);
    //    mWriteStream = new DevGuiWriteStream(mRamStream, streamMode);
    al::setNerve(this, &NrvGhostManager.Record);
    return true;
}

void GhostManager::endRecord() {
    al::setNerve(this, &NrvGhostManager.Wait);
    csvClose();
    recordEnd();
}

void GhostManager::recordEnd() {
    sead::ScopedCurrentHeapSetter heapSetter(DevGuiManager::instance()->getHeap());
    mFrameLength = 0;
    mPlayer = nullptr;
    delete[] mFrames;
    mFrames = nullptr;
    //    delete[] mWorkBuf;
    //    delete mRamStream;
    //    delete mWriteStream;
}

void GhostManager::tryStartReplay() {
    sead::ScopedCurrentHeapSetter heapSetter(DevGuiManager::instance()->getHeap());
    endReplay();
    int ghostIdx = 0;
    for (int i = 0; i < mEntryCount; i++) {
        if (!mActiveReplays[i])
            continue;

        if (ghostIdx >= ghosts.size()) {
            Logger::log("Too many active replays, ignoring the rest\n");
            break;
        }

        nn::fs::DirectoryEntry& curEntry = mEntries[i];
        sead::FormatFixedSafeString<256> scriptPath(REPLAY_SAVEPATH "/%s", curEntry.mName);
        nn::fs::FileHandle handle;
        hk::Result r = nn::fs::OpenFile(&handle, scriptPath.cstr(), nn::fs::OpenMode::OpenMode_Read).GetInnerValueForDebug();
        if (r.failed())
            continue;

        s32 frameCount = curEntry.mFileSize / sizeof(ReplayFrame);
        if (frameCount <= 0) {
            nn::fs::CloseFile(handle);
            continue;
        }

        auto* frames = new ReplayFrame[frameCount];
        r = nn::fs::ReadFile(handle, 0, frames, frameCount * sizeof(ReplayFrame)).GetInnerValueForDebug();
        nn::fs::CloseFile(handle);
        if (r.failed()) {
            delete[] frames;
            continue;
        }
        if (!ghosts.at(ghostIdx))
            Logger::log("Current Ghost is null!\n");
        ghosts.at(ghostIdx++)->startReplay(frames, frameCount);
    }
}

void GhostManager::endReplay() {
    for (auto& ghost : ghosts)
        ghost.endReplay();
}

void GhostManager::exeWait() {}

void GhostManager::exeRecord() {
    Logger::log("Ghost Manager: exeRecord\n");
    auto* tas = STAS::instance();
    if (!tas || !tas->isRunning())
        return;
    Logger::log("    TAS is running!\n");
    mPlayer = tryGetPlayerActorHakoniwa(mScene);
    if (!mPlayer)
        return;
    Logger::log("    Player exists!\n");
    int step = al::getNerveStep(this);
    if (tas->getCurFrame() >= tas->getFrameCount()) {
        al::setNerve(this, &NrvGhostManager.RecordEnd);
        return;
    }
    Logger::log("    TAS is still running!\n");
    csvWriteFrame(step);
    if (!mFrames || step < 0 || (u32)step >= mFrameLength)
        return;  // SMO-TAS patch: never write past the ghost buffer
    sead::SafeString pAnim = mPlayer->mAnimator->mCurAnim;
    Logger::log("    Player Animation: %s\n", pAnim.cstr());
    const char* capAnim = al::getActionName(mPlayer->mHackCap);
    Logger::log("    Cap Anim: %s\n", capAnim);
    mFrames[step].playerAnim = PlayerAnims::FindEnum(pAnim.cstr());
    Logger::log("    PlayerAnims::FindEnum: %d\n", PlayerAnims::FindEnum(pAnim.cstr()));
    if (capAnim)
        mFrames[step].capAnim = PlayerAnims::FindEnum(capAnim);
    for (int i = 0; i < 6; i++)
        mFrames[step].blendWeights[i] = mPlayer->mAnimator->getBlendWeight(i);
    mFrames[step].pTrans = al::getTrans(mPlayer);
    mFrames[step].pRotation = al::getQuat(mPlayer);
    mFrames[step].cTrans = al::getTrans(mPlayer->mHackCap);
    mFrames[step].cRotation = al::getQuat(mPlayer->mHackCap);
    mFrames[step].cJoint = mPlayer->mHackCap->mHackCapJointControlKeeper->mJointRot;
    mFrames[step].cSkew = mPlayer->mHackCap->mHackCapJointControlKeeper->mSkew;
    mFrames[step].isCapVisible = !mPlayer->mHackCap->mFlags->isModelHidden;
    mFrames[step].is2D = rs::isPlayer2D(mPlayer);
    mFrames[step].isHack = false;
    Logger::log("    End of GhostManager::exeRecord()\n");
}

void GhostManager::exeRecordEnd() {
    if (al::isFirstStep(this)) {
        csvClose();
        write();
        recordEnd();
    }
    al::setNerve(this, &NrvGhostManager.Wait);
}

void GhostManager::updateDir() {
    sead::ScopedCurrentHeapSetter heapSetter(DevGuiManager::instance()->getHeap());
    nn::fs::DirectoryHandle handle = {};
    hk::Result r = nn::fs::OpenDirectory(&handle, REPLAY_SAVEPATH, nn::fs::OpenDirectoryMode_File).GetInnerValueForDebug();
    if (r.failed())
        return;
    s64 entryCount = 0;
    r = nn::fs::GetDirectoryEntryCount(&entryCount, handle).GetInnerValueForDebug();
    if (r.failed()) {
        nn::fs::CloseDirectory(handle);
        return;
    }
    auto* entryBuffer = new nn::fs::DirectoryEntry[entryCount];
    r = nn::fs::ReadDirectory(&entryCount, entryBuffer, handle, entryCount).GetInnerValueForDebug();
    nn::fs::CloseDirectory(handle);
    if (r.failed()) {
        delete[] entryBuffer;
        return;
    }
    delete[] mEntries;
    delete[] mActiveReplays;
    mEntries = entryBuffer;
    mEntryCount = entryCount;
    mActiveReplays = new bool[entryCount];
    for (s64 i = 0; i < entryCount; i++)
        mActiveReplays[i] = false;
}

hk::Result GhostManager::write() {
    return FsHelper::writeFileToPath(mFrames, sizeof(ReplayFrame) * mFrameLength, mReplayPath.cstr());
}

void GhostManager::setNerveRecordEnd() {
    al::setNerve(this, &NrvGhostManager.RecordEnd);
}

bool GhostManager::isRecording() {
    return al::isNerve(this, &NrvGhostManager.Record);
}

// ---------------------------------------------------------------------------
// SMO-TAS patch: per-frame CSV export, written to sd:/smo/tas/data/<script>.csv
// One row per recorded game frame while a TAS is running with Record ticked.
// ---------------------------------------------------------------------------

void GhostManager::csvOpen(const char* scriptName) {
    csvClose();
    nn::fs::CreateDirectory("sd:/smo/tas");
    nn::fs::CreateDirectory(CSV_SAVEPATH);
    sead::FormatFixedSafeString<256> path(CSV_SAVEPATH "/%s.csv", scriptName);
    if (FsHelper::isFileExist(path.cstr()))
        nn::fs::DeleteFile(path.cstr());
    if (hk::Result(nn::fs::CreateFile(path.cstr(), 0).GetInnerValueForDebug()).failed())
        return;
    if (hk::Result(nn::fs::OpenFile(&mCsvHandle, path.cstr(), nn::fs::OpenMode_Write | nn::fs::OpenMode_Append).GetInnerValueForDebug()).failed())
        return;
    mCsvOpen = true;
    mCsvPos = 0;
    mCsvHasPrev = false;
    const char* header =
        "step,tas_frame,px,py,pz,vx,vy,vz,hspeed,dpx,dpy,dpz,qx,qy,qz,qw,"
        "cx,cy,cz,cvx,cvy,cvz,grounded,anim,state,state_nrv,cap_anim,cap_visible,"
        "camx,camy,camz,atx,aty,atz\n";
    size_t len = strlen(header);
    nn::fs::WriteFile(mCsvHandle, mCsvPos, header, len, nn::fs::WriteOption::CreateOption(nn::fs::WriteOptionFlag_Flush));
    mCsvPos += len;
}

void GhostManager::csvWriteFrame(int step) {
    if (!mCsvOpen || !mPlayer)
        return;
    auto* tas = STAS::instance();

    const sead::Vector3f& p = al::getTrans(mPlayer);
    const sead::Vector3f& v = al::getVelocity(mPlayer);
    const sead::Quatf& q = al::getQuat(mPlayer);
    sead::Vector3f d = {0.f, 0.f, 0.f};
    if (mCsvHasPrev) {
        d.x = p.x - mCsvPrevTrans.x;
        d.y = p.y - mCsvPrevTrans.y;
        d.z = p.z - mCsvPrevTrans.z;
    }
    mCsvPrevTrans = p;
    mCsvHasPrev = true;
    float hspeed = sqrtf(v.x * v.x + v.z * v.z);

    sead::Vector3f c = {0.f, 0.f, 0.f};
    sead::Vector3f cv = {0.f, 0.f, 0.f};
    const char* capAnim = nullptr;
    bool capVisible = false;
    if (mPlayer->mHackCap) {
        c = al::getTrans(mPlayer->mHackCap);
        cv = al::getVelocity(mPlayer->mHackCap);
        capAnim = al::getActionName(mPlayer->mHackCap);
        capVisible = !mPlayer->mHackCap->mFlags->isModelHidden;
    }

    char* stateName = nullptr;
    char* stateNrvName = nullptr;
    const char* stateNrvShort = "";
    int status = 0;
    if (mPlayer->getNerveKeeper() && mPlayer->getNerveKeeper()->mStateCtrl) {
        const al::Nerve* playerNerve = mPlayer->getNerveKeeper()->getCurrentNerve();
        al::NerveStateCtrl::State* state = mPlayer->getNerveKeeper()->mStateCtrl->findStateInfo(playerNerve);
        if (state && state->state && state->state->getNerveKeeper()) {
            const al::Nerve* stateNerve = state->state->getNerveKeeper()->getCurrentNerve();
            stateName = abi::__cxa_demangle(typeid(*state->state).name(), nullptr, nullptr, &status);
            if (stateNerve)
                stateNrvName = abi::__cxa_demangle(typeid(*stateNerve).name(), nullptr, nullptr, &status);
            if (stateName && stateNrvName) {
                size_t skip = 23 + strlen(stateName) + 3;  // "(anonymous namespace)::" + state + "Nrv"
                stateNrvShort = strlen(stateNrvName) > skip ? stateNrvName + skip : stateNrvName;
            }
        }
    }

    sead::Vector3f camPos = {0.f, 0.f, 0.f}, camAt = {0.f, 0.f, 0.f};
    if (mScene) {
        const sead::LookAtCamera& cam = al::getLookAtCamera(mScene, 0);
        camPos = cam.mPos;
        camAt = cam.mAt;
    }

    char line[1024];
    int len = snprintf(line, sizeof(line),
                       "%d,%lld,%.9g,%.9g,%.9g,%.9g,%.9g,%.9g,%.9g,%.9g,%.9g,%.9g,%.9g,%.9g,%.9g,%.9g,"
                       "%.9g,%.9g,%.9g,%.9g,%.9g,%.9g,%d,%s,%s,%s,%s,%d,%.9g,%.9g,%.9g,%.9g,%.9g,%.9g\n",
                       step, tas ? (long long)tas->getCurFrame() : -1LL, p.x, p.y, p.z, v.x, v.y, v.z, hspeed, d.x, d.y, d.z,
                       q.x, q.y, q.z, q.w, c.x, c.y, c.z, cv.x, cv.y, cv.z, rs::isPlayerOnGround(mPlayer) ? 1 : 0,
                       mPlayer->mAnimator ? mPlayer->mAnimator->mCurAnim.cstr() : "", stateName ? stateName : "", stateNrvShort,
                       capAnim ? capAnim : "", capVisible ? 1 : 0,
                       camPos.x, camPos.y, camPos.z, camAt.x, camAt.y, camAt.z);
    if (stateName)
        free(stateName);
    if (stateNrvName)
        free(stateNrvName);
    if (len <= 0)
        return;
    if (len >= (int)sizeof(line))
        len = sizeof(line) - 1;
    nn::fs::WriteFile(mCsvHandle, mCsvPos, line, len, nn::fs::WriteOption::CreateOption(nn::fs::WriteOptionFlag_Flush));
    mCsvPos += len;
}

void GhostManager::csvClose() {
    if (!mCsvOpen)
        return;
    nn::fs::CloseFile(mCsvHandle);
    mCsvOpen = false;
}
