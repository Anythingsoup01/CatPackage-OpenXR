#pragma once

#include <CatScriptCore/ScriptInclude.h>

#include "XR.h" // IWYU pragma: keep

using namespace CatEngine;

// Puts the player in their own full-body avatar: on an object with an Avatar component (the
// engine's: its children as the body), it follows the headset and hands each frame. The avatar
// stands under the head on the rig's floor, its head where the headset is, its hands on the
// controllers (or tracked hands), its fingers closing with the grip.
//
// Networked (a Network Object on the avatar, owned by the player): only the owner's copy follows
// this headset; everyone else sees the owner's body, sent by the engine. A server never drives one.
//
// The player's own head is put on a render layer the rig's camera leaves out, so the headset
// doesn't see the inside of it; a mirror (a RenderTexture drawing every layer) still shows it.
// The rig's own hands are hidden while the avatar's are there.
class XRAvatar : public Object {
public:
  void OnUpdate(float ts);
  void OnDestroy();

public:
  int OwnHeadRenderLayer = 31;               // render layer (0..31) for your own head: the rig's camera skips it
  bool HideRigHands = true;                  // the rig's block hands and hand models out of sight
  Vector3 HeadOffset{0.0f, -0.1f, 0.09f};    // the head bone from the eyes, in the head's space (+Z behind)
  Vector3 HandOffset{0.0f, 0.0f, 0.05f};     // the hand bone (the wrist) from where the hand holds
  Vector3 HandRotation{0.0f, 0.0f, 0.0f};    // degrees, the right hand's turn (the left mirrors it)

private:
  bool m_Driving = false;                // (this copy follows the headset: our hidden head and hands)
  uint32_t m_HiddenMask = 0;             // (the bit taken off the rig camera's culling mask)
  XRPose m_Last[2];                      // (each hand's last tracked pose, world)
  void StartDriving(Object rig);
  void StopDriving();
};
