#ifndef PIPELINE_MATERIAL_MATERIALLIBRARY_INCLUDED
#define PIPELINE_MATERIAL_MATERIALLIBRARY_INCLUDED

#include "Render/render_export.h"
#include <memory>

#include "Asset/InstantiatedFromAsset.h"
#include "Render/Asset/Material/MaterialLibraryAsset.h"
#include "Render/Pipeline/PipelineRuntimeInfo.h"
#include "Render/Pipeline/Renderer/VertexAttribute.h"

namespace Engine {

    class RenderSystem;
    class MaterialTemplate;

    /**
     * @brief A bundle of materials organized by dispatcher.
     *
     * `MaterialLibrary` acts as a bundle of different materials
     * (i.e. pipelines) that can be dispatched by tags and the type
     * of the mesh to be drawn.
     *
     * This class acts as a dispatcher that dispatches draw calls
     * of renders to their corresponding pipeline based on the tag
     * and other runtime configurations such as vertex attributes.
     */
    class RENDER_API MaterialLibrary : public IInstantiatedFromAsset<MaterialLibraryAsset> {
        RenderSystem &m_system;
        struct impl;
        std::unique_ptr<impl> pimpl;

    public:
        MaterialLibrary(RenderSystem &system);
        ~MaterialLibrary();

        /// Resolve an explicit template against a rendering signature with no mesh inputs.
        MaterialTemplate &ResolveFullscreen(
            const std::string &path, AssetRef asset, const PipelineRuntimeInfoPerRendering &rendering
        );

        /**
         * @brief Dispatch a material template by tag and mesh type.
         *
         * The pipeline is first by tags, and then by mesh type.
         * It is selected to guarantee that no mesh vertex attributes
         * are left out by the vertex shader input.
         *
         * @note The following tags are reserved:
         *  - `SKYBOX`: reserved for skybox rendering.
         *
         * @param tag The tag of the material.
         * @param pri Runtime information needed for the pipeline.
         */
        const MaterialTemplate *FindMaterialTemplate(
            const std::string &tag, const PipelineRuntimeInfo &pri
        ) const noexcept;

        /**
         * @brief Search for a material template via its tag and runtime information.
         */
        MaterialTemplate *FindMaterialTemplate(const std::string &tag, const PipelineRuntimeInfo &pri) noexcept;

        /**
         * @brief Preheat a certain pipeline.
         *
         * @todo unimplemented.
         */
        void PreheatMaterialTemplate(const std::string &tag, const PipelineRuntimeInfo &pri) noexcept;

        void Instantiate(MaterialLibraryAsset &) override;
    };
} // namespace Engine

#endif // PIPELINE_MATERIAL_MATERIALLIBRARY_INCLUDED
