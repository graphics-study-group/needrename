#pragma once
#include <Render/RenderSystem/SceneDataManager.h>
#include <array>
#include <cmath>
#include <gtc/matrix_transform.hpp>
#include <optional>

namespace Engine::RenderSystemState {
    using PointShadowViews = std::array<glm::mat4, SceneDataManager::POINT_SHADOW_FACES>;
    inline std::optional<PointShadowViews> BuildPointShadowViews(glm::vec3 position, float near_plane, float range) {
        constexpr float size = SceneDataManager::POINT_SHADOW_SIZE;
        constexpr float inner = size - 2 * SceneDataManager::POINT_SHADOW_BORDER;
        if (!(near_plane > 0 && range > near_plane)) return std::nullopt;
        auto projection = glm::perspectiveRH_ZO(2.0f * std::atan(size / inner), 1.0f, near_plane, range);
#if defined(ENGINE_RHI_BACKEND_VULKAN)
        projection[1][1] *= -1;
#endif
        PointShadowViews result;
        for (size_t i = 0; i < result.size(); ++i) {
            glm::vec3 axis{0};
            axis[static_cast<int>(i / 2)] = i % 2 ? -1.0f : 1.0f;
            auto up = i < 4 ? glm::vec3{0, 0, 1} : glm::vec3{0, 1, 0};
            auto &vp = result[i];
            vp = projection * glm::lookAtRH(glm::vec3{0}, axis, up) * glm::translate(glm::mat4{1}, -position);
            for (int j = 0; j < 4; ++j)
                for (int k = 0; k < 4; ++k)
                    if (!std::isfinite(vp[j][k])) return std::nullopt;
        }
        return result;
    }
} // namespace Engine::RenderSystemState
