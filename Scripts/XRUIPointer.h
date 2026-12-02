#pragma once

#include <CatScriptCore/ScriptInclude.h>

#include "XR.h" // IWYU pragma: keep

using namespace CatEngine;

// Points at world-space UI with a laser from a controller (or a tracked hand). The trigger (or a
// pinch) clicks, drags sliders and scrollbars, opens dropdowns: anything the mouse does. Put it
// on the XR Rig. The scene needs an Event System, and the UI a World Space canvas.
class XRUIPointer : public Object {
public:
  void OnUpdate(float ts);

public:
  int Hand = 2;              // 0 left, 1 right, 2 whichever last pulled its trigger
  float MaxDistance = 10.0f; // metres
  float IdleLength = 0.4f;   // the laser's length when it isn't on any UI
  bool ShowLaser = true;
  bool Haptics = true;       // a tick when it moves onto something, a bump on a click

private:
  int m_Active = 1;
  uint64_t m_LastHit = 0;
};
