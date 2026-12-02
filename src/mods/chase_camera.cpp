// Chase camera (D3_MOD_CHASE_CAMERA): a third-person view from behind and above the hero,
// between the game's top-down view and a first-person one. F4 switches between it and the
// game's own camera; D3_CHASE_CAMERA=1 starts with it on.
//
// ConsoleViewController::UpdateComponentStack (X/Client/Camera/ConsoleViewController.cpp)
// works out each frame where the camera looks from and at, then makes the view from them.
// DecompSources.cmake has D3ModChaseCamera called once that view is made: it replaces the
// view only, so the game's own follow logic (and the camera it starts from next frame) is
// left as it was, and switching back is instant.
//
// The camera swings round behind the way the hero faces, a little at a time and only while
// the hero moves, so walking forward settles it behind and a quick turn does not whip it
// round. Walking towards the camera does not turn it at all. The left stick needs no change:
// the game turns it into a direction through the screen (CPlayerInput.cpp's
// sUpdateCachedStickInfo), so up on the stick is away from the camera whichever way it faces.
#include "X/Client/CPlayer.h"
#include "X/Client/Camera/CameraLocation.h"
#include "X/Common/ActorCommonData.h"
#include "X/Sigma/Math/Transform.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

// MinGW's and glibc's math.h define M_PI only outside strict C++ (this project's -std=c++17).
#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

extern "C" int d3_hotkeys_take_mask(int mask);  // src/host/window.h
Angle ACDGetYaw(ACDID idACD);                   // X/Common/ActorCommonData.cpp

namespace {

const int kHotkeyChaseCamera = 1 << 8;  // F4, src/host/window.h's D3_HOTKEY_CHASE_CAMERA

const float kBehind = 30.0f;      // how far behind the hero, along the ground
const float kAbove = 16.0f;       // how far above the hero's feet
const float kLookHeight = 5.0f;   // the point looked at: above the feet (about chest height)
const float kLookAhead = 8.0f;    // and this far in front, so more of the way ahead shows
const float kTurnRate = 2.2f;     // how quickly the camera swings behind (per second, of the angle left)
const float kMaxTurn = 2.5f;      // radians a second at most
const float kNoTurnBeyond = 2.3f; // a hero facing more than this far from the camera's way is coming towards it

bool sgbOn;
bool sgbStarted;
float sgflYaw;          // the way the camera looks, along the ground
Vector3D sgwpLast;
double sgflLastTime;

double sNow()
{
    timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec + t.tv_nsec * 1e-9;
}

float sWrap(float fl)
{
    while (fl > (float)M_PI)
    {
        fl -= 2.0f * (float)M_PI;
    }
    while (fl < -(float)M_PI)
    {
        fl += 2.0f * (float)M_PI;
    }
    return fl;
}

}  // namespace

void D3ModChaseCamera(CameraState & csThis)
{
    if (!sgbStarted)
    {
        sgbStarted = true;
        const char * sz = getenv("D3_CHASE_CAMERA");
        sgbOn = sz && atoi(sz) != 0;
    }
    const bool bPressed = d3_hotkeys_take_mask(kHotkeyChaseCamera) != 0;
    if (!d3_mod_on("chase_camera"))
    {
        sgbOn = false;  // the Mods menu turned the mod off
        return;
    }
    if (bPressed)
    {
        sgbOn = !sgbOn;
        sgflLastTime = 0.0;  // start again behind the hero
        fprintf(stderr, "chase camera %s\n", sgbOn ? "on" : "off");
    }
    const ACDID idHero = LocalPlayerACDGet();
    ActorCommonData * ptHero = sgbOn ? ACDTryToGet(idHero) : NULL;
    if (!ptHero)
    {
        return;
    }
    const Vector3D wpHero = ptHero->GetPlace().wp;
    const float flFacing = ACDGetYaw(idHero);

    const double flNow = sNow();
    float flDt = sgflLastTime > 0.0 ? (float)(flNow - sgflLastTime) : -1.0f;
    sgflLastTime = flNow;
    if (flDt < 0.0f || flDt > 0.5f)
    {
        sgflYaw = flFacing;   // first frame, or after a pause or a teleport: straight behind
        sgwpLast = wpHero;
        flDt = 0.0f;
    }
    const float flMoved = hypotf(wpHero.x - sgwpLast.x, wpHero.y - sgwpLast.y);
    sgwpLast = wpHero;
    if (flMoved > 20.0f)
    {
        sgflYaw = flFacing;   // a teleport or a waypoint
    }
    else if (flMoved > 0.01f && flDt > 0.0f)
    {
        const float flLeft = sWrap(flFacing - sgflYaw);
        if (fabsf(flLeft) < kNoTurnBeyond)
        {
            float flStep = flLeft * kTurnRate * flDt;
            const float flMax = kMaxTurn * flDt;
            flStep = flStep > flMax ? flMax : flStep < -flMax ? -flMax : flStep;
            sgflYaw = sWrap(sgflYaw + flStep);
        }
    }

    const float flX = cosf(sgflYaw), flY = sinf(sgflYaw);
    const Vector3D wvFrom(wpHero.x - flX * kBehind, wpHero.y - flY * kBehind, wpHero.z + kAbove);
    const Vector3D wvAt(wpHero.x + flX * kLookAhead, wpHero.y + flY * kLookAhead, wpHero.z + kLookHeight);
    csThis.transform.Set(wvFrom, wvAt, cgwvZAxis);
}
