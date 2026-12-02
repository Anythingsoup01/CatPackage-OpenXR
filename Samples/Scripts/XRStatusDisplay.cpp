#include "XRStatusDisplay.h"

#include <format>

static const char *SourceName(XRInputSource s) {
  switch (s) {
    case XRInputSource::Controller: return "controller";
    case XRInputSource::HandTracking: return "hand tracking";
    case XRInputSource::Simulated: return "simulated";
    default: return "none";
  }
}

void XRStatusDisplay::OnUpdate(float ts) {
  if ((m_Wait -= ts) > 0.0f || !HasComponent<Text>())
    return;
  m_Wait = 0.1f; // (ten times a second is plenty to read)
  std::string out;
  if (XR::IsRunning())
    out = std::format("{} on {}{} (made for: {})\n", XR::GetSystemName(), XR::GetRuntimeName(), XR::IsFocused() ? "" : " (not focused)",
                      XR::DeviceName(XR::GetDevice()));
  else if (XR::IsSimulated())
    out = "Simulator (no headset): hold the right mouse button to look\n";
  else
    out = "No headset (looking for one...)\n";
  const XRPose head = XR::GetHeadPose();
  out += std::format("Head ({:.2f}, {:.2f}, {:.2f})  passthrough: {}{}  places: {}\n", head.Position.X, head.Position.Y, head.Position.Z,
                     XR::PassthroughModeName(XR::GetPassthroughMode()),
                     XR::IsPassthroughWanted() && !XR::IsPassthroughOn() ? " (wanted, unavailable)" : "",
                     XRAnchors::PersistenceName(XRAnchors::GetPersistence()));
  for (int h = 0; h < 2; ++h) {
    const XRHand hand = (XRHand)h;
    const Vector2 stick = XR::GetThumbstick(hand);
    out += std::format("{}: {}  trigger {:.2f}  grip {:.2f}  stick ({:.2f}, {:.2f})  {}{}{}{}", h == 0 ? "Left" : "Right",
                       SourceName(XR::GetInputSource(hand)), XR::GetTrigger(hand), XR::GetGrip(hand), stick.X, stick.Y,
                       XR::IsButtonDown(hand, XRButton::Primary) ? "[primary] " : "", XR::IsButtonDown(hand, XRButton::Secondary) ? "[secondary] " : "",
                       XR::IsButtonDown(hand, XRButton::Menu) ? "[menu] " : "", XR::GetHeld(hand) ? "[holding]" : "");
    out += "\n";
    if (XR::IsHandTracked(hand) || XR::GetGesture(hand) != XRGesture::None)
      out += std::format("    {}  curls T{:.1f} I{:.1f} M{:.1f} R{:.1f} L{:.1f}  pinch {:.2f}\n", XR::GestureName(XR::GetGesture(hand)),
                         XR::GetFingerCurl(hand, XRFinger::Thumb), XR::GetFingerCurl(hand, XRFinger::Index),
                         XR::GetFingerCurl(hand, XRFinger::Middle), XR::GetFingerCurl(hand, XRFinger::Ring),
                         XR::GetFingerCurl(hand, XRFinger::Little), XR::GetPinch(hand));
  }
  GetComponent<Text>().text() = out;
}
