#pragma once

#include <CatScriptCore/ScriptInclude.h>

#include "../../Scripts/XRRig.h" // IWYU pragma: keep

using namespace CatEngine;

// Sample: settings the test scenes start with, applied to the scene's XR Rig at the start.
class XRDemoSetup : public Object {
public:
  void OnStart();

public:
  bool ShowHandJoints = false; // (the hand models show the hands; on: their joints drawn too)
  int TurnMode = 0; // 0 snap, 1 smooth
};
