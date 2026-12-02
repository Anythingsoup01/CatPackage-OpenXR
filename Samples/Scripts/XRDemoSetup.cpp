#include "XRDemoSetup.h"

#include "../../Scripts/XRLocomotion.h"

void XRDemoSetup::OnStart() {
  Object rig = Object::FindObjectByName("XR Rig");
  if (!rig)
    return;
  if (XRRig *r = rig.GetScript<XRRig>())
    r->ShowHandJoints = ShowHandJoints;
  if (XRLocomotion *l = rig.GetScript<XRLocomotion>())
    l->TurnMode = TurnMode;
}
