#pragma once

#include <CatScriptCore/ScriptInclude.h>

using namespace CatEngine;

// Sample: put on a UI Slider. Its value is shown on the Text named in Label (a sibling or anything:
// found by name).
class XRDemoSliderReadout : public Object {
public:
  void OnValueChanged(float value);

public:
  std::string Label = "Slider Value";
};
