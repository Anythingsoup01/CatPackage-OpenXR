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

  // ---- Haptics ----
  // amplitude 0..1, duration in seconds (controllers only).
  static void Vibrate(XRHand hand, float amplitude, float duration) {
    auto &s = XRDetail::Get();
    s.VibrateAmplitude[(size_t)hand] = std::clamp(amplitude, 0.0f, 1.0f);
    s.VibrateDuration[(size_t)hand] = std::max(duration, 0.0f);
  }

  // ---- Grabbing (the XRGrabbable script) ----
  static uint64_t GetHeld(XRHand hand) { return H(hand).Holding; } // the object a hand holds (0: none)

private:
  static const XRDetail::HandState &H(XRHand hand) { return XRDetail::Get().Hands[(size_t)hand]; }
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
  static void Release() { O() = {}; }

private:
  static XRDetail::Overrides &O() { return XRDetail::Get().Override; }
};
