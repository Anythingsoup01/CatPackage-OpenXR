#pragma once

#include <CatScriptCore/ScriptInclude.h>

#include "XR.h" // IWYU pragma: keep

using namespace CatEngine;

// The player's tracked space. Put it on the object that stands for the play area's floor (move it
// to move the player), with these children:
//   Head        a Camera: follows the headset (and is what the desktop window shows)
//   Left Hand   optional: follows the left controller or tracked hand (found by that name if not set)
//   Right Hand  optional: follows the right one
// It finds the headset by itself: when there's none yet, or it's switched off mid-game, it keeps
// looking (every couple of seconds) and picks it up when it appears. Meanwhile the game plays on
// the desktop, or with the simulator (keyboard and mouse: see XR.h) when that's on.
// Needs the Vulkan renderer and the OpenXR loader; a runtime (SteamVR, Monado...) for a headset.
class XRRig : public Object {
public:
  void OnStart();
  void OnUpdate(float ts);
  void OnDestroy();

public:
  Object Head;
  Object LeftHand;
  Object RightHand;
  float ResolutionScale = 1.0f;   // of the headset's recommended size per eye
  float NearClip = 0.05f;
  float FarClip = 1000.0f;
  bool StandingSpace = true;      // the floor at the rig (room scale); off: the head at the rig (seated)
  bool HandTracking = true;       // tracked hands, where the runtime has them
  bool ShowHandJoints = false;    // draws tracked hands' joints (lines and points)
  bool HandModelsWithControllers = false; // hand models posed from the controllers' trigger / grip / thumb
                                          // (off: the controllers show as the block hands)
  int Simulator = 1;              // 0 off, 1 when there's no headset, 2 always
  float SimulatedHeight = 1.65f;  // the simulated head above the rig (metres)

private:
  bool m_Owner = false; // (one rig runs XR; any other is ignored)
  float m_Retry = 0.0f;
  float m_SimYaw = 0.0f, m_SimPitch = 0.0f;
  bool m_SimHands = false;          // H: simulated tracked hands
  bool m_SimHandsKeyHeld = false;
  int m_BlocksShown[2] = {-1, -1};  // (the block hands' shown state, last set)
  void Simulate(float ts);
  void ApplyPoses(float ts);
};
