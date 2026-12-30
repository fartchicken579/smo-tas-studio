#include "studio/Tools.h"

#include "al/Library/Camera/CameraUtil.h"
#include "al/Library/Collision/CollisionDirector.h"
#include "al/Library/Collision/CollisionParts.h"
#include "al/Library/Collision/CollisionPartsKeeperOctree.h"
#include "al/Library/Collision/KCollisionServer.h"
#include "al/Library/LiveActor/ActorMovementFunction.h"
#include "al/Library/LiveActor/ActorPoseUtil.h"
#include "al/Library/LiveActor/LiveActorFlag.h"
#include "al/Library/LiveActor/LiveActorKit.h"
#include "al/Library/Scene/Scene.h"

#include "game/Player/HackCap.h"

#include <cmath>
#include <cstdio>

#include "devgui/DevGuiManager.h"
#include "devgui/windows/WindowHitboxes.h"
#include "helpers/GetHelper.h"
#include "imgui.h"

// Drawn over the picture with the game's own camera.
namespace studio {

bool showTriangles = false, showFeet = false, showArrows = false, showBody = false, showPath = true, showOldPath = true, showCollision = false, showWallInfo = false;
f32 triangleRange = 700;

static sead::Matrix44f sVp;
static ImVec2 sScreen;

static sead::Vector4f clip(const sead::Vector3f& p) {
    sead::Vector4f o;
    for (s32 i = 0; i < 4; i++)
        (&o.x)[i] = sVp.m[i][0] * p.x + sVp.m[i][1] * p.y + sVp.m[i][2] * p.z + sVp.m[i][3];
    return o;
}
static ImVec2 screenOf(const sead::Vector4f& c) {
    return {(c.x / c.w * .5f + .5f) * sScreen.x, (.5f - c.y / c.w * .5f) * sScreen.y};
}
static bool project(const sead::Vector3f& p, ImVec2* out) {
    const sead::Vector4f c = clip(p);
    if (c.w < 20)
        return false;
    *out = screenOf(c);
    return true;
}
static ImDrawList* dl() {
    return ImGui::GetBackgroundDrawList();
}
static void line(const sead::Vector3f& a, const sead::Vector3f& b, ImU32 color, f32 width) {
    sead::Vector4f p = clip(a), q = clip(b);
    const f32 near = 20;
    if (p.w < near && q.w < near)
        return;
    if (p.w < near || q.w < near) {  // cut at the camera
        const f32 k = (near - p.w) / (q.w - p.w);
        sead::Vector4f m;
        for (s32 i = 0; i < 4; i++)
            (&m.x)[i] = (&p.x)[i] + ((&q.x)[i] - (&p.x)[i]) * k;
        (p.w < near ? p : q) = m;
    }
    dl()->AddLine(screenOf(p), screenOf(q), color, width);
}
static void label(const sead::Vector3f& p, ImU32 color, const char* s) {
    ImVec2 o;
    if (project(p, &o)) {
        const ImVec2 z = ImGui::GetFont()->CalcTextSizeA(15, 1e9f, 0, s);
        dl()->AddRectFilled({o.x + 4, o.y - 11}, {o.x + 12 + z.x, o.y - 7 + z.y}, IM_COL32(16, 18, 24, 190), 4);
        dl()->AddText(ImGui::GetFont(), 15, {o.x + 8, o.y - 9}, color, s);
    }
}
static void arrow(const sead::Vector3f& a, const sead::Vector3f& d, ImU32 color, f32 width) {
    line(a, a + d, color, width);
    const f32 l = d.length();
    if (l < 1)
        return;
    sead::Vector3f side = {-d.z, 0, d.x};
    const f32 k = side.length();
    side = k > 1e-3f ? side * (1 / k) : sead::Vector3f(1, 0, 0);
    const f32 h = fminf(l * .25f, 25);
    line(a + d, a + d * (1 - h / l) + side * (h * .5f), color, width);
    line(a + d, a + d * (1 - h / l) - side * (h * .5f), color, width);
}
static void ring(const sead::Vector3f& c, f32 r, ImU32 color, f32 width) {  // facing the camera, as a ball looks
    ImVec2 o;
    const sead::Vector4f q = clip(c);
    if (q.w < 20)
        return;
    o = screenOf(q);
    f32 up = 0;  // how large one unit is there: length of the projection's second row
    up = sqrtf(sVp.m[1][0] * sVp.m[1][0] + sVp.m[1][1] * sVp.m[1][1] + sVp.m[1][2] * sVp.m[1][2]);
    dl()->AddCircle(o, r * up / q.w * .5f * sScreen.y, color, 32, width);
}

// ---- collision around him, looked up again when the frame changes
struct Face {
    sead::Vector3f p[3], n;
    f32 dist;  // his middle in front of the face
    f32 near;  // straight way to the triangle's middle, for the order
};
static constexpr s32 cFaces = 1500;
static Face sFaces[cFaces];
static s32 sFaceNum = 0;

static void facesOf(const al::CollisionParts* parts, const sead::Vector3f& at) {
    const auto* server = parts->getKCollisionServer();
    if (!server)
        return;
    const sead::Matrix34f& m = parts->getBaseMtx();
    const sead::Matrix34f& inv = parts->getBaseInvMtx();
    sead::Vector3f o;
    o.setMul(inv, at);
    const f32 scale = sqrtf(m.m[0][0] * m.m[0][0] + m.m[1][0] * m.m[1][0] + m.m[2][0] * m.m[2][0]), range = triangleRange / (scale > .01f ? scale : 1);
    for (u32 k = 0; k < server->getNumInnerKcl(); k++) {
        const al::KCPrismHeader* h = &server->getInnerKcl(k);
        const s32 num = server->getTriangleNum(h);
        for (s32 i = 0; i < num; i++) {
            const al::KCPrismData& d = server->getPrismData(i, h);
            const sead::Vector3f& a = server->getVertexData(d.posIndex, h);
            const sead::Vector3f& n = server->getFaceNormal(&d, h);
            const f32 off = (o - a).dot(n);
            if (off > range || off < -range)
                continue;
            const sead::Vector3f &e1 = server->getEdgeNormal1(&d, h), &e2 = server->getEdgeNormal2(&d, h), &e3 = server->getEdgeNormal3(&d, h);
            sead::Vector3f c1, c2;
            c1.setCross(e1, n);
            c2.setCross(e2, n);
            const sead::Vector3f b = a + c2 * (d.length / c2.dot(e3)), c = a + c1 * (d.length / c1.dot(e3));
            // the nearest point: inside the edges, or on one of them
            const sead::Vector3f q = o - n * off;
            f32 best = 1e9f;
            const sead::Vector3f* v[3] = {&a, &b, &c};
            bool in = true;
            sead::Vector3f fn;
            fn.setCross(b - a, c - a);
            for (s32 s = 0; s < 3; s++) {
                const sead::Vector3f &u = *v[s], e = *v[(s + 1) % 3] - u;
                sead::Vector3f cr;
                cr.setCross(e, q - u);
                in &= cr.dot(fn) >= 0;
                f32 t = (o - u).dot(e) / fmaxf(e.dot(e), 1e-6f);
                t = fminf(fmaxf(t, 0), 1);
                best = fminf(best, (o - u - e * t).length());
            }
            if (in)
                best = fabsf(off);
            if (best > range)
                continue;
            Face f;
            f.p[0].setMul(m, a);
            f.p[1].setMul(m, b);
            f.p[2].setMul(m, c);
            f.n.setCross(f.p[1] - f.p[0], f.p[2] - f.p[0]);
            const f32 l = f.n.length();
            if (l < 1e-4f)
                continue;
            f.n *= 1 / l;
            const sead::Vector3f wn = {m.m[0][0] * n.x + m.m[0][1] * n.y + m.m[0][2] * n.z, m.m[1][0] * n.x + m.m[1][1] * n.y + m.m[1][2] * n.z, m.m[2][0] * n.x + m.m[2][1] * n.y + m.m[2][2] * n.z};
            if (wn.dot(f.n) < 0)
                f.n *= -1;
            f.dist = (at - f.p[0]).dot(f.n);
            f.near = best * scale;
            s32 to = sFaceNum;
            if (sFaceNum == cFaces) {  // full: in place of the farthest
                to = 0;
                for (s32 s = 1; s < cFaces; s++)
                    if (sFaces[s].near > sFaces[to].near)
                        to = s;
                if (sFaces[to].near <= f.near)
                    continue;
            } else
                sFaceNum++;
            sFaces[to] = f;
        }
    }
}

static void walk(const al::CollisionPartsKeeperOctree::OctNode* node, const sead::Vector3f& at) {
    for (const auto parts : node->collisionParts) {
        if (parts->mSpecialPurpose != nullptr)
            continue;
        if ((parts->mBaseMtx.getTranslation() - at).length() > parts->mBoundingSphereRange + triangleRange)
            continue;
        facesOf(parts, at);
    }
    for (s32 i = 0; i < 8; i++)
        if (node->octants[i])
            walk(node->octants[i], at);
}

static void lookFaces(const sead::Vector3f& at) {
    static s32 frame = -9;
    static f32 range = 0;
    static sead::Vector3f where = {0, 0, 0};
    if (frame == g.cur && range == triangleRange && (where - at).length() < .01f)
        return;
    frame = g.cur, range = triangleRange, where = at;
    sFaceNum = 0;
    al::Scene* scene = tryGetScene();
    if (!scene || !scene->mLiveActorKit || !scene->mLiveActorKit->getCollisionDirector() || !scene->mLiveActorKit->getCollisionDirector()->mRootOctree)
        return;
    walk(&scene->mLiveActorKit->getCollisionDirector()->mRootOctree->mRoot, at);
}

static ImU32 speedColor(f32 v, u32 alpha) {  // blue slow, green 20, amber 30, red 38 and more
    static const f32 at[] = {0, 14, 24, 30, 38};
    static const u8 c[][3] = {{90, 120, 255}, {70, 200, 255}, {90, 235, 130}, {255, 200, 60}, {255, 80, 70}};
    s32 i = 0;
    while (i < 3 && v > at[i + 1])
        i++;
    const f32 k = fminf(fmaxf((v - at[i]) / (at[i + 1] - at[i]), 0), 1);
    return IM_COL32((u8)(c[i][0] + (c[i + 1][0] - c[i][0]) * k), (u8)(c[i][1] + (c[i + 1][1] - c[i][1]) * k), (u8)(c[i][2] + (c[i + 1][2] - c[i][2]) * k), alpha);
}

static void path(const Track* t, s32 num, s32 firstFrame, bool future) {
    const sead::Vector3f lift = {0, 8, 0};
    for (s32 i = 1; i < num; i++) {
        const Track &a = t[i - 1], &b = t[i];
        if (a.cut || b.cut || (b.pos - a.pos).length() > 400)
            continue;
        line(a.pos + lift, b.pos + lift, speedColor(hypotf(b.pos.x - a.pos.x, b.pos.z - a.pos.z), future ? 255 : 150), future ? 3.5f : 2);
        if (a.capOut && b.capOut && future && (b.cap - a.cap).length() < 400)
            line(a.cap, b.cap, IM_COL32(255, 110, 200, 150), 1.5f);
        const s32 f = firstFrame + i;
        if (b.change && future) {  // another move begins
            ImVec2 o;
            if (project(b.pos + lift, &o))
                dl()->AddCircleFilled(o, 5, IM_COL32(255, 255, 255, 230));
        }
        if (f % 10 == 0) {
            ImVec2 o;
            if (project(b.pos + lift, &o))
                dl()->AddCircleFilled(o, 2.5f, IM_COL32(255, 255, 255, 200));
            if (f % 20 == 0 && future) {
                char s[16];
                snprintf(s, sizeof(s), "%d", f);
                label(b.pos + lift, IM_COL32(236, 232, 222, 255), s);
            }
        }
    }
}

void setCollisionView(bool on) {
    showCollision = on;
    if (auto* w = DevGuiManager::instance()->getWindow<WindowHitboxes>(windowNameHitboxes))
        w->set(on);
}

void drawOverlays() {
    al::Scene* scene = tryGetScene();
    PlayerActorHakoniwa* p = tryGetStageScene() ? tryGetPlayerActorHakoniwa() : nullptr;
    if (!scene || !p || !scene->mIsAlive)
        return;
    sScreen = ImGui::GetIO().DisplaySize;
    const sead::Matrix34f& v = drawnView;
    const sead::Matrix44f& pr = drawnProj;
    for (s32 i = 0; i < 4; i++)
        for (s32 k = 0; k < 4; k++)
            sVp.m[i][k] = pr.m[i][0] * v.m[0][k] + pr.m[i][1] * v.m[1][k] + pr.m[i][2] * v.m[2][k] + (k == 3 ? pr.m[i][3] : 0);

    const sead::Vector3f at = al::getTrans(p), vel = al::getVelocity(p);
    const sead::Quatf& q = al::getQuat(p);
    const sead::Vector3f front = {2 * (q.x * q.z + q.w * q.y), 2 * (q.y * q.z - q.w * q.x), 1 - 2 * (q.x * q.x + q.y * q.y)};
    const sead::Vector3f up = {2 * (q.x * q.y - q.w * q.z), 1 - 2 * (q.x * q.x + q.z * q.z), 2 * (q.y * q.z + q.w * q.x)};
    const sead::Vector3f middle = at + up * 65;

    if (showTriangles || showWallInfo)
        lookFaces(middle);
    if (showTriangles) {
        for (s32 i = 0; i < sFaceNum; i++) {
            const Face& f = sFaces[i];
            const f32 k = 1 - fminf(f.near / triangleRange, 1);
            const bool behind = f.dist < 0;
            const u32 al = (u32)(60 + 195 * k);
            // floor green, slope amber (he slides from about 45 degrees), wall blue, ceiling violet; from behind (no hit) gray
            const ImU32 c = behind ? IM_COL32(150, 150, 160, al / 2) : f.n.y > .7f ? IM_COL32(90, 230, 130, al) : f.n.y > .35f ? IM_COL32(255, 190, 60, al) : f.n.y > -.35f ? IM_COL32(90, 160, 255, al) : IM_COL32(200, 110, 255, al);
            ImVec2 s[3];
            if (!behind && project(f.p[0], &s[0]) && project(f.p[1], &s[1]) && project(f.p[2], &s[2]))
                dl()->AddTriangleFilled(s[0], s[1], s[2], (c & 0x00FFFFFF) | (ImU32)(al / 7) << 24);
            for (s32 e = 0; e < 3; e++)
                line(f.p[e], f.p[(e + 1) % 3], c, 1 + k);
        }
    }
    if (showWallInfo) {  // the nearest wall: how far, how deep his ball (55) is in it, and the 40 from which it lets him through
        const Face* w = nullptr;
        for (s32 i = 0; i < sFaceNum; i++)
            // a wall that ends under his feet, or that he stands behind, is none he can touch
            if (fmaxf(sFaces[i].p[0].y, fmaxf(sFaces[i].p[1].y, sFaces[i].p[2].y)) > at.y + 12 && sFaces[i].dist > -55 && fabsf(sFaces[i].n.y) < .5f && sFaces[i].near < 250 && (!w || sFaces[i].near < w->near))
                w = &sFaces[i];
        if (w) {
            const sead::Vector3f hit = middle - w->n * w->dist;
            const f32 deep = 55 - w->dist;
            line(middle, hit, IM_COL32(255, 255, 255, 220), 2);
            char s[80];
            const f32 along = fabsf(vel.x * w->n.x + vel.z * w->n.z), all = hypotf(vel.x, vel.z);
            snprintf(s, sizeof(s), deep > 0 ? "wall %.1f, %.1f deep of 40, %.1f\xC2\xB0" : "wall %.1f, %.1f\xC2\xB0", w->dist, deep > 0 ? deep : all > .1f ? asinf(fminf(along / all, 1)) * 57.29578f : 0,
                     all > .1f ? asinf(fminf(along / all, 1)) * 57.29578f : 0);
            label(hit, deep > 40 ? IM_COL32(255, 106, 92, 255) : IM_COL32(255, 178, 62, 255), s);
        }
    }
    if (showPath) {
        const s32 from = trackTo > 400 ? trackTo - 400 : 0;
        if (trackTo > 1)
            path(track + from, trackTo - from + 1, from, false);
        if (showOldPath && oldTo > g.cur && oldFrom <= g.cur)
            for (s32 f = g.cur + 1; f <= oldTo && f < g.cur + 400; f++)
                if (!oldTrack[f].cut && !oldTrack[f - 1].cut && (oldTrack[f].pos - oldTrack[f - 1].pos).length() < 400)
                    line(oldTrack[f - 1].pos + sead::Vector3f(0, 8, 0), oldTrack[f].pos + sead::Vector3f(0, 8, 0), IM_COL32(235, 235, 245, 110), 2);
        if (refTo >= 0) {  // the kept version: its way, and where it is on this frame
            for (s32 f = g.cur > 120 ? g.cur - 120 : 1; f <= refTo && f < g.cur + 300; f++)
                if (!refTrack[f].cut && !refTrack[f - 1].cut && (refTrack[f].pos - refTrack[f - 1].pos).length() < 400)
                    line(refTrack[f - 1].pos + sead::Vector3f(0, 5, 0), refTrack[f].pos + sead::Vector3f(0, 5, 0), IM_COL32(255, 255, 255, 90), 1.5f);
            if (g.cur >= 0 && g.cur <= refTo && !refTrack[g.cur].cut) {
                ring(refTrack[g.cur].pos + sead::Vector3f(0, 65, 0), 55, IM_COL32(255, 255, 255, 230), 2);
                ring(refTrack[g.cur].pos + sead::Vector3f(0, 105, 0), 55, IM_COL32(255, 255, 255, 230), 2);
            }
        }
        if (ahead.ok && ahead.from == g.cur) {
            path(ahead.at, ahead.num + 1, ahead.from, true);
            const Track& e = ahead.at[ahead.num];
            char s[96];
            snprintf(s, sizeof(s), "%d  %.1f  y %.0f", ahead.from + ahead.num, e.flat, e.pos.y);
            if (!e.cut) {
                ring(e.pos + sead::Vector3f(0, 55, 0), 55, IM_COL32(255, 255, 255, 200), 2);
                label(e.pos + sead::Vector3f(0, 130, 0), IM_COL32(255, 178, 62, 255), s);
            }
        }
    }
    if (showBody) {  // the balls the walls feel, and Cappy's
        ring(at + up * 65, 55, IM_COL32(74, 201, 186, 230), 2);
        ring(at + up * 105, 55, IM_COL32(74, 201, 186, 230), 2);
        if (p->mHackCap && !p->mHackCap->mFlags->isModelHidden)
            ring(al::getTrans(p->mHackCap), 45, IM_COL32(255, 110, 200, 230), 2);
    }
    if (axis.on) {  // the line, at his height, and the way straight back to it
        const f32 a = axis.way * 0.01745329f;
        const sead::Vector3f d = {cosf(a), 0, -sinf(a)};
        f32 along, right;
        axisOf(at - axis.pos, &along, &right);
        const sead::Vector3f start = {axis.pos.x, at.y + 5, axis.pos.z}, foot = start + d * along;
        const f32 from = fminf(along, 0) - 500, to = fmaxf(along, 0) + 3000;
        for (f32 k = from; k < to; k += 250)
            line(start + d * k, start + d * (k + 250), IM_COL32(255, 178, 62, 210), 2);
        if (fabsf(right) > 1)
            line(at + sead::Vector3f{0, 5, 0}, foot, IM_COL32(255, 106, 92, 230), 2);
        ring(start, 20, IM_COL32(255, 178, 62, 230), 2);
    }
    if (MoonTouch t; moonLook(&t)) {  // the moon's ball, his balls, and the area his feet have to be in (seen from his side)
        const ImU32 c = t.gap > 0 ? IM_COL32(255, 178, 62, 230) : t.wait > 0 || !t.awake ? IM_COL32(255, 106, 92, 230) : IM_COL32(74, 201, 186, 255);
        ring(t.moon, t.radius, c, 2);
        for (s32 i = 0; i < t.num; i++)
            ring(at + t.ball[i], t.ballRadius[i], c, 2);
        const f32 dx = at.x - t.moon.x, dz = at.z - t.moon.z, side = hypotf(dx, dz);
        const sead::Vector3f d = side > 1 ? sead::Vector3f(dx / side, 0, dz / side) : sead::Vector3f(1, 0, 0);
        for (s32 turn = 0; turn < 2; turn++) {  // cut along his way to it, and across
            const f32 ux = turn ? -d.z : d.x, uz = turn ? d.x : d.z;
            sead::Vector3f was[2];
            bool had = false;
            for (f32 k = -160; k <= 160; k += 5) {
                f32 y[2];
                const bool in = moonHeights(t, ux * k, uz * k, &y[0], &y[1]);
                for (s32 i = 0; in && i < 2; i++) {
                    const sead::Vector3f p1 = {t.moon.x + ux * k, y[i], t.moon.z + uz * k};
                    if (had)
                        line(was[i], p1, turn ? (c & 0x00FFFFFF) | 0x80000000 : c, turn ? 1.5f : 2.5f);
                    was[i] = p1;
                }
                had = in;
            }
        }
        ring(at, 6, c, 3);
    }
    for (s32 i = 0; i < watchedNum; i++)
        if (ActorInfo a; watchLook(i, &a)) {
            const ImU32 c = a.there ? IM_COL32(255, 178, 62, 230) : IM_COL32(139, 143, 158, 200);
            line(middle, a.pos, (c & 0x00FFFFFF) | 0x60000000, 1.5f);
            ring(a.pos, 50, c, 2);
            label(a.pos, c, a.name);
        }
    if (showFeet) {  // the three arrows he stands with: 30 out, one ahead, 120 degrees apart
        sead::Vector3f t[3];
        const f32 a0 = atan2f(front.x, front.z);
        for (s32 i = 0; i < 3; i++)
            t[i] = at + sead::Vector3f(sinf(a0 + i * 2.0943951f) * 30, 2, cosf(a0 + i * 2.0943951f) * 30);
        for (s32 i = 0; i < 3; i++) {
            line(t[i], t[(i + 1) % 3], IM_COL32(255, 230, 90, 255), 2.5f);
            line(t[i], t[i] - sead::Vector3f(0, 60, 0), IM_COL32(255, 230, 90, 130), 1.5f);
        }
    }
    if (showArrows) {
        const sead::Vector3f o = at + sead::Vector3f(0, 65, 0);
        arrow(o, {vel.x * 8, vel.y * 8, vel.z * 8}, IM_COL32(255, 106, 92, 255), 3);
        arrow(o, front * 160, IM_COL32(74, 201, 186, 255), 3);
        char s[48];
        const f32 way = atan2f(vel.x, vel.z) * 57.29578f, face = atan2f(front.x, front.z) * 57.29578f;
        f32 between = face - way;
        while (between > 180)
            between -= 360;
        while (between < -180)
            between += 360;
        if (hypotf(vel.x, vel.z) > .5f) {
            snprintf(s, sizeof(s), "%.1f\xC2\xB0 between", between);
            label(o + front * 160, IM_COL32(236, 232, 222, 255), s);
        }
    }
}

}  // namespace studio
