#pragma once

// The rig's input bindings: which controller input drives which action, per controller type
// (OpenXR "interaction profile"). Plain helpers, not a script.
//
// The project's own bindings are edited in Tools > XR Interaction Binds and kept in the project
// (the OpenXR package's "Bindings" setting); a project that never changed them uses Defaults().
// The rig reads them when it starts; the runtime may still let the player rebind (SteamVR does).

#include <CatScriptCore/ScriptInclude.h>

#include <algorithm>
#include <cstdint>
#include <sstream>
#include <string>
#include <vector>

namespace XRBindings {

// What an action reads (or, for Haptic, drives).
enum class Kind { Pose, Float, Bool, Vector2, Haptic };

struct Action {
  const char *Name;  // the OpenXR action name (the rig's own)
  const char *Label; // shown to people
  Kind Type;
};

// The rig's actions, in the order it makes them.
inline const std::vector<Action> &Actions() {
  static const std::vector<Action> actions = {
      {"grip_pose", "Hand", Kind::Pose},
      {"aim_pose", "Pointer", Kind::Pose},
      {"trigger", "Trigger", Kind::Float},
      {"squeeze", "Grip", Kind::Float},
      {"thumbstick", "Thumbstick", Kind::Vector2},
      {"primary", "Primary Button", Kind::Bool},
      {"secondary", "Secondary Button", Kind::Bool},
      {"menu", "Menu", Kind::Bool},
      {"thumbstick_click", "Thumbstick Click", Kind::Bool},
      {"trigger_touch", "Trigger Touch", Kind::Bool},
      {"thumbstick_touch", "Thumbstick Touch", Kind::Bool},
      {"primary_touch", "Primary Touch", Kind::Bool},
      {"secondary_touch", "Secondary Touch", Kind::Bool},
      {"haptic", "Vibration", Kind::Haptic},
  };
  return actions;
}

inline const Action *FindAction(const std::string &name) {
  for (const Action &a : Actions())
    if (name == a.Name)
      return &a;
  return nullptr;
}

// Which hands a binding (or an input) is for.
enum class Hands { Both = 0, Left = 1, Right = 2 };
inline const char *HandsName(Hands h) { return h == Hands::Left ? "Left" : h == Hands::Right ? "Right" : "Both"; }

// One input on a controller: its path under /user/hand/<hand>/ and what it gives.
struct Input {
  const char *Path; // "input/trigger/value"
  Kind Type;        // Float for values, Bool for clicks and touches
  Hands On = Hands::Both;
};

struct Profile {
  const char *Path; // "/interaction_profiles/oculus/touch_controller"
  const char *Name; // "Oculus Touch (Quest, Rift)"
  std::vector<Input> Inputs;
};

// The controller types the rig suggests bindings for, and their inputs (from the OpenXR spec).
inline const std::vector<Profile> &Profiles() {
  using K = Kind;
  static const std::vector<Profile> profiles = {
      {"/interaction_profiles/khr/simple_controller",
       "Simple Controller (any runtime)",
       {{"input/select/click", K::Bool}, {"input/menu/click", K::Bool}, {"input/grip/pose", K::Pose},
        {"input/aim/pose", K::Pose}, {"output/haptic", K::Haptic}}},
      {"/interaction_profiles/oculus/touch_controller",
       "Oculus Touch (Quest, Rift)",
       {{"input/x/click", K::Bool, Hands::Left},     {"input/x/touch", K::Bool, Hands::Left},
        {"input/y/click", K::Bool, Hands::Left},     {"input/y/touch", K::Bool, Hands::Left},
        {"input/menu/click", K::Bool, Hands::Left},  {"input/a/click", K::Bool, Hands::Right},
        {"input/a/touch", K::Bool, Hands::Right},    {"input/b/click", K::Bool, Hands::Right},
        {"input/b/touch", K::Bool, Hands::Right},    {"input/squeeze/value", K::Float},
        {"input/trigger/value", K::Float},           {"input/trigger/touch", K::Bool},
        {"input/thumbstick", K::Vector2},            {"input/thumbstick/click", K::Bool},
        {"input/thumbstick/touch", K::Bool},         {"input/thumbrest/touch", K::Bool},
        {"input/grip/pose", K::Pose},                {"input/aim/pose", K::Pose},
        {"output/haptic", K::Haptic}}},
      {"/interaction_profiles/valve/index_controller",
       "Valve Index",
       {{"input/system/click", K::Bool},   {"input/system/touch", K::Bool},     {"input/a/click", K::Bool},
        {"input/a/touch", K::Bool},        {"input/b/click", K::Bool},          {"input/b/touch", K::Bool},
        {"input/squeeze/value", K::Float}, {"input/squeeze/force", K::Float},   {"input/trigger/click", K::Bool},
        {"input/trigger/value", K::Float}, {"input/trigger/touch", K::Bool},    {"input/thumbstick", K::Vector2},
        {"input/thumbstick/click", K::Bool}, {"input/thumbstick/touch", K::Bool}, {"input/trackpad", K::Vector2},
        {"input/trackpad/force", K::Float}, {"input/trackpad/touch", K::Bool},  {"input/grip/pose", K::Pose},
        {"input/aim/pose", K::Pose},       {"output/haptic", K::Haptic}}},
      {"/interaction_profiles/htc/vive_controller",
       "HTC Vive Wand",
       {{"input/system/click", K::Bool},  {"input/squeeze/click", K::Bool},  {"input/menu/click", K::Bool},
        {"input/trigger/click", K::Bool}, {"input/trigger/value", K::Float}, {"input/trackpad", K::Vector2},
        {"input/trackpad/click", K::Bool}, {"input/trackpad/touch", K::Bool}, {"input/grip/pose", K::Pose},
        {"input/aim/pose", K::Pose},      {"output/haptic", K::Haptic}}},
      {"/interaction_profiles/microsoft/motion_controller",
       "Windows Mixed Reality",
       {{"input/menu/click", K::Bool},     {"input/squeeze/click", K::Bool},   {"input/trigger/value", K::Float},
        {"input/thumbstick", K::Vector2},  {"input/thumbstick/click", K::Bool}, {"input/trackpad", K::Vector2},
        {"input/trackpad/click", K::Bool}, {"input/trackpad/touch", K::Bool},  {"input/grip/pose", K::Pose},
        {"input/aim/pose", K::Pose},       {"output/haptic", K::Haptic}}},
  };
  return profiles;
}

// An input on a controller type (null: it has none by that path).
inline const Input *FindInput(const Profile &profile, const std::string &path) {
  for (const Input &i : profile.Inputs)
    if (path == i.Path)
      return &i;
  return nullptr;
}

// Can an input of this kind drive an action of that kind? (Runtimes turn values into clicks
// with a threshold, and clicks into 0 / 1.)
inline bool Fits(Kind action, Kind input) {
  if (action == Kind::Float || action == Kind::Bool)
    return input == Kind::Float || input == Kind::Bool;
  return action == input;
}

// One binding: on this controller type, this input drives this action.
struct Binding {
  std::string Profile; // its path
  std::string Action;  // its name
  Hands On = Hands::Both;
  std::string Input; // "input/trigger/value"
};

// The rig's own bindings, for a project that hasn't changed them.
inline std::vector<Binding> Defaults() {
  std::vector<Binding> out;
  auto add = [&](const char *profile, const char *action, const char *input, Hands on = Hands::Both) {
    out.push_back({std::string("/interaction_profiles/") + profile, action, on, input});
  };
  auto common = [&](const char *p) {
    add(p, "grip_pose", "input/grip/pose");
    add(p, "aim_pose", "input/aim/pose");
    add(p, "haptic", "output/haptic");
  };
  { // the simplest: every runtime has it
    const char *p = "khr/simple_controller";
    common(p);
    add(p, "trigger", "input/select/click");
    add(p, "menu", "input/menu/click");
  }
  { // Quest / Rift
    const char *p = "oculus/touch_controller";
    common(p);
    add(p, "trigger", "input/trigger/value");
    add(p, "squeeze", "input/squeeze/value");
    add(p, "thumbstick", "input/thumbstick");
    add(p, "thumbstick_click", "input/thumbstick/click");
    add(p, "trigger_touch", "input/trigger/touch");
    add(p, "thumbstick_touch", "input/thumbstick/touch");
    add(p, "primary", "input/x/click", Hands::Left);
    add(p, "secondary", "input/y/click", Hands::Left);
    add(p, "primary_touch", "input/x/touch", Hands::Left);
    add(p, "secondary_touch", "input/y/touch", Hands::Left);
    add(p, "primary", "input/a/click", Hands::Right);
    add(p, "secondary", "input/b/click", Hands::Right);
    add(p, "primary_touch", "input/a/touch", Hands::Right);
    add(p, "secondary_touch", "input/b/touch", Hands::Right);
    add(p, "menu", "input/menu/click", Hands::Left);
  }
  { // Valve Index
    const char *p = "valve/index_controller";
    common(p);
    add(p, "trigger", "input/trigger/value");
    add(p, "squeeze", "input/squeeze/value");
    add(p, "thumbstick", "input/thumbstick");
    add(p, "thumbstick_click", "input/thumbstick/click");
    add(p, "trigger_touch", "input/trigger/touch");
    add(p, "thumbstick_touch", "input/thumbstick/touch");
    add(p, "primary", "input/a/click");
    add(p, "secondary", "input/b/click");
    add(p, "primary_touch", "input/a/touch");
    add(p, "secondary_touch", "input/b/touch");
    add(p, "menu", "input/system/click");
  }
  { // HTC Vive wands
    const char *p = "htc/vive_controller";
    common(p);
    add(p, "trigger", "input/trigger/value");
    add(p, "squeeze", "input/squeeze/click");
    add(p, "thumbstick", "input/trackpad");
    add(p, "thumbstick_click", "input/trackpad/click");
    add(p, "thumbstick_touch", "input/trackpad/touch");
    add(p, "menu", "input/menu/click");
  }
  { // Windows Mixed Reality
    const char *p = "microsoft/motion_controller";
    common(p);
    add(p, "trigger", "input/trigger/value");
    add(p, "squeeze", "input/squeeze/click");
    add(p, "thumbstick", "input/thumbstick");
    add(p, "thumbstick_click", "input/thumbstick/click");
    add(p, "menu", "input/menu/click");
  }
  return out;
}

// Kept as text, a binding a line: "<profile> <action> <Both|Left|Right> <input>".
inline std::string Serialize(const std::vector<Binding> &bindings) {
  std::string out = "# Tools > XR Interaction Binds\n"; // (also: an empty list isn't "unchanged")
  for (const Binding &b : bindings)
    out += b.Profile + " " + b.Action + " " + HandsName(b.On) + " " + b.Input + "\n";
  return out;
}

inline std::vector<Binding> Parse(const std::string &text) {
  std::vector<Binding> out;
  std::istringstream lines(text);
  for (std::string line; std::getline(lines, line);) {
    std::istringstream words(line);
    Binding b;
    std::string hands;
    if (!(words >> b.Profile >> b.Action >> hands >> b.Input))
      continue;
    b.On = hands == "Left" ? Hands::Left : hands == "Right" ? Hands::Right : Hands::Both;
    out.push_back(std::move(b));
  }
  return out;
}

constexpr const char *kSetting = "Bindings"; // (the OpenXR package's setting they're kept in)

// The project's bindings (Tools > XR Interaction Binds), or the defaults.
inline std::vector<Binding> Load() {
  const std::string text = CatEngine::Application::GetPackageSetting("OpenXR", kSetting);
  return text.empty() ? Defaults() : Parse(text);
}

} // namespace XRBindings
