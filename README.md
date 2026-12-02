# OpenXR for CatEngine

Virtual reality through OpenXR: SteamVR, Monado, WiVRn or any other OpenXR runtime.
A CatEngine package (install it from **Window > PackageManager**): it runs entirely as scripts on
the script core, with no engine changes.

## Requirements
- The **Vulkan** renderer (Settings > Graphics).
- The OpenXR loader on the system (`openxr` on Arch, `libopenxr-loader1` on Debian/Ubuntu).
- For a headset: an OpenXR runtime set as active. Without one, the simulator stands in.

## Setup
1. An empty object for the play area (its floor's centre): add **XRRig**, **XRUIPointer** and
   **XRLocomotion** to it.
2. Under it, a **Camera** object for the head (make it the primary camera: the desktop shows it).
3. Optionally, objects for the hands under the rig too, set as the rig's Left Hand / Right Hand
   (put a model on them, or anything that should follow the controllers).
4. For UI: a canvas in **World Space** mode, and an **Event System** in the scene.
5. For things to pick up: **XRGrabbable** on them (with a Rigidbody 3D to throw them).

Play. The rig finds the headset by itself, and if there's none it keeps looking every couple of
seconds (switch it on any time); if it's switched off mid-game it picks it up again when it's back.

## Test scenes
Open them from `Packages/OpenXR/Scenes` in the Assets panel and press Play (with a headset, or with
the simulator: see below). Each has a status board showing what XR reports, live.

| Scene | Tests |
|---|---|
| XR_Playground | looking around, the hands following the controllers, walking, turning, teleporting, a ball to pick up |
| XR_UI | the laser pointer on a world-space panel: a button that counts clicks, a slider, a dropdown, a scrolling grid of buttons |
| XR_Interaction | grabbing and throwing (cubes and balls on a table, a stack to knock over), teleporting onto a platform, a ramp too steep to teleport onto, tracked hands' joints drawn |

If the project plays its start scene (Project Settings > Scenes > Play From Start Scene), turn that
off to play the open scene. The sample scripts the scenes use are in `Samples/Scripts`
(XRStatusDisplay is handy in your own scenes too).

## The scripts
| Script | On | Does |
|---|---|---|
| XRRig | the play area | the session; head, controllers and hands; renders both eyes |
| XRUIPointer | the rig | a laser at world-space UI: the trigger (or a pinch) clicks, drags sliders and scrollbars |
| XRLocomotion | the rig | walk (left stick), snap or smooth turn (right stick), teleport (right stick forward, aim, let go) |
| XRGrabbable | an object | grab with the grip (or a fist), let go to drop or throw |

Their settings are in the Inspector: which hand points, laser length, move speed, snap angle,
teleport reach, grab radius, resolution scale, near / far clip, seated or standing...

## Scripting
```cpp
#include "Packages/OpenXR/Scripts/XR.h"

if (XR::IsActive()) {
  XRPose aim = XR::ToWorld(XR::GetAimPose(XRHand::Right));         // rig-relative -> world
  if (XR::WasPressed(XRHand::Right, XRButton::Trigger)) { /* fire along aim */ }
  CatEngine::Vector2 stick = XR::GetThumbstick(XRHand::Left);
  if (XR::IsButtonDown(XRHand::Right, XRButton::Primary)) { /* A */ }
  if (XR::IsTouched(XRHand::Right, XRTouch::Trigger)) { /* finger on the trigger */ }
  XR::Vibrate(XRHand::Right, 0.5f, 0.1f);
}
```
- Poses: `GetHeadPose`, `GetHandPose` (the grip), `GetAimPose` (the pointer), `ToWorld`, `GetHandVelocity`.
- Buttons: `IsButtonDown`, `WasPressed`, `WasReleased` for Primary, Secondary, Menu,
  ThumbstickClick, Trigger, Grip; `GetTrigger`, `GetGrip`, `GetThumbstick`, `IsTouched`.
- Controllers: `GetInputSource` (controller, hand tracking, simulated), `GetControllerProfile`.
- Bindings are suggested for Oculus Touch, Valve Index, HTC Vive, Windows Mixed Reality and the
  simple controller.

## Hand tracking
Where the runtime supports `XR_EXT_hand_tracking`, tracked hands work in place of controllers: a
**pinch** is the trigger, a **fist** is the grip, and a ray from the shoulder through the pinch is
the aim, so the UI pointer, grabbing and everything else work with bare hands too.
- `XR::IsHandTracked`, `XR::GetJoint(hand, XRHandJoint::IndexTip)` (26 joints),
  `GetJointRadius`, `GetPinch`, `GetFist`.
- The rig's *Show Hand Joints* draws them.

## The simulator (no headset)
With the rig's *Simulator* at 1 (when there's no headset: the default) or 2 (always):

| Input | Does |
|---|---|
| right mouse button held + move | look around |
| left mouse button | right trigger (with Shift: left) |
| G / F | right / left grip |
| WASD | left thumbstick (walk) |
| arrow keys | right thumbstick (turn; up to aim a teleport) |
| 1 / 2 | primary / secondary button |
| Tab | menu |

Scripts and tests can drive it too: `XRSimulator::SetHandPose`, `SetTrigger`, `SetGrip`,
`SetThumbstick`, `SetButton`, `SetHeadPose`, then `XRSimulator::Release()`.

## How it works
Each eye is rendered with `RenderTexture::RenderScene` from the eye's pose and field of view, and
copied into the runtime's swapchain image with `RenderTexture::CopyToVulkanImage`, on the engine's
own Vulkan device (`Graphics::GetVulkanHandles`). The UI pointer uses `UIPointer::SetRay`, and the
laser, arc and joints are drawn with `Draw`. Needs script API 5.
