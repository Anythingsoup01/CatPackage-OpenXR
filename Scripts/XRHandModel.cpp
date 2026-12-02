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
    for (int b = 0; b < 3; ++b)
      m_Bones[f][b] = FindChildByName(std::string(kFingers[f]) + " " + std::to_string(b + 1));
    m_Tips[f] = FindChildByName(std::string(kFingers[f]) + " Tip");
  }
}

void XRHandModel::Show(bool show) {
  if ((int)show == m_Shown)
    return;
  m_Shown = show;
  if (m_Palm)
    m_Palm.SetActive(show);
  for (int f = 0; f < 5; ++f) {
    for (Object &bone : m_Bones[f])
      if (bone)
        bone.SetActive(show);
    if (m_Tips[f])
      m_Tips[f].SetActive(show);
  }
}

// A piece placed between two joints: at their middle, along the bone, as long as it.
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
  const glm::vec3 euler = glm::eulerAngles(look);
  piece.transform().rotation() = Vector3(euler.x, euler.y, euler.z);
  piece.transform().local_scale() = Vector3(thickness, length, thickness);
}

static XRPose JointInWorld(const HandState &hand, XRHandJoint j) { return ToWorld(hand.Joints[(size_t)j]); }

void XRHandModel::OnUpdate(float) {
  const XRHand hand = (XRHand)std::clamp(Hand, 0, 1);
  const auto &state = Get().Hands[(size_t)hand];
  const bool show = XR::IsActive() && state.HasJoints;
  Show(show);
  if (!show)
    return;

  if (m_Palm) {
    const XRPose palm = JointInWorld(state, XRHandJoint::Palm);
    m_Palm.transform().position() = palm.Position;
    const glm::vec3 euler = glm::eulerAngles(Q(palm.Rotation));
    m_Palm.transform().rotation() = Vector3(euler.x, euler.y, euler.z);
    m_Palm.transform().local_scale() = Vector3(PalmWidth, Thickness * 1.1f, PalmWidth * 1.05f);
  }
  for (int f = 0; f < 5; ++f) {
    // The thumb's bones start at its metacarpal; the fingers' at the knuckle (their metacarpals
    // are inside the palm).
    const int first = f == 0 ? (int)XRHandJoint::ThumbMetacarpal : (int)XRHandJoint::IndexProximal + (f - 1) * 5;
    for (int b = 0; b < 3; ++b)
      PlaceBone(m_Bones[f][b], JointInWorld(state, (XRHandJoint)(first + b)), JointInWorld(state, (XRHandJoint)(first + b + 1)), Thickness * (1.0f - b * 0.1f));
    if (m_Tips[f]) {
      const XRPose tip = JointInWorld(state, (XRHandJoint)(first + 3));
      m_Tips[f].transform().position() = tip.Position;
      m_Tips[f].transform().local_scale() = Vector3(Thickness * 0.8f, Thickness * 0.8f, Thickness * 0.8f);
    }
  }
}
