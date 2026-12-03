#include "XRAvatar.h"

#include <glm/gtc/quaternion.hpp>

#include <algorithm>

using namespace XRDetail;

namespace {
Vector3 Euler(const glm::quat &q) {
  const glm::vec3 e = glm::eulerAngles(glm::normalize(q));
  return {e.x, e.y, e.z};
}

void SetHandsShown(Object rig, bool shown) {
  for (const char *name : {"Left Hand", "Right Hand", "Left Hand Model", "Right Hand Model"})
    if (Object o = rig.FindChildByName(name))
      o.SetRenderLayers(shown ? 1u : 0u, true);
}
} // namespace

void XRAvatar::StartDriving(Object rig) {
  m_Driving = true;
  Console::Log("XR: avatar '{}' follows this headset", GetName());
  const int layer = std::clamp(OwnHeadRenderLayer, 1, 31);
  // Our head on its own layer, which the rig's camera (the eyes) leaves out.
  if (Object head = FindChildByName("Head")) {
    m_HiddenMask = 1u << layer;
    head.SetRenderLayers(m_HiddenMask, true);
    if (Object eyes = rig.FindChildByName("Head"); eyes && eyes.HasComponent<Camera>()) {
      Camera camera = eyes.GetComponent<Camera>();
      camera.culling_mask() = (uint32_t)camera.culling_mask() & ~m_HiddenMask;
    }
  }
  if (HideRigHands)
    SetHandsShown(rig, false);
}

void XRAvatar::StopDriving() {
  if (!m_Driving)
    return;
  m_Driving = false;
  Object rig(Get().Rig);
  if (!rig)
    return;
  if (m_HiddenMask)
    if (Object eyes = rig.FindChildByName("Head"); eyes && eyes.HasComponent<Camera>()) {
      Camera camera = eyes.GetComponent<Camera>();
      camera.culling_mask() = (uint32_t)camera.culling_mask() | m_HiddenMask;
    }
  if (Object head = FindChildByName("Head"))
    head.SetRenderLayers(1u, true);
  m_HiddenMask = 0;
  if (HideRigHands)
    SetHandsShown(rig, true);
}

void XRAvatar::OnDestroy() { StopDriving(); }

void XRAvatar::OnUpdate(float) {
  // Only the player's own copy follows the headset (offline: always; a server: never).
  const bool ours = Network::IsServer() ? false : Network::IsClient() ? Network::IsOwner(*this) : true;
  Object rig(Get().Rig);
  if (!ours || !rig || !XR::IsActive() || !HasComponent<Avatar>()) {
    StopDriving();
    return;
  }
  const XRPose head = XR::ToWorld(XR::GetHeadPose());
  if (!head.Valid)
    return;
  if (!m_Driving)
    StartDriving(rig);

  // Standing on the rig's floor, under the head, turned as the rig is.
  const glm::vec3 eyes = V(head.Position);
  const glm::quat look = Q(head.Rotation);
  const Vector3 floor = rig.transform().position();
  transform().position() = Vector3(eyes.x, floor.Y, eyes.z);
  transform().rotation() = rig.transform().rotation();

  const glm::vec3 headPosition = eyes + look * V(HeadOffset);
  glm::vec3 hands[2];
  glm::quat handTurns[2];
  for (int h = 0; h < 2; ++h) {
    const XRPose grip = XR::ToWorld(XR::GetHandPose((XRHand)h));
    if (grip.Valid)
      m_Last[h] = grip;
    glm::quat q;
    if (m_Last[h].Valid) {
      const float side = h == 0 ? -1.0f : 1.0f;
      const glm::vec3 turn = glm::radians(glm::vec3(HandRotation.X, HandRotation.Y * side, HandRotation.Z * side));
      q = Q(m_Last[h].Rotation) * glm::quat(turn);
      hands[h] = V(m_Last[h].Position) + q * V(HandOffset);
    } else {
      // (Not tracked yet: hanging at the sides.)
      const float side = h == 0 ? -1.0f : 1.0f;
      q = glm::angleAxis(glm::eulerAngles(look).y, glm::vec3(0, 1, 0));
      hands[h] = glm::vec3(eyes.x, floor.Y, eyes.z) + q * glm::vec3(side * 0.25f, 0.8f, 0.0f);
    }
    handTurns[h] = q;
  }
  Avatar avatar = GetComponent<Avatar>();
  avatar.SetTracking(V(headPosition), Euler(look), V(hands[0]), Euler(handTurns[0]), V(hands[1]), Euler(handTurns[1]));
  avatar.SetGrip(XR::GetGrip(XRHand::Left), XR::GetGrip(XRHand::Right));
}
