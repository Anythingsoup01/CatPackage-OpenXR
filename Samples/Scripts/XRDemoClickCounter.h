#pragma once

#include <CatScriptCore/ScriptInclude.h>

using namespace CatEngine;

// Sample: put on a UI Button. Each click (the laser's trigger, a pinch, or the mouse) counts, shown
// on the button's own label.
class XRDemoClickCounter : public Object {
public:
  void OnPointerClick(int button, int clickCount);

private:
  int m_Clicks = 0;
};
