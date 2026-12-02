#pragma once

#include <CatScriptCore/ScriptInclude.h>

// ---------------------------------------------------------------------------------------------
// The headset and controllers, for game scripts (the XR Rig runs the session):
//
//   if (XR::IsRunning()) {
//     XRPose hand = XR::GetHandPose(XRHand::Right);
//     if (XR::GetTrigger(XRHand::Right) > 0.8f) Shoot(hand.Position, hand.Rotation);
//     if (XR::IsButtonDown(XRHand::Left, XRButton::Primary)) Jump();
//     XR::Vibrate(XRHand::Right, 0.5f, 0.1f);
//   }
//
// Poses are relative to the rig (its tracking space: the floor's centre with a standing-scale
// headset), in metres; rotations are quaternions (X Y Z, A = w).
// ---------------------------------------------------------------------------------------------

enum class XRHand { Left = 0, Right = 1 };
enum class XRButton { Primary = 0, Secondary, Menu, ThumbstickClick };

struct XRPose {
  CatEngine::Vector3 Position{0.0f, 0.0f, 0.0f};
  CatEngine::Vector4 Rotation{0.0f, 0.0f, 0.0f, 1.0f};
  bool Valid = false; // (tracking lost, or nothing there)
};

struct XR {
  static bool IsRunning();      // a session is showing frames on the headset
  static bool IsFocused();      // and has input (not behind the runtime's own menu)
  static std::string GetRuntimeName();
  static std::string GetSystemName();

  static XRPose GetHeadPose();
  static XRPose GetHandPose(XRHand hand); // the grip: where the hand holds the controller
  static XRPose GetAimPose(XRHand hand);  // the pointer: for rays and aiming

  static float GetTrigger(XRHand hand); // 0..1
  static float GetGrip(XRHand hand);    // 0..1
  static CatEngine::Vector2 GetThumbstick(XRHand hand);
  static bool IsButtonDown(XRHand hand, XRButton button);

  // Haptics: amplitude 0..1, duration in seconds.
  static void Vibrate(XRHand hand, float amplitude, float duration);
};
