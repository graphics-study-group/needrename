#ifndef ENGINE_PHYSICS_PHYSICSSCENE_INCLUDED
#define ENGINE_PHYSICS_PHYSICSSCENE_INCLUDED

#include "PhysicsDescriptors.h"
#include "PhysicsJointColoring.h"

#include <AnnoRefl/macros.h>
#include <AnnoRefl/serialization_glm.h>
#include <glm.hpp>
#include <gtc/quaternion.hpp>

#include <memory>
#include <span>
#include <vector>

namespace Engine {
    namespace Rhi {
        class ComputeBuffer;
        class DeviceContext;
        class SubmissionHelper;
    } // namespace Rhi

    enum class REFL_SER_CLASS() CollisionShapeType {
        Box = 0,
        Sphere = 1,
        Cylinder = 2
    };

    class PHYSICS_API PhysicsScene {
    public:
        static constexpr uint32_t INVALID_INDEX = 0xFFFFFFFFu;
        static constexpr uint32_t MAX_FILTER_ENTRIES = 8;

        explicit PhysicsScene(uint32_t scene_id);
        ~PhysicsScene();

        PhysicsScene(const PhysicsScene &) = delete;
        PhysicsScene &operator=(const PhysicsScene &) = delete;
        PhysicsScene(PhysicsScene &&) = delete;
        PhysicsScene &operator=(PhysicsScene &&) = delete;

        uint32_t GetSceneID() const noexcept;
        void Clear();

        uint32_t AllocateRigidBodySlot();
        uint32_t AllocateCollisionShapeSlot();
        uint32_t AllocateFixedJoint();
        uint32_t AllocateHingeJoint();

        void UnregisterRigidBody(uint32_t rigid_body_index);
        void UnregisterCollisionShape(uint32_t shape_index);
        void UnregisterFixedJoint(uint32_t joint_index);
        void UnregisterHingeJoint(uint32_t joint_index);

        void SubmitRigidBody(uint32_t rigid_body_index, const RigidBodyComDescriptor &desc);
        void SubmitCollisionShape(uint32_t shape_index, const CollisionShapeComDescriptor &desc);
        void SetShapeFilters(const std::vector<uint32_t> &filter_data, uint32_t shape_count);
        void SubmitFixedJoint(uint32_t joint_idx, const FixedJointComDescriptor &joint);
        void SubmitHingeJoint(uint32_t joint_idx, const HingeJointComDescriptor &joint);

        void SyncGpuBuffers(Rhi::DeviceContext &device_context, Rhi::SubmissionHelper &submission_helper);

        struct PHYSICS_API PhysicsGpuBuffers {
            const Rhi::ComputeBuffer *rigid_body_alive{};
            const Rhi::ComputeBuffer *rigid_body_mass{};
            const Rhi::ComputeBuffer *rigid_body_static_friction{};
            /// One record per body: { dynamic_friction, restitution }, read together for the same
            /// index by the velocity accumulator.
            const Rhi::ComputeBuffer *rigid_body_material{};
            const Rhi::ComputeBuffer *rigid_body_is_kinematic{};
            const Rhi::ComputeBuffer *rigid_body_center_world_position{};
            const Rhi::ComputeBuffer *rigid_body_center_world_rotation{};
            const Rhi::ComputeBuffer *rigid_body_inertia{};
            const Rhi::ComputeBuffer *rigid_body_inverse_inertia{};
            const Rhi::ComputeBuffer *rigid_body_linear_velocity{};
            const Rhi::ComputeBuffer *rigid_body_angular_velocity{};
            const Rhi::ComputeBuffer *rigid_body_external_force{};
            const Rhi::ComputeBuffer *rigid_body_external_torque{};

            const Rhi::ComputeBuffer *shape_alive{};
            const Rhi::ComputeBuffer *shape_type{};
            const Rhi::ComputeBuffer *shape_bound_rigid_body{};
            const Rhi::ComputeBuffer *shape_feature{};
            /// One record per shape: { position, rotation }, read whole by the kernels that place a
            /// contact. Two bindings became one, which is part of what keeps the contact
            /// accumulators inside this backend's per-stage storage-buffer budget.
            const Rhi::ComputeBuffer *shape_local_transforms{};
            const Rhi::ComputeBuffer *shape_world_position{};
            const Rhi::ComputeBuffer *shape_world_rotation{};

            const Rhi::ComputeBuffer *shape_filter_data{};

            const Rhi::ComputeBuffer *gpu_fixed_joints{};
            const Rhi::ComputeBuffer *gpu_fixed_joint_alive{};
            const Rhi::ComputeBuffer *gpu_hinge_joints{};
            const Rhi::ComputeBuffer *gpu_hinge_joint_alive{};
            /// Joint colour metadata, shared by both dispatch modes: the alive fixed joint
            /// slots followed by the alive hinge joint slots, and the two per-type range
            /// tables one after the other. One pair of buffers, not one pair per type,
            /// which is what keeps the single-workgroup sweep inside the browser's
            /// storage-buffer budget.
            const Rhi::ComputeBuffer *gpu_joint_color_ids{};
            const Rhi::ComputeBuffer *gpu_joint_color_offsets{};

            uint32_t rigid_body_slot_count{0};
            uint32_t shape_slot_count{0};
            uint32_t fixed_joint_count{0};
            uint32_t hinge_joint_count{0};
            uint32_t fixed_joint_color_count{0};
            uint32_t hinge_joint_color_count{0};

            /// Per-color slice starts on the CPU, so the solver can bound each
            /// color's dispatch without reading the offsets buffer back. Each span
            /// is local to its own type: the fixed range starts at the beginning of
            /// the shared tables, and a hinge color's global element offset is the
            /// final fixed range value plus its local range value.
            /// Size is `*_joint_color_count + 1`.
            std::span<const uint32_t> fixed_joint_color_ranges{};
            std::span<const uint32_t> hinge_joint_color_ranges{};
        };

        PhysicsGpuBuffers GetGpuBuffers() const noexcept;

        bool IsRigidBodyIndexValid(uint32_t rigid_body_index) const;
        bool IsShapeIndexValid(uint32_t shape_index) const;

        void DebugPrint() const;

        void SetSimulationEnabled(bool enabled);
        bool IsSimulationEnabled() const noexcept;

    private:
        void RefreshGpuBuffers(Rhi::DeviceContext &device_context, Rhi::SubmissionHelper &submission_helper);

        uint32_t m_scene_id{0};

        bool m_simulation_enabled = false;

        std::vector<uint32_t> m_rigid_body_alive{};
        std::vector<float> m_rigid_body_mass{};
        std::vector<float> m_rigid_body_static_friction{};
        std::vector<float> m_rigid_body_dynamic_friction{};
        std::vector<float> m_rigid_body_restitution{};
        std::vector<uint32_t> m_rigid_body_is_kinematic{};
        std::vector<glm::vec4> m_rigid_body_center_world_position{};
        std::vector<glm::vec4> m_rigid_body_center_world_rotation{};
        std::vector<glm::mat4> m_rigid_body_inertia{};
        std::vector<glm::mat4> m_rigid_body_inverse_inertia{};
        std::vector<glm::vec4> m_rigid_body_linear_velocity{};
        std::vector<glm::vec4> m_rigid_body_angular_velocity{};
        std::vector<glm::vec4> m_rigid_body_external_force{};
        std::vector<glm::vec4> m_rigid_body_external_torque{};

        std::vector<uint32_t> m_shape_alive{};
        std::vector<uint32_t> m_shape_to_rigid_body{};
        std::vector<uint32_t> m_shape_type{};
        std::vector<glm::vec4> m_shape_feature{};
        std::vector<glm::vec4> m_shape_local_position{};
        std::vector<glm::vec4> m_shape_local_rotation{};
        std::vector<glm::vec4> m_shape_world_position{};
        std::vector<glm::vec4> m_shape_world_rotation{};

        uint32_t m_gpu_rigid_body_slot_count{0};
        uint32_t m_gpu_shape_slot_count{0};

        std::unique_ptr<Rhi::ComputeBuffer> m_gpu_rigid_body_alive{};
        std::unique_ptr<Rhi::ComputeBuffer> m_gpu_rigid_body_mass{};
        std::unique_ptr<Rhi::ComputeBuffer> m_gpu_rigid_body_static_friction{};
        std::unique_ptr<Rhi::ComputeBuffer> m_gpu_rigid_body_material{};
        /// Interleaved { dynamic_friction, restitution } pairs, rebuilt for each upload.
        std::vector<glm::vec2> m_rigid_body_material_scratch{};
        std::unique_ptr<Rhi::ComputeBuffer> m_gpu_rigid_body_is_kinematic{};
        std::unique_ptr<Rhi::ComputeBuffer> m_gpu_rigid_body_center_world_position{};
        std::unique_ptr<Rhi::ComputeBuffer> m_gpu_rigid_body_center_world_rotation{};
        std::unique_ptr<Rhi::ComputeBuffer> m_gpu_rigid_body_inertia{};
        std::unique_ptr<Rhi::ComputeBuffer> m_gpu_rigid_body_inverse_inertia{};
        std::unique_ptr<Rhi::ComputeBuffer> m_gpu_rigid_body_linear_velocity{};
        std::unique_ptr<Rhi::ComputeBuffer> m_gpu_rigid_body_angular_velocity{};
        std::unique_ptr<Rhi::ComputeBuffer> m_gpu_rigid_body_external_force{};
        std::unique_ptr<Rhi::ComputeBuffer> m_gpu_rigid_body_external_torque{};

        std::unique_ptr<Rhi::ComputeBuffer> m_gpu_shape_alive{};
        std::unique_ptr<Rhi::ComputeBuffer> m_gpu_shape_type{};
        std::unique_ptr<Rhi::ComputeBuffer> m_gpu_shape_bound_rigid_body{};
        std::unique_ptr<Rhi::ComputeBuffer> m_gpu_shape_feature{};
        std::unique_ptr<Rhi::ComputeBuffer> m_gpu_shape_local_transforms{};
        /// One GPU record per shape: { position, rotation, bound body }. Rebuilt for each upload
        /// from the host vectors; a member because the upload may be staged and the copy reads it
        /// later.
        struct ShapeRecordGpu {
            glm::vec4 position;
            glm::vec4 rotation;
            glm::uvec4 bound_body;
        };
        std::vector<ShapeRecordGpu> m_shape_record_scratch{};
        std::unique_ptr<Rhi::ComputeBuffer> m_gpu_shape_world_position{};
        std::unique_ptr<Rhi::ComputeBuffer> m_gpu_shape_world_rotation{};

        std::vector<FixedJointComDescriptor> m_fixed_joints{};
        std::vector<uint32_t> m_fixed_joint_alive{};
        std::vector<HingeJointComDescriptor> m_hinge_joints{};
        std::vector<uint32_t> m_hinge_joint_alive{};
        JointColorBuckets m_fixed_joint_colors{};
        JointColorBuckets m_hinge_joint_colors{};
        bool m_joint_colors_dirty{true};
        uint32_t m_fixed_joint_color_count{0};
        uint32_t m_hinge_joint_color_count{0};
        std::unique_ptr<Rhi::ComputeBuffer> m_gpu_fixed_joints{};
        std::unique_ptr<Rhi::ComputeBuffer> m_gpu_fixed_joint_alive{};
        std::unique_ptr<Rhi::ComputeBuffer> m_gpu_hinge_joints{};
        std::unique_ptr<Rhi::ComputeBuffer> m_gpu_hinge_joint_alive{};
        /// Concatenated CPU mirrors of the colour buckets above: `ids` is the fixed
        /// list followed by the hinge list, `offsets` is the fixed range table
        /// followed by the hinge range table. Rebuilt with the buckets and uploaded
        /// as one pair of tables.
        std::vector<uint32_t> m_joint_color_ids_cpu{};
        std::vector<uint32_t> m_joint_color_offsets_cpu{};
        std::unique_ptr<Rhi::ComputeBuffer> m_gpu_joint_color_ids{};
        std::unique_ptr<Rhi::ComputeBuffer> m_gpu_joint_color_offsets{};

        std::vector<uint32_t> m_shape_filter_data{};

        std::unique_ptr<Rhi::ComputeBuffer> m_gpu_shape_filter_data{};
    };
} // namespace Engine

#endif // ENGINE_PHYSICS_PHYSICSSCENE_INCLUDED
