#include "XRRig.h"

#define XR_USE_GRAPHICS_API_VULKAN
#include <vulkan/vulkan.h>
#include <openxr/openxr.h>
#include <openxr/openxr_platform.h>

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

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
// Everything goes through the script core (Graphics, RenderTexture): no engine code involved.
// ---------------------------------------------------------------------------------------------

namespace {

constexpr int kButtonCount = 4;

struct Eye {
  XrSwapchain Swapchain = XR_NULL_HANDLE;
  int32_t Width = 0, Height = 0;
  std::vector<XrSwapchainImageVulkanKHR> Images;
  RenderTexture Target;
  bool Acquired = false;
};

struct Hand {
  XrPath Path = XR_NULL_PATH;
  XrSpace Grip = XR_NULL_HANDLE, Aim = XR_NULL_HANDLE;
  XRPose GripPose, AimPose;
  float Trigger = 0.0f, Squeeze = 0.0f;
  Vector2 Stick{0.0f, 0.0f};
  bool Buttons[kButtonCount] = {};
};

struct Session {
  XrInstance Instance = XR_NULL_HANDLE;
  XrSystemId System = XR_NULL_SYSTEM_ID;
  XrSession Handle = XR_NULL_HANDLE;
  XrSpace AppSpace = XR_NULL_HANDLE, ViewSpace = XR_NULL_HANDLE;
  XrSessionState State = XR_SESSION_STATE_UNKNOWN;
  XrEnvironmentBlendMode BlendMode = XR_ENVIRONMENT_BLEND_MODE_OPAQUE;
  bool Running = false;
  std::string RuntimeName, SystemName;

  Eye Eyes[2];
  XrView Views[2] = {{XR_TYPE_VIEW}, {XR_TYPE_VIEW}};
  XrCompositionLayerProjectionView LayerViews[2] = {{XR_TYPE_COMPOSITION_LAYER_PROJECTION_VIEW}, {XR_TYPE_COMPOSITION_LAYER_PROJECTION_VIEW}};

  XrActionSet Actions = XR_NULL_HANDLE;
  XrAction GripPose = XR_NULL_HANDLE, AimPose = XR_NULL_HANDLE, Trigger = XR_NULL_HANDLE, Squeeze = XR_NULL_HANDLE,
           Stick = XR_NULL_HANDLE, Haptic = XR_NULL_HANDLE;
  XrAction Buttons[kButtonCount] = {};
  Hand Hands[2];
  XRPose Head;

  bool FramePending = false, Rendered = false;
  XrTime DisplayTime = 0;
};

Session *s_Session = nullptr; // (the running rig's)

bool Check(XrResult result, const char *what) {
  if (XR_SUCCEEDED(result))
    return true;
  char text[XR_MAX_RESULT_STRING_SIZE] = "";
  if (s_Session && s_Session->Instance)
    xrResultToString(s_Session->Instance, result, text);
  Console::Error("XR: {} failed ({} {})", what, (int)result, text);
  return false;
}

XRPose ToPose(const XrPosef &p, bool valid) {
  XRPose out;
  out.Position = Vector3(p.position.x, p.position.y, p.position.z);
  out.Rotation = Vector4(p.orientation.x, p.orientation.y, p.orientation.z, p.orientation.w);
  out.Valid = valid;
  return out;
}

glm::quat ToQuat(const Vector4 &q) { return glm::quat(q.A, q.X, q.Y, q.Z); }

// A tracked pose onto an object under the rig.
void Apply(Object &object, const XRPose &pose) {
  if (!object || !pose.Valid)
    return;
  object.transform().local_position() = pose.Position;
  const glm::vec3 euler = glm::eulerAngles(ToQuat(pose.Rotation));
  object.transform().local_rotation() = Vector3(euler.x, euler.y, euler.z);
}

XRPose Locate(XrSpace space, XrSpace base, XrTime time) {
  XrSpaceLocation loc{XR_TYPE_SPACE_LOCATION};
  if (!space || XR_FAILED(xrLocateSpace(space, base, time, &loc)))
    return {};
  const bool valid = (loc.locationFlags & XR_SPACE_LOCATION_ORIENTATION_VALID_BIT) && (loc.locationFlags & XR_SPACE_LOCATION_POSITION_VALID_BIT);
  return ToPose(loc.pose, valid);
}

template <typename Fn> Fn Proc(XrInstance instance, const char *name) {
  PFN_xrVoidFunction fn = nullptr;
  xrGetInstanceProcAddr(instance, name, &fn);
  return reinterpret_cast<Fn>(fn);
}

XrPath Path(const char *path) {
  XrPath out = XR_NULL_PATH;
  xrStringToPath(s_Session->Instance, path, &out);
  return out;
}

XrAction MakeAction(XrActionType type, const char *name, const char *label) {
  XrActionCreateInfo info{XR_TYPE_ACTION_CREATE_INFO};
  info.actionType = type;
  std::strncpy(info.actionName, name, XR_MAX_ACTION_NAME_SIZE - 1);
  std::strncpy(info.localizedActionName, label, XR_MAX_LOCALIZED_ACTION_NAME_SIZE - 1);
  XrPath hands[2] = {s_Session->Hands[0].Path, s_Session->Hands[1].Path};
  info.countSubactionPaths = 2;
  info.subactionPaths = hands;
  XrAction action = XR_NULL_HANDLE;
  Check(xrCreateAction(s_Session->Actions, &info, &action), name);
  return action;
}

// Bindings for one controller type; a runtime without it just says no.
void Suggest(const char *profile, const std::vector<std::pair<XrAction, const char *>> &bindings) {
  std::vector<XrActionSuggestedBinding> list;
  for (const auto &[action, path] : bindings)
    if (action)
      list.push_back({action, Path(path)});
  XrInteractionProfileSuggestedBinding info{XR_TYPE_INTERACTION_PROFILE_SUGGESTED_BINDING};
  info.interactionProfile = Path(profile);
  info.suggestedBindings = list.data();
  info.countSuggestedBindings = (uint32_t)list.size();
  xrSuggestInteractionProfileBindings(s_Session->Instance, &info);
}

bool CreateInput() {
  Session &s = *s_Session;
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
  s.Buttons[(int)XRButton::Primary] = MakeAction(XR_ACTION_TYPE_BOOLEAN_INPUT, "primary", "Primary Button");
  s.Buttons[(int)XRButton::Secondary] = MakeAction(XR_ACTION_TYPE_BOOLEAN_INPUT, "secondary", "Secondary Button");
  s.Buttons[(int)XRButton::Menu] = MakeAction(XR_ACTION_TYPE_BOOLEAN_INPUT, "menu", "Menu");
  s.Buttons[(int)XRButton::ThumbstickClick] = MakeAction(XR_ACTION_TYPE_BOOLEAN_INPUT, "thumbstick_click", "Thumbstick Click");
  s.Haptic = MakeAction(XR_ACTION_TYPE_VIBRATION_OUTPUT, "haptic", "Vibration");

  const XrAction primary = s.Buttons[0], secondary = s.Buttons[1], menu = s.Buttons[2], click = s.Buttons[3];
  auto both = [](std::vector<std::pair<XrAction, const char *>> &list, XrAction a, const char *left, const char *right) {
    list.push_back({a, left});
    list.push_back({a, right});
  };
  auto common = [&](std::vector<std::pair<XrAction, const char *>> &b) {
    both(b, s.GripPose, "/user/hand/left/input/grip/pose", "/user/hand/right/input/grip/pose");
    both(b, s.AimPose, "/user/hand/left/input/aim/pose", "/user/hand/right/input/aim/pose");
    both(b, s.Haptic, "/user/hand/left/output/haptic", "/user/hand/right/output/haptic");
  };
  { // the simplest: every runtime has it
    std::vector<std::pair<XrAction, const char *>> b;
    common(b);
    both(b, s.Trigger, "/user/hand/left/input/select/click", "/user/hand/right/input/select/click");
    both(b, menu, "/user/hand/left/input/menu/click", "/user/hand/right/input/menu/click");
    Suggest("/interaction_profiles/khr/simple_controller", b);
  }
  { // Quest / Rift
    std::vector<std::pair<XrAction, const char *>> b;
    common(b);
    both(b, s.Trigger, "/user/hand/left/input/trigger/value", "/user/hand/right/input/trigger/value");
    both(b, s.Squeeze, "/user/hand/left/input/squeeze/value", "/user/hand/right/input/squeeze/value");
    both(b, s.Stick, "/user/hand/left/input/thumbstick", "/user/hand/right/input/thumbstick");
    both(b, click, "/user/hand/left/input/thumbstick/click", "/user/hand/right/input/thumbstick/click");
    b.push_back({primary, "/user/hand/left/input/x/click"});
    b.push_back({secondary, "/user/hand/left/input/y/click"});
    b.push_back({primary, "/user/hand/right/input/a/click"});
    b.push_back({secondary, "/user/hand/right/input/b/click"});
    b.push_back({menu, "/user/hand/left/input/menu/click"});
    Suggest("/interaction_profiles/oculus/touch_controller", b);
  }
  { // Valve Index
    std::vector<std::pair<XrAction, const char *>> b;
    common(b);
    both(b, s.Trigger, "/user/hand/left/input/trigger/value", "/user/hand/right/input/trigger/value");
    both(b, s.Squeeze, "/user/hand/left/input/squeeze/value", "/user/hand/right/input/squeeze/value");
    both(b, s.Stick, "/user/hand/left/input/thumbstick", "/user/hand/right/input/thumbstick");
    both(b, click, "/user/hand/left/input/thumbstick/click", "/user/hand/right/input/thumbstick/click");
    both(b, primary, "/user/hand/left/input/a/click", "/user/hand/right/input/a/click");
    both(b, secondary, "/user/hand/left/input/b/click", "/user/hand/right/input/b/click");
    Suggest("/interaction_profiles/valve/index_controller", b);
  }
  { // HTC Vive wands
    std::vector<std::pair<XrAction, const char *>> b;
    common(b);
    both(b, s.Trigger, "/user/hand/left/input/trigger/value", "/user/hand/right/input/trigger/value");
    both(b, s.Squeeze, "/user/hand/left/input/squeeze/click", "/user/hand/right/input/squeeze/click");
    both(b, s.Stick, "/user/hand/left/input/trackpad", "/user/hand/right/input/trackpad");
    both(b, click, "/user/hand/left/input/trackpad/click", "/user/hand/right/input/trackpad/click");
    both(b, menu, "/user/hand/left/input/menu/click", "/user/hand/right/input/menu/click");
    Suggest("/interaction_profiles/htc/vive_controller", b);
  }

  XrSessionActionSetsAttachInfo attach{XR_TYPE_SESSION_ACTION_SETS_ATTACH_INFO};
  attach.countActionSets = 1;
  attach.actionSets = &s.Actions;
  if (!Check(xrAttachSessionActionSets(s.Handle, &attach), "attaching the input actions"))
    return false;
  for (Hand &h : s.Hands)
    for (auto [action, space] : {std::pair{s.GripPose, &h.Grip}, std::pair{s.AimPose, &h.Aim}}) {
      XrActionSpaceCreateInfo info{XR_TYPE_ACTION_SPACE_CREATE_INFO};
      info.action = action;
      info.subactionPath = h.Path;
      info.poseInActionSpace.orientation.w = 1.0f;
      xrCreateActionSpace(s.Handle, &info, space);
    }
  return true;
}

void ReadInput() {
  Session &s = *s_Session;
  const bool focused = s.State == XR_SESSION_STATE_FOCUSED;
  if (focused) {
    XrActiveActionSet active{s.Actions, XR_NULL_PATH};
    XrActionsSyncInfo sync{XR_TYPE_ACTIONS_SYNC_INFO};
    sync.countActiveActionSets = 1;
    sync.activeActionSets = &active;
    xrSyncActions(s.Handle, &sync);
  }
  for (Hand &h : s.Hands) {
    h.GripPose = Locate(h.Grip, s.AppSpace, s.DisplayTime);
    h.AimPose = Locate(h.Aim, s.AppSpace, s.DisplayTime);
    XrActionStateGetInfo get{XR_TYPE_ACTION_STATE_GET_INFO};
    get.subactionPath = h.Path;
    auto readFloat = [&](XrAction action) {
      XrActionStateFloat state{XR_TYPE_ACTION_STATE_FLOAT};
      get.action = action;
      return focused && XR_SUCCEEDED(xrGetActionStateFloat(s.Handle, &get, &state)) && state.isActive ? state.currentState : 0.0f;
    };
    h.Trigger = readFloat(s.Trigger);
    h.Squeeze = readFloat(s.Squeeze);
    XrActionStateVector2f stick{XR_TYPE_ACTION_STATE_VECTOR2F};
    get.action = s.Stick;
    h.Stick = focused && XR_SUCCEEDED(xrGetActionStateVector2f(s.Handle, &get, &stick)) && stick.isActive
                  ? Vector2(stick.currentState.x, stick.currentState.y)
                  : Vector2(0.0f, 0.0f);
    for (int b = 0; b < kButtonCount; ++b) {
      XrActionStateBoolean state{XR_TYPE_ACTION_STATE_BOOLEAN};
      get.action = s.Buttons[b];
      h.Buttons[b] = focused && XR_SUCCEEDED(xrGetActionStateBoolean(s.Handle, &get, &state)) && state.isActive && state.currentState;
    }
  }
}

// Frame N, after the engine submitted it: the images back to the runtime, and the frame shown.
void EndPendingFrame() {
  Session &s = *s_Session;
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
  Check(xrEndFrame(s.Handle, &end), "ending the frame");
  s.FramePending = false;
  s.Rendered = false;
}

void PollEvents() {
  Session &s = *s_Session;
  XrEventDataBuffer event{XR_TYPE_EVENT_DATA_BUFFER};
  while (xrPollEvent(s.Instance, &event) == XR_SUCCESS) {
    if (event.type == XR_TYPE_EVENT_DATA_SESSION_STATE_CHANGED) {
      const auto *changed = reinterpret_cast<const XrEventDataSessionStateChanged *>(&event);
      s.State = changed->state;
      if (s.State == XR_SESSION_STATE_READY) {
        XrSessionBeginInfo begin{XR_TYPE_SESSION_BEGIN_INFO};
        begin.primaryViewConfigurationType = XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO;
        s.Running = Check(xrBeginSession(s.Handle, &begin), "starting the session");
        if (s.Running)
          Console::Log("XR: running on {}", s.SystemName);
      } else if (s.State == XR_SESSION_STATE_STOPPING) {
        xrEndSession(s.Handle);
        s.Running = false;
      } else if (s.State == XR_SESSION_STATE_EXITING || s.State == XR_SESSION_STATE_LOSS_PENDING) {
        s.Running = false;
        Console::Warning("XR: the runtime ended the session");
      }
    } else if (event.type == XR_TYPE_EVENT_DATA_INSTANCE_LOSS_PENDING) {
      s.Running = false;
      Console::Warning("XR: the runtime is going away");
    }
    event = {XR_TYPE_EVENT_DATA_BUFFER};
  }
}

void Destroy() {
  if (!s_Session)
    return;
  Session &s = *s_Session;
  if (s.FramePending)
    EndPendingFrame();
  for (Eye &eye : s.Eyes) {
    eye.Target.Release();
    if (eye.Swapchain)
      xrDestroySwapchain(eye.Swapchain);
  }
  for (Hand &h : s.Hands) {
    if (h.Grip)
      xrDestroySpace(h.Grip);
    if (h.Aim)
      xrDestroySpace(h.Aim);
  }
  if (s.Actions)
    xrDestroyActionSet(s.Actions); // (and its actions)
  if (s.ViewSpace)
    xrDestroySpace(s.ViewSpace);
  if (s.AppSpace)
    xrDestroySpace(s.AppSpace);
  if (s.Handle)
    xrDestroySession(s.Handle);
  if (s.Instance)
    xrDestroyInstance(s.Instance);
  delete s_Session;
  s_Session = nullptr;
}

bool Create(bool standing, float resolutionScale) {
  s_Session = new Session();
  Session &s = *s_Session;

  VulkanHandles vk;
  if (Graphics::GetAPI() != GraphicsAPI::Vulkan || !Graphics::GetVulkanHandles(vk)) {
    Console::Error("XR: OpenXR needs the Vulkan renderer (Settings > Graphics).");
    return false;
  }

  // The runtime, and whether it does Vulkan.
  uint32_t count = 0;
  if (XR_FAILED(xrEnumerateInstanceExtensionProperties(nullptr, 0, &count, nullptr))) {
    Console::Error("XR: no OpenXR runtime (install SteamVR, Monado or WiVRn and make it the active runtime).");
    return false;
  }
  std::vector<XrExtensionProperties> extensions(count, {XR_TYPE_EXTENSION_PROPERTIES});
  xrEnumerateInstanceExtensionProperties(nullptr, count, &count, extensions.data());
  bool vulkan = false;
  for (const auto &e : extensions)
    vulkan |= std::strcmp(e.extensionName, XR_KHR_VULKAN_ENABLE_EXTENSION_NAME) == 0;
  if (!vulkan) {
    Console::Error("XR: the OpenXR runtime has no Vulkan support ({}).", XR_KHR_VULKAN_ENABLE_EXTENSION_NAME);
    return false;
  }

  XrInstanceCreateInfo create{XR_TYPE_INSTANCE_CREATE_INFO};
  std::strncpy(create.applicationInfo.applicationName, Application::GetProductName().c_str(), XR_MAX_APPLICATION_NAME_SIZE - 1);
  if (!create.applicationInfo.applicationName[0])
    std::strcpy(create.applicationInfo.applicationName, "CatEngine Game");
  std::strcpy(create.applicationInfo.engineName, "CatEngine");
  create.applicationInfo.apiVersion = XR_MAKE_VERSION(1, 0, 0);
  const char *enabled[] = {XR_KHR_VULKAN_ENABLE_EXTENSION_NAME};
  create.enabledExtensionCount = 1;
  create.enabledExtensionNames = enabled;
  if (!Check(xrCreateInstance(&create, &s.Instance), "starting OpenXR"))
    return false;
  XrInstanceProperties props{XR_TYPE_INSTANCE_PROPERTIES};
  xrGetInstanceProperties(s.Instance, &props);
  s.RuntimeName = props.runtimeName;

  XrSystemGetInfo systemInfo{XR_TYPE_SYSTEM_GET_INFO};
  systemInfo.formFactor = XR_FORM_FACTOR_HEAD_MOUNTED_DISPLAY;
  if (XR_FAILED(xrGetSystem(s.Instance, &systemInfo, &s.System))) {
    Console::Error("XR: no headset found on {} (is it connected and the runtime running?).", s.RuntimeName);
    return false;
  }
  XrSystemProperties system{XR_TYPE_SYSTEM_PROPERTIES};
  xrGetSystemProperties(s.Instance, s.System, &system);
  s.SystemName = system.systemName;

  // Vulkan: the runtime must be asked what it needs before a session, and must use our GPU.
  auto getRequirements = Proc<PFN_xrGetVulkanGraphicsRequirementsKHR>(s.Instance, "xrGetVulkanGraphicsRequirementsKHR");
  auto getDevice = Proc<PFN_xrGetVulkanGraphicsDeviceKHR>(s.Instance, "xrGetVulkanGraphicsDeviceKHR");
  XrGraphicsRequirementsVulkanKHR requirements{XR_TYPE_GRAPHICS_REQUIREMENTS_VULKAN_KHR};
  if (!getRequirements || !Check(getRequirements(s.Instance, s.System, &requirements), "reading the runtime's Vulkan needs"))
    return false;
  VkPhysicalDevice wanted = VK_NULL_HANDLE;
  if (getDevice && XR_SUCCEEDED(getDevice(s.Instance, s.System, (VkInstance)vk.Instance, &wanted)) &&
      wanted != (VkPhysicalDevice)vk.PhysicalDevice)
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
  if (!Check(xrCreateSession(s.Instance, &sessionInfo, &s.Handle), "creating the session"))
    return false;

  // Spaces: the floor (or the head's start) as the rig's origin, and the head.
  uint32_t spaceCount = 0;
  xrEnumerateReferenceSpaces(s.Handle, 0, &spaceCount, nullptr);
  std::vector<XrReferenceSpaceType> spaces(spaceCount);
  xrEnumerateReferenceSpaces(s.Handle, spaceCount, &spaceCount, spaces.data());
  const bool hasStage = std::find(spaces.begin(), spaces.end(), XR_REFERENCE_SPACE_TYPE_STAGE) != spaces.end();
  XrReferenceSpaceCreateInfo spaceInfo{XR_TYPE_REFERENCE_SPACE_CREATE_INFO};
  spaceInfo.poseInReferenceSpace.orientation.w = 1.0f;
  spaceInfo.referenceSpaceType = standing && hasStage ? XR_REFERENCE_SPACE_TYPE_STAGE : XR_REFERENCE_SPACE_TYPE_LOCAL;
  if (!Check(xrCreateReferenceSpace(s.Handle, &spaceInfo, &s.AppSpace), "creating the play space"))
    return false;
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
    return false;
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
  const float scale = std::clamp(resolutionScale, 0.25f, 2.0f);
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
      return false;
    uint32_t imageCount = 0;
    xrEnumerateSwapchainImages(eye.Swapchain, 0, &imageCount, nullptr);
    eye.Images.assign(imageCount, {XR_TYPE_SWAPCHAIN_IMAGE_VULKAN_KHR});
    xrEnumerateSwapchainImages(eye.Swapchain, imageCount, &imageCount, (XrSwapchainImageBaseHeader *)eye.Images.data());
    eye.Target = RenderTexture::Create((uint32_t)eye.Width, (uint32_t)eye.Height);
    if (!eye.Target) {
      Console::Error("XR: couldn't make a {}x{} render texture.", eye.Width, eye.Height);
      return false;
    }
  }
  if (!CreateInput())
    return false;
  Console::Log("XR: {} found on {} ({}x{} per eye). Waiting for the headset...", s.SystemName, s.RuntimeName, s.Eyes[0].Width,
               s.Eyes[0].Height);
  return true;
}

} // namespace

// ---- The rig ----------------------------------------------------------------------------------

void XRRig::OnStart() {
  if (s_Session) {
    Console::Warning("XR: another XR Rig is already running; '{}' is ignored.", GetName());
    return;
  }
  if (!Head)
    Head = FindChildWithComponent<Camera>(true);
  m_Owner = true;
  if (!Create(StandingSpace, ResolutionScale)) {
    Destroy();
    m_Owner = false;
  }
}

void XRRig::OnUpdate(float) {
  if (!m_Owner || !s_Session)
    return;
  Session &s = *s_Session;
  EndPendingFrame(); // (last frame's, now the engine has submitted it)
  PollEvents();
  if (!s.Running)
    return;

  XrFrameWaitInfo wait{XR_TYPE_FRAME_WAIT_INFO};
  XrFrameState frame{XR_TYPE_FRAME_STATE};
  if (!Check(xrWaitFrame(s.Handle, &wait, &frame), "waiting for the frame"))
    return;
  XrFrameBeginInfo begin{XR_TYPE_FRAME_BEGIN_INFO};
  if (!Check(xrBeginFrame(s.Handle, &begin), "beginning the frame"))
    return;
  s.FramePending = true;
  s.DisplayTime = frame.predictedDisplayTime;

  ReadInput();
  s.Head = Locate(s.ViewSpace, s.AppSpace, s.DisplayTime);
  Apply(Head, s.Head);
  Apply(LeftHand, s.Hands[0].GripPose);
  Apply(RightHand, s.Hands[1].GripPose);

  if (!frame.shouldRender)
    return;
  XrViewLocateInfo locate{XR_TYPE_VIEW_LOCATE_INFO};
  locate.viewConfigurationType = XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO;
  locate.displayTime = s.DisplayTime;
  locate.space = s.AppSpace;
  XrViewState viewState{XR_TYPE_VIEW_STATE};
  uint32_t located = 0;
  if (XR_FAILED(xrLocateViews(s.Handle, &locate, &viewState, 2, &located, s.Views)) || located != 2 ||
      !(viewState.viewStateFlags & XR_VIEW_STATE_ORIENTATION_VALID_BIT))
    return;

  // The rig's place in the world: each eye's tracked pose is relative to it.
  const Vector3 rigPosition = transform().position();
  const Vector3 rigEuler = transform().rotation();
  const glm::quat rig(glm::vec3(rigEuler.X, rigEuler.Y, rigEuler.Z));
  const glm::vec3 origin(rigPosition.X, rigPosition.Y, rigPosition.Z);
  for (int e = 0; e < 2; ++e) {
    Eye &eye = s.Eyes[e];
    XrSwapchainImageAcquireInfo acquire{XR_TYPE_SWAPCHAIN_IMAGE_ACQUIRE_INFO};
    uint32_t index = 0;
    if (!Check(xrAcquireSwapchainImage(eye.Swapchain, &acquire, &index), "taking an eye's image"))
      return;
    eye.Acquired = true;
    XrSwapchainImageWaitInfo waitImage{XR_TYPE_SWAPCHAIN_IMAGE_WAIT_INFO};
    waitImage.timeout = XR_INFINITE_DURATION;
    if (!Check(xrWaitSwapchainImage(eye.Swapchain, &waitImage), "waiting for an eye's image"))
      return;

    const XrPosef &pose = s.Views[e].pose;
    const glm::vec3 local(pose.position.x, pose.position.y, pose.position.z);
    const glm::quat localRotation(pose.orientation.w, pose.orientation.x, pose.orientation.y, pose.orientation.z);
    const glm::vec3 world = origin + rig * local;
    const glm::quat worldRotation = rig * localRotation;
    const XrFovf &fov = s.Views[e].fov;
    eye.Target.RenderScene(Vector3(world.x, world.y, world.z), Vector4(worldRotation.x, worldRotation.y, worldRotation.z, worldRotation.w),
                           Vector4(fov.angleLeft, fov.angleRight, fov.angleUp, fov.angleDown), NearClip, FarClip);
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

void XRRig::OnDestroy() {
  if (m_Owner)
    Destroy();
  m_Owner = false;
}

// ---- XR: the game's view of it ----------------------------------------------------------------

bool XR::IsRunning() { return s_Session && s_Session->Running; }
bool XR::IsFocused() { return IsRunning() && s_Session->State == XR_SESSION_STATE_FOCUSED; }
std::string XR::GetRuntimeName() { return s_Session ? s_Session->RuntimeName : std::string(); }
std::string XR::GetSystemName() { return s_Session ? s_Session->SystemName : std::string(); }
XRPose XR::GetHeadPose() { return s_Session ? s_Session->Head : XRPose{}; }
XRPose XR::GetHandPose(XRHand hand) { return s_Session ? s_Session->Hands[(int)hand].GripPose : XRPose{}; }
XRPose XR::GetAimPose(XRHand hand) { return s_Session ? s_Session->Hands[(int)hand].AimPose : XRPose{}; }
float XR::GetTrigger(XRHand hand) { return s_Session ? s_Session->Hands[(int)hand].Trigger : 0.0f; }
float XR::GetGrip(XRHand hand) { return s_Session ? s_Session->Hands[(int)hand].Squeeze : 0.0f; }
Vector2 XR::GetThumbstick(XRHand hand) { return s_Session ? s_Session->Hands[(int)hand].Stick : Vector2(0.0f, 0.0f); }
bool XR::IsButtonDown(XRHand hand, XRButton button) {
  return s_Session && s_Session->Hands[(int)hand].Buttons[(int)button];
}

void XR::Vibrate(XRHand hand, float amplitude, float duration) {
  if (!IsFocused())
    return;
  XrHapticActionInfo info{XR_TYPE_HAPTIC_ACTION_INFO};
  info.action = s_Session->Haptic;
  info.subactionPath = s_Session->Hands[(int)hand].Path;
  XrHapticVibration vibration{XR_TYPE_HAPTIC_VIBRATION};
  vibration.amplitude = std::clamp(amplitude, 0.0f, 1.0f);
  vibration.duration = (XrDuration)(std::max(duration, 0.0f) * 1e9f);
  vibration.frequency = XR_FREQUENCY_UNSPECIFIED;
  xrApplyHapticFeedback(s_Session->Handle, &info, (const XrHapticBaseHeader *)&vibration);
}
