#pragma once

#include <CatScriptCore/ScriptInclude.h>

#include "XR.h" // IWYU pragma: keep

using namespace CatEngine;

// Uses world-space UI with your hands. Put it on the XR Rig. The scene needs an Event System, and
// the UI a World Space canvas.
//   - Touch: a fingertip (or a controller's tip) on a panel presses it; keep touching and move to
//     drag (sliders, scrollbars, a web page); lift to let go.
//   - Point: a laser from a controller (or a tracked hand); the trigger (or a pinch) clicks,
//     drags, opens dropdowns: anything the mouse does.
// A touching hand wins over pointing. UI made touch-only (XR::SetTouchOnly) takes only touch:
// lasers stop short of it.
class XRUIPointer : public Object {
public:
  void OnUpdate(float ts);

public:
  int Hand = 2;              // 0 left, 1 right, 2 whichever last pulled its trigger
  float MaxDistance = 10.0f; // metres
  float IdleLength = 0.4f;   // the laser's length when it isn't on any UI
  bool ShowLaser = true;
  bool Haptics = true;       // a tick when it moves onto something, a bump on a click
  bool Touch = true;         // fingertips press what they touch
  float TouchHover = 0.05f;  // a fingertip this close (metres) points at what's in front of it
  float TouchPress = 0.006f; // and presses from this close (or past the surface)
  float TouchRelease = 0.016f; // and lets go once this far back out

private:
  int m_Active = 1;
  uint64_t m_LastHit = 0;
  int m_Touching = -1;    // the hand whose fingertip has the pointer
  bool m_TouchDown = false;

  bool UpdateTouch();
};
