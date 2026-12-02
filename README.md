# OpenXR for CatEngine

Virtual reality through OpenXR: SteamVR, Monado, WiVRn or any other OpenXR runtime.
This is a CatEngine package: install it from **Window > Package Manager**. It runs entirely as
scripts on the script core, with no engine changes.

## Requirements
- The **Vulkan** renderer (Settings > Graphics).
- The OpenXR loader on the system (`openxr` on Arch, `libopenxr-loader1` on Debian/Ubuntu).
- An OpenXR runtime set as active, with a headset connected.

## Setup
1. Make an empty object for the play area (its floor's centre). Add the **XRRig** script.
2. Under it, a **Camera** object for the head (the primary camera: the desktop window shows it).
3. Optionally, objects for the left and right hands under the rig too. Set them on the rig.
4. Play. The headset shows the scene from the head, and the hands follow the controllers.

Move or turn the rig to move the player. *Standing Space* off makes the rig's origin the head's
starting point (seated) instead of the floor.

## Scripting
```cpp
#include "Packages/OpenXR/Scripts/XR.h"

if (XR::IsRunning()) {
  XRPose aim = XR::GetAimPose(XRHand::Right);   // relative to the rig
  if (XR::GetTrigger(XRHand::Right) > 0.8f) { /* fire along aim */ }
  Vector2 move = XR::GetThumbstick(XRHand::Left);
  if (XR::IsButtonDown(XRHand::Right, XRButton::Primary)) { /* A */ }
  XR::Vibrate(XRHand::Right, 0.5f, 0.1f);
}
```
Bindings are suggested for the simple controller, Oculus Touch, Valve Index and HTC Vive wands.

## How it works
Each eye is rendered with `RenderTexture::RenderScene` from the eye's pose and field of view, and
copied into the runtime's swapchain image with `RenderTexture::CopyToVulkanImage`. The session is
created on the engine's own Vulkan device (`Graphics::GetVulkanHandles`). Frames are ended on the
next update, once the engine has submitted the rendering.
