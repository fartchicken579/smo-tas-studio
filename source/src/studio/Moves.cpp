#include "studio/Tools.h"

#include <cmath>
#include <cstring>

#include "smo-tas/Script.h"

// Ready-made moves with the shortest timings known: from TASes that ran in the real game (Reverse ICC, Cloud Kingdom, the vault scripts) and from our measurements (Docs/HANDBOOK.md, CLOUD_BOOST.md, BOWSER_FIGHT.md).
namespace studio {

static constexpr u16 A = 1 << cSTAS_A, B = 1 << cSTAS_B, X = 1 << cSTAS_X, Y = 1 << cSTAS_Y, ZL = 1 << cSTAS_ZL, PLUS = 1 << cSTAS_Plus;

struct Writer {
    Row* out;
    s32 n = 0;
    void row(u16 buttons = 0, bool stick = false, f32 angle = 0, u8 shake = 0, u8 both = 0) {
        Row r;
        r.buttons = buttons;
        if (stick) {
            r.lx = (s16)(cosf(angle * 0.01745329f) * 32767);
            r.ly = (s16)(sinf(angle * 0.01745329f) * 32767);
        }
        r.shake = shake;
        r.bothHands = both;
        out[n++] = r;
    }
    void times(s32 k, u16 buttons = 0, bool stick = false, f32 angle = 0) {
        for (s32 i = 0; i < k; i++)
            row(buttons, stick, angle);
    }
};

// Reverse ICC rows 100 to 142: the stick a quarter turn a frame, B, ZL (drill), Y on the 8th row behind B = roll at 30 on the 10th
static s32 spinPound(Row* out, f32 a, s32 turns) {
    Writer w{out};
    for (s32 i = 0; i < turns; i++)
        w.row(0, true, a + 90 * (i - turns));
    w.row(B, true, a);
    w.times(7, ZL, true, a);
    w.row(Y | ZL, true, a);
    w.times(2, ZL);
    return w.n;
}
// From standing the turning alone never counts: the game wants the stick to point where it pointed 30 frames before (al::SpinInputAnalyzer, MarioTurn.h). So a touch first, then nothing, then the turns
static s32 spinPoundStanding(Row* out, f32 a, s32 gap) {
    Writer w{out};
    w.row(0, true, a);
    w.times(gap);
    w.n += spinPound(out + w.n, a, 12);
    return w.n;
}
static s32 poundRoll(Row* out, f32, s32) {  // Docs/CLIPS.md: B 4, 8 free, ZL 39, ZL+Y 2
    Writer w{out};
    w.times(4, B);
    w.times(8);
    w.times(39, ZL);
    w.times(2, ZL | Y);
    return w.n;
}
static s32 roll(Row* out, f32 a, s32 n) {  // ZL one frame earlier: together with Y on a run it is a throw (played in the game, movetest.py)
    Writer w{out};
    w.row(ZL, true, a);
    w.row(Y | ZL, true, a);
    w.times(n, ZL, true, a);
    return w.n;
}
static s32 boosts(Row* out, f32 a, s32 n) {  // a shake every 16 frames (15 is the least, 14 gives nothing; the first behind a quickturn roll needs 16)
    Writer w{out};
    for (s32 i = 0; i < n; i++) {
        w.row(ZL, true, a, cUp, 1);
        w.times(15, ZL, true, a);
    }
    return w.n;
}
static s32 rollCancel(Row* out, f32 a, s32 n) {  // shake one frame in front of B; the stick 90 degrees beside the roll keeps the speed
    Writer w{out};
    w.row(ZL, false, 0, cDown);
    w.row(B | ZL, true, a);
    w.times(n, 0, true, a);
    return w.n;
}
static s32 throwRoll(Row* out, f32 a, s32 left) {  // Reverse ICC rows 979 to 1003 (29.3 becomes 33.1): slide the way of the throw, let go, turn his facing beside it in the last 4 frames, roll 23 behind the B
    Writer w{out};
    const f32 s = left ? 1 : -1;
    w.row(ZL, false, 0, cDown);
    w.row(B | ZL);
    w.row(ZL, true, a);
    w.times(9, 0, true, a);
    w.times(5);
    w.row(0, true, a + s * 113.7f);
    w.row(0, true, a + s * 138.4f);
    w.times(2, 0, true, a + s * 165.5f);
    w.row(ZL);
    w.row(Y | ZL);
    w.times(4, ZL);
    return w.n;
}
static s32 longJump(Row* out, f32 a, s32 n) {
    Writer w{out};
    w.row(ZL, true, a);
    w.row(ZL | B, true, a);
    w.times(n, ZL, true, a);
    return w.n;
}
static s32 jump(Row* out, f32 a, s32 n) {
    Writer w{out};
    w.times(n, B, true, a);
    return w.n;
}
static s32 dive(Row* out, f32 a, s32 n) {  // Reverse ICC rows 616, 617
    Writer w{out};
    w.row(ZL, true, a);
    w.row(Y, true, a);
    w.times(n, 0, true, a);
    return w.n;
}
static s32 throwBounce(Row* out, f32 a, s32 n) {  // Reverse ICC rows 567 to 607: throw in the air, dive after 9, Y held so that Cappy waits, bounce 30 behind the dive
    Writer w{out};
    w.row(0, true, a, cDown);
    w.times(8, 0, true, a);
    w.row(ZL, true, a);
    w.times(n, Y, true, a);
    return w.n;
}
static s32 upThrow(Row* out, f32, s32) {
    Writer w{out};
    w.row(0, false, 0, cUp, 1);
    return w.n;
}
static s32 downThrow(Row* out, f32, s32) {
    Writer w{out};
    w.row(0, false, 0, cDown, 1);
    return w.n;
}
static s32 spinThrow(Row* out, f32, s32) {
    Writer w{out};
    w.row(0, false, 0, cLeft, 1);
    return w.n;
}
static s32 skip(Row* out, f32, s32) {  // BOWSER_FIGHT.md: + on 0, + on 9, A on 32; a frame earlier anywhere does not count
    Writer w{out};
    w.row(PLUS);
    w.times(8);
    w.row(PLUS);
    w.times(22);
    w.row(A);
    return w.n;
}
static s32 mashText(Row* out, f32, s32 n) {  // one press every frame is the most the text box takes
    Writer w{out};
    for (s32 i = 0; i < n; i++)
        w.row(i & 1 ? A : B);
    return w.n;
}
static s32 mashSkip(Row* out, f32, s32 n) {
    Writer w{out};
    for (s32 i = 0; i < n; i++)
        w.row(i & 1 ? A : PLUS);
    return w.n;
}
static s32 spinCharge(Row* out, f32 a, s32 n) {
    Writer w{out};
    for (s32 i = 0; i < n; i++)
        w.row(0, true, a + 90 * (i - n));
    return w.n;
}
static s32 wait(Row* out, f32, s32 n) {
    Writer w{out};
    w.times(n);
    return w.n;
}
static s32 run(Row* out, f32 a, s32 n) {
    Writer w{out};
    w.times(n, 0, true, a);
    return w.n;
}

const Move moves[] = {
    {"Ground", "Spin pound roll", "While he runs, or behind a door or cutscene with the stick held 30 frames before. Turns the stick, drills, rolls at 30 on the 9th frame behind the turns", spinPound, "Stick turns (frames)", 10, 0, 40},
    {"Ground", "Spin pound, standing", "Out of a full stop: touches the stick once first, or the game does not see a spin", spinPoundStanding, "Pause behind the touch (frames)", 17, 0, 40},
    {"Ground", "Ground pound roll", "Jump, pound, roll at 30 the way he faces", poundRoll, nullptr, 0, 0, 0},
    {"Ground", "Roll", "Crouch and roll in 2 frames, fills the speed up to 20 the way he faces", roll, "Hold ZL (frames)", 10, 1, 120},
    {"Ground", "Roll boosts", "Shakes every 16 frames, as fast as they count. Fills up to 29, over 35 they slow him down", boosts, "How many", 3, 1, 40},
    {"Ground", "Roll cancel throw", "Out of a roll. Stick 90 degrees beside his way keeps the speed", rollCancel, "Slide (frames)", 18, 1, 30},
    {"Ground", "Roll cancel, 90 by itself", "Out of a roll. Holds the stick 90 degrees beside his velocity by itself, measured on the frame of the cancel", rollCancel, "Slide (frames)", 18, 1, 30, 0, 1},
    {"Ground", "Throw to quickturn roll", "Out of a roll that is at least 10 frames old. The stick is the way of the throw, best about 60 to 90 degrees beside his roll. He slides there, turns, and the new roll adds its 20 beside it", throwRoll, "Turns to: 0 right, 1 left", 0, 0, 1},
    {"Ground", "Run", "Holds the stick", run, "Frames", 30, 1, 600},
    {"Ground", "Turn the stick", "Only the turning, to have the spin ready", spinCharge, "Frames", 12, 1, 60},
    {"Air", "Jump", "B with the stick held", jump, "Hold B (frames)", 10, 1, 30},
    {"Air", "Long jump", "While running or rolling", longJump, "Hold ZL (frames)", 10, 1, 60},
    {"Air", "Vector, 90 by itself", "In the air. Holds the stick 90 degrees beside his velocity, measured on the first of these frames. That turns him without losing speed", run, "Frames", 20, 1, 120, 0, 0},
    {"Air", "Dive", "Pound and dive on the next frame", dive, "Hold the stick (frames)", 10, 0, 60},
    {"Air", "Throw, dive, bounce", "Throws Cappy ahead, dives onto him. Y is held so he waits", throwBounce, "Hold Y (frames)", 30, 20, 60},
    {"Cappy", "Up throw", "Both hands up", upThrow, nullptr, 0, 0, 0},
    {"Cappy", "Down throw", "Both hands down", downThrow, nullptr, 0, 0, 0},
    {"Cappy", "Spin throw", "Both hands sideways", spinThrow, nullptr, 0, 0, 0},
    {"Menus", "Cutscene skip", "+, 8 frames, +, 22 frames, A. Put it on the first frame that takes the +", skip, nullptr, 0, 0, 0},
    {"Menus", "Mash the skip", "+ and A in turn, when the first possible frame is not known", mashSkip, "Frames", 60, 2, 1200},
    {"Menus", "Mash text", "B and A in turn, one press every frame", mashText, "Frames", 60, 2, 1200},
    {"Menus", "Wait", "Nothing at all", wait, "Frames", 30, 1, 1200},
    {"On landing", "Jump on landing", "Finds the frame he lands on and jumps there. Also skips the stun of a long fall. More than one: jumps again on every landing, for a triple jump", nullptr, "Hold B (frames)", 10, 1, 40, 1},
    {"On landing", "Framethrow", "A throw on the very frame he lands. Skips the stun of a long fall, and thrown to the side he keeps his speed. Only out of a fall, not out of a jump", nullptr, "Hold the stick (frames)", 15, 1, 60, 2},
};
const s32 moveNum = sizeof(moves) / sizeof(moves[0]);

f32 besideAngle = 90;
bool besideFollow = false;
static s32 sBeside = -1, sBesideTo = -1;  // rows, first and last one
static f32 sBesideBy = 90, sBesideWay = 0;
static bool sBesideFollow = false;

f32 velocityWay() {
    Readout r;
    readOut(&r);
    return atan2f(-r.vel.z, r.vel.x) * 57.29578f;
}
void besideSet(s32 from, s32 to, f32 by, bool follow) {
    sBeside = from, sBesideTo = to, sBesideBy = by, sBesideFollow = follow;
}
void besideOff(s32 frame) {
    if (frame < 0 || (sBeside >= 0 && frame >= sBeside - 1 && frame <= sBesideTo))
        sBeside = -1;
}
void besideRow(s32 frame, Row* r, bool played) {
    if (sBeside < 0 || frame < sBeside || frame > sBesideTo || finder.running)
        return;
    if (frame == sBeside || sBesideFollow)
        sBesideWay = velocityWay();
    const f32 a = stickOf(sBesideWay + sBesideBy) * .01745329f;
    r->lx = (s16)(cosf(a) * 32767), r->ly = (s16)(sinf(a) * 32767);
    if (!(rows[frame] == *r))
        g.dirty = true, marksOld(frame);
    rows[frame] = *r;
    if (frame == g.cur)
        g.pending = *r;
    if (played && frame == sBesideTo)
        sBeside = -1;
}

s32 movePut(s32 index, f32 angle, s32 count) {
    static Row made[1400];
    if (index < 0 || index >= moveNum || !moves[index].make || g.mode != Mode::Paused || g.cur < 0)
        return 0;
    const s32 n = moves[index].make(made, angle, count);
    remember();
    for (s32 i = 0; i < n && g.cur + i < cMaxRows; i++)
        rows[g.cur + i] = made[i];
    if (g.count < g.cur + n)
        g.count = g.cur + n < cMaxRows ? g.cur + n : cMaxRows;
    rowChanged(g.cur);
    g.source = Core::FromRow;
    besideOff(-1);
    if (moves[index].stickFrom >= 0)
        sBeside = g.cur + moves[index].stickFrom, sBesideTo = g.cur + n - 1, sBesideBy = besideAngle, sBesideFollow = besideFollow;
    say("%s: %d frames", moves[index].name, n);
    return n;
}

}  // namespace studio
