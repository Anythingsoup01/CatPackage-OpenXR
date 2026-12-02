#pragma once

#include <CatScriptCore/ScriptInclude.h>

#include "XR.h" // IWYU pragma: keep

using namespace CatEngine;

// The player's tracked space. Put it on the object that stands for the play area's floor (move it
// to move the player), with these children:
//   Head       a Camera: follows the headset (and is what the desktop window shows)
//   Left Hand  optional: follows the left controller
//   Right Hand optional: follows the right controller
// Each eye is rendered from the headset's pose and shown on the headset.
// Needs the Vulkan renderer, an OpenXR runtime (SteamVR, Monado...) and a headset.
class XRRig : public Object {
public:
  void OnStart();
  void OnUpdate(float ts);
  void OnDestroy();

public:
  Object Head;
  Object LeftHand;
  Object RightHand;
  float ResolutionScale = 1.0f; // of the headset's recommended size per eye
  float NearClip = 0.05f;
  float FarClip = 1000.0f;
  bool StandingSpace = true;    // the floor at the rig (room scale); off: the head at the rig (seated)

private:
  bool m_Owner = false; // (one rig runs the session; any other is ignored)
};
