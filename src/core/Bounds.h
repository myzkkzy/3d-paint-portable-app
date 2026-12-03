#pragma once

// 軸に沿った箱（#32 で Mesh.h に置き、#33 でカメラのフレーミングに使うので分けた）

#include <glm/vec3.hpp>

namespace ppa3d::core {

struct Bounds
{
    glm::vec3 min{0.0F};
    glm::vec3 max{0.0F};
};

} // namespace ppa3d::core
