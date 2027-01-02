#include "studio/Tools.h"

#include "al/Library/Camera/CameraUtil.h"
#include "al/Library/LiveActor/ActorPoseUtil.h"

#include "nn/fs/fs_directories.h"

#include <cmath>
#include <cstdio>
#include <cstring>

#include "devgui/DevGuiManager.h"
#include "helpers/GetHelper.h"
#include "helpers/InputHelper.h"
#include "imgui.h"
#include "smo-tas/STAS.h"

#include "helpers/MathHelper.h"
#include "game/Player/PlayerAnimator.h"

namespace studio {

// ---- look: dark ink, amber for "now", teal for buttons, coral for warnings
static constexpr ImU32 cInk = IM_COL32(16, 18, 24, 232), cInk2 = IM_COL32(27, 30, 39, 255), cLine = IM_COL32(52, 58, 74, 255), cText = IM_COL32(236, 232, 222, 255), cDim = IM_COL32(139, 143, 158, 255),
                       cAmber = IM_COL32(255, 178, 62, 255), cTeal = IM_COL32(74, 201, 186, 255), cCoral = IM_COL32(255, 106, 92, 255), cOff = IM_COL32(58, 64, 81, 255);

static bool sMenu = false;
static s32 sPage = 0;
static bool sShowPad = true, sShowInfo = true, sShowLine = true;

static bool hint() {  // the first seconds in a stage
    static s32 t = 0;
    return tryGetStageScene() && t < 480 && ++t;
}

static ImDrawList* dl() {
    return ImGui::GetForegroundDrawList();
}
static ImU32 fade(ImU32 c, f32 k) {
    return (c & 0x00FFFFFF) | (ImU32)((c >> 24) * k) << 24;
}
static ImVec2 textSize(const char* s, f32 size) {
    return ImGui::GetFont()->CalcTextSizeA(size, 4000, 0, s);
}
static void text(f32 x, f32 y, f32 size, ImU32 c, const char* s) {
    dl()->AddText(ImGui::GetFont(), size, {x, y}, c, s);
}
static void textMid(f32 x, f32 y, f32 size, ImU32 c, const char* s) {
    const ImVec2 t = textSize(s, size);
    text(x - t.x / 2, y - t.y / 2, size, c, s);
}
static void textRight(f32 x, f32 y, f32 size, ImU32 c, const char* s) {
    text(x - textSize(s, size).x, y, size, c, s);
}
static void panel(ImVec2 a, ImVec2 b) {
    dl()->AddRectFilled(a, b, cInk, 10);
    dl()->AddRect(a, b, cLine, 10);
}
static bool over(ImVec2 a, ImVec2 b) {
    const ImVec2 m = ImGui::GetIO().MousePos;
    return !sMenu && m.x >= a.x && m.x < b.x && m.y >= a.y && m.y < b.y;
}
static bool ready() {
    return g.mode == Mode::Paused && g.cur >= g.target && g.cur >= 0;
}
static s32 sLastMouse = -1;
static void byMouse() {
    if (g.source != Core::FromMouse || sLastMouse != g.cur)
        remember();
    sLastMouse = g.cur;
    g.source = Core::FromMouse;
    if (g.cur >= 0 && g.cur < g.count && !(rows[g.cur] == g.pending)) {
        rows[g.cur] = g.pending;
        g.dirty = true;
        marksOld(g.cur);
    }
}

// ---- controller

static void padButton(ImVec2 c, f32 r, const char* name, s32 bit, f32 wide = 0) {
    const ImVec2 a{c.x - r - wide, c.y - r}, b{c.x + r + wide, c.y + r};
    const bool on = g.pending.buttons >> bit & 1, hot = ready() && over(a, b);
    dl()->AddRectFilled(a, b, on ? cTeal : cOff, r);
    if (hot)
        dl()->AddRect(a, b, cText, r, 0, 1.5f);
    textMid(c.x, c.y, r * 1.15f, on ? IM_COL32(10, 30, 28, 255) : cText, name);
    if (hot && ImGui::GetIO().MouseClicked[0]) {
        g.pending.buttons ^= 1 << bit;
        byMouse();
    }
}

// ---- numbers typed by hand: a click on the angle or the magnitude under a stick
static s32 sField = -1;  // 0 1 left stick, 2 3 right stick
static char sTyped[12];
static s32 sTypedNum = 0;
bool typing() {
    return sField >= 0;
}
void typeStart(s32 field) {
    if (!ready())
        return;
    sField = field, sTypedNum = 0, sTyped[0] = 0;
}
static void setStick(s16* x, s16* y, s32 what, f32 v) {
    f32 a = *x || *y ? atan2f(*y, *x) : 1.5707963f, l = sqrtf((f32)*x * *x + (f32)*y * *y) / 32767.f;
    if (what)
        l = fminf(fmaxf(v, 0), 1);
    else {
        a = v * .0174532925f;
        if (l < .001f)
            l = 1;
    }
    *x = (s16)roundf(cosf(a) * l * 32767), *y = (s16)roundf(sinf(a) * l * 32767);
}
static void typeDone() {  // into the next frame, or into all selected ones
    const s32 field = sField;
    sField = -1;
    f32 v = 0;
    if (!sTypedNum || sscanf(sTyped, "%f", &v) != 1 || !ready())
        return;
    if (selectFrom >= 0) {
        remember();
        for (s32 f = selectFrom; f <= selectTo && f < g.count; f++)
            setStick(field < 2 ? &rows[f].lx : &rows[f].rx, field < 2 ? &rows[f].ly : &rows[f].ry, field & 1, v);
        rowChanged(selectFrom);
        if (g.cur >= selectFrom && g.cur <= selectTo && g.cur < g.count)
            g.pending = rows[g.cur], g.source = Core::FromRow;
        say("Set on frames %d to %d", selectFrom, selectTo < g.count ? selectTo : g.count - 1);
        return;
    }
    byMouse();  // (history first)
    setStick(field < 2 ? &g.pending.lx : &g.pending.rx, field < 2 ? &g.pending.ly : &g.pending.ry, field & 1, v);
    byMouse();
}
static void typeKeys() {
    using K = nn::hid::KeyboardKey;
    if (!typing())
        return;
    if (!ready() || sMenu || !sShowPad) {
        sField = -1;
        return;
    }
    auto put = [](char c) {
        if (sTypedNum < 10)
            sTyped[sTypedNum++] = c, sTyped[sTypedNum] = 0;
    };
    static constexpr struct { K a, b; char c; } keys[] = {{K::D0, K::NumPad0, '0'}, {K::D1, K::NumPad1, '1'}, {K::D2, K::NumPad2, '2'}, {K::D3, K::NumPad3, '3'}, {K::D4, K::NumPad4, '4'}, {K::D5, K::NumPad5, '5'},
                                                      {K::D6, K::NumPad6, '6'}, {K::D7, K::NumPad7, '7'}, {K::D8, K::NumPad8, '8'}, {K::D9, K::NumPad9, '9'}, {K::Minus, K::NumPadSubtract, '-'}, {K::Period, K::NumPadDot, '.'}, {K::Comma, K::Comma, '.'}};
    for (auto& k : keys)
        if (keyTap(k.a) || (k.b != k.a && keyTap(k.b)))
            if ((k.c != '-' || !sTypedNum) && (k.c != '.' || !strchr(sTyped, '.')))
                put(k.c);
    if (keyTap(K::Backspace) && sTypedNum)
        sTyped[--sTypedNum] = 0;
    if (keyTap(K::Escape))
        sField = -1;
    else if (keyTap(K::Return) || keyTap(K::NumPadEnter))
        typeDone();
    else if (keyTap(K::Tab)) {  // angle, magnitude, angle ...
        const s32 other = sField ^ 1;
        typeDone();
        typeStart(other);
    }
}
static void typeBox(ImVec2 a, ImVec2 b, s32 field, const char* now) {
    const bool on = sField == field, hot = ready() && over(a, b);
    dl()->AddRectFilled(a, b, on ? cInk2 : fade(cOff, .45f), 4);
    if (on || hot)
        dl()->AddRect(a, b, on ? cAmber : cText, 4);
    char s[24];
    snprintf(s, sizeof(s), "%s%s", on ? sTyped : now, on && ImGui::GetFrameCount() / 20 % 2 ? "_" : "");
    textMid((a.x + b.x) / 2, (a.y + b.y) / 2, 14, on ? cAmber : cText, on && !*s ? " " : s);
    if (ImGui::GetIO().MouseClicked[0]) {
        if (hot && !on) {
            if (typing())
                typeDone();
            typeStart(field);
        } else if (on && !hot)
            typeDone();
    }
}

static void padStick(ImVec2 c, f32 r, s16* x, s16* y, s32 id, s32 click) {
    static s32 held = -1;
    ImGuiIO& io = ImGui::GetIO();
    const bool hot = ready() && over({c.x - r - 8, c.y - r - 8}, {c.x + r + 8, c.y + r + 8});
    dl()->AddCircleFilled(c, r, cInk2, 48);
    dl()->AddCircle(c, r, hot || held == id ? cText : cLine, 48, 1.5f);
    dl()->AddLine({c.x - r, c.y}, {c.x + r, c.y}, fade(cLine, .6f));
    dl()->AddLine({c.x, c.y - r}, {c.x, c.y + r}, fade(cLine, .6f));
    if (hot && io.MouseClicked[0])
        held = id;
    if (!io.MouseDown[0])
        held = -1;
    if (held == id && ready()) {
        f32 dx = (io.MousePos.x - c.x) / r, dy = (c.y - io.MousePos.y) / r;
        f32 l = sqrtf(dx * dx + dy * dy);
        if (l > .85f || (l > 1e-3f && io.KeyShift)) {  // near the rim = exactly full tilt; Shift = full tilt in steps of 15 degrees
            f32 a = atan2f(dy, dx);
            if (io.KeyShift)
                a = roundf(a / 0.2617994f) * 0.2617994f;
            dx = cosf(a), dy = sinf(a);
        } else if (l < .1f)
            dx = dy = 0;
        *x = (s16)(dx * 32767);
        *y = (s16)(dy * 32767);
        byMouse();
    }
    if (hot && io.MouseClicked[1]) {  // right click = middle
        *x = *y = 0;
        byMouse();
    }
    if (hot && io.MouseWheel != 0 && (*x || *y)) {  // wheel = turn by 1 degree, with Shift 0.1
        const f32 a = atan2f(*y, *x) + io.MouseWheel * (io.KeyShift ? 0.0017453f : 0.0174533f), l = sqrtf((f32)*x * *x + (f32)*y * *y);
        *x = (s16)(cosf(a) * l), *y = (s16)(sinf(a) * l);
        byMouse();
    }
    const ImVec2 k{c.x + *x / 32767.f * r, c.y - *y / 32767.f * r};
    const bool tilt = *x || *y;
    if (tilt)
        dl()->AddLine(c, k, cAmber, 2.5f);
    dl()->AddCircleFilled(k, r * .3f, g.pending.buttons >> click & 1 ? cTeal : tilt ? cAmber : cDim, 32);
    char s[32];
    snprintf(s, sizeof(s), tilt ? "%.2f\xC2\xB0" : "-", atan2f(*y, *x) * 57.29578f);
    const f32 ty = c.y + r + 6;
    typeBox({c.x - 62, ty}, {c.x + 8, ty + 20}, id * 2, s);
    snprintf(s, sizeof(s), tilt ? "%.3f" : "0", sqrtf((f32)*x * *x + (f32)*y * *y) / 32767.f);
    typeBox({c.x + 12, ty}, {c.x + 62, ty + 20}, id * 2 + 1, s);
}

static void drawPad(ImVec2 p) {
    const ImVec2 size{430, 262};
    panel(p, {p.x + size.x, p.y + size.y});
    static const char* const from[] = {"from the timeline", "from your controller", "set with the mouse"};
    if (typing()) {
        char s[64];
        if (selectFrom >= 0)
            snprintf(s, sizeof(s), "Type for frames %d to %d", selectFrom, selectTo);
        else
            snprintf(s, sizeof(s), sField & 1 ? "Type the magnitude, 0 to 1" : "Type the angle, 90 = up");
        text(p.x + 16, p.y + 10, 16, cAmber, s);
    } else
        text(p.x + 16, p.y + 10, 16, cText, "Next frame");
    if (g.two && !typing())
        for (s32 i = 0; i < 2; i++) {
            const ImVec2 a{p.x + 116 + i * 40, p.y + 8}, b{a.x + 36, a.y + 20};
            const bool on = g.who == i, hot = ready() && over(a, b);
            dl()->AddRectFilled(a, b, on ? cAmber : cOff, 6);
            if (hot)
                dl()->AddRect(a, b, cText, 6);
            textMid((a.x + b.x) / 2, (a.y + b.y) / 2, 13, on ? cInk2 : cText, i ? "P2" : "P1");
            if (hot && ImGui::GetIO().MouseClicked[0])
                takePlayer(i);
        }
    textRight(p.x + size.x - 16, p.y + 11, 14, typing() || g.source == Core::FromRow ? cDim : cAmber, typing() ? "Enter, Tab, Esc" : from[g.source]);
    const f32 x = p.x, y = p.y + 30;
    padButton({x + 62, y + 20}, 11, "ZL", cSTAS_ZL, 14);
    padButton({x + 122, y + 20}, 11, "L", cSTAS_L, 14);
    padButton({x + size.x - 122, y + 20}, 11, "R", cSTAS_R, 14);
    padButton({x + size.x - 62, y + 20}, 11, "ZR", cSTAS_ZR, 14);
    padButton({x + 190, y + 20}, 9, "-", cSTAS_Minus);
    padButton({x + 240, y + 20}, 9, "+", cSTAS_Plus);
    padStick({x + 78, y + 92}, 44, &g.pending.lx, &g.pending.ly, 0, cSTAS_LeftStick);
    padStick({x + 278, y + 92}, 44, &g.pending.rx, &g.pending.ry, 1, cSTAS_RightStick);
    padButton({x + 176, y + 66}, 11, "\xE2\x86\x91", cSTAS_DUp);
    padButton({x + 176, y + 112}, 11, "\xE2\x86\x93", cSTAS_DDown);
    padButton({x + 153, y + 89}, 11, "\xE2\x86\x90", cSTAS_DLeft);
    padButton({x + 199, y + 89}, 11, "\xE2\x86\x92", cSTAS_DRight);
    padButton({x + 376, y + 62}, 14, "X", cSTAS_X);
    padButton({x + 376, y + 118}, 14, "B", cSTAS_B);
    padButton({x + 348, y + 90}, 14, "Y", cSTAS_Y);
    padButton({x + 404, y + 90}, 14, "A", cSTAS_A);

    // shakes: one hand and both hands, four directions each
    static const char* const arrow[] = {"", "\xE2\x86\x91", "\xE2\x86\x93", "\xE2\x86\x90", "\xE2\x86\x92"};
    for (s32 both = 0; both < 2; both++) {
        const f32 sx = x + 16 + both * 206;
        text(sx, y + 183, 14, cDim, both ? "Shake both" : "Shake one");
        for (s32 d = 1; d < 5; d++) {
            const ImVec2 a{sx + 76 + (d - 1) * 28.f, y + 180}, b{a.x + 24, a.y + 24};
            const bool on = g.pending.shake == d && g.pending.bothHands == both, hot = ready() && over(a, b);
            dl()->AddRectFilled(a, b, on ? cAmber : cOff, 6);
            if (hot)
                dl()->AddRect(a, b, cText, 6, 0, 1.5f);
            textMid((a.x + b.x) / 2, (a.y + b.y) / 2, 15, on ? cInk2 : cText, arrow[d]);
            if (hot && ImGui::GetIO().MouseClicked[0]) {
                g.pending.shake = on ? 0 : d;
                g.pending.bothHands = on ? 0 : both;
                byMouse();
            }
        }
    }
}

// ---- numbers

// degrees: 0 = +x, 90 = -z in the world (as the stick with /absStick); on the stick 90 = up
static f32 cameraAngle() {
    al::Scene* scene = tryGetScene();
    if (!scene)
        return 90;
    const sead::LookAtCamera& c = al::getLookAtCamera(scene, 0);
    return atan2f(-(c.mAt.z - c.mPos.z), c.mAt.x - c.mPos.x) * 57.29578f;
}
static f32 turn(f32 a) {
    while (a > 180)
        a -= 360;
    while (a <= -180)
        a += 360;
    return a;
}
f32 stickOf(f32 world) {
    return turn(STAS::instance()->mIsUseAbsJoystick ? world : world - cameraAngle() + 90);
}
static f32 worldOf(f32 stick) {
    return turn(STAS::instance()->mIsUseAbsJoystick ? stick : stick + cameraAngle() - 90);
}
struct Ways {
    bool ok;
    f32 way, face, speed;
};
static Ways ways() {
    Readout r;
    readOut(&r);
    const f32 v = hypotf(r.vel.x, r.vel.z), yaw = r.yaw * 0.01745329f;
    const f32 face = atan2f(-cosf(yaw), sinf(yaw)) * 57.29578f;
    return {r.ok, v < 2 ? face : atan2f(-r.vel.z, r.vel.x) * 57.29578f, face, v};  // standing: the way he faces
}

Axis axis;
void axisOf(const sead::Vector3f& v, f32* along, f32* right) {
    const f32 a = axis.way * 0.01745329f, c = cosf(a), s = sinf(a);
    *along = v.x * c - v.z * s;
    *right = v.x * s + v.z * c;
}
void axisSet(s32 how) {
    Readout r;
    readOut(&r);
    const Ways w = ways();
    if (!r.ok)
        return;
    axis = {true, r.pos, how ? w.way : w.face};
    say(how ? "Line set along his velocity, %.2f degrees" : "Line set where he faces, %.2f degrees", axis.way);
}

// the numbers in the panel, each can be switched on and off in Numbers
enum Num { cDoing, cAnim, cSpeed, cSeen, cSlope, cPosX, cPosY, cPosZ, cWay, cFacing, cBetween, cCapPos, cCapFar, cVel, cMore, cAll, cLkAngle, cEuler, cQuat, cStep, cAnimAt, cSubAnim, cCamPos, cNums };
static const char* const cNumNames[cNums] = {"Doing", "Animation", "Speed flat / up", "Moved", "Along slope", "X", "Y", "Z", "Velocity angle", "Facing", "Between them", "Cappy", "Cappy away", "Velocity", "Vel delta", "Speed H V S", "H speed angle", "Euler", "Quat", "NRV step", "Anim frame", "Sub anim", "Camera pos"};
static const char* const cNumInfo[cNums] = {"State of Mario", "Name of the animation", "The velocity the game stores", "What he really moved in the last frame, flat and up", "The velocity along the ground he is on, and away from it", "", "", "", "Way of his velocity, 0 = +x, 90 = -z (as the stick with absStick)", "The way he looks", "Angle between velocity and facing", "Where Cappy is", "How far Cappy is from Mario", "x, y, z as the game stores it", "Velocity against the frame before", "Flat, up, and all together (as in LunaKit)", "Way of his velocity, 0 = towards +z (as in LunaKit)", "Turn of Mario in degrees (as in LunaKit)", "Turn of Mario as the game stores it", "Frames in this state", "Frame of the animation, and how long it is", "The animation on top, its frame and length", "Where the game's camera is"};
static bool sNums[cNums] = {true, false, true, false, false, true, true, true, false, true, false, true, false, false, false, false, false, false, false, false, false, false, false};
static s32 sFromActor = -1;  // the watched ones are measured from Mario, or from one of them

static f32 infoHeight() {
    s32 n = 0;
    for (bool on : sNums)
        n += on;
    return 67 + 21.f * (n + (refTo >= 0) + watchedNum * 3 + (axis.on ? 3 : 0) + (moonIndex >= 0 ? 6 : 0));
}
static void lunaNumber(s32 i, const Readout& r, char* s, s32 size) {  // the ones of LunaKit's info window, worked out the same way
    PlayerActorHakoniwa* p = tryGetPlayerActorHakoniwa();
    const sead::Quatf& q = al::getQuat(p);
    PlayerAnimator* a = p->mAnimator;
    auto three = [&](const sead::Vector3f& v) { snprintf(s, size, "%.2f  %.2f  %.2f", v.x, v.y, v.z); };
    switch (i) {
    case cVel: three(r.vel); break;
    case cMore:
        if (r.moreOk)
            three(r.more);
        break;
    case cAll: snprintf(s, size, "%.2f  %.2f  %.2f", hypotf(r.vel.x, r.vel.z), r.vel.y, sqrtf(r.vel.x * r.vel.x + r.vel.y * r.vel.y + r.vel.z * r.vel.z)); break;
    case cLkAngle: {
        const f32 w = atan2f(r.vel.x, r.vel.z) * 57.29578f;
        snprintf(s, size, "%.2f", w < 0 ? w + 360 : w);
        break;
    }
    case cEuler: {
        sead::Quatf copy = q;
        three(MathHelper::QuatToEuler(&copy) * 57.29578f);
        break;
    }
    case cQuat: snprintf(s, size, "%.2f  %.2f  %.2f  %.2f", q.x, q.y, q.z, q.w); break;
    case cStep: snprintf(s, size, "%d", r.step); break;
    case cAnimAt:
        if (a)
            snprintf(s, size, "%.0f / %.0f", a->getAnimFrame(), a->getAnimFrameMax());
        break;
    case cSubAnim:
        if (a)
            snprintf(s, size, "%.20s %.0f / %.0f", a->mCurSubAnim.cstr(), a->getSubAnimFrame(), a->getSubAnimFrameMax());
        break;
    case cCamPos: three(al::getLookAtCamera(tryGetStageScene(), 0).mPos); break;
    }
}
static void drawInfo(ImVec2 p) {
    Readout r;
    readOut(&r);
    const ImVec2 size{300, infoHeight()};
    panel(p, {p.x + size.x, p.y + size.y});
    if (!r.ok) {
        textMid(p.x + size.x / 2, p.y + size.y / 2, 16, cDim, "Loading");
        return;
    }
    char s[96];
    snprintf(s, sizeof(s), "%.2f", r.moved);
    text(p.x + 16, p.y + 10, 34, cAmber, s);
    text(p.x + 16 + textSize(s, 34).x + 8, p.y + 26, 14, cDim, "observed");
    textRight(p.x + size.x - 16, p.y + 24, 15, r.ground ? cTeal : cText, r.ground ? "ground" : "air");
    f32 y = p.y + 56;
    auto line = [&](const char* name, const char* value) {
        text(p.x + 16, y, 15, cDim, name);
        textRight(p.x + size.x - 16, y, 15, cText, value);
        y += 21;
    };
    const Ways w = ways();
    for (s32 i = 0; i < cNums; i++) {
        if (!sNums[i])
            continue;
        snprintf(s, sizeof(s), "-");
        switch (i) {
        case cDoing: snprintf(s, sizeof(s), "%s %s", r.state[0] ? r.state : "cutscene", r.nerve); break;
        case cAnim: snprintf(s, sizeof(s), "%s", r.anim); break;
        case cSpeed: snprintf(s, sizeof(s), "%.3f / %.3f", hypotf(r.vel.x, r.vel.z), r.vel.y); break;
        case cSeen:
            if (g.cur > 0 && trackTo >= g.cur && !track[g.cur - 1].cut) {
                const sead::Vector3f d = track[g.cur].pos - track[g.cur - 1].pos;
                snprintf(s, sizeof(s), "%.3f / %.3f", hypotf(d.x, d.z), d.y);
            }
            break;
        case cSlope:
            if (r.ground) {
                const f32 off = r.vel.x * r.normal.x + r.vel.y * r.normal.y + r.vel.z * r.normal.z;
                const sead::Vector3f a = r.vel - r.normal * off;
                snprintf(s, sizeof(s), "%.3f / %.3f", sqrtf(a.x * a.x + a.y * a.y + a.z * a.z), off);
            }
            break;
        case cPosX: snprintf(s, sizeof(s), "%.3f", r.pos.x); break;
        case cPosY: snprintf(s, sizeof(s), "%.3f", r.pos.y); break;
        case cPosZ: snprintf(s, sizeof(s), "%.3f", r.pos.z); break;
        case cWay: snprintf(s, sizeof(s), "%.2f\xC2\xB0", w.way); break;
        case cFacing: snprintf(s, sizeof(s), "%.2f\xC2\xB0", r.yaw); break;
        case cBetween: snprintf(s, sizeof(s), "%.2f\xC2\xB0", fabsf(turn(w.way - w.face))); break;
        case cCapPos:
            if (r.capOut)
                snprintf(s, sizeof(s), "%.0f  %.0f  %.0f", r.cap.x, r.cap.y, r.cap.z);
            else
                snprintf(s, sizeof(s), "on his head");
            break;
        case cCapFar:
            if (r.capOut)
                snprintf(s, sizeof(s), "%.1f / %.1f", hypotf(r.cap.x - r.pos.x, r.cap.z - r.pos.z), r.cap.y - r.pos.y);
            break;
        }
        if (i > cCapFar)
            lunaNumber(i, r, s, sizeof(s));
        line(cNumNames[i], s);
    }
    if (f32 ahead, away; refTo >= 0) {
        const char* n = strrchr(refName, '~');
        char v[32];
        snprintf(v, sizeof(v), "Against %.12s", n ? n + 1 : refName);
        if (!versionGain(g.cur, &ahead, &away))
            snprintf(s, sizeof(s), "-");
        else if (away < 300)
            snprintf(s, sizeof(s), "%.1f frames %s", fabsf(ahead), ahead >= 0 ? "ahead" : "behind");
        else
            snprintf(s, sizeof(s), "on another way");
        line(v, s);
    }
    if (axis.on) {
        f32 along, right;
        axisOf(r.pos - axis.pos, &along, &right);
        snprintf(s, sizeof(s), "%.3f %s", fabsf(right), fabsf(right) < .0005f ? "" : right > 0 ? "right" : "left");
        text(p.x + 16, y, 15, cAmber, "Off the line");
        textRight(p.x + size.x - 16, y, 15, cAmber, s);
        y += 21;
        snprintf(s, sizeof(s), "%.3f", along);
        line("Along it", s);
        axisOf(r.vel, &along, &right);
        snprintf(s, sizeof(s), "%.3f / %.3f %s", along, fabsf(right), fabsf(right) < .0005f ? "" : right > 0 ? "right" : "left");
        line("Speed on / off", s);
    }
    if (moonIndex >= 0) {
        MoonTouch t;
        const bool ok = moonLook(&t);
        const f32 dx = t.pos.x - t.moon.x, dz = t.pos.z - t.moon.z, side = hypotf(dx, dz);
        snprintf(s, sizeof(s), !ok ? "not here" : t.gap > 0 ? "%.2f to go" : "touching, %.2f deep", fabsf(t.gap));
        text(p.x + 16, y, 15, cAmber, "Moon");
        textRight(p.x + size.x - 16, y, 15, cAmber, s);
        y += 21;
        snprintf(s, sizeof(s), !ok ? "-" : !t.awake ? "off" : t.wait == 1 ? "in 1 frame" : t.wait > 0 ? "in %d frames" : "yes", t.wait);
        line("Can be taken", s);
        f32 low = 0, high = 0;
        if (ok && moonHeights(t, dx, dz, &low, &high))
            snprintf(s, sizeof(s), "%.2f to %.2f", low, high);
        else
            snprintf(s, sizeof(s), ok ? "too far beside it" : "-");
        line("Y that touches", s);
        const f32 most = ok ? moonSide(t, side > .01f ? dx / side : 1, side > .01f ? dz / side : 0, t.pos.y) : -1;
        if (most >= 0)
            snprintf(s, sizeof(s), "%.2f / %.2f", side, most);
        else
            snprintf(s, sizeof(s), ok ? "%.2f / -" : "-", side);
        line("Beside it / most", s);
        s32 best = 0;
        for (s32 i = 1; i <= ahead.num; i++)
            if (aheadGap[i] < aheadGap[best])
                best = i;
        const bool asked = ahead.ok && ahead.from == g.cur;
        if (!ok || !asked || aheadGap[best] > 1e8f)
            snprintf(s, sizeof(s), ok && !asked ? "press T" : "-");
        else if (const s32 k = moonGrab(); k >= 0)
            snprintf(s, sizeof(s), "takes it on %d", ahead.from + k + 1);
        else if (aheadGap[best] <= 0)
            snprintf(s, sizeof(s), "too early by %d on %d", aheadWait[best], ahead.from + best);
        else
            snprintf(s, sizeof(s), "%.2f away on %d", aheadGap[best], ahead.from + best);
        line("Look ahead", s);
        const s32 first = ok && asked ? moonFirst() : -1;
        if (first < 0)
            snprintf(s, sizeof(s), ok && !asked ? "press T" : "-");
        else if (aheadLow[first] > 1e8f)
            snprintf(s, sizeof(s), "%d, beside it", ahead.from + first);
        else {
            const f32 y2 = ahead.at[first].pos.y, spare = y2 - aheadLow[first];
            snprintf(s, sizeof(s), y2 > aheadHigh[first] ? "%d, %.2f too high" : spare < 0 ? "%d, %.2f too low" : "%d, %.2f to spare", ahead.from + first, y2 > aheadHigh[first] ? y2 - aheadHigh[first] : fabsf(spare));
        }
        line("Opens on", s);
    }
    ActorInfo from;
    sead::Vector3f origin = r.pos;
    if (watchLook(sFromActor, &from))
        origin = from.pos;
    for (s32 i = 0; i < watchedNum; i++) {
        ActorInfo a;
        const bool ok = watchLook(i, &a);
        text(p.x + 16, y, 15, cAmber, ok ? a.name : watched[i].kind);
        textRight(p.x + size.x - 16, y, 15, cDim, !ok ? "not here" : !a.there ? "not there yet" : a.hidden ? "off screen" : "");
        y += 21;
        const sead::Vector3f d = a.pos - origin;
        snprintf(s, sizeof(s), "%.1f  %.1f  %.1f", hypotf(d.x, d.z), d.y, sqrtf(d.x * d.x + d.y * d.y + d.z * d.z));
        line(" flat up all", ok ? s : "-");
        const f32 way = atan2f(-d.z, d.x) * 57.29578f;
        snprintf(s, sizeof(s), "%.2f\xC2\xB0 / %.2f\xC2\xB0", way, stickOf(way));
        line(" way / stick", ok ? s : "-");
    }
}

// ---- timeline

struct Lane {
    const char* name;
    u16 bits;
};
static const Lane cLanes[] = {{"A", 1 << cSTAS_A}, {"B", 1 << cSTAS_B}, {"X", 1 << cSTAS_X}, {"Y", 1 << cSTAS_Y}, {"ZL", 1 << cSTAS_ZL}, {"ZR", 1 << cSTAS_ZR}, {"L", 1 << cSTAS_L}, {"R", 1 << cSTAS_R}};
static constexpr f32 cCell = 18, cLaneH = 13;

static s32 sSelect = -1;  // where the selection was begun
static void markToggleAt(s32 f) {
    if (f == g.cur)
        placeMark();
    else
        for (s32 i = 0; i < markCount; i++)
            if (marks[i].frame == f) {
                markToggle(f);
                return;
            }
}

static constexpr f32 cLineH = 176;

static void drawTimeline(ImVec2 a, ImVec2 b) {
    ImGuiIO& io = ImGui::GetIO();
    panel(a, b);
    const f32 left = a.x + 62, top = a.y + 26;
    const s32 back = backTo();  // how far "," still reaches
    if (g.mode == Mode::Paused && g.cur > 0) {
        char s[16];
        snprintf(s, sizeof(s), ", %d", g.cur - back);
        text(a.x + 14, a.y + 7, 13, cTeal, s);
    }
    const s32 shown = (s32)((b.x - 10 - left) / cCell);
    static s32 look = 0;  // wheel = look around, any step brings it back
    static s32 lastCur = -2;
    if (lastCur != g.cur)
        look = 0;
    lastCur = g.cur;
    if (over(a, b) && io.MouseWheel != 0)
        look -= (s32)(io.MouseWheel * (io.KeyShift ? 60 : 6));
    s32 first = g.cur - shown * 2 / 3 + look;
    if (first < 0)
        look -= first, first = 0;

    const f32 stickY = top, lanesY = top + 24, shakeY = lanesY + 8 * cLaneH + 3;
    text(a.x + 14, stickY + 3, 13, cDim, "Stick");
    for (s32 l = 0; l < 8; l++)
        text(a.x + 14, lanesY + l * cLaneH - 1, 13, cDim, cLanes[l].name);
    text(a.x + 14, shakeY, 13, cDim, "Shake");

    if (!io.MouseDown[0])
        sSelect = -1;
    for (s32 i = 0; i < shown; i++) {
        const s32 f = first + i;
        const f32 x = left + i * cCell;
        const bool has = f < g.count, now = f == g.cur;
        const f32 k = f < g.cur ? .55f : 1.f;
        if (f % 10 == 0) {
            char s[16];
            snprintf(s, sizeof(s), "%d", f);
            text(x + 2, a.y + 7, 13, cDim, s);
            dl()->AddLine({x, a.y + 20}, {x, b.y - 8}, cLine);
        }
        if (selectFrom >= 0 && f >= selectFrom && f <= selectTo)
            dl()->AddRectFilled({x, a.y + 22}, {x + cCell, b.y - 8}, IM_COL32(120, 150, 255, 60));
        const ImVec2 h0{x, a.y + 2}, h1{x + cCell, a.y + 22};
        if (ready() && f <= g.count && over(h0, h1)) {
            dl()->AddRect(h0, h1, cText, 3);
            if (io.MouseClicked[0] && !io.KeyShift)
                askGoTo(f), selectFrom = selectTo = -1;
            else if (io.MouseClicked[0])
                sSelect = selectFrom = selectTo = f;
            if (io.MouseClicked[1])
                markToggleAt(f);
        }
        if (sSelect >= 0 && io.MouseDown[0] && io.MousePos.x >= x && io.MousePos.x < x + cCell)
            selectFrom = f < sSelect ? f : sSelect, selectTo = f < sSelect ? sSelect : f;
        for (s32 m = 0; m < markCount; m++)
            if (marks[m].frame == f) {
                dl()->AddTriangleFilled({x + 2, a.y + 3}, {x + 14, a.y + 8}, {x + 2, a.y + 13}, marks[m].ready ? cAmber : cDim);
                dl()->AddLine({x + 2, a.y + 3}, {x + 2, b.y - 8}, fade(cAmber, .7f), 1.5f);
            }
        if (f >= back && f < g.cur) {  // , still reaches these
            dl()->AddRectFilled({x, a.y + 20}, {x + cCell, a.y + 23}, fade(cTeal, .9f));
            if (f == back)
                dl()->AddRectFilled({x, a.y + 16}, {x + 3, a.y + 27}, cTeal, 1);
        }
        if (now)
            dl()->AddRectFilled({x, a.y + 22}, {x + cCell - 1, b.y - 8}, fade(cAmber, .28f), 3);
        const Row& r = now ? g.pending : rows[f < cMaxRows ? f : 0];
        const bool show = has || now;
        const ImVec2 c{x + cCell / 2 - .5f, stickY + 10};
        if (show && (r.lx || r.ly)) {
            dl()->AddLine(c, {c.x + r.lx / 32767.f * 8, c.y - r.ly / 32767.f * 8}, fade(cAmber, k), 2);
            dl()->AddCircleFilled({c.x + r.lx / 32767.f * 8, c.y - r.ly / 32767.f * 8}, 2.5f, fade(cAmber, k));
        } else
            dl()->AddCircleFilled(c, 1.5f, fade(cDim, show ? .8f : .25f));
        for (s32 l = 0; l < 8; l++) {
            const ImVec2 p{x + 1, lanesY + l * cLaneH}, q{x + cCell - 2, p.y + cLaneH - 2};
            const bool on = show && (r.buttons & cLanes[l].bits), hot = ready() && show && over(p, {q.x + 1, q.y + 2});
            dl()->AddRectFilled(p, q, on ? fade(cTeal, k) : fade(cOff, show ? .35f : .12f), 2);
            if (g.two && has && other[f].buttons & cLanes[l].bits)  // the other player: a small mark
                dl()->AddRectFilled({p.x + 5, p.y + 3}, {q.x - 5, q.y - 3}, fade(cCoral, k), 1);
            if (hot) {
                dl()->AddRect(p, q, cText, 2);
                if (io.MouseClicked[0]) {
                    remember();
                    if (now) {
                        g.pending.buttons ^= cLanes[l].bits;
                        byMouse();
                    } else {
                        rows[f].buttons ^= cLanes[l].bits;
                        rowChanged(f);
                    }
                }
            }
        }
        if (show && r.shake) {
            dl()->AddRectFilled({x + 1, shakeY}, {x + cCell - 2, shakeY + 14}, fade(cAmber, k), 3);
            static const char* const n[] = {"", "\xE2\x86\x91", "\xE2\x86\x93", "\xE2\x86\x90", "\xE2\x86\x92"};
            textMid(x + cCell / 2 - .5f, shakeY + 7, 13, cInk2, n[r.shake]);
            if (r.bothHands)
                dl()->AddLine({x + 3, shakeY + 16}, {x + cCell - 4, shakeY + 16}, cAmber, 2);
        }
    }
}

// ---- top bar

static void drawBar(f32 w) {
    dl()->AddRectFilled({0, 0}, {w, 36}, cInk);
    dl()->AddLine({0, 36}, {w, 36}, cLine);
    static const char* const modes[] = {"Off", "Paused", "Playing", "Recording", "Replaying"};
    static const ImU32 colors[] = {cDim, cAmber, cTeal, cCoral, cTeal};
    const s32 m = (s32)g.mode;
    f32 x = 16;
    dl()->AddCircleFilled({x + 5, 18}, 5, colors[m], 20);
    text(x + 18, 9, 17, colors[m], modes[m]);
    x += 130;
    char s[96];
    snprintf(s, sizeof(s), "%d", g.cur < 0 ? 0 : g.cur);
    text(x, 6, 22, cText, s);
    x += textSize(s, 22).x + 8;
    snprintf(s, sizeof(s), "of %d", g.count);
    text(x, 11, 15, cDim, s);
    x = 300;
    snprintf(s, sizeof(s), "%.3f s", ((g.cur < 0 ? 0 : g.cur) - g.zero) / 60.f);
    text(x, 9, 17, cDim, s);
    x = 400;
    text(x, 10, 16, cText, g.name);
    x += textSize(g.name, 16).x + 10;
    text(x, 11, 14, cDim, g.dirty ? "not saved" : "saved");
    x += 90;
    if (g.noteTime > 0)
        text(x, 10, 15, cAmber, g.note);
    else if (finder.running) {
        snprintf(s, sizeof(s), "Trying: %d of %d, best %.2f", finder.tries, finder.all, finder.bestAngle);
        text(x, 10, 15, cTeal, s);
    } else if (camOn())
        text(x, 10, 15, cTeal, "Free camera, F ends it");
    else if (g.stale)
        text(x, 10, 15, cCoral, "An earlier frame was changed, / replays it");
    textRight(w - 16, 10, 15, cDim, ". step  , back  / replay  T look ahead  M savestate  Tab menu");
}

// ---- menu

static bool bigButton(const char* label, const char* info) {
    ImGui::PushID(label);
    const bool hit = ImGui::Button("##b", {-1, 50});
    const ImVec2 a = ImGui::GetItemRectMin();
    ImDrawList* d = ImGui::GetWindowDrawList();
    d->AddText(ImGui::GetFont(), 17, {a.x + 14, a.y + 7}, cText, label);
    d->AddText(ImGui::GetFont(), 14, {a.x + 14, a.y + 28}, cDim, info);
    ImGui::PopID();
    return hit;
}


static void heading(const char* s) {
    ImGui::Dummy({0, 4});
    ImGui::TextColored(ImColor(cAmber), "%s", s);
}
static void hintText(const char* s) {
    ImGui::PushStyleColor(ImGuiCol_Text, cDim);
    ImGui::TextWrapped("%s", s);
    ImGui::PopStyleColor();
}

static void pageSection() {
    if (bigButton("New section from here", "Starts a TAS where Mario stands now"))
        newSection(), sMenu = false;
    if (bigButton("New section without loading", "For races: starts in the game exactly as it is now"))
        newSection(true), sMenu = false;
    if (g.waiting) {
        heading(g.name);
        hintText("It starts without loading the kingdom. Bring the game to the point where the inputs begin, for a race restart: pause menu open, on Retry. Then press /");
        if (bigButton("Start it now", "The same as /"))
            startHere(), sMenu = false;
    }
    if (bool here = g.here; (isOn() || g.waiting) && ImGui::Checkbox("Start without loading the kingdom (race restarts)", &here))
        setHere(here), sMenu = false;
    if (!isOn())
        return;
    if (bigButton("Replay to this frame", "Loads the section again and plays your inputs up to here"))
        replayTo(g.cur), sMenu = false;
    if (bigButton("Back to the start", "Loads the section again and stops on its first frame"))
        replayTo(0), sMenu = false;
    if (bigButton("Cut everything after this frame", "Deletes the inputs behind the one you are on") && g.cur >= 0) {
        remember();
        g.count = g.cur, g.dirty = true, g.pending = Row();
        sMenu = false;
    }
    if (bool two = g.two; ImGui::Checkbox("Two players (loads the section again)", &two))
        setTwo(two), sMenu = false;
    if (g.two)
        hintText("Keys 1 and 2, or P1 and P2 on the controller picture, choose whose inputs you set. The other player's buttons are small red marks in the timeline.");
    if (g.source_[0]) {
        ImGui::Checkbox("Live: take in changes of the script", &liveOn);
        char s[160];
        snprintf(s, sizeof(s), "%s. Savestates in front of the first change stay.", g.source_);
        hintText(s);
    }
    if (bigButton("Start the clock here", "The time at the top counts from this frame"))
        g.zero = g.cur, sMenu = false;
    if (bigButton("Save now", "It also saves by itself when you stop"))
        saveTsv(), say("Saved %s", g.name);
    if (bigButton("Close the section", "Saves and gives you the normal game back"))
        close(), sMenu = false;
}

static nn::fs::DirectoryEntry sSaved[200];
static s64 sSavedNum = 0;
static void lookSaved() {
    sSavedNum = 0;
    nn::fs::DirectoryHandle h;
    if (nn::fs::OpenDirectory(&h, "sd:/smo/tas/studio", nn::fs::OpenDirectoryMode_File).IsFailure())
        return;
    nn::fs::ReadDirectory(&sSavedNum, sSaved, h, 200);
    nn::fs::CloseDirectory(h);
}

static void pageOpen() {
    static char sure[64] = "";  // the one he wants to delete
    heading("Your sections");
    bool any = false;
    for (s64 i = 0; i < sSavedNum; i++) {
        const char* n = sSaved[i].mName;
        if (!strstr(n, ".tas") || strstr(n, "~v"))
            continue;  // kept versions are on their own page
        any = true;
        ImGui::PushID((int)(1000 + i));
        const f32 wide = ImGui::GetContentRegionAvail().x;
        const bool asked = !strcmp(sure, n);
        if (ImGui::Selectable(n, false, 0, {wide - (asked ? 250.f : 90.f), 24})) {
            openProject(n);
            sMenu = false;
        }
        bool gone = false;
        if (asked) {
            ImGui::SameLine(wide - 235);
            if (ImGui::Button("Delete for good", {150, 24}))
                gone = true;
            ImGui::SameLine(wide - 75);
            if (ImGui::Button("Keep", {75, 24}))
                sure[0] = 0;
        } else {
            ImGui::SameLine(wide - 75);
            if (ImGui::Button("Delete", {75, 24}))
                snprintf(sure, sizeof(sure), "%s", n);
        }
        ImGui::PopID();
        if (gone) {
            deleteSection(n);
            sure[0] = 0;
            lookSaved();
            break;
        }
    }
    if (!any)
        hintText("Nothing saved yet. A section saves itself as soon as you stop for two seconds.");
    heading("Scripts of others (.stas)");
    ImGui::Checkbox("Open without loading the kingdom (scripts that begin with a race restart)", &openHere);
    STAS* tas = STAS::instance();
    if (!tas->getEntryCount())
        hintText("Put them into sdmc/smo/tas/scripts");
    for (s64 i = 0; i < tas->getEntryCount(); i++) {
        ImGui::PushID((int)i);
        const bool hit = ImGui::Selectable(tas->getScripts()[i].mName, false, 0, {0, 24});
        ImGui::PopID();
        if (hit) {
            openScript(tas->getScripts()[i].mName);
            sMenu = false;
            break;
        }
    }
}

s32 movePick = 0;
static void pageMoves() {
    s32& pick = movePick;
    static s32 count[40], way = 0;
    static f32 own = 90;
    static bool first = true;
    if (first)
        for (s32 i = 0; i < moveNum; i++)
            count[i] = moves[i].count;
    first = false;
    const Ways w = ways();
    ImGui::BeginChild("list", {250, 0}, ImGuiChildFlags_None);
    const char* group = "";
    for (s32 i = 0; i < moveNum; i++) {
        if (strcmp(group, moves[i].group))
            heading(group = moves[i].group);
        if (ImGui::Selectable(moves[i].name, pick == i, 0, {0, 22}))
            pick = i;
    }
    ImGui::EndChild();
    ImGui::SameLine(0, 16);
    ImGui::BeginGroup();
    ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + 370);
    const Move& m = moves[pick];
    heading(m.name);
    ImGui::TextWrapped("%s", m.info);
    ImGui::PopTextWrapPos();
    ImGui::Dummy({0, 6});
    ImGui::PushItemWidth(350);
    if (m.countName) {
        ImGui::TextUnformatted(m.countName);
        ImGui::SliderInt("##count", &count[pick], m.least, m.most);
    }
    if (m.landing) {
        static s32 thrown = 0, times = 1, far_ = 300;
        static f32 beside = 90;
        static bool right = false;
        if (m.landing == 1) {
            ImGui::TextUnformatted("Jumps in a row");
            ImGui::SliderInt("##times", &times, 1, 5);
        } else {
            static const char* const how[] = {"Y button", "Shake up", "Shake down", "Shake left", "Shake right"};
            ImGui::Combo("##how", &thrown, how, 5);
            if (ImGui::RadioButton("Left of his velocity", !right))
                right = false;
            ImGui::SameLine();
            if (ImGui::RadioButton("Right", right))
                right = true;
            ImGui::SliderFloat("##beside", &beside, 0, 180, "%.2f degrees beside it");
        }
        ImGui::TextUnformatted("Look for the landing within (frames)");
        ImGui::SliderInt("##far", &far_, 10, cMaxAhead);
        ImGui::PopItemWidth();
        ImGui::Dummy({0, 6});
        if (ImGui::Button("Put it there", {170, 40}) && isOn()) {
            landing = {m.landing, count[pick], thrown, right ? -beside : beside, far_, m.landing == 1 ? times : 1};
            landingStart();
            sMenu = false;
        }
        ImGui::SameLine();
        if (ImGui::Button("Undo", {90, 40}))
            undo();
        ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + 370);
        hintText("The real game runs ahead from this frame, so be in the air already or have the inputs up to the fall set. The frames up to the landing keep what they have.");
        ImGui::PopTextWrapPos();
        ImGui::EndGroup();
        return;
    }
    if (m.stickFrom >= 0) {  // worked out frame by frame
        static f32 beside = 90;
        static bool right = false;
        ImGui::TextUnformatted("Stick");
        if (ImGui::RadioButton("Left of his velocity", !right))
            right = false;
        ImGui::SameLine();
        if (ImGui::RadioButton("Right", right))
            right = true;
        ImGui::SliderFloat("##beside", &beside, 0, 180, "%.2f degrees beside it");
        ImGui::Checkbox("Measure it again on every frame", &besideFollow);
        besideAngle = right ? -beside : beside;
        ImGui::Text("His velocity now %.2f, stick %.2f", w.way, stickOf(w.way + besideAngle));
        ImGui::PopItemWidth();
        ImGui::Dummy({0, 6});
        if (ImGui::Button("Put it here", {170, 40}) && isOn()) {
            movePut(pick, stickOf(w.way + besideAngle), count[pick]);
            askAhead();
            sMenu = false;
        }
        ImGui::SameLine();
        if (ImGui::Button("Undo", {90, 40}))
            undo();
        ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + 370);
        hintText("The angle is taken from his velocity on the very frame it is needed, and written into the frames as a normal stick. In the air, measuring on every frame costs speed.");
        ImGui::PopTextWrapPos();
        ImGui::EndGroup();
        return;
    }
    ImGui::TextUnformatted("Stick");
    static const char* const from[] = {"The way he goes", "Left of his way", "Right of his way", "The way he faces", "As set for the next frame", "My own angle"};
    ImGui::Combo("##way", &way, from, 6);
    f32 a = 90;
    if (way == 0)
        a = stickOf(w.way);
    else if (way == 1)
        a = stickOf(w.way + 90);
    else if (way == 2)
        a = stickOf(w.way - 90);
    else if (way == 3)
        a = stickOf(w.face);
    else if (way == 4)
        a = atan2f(g.pending.ly, g.pending.lx) * 57.29578f;
    else {
        ImGui::SliderFloat("##own", &own, -180, 180, "%.2f degrees");
        a = own;
    }
    ImGui::Text("Stick angle %.2f", a);
    ImGui::PopItemWidth();
    ImGui::Dummy({0, 6});
    if (ImGui::Button("Put it here", {170, 40}) && isOn()) {
        movePut(pick, a, count[pick]);
        askAhead();
        sMenu = false;
    }
    ImGui::SameLine();
    if (ImGui::Button("Undo", {90, 40}))
        undo();
    ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + 370);
    hintText("It is written into the frames from now on. Nothing is played yet: look at it in the timeline, then step or press P.");
    ImGui::PopTextWrapPos();
    ImGui::EndGroup();
}

// the roll fills his speed along his facing up to 20 and keeps the speed across it (PlayerStateRolling::appear); the crouch in front of it takes 2.5 % of the part across (4 rolls of Reverse ICC)
struct Rolled {
    f32 speed, turned;  // turned = from his old way toward his facing
};
static Rolled rollOut(f32 v, f32 between, f32 fill, f32 keep) {
    const f32 a = between * 0.01745329f, along = v * cosf(a), across = v * sinf(a) * keep, p = along > fill ? along : fill;
    // his way = angle 0, his facing = angle a; across points back from the facing to his way
    const f32 x = p * cosf(a) + across * sinf(a), y = p * sinf(a) - across * cosf(a);
    return {hypotf(x, y), atan2f(y, x) * 57.29578f};
}

static void pageRoll() {
    static f32 v = 30, between = 90, fill = 20, keep = .975f, want = 35, slow = 1.8f;
    static bool follow = false;
    const Ways w = ways();
    ImGui::PushItemWidth(300);
    ImGui::Checkbox("Take speed and angle from Mario right now", &follow);
    if (follow && w.ok) {
        v = w.speed;
        between = fabsf(turn(w.face - w.way));
    }
    ImGui::SliderFloat("Speed before", &v, 0, 60, "%.3f");
    ImGui::SliderFloat("Facing beside his way", &between, 0, 180, "%.2f deg");
    const Rolled r = rollOut(v, between, fill, keep);
    ImGui::Dummy({0, 4});
    ImGui::TextColored(ImColor(cAmber), "Rolls at %.3f, turned %.2f degrees", r.speed, r.turned);
    ImGui::Text("Along his old way %.3f   beside it %.3f", r.speed * cosf(r.turned * 0.01745329f), r.speed * sinf(r.turned * 0.01745329f));

    // curve over all facings
    f32 bestSpeed = 0, bestAt = 0, bestWay = 0, bestWayAt = 0, near = 1e9f, nearAt = 0, nearSpeed = 0;
    const ImVec2 p = ImGui::GetCursorScreenPos(), s{560, 130};
    ImDrawList* d = ImGui::GetWindowDrawList();
    d->AddRectFilled(p, {p.x + s.x, p.y + s.y}, cInk2, 8);
    const f32 top = fmaxf(hypotf(v, fill), 1) * 1.05f;
    ImVec2 last;
    for (s32 i = 0; i <= 1800; i++) {
        const f32 a = i * .1f;
        const Rolled q = rollOut(v, a, fill, keep);
        const f32 along = q.speed * cosf(q.turned * 0.01745329f);
        if (q.speed > bestSpeed)
            bestSpeed = q.speed, bestAt = a;
        if (along > bestWay)
            bestWay = along, bestWayAt = a;
        if (fabsf(q.turned - want) < near - 1e-4f || (fabsf(q.turned - want) < near + .05f && q.speed > nearSpeed))
            near = fabsf(q.turned - want), nearAt = a, nearSpeed = q.speed;
        const ImVec2 o{p.x + a / 180 * s.x, p.y + s.y - q.speed / top * s.y};
        if (i)
            d->AddLine(last, o, cTeal, 2);
        last = o;
    }
    const ImVec2 o{p.x + between / 180 * s.x, p.y + s.y - r.speed / top * s.y};
    d->AddLine({o.x, p.y}, {o.x, p.y + s.y}, fade(cAmber, .5f));
    d->AddCircleFilled(o, 5, cAmber);
    d->AddText(ImGui::GetFont(), 13, {p.x + 6, p.y + 4}, cDim, "speed after the roll, by the angle between facing and way (0 to 180)");
    ImGui::Dummy(s);
    ImGui::Text("Fastest             %.3f at %.1f degrees", bestSpeed, bestAt);
    ImGui::Text("Most along his way  %.3f at %.1f degrees", bestWay, bestWayAt);
    ImGui::SliderFloat("I want to turn by", &want, 0, 120, "%.1f deg");
    if (near < .5f)
        ImGui::TextColored(ImColor(cAmber), "Face %.1f degrees beside his way, rolls at %.3f", nearAt, nearSpeed);
    else
        ImGui::TextColored(ImColor(cCoral), "A roll can not turn him that far at this speed");
    if (ImGui::CollapsingHeader("Own numbers")) {
        ImGui::SliderFloat("Filled up to", &fill, 0, 40, "%.1f");
        ImGui::SliderFloat("Kept across", &keep, .8f, 1, "%.3f");
        ImGui::SliderFloat("Lost in a throw slide", &slow, 0, 6, "%.2f");
        hintText("20 and 0.975 fit four rolls out of throw slides (within 0.02). After a landing with a turn on the spot the Cloud logs fit 0.93. Out of a ground pound he fills up to 30.");
    }
    f32 c = v;
    char line[160];
    s32 n = snprintf(line, sizeof(line), "Roll after roll: %.1f", c);
    for (s32 i = 0; i < 4; i++) {
        c = rollOut(c - slow, 90, fill, keep).speed;
        n += snprintf(line + n, sizeof(line) - n, "  %.1f", c);
    }
    ImGui::TextUnformatted(line);
    hintText("A shake above 35 cuts him back to 35.");
    ImGui::PopItemWidth();
}

static void pageFind() {
    static s32 width = 20, dir = 0;
    s32 goal = (s32)finder.goal;
    static f32 ownDir = 0;
    const Ways w = ways();
    static f32 fixedWay = 0;
    ImGui::PushItemWidth(260);
    static s32 from[3] = {0, -8, 1}, to[3] = {0, 8, 20}, row = 0;
    s32 kind = (s32)finder.kind;
    hintText("Plays every try in the real game and keeps the best. Nothing is changed until you take it.");
    static const char* const kinds[] = {"The angle of the stick", "When it happens", "How long a button is held"};
    if (ImGui::Combo("What to try", &kind, kinds, 3) && !finder.running)
        finder.kind = (Kind)kind, finder.done = false, finder.tries = 0;  // the old result was for something else
    kind = (s32)finder.kind;
    if (kind == 0)
        ImGui::SliderInt("Frames with this stick", &width, 1, 120);
    else {
        static s32 seen = -1;
        if (seen != g.cur) {  // the selection, else the next button that is pressed
            seen = g.cur;
            row = selectFrom >= g.cur ? selectFrom : g.cur;
            if (selectFrom < g.cur)
                for (s32 f = g.cur; f < g.count && f < g.cur + 300; f++)
                    if (rows[f].buttons & ~(f ? rows[f - 1].buttons : 0)) {
                        row = f;
                        break;
                    }
        }
        ImGui::InputInt(kind == 1 ? "All from this frame on moves" : "Button pressed on frame", &row);
        ImGui::DragIntRange2(kind == 1 ? "Frames later" : "Frames held", &from[kind], &to[kind], .2f, kind == 1 ? -60 : 1, 60);
    }
    ImGui::SliderInt("Judged after so many frames", &finder.look, 1, 300);
    static const char* const goals[] = {"Farthest in a direction", "Fastest at the end", "Highest at the end", "Closest to a point", "Lowest at the end", "Lands first", "Gets to a point first", "Takes the moon as low as possible"};
    if (ImGui::Combo("What counts", &goal, goals, 8) && !finder.running)
        finder.goal = (Goal)goal, finder.done = false, finder.tries = 0;
    if (finder.goal == Goal::Along) {
        static const char* const ds[] = {"The way he goes", "The way he faces", "Where the camera looks", "My own angle"};
        ImGui::Combo("Direction", &dir, ds, 4);
        if (dir == 3)
            ImGui::SliderFloat("World angle", &ownDir, -180, 180, "%.1f");
        fixedWay = dir == 0 ? w.way : dir == 1 ? w.face : dir == 2 ? cameraAngle() : ownDir;
        if (!finder.running)
            finder.direction = fixedWay;
        ImGui::Text("World angle %.2f", finder.direction);
    }
    if (finder.goal == Goal::Near || finder.goal == Goal::Arrive) {
        if (finder.goal == Goal::Arrive)
            ImGui::SliderFloat("This near counts", &finder.radius, 5, 500, "%.0f");
        ImGui::DragFloat3("Point", &finder.point.x, 1, -100000, 100000, "%.1f");
        Readout r;
        if (ImGui::Button("Where he is now"))
            readOut(&r), finder.point = r.pos;
        ImGui::SameLine();
        if (ImGui::Button("End of the look ahead") && ahead.num)
            finder.point = ahead.at[ahead.num].pos;
    }
    if (finder.goal == Goal::Moon)
        hintText("The first frame the moon can be had, and on it as low as he still touches it. Uses the moon picked under Numbers, else the nearest one. The frames above have to reach that far.");
    static f32 angleFrom = 0, angleTo = 360, angleStep = 15;
    if (kind == 0) {
        ImGui::DragFloatRange2("Angles", &angleFrom, &angleTo, 1, -360, 360, "from %.1f", "to %.1f");
        ImGui::SliderFloat("Step", &angleStep, .1f, 45, "%.1f deg");
        ImGui::SliderInt("Then finer rounds", &finder.refine, 0, 5);
    }
    ImGui::Checkbox("Falling off or a cutscene does not count", &finder.mustLive);
    ImGui::Dummy({0, 4});
    if (!finder.running) {
        if (ImGui::Button("Find it", {150, 40}) && isOn()) {
            finder.rowFrom = kind ? row : g.cur;
            finder.rowTo = g.cur + width - 1;
            finder.from = kind ? from[kind] : angleFrom, finder.to = kind ? to[kind] : angleTo;
            finder.step = kind ? 1 : angleStep;
            finderStart();
        }
        if (finder.done) {
            ImGui::SameLine();
            if (ImGui::Button("Take it", {150, 40})) {
                finderApply();
                askAhead();
                sMenu = false;
            }
        }
    } else if (ImGui::Button("Stop", {150, 40}))
        finderStop();
    if (finder.tries) {
        const f32 shown = finder.goal == Goal::Land || finder.goal == Goal::Arrive || finder.goal == Goal::Near || finder.goal == Goal::Lowest ? -finder.best : finder.best;
        if (finder.best < -1e8f)
            ImGui::TextColored(ImColor(cCoral), "None got there yet   (%d tries)", finder.tries);
        else if (finder.goal == Goal::Moon) {
            const s32 late = (s32)ceilf((400 - finder.best) / 1000) - 1;
            ImGui::TextColored(ImColor(cAmber), finder.kind == Kind::Angle ? "Best %.3f degrees: feet %.2f below it, %d late   (%d tries)" : finder.kind == Kind::Shift ? "Best %+.0f frames: feet %.2f below it, %d late   (%d tries)" : "Best held %.0f frames: feet %.2f below it, %d late   (%d tries)", finder.bestAngle, finder.best + 1000 * late, late, finder.tries);
        } else
            ImGui::TextColored(ImColor(cAmber), finder.kind == Kind::Angle ? "Best %.3f degrees: %.3f   (%d tries)" : finder.kind == Kind::Shift ? "Best %+.0f frames: %.3f   (%d tries)" : "Best held %.0f frames: %.3f   (%d tries)", finder.bestAngle, shown, finder.tries);
        const ImVec2 p = ImGui::GetCursorScreenPos(), s{560, 110};
        ImDrawList* d = ImGui::GetWindowDrawList();
        d->AddRectFilled(p, {p.x + s.x, p.y + s.y}, cInk2, 8);
        f32 lo = 1e9f, hi = -1e9f;
        const s32 n = finder.tries < Finder::cPlot ? finder.tries : Finder::cPlot;
        for (s32 i = 0; i < n; i++)
            if (finder.value[i] > -1e8f)
                lo = fminf(lo, finder.value[i]), hi = fmaxf(hi, finder.value[i]);
        for (s32 i = 0; i < n; i++)
            if (finder.value[i] > -1e8f && finder.to > finder.from)
                d->AddCircleFilled({p.x + 8 + (finder.angle[i] - finder.from) / (finder.to - finder.from) * (s.x - 16), p.y + s.y - 8 - (finder.value[i] - lo) / fmaxf(hi - lo, 1e-4f) * (s.y - 16)}, finder.angle[i] == finder.bestAngle ? 6 : 3,
                                   finder.angle[i] == finder.bestAngle ? cAmber : cTeal);
        ImGui::Dummy(s);
    }
    ImGui::PopItemWidth();
}

static void pageVersions() {
    if (!isOn()) {
        hintText("Open a section first.");
        return;
    }
    hintText("Keep a version, change something, and compare: a white ring shows where the kept one is on the same frame, the numbers show how many frames you are ahead.");
    if (bigButton("Keep this version", "Inputs and the way he went, up to the last frame that was played"))
        versionKeep();
    heading("Kept");
    if (!versionNum)
        hintText("None yet.");
    for (s32 i = 0; i < versionNum; i++) {
        ImGui::PushID(i);
        const bool on = refTo >= 0 && !strcmp(refName, versions[i].name);
        ImGui::AlignTextToFramePadding();
        ImGui::TextColored(ImColor(on ? cAmber : cText), "%s", versions[i].name);
        ImGui::SameLine(220);
        ImGui::Text("%d frames", versions[i].rows);
        ImGui::SameLine(330);
        if (ImGui::Button(on ? "Stop" : "Compare", {90, 0}))
            versionCompare(on ? -1 : i);
        ImGui::SameLine();
        if (ImGui::Button("Use its inputs", {170, 0})) {
            versionTake(i);
            sMenu = false;
        }
        ImGui::PopID();
    }
    if (refTo < 0)
        return;
    // gain over the whole way
    heading("Frames ahead, along the way");
    const ImVec2 p = ImGui::GetCursorScreenPos(), s{560, 130};
    ImDrawList* d = ImGui::GetWindowDrawList();
    d->AddRectFilled(p, {p.x + s.x, p.y + s.y}, cInk2, 8);
    static f32 v[281];
    static s32 at = 0, had = -2;
    static char hadName[72];
    if (had != trackTo || strcmp(hadName, refName))
        had = trackTo, at = 0, snprintf(hadName, sizeof(hadName), "%s", refName);
    for (s32 k = 0; k < 12 && at <= 280; k++, at++) {  // a few a picture
        f32 a, b;
        v[at] = versionGain((s32)(at / 280.f * trackTo), &a, &b) && b < 300 ? a : 1e9f;
    }
    f32 lo = -1, hi = 1;
    for (s32 i = 0; i < at; i++)
        if (v[i] < 1e8f)
            lo = fminf(lo, v[i]), hi = fmaxf(hi, v[i]);
    auto y = [&](f32 g) { return p.y + s.y - 8 - (g - lo) / (hi - lo) * (s.y - 16); };
    d->AddLine({p.x, y(0)}, {p.x + s.x, y(0)}, fade(cDim, .6f));
    for (s32 i = 1; i < at; i++)
        if (v[i] < 1e8f && v[i - 1] < 1e8f)
            d->AddLine({p.x + (i - 1) * 2.f, y(v[i - 1])}, {p.x + i * 2.f, y(v[i])}, v[i] >= 0 ? cTeal : cCoral, 2);
    ImGui::Dummy(s);
    ImGui::Text("from %.1f to %.1f frames, above the line = you are ahead", lo, hi);
}

static void pageView() {
    heading("Screen");
    ImGui::Checkbox("Controller", &sShowPad);
    ImGui::SameLine(200);
    ImGui::Checkbox("Numbers", &sShowInfo);
    ImGui::SameLine(400);
    ImGui::Checkbox("Timeline", &sShowLine);
    heading("Camera");
    if (bool on = camOn(); ImGui::Checkbox("Free camera while paused (F)", &on))
        camSet(on);
    ImGui::TextColored(ImColor(cDim), "Only the picture moves. The game still uses its own camera, so things off its screen can be missing.");
    heading("Sound");
    ImGui::Checkbox("Stop sound effects when going back and while the game stands", &quietOn);
    heading("Drawn in the world");
    ImGui::Checkbox("Path", &showPath);
    ImGui::SameLine(200);
    ImGui::Checkbox("Path before the last change", &showOldPath);
    ImGui::Checkbox("Triangles of walls, floors, within", &showTriangles);
    if (showTriangles) {
        ImGui::SameLine(400);
        ImGui::PushItemWidth(180);
        ImGui::SliderFloat("##range", &triangleRange, 100, 2500, "%.0f");
        ImGui::PopItemWidth();
    }
    ImGui::Checkbox("Nearest wall: distance, depth, angle", &showWallInfo);
    ImGui::Checkbox("Foot triangle", &showFeet);
    ImGui::SameLine(200);
    ImGui::Checkbox("Body and Cappy", &showBody);
    ImGui::SameLine(400);
    ImGui::Checkbox("Speed, facing", &showArrows);
    heading("Looking ahead");
    ImGui::PushItemWidth(300);
    ImGui::SliderInt("Frames", &aheadFrames, 5, cMaxAhead);
    ImGui::PopItemWidth();
    ImGui::Checkbox("Do it by itself whenever the input changes", &aheadAuto);
    heading("Playing");
    static s32 speed = 0;
    static const char* const speeds[] = {"Normal", "Half", "Quarter", "Eighth"};
    ImGui::PushItemWidth(200);
    if (ImGui::Combo("Speed of P", &speed, speeds, 4))
        g.slow = 1 << speed;
    ImGui::PopItemWidth();
    if (ImGui::Checkbox("Particles (only for watching: no going back while they are on)", &particles) && particles)
        snapClear();
}

void numbersAs(bool luna) {
    auto set = [](std::initializer_list<Num> on) {
        for (bool& b : sNums)
            b = false;
        for (Num n : on)
            sNums[n] = true;
    };
    if (luna)
        set({cDoing, cStep, cAnim, cAnimAt, cSubAnim, cPosX, cPosY, cPosZ, cVel, cMore, cAll, cLkAngle, cQuat, cEuler, cCamPos});
    else
        set({cDoing, cSpeed, cPosX, cPosY, cPosZ, cFacing, cCapPos});
}
static void pageNumbers() {
    heading("Shown in the panel");
    for (s32 i = 0; i < cNums; i++) {
        ImGui::Checkbox(cNumNames[i], &sNums[i]);
        ImGui::SetItemTooltip("%s", cNumInfo[i]);
        if (i % 3 != 2 && i + 1 < cNums)
            ImGui::SameLine(190.f * (i % 3 + 1));
    }
    if (ImGui::Button("As in LunaKit", {190, 30}))
        numbersAs(true);
    ImGui::SameLine();
    if (ImGui::Button("The usual ones", {190, 30}))
        numbersAs(false);
    hintText("The big number is what he really moved over the ground in the last frame (observed speed).");
    heading("Line to stay on");
    if (ImGui::Button("His facing (L)", {190, 30}))
        axisSet(0);
    ImGui::SameLine();
    if (ImGui::Button("His velocity", {190, 30}))
        axisSet(1);
    if (axis.on) {
        ImGui::SameLine();
        if (ImGui::Button("Remove", {90, 30}))
            axis.on = false;
        ImGui::PushItemWidth(190);
        ImGui::InputFloat("Angle of the line (0 = +x, 90 = -z)", &axis.way, 0, 0, "%.4f");
        ImGui::PopItemWidth();
    }
    heading("Moon to take");
    static s32 nth = 0;
    if (ImGui::Button("Nearest moon", {190, 30}))
        moonPick(nth = 0);
    if (moonIndex >= 0) {
        ImGui::SameLine();
        if (ImGui::Button("Next one", {190, 30}))
            moonPick(++nth);
        ImGui::SameLine();
        if (ImGui::Button("Remove##moon", {90, 30}))
            moonIndex = -1;
    }
    heading("Objects to follow (up to 6)");
    static char find[40] = "";
    static bool there = false;
    static s32 found[40], num = -1, at = -1;
    ImGui::PushItemWidth(260);
    bool again = ImGui::InputTextWithHint("##find", "Name (moon = Shine)", find, sizeof(find));
    ImGui::PopItemWidth();
    ImGui::SameLine();
    again |= ImGui::Checkbox("Only what is there now", &there);
    if (again || num < 0 || at != g.cur)
        num = actorFind(find, there, found, 40), at = g.cur;
    if (watchedNum) {
        static const char* from[cMaxWatched + 1];
        static char names[cMaxWatched][64];
        from[0] = "Mario";
        for (s32 i = 0; i < watchedNum; i++) {
            ActorInfo a;
            snprintf(names[i], sizeof(names[i]), "%s", watchLook(i, &a) ? a.name : watched[i].kind);
            from[i + 1] = names[i];
        }
        s32 pick = sFromActor + 1;
        if (pick > watchedNum)
            pick = 0;
        ImGui::PushItemWidth(260);
        ImGui::Combo("Distances and angles from", &pick, from, watchedNum + 1);
        ImGui::PopItemWidth();
        sFromActor = pick - 1;
    }
    ImGui::TextColored(ImColor(cDim), "%d objects, nearest first. Click one to follow it", actorNum());
    ImGui::BeginChild("actors", {0, fmaxf(ImGui::GetContentRegionAvail().y, 200)}, ImGuiChildFlags_None);
    for (s32 i = 0; i < num; i++) {
        ActorInfo a;
        if (!actorLook(found[i], &a))
            continue;
        bool on = false;
        for (s32 k = 0; k < watchedNum; k++)
            on |= watched[k].index == found[i];
        ImGui::PushID(found[i]);
        char s[160];
        snprintf(s, sizeof(s), "%-22.22s %-22.22s %8.0f %s", a.name, a.kind, a.all, a.there ? "" : "not there");
        if (ImGui::Selectable(s, on, 0, {0, 20}))
            watchToggle(found[i]);
        ImGui::PopID();
    }
    ImGui::EndChild();
}

static void pageKeys() {
    static const char* const keys[][2] = {{".", "One frame forward. Hold it to keep going"},
                                          {",", "One frame back"},
                                          {"/", "Load the section again and replay up to this frame"},
                                          {"P", "Play what is recorded, or stop"},
                                          {"R", "Record live from the controller, or stop"},
                                          {"T", "Look ahead: shows where the next frames lead"},
                                          {"M", "Savestate on this frame, or take it away"},
                                          {"L", "Line from Mario where he faces, or take it away: shows how far he is off it"},
                                          {"1  2", "With two players: set player 1 or player 2"},
                                          {"F", "Free camera while paused. Hold the right mouse button to look around"},
                                          {"W A S D  Q E", "Move it, down and up. Shift: faster, wheel: speed"},
                                          {"[  ]", "To the savestate before, or after"},
                                          {"Ctrl Z  Y", "Undo, redo"},
                                          {"Ctrl C  V", "Copy the selected frames, paste them here"}, {"Ctrl Shift V", "Paste and push the rest back"},
                                          {"Insert  Del", "Put an empty frame in, or take frames out"},
                                          {"Timeline", "Green line: how far back , still goes. Flags: savestates, gray ones need a replay"},
                                          {"Click", "Press a button, now or in the timeline"},
                                          {"Frame number", "Click goes there, right click: savestate"}, {"", "Shift and drag selects frames"},
                                          {"Drag a stick", "Shift: steps of 15 degrees. Right click: let go"},
                                          {"Numbers", "Under a stick: click and type the angle or magnitude. Tab: the other one"}, {"", "With frames selected it goes into all of them"},
                                          {"Wheel", "On a stick 1 degree, with Shift 0.1"}, {"", "On the timeline: look around"}};
    for (auto& k : keys) {
        ImGui::TextColored(ImColor(cAmber), "%s", k[0]);
        ImGui::SameLine(130);
        ImGui::TextUnformatted(k[1]);
    }
}

void openMenu(s32 page) {  // tests
    sMenu = page >= 0;
    sPage = page < 0 ? 0 : page;
    lookSaved();
    if (isOn())
        versionsLook();
    STAS::instance()->updateDir();
}

static void drawMenu(ImVec2 screen) {
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 14);
    ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 8);
    ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, 10);
    ImGui::PushStyleVar(ImGuiStyleVar_GrabRounding, 8);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {18, 18});
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, {12, 6});
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, {10, 7});
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 1);
    ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 1);
    static const struct {
        ImGuiCol where;
        ImU32 color;
    } look[] = {{ImGuiCol_WindowBg, IM_COL32(16, 18, 24, 248)}, {ImGuiCol_ChildBg, IM_COL32(0, 0, 0, 0)}, {ImGuiCol_PopupBg, IM_COL32(22, 25, 33, 255)}, {ImGuiCol_Border, IM_COL32(74, 80, 100, 255)}, {ImGuiCol_Text, cText},
                {ImGuiCol_Button, cInk2}, {ImGuiCol_ButtonHovered, IM_COL32(48, 54, 70, 255)}, {ImGuiCol_ButtonActive, IM_COL32(68, 76, 98, 255)}, {ImGuiCol_FrameBg, IM_COL32(34, 38, 50, 255)}, {ImGuiCol_FrameBgHovered, IM_COL32(48, 54, 70, 255)},
                {ImGuiCol_FrameBgActive, IM_COL32(58, 64, 82, 255)}, {ImGuiCol_CheckMark, cAmber}, {ImGuiCol_SliderGrab, cAmber}, {ImGuiCol_SliderGrabActive, IM_COL32(255, 205, 120, 255)}, {ImGuiCol_Header, IM_COL32(255, 178, 62, 60)},
                {ImGuiCol_HeaderHovered, IM_COL32(255, 178, 62, 40)}, {ImGuiCol_HeaderActive, IM_COL32(255, 178, 62, 90)}, {ImGuiCol_ScrollbarBg, IM_COL32(0, 0, 0, 0)}, {ImGuiCol_ScrollbarGrab, cOff}};
    for (auto& l : look)
        ImGui::PushStyleColor(l.where, l.color);
    const ImVec2 size{860, 590};
    ImGui::SetNextWindowPos({(screen.x - size.x) / 2, (screen.y - size.y) / 2}, ImGuiCond_Always);
    ImGui::SetNextWindowSize(size, ImGuiCond_Always);
    if (ImGui::Begin("##studio menu", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoDocking)) {
        static const struct {
            const char* name;
            void (*page)();
        } pages[] = {{"Section", pageSection}, {"Open", pageOpen}, {"Moves", pageMoves}, {"Quickturn roll", pageRoll}, {"Best try", pageFind}, {"Versions", pageVersions}, {"Numbers", pageNumbers}, {"View", pageView}, {"Keys", pageKeys}};
        ImGui::BeginGroup();
        for (s32 i = 0; i < 9; i++)
            if (ImGui::Selectable(pages[i].name, sPage == i, 0, {140, 30})) {
                sPage = i;
                if (i == 1)
                    openMenu(1);
            }
        ImGui::EndGroup();
        ImGui::SameLine(0, 24);
        ImGui::BeginChild("page", {0, 0}, ImGuiChildFlags_None);
        pages[sPage].page();
        ImGui::EndChild();
    }
    ImGui::End();
    ImGui::PopStyleColor(sizeof(look) / sizeof(look[0]));
    ImGui::PopStyleVar(9);
}

void draw() {
    const bool typed = typing();
    typeKeys();
    if (typed)
        ;
    else if (keyTap(nn::hid::KeyboardKey::Tab) || (sMenu && keyTap(nn::hid::KeyboardKey::Escape)))
        openMenu(sMenu ? -1 : sPage);
    const ImVec2 screen = ImGui::GetIO().DisplaySize;
    {
        const ImVec2 m = ImGui::GetIO().MousePos;
        const f32 low = screen.y - (sShowLine ? cLineH + 10 : 0);
        camKeys(m.y < 40 || m.y > low || (sShowPad && m.x < 330 && m.y > low - 272));
    }
    ImGui::SetMouseCursor(isOn() || sMenu ? ImGuiMouseCursor_Arrow : ImGuiMouseCursor_None);
    if (isOn()) {
        if (!aheadBusy() || finder.running)
            drawOverlays();
        drawBar(screen.x);
        const f32 lineH = cLineH, bottom = screen.y - 10 - (sShowLine ? lineH + 10 : 0);
        if (sShowLine)
            drawTimeline({10, screen.y - 10 - lineH}, {screen.x - 10, screen.y - 10});
        if (sShowPad && !sMenu)
            drawPad({10, bottom - 262});
        if (sShowInfo && !sMenu)
            drawInfo({screen.x - 310, fmaxf(bottom - infoHeight(), 44)});
    } else if (g.waiting) {
        char s[160];
        snprintf(s, sizeof(s), "%s: bring the game to where it begins, then press /", g.name);
        dl()->AddRectFilled({10, 10}, {34 + textSize(s, 15).x, g.noteTime > 0 ? 62.f : 40.f}, cInk, 8);
        text(22, 17, 15, cAmber, s);
        if (g.noteTime > 0)
            text(22, 39, 14, cText, g.note);
    } else if (hint()) {
        dl()->AddRectFilled({10, 10}, {250, 40}, cInk, 8);
        text(22, 17, 15, cText, "Tab opens the TAS menu");
    }
    if (sMenu)
        drawMenu(screen);
}

}  // namespace studio
