#include "XRLocomotion.h"

using namespace XRDetail;

void XRLocomotion::TurnAroundHead(float degrees) {
  glm::vec3 rigPos;
  glm::quat rigRot;
  if (!RigTransform(rigPos, rigRot))
    return;
  const glm::vec3 head = V(XR::ToWorld(XR::GetHeadPose()).Position);
  const glm::quat turn = glm::angleAxis(glm::radians(degrees), glm::vec3(0, 1, 0));
  const glm::quat rotation = turn * rigRot;
  const glm::vec3 position = head + turn * (rigPos - head); // (the head stays where it is)
  transform().position() = V(position);
  const glm::vec3 euler = glm::eulerAngles(rotation);
  transform().rotation() = Vector3(euler.x, euler.y, euler.z);
}

void XRLocomotion::OnUpdate(float ts) {
  if (!XR::IsActive())
    return;
  const XRHand moveHand = MoveHand == 1 ? XRHand::Right : XRHand::Left;
  const XRHand turnHand = moveHand == XRHand::Left ? XRHand::Right : XRHand::Left;
  const XRPose head = XR::ToWorld(XR::GetHeadPose());

  // Walking: on the ground plane, the way the head faces.
  const Vector2 move = XR::GetThumbstick(moveHand);
  if (Walk && head.Valid && std::sqrt(move.X * move.X + move.Y * move.Y) > 0.15f) {
    glm::vec3 forward = Q(head.Rotation) * glm::vec3(0, 0, -1);
    forward.y = 0.0f;
    if (glm::length(forward) > 1e-4f) {
      forward = glm::normalize(forward);
      const glm::vec3 right = glm::cross(forward, glm::vec3(0, 1, 0));
      const glm::vec3 step = (forward * move.Y + right * move.X) * MoveSpeed * ts;
      transform().position() = V(V(transform().position()) + step);
    }
  }

  const Vector2 turn = XR::GetThumbstick(turnHand);
  HandState &aimingHand = Get().Hands[(size_t)turnHand];

  // Teleport: forward on the stick aims, letting go jumps.
  if (Teleport && !m_Aiming && turn.Y > 0.7f && !aimingHand.Holding)
    m_Aiming = true;
  if (m_Aiming) {
    aimingHand.Teleporting = true;
    const XRPose aim = XR::ToWorld(XR::GetAimPose(turnHand));
    m_TargetValid = false;
    if (aim.Valid) {
      glm::vec3 p = V(aim.Position);
      glm::vec3 v = Q(aim.Rotation) * glm::vec3(0, 0, -1) * TeleportReach;
      std::vector<glm::vec3> arc{p};
      const float minNormalY = std::cos(glm::radians(MaxGroundSlope));
      for (int i = 0; i < 90; ++i) {
        const float dt = 0.03f;
        const glm::vec3 next = p + v * dt;
        v.y -= 9.81f * dt;
        Physics::RayHit hit;
        if (Physics::RayCast(Physics::Dimension::Three, V(p), V(next), hit)) {
          arc.push_back(V(hit.Point));
          m_Target = V(hit.Point);
          m_TargetValid = hit.Normal.Y >= minNormalY;
          break;
        }
        arc.push_back(next);
        p = next;
      }
      const Vector4 color = m_TargetValid ? Vector4(0.3f, 1.0f, 0.5f, 1.0f) : Vector4(1.0f, 0.35f, 0.3f, 1.0f);
      for (size_t i = 1; i < arc.size(); ++i)
        Draw::Line(V(arc[i - 1]), V(arc[i]), color);
      if (m_TargetValid) {
        Draw::Circle(V(m_Target + glm::vec3(0, 0.01f, 0)), {0, 1, 0}, 0.3f, color, 32);
        Draw::Circle(V(m_Target + glm::vec3(0, 0.01f, 0)), {0, 1, 0}, 0.05f, color, 12);
      }
    }
    if (turn.Y < 0.3f) { // let go: there (the head over the spot, the floor on the ground)
      if (m_TargetValid && head.Valid) {
        const glm::vec3 rig = V(transform().position());
        transform().position() = V(glm::vec3(rig.x + m_Target.x - head.Position.X, m_Target.y, rig.z + m_Target.z - head.Position.Z));
        XR::Vibrate(turnHand, 0.3f, 0.05f);
      }
      m_Aiming = false;
      aimingHand.Teleporting = false;
    }
    return; // (no turning while aiming)
  }

  // Turning.
  if (TurnMode == 0) {
    if (m_SnapReady && std::fabs(turn.X) > 0.7f) {
      TurnAroundHead(turn.X > 0.0f ? -SnapAngle : SnapAngle);
      m_SnapReady = false;
    } else if (std::fabs(turn.X) < 0.3f) {
      m_SnapReady = true;
    }
  } else if (TurnMode == 1 && std::fabs(turn.X) > 0.15f) {
    TurnAroundHead(-turn.X * TurnSpeed * ts);
  }
}
