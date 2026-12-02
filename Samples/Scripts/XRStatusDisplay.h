#pragma once

#include <CatScriptCore/ScriptInclude.h>

#include "../../Scripts/XR.h" // IWYU pragma: keep

using namespace CatEngine;

// Sample: put on a UI Text (on a World Space canvas) to see what XR reports, live: the headset,
// each hand's input source, buttons, trigger, grip, thumbstick, and hand tracking.
class XRStatusDisplay : public Object {
public:
  void OnUpdate(float ts);

private:
  float m_Wait = 0.0f;
};
