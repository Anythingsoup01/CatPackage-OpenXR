#include "XRDemoClickCounter.h"

#include <format>

void XRDemoClickCounter::OnPointerClick(int, int) {
  ++m_Clicks;
  if (Text label = GetComponentInChildren<Text>())
    label.text() = std::format("Clicked {} time{}", m_Clicks, m_Clicks == 1 ? "" : "s");
}
