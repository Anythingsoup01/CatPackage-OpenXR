#pragma once

#include "XRState.h"

// ---------------------------------------------------------------------------------------------
// The headset, controllers and hands, for game scripts (the XR Rig runs it all):
//
//   #include "Packages/OpenXR/Scripts/XR.h"
//
//   if (XR::IsActive()) {
//     XRPose aim = XR::ToWorld(XR::GetAimPose(XRHand::Right));
//     if (XR::WasPressed(XRHand::Right, XRButton::Trigger)) Shoot(aim);
//     CatEngine::Vector2 move = XR::GetThumbstick(XRHand::Left);
//     if (XR::IsHandTracked(XRHand::Left) && XR::GetPinch(XRHand::Left) > 0.9f) Select();
//     XR::Vibrate(XRHand::Right, 0.5f, 0.1f);
//   }
//
// Poses are relative to the rig (its tracking space), in metres; XR::ToWorld puts them in the
// world. Rotations are quaternions (X Y Z, A = w). Hand-tracked hands report their pinch as the
// trigger and a closed fist as the grip, so the same code works with either.
// ---------------------------------------------------------------------------------------------

struct XR {
  static bool IsRunning() { return XRDetail::Get().Running; }  // a headset is showing the game
  static bool IsSimulated() { return XRDetail::Get().Simulated; } // the simulator stands in for one
  static bool IsActive() { return IsRunning() || IsSimulated(); } // either: there's XR input
  static bool IsFocused() { return XRDetail::Get().Focused || IsSimulated(); }
  static std::string GetRuntimeName() { return XRDetail::Get().RuntimeName; }
  static std::string GetSystemName() { return XRDetail::Get().SystemName; }

  // ---- Poses ----
  static XRPose GetHeadPose() { return XRDetail::Get().Head; }
  static XRPose GetHandPose(XRHand hand) { return H(hand).Grip; } // where the hand holds
  static XRPose GetAimPose(XRHand hand) { return H(hand).Aim; }   // the pointing ray (-Z forward)
  static XRPose ToWorld(const XRPose &pose) { return XRDetail::ToWorld(pose); }
  static CatEngine::Vector3 GetHandVelocity(XRHand hand) { return XRDetail::V(H(hand).Velocity); } // world, m/s

  // ---- Controllers ----
  static XRInputSource GetInputSource(XRHand hand) { return H(hand).Source; }
  static bool IsControllerConnected(XRHand hand) { return H(hand).Source == XRInputSource::Controller; }
  static std::string GetControllerProfile(XRHand hand) { return H(hand).Profile; }
  static float GetTrigger(XRHand hand) { return H(hand).Trigger; } // 0..1
  static float GetGrip(XRHand hand) { return H(hand).Squeeze; }    // 0..1
  static CatEngine::Vector2 GetThumbstick(XRHand hand) { return H(hand).Stick; }
  static bool IsButtonDown(XRHand hand, XRButton b) { return H(hand).Buttons[(size_t)b]; }
  static bool WasPressed(XRHand hand, XRButton b) { return H(hand).Buttons[(size_t)b] && !H(hand).Previous[(size_t)b]; }
  static bool WasReleased(XRHand hand, XRButton b) { return !H(hand).Buttons[(size_t)b] && H(hand).Previous[(size_t)b]; }
  static bool IsTouched(XRHand hand, XRTouch t) { return H(hand).Touches[(size_t)t]; }

  // ---- Hand tracking ----
  static bool IsHandTracked(XRHand hand) { return H(hand).Tracked; }
  static XRPose GetJoint(XRHand hand, XRHandJoint joint) { return H(hand).Joints[(size_t)joint]; }
  static float GetJointRadius(XRHand hand, XRHandJoint joint) { return H(hand).Radii[(size_t)joint]; }
  static float GetPinch(XRHand hand) { return H(hand).Pinch; } // thumb and index together: 1
  static float GetFist(XRHand hand) { return H(hand).Fist; }   // fingers curled: 1

  // ---- Fingers and gestures (tracked hands) ----
  static float GetFingerCurl(XRHand hand, XRFinger f) { return H(hand).Curl[(size_t)f]; } // 0 straight .. 1 curled
  static bool IsFingerExtended(XRHand hand, XRFinger f) { return H(hand).Tracked && H(hand).Curl[(size_t)f] < 0.35f; }
  static bool IsFingerCurled(XRHand hand, XRFinger f) { return H(hand).Tracked && H(hand).Curl[(size_t)f] > 0.6f; }
  // The thumb's tip against another fingertip: 1 touching (Index, Middle, Ring, Little).
  static float GetFingerPinch(XRHand hand, XRFinger f) { return H(hand).FingerPinch[(size_t)f]; }
  static XRGesture GetGesture(XRHand hand) { return H(hand).Gesture; }
  static bool IsGesture(XRHand hand, XRGesture g) { return H(hand).Gesture == g; }
  static bool GestureStarted(XRHand hand, XRGesture g) { return H(hand).Gesture == g && H(hand).PreviousGesture != g; }
  static bool GestureEnded(XRHand hand, XRGesture g) { return H(hand).Gesture != g && H(hand).PreviousGesture == g; }
  static const char *GestureName(XRGesture g) {
    static const char *names[] = {"None", "Open", "Fist", "Point", "Peace", "Thumbs Up", "Pinch", "OK", "Middle Pinch",
                                  "Ring Pinch", "Little Pinch", "Gun", "Three", "Four", "Horns", "Call Me"};
    static_assert(sizeof(names) / sizeof(names[0]) == (size_t)XRGesture::Count);
    return (size_t)g < (size_t)XRGesture::Count ? names[(size_t)g] : "?";
  }
  // Pinches, finger by finger: the thumb's tip held against Index, Middle, Ring or Little's.
  static bool IsPinching(XRHand hand, XRFinger f) { return H(hand).PinchDown[(size_t)f]; }
  static bool PinchStarted(XRHand hand, XRFinger f) { return H(hand).PinchDown[(size_t)f] && !H(hand).PreviousPinchDown[(size_t)f]; }
  static bool PinchEnded(XRHand hand, XRFinger f) { return !H(hand).PinchDown[(size_t)f] && H(hand).PreviousPinchDown[(size_t)f]; }
  // The finger the thumb is pinching (the closest, if several), or XRFinger::Count for none.
  static XRFinger GetPinchingFinger(XRHand hand) {
    XRFinger best = XRFinger::Count;
    for (size_t f = 1; f < (size_t)XRFinger::Count; ++f)
      if (H(hand).PinchDown[f] && (best == XRFinger::Count || H(hand).FingerPinch[f] > H(hand).FingerPinch[(size_t)best]))
        best = (XRFinger)f;
    return best;
  }
  // The palm: its pose, and the way it faces (out of the palm), relative to the rig.
  static XRPose GetPalmPose(XRHand hand) { return H(hand).Joints[(size_t)XRHandJoint::Palm]; }
  static CatEngine::Vector3 GetPalmNormal(XRHand hand) {
    return XRDetail::V(XRDetail::Q(H(hand).Joints[(size_t)XRHandJoint::Palm].Rotation) * glm::vec3(0.0f, -1.0f, 0.0f));
  }
  // The palm turned toward the head (a wrist menu's cue), within `degrees`.
  static bool IsPalmFacingHead(XRHand hand, float degrees = 45.0f) {
    if (!H(hand).Tracked)
      return false;
    const glm::vec3 palm = XRDetail::V(H(hand).Joints[(size_t)XRHandJoint::Palm].Position);
    const glm::vec3 toHead = glm::normalize(XRDetail::V(XRDetail::Get().Head.Position) - palm);
    return glm::dot(XRDetail::V(GetPalmNormal(hand)), toHead) > std::cos(glm::radians(degrees));
  }

  // ---- Haptics ----
  // amplitude 0..1, duration in seconds (controllers only).
  static void Vibrate(XRHand hand, float amplitude, float duration) {
    auto &s = XRDetail::Get();
    s.VibrateAmplitude[(size_t)hand] = std::clamp(amplitude, 0.0f, 1.0f);
    s.VibrateDuration[(size_t)hand] = std::max(duration, 0.0f);
  }

  // ---- Touch-only UI ----
  // World-space UI under `root` used like a touch screen: fingertips (or a controller's tip) press
  // it through the XRUIPointer, but lasers pass it by: no pointing, no clicks, not drawn onto it.
  static void SetTouchOnly(uint64_t root, bool touchOnly) {
    auto &list = XRDetail::Get().TouchOnly;
    const auto it = std::find(list.begin(), list.end(), root);
    if (touchOnly && it == list.end())
      list.push_back(root);
    else if (!touchOnly && it != list.end())
      list.erase(it);
  }
  // That object, or one above it, was made touch-only.
  static bool IsTouchOnly(uint64_t object) {
    const auto &list = XRDetail::Get().TouchOnly;
    if (list.empty())
      return false;
    for (CatEngine::Object o(object); o; o = o.GetParent())
      if (std::find(list.begin(), list.end(), (uint64_t)o) != list.end())
        return true;
    return false;
  }

  // ---- Grabbing (the XRGrabbable script) ----
  static uint64_t GetHeld(XRHand hand) { return H(hand).Holding; } // the object a hand holds (0: none)

  // ---- Passthrough (mixed reality: the room behind the game) ----
  // The rig shows the headset's cameras wherever the Head camera's background would be: Meta's
  // passthrough layer (Quest), the runtime's alpha blending (WiVRn...), or a key colour a streamer
  // swaps for the cameras (ALVR's chroma key passthrough; see the rig's Chroma Key Passthrough).
  static void SetPassthrough(bool on) { XRDetail::Get().PassthroughWanted = on; }
  static bool IsPassthroughWanted() { return XRDetail::Get().PassthroughWanted; }
  static bool IsPassthroughAvailable() { return XRDetail::Get().PassthroughAvailable != XRPassthroughMode::None; }
  static bool IsPassthroughOn() { return XRDetail::Get().Passthrough != XRPassthroughMode::None; }
  static XRPassthroughMode GetPassthroughMode() { return XRDetail::Get().Passthrough; }
  // The headset the project targets (Settings > OpenXR > Device), and what that brings.
  static XRDevice GetDevice() { return XRDetail::Get().Device; }
  static bool IsQuest() { return GetDevice() == XRDevice::Quest2 || GetDevice() == XRDevice::Quest3; }
  static const char *DeviceName(XRDevice d) {
    static const char *names[] = {"Standard HMD", "Quest 2", "Quest 3"};
    return (size_t)d < 3 ? names[(size_t)d] : "?";
  }
  // (from the project's setting; an unknown name is a Standard HMD)
  static XRDevice DeviceFromName(const std::string &name) {
    for (size_t i = 0; i < 3; ++i)
      if (name == DeviceName((XRDevice)i))
        return (XRDevice)i;
    return XRDevice::StandardHMD;
  }
  static const char *PassthroughModeName(XRPassthroughMode m) {
    static const char *names[] = {"Off", "Passthrough Layer", "Alpha Blend", "Chroma Key"};
    return (size_t)m < 4 ? names[(size_t)m] : "?";
  }

private:
  static const XRDetail::HandState &H(XRHand hand) { return XRDetail::Get().Hands[(size_t)hand]; }
};

// ---------------------------------------------------------------------------------------------
// Places in the room that last between runs: a board on the real table, a menu by the door.
//
//   XRAnchors::Save("Table", XR::GetHandPose(XRHand::Right));   // rig-relative pose
//   XRPose table;
//   if (XRAnchors::Get("Table", table)) PlaceTable(XR::ToWorld(table));
//
// Kept as the headset's own spatial anchors where it has them (XR_FB_spatial_entity: Quest),
// which stay put in the real room even if the guardian is redrawn; otherwise as a pose in the
// room's stage space (the guardian / chaperone), which lasts while that stays the same. Either
// way they're written to disk with the game (~/.local/share/CatEngine/<game>/xr_anchors.txt).
// Needs the rig's Standing Space for anything but Spatial Anchor.
// ---------------------------------------------------------------------------------------------
struct XRAnchors {
  static void Save(const std::string &name, const XRPose &pose) {
    if (name.empty() || !pose.Valid)
      return;
    XRDetail::Anchor &a = XRDetail::Get().Anchors[name];
    a.Pose = pose;
    a.Located = false;
    a.WantsAnchor = true;
    XRDetail::Get().AnchorsChanged = true;
  }
  // Its rig-relative pose now; false if there's none by that name.
  static bool Get(const std::string &name, XRPose &pose) {
    const auto &anchors = XRDetail::Get().Anchors;
    const auto it = anchors.find(name);
    if (it == anchors.end() || !it->second.Pose.Valid)
      return false;
    pose = it->second.Pose;
    return true;
  }
  static bool Has(const std::string &name) { return XRDetail::Get().Anchors.count(name) != 0; }
  static void Erase(const std::string &name) {
    auto &s = XRDetail::Get();
    auto it = s.Anchors.find(name);
    if (it == s.Anchors.end())
      return;
    if (!it->second.Uuid.empty() || it->second.Space)
      s.ErasedAnchors.push_back(it->second); // (the rig erases the headset's copy)
    s.Anchors.erase(it);
    s.AnchorsChanged = true;
  }
  // Whether it's held by a headset anchor now (false: the stage-space pose stands in).
  static bool IsAnchored(const std::string &name) {
    const auto &anchors = XRDetail::Get().Anchors;
    const auto it = anchors.find(name);
    return it != anchors.end() && it->second.Located;
  }
  static XRPersistence GetPersistence() { return XRDetail::Get().Persistence; }
  static const char *PersistenceName(XRPersistence p) {
    static const char *names[] = {"None (seated space)", "Room space", "Spatial anchors"};
    return (size_t)p < 3 ? names[(size_t)p] : "?";
  }
};

// ---------------------------------------------------------------------------------------------
// The simulator: XR without a headset. With the XR Rig's Simulator set (to When No Headset or
// Always), the keyboard and mouse drive it:
//   hold the right mouse button + move   look around
//   left mouse button                    the right trigger (Shift: the left)
//   G / F                                the right / left grip
//   WASD                                 the left thumbstick (walking)
//   arrow keys                           the right thumbstick (turning, teleport up)
//   1 / 2                                the right controller's primary / secondary button
//   Tab                                  menu
//   H                                    tracked hands instead of controllers: the left mouse
//                                        button pinches (Shift: the left hand), G / F make a fist
// Scripts (and tests) can drive it too: anything set here wins over the keyboard until Release().
// ---------------------------------------------------------------------------------------------
struct XRSimulator {
  static void SetHeadPose(const XRPose &pose) { O().Active = true; O().Head = pose; }
  static void SetHandPose(XRHand hand, const XRPose &grip, const XRPose &aim) {
    O().Active = true;
    O().Grip[(size_t)hand] = grip;
    O().Aim[(size_t)hand] = aim;
  }
  static void SetTrigger(XRHand hand, float value) { O().Active = true; O().Trigger[(size_t)hand] = value; }
  static void SetGrip(XRHand hand, float value) { O().Active = true; O().Squeeze[(size_t)hand] = value; }
  static void SetThumbstick(XRHand hand, CatEngine::Vector2 value) { O().Active = true; O().Stick[(size_t)hand] = value; }
  static void SetButton(XRHand hand, XRButton button, bool down) { O().Active = true; O().Buttons[(size_t)hand][(size_t)button] = down; }
  // A tracked hand instead of a controller, its fingers' curls (0 straight .. 1 curled: thumb,
  // index, middle, ring, little). Its joints are made to match, so gestures work as with real hands.
  // `pinch` brings the thumb's tip and `pinchFinger`'s together (1: touching).
  static void SetHandTracking(XRHand hand, bool tracked, std::array<float, 5> curls = {}, float pinch = 0.0f,
                              XRFinger pinchFinger = XRFinger::Index) {
    O().Active = true;
    O().HandTracked[(size_t)hand] = tracked;
    O().Curls[(size_t)hand] = curls;
    O().Pinch[(size_t)hand] = pinch;
    O().PinchFinger[(size_t)hand] = pinchFinger;
  }
  static void Release() { O() = {}; }

private:
  static XRDetail::Overrides &O() { return XRDetail::Get().Override; }
};
