// Tools > XR Interaction Binds: which controller input drives which of the rig's actions, per
// controller type. Kept in the project (the OpenXR package's "Bindings" setting); the rig reads
// them when it starts, so a change shows on the next Play.

#include <CatScriptCore/ScriptInclude.h>

#include "../XRBindings.h"

#include <string>
#include <vector>

using namespace CatEngine;

namespace {

struct BindsWindowState {
  bool Loaded = false;
  std::vector<XRBindings::Binding> Bindings;
  int32_t Profile = 1; // (Oculus Touch first: the commonest)
};

BindsWindowState &State() {
  static BindsWindowState s_State;
  return s_State;
}

void Save() {
  Editor::SetPackageSetting("OpenXR", XRBindings::kSetting, XRBindings::Serialize(State().Bindings));
}

// The inputs of `profile` that can drive `action`.
std::vector<const XRBindings::Input *> FittingInputs(const XRBindings::Profile &profile, const XRBindings::Action &action) {
  std::vector<const XRBindings::Input *> out;
  for (const XRBindings::Input &input : profile.Inputs)
    if (XRBindings::Fits(action.Type, input.Type))
      out.push_back(&input);
  return out;
}

void DrawBinding(XRBindings::Binding &binding, const XRBindings::Profile &profile, const XRBindings::Action &action, bool &remove,
                 bool &changed) {
  const std::vector<const XRBindings::Input *> inputs = FittingInputs(profile, action);
  std::vector<std::string> names;
  int32_t current = -1;
  for (size_t i = 0; i < inputs.size(); ++i) {
    std::string name = inputs[i]->Path;
    if (inputs[i]->On != XRBindings::Hands::Both)
      name += std::string(" (") + XRBindings::HandsName(inputs[i]->On) + " only)";
    names.push_back(name);
    if (binding.Input == inputs[i]->Path)
      current = (int32_t)i;
  }
  if (current < 0) { // (one this controller doesn't have: shown so it can be changed or removed)
    names.insert(names.begin(), binding.Input + " (not on this controller)");
    current = 0;
  }
  const int32_t shownBefore = current;
  if (Editor::Dropdown("Input", current, names) && current != shownBefore) {
    const size_t offset = names.size() - inputs.size();
    if ((size_t)current >= offset) {
      const XRBindings::Input *input = inputs[current - offset];
      binding.Input = input->Path;
      if (input->On != XRBindings::Hands::Both)
        binding.On = input->On; // (an input one hand has can't be bound on both)
      changed = true;
    }
  }
  int32_t hand = (int32_t)binding.On;
  const XRBindings::Input *input = XRBindings::FindInput(profile, binding.Input);
  if (Editor::Dropdown("Hand", hand, {"Both", "Left", "Right"}) && hand != (int32_t)binding.On) {
    const auto wanted = (XRBindings::Hands)hand;
    if (input && input->On != XRBindings::Hands::Both && wanted != input->On)
      Console::Warning("XR Interaction Binds: {} is only on the {} controller.", binding.Input, XRBindings::HandsName(input->On));
    else {
      binding.On = wanted;
      changed = true;
    }
  }
  if (Editor::Button("Remove"))
    remove = true;
  Editor::Spacing(4.0f);
}

void DrawBindsWindow() {
  BindsWindowState &s = State();
  if (!s.Loaded) {
    s.Bindings = XRBindings::Load();
    s.Loaded = true;
  }
  const auto &profiles = XRBindings::Profiles();
  std::vector<std::string> profileNames;
  for (const auto &p : profiles)
    profileNames.push_back(p.Name);
  Editor::HelpBox("Which controller input drives each of the XR Rig's actions. Saved in the project; "
                  "a running game picks them up on the next Play.");
  Editor::Dropdown("Controller", s.Profile, profileNames);
  s.Profile = std::clamp(s.Profile, 0, (int32_t)profiles.size() - 1);
  const XRBindings::Profile &profile = profiles[s.Profile];
  Editor::Label(profile.Path);
  Editor::Separator();

  bool changed = false;
  for (const XRBindings::Action &action : XRBindings::Actions()) {
    int count = 0;
    for (const auto &b : s.Bindings)
      count += b.Profile == profile.Path && b.Action == action.Name;
    const std::string title = std::string(action.Label) + (count ? "  (" + std::to_string(count) + ")" : "  (unbound)");
    Editor::PushID(action.Name);
    if (Editor::BeginFoldout(title)) {
      for (size_t i = 0; i < s.Bindings.size(); ++i) {
        XRBindings::Binding &b = s.Bindings[i];
        if (b.Profile != profile.Path || b.Action != action.Name)
          continue;
        bool remove = false;
        Editor::PushID(std::to_string(i));
        DrawBinding(b, profile, action, remove, changed);
        Editor::PopID();
        if (remove) {
          s.Bindings.erase(s.Bindings.begin() + (std::ptrdiff_t)i);
          changed = true;
          break; // (drawn again next frame)
        }
      }
      const std::vector<const XRBindings::Input *> inputs = FittingInputs(profile, action);
      if (inputs.empty()) {
        Editor::Label("This controller has nothing that can drive it.");
      } else if (Editor::Button("Add Binding")) {
        s.Bindings.push_back({profile.Path, action.Name, inputs.front()->On, inputs.front()->Path});
        changed = true;
      }
      Editor::EndFoldout();
    }
    Editor::PopID();
  }

  Editor::Separator();
  if (Editor::Button(std::string("Reset ") + profile.Name + " to Defaults")) {
    std::erase_if(s.Bindings, [&](const auto &b) { return b.Profile == profile.Path; });
    for (const auto &b : XRBindings::Defaults())
      if (b.Profile == profile.Path)
        s.Bindings.push_back(b);
    changed = true;
  }
  if (Editor::Button("Reset All to Defaults")) {
    s.Bindings = XRBindings::Defaults();
    changed = true;
  }
  if (changed)
    Save();
}

void OpenBindsWindow() {
  State().Loaded = false; // (read again: the project may have changed)
  Editor::OpenWindow("XR Interaction Binds");
}

} // namespace

CE_MENU_ITEM("Tools/XR Interaction Binds", "", OpenBindsWindow);
CE_EDITOR_WINDOW("XR Interaction Binds", DrawBindsWindow);
