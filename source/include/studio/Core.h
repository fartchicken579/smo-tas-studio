#pragma once
#include "nn/hid.h"
#include "studio/Studio.h"

#include "smo-tas/Script.h"

namespace studio {

struct Extra {  // script commands that are not inputs (/tp, /absStick ...)
    s32 frame;
    CommandType type;
    u16 size;
    u32 data;  // offset in extraData
};

struct Core {
    Mode mode = Mode::Off;
    s32 cur = -1;      // rows already played; the next one is rows[cur]
    s32 count = 0;     // rows that exist
    s32 target = 0;    // Paused / Replay: play up to here
    bool stale = false;      // the world does not fit the rows any more (a row behind us was changed, or a step back): "/" puts it right
    bool dirty = false;      // not saved yet
    s32 back = 0;            // frames to go back at the start of the next update
    s32 jump = -1;           // savestate to load then
    bool fresh = true;       // the section was not loaded yet: its save data is the one of now
    bool began = false;      // the section's stage load was sent
    char name[64] = "untitled";
    char stage[64] = "";
    char entr[32] = "-";
    s32 scenario = 1;
    Row pending;             // input for rows[cur]
    enum Source : u8 { FromRow, FromPad, FromMouse } source = FromRow;
    s32 slow = 1;            // Play: a frame every so many pictures
    s32 zero = 0;            // the clock counts from here
    char note[96] = "";      // short message for the user
    s32 noteTime = 0;
    s32 extraCount = 0;
    u32 extraUsed = 0;
    bool two = false;        // two player mode: Cappy has his own controller
    char source_[96] = "";   // the script in sd:/smo/tas/scripts it was opened from (live changes)
    bool here = false;       // no stage load: the rows start in the game as it is (pause menu on Retry, a running race)
    bool waiting = false;    // here: the game runs by itself until he says that it stands where the rows begin
    s32 who = 0;             // whose inputs are in rows (the ones that are edited); the other's are in other
};

extern Core g;
extern bool particles;                // only for watching: with them on, going back is off
extern Row rows[cMaxRows];
extern Row other[cMaxRows];           // the player who is not edited; always empty behind g.count
void takePlayer(s32 who);             // edit the other one
void setTwo(bool on);
extern bool liveOn;                     // take in changes of that script
void liveSeen(bool now);
void marksOld(s32 frame);             // row (frame) is another one now: savestates behind it are of the old run
extern Extra extras[128];
extern u8 extraData[0x4000];

struct Readout {
    bool ok = false;
    sead::Vector3f pos, vel, cap;
    f32 yaw = 0, moved = 0;
    sead::Vector3f more;     // velocity against the frame before
    bool moreOk = false;
    bool ground = false, capOut = false;
    sead::Vector3f normal;  // of the ground he is on
    s32 step = 0;
    char state[40] = "", nerve[32] = "", anim[40] = "";
};
void readOut(Readout* out);

void say(const char* fmt, ...);
void numbersAs(bool luna);            // what the panel shows: like LunaKit, or the usual ones
void newSection(bool here = false);   // from where Mario stands; here = without loading the stage
extern bool openHere;                 // scripts are opened without loading the stage
void startHere();                     // the game stands where the rows begin
void setHere(bool on);
void deleteSection(const char* file); // <name>.tas with its .tsv and kept versions
bool openScript(const char* file);    // .stas in sd:/smo/tas/scripts
void saveTsv();
void step(s32 n);
void stepBack();
void replayTo(s32 frame);             // restart the section
void setMode(Mode m);
void close();
void rowChanged(s32 frame);           // a row was edited by hand

// Snapshot.cpp
void snapSave(s32 frame);
bool snapLoad(s32 frame);
bool snapHas(s32 frame);
void snapIdle();
void snapMoved();
bool keyTap(nn::hid::KeyboardKey k);  // Core.cpp
s32 snapFirst();                      // the earliest state in front of a row that is kept, -1 = none
s32 backTo();                         // the earliest frame "," still reaches
// GameData.cpp: moons, coins ...
void dataMemory(u8* room);
u64 dataMemorySize();
void dataStart(bool keep);
void dataSave(s32 frame);
void dataSkip();
void dataLoad(s32 frame);
void dataMark(s32 slot);
void dataMarkLoad(s32 slot);
void dataReport(char* out, s32 size);
s32 followPointers(u8* root, u32 rootSize, u8** at, u32* size, s32 most, u32 mostBytes);

struct Mark {  // a savestate the user placed on (frame)
    s32 frame = 0;
    u32 pages = 0;
    u64 at = 0;
    s32 slot = 0;        // of the save data
    bool ready = false;  // its memory is there (else a replay goes past it and fills it again)
};
constexpr s32 cMaxMarks = 24;
extern Mark marks[cMaxMarks];
extern s32 markCount;
void markToggle(s32 frame);
void placeMark();                     // or take it away
bool markLoad(s32 index);
void aheadLanded(s32 frame);          // after a look ahead: the memory in front of (frame - 1) is back
bool aheadBlank();
void askGoTo(s32 frame);              // goTo at the start of the next update
void goTo(s32 frame);                 // the fastest way there: single steps back, a savestate, or a replay
void snapClear();
void quiet();                         // all sound effects off: what was playing does not belong to the frame that comes back
extern bool quietOn;
// Camera.cpp: free camera while paused
bool camOn();
void camSet(bool on);
void camPut(f32 x, f32 y, f32 z, f32 yaw, f32 pitch);
void camKeys(bool overUi);
void actorReport(char* out, s32 size);
extern sead::Matrix34f drawnView;
extern sead::Matrix44f drawnProj;
void restorePad(s32 frame);           // the pads as the game saw them on that row

}  // namespace studio
