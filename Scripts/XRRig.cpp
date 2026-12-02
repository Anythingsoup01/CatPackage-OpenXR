#include "XRRig.h"

#define XR_USE_GRAPHICS_API_VULKAN
#include <vulkan/vulkan.h>
#include <openxr/openxr.h>
#include <openxr/openxr_platform.h>

#include <algorithm>
#include <cstring>
#include <string>
#include <utility>
#include <vector>

// ---------------------------------------------------------------------------------------------
// The OpenXR session, run by the XR Rig. Each frame:
//   (frame N's update)    wait for the runtime's frame, begin it, read the poses and input, move the
//                         head and hands, then for each eye: take a swapchain image, render the
//                         scene from the eye into a RenderTexture and have it copied into the image
//   (engine, frame N)     renders and copies, then submits it all
//   (frame N+1's update)  give the images back and end frame N: the runtime shows it
// Without a headset it keeps looking for one. Everything goes through the script core.
// ---------------------------------------------------------------------------------------------

using namespace XRDetail;

namespace {

constexpr int kButtons = (int)XRButton::Count, kTouches = (int)XRTouch::Count;

struct Eye {
  XrSwapchain Swapchain = XR_NULL_HANDLE;
  int32_t Width = 0, Height = 0;
  std::vector<XrSwapchainImageVulkanKHR> Images;
  RenderTexture Target;
  bool Acquired = false;
};

struct HandIO {
  XrPath Path = XR_NULL_PATH;
  XrSpace Grip = XR_NULL_HANDLE, Aim = XR_NULL_HANDLE;
  XrHandTrackerEXT Tracker = XR_NULL_HANDLE;
};

// The instance outlives sessions: it stays while the rig waits for a headset.
struct Session {
  XrInstance Instance = XR_NULL_HANDLE;
  bool HandTrackingExtension = false;
  XrSystemId System = XR_NULL_SYSTEM_ID;
  XrSession Handle = XR_NULL_HANDLE;
  XrSpace AppSpace = XR_NULL_HANDLE, ViewSpace = XR_NULL_HANDLE;
  XrSessionState State = XR_SESSION_STATE_UNKNOWN;
  XrEnvironmentBlendMode BlendMode = XR_ENVIRONMENT_BLEND_MODE_OPAQUE;
  bool Running = false, Lost = false, InstanceLost = false;

  Eye Eyes[2];
  XrView Views[2] = {{XR_TYPE_VIEW}, {XR_TYPE_VIEW}};
  XrCompositionLayerProjectionView LayerViews[2] = {{XR_TYPE_COMPOSITION_LAYER_PROJECTION_VIEW}, {XR_TYPE_COMPOSITION_LAYER_PROJECTION_VIEW}};

  XrActionSet Actions = XR_NULL_HANDLE;
  XrAction GripPose = XR_NULL_HANDLE, AimPose = XR_NULL_HANDLE, Trigger = XR_NULL_HANDLE, Squeeze = XR_NULL_HANDLE,
           Stick = XR_NULL_HANDLE, Haptic = XR_NULL_HANDLE;
  XrAction Buttons[4] = {};  // primary, secondary, menu, thumbstick click
  XrAction Touches[kTouches] = {};
  HandIO Hands[2];
  PFN_xrLocateHandJointsEXT LocateJoints = nullptr;

  bool FramePending = false, Rendered = false;
  XrTime DisplayTime = 0;
};

Session *s_XR = nullptr;
enum class Status { Idle, NoRuntime, NoHeadset, Refused, Connected } s_Status = Status::Idle;
enum class SessionResult { Created, NoHeadset, Refused };

bool Check(XrResult result, const char *what) {
  if (XR_SUCCEEDED(result))
    return true;
  char text[XR_MAX_RESULT_STRING_SIZE] = "";
  if (s_XR && s_XR->Instance)
    xrResultToString(s_XR->Instance, result, text);
  Console::Error("XR: {} failed ({} {})", what, (int)result, text);
  return false;
}

XRPose ToPose(const XrPosef &p, bool valid) {
  return MakePose({p.position.x, p.position.y, p.position.z}, glm::quat(p.orientation.w, p.orientation.x, p.orientation.y, p.orientation.z),
                  valid);
}

XRPose Locate(XrSpace space, XrSpace base, XrTime time) {
  XrSpaceLocation loc{XR_TYPE_SPACE_LOCATION};
  if (!space || XR_FAILED(xrLocateSpace(space, base, time, &loc)))
    return {};
  const bool valid = (loc.locationFlags & XR_SPACE_LOCATION_ORIENTATION_VALID_BIT) && (loc.locationFlags & XR_SPACE_LOCATION_POSITION_VALID_BIT);
  return ToPose(loc.pose, valid);
}

template <typename Fn> Fn Proc(const char *name) {
  PFN_xrVoidFunction fn = nullptr;
  xrGetInstanceProcAddr(s_XR->Instance, name, &fn);
  return reinterpret_cast<Fn>(fn);
}

XrPath Path(const char *path) {
  XrPath out = XR_NULL_PATH;
  xrStringToPath(s_XR->Instance, path, &out);
  return out;
}

// ---- Input actions ----

XrAction MakeAction(XrActionType type, const char *name, const char *label) {
  XrActionCreateInfo info{XR_TYPE_ACTION_CREATE_INFO};
  info.actionType = type;
  std::strncpy(info.actionName, name, XR_MAX_ACTION_NAME_SIZE - 1);
  std::strncpy(info.localizedActionName, label, XR_MAX_LOCALIZED_ACTION_NAME_SIZE - 1);
  XrPath hands[2] = {s_XR->Hands[0].Path, s_XR->Hands[1].Path};
  info.countSubactionPaths = 2;
  info.subactionPaths = hands;
  XrAction action = XR_NULL_HANDLE;
  Check(xrCreateAction(s_XR->Actions, &info, &action), name);
  return action;
}

using Bindings = std::vector<std::pair<XrAction, std::string>>;

// Bindings for one controller type; a runtime without that type just says no.
void Suggest(const char *profile, const Bindings &bindings) {
  std::vector<XrActionSuggestedBinding> list;
  for (const auto &[action, path] : bindings)
    if (action)
      if (const XrPath p = Path(path.c_str()))
        list.push_back({action, p});
  XrInteractionProfileSuggestedBinding info{XR_TYPE_INTERACTION_PROFILE_SUGGESTED_BINDING};
  info.interactionProfile = Path(profile);
  info.suggestedBindings = list.data();
  info.countSuggestedBindings = (uint32_t)list.size();
  xrSuggestInteractionProfileBindings(s_XR->Instance, &info);
}

bool CreateInput() {
  Session &s = *s_XR;
  s.Hands[0].Path = Path("/user/hand/left");
  s.Hands[1].Path = Path("/user/hand/right");
  XrActionSetCreateInfo setInfo{XR_TYPE_ACTION_SET_CREATE_INFO};
  std::strcpy(setInfo.actionSetName, "gameplay");
  std::strcpy(setInfo.localizedActionSetName, "Gameplay");
  if (!Check(xrCreateActionSet(s.Instance, &setInfo, &s.Actions), "creating the input actions"))
    return false;
  s.GripPose = MakeAction(XR_ACTION_TYPE_POSE_INPUT, "grip_pose", "Hand");
  s.AimPose = MakeAction(XR_ACTION_TYPE_POSE_INPUT, "aim_pose", "Pointer");
  s.Trigger = MakeAction(XR_ACTION_TYPE_FLOAT_INPUT, "trigger", "Trigger");
  s.Squeeze = MakeAction(XR_ACTION_TYPE_FLOAT_INPUT, "squeeze", "Grip");
  s.Stick = MakeAction(XR_ACTION_TYPE_VECTOR2F_INPUT, "thumbstick", "Thumbstick");
  s.Buttons[0] = MakeAction(XR_ACTION_TYPE_BOOLEAN_INPUT, "primary", "Primary Button");
  s.Buttons[1] = MakeAction(XR_ACTION_TYPE_BOOLEAN_INPUT, "secondary", "Secondary Button");
  s.Buttons[2] = MakeAction(XR_ACTION_TYPE_BOOLEAN_INPUT, "menu", "Menu");
  s.Buttons[3] = MakeAction(XR_ACTION_TYPE_BOOLEAN_INPUT, "thumbstick_click", "Thumbstick Click");
  s.Touches[(int)XRTouch::Trigger] = MakeAction(XR_ACTION_TYPE_BOOLEAN_INPUT, "trigger_touch", "Trigger Touch");
  s.Touches[(int)XRTouch::Thumbstick] = MakeAction(XR_ACTION_TYPE_BOOLEAN_INPUT, "thumbstick_touch", "Thumbstick Touch");
  s.Touches[(int)XRTouch::Primary] = MakeAction(XR_ACTION_TYPE_BOOLEAN_INPUT, "primary_touch", "Primary Touch");
  s.Touches[(int)XRTouch::Secondary] = MakeAction(XR_ACTION_TYPE_BOOLEAN_INPUT, "secondary_touch", "Secondary Touch");
  s.Haptic = MakeAction(XR_ACTION_TYPE_VIBRATION_OUTPUT, "haptic", "Vibration");

  auto both = [](Bindings &b, XrAction a, const std::string &input) {
    b.push_back({a, "/user/hand/left/" + input});
    b.push_back({a, "/user/hand/right/" + input});
  };
  auto common = [&](Bindings &b) {
    both(b, s.GripPose, "input/grip/pose");
    both(b, s.AimPose, "input/aim/pose");
    both(b, s.Haptic, "output/haptic");
  };
  const XrAction primary = s.Buttons[0], secondary = s.Buttons[1], menu = s.Buttons[2], click = s.Buttons[3];
  const XrAction tTrigger = s.Touches[0], tStick = s.Touches[1], tPrimary = s.Touches[2], tSecondary = s.Touches[3];
  { // the simplest: every runtime has it
    Bindings b;
    common(b);
    both(b, s.Trigger, "input/select/click");
    both(b, menu, "input/menu/click");
    Suggest("/interaction_profiles/khr/simple_controller", b);
  }
  { // Quest / Rift
    Bindings b;
    common(b);
    both(b, s.Trigger, "input/trigger/value");
    both(b, s.Squeeze, "input/squeeze/value");
    both(b, s.Stick, "input/thumbstick");
    both(b, click, "input/thumbstick/click");
    both(b, tTrigger, "input/trigger/touch");
    both(b, tStick, "input/thumbstick/touch");
    b.push_back({primary, "/user/hand/left/input/x/click"});
    b.push_back({secondary, "/user/hand/left/input/y/click"});
    b.push_back({tPrimary, "/user/hand/left/input/x/touch"});
    b.push_back({tSecondary, "/user/hand/left/input/y/touch"});
    b.push_back({primary, "/user/hand/right/input/a/click"});
    b.push_back({secondary, "/user/hand/right/input/b/click"});
    b.push_back({tPrimary, "/user/hand/right/input/a/touch"});
    b.push_back({tSecondary, "/user/hand/right/input/b/touch"});
    b.push_back({menu, "/user/hand/left/input/menu/click"});
    Suggest("/interaction_profiles/oculus/touch_controller", b);
  }
  { // Valve Index
    Bindings b;
    common(b);
    both(b, s.Trigger, "input/trigger/value");
    both(b, s.Squeeze, "input/squeeze/value");
    both(b, s.Stick, "input/thumbstick");
    both(b, click, "input/thumbstick/click");
    both(b, tTrigger, "input/trigger/touch");
    both(b, tStick, "input/thumbstick/touch");
    both(b, primary, "input/a/click");
    both(b, secondary, "input/b/click");
    both(b, tPrimary, "input/a/touch");
    both(b, tSecondary, "input/b/touch");
    both(b, menu, "input/system/click");
    Suggest("/interaction_profiles/valve/index_controller", b);
  }
  { // HTC Vive wands
    Bindings b;
    common(b);
    both(b, s.Trigger, "input/trigger/value");
    both(b, s.Squeeze, "input/squeeze/click");
    both(b, s.Stick, "input/trackpad");
    both(b, click, "input/trackpad/click");
    both(b, tStick, "input/trackpad/touch");
    both(b, menu, "input/menu/click");
    Suggest("/interaction_profiles/htc/vive_controller", b);
  }
  { // Windows Mixed Reality
    Bindings b;
    common(b);
    both(b, s.Trigger, "input/trigger/value");
    both(b, s.Squeeze, "input/squeeze/click");
    both(b, s.Stick, "input/thumbstick");
    both(b, click, "input/thumbstick/click");
    both(b, menu, "input/menu/click");
    Suggest("/interaction_profiles/microsoft/motion_controller", b);
  }

  XrSessionActionSetsAttachInfo attach{XR_TYPE_SESSION_ACTION_SETS_ATTACH_INFO};
  attach.countActionSets = 1;
  attach.actionSets = &s.Actions;
  if (!Check(xrAttachSessionActionSets(s.Handle, &attach), "attaching the input actions"))
    return false;
  for (HandIO &h : s.Hands)
    for (auto [action, space] : {std::pair{s.GripPose, &h.Grip}, std::pair{s.AimPose, &h.Aim}}) {
      XrActionSpaceCreateInfo info{XR_TYPE_ACTION_SPACE_CREATE_INFO};
      info.action = action;
      info.subactionPath = h.Path;
      info.poseInActionSpace.orientation.w = 1.0f;
      xrCreateActionSpace(s.Handle, &info, space);
    }
  return true;
}

void UpdateProfiles() {
  Session &s = *s_XR;
  for (int h = 0; h < 2; ++h) {
    XrInteractionProfileState state{XR_TYPE_INTERACTION_PROFILE_STATE};
    std::string name;
    if (XR_SUCCEEDED(xrGetCurrentInteractionProfile(s.Handle, s.Hands[h].Path, &state)) && state.interactionProfile) {
      char text[XR_MAX_PATH_LENGTH] = "";
      uint32_t length = 0;
      xrPathToString(s.Instance, state.interactionProfile, XR_MAX_PATH_LENGTH, &length, text);
      name = text;
    }
    Get().Hands[h].Profile = name;
  }
}

// Presses with hysteresis: firmly in to press, well out to let go.
void Threshold(bool &button, float value) { button = button ? value > 0.45f : value > 0.7f; }

void ReadControllers() {
  Session &s = *s_XR;
  State &st = Get();
  const bool focused = s.State == XR_SESSION_STATE_FOCUSED;
  if (focused) {
    XrActiveActionSet active{s.Actions, XR_NULL_PATH};
    XrActionsSyncInfo sync{XR_TYPE_ACTIONS_SYNC_INFO};
    sync.countActiveActionSets = 1;
    sync.activeActionSets = &active;
    xrSyncActions(s.Handle, &sync);
  }
  for (int h = 0; h < 2; ++h) {
    HandState &hand = st.Hands[h];
    XrActionStateGetInfo get{XR_TYPE_ACTION_STATE_GET_INFO};
    get.subactionPath = s.Hands[h].Path;
    XrActionStatePose pose{XR_TYPE_ACTION_STATE_POSE};
    get.action = s.GripPose;
    const bool active = focused && XR_SUCCEEDED(xrGetActionStatePose(s.Handle, &get, &pose)) && pose.isActive;
    hand.Source = active ? XRInputSource::Controller : XRInputSource::None;
    hand.Grip = active ? Locate(s.Hands[h].Grip, s.AppSpace, s.DisplayTime) : XRPose{};
    hand.Aim = active ? Locate(s.Hands[h].Aim, s.AppSpace, s.DisplayTime) : XRPose{};
    auto readFloat = [&](XrAction action) {
      XrActionStateFloat state{XR_TYPE_ACTION_STATE_FLOAT};
      get.action = action;
      return active && XR_SUCCEEDED(xrGetActionStateFloat(s.Handle, &get, &state)) && state.isActive ? state.currentState : 0.0f;
    };
    auto readBool = [&](XrAction action) {
      XrActionStateBoolean state{XR_TYPE_ACTION_STATE_BOOLEAN};
      get.action = action;
      return active && action && XR_SUCCEEDED(xrGetActionStateBoolean(s.Handle, &get, &state)) && state.isActive && state.currentState;
    };
    hand.Trigger = readFloat(s.Trigger);
    hand.Squeeze = readFloat(s.Squeeze);
    XrActionStateVector2f stick{XR_TYPE_ACTION_STATE_VECTOR2F};
    get.action = s.Stick;
    hand.Stick = active && XR_SUCCEEDED(xrGetActionStateVector2f(s.Handle, &get, &stick)) && stick.isActive
                     ? Vector2(stick.currentState.x, stick.currentState.y)
                     : Vector2(0.0f, 0.0f);
    for (int b = 0; b < 4; ++b)
      hand.Buttons[b] = readBool(s.Buttons[b]);
    Threshold(hand.Buttons[(int)XRButton::Trigger], hand.Trigger);
    Threshold(hand.Buttons[(int)XRButton::Grip], hand.Squeeze);
    for (int t = 0; t < kTouches; ++t)
      hand.Touches[t] = readBool(s.Touches[t]);
  }
}

// ---- Hand tracking ----

void ReadHands() {
  Session &s = *s_XR;
  State &st = Get();
  for (int h = 0; h < 2; ++h) {
    HandState &hand = st.Hands[h];
    hand.Tracked = false;
    if (!s.Hands[h].Tracker || !s.LocateJoints)
      continue;
    XrHandJointLocationEXT joints[XR_HAND_JOINT_COUNT_EXT];
    XrHandJointLocationsEXT locations{XR_TYPE_HAND_JOINT_LOCATIONS_EXT};
    locations.jointCount = XR_HAND_JOINT_COUNT_EXT;
    locations.jointLocations = joints;
    XrHandJointsLocateInfoEXT info{XR_TYPE_HAND_JOINTS_LOCATE_INFO_EXT};
    info.baseSpace = s.AppSpace;
    info.time = s.DisplayTime;
    if (XR_FAILED(s.LocateJoints(s.Hands[h].Tracker, &info, &locations)) || !locations.isActive)
      continue;
    hand.Tracked = true;
    for (int j = 0; j < XR_HAND_JOINT_COUNT_EXT; ++j) {
      const bool valid = (joints[j].locationFlags & XR_SPACE_LOCATION_POSITION_VALID_BIT) != 0;
      hand.Joints[j] = ToPose(joints[j].pose, valid);
      hand.Radii[j] = joints[j].radius;
    }
  }
}

// ---- Fingers ----

// A hand's joints made from finger curls (0 straight .. 1 curled: thumb, index, middle, ring,
// little), around a palm pose: the simulator's tracked hands, and hands posed by controllers.
// OpenXR's conventions: each joint's -Z along its bone toward the fingertip, +Y the back of the hand.
void SynthesizeJoints(HandState &hand, int h, const XRPose &palm, const std::array<float, 5> &curls, float pinch = 0.0f,
                      XRFinger pinchFinger = XRFinger::Index) {
  const glm::vec3 p = V(palm.Position);
  const glm::quat q = Q(palm.Rotation);
  const float sx = h == 1 ? -1.0f : 1.0f; // (the thumb's side: left on a right hand, palm down)
  auto put = [&](XRHandJoint j, const glm::vec3 &local, const glm::vec3 &dir, float radius) {
    const glm::quat look = glm::quatLookAt(glm::normalize(q * dir), q * glm::vec3(0, 1, 0));
    hand.Joints[(int)j] = MakePose(p + q * local, look, palm.Valid);
    hand.Radii[(int)j] = radius;
  };
  put(XRHandJoint::Palm, {0, 0, 0}, {0, 0, -1}, 0.02f);
  put(XRHandJoint::Wrist, {0, 0, 0.07f}, {0, 0, -1}, 0.02f);
  // Index to little: a bend at each of the three knuckles.
  const float x[4] = {0.026f, 0.008f, -0.009f, -0.025f};
  const float lengths[4][3] = {{0.040f, 0.025f, 0.020f}, {0.045f, 0.028f, 0.021f}, {0.042f, 0.026f, 0.020f}, {0.033f, 0.020f, 0.018f}};
  const float bends[3] = {glm::radians(90.0f), glm::radians(100.0f), glm::radians(70.0f)};
  for (int f = 0; f < 4; ++f) {
    const int base = (int)XRHandJoint::IndexMetacarpal + f * 5;
    const float curl = std::clamp(curls[f + 1], 0.0f, 1.0f);
    glm::vec3 at(sx * x[f], 0.0f, f == 3 ? -0.03f : -0.035f), dir(0, 0, -1);
    put((XRHandJoint)base, {sx * x[f], 0.0f, 0.04f}, {0, 0, -1}, 0.011f);
    for (int k = 0; k < 4; ++k) { // proximal, intermediate, distal, tip
      if (k < 3)
        dir = glm::angleAxis(-bends[k] * curl, glm::vec3(1, 0, 0)) * dir; // (toward the palm)
      put((XRHandJoint)(base + 1 + k), at, dir, 0.009f - k * 0.0012f);
      if (k < 3)
        at += dir * lengths[f][k];
    }
  }
  // The thumb: out and forward from the palm's side, curling across it.
  const float thumb = std::clamp(curls[0], 0.0f, 1.0f);
  glm::vec3 at(sx * 0.022f, -0.01f, 0.03f), dir = glm::normalize(glm::vec3(sx * 0.75f, -0.2f, -0.65f));
  const float thumbLengths[3] = {0.035f, 0.032f, 0.025f}, thumbBends[3] = {glm::radians(20.0f), glm::radians(50.0f), glm::radians(70.0f)};
  for (int k = 0; k < 4; ++k) { // metacarpal, proximal, distal, tip
    if (k < 3)
      dir = glm::angleAxis(sx * thumbBends[k] * thumb, glm::vec3(0, 1, 0)) * dir;
    put((XRHandJoint)((int)XRHandJoint::ThumbMetacarpal + k), at, dir, 0.011f - k * 0.0015f);
    if (k < 3)
      at += dir * thumbLengths[k];
  }
  // A pinch: the thumb's and the finger's last joints drawn to where their tips meet.
  if (pinch > 0.0f && pinchFinger != XRFinger::Thumb && pinchFinger != XRFinger::Count) {
    const int base = (int)XRHandJoint::IndexMetacarpal + ((int)pinchFinger - 1) * 5;
    auto pos = [&](int j) { return V(hand.Joints[j].Position); };
    const int thumbTip = (int)XRHandJoint::ThumbTip, fingerTip = base + 4;
    const glm::vec3 meet = (pos(thumbTip) + pos(fingerTip)) * 0.5f;
    const glm::vec3 toThumb = meet - pos(thumbTip), toFinger = meet - pos(fingerTip);
    auto move = [&](int j, const glm::vec3 &by) { hand.Joints[j].Position = V(pos(j) + by); };
    const float w = std::clamp(pinch, 0.0f, 1.0f);
    move(thumbTip - 1, toThumb * 0.5f * w);
    move(thumbTip, toThumb * w);
    move(base + 2, toFinger * 0.25f * w);
    move(base + 3, toFinger * 0.6f * w);
    move(fingerTip, toFinger * w);
  }
  hand.HasJoints = true;
}

// From the joints: how curled each finger is, how close the thumb is to each fingertip, and the
// hand's shape (a gesture changes once the new shape has held for a few frames).
void ReadFingers(HandState &hand) {
  auto at = [&](int j) { return V(hand.Joints[j].Position); };
  auto bend = [&](int a, int b, int c) {
    const glm::vec3 u = at(b) - at(a), v = at(c) - at(b);
    const float lu = glm::length(u), lv = glm::length(v);
    return lu > 1e-5f && lv > 1e-5f ? std::acos(std::clamp(glm::dot(u, v) / (lu * lv), -1.0f, 1.0f)) : 0.0f;
  };
  const int thumb = (int)XRHandJoint::ThumbMetacarpal;
  hand.Curl[0] = std::clamp((bend(thumb, thumb + 1, thumb + 2) + bend(thumb + 1, thumb + 2, thumb + 3)) / glm::radians(120.0f), 0.0f, 1.0f);
  for (int f = 0; f < 4; ++f) {
    const int base = (int)XRHandJoint::IndexMetacarpal + f * 5;
    const float total = bend(base, base + 1, base + 2) + bend(base + 1, base + 2, base + 3) + bend(base + 2, base + 3, base + 4);
    hand.Curl[f + 1] = std::clamp(total / glm::radians(260.0f), 0.0f, 1.0f);
    const float gap = glm::distance(at((int)XRHandJoint::ThumbTip), at(base + 4));
    hand.FingerPinch[f + 1] = std::clamp((0.05f - gap) / (0.05f - 0.015f), 0.0f, 1.0f);
  }
  hand.FingerPinch[0] = 0.0f;
  hand.Pinch = hand.FingerPinch[1];
  hand.PreviousPinchDown = hand.PinchDown;
  for (int f = 1; f < 5; ++f) // (held from 0.8 until it drops under 0.6: no flicker at the edge)
    hand.PinchDown[f] = hand.FingerPinch[f] > (hand.PinchDown[f] ? 0.6f : 0.8f);
  // (the least curled of the four: pointing or a peace sign isn't a grab)
  hand.Fist = std::min({hand.Curl[1], hand.Curl[2], hand.Curl[3], hand.Curl[4]});

  auto straight = [&](int f) { return hand.Curl[f] < 0.35f; };
  auto curled = [&](int f) { return hand.Curl[f] > 0.6f; };
  const bool fourCurled = curled(1) && curled(2) && curled(3) && curled(4);
  const glm::vec3 thumbDir = at(thumb + 3) - at(thumb + 1);
  const bool thumbUp = glm::length(thumbDir) > 1e-4f && glm::normalize(thumbDir).y > 0.6f;
  int pinched = 0; // (the closest fingertip the thumb is on)
  for (int f = 1; f < 5; ++f)
    if (hand.FingerPinch[f] > 0.8f && (pinched == 0 || hand.FingerPinch[f] > hand.FingerPinch[pinched]))
      pinched = f;
  XRGesture now = XRGesture::None;
  if (pinched == 1)
    now = straight(2) && straight(3) && straight(4) ? XRGesture::OK : XRGesture::Pinch;
  else if (pinched == 2)
    now = XRGesture::MiddlePinch;
  else if (pinched == 3)
    now = XRGesture::RingPinch;
  else if (pinched == 4)
    now = XRGesture::LittlePinch;
  else if (fourCurled)
    now = straight(0) && thumbUp ? XRGesture::ThumbsUp : XRGesture::Fist;
  else if (straight(1) && curled(2) && curled(3) && curled(4))
    now = straight(0) ? XRGesture::Gun : XRGesture::Point;
  else if (straight(1) && straight(2) && curled(3) && curled(4))
    now = XRGesture::Peace;
  else if (straight(1) && straight(2) && straight(3) && curled(4))
    now = XRGesture::Three;
  else if (straight(1) && curled(2) && curled(3) && straight(4))
    now = XRGesture::Horns;
  else if (straight(0) && curled(1) && curled(2) && curled(3) && straight(4))
    now = XRGesture::CallMe;
  else if (straight(1) && straight(2) && straight(3) && straight(4))
    now = straight(0) ? XRGesture::Open : curled(0) ? XRGesture::Four : XRGesture::None;
  hand.PreviousGesture = hand.Gesture;
  if (now == hand.Gesture) {
    hand.CandidateFrames = 0;
  } else if (now == hand.Candidate) {
    if (++hand.CandidateFrames >= 3)
      hand.Gesture = now, hand.CandidateFrames = 0;
  } else {
    hand.Candidate = now;
    hand.CandidateFrames = 1;
  }
}

// What a tracked hand does, as controller input: pinch as the trigger, a fist as the grip, the
// palm as the grip pose, a ray from the shoulder through the pinch as the aim.
void HandAsController(HandState &hand, int h) {
  State &st = Get();
  auto at = [&](XRHandJoint j) { return V(hand.Joints[(int)j].Position); };
  hand.Grip = hand.Joints[(int)XRHandJoint::Palm];
  const glm::vec3 head = V(st.Head.Position);
  const glm::quat yaw = glm::angleAxis(glm::eulerAngles(Q(st.Head.Rotation)).y, glm::vec3(0, 1, 0));
  const glm::vec3 shoulder = head + yaw * glm::vec3(h == 0 ? -0.18f : 0.18f, -0.15f, 0.0f);
  const glm::vec3 through = (at(XRHandJoint::IndexProximal) + at(XRHandJoint::ThumbProximal)) * 0.5f;
  const glm::vec3 forward = glm::normalize(through - shoulder);
  hand.Aim = MakePose(through, glm::quatLookAt(forward, glm::vec3(0, 1, 0)), hand.Joints[(int)XRHandJoint::Palm].Valid);
  hand.Trigger = hand.Pinch;
  hand.Squeeze = hand.Fist;
  Threshold(hand.Buttons[(int)XRButton::Trigger], hand.Trigger);
  Threshold(hand.Buttons[(int)XRButton::Grip], hand.Squeeze);
}

// Each hand after its input is read: tracked fingers drive it; a controller can pose a hand model.
void UpdateHands(bool modelsWithControllers) {
  State &st = Get();
  for (int h = 0; h < 2; ++h) {
    HandState &hand = st.Hands[h];
    hand.HasJoints = hand.Tracked;
    if (hand.Tracked) {
      ReadFingers(hand);
      if (hand.Source != XRInputSource::Controller) {
        hand.Source = XRInputSource::HandTracking;
        HandAsController(hand, h);
      }
    } else if (modelsWithControllers && hand.Grip.Valid &&
               (hand.Source == XRInputSource::Controller || hand.Source == XRInputSource::Simulated)) {
      // The fingers where the buttons say: index on the trigger, the rest on the grip.
      const bool thumbDown = hand.Touches[(int)XRTouch::Thumbstick] || hand.Touches[(int)XRTouch::Primary] ||
                             hand.Touches[(int)XRTouch::Secondary] || hand.Buttons[(int)XRButton::Primary];
      SynthesizeJoints(hand, h, hand.Grip, {thumbDown ? 0.7f : 0.15f, hand.Trigger, hand.Squeeze, hand.Squeeze, hand.Squeeze});
      ReadFingers(hand);
    } else {
      hand.Gesture = hand.PreviousGesture = XRGesture::None;
      hand.PinchDown = hand.PreviousPinchDown = {};
    }
  }
}

// ---- Frames ----

// Frame N, after the engine submitted it: the images back to the runtime, and the frame shown.
void EndPendingFrame() {
  Session &s = *s_XR;
  if (!s.FramePending)
    return;
  bool all = s.Rendered;
  for (Eye &eye : s.Eyes)
    if (eye.Acquired) {
      XrSwapchainImageReleaseInfo release{XR_TYPE_SWAPCHAIN_IMAGE_RELEASE_INFO};
      xrReleaseSwapchainImage(eye.Swapchain, &release);
      eye.Acquired = false;
    } else {
      all = false;
    }
  XrCompositionLayerProjection layer{XR_TYPE_COMPOSITION_LAYER_PROJECTION};
  layer.space = s.AppSpace;
  layer.viewCount = 2;
  layer.views = s.LayerViews;
  const XrCompositionLayerBaseHeader *layers[] = {(const XrCompositionLayerBaseHeader *)&layer};
  XrFrameEndInfo end{XR_TYPE_FRAME_END_INFO};
  end.displayTime = s.DisplayTime;
  end.environmentBlendMode = s.BlendMode;
  end.layerCount = all ? 1 : 0;
  end.layers = all ? layers : nullptr;
  xrEndFrame(s.Handle, &end);
  s.FramePending = false;
  s.Rendered = false;
}

void PollEvents() {
  Session &s = *s_XR;
  XrEventDataBuffer event{XR_TYPE_EVENT_DATA_BUFFER};
  while (xrPollEvent(s.Instance, &event) == XR_SUCCESS) {
    if (event.type == XR_TYPE_EVENT_DATA_SESSION_STATE_CHANGED && s.Handle) {
      s.State = reinterpret_cast<const XrEventDataSessionStateChanged *>(&event)->state;
      if (s.State == XR_SESSION_STATE_READY) {
        XrSessionBeginInfo begin{XR_TYPE_SESSION_BEGIN_INFO};
        begin.primaryViewConfigurationType = XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO;
        s.Running = Check(xrBeginSession(s.Handle, &begin), "starting the session");
        if (s.Running)
          Console::Log("XR: running on {}", Get().SystemName);
      } else if (s.State == XR_SESSION_STATE_STOPPING) {
        xrEndSession(s.Handle);
        s.Running = false;
      } else if (s.State == XR_SESSION_STATE_EXITING || s.State == XR_SESSION_STATE_LOSS_PENDING) {
        s.Running = false;
        s.Lost = true;
      }
    } else if (event.type == XR_TYPE_EVENT_DATA_INTERACTION_PROFILE_CHANGED && s.Handle) {
      UpdateProfiles();
    } else if (event.type == XR_TYPE_EVENT_DATA_INSTANCE_LOSS_PENDING) {
      s.Running = false;
      s.Lost = s.InstanceLost = true;
    }
    event = {XR_TYPE_EVENT_DATA_BUFFER};
  }
}

// ---- Setting up and tearing down ----

void DestroySession() {
  Session &s = *s_XR;
  // The engine may have recorded copies into the eyes' images this frame (not yet run): they run
  // now, before the images go back to the runtime, or the GPU would write into freed images.
  if (s.Handle)
    Graphics::Finish();
  if (s.FramePending && s.Handle)
    EndPendingFrame();
  s.FramePending = false;
  for (Eye &eye : s.Eyes) {
    eye.Target.Release();
    if (eye.Swapchain)
      xrDestroySwapchain(eye.Swapchain);
    eye = {};
  }
  auto destroyTracker = s.HandTrackingExtension ? Proc<PFN_xrDestroyHandTrackerEXT>("xrDestroyHandTrackerEXT") : nullptr;
  for (HandIO &h : s.Hands) {
    if (h.Grip)
      xrDestroySpace(h.Grip);
    if (h.Aim)
      xrDestroySpace(h.Aim);
    if (h.Tracker && destroyTracker)
      destroyTracker(h.Tracker);
    h = {};
  }
  if (s.Actions)
    xrDestroyActionSet(s.Actions); // (and its actions)
  if (s.ViewSpace)
    xrDestroySpace(s.ViewSpace);
  if (s.AppSpace)
    xrDestroySpace(s.AppSpace);
  if (s.Handle)
    xrDestroySession(s.Handle);
  s.Actions = XR_NULL_HANDLE;
  s.ViewSpace = s.AppSpace = XR_NULL_HANDLE;
  s.Handle = XR_NULL_HANDLE;
  s.System = XR_NULL_SYSTEM_ID;
  s.State = XR_SESSION_STATE_UNKNOWN;
  s.Running = s.Lost = false;
  State &st = Get();
  st.Running = st.Focused = false;
  for (HandState &h : st.Hands)
    h.Source = XRInputSource::None, h.Tracked = false, h.Profile.clear();
}

void DestroyAll() {
  if (!s_XR)
    return;
  DestroySession();
  if (s_XR->Instance)
    xrDestroyInstance(s_XR->Instance);
  delete s_XR;
  s_XR = nullptr;
}

// The runtime (once): an instance, with hand tracking when it has it.
bool CreateInstance() {
  Session &s = *s_XR;
  uint32_t count = 0;
  if (XR_FAILED(xrEnumerateInstanceExtensionProperties(nullptr, 0, &count, nullptr)))
    return false;
  std::vector<XrExtensionProperties> extensions(count, {XR_TYPE_EXTENSION_PROPERTIES});
  xrEnumerateInstanceExtensionProperties(nullptr, count, &count, extensions.data());
  auto has = [&](const char *name) {
    return std::any_of(extensions.begin(), extensions.end(), [&](const auto &e) { return std::strcmp(e.extensionName, name) == 0; });
  };
  if (!has(XR_KHR_VULKAN_ENABLE_EXTENSION_NAME)) {
    Console::Error("XR: the OpenXR runtime has no Vulkan support.");
    return false;
  }
  std::vector<const char *> enabled = {XR_KHR_VULKAN_ENABLE_EXTENSION_NAME};
  s.HandTrackingExtension = has(XR_EXT_HAND_TRACKING_EXTENSION_NAME);
  if (s.HandTrackingExtension)
    enabled.push_back(XR_EXT_HAND_TRACKING_EXTENSION_NAME);

  XrInstanceCreateInfo create{XR_TYPE_INSTANCE_CREATE_INFO};
  std::strncpy(create.applicationInfo.applicationName, Application::GetProductName().c_str(), XR_MAX_APPLICATION_NAME_SIZE - 1);
  if (!create.applicationInfo.applicationName[0])
    std::strcpy(create.applicationInfo.applicationName, "CatEngine Game");
  std::strcpy(create.applicationInfo.engineName, "CatEngine");
  create.applicationInfo.apiVersion = XR_MAKE_VERSION(1, 0, 0);
  create.enabledExtensionCount = (uint32_t)enabled.size();
  create.enabledExtensionNames = enabled.data();
  if (XR_FAILED(xrCreateInstance(&create, &s.Instance)))
    return false;
  XrInstanceProperties props{XR_TYPE_INSTANCE_PROPERTIES};
  xrGetInstanceProperties(s.Instance, &props);
  Get().RuntimeName = props.runtimeName;
  return true;
}

// A headset, if there is one now: the session, its spaces, swapchains, input and hand trackers.
SessionResult CreateSession(const XRRig &rig) {
  Session &s = *s_XR;
  State &st = Get();
  VulkanHandles vk;
  Graphics::GetVulkanHandles(vk);

  XrSystemGetInfo systemInfo{XR_TYPE_SYSTEM_GET_INFO};
  systemInfo.formFactor = XR_FORM_FACTOR_HEAD_MOUNTED_DISPLAY;
  if (XR_FAILED(xrGetSystem(s.Instance, &systemInfo, &s.System)))
    return SessionResult::NoHeadset; // (no headset yet: asked again later)
  XrSystemHandTrackingPropertiesEXT handProps{XR_TYPE_SYSTEM_HAND_TRACKING_PROPERTIES_EXT};
  XrSystemProperties system{XR_TYPE_SYSTEM_PROPERTIES};
  if (s.HandTrackingExtension)
    system.next = &handProps;
  xrGetSystemProperties(s.Instance, s.System, &system);
  st.SystemName = system.systemName;

  // Vulkan: the runtime must be asked what it needs before a session, and should use our GPU.
  auto getRequirements = Proc<PFN_xrGetVulkanGraphicsRequirementsKHR>("xrGetVulkanGraphicsRequirementsKHR");
  auto getDevice = Proc<PFN_xrGetVulkanGraphicsDeviceKHR>("xrGetVulkanGraphicsDeviceKHR");
  XrGraphicsRequirementsVulkanKHR requirements{XR_TYPE_GRAPHICS_REQUIREMENTS_VULKAN_KHR};
  if (!getRequirements || !Check(getRequirements(s.Instance, s.System, &requirements), "reading the runtime's Vulkan needs"))
    return SessionResult::Refused;
  VkPhysicalDevice wanted = VK_NULL_HANDLE;
  const XrResult device = getDevice ? getDevice(s.Instance, s.System, (VkInstance)vk.Instance, &wanted) : XR_ERROR_FUNCTION_UNSUPPORTED;
  if (XR_FAILED(device))
    Console::Warning("XR: the runtime couldn't say which GPU it wants ({}): the engine's Vulkan may lack what it needs.", (int)device);
  else if (wanted != (VkPhysicalDevice)vk.PhysicalDevice)
    Console::Warning("XR: the runtime wants a different GPU than the engine is using; the headset may stay dark.");

  XrGraphicsBindingVulkanKHR binding{XR_TYPE_GRAPHICS_BINDING_VULKAN_KHR};
  binding.instance = (VkInstance)vk.Instance;
  binding.physicalDevice = (VkPhysicalDevice)vk.PhysicalDevice;
  binding.device = (VkDevice)vk.Device;
  binding.queueFamilyIndex = vk.QueueFamilyIndex;
  binding.queueIndex = vk.QueueIndex;
  XrSessionCreateInfo sessionInfo{XR_TYPE_SESSION_CREATE_INFO};
  sessionInfo.next = &binding;
  sessionInfo.systemId = s.System;
  const XrResult created = xrCreateSession(s.Instance, &sessionInfo, &s.Handle);
  if (XR_FAILED(created)) {
    char text[XR_MAX_RESULT_STRING_SIZE] = "";
    xrResultToString(s.Instance, created, text);
    Console::Error("XR: {} refused the session ({}). {}", st.RuntimeName, text,
                   created == XR_ERROR_VALIDATION_FAILURE ? "The engine's Vulkan device lacks what the runtime needs: update CatEngine (script API 4 or later)."
                                                          : "Restarting the runtime (SteamVR...) may help.");
    s.Handle = XR_NULL_HANDLE;
    return SessionResult::Refused;
  }

  // Spaces: the floor (or the head's start) as the rig's origin, and the head.
  uint32_t spaceCount = 0;
  xrEnumerateReferenceSpaces(s.Handle, 0, &spaceCount, nullptr);
  std::vector<XrReferenceSpaceType> spaces(spaceCount);
  xrEnumerateReferenceSpaces(s.Handle, spaceCount, &spaceCount, spaces.data());
  const bool hasStage = std::find(spaces.begin(), spaces.end(), XR_REFERENCE_SPACE_TYPE_STAGE) != spaces.end();
  XrReferenceSpaceCreateInfo spaceInfo{XR_TYPE_REFERENCE_SPACE_CREATE_INFO};
  spaceInfo.poseInReferenceSpace.orientation.w = 1.0f;
  spaceInfo.referenceSpaceType = rig.StandingSpace && hasStage ? XR_REFERENCE_SPACE_TYPE_STAGE : XR_REFERENCE_SPACE_TYPE_LOCAL;
  if (!Check(xrCreateReferenceSpace(s.Handle, &spaceInfo, &s.AppSpace), "creating the play space"))
    return SessionResult::Refused;
  spaceInfo.referenceSpaceType = XR_REFERENCE_SPACE_TYPE_VIEW;
  xrCreateReferenceSpace(s.Handle, &spaceInfo, &s.ViewSpace);

  uint32_t blendCount = 0;
  xrEnumerateEnvironmentBlendModes(s.Instance, s.System, XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO, 0, &blendCount, nullptr);
  std::vector<XrEnvironmentBlendMode> blends(blendCount);
  xrEnumerateEnvironmentBlendModes(s.Instance, s.System, XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO, blendCount, &blendCount, blends.data());
  if (!blends.empty())
    s.BlendMode = blends.front();

  // Each eye: a swapchain from the runtime, and a texture the scene renders into.
  uint32_t viewCount = 0;
  xrEnumerateViewConfigurationViews(s.Instance, s.System, XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO, 0, &viewCount, nullptr);
  std::vector<XrViewConfigurationView> configs(viewCount, {XR_TYPE_VIEW_CONFIGURATION_VIEW});
  xrEnumerateViewConfigurationViews(s.Instance, s.System, XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO, viewCount, &viewCount, configs.data());
  if (viewCount != 2) {
    Console::Error("XR: expected two eyes, the headset has {} views.", viewCount);
    return SessionResult::Refused;
  }
  uint32_t formatCount = 0;
  xrEnumerateSwapchainFormats(s.Handle, 0, &formatCount, nullptr);
  std::vector<int64_t> formats(formatCount);
  xrEnumerateSwapchainFormats(s.Handle, formatCount, &formatCount, formats.data());
  int64_t format = formats.empty() ? VK_FORMAT_R8G8B8A8_SRGB : formats.front();
  for (int64_t preferred : {(int64_t)VK_FORMAT_R8G8B8A8_SRGB, (int64_t)VK_FORMAT_B8G8R8A8_SRGB, (int64_t)VK_FORMAT_R8G8B8A8_UNORM,
                            (int64_t)VK_FORMAT_B8G8R8A8_UNORM})
    if (std::find(formats.begin(), formats.end(), preferred) != formats.end()) {
      format = preferred;
      break;
    }
  const float scale = std::clamp(rig.ResolutionScale, 0.25f, 2.0f);
  for (int e = 0; e < 2; ++e) {
    Eye &eye = s.Eyes[e];
    eye.Width = std::max(16, (int)(configs[e].recommendedImageRectWidth * scale));
    eye.Height = std::max(16, (int)(configs[e].recommendedImageRectHeight * scale));
    XrSwapchainCreateInfo info{XR_TYPE_SWAPCHAIN_CREATE_INFO};
    info.usageFlags = XR_SWAPCHAIN_USAGE_COLOR_ATTACHMENT_BIT | XR_SWAPCHAIN_USAGE_TRANSFER_DST_BIT;
    info.format = format;
    info.sampleCount = 1;
    info.width = (uint32_t)eye.Width;
    info.height = (uint32_t)eye.Height;
    info.faceCount = info.arraySize = info.mipCount = 1;
    if (!Check(xrCreateSwapchain(s.Handle, &info, &eye.Swapchain), "creating an eye's swapchain"))
      return SessionResult::Refused;
    uint32_t imageCount = 0;
    xrEnumerateSwapchainImages(eye.Swapchain, 0, &imageCount, nullptr);
    eye.Images.assign(imageCount, {XR_TYPE_SWAPCHAIN_IMAGE_VULKAN_KHR});
    xrEnumerateSwapchainImages(eye.Swapchain, imageCount, &imageCount, (XrSwapchainImageBaseHeader *)eye.Images.data());
    eye.Target = RenderTexture::Create((uint32_t)eye.Width, (uint32_t)eye.Height);
    if (!eye.Target) {
      Console::Error("XR: couldn't make a {}x{} render texture.", eye.Width, eye.Height);
      return SessionResult::Refused;
    }
  }
  if (!CreateInput())
    return SessionResult::Refused;

  // Hand tracking, where the headset does it.
  if (rig.HandTracking && s.HandTrackingExtension && handProps.supportsHandTracking) {
    auto createTracker = Proc<PFN_xrCreateHandTrackerEXT>("xrCreateHandTrackerEXT");
    s.LocateJoints = Proc<PFN_xrLocateHandJointsEXT>("xrLocateHandJointsEXT");
    for (int h = 0; h < 2 && createTracker; ++h) {
      XrHandTrackerCreateInfoEXT info{XR_TYPE_HAND_TRACKER_CREATE_INFO_EXT};
      info.hand = h == 0 ? XR_HAND_LEFT_EXT : XR_HAND_RIGHT_EXT;
      info.handJointSet = XR_HAND_JOINT_SET_DEFAULT_EXT;
      createTracker(s.Handle, &info, &s.Hands[h].Tracker);
    }
  }
  Console::Log("XR: {} on {} ({}x{} per eye{}). Put the headset on.", st.SystemName, st.RuntimeName, s.Eyes[0].Width, s.Eyes[0].Height,
               s.Hands[0].Tracker ? ", hand tracking" : "");
  return SessionResult::Created;
}

// Looks for the runtime and a headset (called every couple of seconds while there's no session).
void Connect(const XRRig &rig) {
  if (Graphics::GetAPI() != GraphicsAPI::Vulkan) {
    if (s_Status != Status::NoRuntime)
      Console::Error("XR: OpenXR needs the Vulkan renderer (Settings > Graphics).");
    s_Status = Status::NoRuntime;
    return;
  }
  if (!s_XR)
    s_XR = new Session();
  if (!s_XR->Instance && !CreateInstance()) {
    if (s_Status != Status::NoRuntime)
      Console::Warning("XR: no OpenXR runtime (SteamVR, Monado, WiVRn...): playing without a headset.");
    s_Status = Status::NoRuntime;
    return;
  }
  const SessionResult result = CreateSession(rig);
  if (result != SessionResult::Created) {
    DestroySession();
    const Status status = result == SessionResult::NoHeadset ? Status::NoHeadset : Status::Refused;
    if (status == Status::NoHeadset && s_Status != Status::NoHeadset)
      Console::Log("XR: waiting for a headset on {} (it's picked up when it's on).", Get().RuntimeName);
    s_Status = status;
    return;
  }
  s_Status = Status::Connected;
}

// Rendering both eyes from where the headset says they are.
void RenderEyes(XRRig &rig) {
  Session &s = *s_XR;
  XrViewLocateInfo locate{XR_TYPE_VIEW_LOCATE_INFO};
  locate.viewConfigurationType = XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO;
  locate.displayTime = s.DisplayTime;
  locate.space = s.AppSpace;
  XrViewState viewState{XR_TYPE_VIEW_STATE};
  uint32_t located = 0;
  if (XR_FAILED(xrLocateViews(s.Handle, &locate, &viewState, 2, &located, s.Views)) || located != 2 ||
      !(viewState.viewStateFlags & XR_VIEW_STATE_ORIENTATION_VALID_BIT))
    return;
  glm::vec3 origin;
  glm::quat rotation;
  if (!RigTransform(origin, rotation))
    return;
  for (int e = 0; e < 2; ++e) {
    Eye &eye = s.Eyes[e];
    XrSwapchainImageAcquireInfo acquire{XR_TYPE_SWAPCHAIN_IMAGE_ACQUIRE_INFO};
    uint32_t index = 0;
    if (XR_FAILED(xrAcquireSwapchainImage(eye.Swapchain, &acquire, &index)))
      return;
    eye.Acquired = true;
    XrSwapchainImageWaitInfo wait{XR_TYPE_SWAPCHAIN_IMAGE_WAIT_INFO};
    wait.timeout = XR_INFINITE_DURATION;
    if (XR_FAILED(xrWaitSwapchainImage(eye.Swapchain, &wait)))
      return;
    const XrPosef &pose = s.Views[e].pose;
    const glm::vec3 world = origin + rotation * glm::vec3(pose.position.x, pose.position.y, pose.position.z);
    const glm::quat look = rotation * glm::quat(pose.orientation.w, pose.orientation.x, pose.orientation.y, pose.orientation.z);
    const XrFovf &fov = s.Views[e].fov;
    eye.Target.RenderScene(V(world), Q(look), Vector4(fov.angleLeft, fov.angleRight, fov.angleUp, fov.angleDown), rig.NearClip, rig.FarClip);
    eye.Target.CopyToVulkanImage((uint64_t)eye.Images[index].image, (uint32_t)eye.Width, (uint32_t)eye.Height,
                                 VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
    XrCompositionLayerProjectionView &view = s.LayerViews[e];
    view = {XR_TYPE_COMPOSITION_LAYER_PROJECTION_VIEW};
    view.pose = pose;
    view.fov = fov;
    view.subImage.swapchain = eye.Swapchain;
    view.subImage.imageRect = {{0, 0}, {eye.Width, eye.Height}};
  }
  s.Rendered = true;
}

void Vibrate() {
  State &st = Get();
  for (int h = 0; h < 2; ++h) {
    if (st.VibrateDuration[h] <= 0.0f || st.VibrateAmplitude[h] <= 0.0f)
      continue;
    if (s_XR && s_XR->Running && s_XR->Haptic && st.Hands[h].Source == XRInputSource::Controller) {
      XrHapticActionInfo info{XR_TYPE_HAPTIC_ACTION_INFO};
      info.action = s_XR->Haptic;
      info.subactionPath = s_XR->Hands[h].Path;
      XrHapticVibration vibration{XR_TYPE_HAPTIC_VIBRATION};
      vibration.amplitude = st.VibrateAmplitude[h];
      vibration.duration = (XrDuration)(st.VibrateDuration[h] * 1e9f);
      vibration.frequency = XR_FREQUENCY_UNSPECIFIED;
      xrApplyHapticFeedback(s_XR->Handle, &info, (const XrHapticBaseHeader *)&vibration);
    }
    st.VibrateAmplitude[h] = st.VibrateDuration[h] = 0.0f;
  }
}

void Apply(Object &object, const XRPose &pose) {
  if (!object || !pose.Valid)
    return;
  object.transform().local_position() = pose.Position;
  const glm::vec3 euler = glm::eulerAngles(Q(pose.Rotation));
  object.transform().local_rotation() = Vector3(euler.x, euler.y, euler.z);
}

} // namespace

// ---- The rig ----------------------------------------------------------------------------------

void XRRig::OnStart() {
  State &st = Get();
  const uint64_t frame = Application::GetFrameCount();
  if (st.Rig != 0 && st.Rig != (uint64_t)*this && frame - st.RigFrame <= 2) {
    Console::Warning("XR: another XR Rig is already running; '{}' is ignored.", GetName());
    return;
  }
  DestroyAll(); // (anything a rig that's gone left behind)
  st = {};
  st.RigFrame = frame;
  st.Rig = (uint64_t)*this;
  m_Owner = true;
  if (!Head)
    Head = FindChildWithComponent<Camera>(true);
  // (hands by name when they aren't set: "Left Hand", "Right Hand")
  if (!LeftHand)
    LeftHand = FindChildByName("Left Hand");
  if (!RightHand)
    RightHand = FindChildByName("Right Hand");
  m_Retry = 0.0f; // (looks straight away)
  s_Status = Status::Idle;
  Console::Log("XR: rig '{}' started: {}", GetName(),
               Simulator == 2 ? "simulator only" : Simulator == 1 ? "looking for a headset (the simulator meanwhile)" : "looking for a headset");
}

void XRRig::OnUpdate(float ts) {
  if (!m_Owner)
    return;
  State &st = Get();
  st.Rig = (uint64_t)*this;
  st.RigFrame = Application::GetFrameCount();
  for (HandState &h : st.Hands)
    h.Previous = h.Buttons;

  if (s_XR && s_XR->Handle) {
    EndPendingFrame(); // (last frame's, now the engine has submitted it)
    PollEvents();
    if (s_XR->Lost) {
      const bool instance = s_XR->InstanceLost;
      Console::Warning("XR: the headset went away; looking for it again.");
      if (instance)
        DestroyAll();
      else
        DestroySession();
      s_Status = Status::NoHeadset;
    }
  }
  const bool connected = s_XR && s_XR->Handle;
  if (!connected && Simulator != 2 && (m_Retry -= ts) <= 0.0f) {
    m_Retry = s_Status == Status::NoRuntime || s_Status == Status::Refused ? 10.0f : 2.0f;
    Connect(*this);
  }

  const bool running = s_XR && s_XR->Running;
  st.Running = running;
  if (running) {
    st.Simulated = false;
    Session &s = *s_XR;
    XrFrameWaitInfo wait{XR_TYPE_FRAME_WAIT_INFO};
    XrFrameState frame{XR_TYPE_FRAME_STATE};
    if (Check(xrWaitFrame(s.Handle, &wait, &frame), "waiting for the frame")) {
      XrFrameBeginInfo begin{XR_TYPE_FRAME_BEGIN_INFO};
      if (Check(xrBeginFrame(s.Handle, &begin), "beginning the frame")) {
        s.FramePending = true;
        s.DisplayTime = frame.predictedDisplayTime;
        st.Focused = s.State == XR_SESSION_STATE_FOCUSED;
        st.Head = Locate(s.ViewSpace, s.AppSpace, s.DisplayTime);
        ReadControllers();
        ReadHands();
        if (frame.shouldRender)
          RenderEyes(*this);
      }
    }
  } else if (Simulator == 2 || (Simulator == 1 && !connected)) {
    Simulate(ts);
  } else {
    st.Simulated = st.Focused = false;
    for (HandState &h : st.Hands)
      h.Source = XRInputSource::None, h.Tracked = false, h.Buttons = {}, h.Trigger = h.Squeeze = 0.0f, h.Stick = Vector2(0.0f, 0.0f);
  }
  UpdateHands(HandModelsWithControllers);
  ApplyPoses(ts);
  Vibrate();
}

void XRRig::ApplyPoses(float ts) {
  State &st = Get();
  Apply(Head, st.Head);
  Apply(LeftHand, st.Hands[0].Grip);
  Apply(RightHand, st.Hands[1].Grip);
  // The block hands stand for controllers: hidden while a hand shows as a hand (tracked fingers,
  // or a hand model posed by the controller).
  Object blocks[2] = {LeftHand, RightHand};
  for (int h = 0; h < 2; ++h) {
    const int show = st.Hands[h].HasJoints ? 0 : 1;
    if (blocks[h] && show != m_BlocksShown[h]) {
      blocks[h].SetActive(show == 1);
      m_BlocksShown[h] = show;
    }
  }
  // Hands' world velocities (for throwing), smoothed over a few frames.
  for (HandState &h : st.Hands) {
    if (!h.Grip.Valid || ts <= 0.0f) {
      h.HasLastWorld = false;
      h.Velocity = glm::vec3(0.0f);
      continue;
    }
    const glm::vec3 world = V(ToWorld(h.Grip).Position);
    if (h.HasLastWorld)
      h.Velocity = glm::mix(h.Velocity, (world - h.LastWorld) / ts, 0.5f);
    h.LastWorld = world;
    h.HasLastWorld = true;
  }
  if (ShowHandJoints)
    for (HandState &h : st.Hands) {
      if (!h.HasJoints)
        continue;
      auto at = [&](int j) { return ToWorld(h.Joints[j]).Position; };
      for (int finger = 0; finger < 5; ++finger) { // (each finger, from the wrist out)
        const int first = 2 + finger * 5 - (finger > 0 ? 1 : 0), count = finger == 0 ? 4 : 5;
        Vector3 previous = at((int)XRHandJoint::Wrist);
        for (int j = first; j < first + count; ++j) {
          Draw::Line(previous, at(j), {0.4f, 0.8f, 1.0f, 1.0f});
          previous = at(j);
        }
      }
      for (int j = 0; j < (int)XRHandJoint::Count; ++j)
        Draw::Point(at(j), std::max(h.Radii[j] * 2.0f, 0.006f), {1.0f, 1.0f, 1.0f, 1.0f});
    }
}

// ---- The simulator ----------------------------------------------------------------------------

void XRRig::Simulate(float) {
  State &st = Get();
  st.Simulated = true;
  st.Running = false;
  st.Focused = true;
  if (!(s_XR && s_XR->Handle)) // (while a headset is getting ready, its name stays)
    st.SystemName = "Simulator";
  const Overrides &o = st.Override;

  // The head: looked around with the right mouse button held.
  if (Input::MouseButtonPressed(MouseButton::Right)) {
    const Vector2 d = Input::GetMouseDelta();
    m_SimYaw -= d.X * 0.004f;
    m_SimPitch = std::clamp(m_SimPitch - d.Y * 0.004f, -1.4f, 1.4f);
  }
  const glm::quat yaw = glm::angleAxis(m_SimYaw, glm::vec3(0, 1, 0));
  const glm::quat look = yaw * glm::angleAxis(m_SimPitch, glm::vec3(1, 0, 0));
  const glm::vec3 head(0.0f, SimulatedHeight, 0.0f);
  st.Head = o.Active && o.Head.Valid ? o.Head : MakePose(head, look);

  const bool shift = Input::KeyPressed(KeyCode::LeftShift);
  for (int h = 0; h < 2; ++h) {
    HandState &hand = st.Hands[h];
    hand.Source = XRInputSource::Simulated;
    hand.Tracked = false;
    hand.Profile = "simulator";
    // Held out in front, either side, pointing where the head looks.
    const glm::vec3 grip = V(st.Head.Position) + yaw * glm::vec3(h == 0 ? -0.2f : 0.2f, -0.35f, -0.35f);
    hand.Grip = o.Active && o.Grip[h].Valid ? o.Grip[h] : MakePose(grip, look);
    hand.Aim = o.Active && o.Aim[h].Valid ? o.Aim[h] : hand.Grip;

    const bool rightHand = h == 1;
    const bool triggerKey = Input::MouseButtonPressed(MouseButton::Left) && (rightHand != shift);
    hand.Trigger = o.Active ? o.Trigger[h] : (triggerKey ? 1.0f : 0.0f);
    hand.Squeeze = o.Active ? o.Squeeze[h] : (Input::KeyPressed(rightHand ? KeyCode::G : KeyCode::F) ? 1.0f : 0.0f);
    Vector2 stick(0.0f, 0.0f);
    if (!rightHand) {
      stick.X = (Input::KeyPressed(KeyCode::D) ? 1.0f : 0.0f) - (Input::KeyPressed(KeyCode::A) ? 1.0f : 0.0f);
      stick.Y = (Input::KeyPressed(KeyCode::W) ? 1.0f : 0.0f) - (Input::KeyPressed(KeyCode::S) ? 1.0f : 0.0f);
    } else {
      stick.X = (Input::KeyPressed(KeyCode::Right) ? 1.0f : 0.0f) - (Input::KeyPressed(KeyCode::Left) ? 1.0f : 0.0f);
      stick.Y = (Input::KeyPressed(KeyCode::Up) ? 1.0f : 0.0f) - (Input::KeyPressed(KeyCode::Down) ? 1.0f : 0.0f);
    }
    hand.Stick = o.Active ? o.Stick[h] : stick;
    if (o.Active) {
      for (int b = 0; b < 4; ++b)
        hand.Buttons[b] = o.Buttons[h][b];
    } else {
      hand.Buttons[(int)XRButton::Primary] = rightHand && Input::KeyPressed(KeyCode::D1);
      hand.Buttons[(int)XRButton::Secondary] = rightHand && Input::KeyPressed(KeyCode::D2);
      hand.Buttons[(int)XRButton::Menu] = !rightHand && Input::KeyPressed(KeyCode::Tab);
      hand.Buttons[(int)XRButton::ThumbstickClick] = false;
    }
    Threshold(hand.Buttons[(int)XRButton::Trigger], hand.Trigger);
    Threshold(hand.Buttons[(int)XRButton::Grip], hand.Squeeze);
    hand.Touches = {};

    // Simulated tracked hands (H, or XRSimulator::SetHandTracking): joints from finger curls, as
    // a real hand's. The trigger's button pinches and the grip's makes a fist, so pointing at UI
    // and grabbing work the same as with real hands.
    const bool tracked = o.Active ? o.HandTracked[h] : m_SimHands;
    hand.Tracked = tracked;
    if (tracked) {
      std::array<float, 5> curls = o.Active ? o.Curls[h] : std::array<float, 5>{0.1f, 0.0f, 0.0f, 0.0f, 0.0f};
      float pinch = o.Active ? o.Pinch[h] : 0.0f;
      const XRFinger pinchFinger = o.Active ? o.PinchFinger[h] : XRFinger::Index;
      if (!o.Active && hand.Squeeze > 0.5f)
        curls = {0.6f, 1.0f, 1.0f, 1.0f, 1.0f};
      else if (!o.Active && hand.Trigger > 0.5f)
        pinch = 1.0f;
      SynthesizeJoints(hand, h, hand.Grip, curls, pinch, pinchFinger);
      hand.Source = XRInputSource::HandTracking;
    }
  }
  if (Input::KeyPressed(KeyCode::H) && !m_SimHandsKeyHeld)
    m_SimHands = !m_SimHands;
  m_SimHandsKeyHeld = Input::KeyPressed(KeyCode::H);
}

void XRRig::OnDestroy() {
  if (!m_Owner)
    return;
  DestroyAll();
  s_Status = Status::Idle;
  Get() = {};
  m_Owner = false;
}
