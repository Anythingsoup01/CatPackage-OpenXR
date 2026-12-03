#include "XRGrabbable.h"

#include <vector>

using namespace XRDetail;

namespace {
std::vector<XRGrabbable *> s_All; // (every grabbable in the scene: a hand takes the nearest)

glm::vec3 WorldPosition(Object o) { return V(o.transform().position()); }
glm::quat WorldRotation(Object o) {
  const Vector3 r = o.transform().rotation();
  return glm::quat(glm::vec3(r.X, r.Y, r.Z));
}
} // namespace

void XRGrabbable::OnStart() { s_All.push_back(this); }

void XRGrabbable::OnDestroy() {
  if (m_HeldBy >= 0)
    Get().Hands[m_HeldBy].Holding = 0;
  std::erase(s_All, this);
}

// A client playing online, and this a networked object: the server lends it to whoever holds it.
static bool Networked(Object o) { return Network::IsClient() && o.HasComponent<NetworkObject>(); }

void XRGrabbable::Release() {
  HandState &hand = Get().Hands[m_HeldBy];
  hand.Holding = 0;
  if (HasComponent<Rigidbody3D>())
    GetComponent<Rigidbody3D>().SetVelocity(V(hand.Velocity * ThrowMultiplier));
  m_HeldBy = -1;
  if (m_Taken) {
    m_Taken = false;
    Network::ReleaseOwnership(*this); // (the server carries on from here, as it's moving)
  }
}

void XRGrabbable::OnUpdate(float) {
  if (!XR::IsActive()) {
    if (m_HeldBy >= 0)
      Release();
    return;
  }
  const glm::vec3 me = WorldPosition(*this);

  if (m_HeldBy < 0) {
    for (int h = 0; h < 2; ++h) {
      HandState &hand = Get().Hands[h];
      if (hand.Holding || !XR::WasPressed((XRHand)h, XRButton::Grip))
        continue;
      // (Someone else has it.)
      if (Networked(*this) && Network::GetOwner(*this) != Network::ServerID && !Network::IsOwner(*this))
        continue;
      const XRPose grip = XR::ToWorld(hand.Grip);
      if (!grip.Valid)
        continue;
      const float distance = glm::distance(V(grip.Position), me);
      if (distance > GrabRadius)
        continue;
      // The nearest grabbable to this hand takes it.
      bool nearest = true;
      for (XRGrabbable *other : s_All)
        if (other != this && !other->IsHeld() && glm::distance(V(grip.Position), WorldPosition(*other)) < distance &&
            glm::distance(V(grip.Position), WorldPosition(*other)) <= other->GrabRadius)
          nearest = false;
      if (!nearest)
        continue;
      m_HeldBy = h;
      hand.Holding = (uint64_t)*this;
      if (Networked(*this))
        m_Taken = Network::RequestOwnership(*this);
      const glm::quat handRotation = Q(grip.Rotation);
      m_OffsetRotation = KeepOffset ? glm::inverse(handRotation) * WorldRotation(*this) : glm::quat(1, 0, 0, 0);
      m_OffsetPosition = KeepOffset ? glm::inverse(handRotation) * (me - V(grip.Position)) : glm::vec3(0.0f);
      if (Haptics)
        XR::Vibrate((XRHand)h, 0.5f, 0.05f);
      break;
    }
    return;
  }

  HandState &hand = Get().Hands[m_HeldBy];
  if (m_Taken && !Network::IsClient())
    m_Taken = false; // (the connection went: nothing to give back)
  if (!XR::IsButtonDown((XRHand)m_HeldBy, XRButton::Grip) || hand.Holding != (uint64_t)*this) {
    Release();
    return;
  }
  if (m_Taken && !Network::HasAuthority(*this)) {
    // The server gave it to someone else first: let go of it.
    m_Taken = false;
    hand.Holding = 0;
    m_HeldBy = -1;
    return;
  }
  // Held: where the hand puts it.
  const XRPose grip = XR::ToWorld(hand.Grip);
  if (!grip.Valid)
    return;
  const glm::quat handRotation = Q(grip.Rotation);
  transform().position() = V(V(grip.Position) + handRotation * m_OffsetPosition);
  const glm::vec3 euler = glm::eulerAngles(handRotation * m_OffsetRotation);
  transform().rotation() = Vector3(euler.x, euler.y, euler.z);
  if (HasComponent<Rigidbody3D>())
    GetComponent<Rigidbody3D>().SetVelocity({0.0f, 0.0f, 0.0f}); // (the hand moves it, not gravity)
}
