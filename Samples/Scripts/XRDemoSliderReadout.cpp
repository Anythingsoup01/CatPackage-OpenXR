#include "XRDemoSliderReadout.h"

#include <format>

void XRDemoSliderReadout::OnValueChanged(float value) {
  Object label = Object::FindObjectByName(Label);
  if (label && label.HasComponent<Text>())
    label.GetComponent<Text>().text() = std::format("Slider: {:.0f}%", value * 100.0f);
}
