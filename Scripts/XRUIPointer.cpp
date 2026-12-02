#include "XRUIPointer.h"

using namespace XRDetail;

namespace {

constexpr float kBehind = 0.06f; // (the touch ray starts this far back along the finger)

// Where a hand's fingertip is and which way the finger points: the index finger with tracked
// hands, the front of the controller with controllers.
bool Fingertip(XRHand hand, glm::vec3 &tip, glm::vec3 &direction) {
  if (XR::IsHandTracked(hand)) {
    const XRPose end = XR::ToWorld(XR::GetJoint(hand, XRHandJoint::IndexTip));
    const XRPose before = XR::ToWorld(XR::GetJoint(hand, XRHandJoint::IndexIntermediate));
    if (!end.Valid || !before.Valid)
      return false;
    tip = V(end.Position);
    const glm::vec3 along = tip - V(before.Position);
    if (glm::length(along) < 1e-4f)
      return false;
    direction = glm::normalize(along);
    return true;
  }
  const XRPose aim = XR::ToWorld(XR::GetAimPose(hand));
  if (!aim.Valid)
    return false;
  direction = Q(aim.Rotation) * glm::vec3(0.0f, 0.0f, -1.0f);
  tip = V(aim.Position) + direction * 0.04f;
  return true;
}

} // namespace

// A fingertip at a panel takes the pointer: its ray runs along the finger from just behind the
// tip, pressing while the tip is at the surface. True when one has it this frame.
bool XRUIPointer::UpdateTouch() {
  if (!Touch) {
    m_Touching = -1;
    return false;
  }
  struct Candidate {
    bool Hit = false;
    float Depth = 0.0f; // the fingertip's distance in front of the surface (past it: < 0)
    glm::vec3 Tip{0.0f}, Dir{0.0f};
    uint64_t Entity = 0;
  } hands[2];
  for (int h = 0; h < 2; ++h) {
    const HandState &state = Get().Hands[h];
    glm::vec3 tip, dir;
    if (state.Holding || state.Teleporting || !Fingertip((XRHand)h, tip, dir))
      continue;
    // (a pressing fingertip keeps pressing a little further out than it pressed from)
    const float reach = kBehind + std::max(TouchHover, TouchRelease);
    const UIRayHit hit = UIPointer::Raycast(V(tip - dir * kBehind), V(dir), reach);
    if (hit.Hit)
      hands[h] = {true, hit.Distance - kBehind, tip, dir, hit.Entity};
  }
  // The hand that has it keeps it while it's still at a panel; else the closest one.
  int best = m_Touching >= 0 && hands[m_Touching].Hit ? m_Touching : -1;
  if (best < 0)
    for (int h = 0; h < 2; ++h)
      if (hands[h].Hit && hands[h].Depth <= TouchHover && (best < 0 || hands[h].Depth < hands[best].Depth))
        best = h;
  const float bestDepth = best >= 0 ? hands[best].Depth : 0.0f;
  const glm::vec3 bestTip = best >= 0 ? hands[best].Tip : glm::vec3(0.0f);
  const glm::vec3 bestDir = best >= 0 ? hands[best].Dir : glm::vec3(0.0f);
  const uint64_t bestEntity = best >= 0 ? hands[best].Entity : 0;
  if (best < 0) {
    if (m_Touching >= 0 && m_TouchDown && Haptics)
      XR::Vibrate((XRHand)m_Touching, 0.2f, 0.02f);
    m_Touching = -1;
    m_TouchDown = false;
    return false;
  }
  if (best != m_Touching)
    m_TouchDown = false;
  m_Touching = best;
  const bool wasDown = m_TouchDown;
  m_TouchDown = wasDown ? bestDepth <= TouchRelease : bestDepth <= TouchPress;
  if (Haptics && m_TouchDown != wasDown)
    XR::Vibrate((XRHand)best, m_TouchDown ? 0.35f : 0.2f, 0.025f);
  UIPointer::SetRay(V(bestTip - bestDir * kBehind), V(bestDir), m_TouchDown, kBehind + TouchHover + TouchRelease);
  if (ShowLaser) // (a dot where it touches)
    Draw::Circle(UIPointer::Raycast(V(bestTip - bestDir * kBehind), V(bestDir), 1.0f).Point, V(-bestDir), 0.006f,
                 m_TouchDown ? Vector4(0.3f, 1.0f, 0.5f, 1.0f) : Vector4(0.4f, 0.8f, 1.0f, 1.0f), 12);
  m_LastHit = bestEntity;
  return true;
}

void XRUIPointer::OnUpdate(float) {
  if (!XR::IsActive())
    return;
  if (UpdateTouch())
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
  // Touch-only UI (XR::SetTouchOnly) isn't for lasers: the ray stops short of it.
  float reach = MaxDistance;
  const UIRayHit ahead = UIPointer::Raycast(V(origin), V(direction), MaxDistance);
  const bool blocked = ahead.Hit && XR::IsTouchOnly(ahead.Entity);
  if (blocked)
    reach = std::max(ahead.Distance - 0.001f, 0.0f);
  UIPointer::SetRay(V(origin), V(direction), pressed, reach);

  // The laser: to what it hits (last frame's UI update), or a short stub (up to touch-only UI).
  const UIRayHit hit = blocked ? UIRayHit{} : UIPointer::GetHit();
  if (ShowLaser) {
    const float length = hit.Hit ? hit.Distance : blocked ? std::min(IdleLength, ahead.Distance) : IdleLength;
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
