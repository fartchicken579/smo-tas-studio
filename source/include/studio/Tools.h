#pragma once
// Everything on top of the core: running ahead (Predict.cpp), finding the best angle, ready-made moves (Moves.cpp), overlays (Overlay.cpp), history of edits (Edit.cpp)
#include "studio/Core.h"

namespace studio {

struct Track {  // one frame of a run
    sead::Vector3f pos, cap;
    f32 flat = 0, up = 0;  // speed
    u8 ground = 0, capOut = 0, cut = 0, change = 0;  // change = another state than the frame before
};
extern Track track[cMaxRows + 1];  // the run as it was played, by frame
extern Track oldTrack[cMaxRows + 1];  // the way that was taken back
extern s32 oldFrom, oldTo;
extern s32 trackTo;                // valid up to here
void trackNow(s32 frame);          // write down the frame that was just played

// ---- running ahead with the real game
constexpr s32 cMaxAhead = 600;
struct Ahead {
    bool ok = false;
    s32 from = 0, num = 0;
    Track at[cMaxAhead + 1];
};
extern Ahead ahead;      // the last look ahead
extern s32 aheadFrames;  // how far
extern bool aheadAuto;
void askAhead();
bool aheadBusy();
s32 aheadRun();          // from framesToRun: updates to do now, -1 = nothing of ours
bool aheadStop();        // from shouldStop
s32 aheadRowsLeft();     // -1 = it is running and wants more, 0 = not running
bool aheadRow(Row* out); // from onMovement: the row to play instead
void aheadAfter();       // from afterUpdate

// ---- finding the best stick angle by trying it for real
enum class Goal : u8 { Along, Speed, Height, Near, Lowest, Land, Arrive, Moon };
enum class Kind : u8 { Angle, Shift, Hold };  // Shift = everything from rowFrom on earlier or later, Hold = how long the button pressed on rowFrom is held
struct Finder {
    Kind kind = Kind::Angle;
    f32 radius = 60;             // Goal::Arrive: this near counts as there
    bool running = false, done = false;
    s32 rowFrom = 0, rowTo = 0;  // the stick is changed on these rows
    s32 look = 30;               // judged this many frames after the first changed one
    f32 from = 0, to = 360, step = 15;
    s32 refine = 2;              // rounds around the best one, each 5 times finer
    Goal goal = Goal::Along;
    f32 direction = 0;           // Goal::Along: degrees, 0 = +x, 90 = -z (as the stick with absStick)
    sead::Vector3f point;        // Goal::Near
    bool mustLive = true;
    // result
    s32 tries = 0, all = 0;
    f32 best = 0, bestAngle = 0, first = 0;
    static constexpr s32 cPlot = 400;
    f32 angle[cPlot], value[cPlot];
};
extern Finder finder;
void finderStart();
void finderStop();
void finderApply();

// ---- something on the very frame he lands (Landing.cpp): the real game runs ahead to find it, then it is tried
enum class Doing : u8 { Other, Jump, Throw, Stiff, Fall };
extern Doing aheadDoing[cMaxAhead + 1];  // what he does in the frames of the last look ahead
Row aheadPlain(s32 frame);               // the row a look ahead plays there
struct Landing {
    s32 what = 1;       // 1 jump, 2 throw (framethrow)
    s32 count = 10;     // frames B is held, or the stick of the throw
    s32 thrown = 0;     // 0 Y, else a shake (Shake)
    f32 beside = 90;    // stick beside his velocity, left = +
    s32 look = 300;     // frames to look for the landing
    s32 times = 1;      // jumps one behind the other
};
extern Landing landing;
void landingStart();
void landingTick();  // once per picture
bool landingBusy();

// ---- versions of a section (Versions.cpp)
struct Version {
    char name[72];
    s32 rows = 0;
};
extern Version versions[64];
extern s32 versionNum;
extern Track refTrack[cMaxRows + 1];  // the way of the version that is compared with
extern s32 refTo;                     // -1 = none
extern char refName[72];
void versionsLook();
void versionKeep();
void versionCompare(s32 i);  // -1 = no longer
void versionTake(s32 i);     // its inputs into this section, can be undone
bool versionGain(s32 frame, f32* frames, f32* away);  // how many frames later the other one was here

// ---- moves
struct Move {
    const char* group;
    const char* name;
    const char* info;
    s32 (*make)(Row* out, f32 angle, s32 count);  // gives the number of rows; angle = way he goes, count = the number the move asks for
    const char* countName;                        // nullptr = no number
    s32 count, least, most;
    s32 landing = 0;     // 1 jump, 2 throw on the next landing (make is not used)
    s32 stickFrom = -1;  // from 0: from this row on the stick is worked out when the row is played, from his velocity then
};
extern const Move moves[];
extern const s32 moveNum;
s32 movePut(s32 index, f32 angle, s32 count);  // writes it into the rows from now on
// Rows whose stick is worked out in front of their update (look ahead or played): his velocity + beside degrees, left = +
extern f32 besideAngle;    // 90
extern bool besideFollow;  // every frame from the velocity of that frame, else the way it was on the first one
void besideRow(s32 frame, Row* r, bool played);
void besideSet(s32 from, s32 to, f32 by, bool follow);
void besideOff(s32 frame);  // these rows are now somebody else's; -1 = all
f32 velocityWay();         // degrees in the world, 0 = +x, 90 = -z
f32 stickOf(f32 world);    // Ui.cpp

// ---- objects of the stage (Actors.cpp)
struct ActorInfo {
    char name[48] = "", kind[48] = "";
    sead::Vector3f pos, vel;
    bool there = false, hidden = false;       // alive; clipped by the game
    f32 flat = 0, up = 0, all = 0, way = 0;   // from Mario; way = world degrees
};
struct Watched {
    s32 index = 0;
    char kind[48] = "";
};
constexpr s32 cMaxWatched = 6;
extern Watched watched[cMaxWatched];
extern s32 watchedNum;
s32 actorNum();
bool actorLook(s32 index, ActorInfo* o);
s32 actorFind(const char* text, bool thereOnly, s32* out, s32 most);
void watchToggle(s32 index);
bool watchLook(s32 i, ActorInfo* o);

// ---- moon grab (Moon.cpp)
struct MoonTouch {
    sead::Vector3f moon, pos;       // its middle, his feet
    f32 radius = 0, gap = 0;        // gap: room until they touch, under 0 = they touch
    s32 wait = 0;                   // frames it still can not be taken: it begins with 60 (35 when it comes out later) and only counts down while the game runs it (near or on camera)
    bool awake = false;             // its ball is switched on: off while the game does not show it
    s32 num = 0, part = 0;          // his balls, and the one that is nearest
    sead::Vector3f ball[3];         // from his feet
    f32 ballRadius[3] = {};
};
extern s32 moonIndex;               // place in the stage's list, -1 = none picked
extern f32 aheadGap[cMaxAhead + 1];
extern bool aheadAwake[cMaxAhead + 1];
extern s32 aheadWait[cMaxAhead + 1];
extern s32 aheadTakes;               // place in the look ahead after which he has a moon (any, not only the picked one), -1 = none
bool moonLook(MoonTouch* o);
void moonPick(s32 nth);             // the n-th nearest
void moonStart();
bool moonTakes();                   // the next frame takes one
bool moonHeights(const MoonTouch& t, f32 dx, f32 dz, f32* low, f32* high);
f32 moonSide(const MoonTouch& t, f32 dx, f32 dz, f32 y);
void moonAhead(s32 i);
s32 moonGrab();
extern f32 aheadLow[cMaxAhead + 1], aheadHigh[cMaxAhead + 1], aheadMoonY[cMaxAhead + 1];  // his feet: from where to where he touches it, held as he is there (1e9 = not over or under it)
s32 moonFirst();                    // place in the last look ahead of the first frame the moon can be had, -1 = not in it
f32 moonJudge();                    // how low he has it: units his feet are below its middle, 1000 less for each frame after the first possible one
void moonBalls(char* out, s32 size);

// ---- a line to stay on (relative axes): from a point one way over the ground
struct Axis {
    bool on = false;
    sead::Vector3f pos;
    f32 way = 0;  // world degrees, 0 = +x, 90 = -z
};
extern Axis axis;
void axisSet(s32 how);                                            // 0 the way he faces, 1 his velocity
void axisOf(const sead::Vector3f& v, f32* along, f32* right);  // a direction split along the line and to the right of it

// ---- edits
void remember();  // in front of a change of rows by hand
void undo();
void redo();
void copyRows(s32 from, s32 to);
s32 clipSize();
void pasteRows(s32 at, bool insert);
void insertRows(s32 at, s32 n);
void deleteRows(s32 from, s32 to);
extern s32 selectFrom, selectTo;  // -1 = nothing selected

// ---- overlays
extern bool showTriangles, showFeet, showArrows, showBody, showPath, showOldPath, showCollision, showWallInfo;
extern f32 triangleRange;
void drawOverlays();
void setCollisionView(bool on);
extern s32 movePick;  // the move shown on the page Moves
void openMenu(s32 page);  // -1 = close
bool typing();            // a number is being typed: no key is a shortcut
void typeStart(s32 field);  // 0 1 left stick angle, magnitude; 2 3 right stick

// ---- projects: everything of a section in one file, to go on with it later
bool openProject(const char* file);
void saveProject();
bool projectRows(const char* path);  // only the inputs of a project into this section

}  // namespace studio
