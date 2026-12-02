#include "XRHandModel.h"

using namespace XRDetail;

static const char *kFingers[5] = {"Thumb", "Index", "Middle", "Ring", "Little"};

void XRHandModel::OnStart() {
  if (Hand < 0) {
    const std::string name = GetName();
    Hand = name.find("Right") != std::string::npos || name.find("right") != std::string::npos ? 1 : 0;
  }
  m_Palm = FindChildByName("Palm");
  for (int f = 0; f < 5; ++f) {
    for (int b = 0; b < 3; ++b) {
      m_Bones[f][b] = FindChildByName(std::string(kFingers[f]) + " " + std::to_string(b + 1));
      m_Joints[f][b] = FindChildByName(std::string(kFingers[f]) + " Joint " + std::to_string(b + 1));
    }
    m_Tips[f] = FindChildByName(std::string(kFingers[f]) + " Tip");
  }
}

// (No lambdas in this class's methods: editors before CatEngine's fix took them for methods.)
static void SetShown(Object &piece, bool show) {
  if (piece)
    piece.SetActive(show);
}

void XRHandModel::Show(bool show) {
  if ((int)show == m_Shown)
    return;
  m_Shown = show;
  SetShown(m_Palm, show);
  for (int f = 0; f < 5; ++f) {
    for (int b = 0; b < 3; ++b) {
      SetShown(m_Bones[f][b], show);
      SetShown(m_Joints[f][b], show);
    }
    SetShown(m_Tips[f], show);
  }
}

static XRPose JointInWorld(const HandState &hand, int j) { return ToWorld(hand.Joints[(size_t)j]); }

static void SetRotation(Object &piece, const glm::quat &q) {
  const glm::vec3 euler = glm::eulerAngles(q);
  piece.transform().rotation() = Vector3(euler.x, euler.y, euler.z);
}

// A piece between two joints: at their middle, along the bone, as long as it.
static void PlaceBone(Object &piece, const XRPose &from, const XRPose &to, float thickness) {
  if (!piece)
    return;
  const glm::vec3 a = V(from.Position), b = V(to.Position);
  const glm::vec3 along = b - a;
  const float length = glm::length(along);
  if (length < 1e-4f)
    return;
  const glm::quat up = Q(from.Rotation); // (the joint's +Y: the back of the hand)
  // A cylinder's axis is its Y: turned onto the bone (-Z along it).
  const glm::quat look = glm::quatLookAt(along / length, up * glm::vec3(0, 1, 0)) *
                         glm::angleAxis(glm::radians(-90.0f), glm::vec3(1, 0, 0));
  piece.transform().position() = V((a + b) * 0.5f);
  SetRotation(piece, look);
  piece.transform().local_scale() = Vector3(thickness, length, thickness);
}

static void PlaceBall(Object &piece, const XRPose &at, float size) {
  if (!piece)
    return;
  piece.transform().position() = at.Position;
  piece.transform().local_scale() = Vector3(size, size, size);
}

void XRHandModel::OnUpdate(float) {
  const XRHand hand = (XRHand)std::clamp(Hand, 0, 1);
  const auto &state = Get().Hands[(size_t)hand];
  const bool show = XR::IsActive() && state.HasJoints;
  Show(show);
  if (!show)
    return;

  // The palm, fitted to this hand's joints: from the wrist to the knuckles (the fingers' first
  // joints), as wide as the index and little knuckles are apart. So every finger starts on its
  // front edge, whatever the hand's size.
  if (m_Palm) {
    const glm::vec3 wrist = V(JointInWorld(state, (int)XRHandJoint::Wrist).Position);
    const glm::vec3 index = V(JointInWorld(state, (int)XRHandJoint::IndexProximal).Position);
    const glm::vec3 little = V(JointInWorld(state, (int)XRHandJoint::LittleProximal).Position);
    const glm::vec3 knuckles = (index + little) * 0.5f;
    const glm::vec3 forward = knuckles - wrist;
    const float length = glm::length(forward);
    if (length > 1e-4f) {
      const glm::vec3 back = Q(JointInWorld(state, (int)XRHandJoint::Palm).Rotation) * glm::vec3(0, 1, 0);
      m_Palm.transform().position() = V((wrist + knuckles) * 0.5f);
      SetRotation(m_Palm, glm::quatLookAt(forward / length, back));
      m_Palm.transform().local_scale() = Vector3(glm::distance(index, little) + Thickness, PalmThickness, length);
    }
  }
  for (int f = 0; f < 5; ++f) {
    // The thumb's bones start at its metacarpal; the fingers' at the knuckle (their metacarpals
    // are inside the palm).
    const int first = f == 0 ? (int)XRHandJoint::ThumbMetacarpal : (int)XRHandJoint::IndexProximal + (f - 1) * 5;
    for (int b = 0; b < 3; ++b) {
      const float width = Thickness * (1.0f - b * 0.1f);
      PlaceBone(m_Bones[f][b], JointInWorld(state, first + b), JointInWorld(state, first + b + 1), width);
      PlaceBall(m_Joints[f][b], JointInWorld(state, first + b), width * (b == 0 ? 1.08f : 1.0f));
    }
    PlaceBall(m_Tips[f], JointInWorld(state, first + 3), Thickness * 0.8f);
  }
}
