#include "XRUIPointer.h"

using namespace XRDetail;

void XRUIPointer::OnUpdate(float) {
  if (!XR::IsActive())
    return;
  // Which hand points: the one asked for, or whichever pulled its trigger last.
  if (Hand == 0 || Hand == 1)
    m_Active = Hand;
  else
    for (int h = 0; h < 2; ++h)
      if (XR::WasPressed((XRHand)h, XRButton::Trigger))
        m_Active = h;
  const XRHand hand = (XRHand)m_Active;
  const HandState &state = Get().Hands[m_Active];
  if (state.Holding || state.Teleporting) // (that hand is busy)
    return;
  const XRPose aim = XR::ToWorld(XR::GetAimPose(hand));
  if (!aim.Valid)
    return;

  const glm::vec3 origin = V(aim.Position);
  const glm::vec3 direction = Q(aim.Rotation) * glm::vec3(0.0f, 0.0f, -1.0f);
  const bool pressed = XR::IsButtonDown(hand, XRButton::Trigger);
  UIPointer::SetRay(V(origin), V(direction), pressed, MaxDistance);

  // The laser: to what it hits (last frame's UI update), or a short stub.
  const UIRayHit hit = UIPointer::GetHit();
  if (ShowLaser) {
    const float length = hit.Hit ? hit.Distance : IdleLength;
    const Vector4 color = !hit.Hit ? Vector4(1.0f, 1.0f, 1.0f, 0.5f) : pressed ? Vector4(0.3f, 1.0f, 0.5f, 1.0f) : Vector4(0.4f, 0.8f, 1.0f, 1.0f);
    Draw::Ray(V(origin), V(direction), length, color);
    if (hit.Hit)
      Draw::Circle(hit.Point, V(-direction), 0.008f + hit.Distance * 0.004f, color, 16);
  }
  if (Haptics) {
    if (hit.Hit && hit.Entity != m_LastHit)
      XR::Vibrate(hand, 0.15f, 0.02f);
    if (hit.Hit && XR::WasPressed(hand, XRButton::Trigger))
      XR::Vibrate(hand, 0.4f, 0.04f);
  }
  m_LastHit = hit.Hit ? hit.Entity : 0;
}
