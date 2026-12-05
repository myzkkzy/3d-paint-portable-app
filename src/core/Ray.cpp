#include "core/Ray.h"

#include "core/Camera.h"

#include <glm/geometric.hpp>
#include <glm/vec2.hpp>
#include <glm/vec3.hpp>

#include <cmath>

namespace ppa3d::core {

Ray viewportRay(const Camera& camera, glm::vec2 pixel, glm::vec2 viewport_size)
{
    // ピクセル → 正規化デバイス座標（−1〜1。y は下が +。Vulkan の画面と同じ）
    const glm::vec2 ndc = (pixel / viewport_size) * 2.0F - 1.0F;
    const float aspect = viewport_size.x / viewport_size.y;
    const float tan_half_fov = std::tan(camera.verticalFov * 0.5F);

    // カメラの向き（viewMatrix の lookAtRH と同じ作り方）
    const glm::vec3 forward = glm::normalize(camera.target - camera.position);
    const glm::vec3 right = glm::normalize(glm::cross(forward, camera.up));
    const glm::vec3 camera_up = glm::cross(right, forward);

    // 投影行列は y を反転しているので、画面の下（ndc.y が +）はカメラの下（−up）
    const glm::vec3 direction = forward + (right * (ndc.x * tan_half_fov * aspect))
                                - (camera_up * (ndc.y * tan_half_fov));
    return Ray{.origin = camera.position, .direction = glm::normalize(direction)};
}

} // namespace ppa3d::core
