#include "studio/Tools.h"

#include <cmath>
#include <cstdio>
#include <cstring>

#include "nn/fs.h"

#include "helpers/fsHelper.h"

// Versions of a section: a kept one is a whole project file (<name>~v1.tas) and the way he went in it (<name>~v1.way). Comparing: where was the other one when he was here?
namespace studio {

Version versions[64];
s32 versionNum = 0;
Track refTrack[cMaxRows + 1];
s32 refTo = -1;
char refName[72] = "";

static const char cDir[] = "sd:/smo/tas/studio";

static bool rowsOf(const char* name, s32* count) {  // the head of a project: magic, then the number of rows
    char path[160];
    snprintf(path, sizeof(path), "%s/%s.tas", cDir, name);
    nn::fs::FileHandle f;
    if (nn::fs::OpenFile(&f, path, nn::fs::OpenMode_Read).IsFailure())
        return false;
    struct {
        char magic[8];
        s32 count;
    } h;
    const bool ok = nn::fs::ReadFile(f, 0, &h, sizeof(h)).IsSuccess() && !memcmp(h.magic, "TASSTUD1", 8);
    nn::fs::CloseFile(f);
    *count = h.count;
    return ok;
}

// "goomba~v3" -> "goomba", so versions of a version stay together
static void stem(char* out, s32 size) {
    snprintf(out, size, "%s", g.name);
    if (char* v = strrchr(out, '~'); v && v[1] == 'v' && v[2] >= '0' && v[2] <= '9')
        *v = 0;
}

void versionsLook() {
    char base[64];
    stem(base, sizeof(base));
    versionNum = 0;
    for (s32 i = 1; i < 100 && versionNum < 64; i++) {
        Version& v = versions[versionNum];
        snprintf(v.name, sizeof(v.name), "%s~v%d", base, i);
        char path[160];
        snprintf(path, sizeof(path), "%s/%s.tas", cDir, v.name);
        if (FsHelper::isFileExist(path) && rowsOf(v.name, &v.rows))
            versionNum++;
    }
}

static bool put(const char* path, const void* data, s64 size) {
    if (FsHelper::isFileExist(path))
        nn::fs::DeleteFile(path);
    nn::fs::FileHandle f;
    if (nn::fs::CreateFile(path, size).IsFailure() || nn::fs::OpenFile(&f, path, nn::fs::OpenMode_Write).IsFailure())
        return false;
    const bool ok = nn::fs::WriteFile(f, 0, data, size, nn::fs::WriteOption::CreateOption(nn::fs::WriteOptionFlag_Flush)).IsSuccess();
    nn::fs::CloseFile(f);
    return ok;
}

void versionKeep() {
    if (!isOn())
        return;
    char base[64], mine[64], path[160];
    stem(base, sizeof(base));
    snprintf(mine, sizeof(mine), "%s", g.name);
    s32 n = 1;
    for (; n < 100; n++) {
        snprintf(path, sizeof(path), "%s/%s~v%d.tas", cDir, base, n);
        if (!FsHelper::isFileExist(path))
            break;
    }
    if (n == 100) {
        say("99 versions are kept already");
        return;
    }
    snprintf(g.name, sizeof(g.name), "%.50s~v%d", base, n);
    saveProject();
    snprintf(path, sizeof(path), "%s/%s.way", cDir, g.name);
    if (trackTo >= 0)
        put(path, track, sizeof(Track) * (trackTo + 1));
    say("Kept as %s, its way up to frame %d", g.name, trackTo);
    snprintf(g.name, sizeof(g.name), "%s", mine);
    versionsLook();
}

void versionCompare(s32 i) {
    refTo = -1;
    refName[0] = 0;
    if (i < 0 || i >= versionNum)
        return;
    char path[160];
    snprintf(path, sizeof(path), "%s/%s.way", cDir, versions[i].name);
    nn::fs::FileHandle f;
    if (nn::fs::OpenFile(&f, path, nn::fs::OpenMode_Read).IsFailure()) {
        say("No way was kept with %s", versions[i].name);
        return;
    }
    s64 size = 0;
    nn::fs::GetFileSize(&size, f);
    if (size > (s64)sizeof(refTrack))
        size = sizeof(refTrack);
    if (size >= (s64)sizeof(Track) && nn::fs::ReadFile(f, 0, refTrack, size).IsSuccess()) {
        refTo = size / sizeof(Track) - 1;
        snprintf(refName, sizeof(refName), "%s", versions[i].name);
        say("Compared with %s now", refName);
    }
    nn::fs::CloseFile(f);
}

void versionTake(s32 i) {
    if (i < 0 || i >= versionNum || !isOn())
        return;
    char path[160];
    snprintf(path, sizeof(path), "%s/%s.tas", cDir, versions[i].name);
    remember();
    if (!projectRows(path)) {
        say("Could not read %s", versions[i].name);
        return;
    }
    say("The inputs of %s are in, Ctrl Z takes them out again", versions[i].name);
}

bool versionGain(s32 frame, f32* frames, f32* away) {
    if (refTo < 1 || frame < 1 || frame > trackTo || track[frame].cut)
        return false;
    const sead::Vector3f p = track[frame].pos;
    f32 best = 1e9f, at = 0;
    s32 from = frame - 400, to = frame + 400;
    if (from < 0)
        from = 0;
    if (to > refTo - 1)
        to = refTo - 1;
    for (s32 i = from; i <= to; i++) {
        if (refTrack[i].cut || refTrack[i + 1].cut)
            continue;
        const sead::Vector3f a = refTrack[i].pos, d = refTrack[i + 1].pos - a;
        const f32 l = d.dot(d);
        if (l > 400.f * 400.f)
            continue;
        f32 k = l > 1e-4f ? (p - a).dot(d) / l : 0;
        k = fminf(fmaxf(k, 0), 1);
        const f32 e = (p - a - d * k).length() + fabsf(i + k - frame) * .02f;  // of equal places (standing still) the nearer in time
        if (e < best)
            best = e, at = i + k;
    }
    if (best > 1e8f)
        return false;
    *frames = at - frame;
    *away = best;
    return true;
}

}  // namespace studio
