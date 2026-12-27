#ifndef FRAMEWORK_SCENE_LEVELASSET_INCLUDED
#define FRAMEWORK_SCENE_LEVELASSET_INCLUDED

#include "Framework/framework_export.h"
#include <memory>
#include <vector>

#include <AnnoRefl/macros.h>

#include "SceneAsset.h"
#include <Asset/AssetRef.h>
#include <Framework/World/Handle.h>

namespace Engine {
    class Camera;

    /**
     * @brief Scene asset with a default camera, skybox and optional frame pipeline.
     *
     * Store scene-local references in the scene archive for handle remapping.
     */
    class FRAMEWORK_API REFL_SER_CLASS(REFL_WHITELIST) LevelAsset : public SceneAsset {
        REFL_SER_BODY_OVERRIDE(LevelAsset)
    public:
        REFL_ENABLE LevelAsset() = default;
        ~LevelAsset() = default;

        /**
         * @brief Save level settings and scene data.
         *
         * @param archive Destination archive.
         */
        virtual void save_asset_to_archive(AnnoRefl::Archive &archive) const override;
        /**
         * @brief Restore level settings and scene data.
         *
         * @param archive Source archive.
         */
        virtual void load_asset_from_archive(AnnoRefl::Archive &archive) override;

        /** @brief Load the scene and apply the level settings to the world. */
        void LoadToWorld();

        REFL_ENABLE ComponentHandle m_default_camera{};
        REFL_SER_ENABLE AssetRef m_skybox_material{};
        /** @brief Optional pipeline to install on level load. The host chooses the default. */
        REFL_SER_ENABLE AssetRef m_pipeline_script{};
    };
} // namespace Engine

#endif // FRAMEWORK_SCENE_LEVELASSET_INCLUDED
