// xpbd_contact_slot_init_test.cpp — Each contact accumulate invocation must zero
// the two entry slots it owns before any contact-specific guard can return.
//
// The per-iteration contact scratch is no longer cleared by a standalone dispatch:
// every invocation that owns a live contact initializes its own slots, and the
// guards that skip a contact run *after* that. The consequence the solver relies on
// is that a skipped contact leaves zeros behind instead of whatever the previous
// iteration left there, and that a contributing contact overwrites the zeros with
// its scatter.
//
// Neither property is observable through the solver's public surface, so this test
// dispatches the two accumulate shaders itself. It fills the scratch with a
// recognisable non-zero pattern, dispatches one invocation over a single contact,
// and reads the scratch back. A slot the shader left alone keeps the pattern; an
// initialized slot is exactly zero.
//
// The cases are the early-return paths the accumulate shaders have: an invalid
// shape or body index, a dead body, a kinematic pair, zero inverse mass, an invalid
// normal, a separated contact and a zero impulse.

#include "Render/RenderSystem.h"
#include "Framework/MainClass.h"
#include "Render/FullRenderSystem.h"

#include "Physics/PhysicsSpirvLoader.h"

#include "Rhi/Buffer/DeviceBuffer.h"
#include "Rhi/Command/CommandBuffer.h"
#include "Rhi/Command/CommandEncoder.h"
#include "Rhi/Device/AllocatorState.h"
#include "Rhi/Device/DeviceContext.h"
#include "Rhi/Device/Fence.h"
#include "Rhi/Pipeline/ComputeKernel.h"

#include <SDL3/SDL.h>
#include <glm.hpp>

#include <cstdint>
#include <cstring>
#include <iostream>
#include <limits>
#include <memory>
#include <string>
#include <vector>

using namespace Engine;

namespace {
    int g_failures = 0;

    void Check(bool cond, const std::string &what) {
        if (!cond) {
            std::cerr << "FAIL: " << what << std::endl;
            ++g_failures;
        }
    }

    // The tiny scene has one contact (two entry slots), two bodies and two shapes, so
    // every binding is small enough that a case reads as its own values.
    constexpr uint32_t kMaxContactPoints = 4u;
    constexpr uint32_t kEntryCapacity = 2u * kMaxContactPoints;
    constexpr uint32_t kValueChannels = 7u;
    constexpr uint32_t kValueBytes = kValueChannels * kEntryCapacity * sizeof(float);
    constexpr uint32_t kBodies = 2u;
    constexpr uint32_t kShapes = 2u;
    constexpr uint32_t kContacts = 1u;

    // Every channel of every slot starts at a distinct non-zero value, so "the shader
    // wrote zero here" and "the shader never touched this" are different readings.
    float ScratchValue(uint32_t channel, uint32_t slot) {
        return 7.0f + static_cast<float>(channel) + 0.125f * static_cast<float>(slot);
    }

    struct ContactGeometry {
        glm::vec4 normal{0.0f, 0.0f, 1.0f, 0.2f};
        glm::vec4 point_a{0.0f, 0.0f, 0.1f, 0.0f};
        glm::vec4 point_b{0.0f, 0.0f, -0.1f, 0.0f};
    };

    struct ShapeLocalTransform {
        glm::vec4 position{0.0f, 0.0f, 0.0f, 0.0f};
        glm::vec4 rotation{0.0f, 0.0f, 0.0f, 1.0f};
        glm::uvec4 bound_body{0u, 0u, 0u, 0u};
    };

    /// One contact's solver state. The vec4 fields give the record its 48-byte stride,
    /// matching `ContactImpulse` in both accumulate shaders.
    struct ContactImpulse {
        float lagrange{0.0f};
        glm::vec4 tangent_impulse{0.0f, 0.0f, 0.0f, 0.0f};
        glm::vec4 tangent_lagrange{0.0f, 0.0f, 0.0f, 0.0f};
    };

    struct BodyMaterial {
        float dynamic_friction{0.0f};
        float restitution{0.0f};
    };

    /// The inputs one dispatch reads. The defaults are the one configuration that makes
    /// the contact contribute, so a case only states what it changes.
    struct Scene {
        glm::uvec2 pair{0u, 1u};
        uint32_t collision_count{1u};

        std::vector<uint32_t> shape_bound_body{0u, 1u};
        std::vector<uint32_t> body_alive{1u, 1u};
        std::vector<uint32_t> body_kinematic{0u, 0u};
        std::vector<float> body_mass{1.0f, 1.0f};
        std::vector<glm::vec4> linear_velocity{{0.0f, 0.0f, 1.0f, 0.0f}, {0.0f, 0.0f, 0.0f, 0.0f}};
        std::vector<glm::vec4> angular_velocity{glm::vec4(0.0f), glm::vec4(0.0f)};

        ContactGeometry geometry{};
        /// The static position phase reads the substep-start pose for its drift reference;
        /// keeping it equal to the current pose makes the drift zero.
        glm::vec4 substep_start_position{0.0f, 0.0f, 0.0f, 0.0f};
        glm::vec4 substep_start_orientation{0.0f, 0.0f, 0.0f, 1.0f};

        float lagrange{0.0f};
        std::vector<BodyMaterial> material{{0.0f, 0.0f}, {0.0f, 0.0f}};
        float static_friction{0.0f};

        glm::mat4 inverse_inertia{1.0f};
    };

    enum class Stage {
        Position,
        Velocity,
    };

    /// The device buffers one dispatch binds, created once and re-filled per case.
    struct Buffers {
        std::unique_ptr<Rhi::DeviceBuffer> collision_ids{};
        std::unique_ptr<Rhi::DeviceBuffer> contact_geometry{};
        std::unique_ptr<Rhi::DeviceBuffer> collision_count{};
        std::unique_ptr<Rhi::DeviceBuffer> rigid_body_alive{};
        std::unique_ptr<Rhi::DeviceBuffer> rigid_body_center_position{};
        std::unique_ptr<Rhi::DeviceBuffer> rigid_body_center_rotation{};
        std::unique_ptr<Rhi::DeviceBuffer> rigid_body_mass{};
        std::unique_ptr<Rhi::DeviceBuffer> rigid_body_inverse_inertia{};
        std::unique_ptr<Rhi::DeviceBuffer> rigid_body_is_kinematic{};
        std::unique_ptr<Rhi::DeviceBuffer> rigid_body_static_friction{};
        std::unique_ptr<Rhi::DeviceBuffer> rigid_body_material{};
        std::unique_ptr<Rhi::DeviceBuffer> substep_start_position{};
        std::unique_ptr<Rhi::DeviceBuffer> substep_start_orientation{};
        std::unique_ptr<Rhi::DeviceBuffer> shape_local_transforms{};
        std::unique_ptr<Rhi::DeviceBuffer> contact_impulses{};
        std::unique_ptr<Rhi::DeviceBuffer> linear_velocity{};
        std::unique_ptr<Rhi::DeviceBuffer> angular_velocity{};
        std::unique_ptr<Rhi::DeviceBuffer> pre_contact_linear_velocity{};
        std::unique_ptr<Rhi::DeviceBuffer> pre_contact_angular_velocity{};
        std::unique_ptr<Rhi::DeviceBuffer> values{};
        std::unique_ptr<Rhi::DeviceBuffer> readback{};
    };

    /// A host-writeable buffer a dispatch binds as storage.
    ///
    /// Created through the seam's tracked path, so a write through the mapped window is
    /// published by the submission that reads it. That is the only host-write contract
    /// both backends share: a buffer needs a shader-visible storage binding, a copy
    /// source and destination, and host access.
    std::unique_ptr<Rhi::DeviceBuffer> MakeBuffer(
        const Rhi::AllocatorState &allocator, size_t bytes, const char *name
    ) {
        const Rhi::BufferType type = Rhi::BufferType{Rhi::BufferTypeBits::ShaderWrite} | Rhi::BufferTypeBits::CopyFrom
                                     | Rhi::BufferTypeBits::CopyTo | Rhi::BufferTypeBits::HostRandomAccess;
        return Rhi::DeviceBuffer::CreateUnique(allocator, type, bytes, name);
    }

    template <typename T>
    void Upload(Rhi::DeviceBuffer &buffer, const T &value) {
        std::memcpy(buffer.GetVMAddress(), &value, sizeof(T));
    }

    template <typename T>
    void UploadArray(Rhi::DeviceBuffer &buffer, const std::vector<T> &values, size_t element_capacity) {
        auto *dst = reinterpret_cast<T *>(buffer.GetVMAddress());
        const size_t keep = values.size() < element_capacity ? values.size() : element_capacity;
        for (size_t i = 0; i < keep; ++i) {
            dst[i] = values[i];
        }
    }

    void CreateBuffers(const Rhi::AllocatorState &allocator, Buffers &b) {
        b.collision_ids = MakeBuffer(allocator, kContacts * sizeof(glm::uvec2), "slot init CollisionIds");
        b.contact_geometry = MakeBuffer(allocator, kContacts * sizeof(ContactGeometry), "slot init ContactGeometry");
        b.collision_count = MakeBuffer(allocator, sizeof(uint32_t), "slot init CollisionCount");
        b.rigid_body_alive = MakeBuffer(allocator, kBodies * sizeof(uint32_t), "slot init BodyAlive");
        b.rigid_body_center_position =
            MakeBuffer(allocator, kBodies * sizeof(glm::vec4), "slot init BodyCenterPosition");
        b.rigid_body_center_rotation =
            MakeBuffer(allocator, kBodies * sizeof(glm::vec4), "slot init BodyCenterRotation");
        b.rigid_body_mass = MakeBuffer(allocator, kBodies * sizeof(float), "slot init BodyMass");
        b.rigid_body_inverse_inertia = MakeBuffer(allocator, kBodies * sizeof(glm::mat4), "slot init BodyInvInertia");
        b.rigid_body_is_kinematic = MakeBuffer(allocator, kBodies * sizeof(uint32_t), "slot init BodyKinematic");
        b.rigid_body_static_friction = MakeBuffer(allocator, kBodies * sizeof(float), "slot init BodyStaticFriction");
        b.rigid_body_material = MakeBuffer(allocator, kBodies * sizeof(BodyMaterial), "slot init BodyMaterial");
        b.substep_start_position = MakeBuffer(allocator, kBodies * sizeof(glm::vec4), "slot init SubstepStartPosition");
        b.substep_start_orientation =
            MakeBuffer(allocator, kBodies * sizeof(glm::vec4), "slot init SubstepStartOrientation");
        b.shape_local_transforms =
            MakeBuffer(allocator, kShapes * sizeof(ShapeLocalTransform), "slot init ShapeLocalTransforms");
        b.contact_impulses = MakeBuffer(allocator, kMaxContactPoints * sizeof(ContactImpulse), "slot init Impulses");
        b.linear_velocity = MakeBuffer(allocator, kBodies * sizeof(glm::vec4), "slot init LinearVelocity");
        b.angular_velocity = MakeBuffer(allocator, kBodies * sizeof(glm::vec4), "slot init AngularVelocity");
        b.pre_contact_linear_velocity =
            MakeBuffer(allocator, kBodies * sizeof(glm::vec4), "slot init PreLinearVelocity");
        b.pre_contact_angular_velocity =
            MakeBuffer(allocator, kBodies * sizeof(glm::vec4), "slot init PreAngularVelocity");
        b.values = MakeBuffer(allocator, kValueBytes, "slot init Values");
        b.readback = Rhi::DeviceBuffer::CreateUnique(
            allocator,
            Rhi::BufferType{Rhi::BufferTypeBits::ReadbackFromDevice},
            kValueBytes,
            "slot init Values readback"
        );
    }

    /// Write the scene's inputs and the scratch pattern the case starts from.
    void Fill(Buffers &b, const Scene &scene) {
        Upload(*b.collision_ids, scene.pair);
        Upload(*b.contact_geometry, scene.geometry);
        Upload(*b.collision_count, scene.collision_count);

        std::vector<ShapeLocalTransform> shapes(kShapes);
        for (uint32_t i = 0; i < kShapes; ++i) {
            shapes[i].bound_body = glm::uvec4(scene.shape_bound_body[i], 0u, 0u, 0u);
        }
        UploadArray(*b.shape_local_transforms, shapes, kShapes);

        std::vector<uint32_t> body_alive = scene.body_alive;
        std::vector<uint32_t> body_kinematic = scene.body_kinematic;
        std::vector<float> body_mass = scene.body_mass;
        std::vector<float> static_friction(kBodies, scene.static_friction);
        std::vector<glm::vec4> center_position(kBodies, glm::vec4(0.0f));
        std::vector<glm::vec4> center_rotation(kBodies, glm::vec4(0.0f, 0.0f, 0.0f, 1.0f));
        std::vector<glm::mat4> inverse_inertia(kBodies, scene.inverse_inertia);
        std::vector<glm::vec4> substep_position(kBodies, scene.substep_start_position);
        std::vector<glm::vec4> substep_orientation(kBodies, scene.substep_start_orientation);
        std::vector<ContactImpulse> impulses(kMaxContactPoints);
        impulses[0].lagrange = scene.lagrange;

        UploadArray(*b.rigid_body_alive, body_alive, kBodies);
        UploadArray(*b.rigid_body_is_kinematic, body_kinematic, kBodies);
        UploadArray(*b.rigid_body_mass, body_mass, kBodies);
        UploadArray(*b.rigid_body_static_friction, static_friction, kBodies);
        UploadArray(*b.rigid_body_material, scene.material, kBodies);
        UploadArray(*b.rigid_body_center_position, center_position, kBodies);
        UploadArray(*b.rigid_body_center_rotation, center_rotation, kBodies);
        UploadArray(*b.rigid_body_inverse_inertia, inverse_inertia, kBodies);
        UploadArray(*b.substep_start_position, substep_position, kBodies);
        UploadArray(*b.substep_start_orientation, substep_orientation, kBodies);
        UploadArray(*b.linear_velocity, scene.linear_velocity, kBodies);
        UploadArray(*b.angular_velocity, scene.angular_velocity, kBodies);
        UploadArray(*b.pre_contact_linear_velocity, scene.linear_velocity, kBodies);
        UploadArray(*b.pre_contact_angular_velocity, scene.angular_velocity, kBodies);
        UploadArray(*b.contact_impulses, impulses, kMaxContactPoints);

        auto *scratch = reinterpret_cast<float *>(b.values->GetVMAddress());
        for (uint32_t channel = 0; channel < kValueChannels; ++channel) {
            for (uint32_t slot = 0; slot < kEntryCapacity; ++slot) {
                scratch[channel * kEntryCapacity + slot] = ScratchValue(channel, slot);
            }
        }
    }

    struct VelocityPush {
        glm::vec4 gravity_dt;
        uint32_t entry_capacity;
    };

    /// Dispatch one accumulate stage and read the scratch back.
    ///
    /// @return False when the dispatch or the readback itself failed, in which case the
    /// scratch the caller inspects is meaningless.
    bool RunStage(
        Rhi::DeviceContext &device, Buffers &b, const Rhi::ComputeKernel &kernel, Stage stage, std::vector<float> &out
    ) {
        auto command_buffers = Rhi::CommandBuffer::Create(device, Rhi::CommandBufferPool::GraphicsOneTime, 1);
        Rhi::CommandBuffer &command_buffer = command_buffers[0];
        command_buffer.Begin();
        Rhi::CommandEncoder encoder{command_buffer.GetHandle()};

        const Rhi::ComputeResourceDictionary resources{
            {"CollisionIds", *b.collision_ids},
            {"ContactGeometries", *b.contact_geometry},
            {"CollisionCount", *b.collision_count},
            {"RigidBodyAlive", *b.rigid_body_alive},
            {"RigidBodyCenterPosition", *b.rigid_body_center_position},
            {"RigidBodyCenterRotation", *b.rigid_body_center_rotation},
            {"RigidBodyMass", *b.rigid_body_mass},
            {"RigidBodyInverseInertia", *b.rigid_body_inverse_inertia},
            {"RigidBodyIsKinematic", *b.rigid_body_is_kinematic},
            {"RigidBodyStaticFriction", *b.rigid_body_static_friction},
            {"SubstepStartPosition", *b.substep_start_position},
            {"SubstepStartOrientation", *b.substep_start_orientation},
            {"ShapeLocalTransforms", *b.shape_local_transforms},
            {"ContactImpulses", *b.contact_impulses},
            {"Values", *b.values},
        };
        // The position stage declares no velocity, material or pre-contact inputs; the
        // velocity stage declares all of them. Names a shader does not declare are
        // rejected, so the two dictionaries are stated separately.
        const Rhi::ComputeResourceDictionary velocity_resources{
            {"CollisionIds", *b.collision_ids},
            {"ContactGeometries", *b.contact_geometry},
            {"CollisionCount", *b.collision_count},
            {"RigidBodyAlive", *b.rigid_body_alive},
            {"RigidBodyCenterRotation", *b.rigid_body_center_rotation},
            {"RigidBodyLinearVelocity", *b.linear_velocity},
            {"RigidBodyAngularVelocity", *b.angular_velocity},
            {"RigidBodyMass", *b.rigid_body_mass},
            {"RigidBodyInverseInertia", *b.rigid_body_inverse_inertia},
            {"RigidBodyMaterials", *b.rigid_body_material},
            {"RigidBodyIsKinematic", *b.rigid_body_is_kinematic},
            {"PreContactLinearVelocity", *b.pre_contact_linear_velocity},
            {"PreContactAngularVelocity", *b.pre_contact_angular_velocity},
            {"ShapeLocalTransforms", *b.shape_local_transforms},
            {"ContactImpulses", *b.contact_impulses},
            {"Values", *b.values},
        };

        if (stage == Stage::Position) {
            const uint32_t push = kEntryCapacity;
            kernel.Dispatch(encoder, resources, 1u, 1u, 1u, push);
        } else {
            const VelocityPush push{glm::vec4(0.0f, 0.0f, -9.81f, 1.0f / 120.0f), kEntryCapacity};
            kernel.Dispatch(encoder, velocity_resources, 1u, 1u, 1u, push);
        }

        // The dispatch wrote the scratch, so the copy that reads it out follows the
        // seam's ordering mark - the same boundary the physics step records between its
        // dispatch and any command that consumes what it wrote.
        encoder.Barrier();
        encoder.CopyBuffer(b.values->GetBuffer(), b.readback->GetBuffer(), kValueBytes);
        command_buffer.End();

        const Rhi::Fence fence = Rhi::Fence::Create(device.GetDeviceInterface(), false);
        Rhi::Submission submission{};
        submission.command_buffers.push_back(command_buffer.GetHandle());
        // The copy's destination is declared on the submission: the window opens with
        // the submission's completion, which the wait observes.
        submission.readbacks.push_back(b.readback->GetAllocation());
        device.Submit(submission, fence.GetHandle());
        if (!device.WaitForFence(fence.GetHandle(), std::numeric_limits<uint64_t>::max())) {
            return false;
        }

        const auto *got = reinterpret_cast<const float *>(b.readback->GetReadbackAddress());
        if (got == nullptr) return false;
        out.assign(got, got + kValueChannels * kEntryCapacity);
        b.readback->ReleaseReadback();
        return true;
    }

    /// Both slots of the single contact must be exactly zero in all seven channels, and
    /// the slots no invocation owns must still hold the pattern.
    bool SlotsAreInitialized(const std::vector<float> &values, std::string &why) {
        for (uint32_t channel = 0; channel < kValueChannels; ++channel) {
            for (uint32_t slot = 0; slot < 2u; ++slot) {
                const float got = values[channel * kEntryCapacity + slot];
                if (got != 0.0f) {
                    why = "channel " + std::to_string(channel) + ", slot " + std::to_string(slot) + " is "
                          + std::to_string(got) + ", expected 0";
                    return false;
                }
            }
            for (uint32_t slot = 2u; slot < kEntryCapacity; ++slot) {
                const float got = values[channel * kEntryCapacity + slot];
                const float want = ScratchValue(channel, slot);
                if (got != want) {
                    why = "unowned channel " + std::to_string(channel) + ", slot " + std::to_string(slot) + " is "
                          + std::to_string(got) + ", expected " + std::to_string(want);
                    return false;
                }
            }
        }
        return true;
    }

    /// A contributing side overwrites its initialized slot, so the flag is 1 and at least
    /// one linear or angular channel carries a delta. The comparison is against the two
    /// zeros of the float domain, so a delta that happens to be exactly zero in one axis
    /// does not count as "the scatter ran".
    bool SlotsHoldContribution(const std::vector<float> &values, std::string &why) {
        for (uint32_t slot = 0; slot < 2u; ++slot) {
            const float flag = values[6u * kEntryCapacity + slot];
            if (flag > 1.0f || flag < 1.0f) {
                why = "slot " + std::to_string(slot) + " has flag " + std::to_string(flag) + ", expected 1";
                return false;
            }
            bool carries_delta = false;
            for (uint32_t channel = 0; channel < 6u; ++channel) {
                const float delta = values[channel * kEntryCapacity + slot];
                if (delta > 0.0f || delta < 0.0f) carries_delta = true;
            }
            if (!carries_delta) {
                why = "slot " + std::to_string(slot) + " carries no linear or angular delta";
                return false;
            }
        }
        return true;
    }

    struct Case {
        const char *name;
        void (*mutate)(Scene &);
    };

    // ---- Early-return paths shared by both stages ----

    void InvalidShape(Scene &s) {
        s.pair = glm::uvec2(0u, 99u);
    }
    void InvalidBody(Scene &s) {
        s.shape_bound_body[1] = 99u;
    }
    void DeadBody(Scene &s) {
        s.body_alive[1] = 0u;
    }
    void KinematicPair(Scene &s) {
        s.body_kinematic = {1u, 1u};
        s.body_mass = {0.0f, 0.0f};
    }
    void ZeroInverseMass(Scene &s) {
        s.body_mass = {0.0f, 0.0f};
    }
    void InvalidNormal(Scene &s) {
        s.geometry.normal = glm::vec4(0.0f);
    }
    // ---- Position-only: the contact has separated, so it applies nothing ----
    void Separated(Scene &s) {
        s.geometry.point_a = glm::vec4(0.0f, 0.0f, -0.1f, 0.0f);
        s.geometry.point_b = glm::vec4(0.0f, 0.0f, 0.1f, 0.0f);
    }
    // ---- Velocity-only: nothing is left for it to apply ----
    void ZeroImpulse(Scene &s) {
        s.lagrange = 0.0f;
        s.linear_velocity = {glm::vec4(0.0f), glm::vec4(0.0f)};
    }
} // namespace

int main() {
    SDL_Init(SDL_INIT_VIDEO);
    StartupOptions opt{.resol_x = 320, .resol_y = 240, .headless = true, .title = "XPBD contact slot init"};
    auto cmc = MainClass::GetInstance();
    cmc->Initialize(&opt, SDL_INIT_VIDEO, SDL_LOG_PRIORITY_ERROR);
    auto rsys = &cmc->GetSystem<RenderSystem>();
    if (rsys == nullptr) {
        std::cerr << "XPBD contact slot init test FAILED: no render system." << std::endl;
        return 1;
    }

    Rhi::DeviceContext &device = rsys->GetDeviceContext();
    const Rhi::AllocatorState &allocator = rsys->GetAllocatorState();

    Buffers buffers{};
    CreateBuffers(allocator, buffers);

    Rhi::ComputeKernel *position_kernel = nullptr;
    Rhi::ComputeKernel *velocity_kernel = nullptr;
    try {
        position_kernel =
            &LoadPhysicsKernel(device, "solver/XPBDSolver/accumulate_contact_position.comp.spv", "slot init AccumPos");
        velocity_kernel =
            &LoadPhysicsKernel(device, "solver/XPBDSolver/accumulate_contact_velocity.comp.spv", "slot init AccumVel");
    } catch (const std::exception &e) {
        std::cerr << "XPBD contact slot init test FAILED: " << e.what() << std::endl;
        return 1;
    }

    const Case position_cases[] = {
        {"invalid shape", InvalidShape},
        {"invalid body", InvalidBody},
        {"dead body", DeadBody},
        {"kinematic pair", KinematicPair},
        {"zero inverse mass", ZeroInverseMass},
        {"invalid normal", InvalidNormal},
        {"separated contact", Separated},
    };
    for (const Case &test : position_cases) {
        Scene scene{};
        test.mutate(scene);
        Fill(buffers, scene);

        std::vector<float> values;
        if (!RunStage(device, buffers, *position_kernel, Stage::Position, values)) {
            Check(false, std::string{"position dispatch for '"} + test.name + "' did not complete");
            continue;
        }
        std::string why;
        Check(
            SlotsAreInitialized(values, why),
            std::string{"position, "} + test.name + ": " + (why.empty() ? "slots hold non-zero residue" : why)
        );
    }

    const Case velocity_cases[] = {
        {"invalid shape", InvalidShape},
        {"invalid body", InvalidBody},
        {"dead body", DeadBody},
        {"kinematic pair", KinematicPair},
        {"zero inverse mass", ZeroInverseMass},
        {"invalid normal", InvalidNormal},
        {"zero impulse", ZeroImpulse},
    };
    for (const Case &test : velocity_cases) {
        Scene scene{};
        test.mutate(scene);
        Fill(buffers, scene);

        std::vector<float> values;
        if (!RunStage(device, buffers, *velocity_kernel, Stage::Velocity, values)) {
            Check(false, std::string{"velocity dispatch for '"} + test.name + "' did not complete");
            continue;
        }
        std::string why;
        Check(
            SlotsAreInitialized(values, why),
            std::string{"velocity, "} + test.name + ": " + (why.empty() ? "slots hold non-zero residue" : why)
        );
    }

    // A contributing contact must still overwrite the zeros it initialized: the
    // initialization may not run after the scatter, and it may not erase it.
    {
        Scene scene{};
        scene.linear_velocity = {{0.0f, 0.0f, 1.0f, 0.0f}, {0.0f, 0.0f, 0.0f, 0.0f}};
        Fill(buffers, scene);

        std::vector<float> values;
        if (!RunStage(device, buffers, *position_kernel, Stage::Position, values)) {
            Check(false, "position dispatch for the contributing contact did not complete");
        } else {
            std::string why;
            Check(
                SlotsHoldContribution(values, why),
                "position, contributing contact: " + (why.empty() ? "the scatter did not reach both slots" : why)
            );
        }
    }
    {
        Scene scene{};
        scene.lagrange = 1.0f;
        scene.linear_velocity = {{0.0f, 0.0f, 1.0f, 0.0f}, {0.0f, 0.0f, 0.0f, 0.0f}};
        Fill(buffers, scene);

        std::vector<float> values;
        if (!RunStage(device, buffers, *velocity_kernel, Stage::Velocity, values)) {
            Check(false, "velocity dispatch for the contributing contact did not complete");
        } else {
            std::string why;
            Check(
                SlotsHoldContribution(values, why),
                "velocity, contributing contact: " + (why.empty() ? "the scatter did not reach both slots" : why)
            );
        }
    }

    if (g_failures > 0) {
        std::cerr << "XPBD contact slot init test FAILED: " << g_failures << " check(s)." << std::endl;
        return 1;
    }
    std::cout << "XPBD contact slot init test PASSED." << std::endl;
    return 0;
}
