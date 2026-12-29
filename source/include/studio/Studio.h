#pragma once
// Frame by frame TAS tool. One "." = one real update of the game (HakoniwaSequence::update); inputs go in where the script player STAS puts them (Scene::movement).
#include "hk/types.h"

#include "al/Library/Scene/Scene.h"
#include "game/Player/PlayerActorHakoniwa.h"
#include "game/Sequence/HakoniwaSequence.h"

namespace studio {

enum class Mode : u8 { Off, Paused, Play, Record, Replay };
enum Shake : u8 { cNone, cUp, cDown, cLeft, cRight };

struct Row {  // one frame of input; buttons = bits of STAS.h (Button)
    u16 buttons = 0;
    s16 lx = 0, ly = 0, rx = 0, ry = 0;
    u8 shake = 0;      // Shake
    u8 bothHands = 0;  // 0 = left Joy-Con, 1 = both
    bool operator==(const Row& o) const { return buttons == o.buttons && lx == o.lx && ly == o.ly && rx == o.rx && ry == o.ry && shake == o.shake && bothHands == o.bothHands; }
};

constexpr s32 cMaxRows = 36000;  // 10 minutes

bool isOn();                                  // the tool feeds the pad and holds the game
s32 framesToRun();                            // updates to run before the next picture, -1 = the game runs by itself
bool shouldStop();                            // asked between two updates of one picture
void onMovement(al::Scene* scene);            // in front of every Scene::movement
void onSceneBuilt();                          // Scene::endInit
void afterUpdate();                           // behind every update
void hold();                                  // freeze the stage (LunaKit's scene pause), nothing if it is frozen already
void release();
bool isHeld();
bool isParticles();
void camBegin();                              // around the drawing: free camera
void camEnd();
bool skipScene();                             // asked once per picture
void countGpu();                              // hooks, at the start
void openMemory();                            // at the start of the game: room for going back
void updateKeys();                            // once per picture
void draw();                                  // once per picture

}  // namespace studio
