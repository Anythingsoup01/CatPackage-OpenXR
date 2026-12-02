#pragma once

#include <CatScriptCore/ScriptInclude.h>

#include "XR.h" // IWYU pragma: keep

using namespace CatEngine;

// A hand made of primitives that follows the tracked hand finger by finger (or, with the XR Rig's
// Hand Models With Controllers, the controller's trigger, grip and thumb). Put it on an object
// under the XR Rig, with children named for the pieces it places:
//   Palm
//   Thumb 1, Thumb 2, Thumb 3, Thumb Tip       (and the same for Index, Middle, Ring, Little)
// Each numbered piece is stretched along its bone (a unit cylinder, its axis Y); the tips
// (spheres) sit on the fingertips. The XR Rig prefab has a pair ready. Shown only while the hand
// is there to show.
class XRHandModel : public Object {
public:
  void OnStart();
  void OnUpdate(float ts);

public:
  int Hand = -1;            // 0 left, 1 right, -1 from the object's name ("Left" / "Right")
  float Thickness = 0.018f; // the finger pieces' width (metres)
  float PalmWidth = 0.08f;

private:
  Object m_Palm;
  Object m_Bones[5][3];
  Object m_Tips[5];
  int m_Shown = -1;
  void Show(bool show);
};
