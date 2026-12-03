#pragma once

#include <CatScriptCore/ScriptInclude.h>

#include "XR.h" // IWYU pragma: keep

using namespace CatEngine;

// Something the player can pick up: close a hand on it (the grip, or a fist with tracked hands)
// and it follows that hand; let go and it drops, thrown with the hand's speed when it has a
// Rigidbody 3D. Put it on the object.
//
// Networked: give it a Network Object (Owner authority, Transferable). A player who grabs it
// takes it from the server, and gives it back on letting go (a throw carries on there), so
// everyone sees it move and it stays where it was left. Something another player holds can't be
// taken from them.
class XRGrabbable : public Object {
public:
  void OnStart();
  void OnUpdate(float ts);
  void OnDestroy();

public:
  float GrabRadius = 0.15f;      // metres from the hand to the object's centre
  bool KeepOffset = true;        // held where it was grabbed (off: snapped into the hand)
  float ThrowMultiplier = 1.0f;  // on the hand's speed when let go
  bool Haptics = true;

  bool IsHeld() const { return m_HeldBy >= 0; }

private:
  int m_HeldBy = -1;
  bool m_Taken = false; // (we asked the server for it)
  glm::vec3 m_OffsetPosition{0.0f};
  glm::quat m_OffsetRotation{1.0f, 0.0f, 0.0f, 0.0f};
  void Release();
};
