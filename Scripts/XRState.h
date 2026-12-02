#pragma once

// The tracked state every XR script reads: filled each frame by the XR Rig, from the headset or
// from the simulator. (Internal: game scripts use XR.h.)

#include <CatScriptCore/ScriptInclude.h>

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <array>
#include <cstdint>
#include <map>
#include <string>
#include <vector>

enum class XRHand { Left = 0, Right = 1 };

// Buttons; Trigger and Grip count as pressed past a threshold (with a little hysteresis).
enum class XRButton { Primary = 0, Secondary, Menu, ThumbstickClick, Trigger, Grip, Count };
// What a finger rests on (controllers that sense touch).
enum class XRTouch { Trigger = 0, Thumbstick, Primary, Secondary, Count };

// Where a hand's input comes from.
enum class XRInputSource { None = 0, Controller, HandTracking, Simulated };

// The hand-tracking joints (OpenXR's order).
enum class XRHandJoint {
  Palm = 0, Wrist,
  ThumbMetacarpal, ThumbProximal, ThumbDistal, ThumbTip,
  IndexMetacarpal, IndexProximal, IndexIntermediate, IndexDistal, IndexTip,
  MiddleMetacarpal, MiddleProximal, MiddleIntermediate, MiddleDistal, MiddleTip,
  RingMetacarpal, RingProximal, RingIntermediate, RingDistal, RingTip,
  LittleMetacarpal, LittleProximal, LittleIntermediate, LittleDistal, LittleTip,
  Count
};

enum class XRFinger { Thumb = 0, Index, Middle, Ring, Little, Count };

// Hand shapes, from tracked fingers (hand tracking, or the simulator's tracked hands).
enum class XRGesture {
  None = 0,
  Open,        // every finger straight
  Fist,        // the four fingers curled
  Point,       // the index straight, the rest curled (the thumb too)
  Peace,       // index and middle straight, ring and little curled
  ThumbsUp,    // a fist with the thumb straight and pointing up
  Pinch,       // thumb and index tips together
  OK,          // pinching (index), the other three fingers straight
  MiddlePinch, // thumb and middle tips together
  RingPinch,   // thumb and ring tips together
  LittlePinch, // thumb and little tips together
  Gun,         // thumb and index straight (an L), the rest curled
  Three,       // index, middle and ring straight, little curled
  Four,        // the four fingers straight, the thumb tucked in
  Horns,       // index and little straight, middle and ring curled
  CallMe,      // thumb and little straight, the rest curled
  Count
};

struct XRPose {
  CatEngine::Vector3 Position{0.0f, 0.0f, 0.0f};
  CatEngine::Vector4 Rotation{0.0f, 0.0f, 0.0f, 1.0f}; // quaternion: X Y Z, A = w
  bool Valid = false;                                    // (tracking lost, or nothing there)
};

// The headset the project is made for (Settings > OpenXR > Device). It decides which of the
// headset's own features the rig asks the runtime for: a Standard HMD gets plain OpenXR (head,
// controllers, hand tracking where the runtime has it), no passthrough, no spatial anchors.
enum class XRDevice {
  StandardHMD = 0,
  Quest2, // passthrough (black and white), spatial anchors, hand tracking
  Quest3, // passthrough (colour), spatial anchors, hand tracking
};

// How the headset shows the room behind the game (XR::GetPassthroughMode).
enum class XRPassthroughMode {
  None = 0,   // it can't (or passthrough is off)
  Layer,      // Meta's passthrough layer (XR_FB_passthrough: Quest, native or through WiVRn)
  AlphaBlend, // the runtime blends the game over the cameras by its alpha (WiVRn and others)
  ChromaKey   // the background is a key colour the streamer replaces with the cameras (ALVR)
};

// How saved places last between runs (XRAnchors::GetPersistence).
enum class XRPersistence {
  None = 0,      // a seated / local space: places last only while the game runs
  RoomSpace,     // the room's stage space (the guardian / chaperone): saved with the game
  SpatialAnchor  // the headset's own spatial anchors (XR_FB_spatial_entity), tied to the real room
};

namespace XRDetail {

inline glm::vec3 V(const CatEngine::Vector3 &v) { return {v.X, v.Y, v.Z}; }
inline CatEngine::Vector3 V(const glm::vec3 &v) { return {v.x, v.y, v.z}; }
inline glm::quat Q(const CatEngine::Vector4 &q) { return glm::quat(q.A, q.X, q.Y, q.Z); }
inline CatEngine::Vector4 Q(const glm::quat &q) { return {q.x, q.y, q.z, q.w}; }
inline XRPose MakePose(const glm::vec3 &p, const glm::quat &q, bool valid = true) { return {V(p), Q(glm::normalize(q)), valid}; }

struct HandState {
  XRInputSource Source = XRInputSource::None;
  std::string Profile;              // the controller's interaction profile ("/interaction_profiles/valve/index_controller")
  XRPose Grip, Aim;                 // the hand's hold, and the pointing ray
  float Trigger = 0.0f, Squeeze = 0.0f;
  CatEngine::Vector2 Stick{0.0f, 0.0f};
  std::array<bool, (size_t)XRButton::Count> Buttons{}, Previous{};
  std::array<bool, (size_t)XRTouch::Count> Touches{};
  // Hand tracking
  bool Tracked = false;    // real (or simulated) tracked fingers
  bool HasJoints = false;  // joints to show: tracked, or made from a controller's buttons
  std::array<XRPose, (size_t)XRHandJoint::Count> Joints{};
  std::array<float, (size_t)XRHandJoint::Count> Radii{};
  float Pinch = 0.0f, Fist = 0.0f;  // 0..1
  std::array<float, (size_t)XRFinger::Count> Curl{};        // 0 straight .. 1 fully curled
  std::array<float, (size_t)XRFinger::Count> FingerPinch{}; // thumb tip to each fingertip (thumb's: 0)
  std::array<bool, (size_t)XRFinger::Count> PinchDown{}, PreviousPinchDown{}; // (on past 0.8, off under 0.6)
  XRGesture Gesture = XRGesture::None, PreviousGesture = XRGesture::None;
  XRGesture Candidate = XRGesture::None; // (a new shape is taken once it holds a few frames)
  int CandidateFrames = 0;
  // Interaction bookkeeping (the grab scripts)
  uint64_t Holding = 0;             // the object this hand holds
  bool Teleporting = false;         // aiming a teleport (the UI pointer steps aside)
  glm::vec3 Velocity{0.0f};         // the grip's, world space, smoothed (for throwing)
  glm::vec3 LastWorld{0.0f};
  bool HasLastWorld = false;
};

struct Overrides { // XRSimulator's: values a test or tool forces, over the keyboard's
  bool Active = false;
  std::array<bool, 2> HandTracked{};                                   // simulated tracked hands
  std::array<std::array<float, (size_t)XRFinger::Count>, 2> Curls{};   // their fingers' curls
  std::array<float, 2> Pinch{};                                        // thumb and a fingertip together
  std::array<XRFinger, 2> PinchFinger{XRFinger::Index, XRFinger::Index}; // (which one)
  XRPose Head;
  std::array<XRPose, 2> Grip, Aim;
  std::array<float, 2> Trigger{}, Squeeze{};
  std::array<CatEngine::Vector2, 2> Stick{};
  std::array<std::array<bool, (size_t)XRButton::Count>, 2> Buttons{};
};

// A named place kept between runs (XRAnchors).
struct Anchor {
  XRPose Pose;              // rig-relative, now (an anchor's follows the room as tracking corrects)
  std::string Uuid;         // the headset's anchor for it, saved there ("" for none)
  bool Located = false;     // a headset anchor has been found and located this session
  bool WantsAnchor = false; // a headset anchor is to be made for it (when the session can)
  bool Querying = false;    // being looked for among the headset's saved anchors
  uint64_t Space = 0;       // (its XrSpace, while the session has it)
};

struct State {
  bool Running = false;    // frames are going to a headset
  bool Focused = false;    // and it has input
  bool Simulated = false;  // no headset: the simulator stands in
  std::string RuntimeName, SystemName;
  uint64_t Rig = 0;        // the XR Rig's object
  uint64_t RigFrame = 0;   // the frame it last updated (a rig that stopped updating has gone)
  XRPose Head;
  std::array<HandState, 2> Hands;
  Overrides Override;
  // Requests from game scripts, done by the rig
  std::array<float, 2> VibrateAmplitude{}, VibrateDuration{};
  // Passthrough: wanted by the game, and how the headset does it (None: it can't, or it's off)
  XRDevice Device = XRDevice::StandardHMD; // (read from the project when the rig starts)
  bool PassthroughWanted = false;
  XRPassthroughMode PassthroughAvailable = XRPassthroughMode::None; // the best the headset has
  XRPassthroughMode Passthrough = XRPassthroughMode::None;          // what's showing now
  // Saved places
  std::map<std::string, Anchor> Anchors;
  XRPersistence Persistence = XRPersistence::None;
  bool AnchorsChanged = false; // (to be written to disk)
  std::vector<Anchor> ErasedAnchors; // (their headset copies to be erased)
  // UI used like a touch screen (XR::SetTouchOnly): the objects at its top.
  std::vector<uint64_t> TouchOnly;
};

inline State &Get() {
  static State s_State;
  return s_State;
}

// The rig's place in the world (poses are relative to it).
inline bool RigTransform(glm::vec3 &position, glm::quat &rotation) {
  const State &s = Get();
  if (!s.Rig)
    return false;
  CatEngine::Object rig(s.Rig);
  const CatEngine::Vector3 p = rig.transform().position(), r = rig.transform().rotation();
  position = V(p);
  rotation = glm::quat(glm::vec3(r.X, r.Y, r.Z));
  return true;
}

inline XRPose ToWorld(const XRPose &pose) {
  glm::vec3 rp;
  glm::quat rq;
  if (!pose.Valid || !RigTransform(rp, rq))
    return pose;
  return MakePose(rp + rq * V(pose.Position), rq * Q(pose.Rotation), true);
}

} // namespace XRDetail
