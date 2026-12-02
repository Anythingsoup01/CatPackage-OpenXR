#pragma once

#include <CatScriptCore/ScriptInclude.h>

#include "XR.h" // IWYU pragma: keep

using namespace CatEngine;

// Moving around: put it on the XR Rig (it moves the rig).
//   Walk      the move hand's thumbstick, the way the head faces
//   Turn      the other thumbstick left / right: in steps (snap) or smoothly, around the head
//   Teleport  the other thumbstick forward: aim the arc, let go to jump there (onto ground physics
//             can hit and that's flat enough)
class XRLocomotion : public Object {
public:
  void OnUpdate(float ts);

public:
  bool Walk = true;
  float MoveSpeed = 2.0f;      // metres a second
  int MoveHand = 0;            // 0 left, 1 right (the other hand turns and teleports)
  int TurnMode = 0;            // 0 snap, 1 smooth, 2 off
  float SnapAngle = 45.0f;     // degrees
  float TurnSpeed = 120.0f;    // degrees a second (smooth)
  bool Teleport = true;
  float TeleportReach = 8.0f;  // the arc's launch speed: how far it carries
  float MaxGroundSlope = 40.0f; // degrees: steeper isn't somewhere to stand

private:
  bool m_SnapReady = true, m_Aiming = false, m_TargetValid = false;
  glm::vec3 m_Target{0.0f};
  void TurnAroundHead(float degrees);
};
