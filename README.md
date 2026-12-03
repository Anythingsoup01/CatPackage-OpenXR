# OpenXR for CatEngine

> **Retired.** XR is built into CatEngine from script API 18: the XR Rig and the XR components
> (Grabbable, Locomotion, UI Pointer, Hand Model, Avatar), Settings > XR, Tools > XR Interaction
> Binds and the same script API (`XR::`, `XRAnchors`, `XRSimulator`) without this package. Engines
> with it don't offer or install this package. A project that used it: remove the package (Window >
> Package Manager), then put the engine's components where its scripts were (Create > XR > XR Rig
> makes a new rig). This package stays for older engines.

Virtual reality through OpenXR: SteamVR, Monado, WiVRn or any other OpenXR runtime.
A CatEngine package (install it from **Window > PackageManager**): it runs entirely as scripts on
the script core, with no engine changes.

## Requirements
- The **Vulkan** renderer (Settings > Graphics).
- The OpenXR loader on the system (`openxr` on Arch, `libopenxr-loader1` on Debian/Ubuntu).
- For a headset: an OpenXR runtime set as active. Without one, the simulator stands in.

## Setup
Right-click in the Hierarchy > **XR > XR Rig** (or drag `Prefabs/XR Rig` into the scene). It's the
whole rig, ready: the play area with **XRRig**, **XRUIPointer** and **XRLocomotion**, the **Head**
camera, block hands for the controllers, and a primitive hand model per hand. Then:
- For UI: a canvas in **World Space** mode, and an **Event System** in the scene.
- For things to pick up: **XRGrabbable** on them (with a Rigidbody 3D to throw them).

By hand instead: an empty object for the play area (its floor's centre) with those three scripts;
under it a **Camera** object named *Head* (the primary camera: the desktop shows it), and objects
named *Left Hand* / *Right Hand* that follow the controllers (or set the rig's Left Hand / Right Hand).

Play. The rig finds the headset by itself, and if there's none it keeps looking every couple of
seconds (switch it on any time); if it's switched off mid-game it picks it up again when it's back.

## Test scenes
Open them from `Packages/OpenXR/Scenes` in the Assets panel and press Play (with a headset, or with
the simulator: see below). Each has a status board showing what XR reports, live.

| Scene | Tests |
|---|---|
| XR_Playground | looking around, the hands following the controllers, walking, turning, teleporting, a ball to pick up |
| XR_UI | the laser pointer on a world-space panel: a button that counts clicks, a slider, a dropdown, a scrolling grid of buttons |
| XR_Interaction | grabbing and throwing (cubes and balls on a table, a stack to knock over), teleporting onto a platform, a ramp too steep to teleport onto, hand models and the gesture each hand makes on the status board (press H in the simulator; Demo Setup's *Show Hand Joints* draws the joints too) |

If the project plays its start scene (Project Settings > Scenes > Play From Start Scene), turn that
off to play the open scene. The sample scripts the scenes use are in `Samples/Scripts`
(XRStatusDisplay is handy in your own scenes too).

## The scripts
| Script | On | Does |
|---|---|---|
| XRRig | the play area | the session; head, controllers and hands; renders both eyes |
| XRUIPointer | the rig | world-space UI with your hands: a fingertip (or a controller's tip) touching a panel presses it, and drags while it stays; or a laser, the trigger (or a pinch) clicking and dragging. UI made touch-only (`XR::SetTouchOnly(root, true)`) takes only touch: lasers stop short of it |
| XRLocomotion | the rig | walk (left stick), snap or smooth turn (right stick), teleport (right stick forward, aim, let go) |
| XRGrabbable | an object | grab with the grip (or a fist), let go to drop or throw. Online (a Network Object on it, Transferable), grabbing takes it over: whoever holds it moves it for everyone, someone else's held object can't be taken, and letting go hands it back to the server, where it stays |
| XRAvatar | an avatar (an Avatar component) | the body follows this headset and hands: head, arms, fingers closing with the grip, legs stepping. Online (a Network Object, owned by its player), only the owner's copy follows its headset; everyone else sees it move. Your own head is kept out of your eyes (on render layer *Own Head Render Layer*, which the Head camera stops drawing) but shows in mirrors, and the rig's hand models hide while the body's hands stand in (*Hide Rig Hands*) |
| XRHandModel | a hand model under the rig | places its pieces on the hand's joints, finger by finger |

Their settings are in the Inspector: which hand points, laser length, move speed, snap angle,
teleport reach, grab radius, resolution scale, near / far clip, seated or standing...

## Scripting
`Assets` isn't on the include path: include it relative to your script, e.g. from
`Assets/Scripts/Player/Player.h`:
```cpp
#include "../../Packages/OpenXR/Scripts/XR.h"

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

## Interaction binds
*Tools > XR Interaction Binds* shows which controller input drives each of the rig's actions
(Trigger, Grip, Thumbstick, Primary Button...) for each controller type: Oculus Touch, Valve
Index, Vive wands, Windows Mixed Reality and the simple controller every runtime has. Add, change
or remove bindings there; they're saved in the project and the rig reads them when it starts
(scripts: `XRBindings::Load()`). An input only one hand has (X / Y, A / B on Touch) is bound to
that hand only.

## Hand tracking
Where the runtime supports `XR_EXT_hand_tracking`, tracked hands work in place of controllers: a
**pinch** is the trigger, a **fist** is the grip, and a ray from the shoulder through the pinch is
the aim, so the UI pointer, grabbing and everything else work with bare hands too.
- `XR::IsHandTracked`, `XR::GetJoint(hand, XRHandJoint::IndexTip)` (26 joints),
  `GetJointRadius`, `GetPinch`, `GetFist`.
- The rig's *Show Hand Joints* draws them.

### Fingers and gestures
```cpp
float curl = XR::GetFingerCurl(XRHand::Right, XRFinger::Index);    // 0 straight .. 1 curled
if (XR::IsFingerExtended(XRHand::Right, XRFinger::Index)) { /* pointing finger out */ }
float touch = XR::GetFingerPinch(XRHand::Left, XRFinger::Middle);  // thumb tip on the middle's: 1
if (XR::GestureStarted(XRHand::Left, XRGesture::ThumbsUp)) { /* once, as it's made */ }
if (XR::IsPalmFacingHead(XRHand::Left)) { /* show a wrist menu */ }
```
- Each finger (Thumb, Index, Middle, Ring, Little): `GetFingerCurl`, `IsFingerExtended`,
  `IsFingerCurled`, `GetFingerPinch` (the thumb against each fingertip, 0..1).
- Pinches, finger by finger: `IsPinching(hand, XRFinger::Ring)`, `PinchStarted`, `PinchEnded`,
  `GetPinchingFinger` (which one the thumb is on). A pinch holds from 0.8 until it drops under
  0.6, so it doesn't flicker at the edge.
- Gestures, with `GetGesture`, `IsGesture`, `GestureStarted`, `GestureEnded`, `GestureName`. A new
  shape counts once it has held for a few frames, so passing through one doesn't flicker it:

| Gesture | Shape |
|---|---|
| Open | every finger straight |
| Fist | the four fingers curled |
| Point | the index straight, the rest curled |
| Gun | thumb and index straight (an L), the rest curled |
| Peace | index and middle straight |
| Three | index, middle and ring straight |
| Four | the four fingers straight, the thumb tucked in |
| Horns | index and little straight, middle and ring curled |
| Call Me | thumb and little straight, the rest curled |
| Thumbs Up | a fist, the thumb straight and up |
| Pinch / OK | thumb on the index (OK: the other three straight) |
| Middle Pinch / Ring Pinch / Little Pinch | thumb on that finger |
- The palm: `GetPalmPose`, `GetPalmNormal`, `IsPalmFacingHead`.

### Hand models
The XR Rig prefab has a hand per side made of primitives, placed on the tracked joints every frame
by **XRHandModel**, so it bends finger by finger as yours do: a palm fitted to the hand (wrist to
knuckles, knuckle to knuckle, so the fingers start on its front edge), a cylinder per finger bone,
and a sphere on every joint and fingertip (bent fingers stay closed). While a hand is tracked its
block hand hides; when it's a controller again the block comes back and the model hides. Swap the
pieces' meshes and materials for your own (`Materials/XR Hand`): XRHandModel finds them by name
(*Palm*; *Index 1*, *Index 2*, *Index 3*; *Index Joint 1*, *2*, *3*; *Index Tip*... for Thumb,
Index, Middle, Ring, Little), and any can be left out.

With the rig's *Hand Models With Controllers* on, the models show with controllers too, posed from
them: the index on the trigger, the other fingers on the grip, the thumb down while it touches the
stick or buttons (and the block hands hide).

## Device
*Settings > OpenXR > Device* says which headset the game is made for (saved in the project):
- **Standard HMD** (the default): plain OpenXR, for any headset: head, controllers, and hand
  tracking where the runtime has it (`XR_EXT_hand_tracking`). No passthrough, no spatial anchors.
- **Quest 2 / Quest 3**: also passthrough and spatial anchors, where the runtime offers them.

Scripts can ask: `XR::GetDevice()`, `XR::IsQuest()`. `XRAnchors` still saves places in room space
on a Standard HMD.

## Passthrough
Needs *Device* set to a Quest. Tick the rig's *Passthrough* (or call `XR::SetPassthrough(true)`) to see the real room behind
the scene. Hide your virtual floor and walls while `XR::IsPassthroughOn()`. The rig uses the best
the runtime offers (`XR::GetPassthroughMode()`):
- **Layer**: `XR_FB_passthrough` (Quest over Link / Meta's runtime): the camera feed under the scene.
- **AlphaBlend**: a runtime with the alpha-blend mode (Monado, WiVRn): the Head camera's background
  goes transparent.
- **ChromaKey**: anything else, like SteamVR + ALVR. The background is painted the
  *ChromaKey* colour (green, ALVR's default) and ALVR swaps it for the camera: set ALVR's
  passthrough to *RGB chroma key* with that colour. Keep that colour out of your scene.
  Untick *ChromaKeyPassthrough* to have no passthrough at all there.

## Saved places (XRAnchors)
```cpp
XRAnchors::Save("Table", pose);            // a rig-relative pose
XRPose p; if (XRAnchors::Get("Table", p)) { /* p is where it is now, rig-relative */ }
XRAnchors::Erase("Table");
```
With `XR_FB_spatial_entity` (Quest) a saved place is a spatial anchor kept by the headset, so it
stays put in the room across sessions and recentering (`XRAnchors::GetPersistence()` is
SpatialAnchor). Otherwise it's kept in room (stage) space, in
`~/.local/share/CatEngine/<product>/xr_anchors.txt`: right as long as the play area isn't redone.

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
| H | tracked hands instead of controllers: the trigger's button pinches, the grip's makes a fist |

Scripts and tests can drive it too: `XRSimulator::SetHandPose`, `SetTrigger`, `SetGrip`,
`SetThumbstick`, `SetButton`, `SetHeadPose`, `SetHandTracking` (a tracked hand with each
finger's curl, and a pinch on any finger), then `XRSimulator::Release()`.

## Addons

Packages that add to this one are listed under it in the Package Manager (they're packages of
their own, with `AddonFor: [OpenXR, ...]`; one can add to several, and is listed under each).
Installing one installs whichever packages it needs that the project doesn't have.

- **XR Browser**: the Web Browser package's browser in a window of its own (Create > XR > Web
  Browser): touch, lasers, a thumbstick to scroll, a keyboard, a bar to move it by.

## How it works
Each eye is rendered with `RenderTexture::RenderScene` from the eye's pose and field of view, and
copied into the runtime's swapchain image with `RenderTexture::CopyToVulkanImage`, on the engine's
own Vulkan device (`Graphics::GetVulkanHandles`). The UI pointer uses `UIPointer::SetRay`, and the
laser, arc and joints are drawn with `Draw`. Needs script API 5.
