// xpbd_joint_color_regression_test.cpp — The per-color joint solve holds up
// across the topologies its indexing can get wrong.
//
// The solver records the joint solve as one dispatch per color
// (`accumulate_{hinge,fixed}_position.comp`), in the established fixed-then-hinge
// color order. Each color's dispatch reads its joints out of its type's ids
// table with its own local range offset.
//
// Each case below runs one scene of one PhysicsSystem for a fixed number of
// steps and requires the watched bodies to stay finite and to move (or, for the
// fully welded case, not to move) as the solve predicts. The cases are the
// shapes the per-type indexing can get wrong:
//   - mixed fixed and hinge joints, so both per-type tables are read
//   - dead fixed descriptors, so the fixed ids table's length differs from the
//     fixed descriptor capacity
//   - fixed-only and hinge-only scenes, so one per-type table is empty
//   - no joints at all, so there are no colors and no joint dispatch
//   - a color wider than one workgroup, so one dispatch runs more than 64 joints
//
// Recording goes through the RHI seam (command buffer, encoder, fence, submit), so
// the same source runs on Vulkan and on desktop WebGPU.

#include "Render/RenderSystem.h"
#include "Framework/MainClass.h"
#include "Render/FullRenderSystem.h"

#include <Physics/PhysicsScene.h>
#include <Physics/PhysicsSystem.h>
#include <Physics/Solver/XPBDGpuSolver.h>

#include <Rhi/Buffer/DeviceBuffer.h>
#include <Rhi/Command/CommandBuffer.h>
#include <Rhi/Command/CommandEncoder.h>
#include <Rhi/Device/DeviceContext.h>
#include <Rhi/Device/Fence.h>
#include <Rhi/Submission/SubmissionHelper.h>

#include <SDL3/SDL.h>
#include <glm.hpp>
#include <gtc/quaternion.hpp>

#include <cmath>
#include <cstdint>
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

    /// Steps every case runs. A broken color table shows up within the first few
    /// steps — a joint either does nothing or reads a wrong slot and explodes —
    /// and 30 leaves room for a late divergence to show up too.
    constexpr uint32_t kSteps = 30u;
    /// A solved joint keeps the watched bodies finite and bounded; a broken one
    /// drives them to NaN or to runaway travel within a few steps.
    constexpr float kJointMotionThreshold = 1e-2f;
    constexpr glm::vec4 kAxis{0.0f, 0.0f, 1.0f, 0.0f};
    /// One workgroup holds 64 invocations; the wide-color case builds a color
    /// one joint wider so its dispatch spans two workgroups.
    constexpr uint32_t kWideColorJoints = 65u;

    enum class SceneKind {
        Mixed,
        DeadFixedDescriptors,
        FixedOnly,
        HingeOnly,
        NoJoints,
        LargeColor,
    };

    const char *NameOf(SceneKind kind) {
        switch (kind) {
        case SceneKind::Mixed:
            return "mixed fixed and hinge joints";
        case SceneKind::DeadFixedDescriptors:
            return "dead fixed descriptors";
        case SceneKind::FixedOnly:
            return "fixed only";
        case SceneKind::HingeOnly:
            return "hinge only";
        case SceneKind::NoJoints:
            return "no joints";
        case SceneKind::LargeColor:
            return "large color dispatch";
        }
        return "unknown";
    }

    struct Fixture {
        RenderSystem &rsys;
        PhysicsSystem &physics;
        uint32_t scene_id;
        PhysicsScene &scene;
        std::unique_ptr<Rhi::SubmissionHelper> submission;
        std::unique_ptr<Rhi::DeviceBuffer> pos_staging;
        std::unique_ptr<Rhi::DeviceBuffer> rot_staging;
        uint32_t slot_count{0};

        std::vector<RigidBodyComDescriptor> bodies;

        Fixture(RenderSystem &r, PhysicsSystem &p, uint32_t id) :
            rsys(r), physics(p), scene_id(id), scene(p.CreateScene(id)) {
            scene.SetSimulationEnabled(true);
            submission = std::make_unique<Rhi::SubmissionHelper>(
                rsys.GetDeviceContext().GetDeviceInterface(),
                rsys.GetDeviceContext().GetAllocatorState(),
                rsys.GetDeviceContext().GetEpochTracker()
            );

            auto solver = std::make_unique<XpbdGpuSolver>(rsys.GetDeviceContext());
            XpbdConfig config{};
            config.max_contact_points = 64u;
            config.num_iter_persubstep = 8u;
            config.num_velocity_iters = 4u;
            solver->SetConfig(config);
            physics.RegisterSolver(scene_id, std::move(solver));
        }

        uint32_t AddBody(glm::vec3 center, float mass, bool kinematic, glm::vec3 half) {
            const uint32_t body = scene.AllocateRigidBodySlot();
            if (body != bodies.size()) {
                Check(false, "body slots are allocated in order");
            }

            RigidBodyComDescriptor rb{};
            rb.mass = kinematic ? 0.0f : mass;
            rb.is_kinematic = kinematic;
            rb.center_world_position = glm::vec4(center, 1.0f);
            rb.center_world_rotation = glm::vec4(0.0f, 0.0f, 0.0f, 1.0f);

            const float ex = 2.0f * half.x, ey = 2.0f * half.y, ez = 2.0f * half.z;
            const float ixx = mass * (ey * ey + ez * ez) / 12.0f;
            const float iyy = mass * (ex * ex + ez * ez) / 12.0f;
            const float izz = mass * (ex * ex + ey * ey) / 12.0f;
            rb.inertia = glm::mat4(
                glm::vec4(ixx, 0.0f, 0.0f, 0.0f),
                glm::vec4(0.0f, iyy, 0.0f, 0.0f),
                glm::vec4(0.0f, 0.0f, izz, 0.0f),
                glm::vec4(0.0f, 0.0f, 0.0f, 1.0f)
            );
            const glm::vec3 inv(
                ixx > 1e-12f ? 1.0f / ixx : 0.0f, iyy > 1e-12f ? 1.0f / iyy : 0.0f, izz > 1e-12f ? 1.0f / izz : 0.0f
            );
            rb.inverse_inertia = glm::mat4(
                glm::vec4(inv.x, 0.0f, 0.0f, 0.0f),
                glm::vec4(0.0f, inv.y, 0.0f, 0.0f),
                glm::vec4(0.0f, inv.z, 0.0f, 0.0f),
                glm::vec4(0.0f, 0.0f, 0.0f, 1.0f)
            );
            bodies.push_back(rb);
            scene.SubmitRigidBody(body, rb);

            // A box just wide enough to keep separated bodies from touching: the
            // cases are about joints, and contacts would add a second variable.
            const uint32_t shape = scene.AllocateCollisionShapeSlot();
            CollisionShapeComDescriptor sd{};
            sd.type = 0u;
            sd.feature = glm::vec4(half, 0.0f);
            sd.local_position = glm::vec4(0.0f);
            sd.local_rotation = glm::vec4(0.0f, 0.0f, 0.0f, 1.0f);
            sd.bound_rigid_body = body;
            scene.SubmitCollisionShape(shape, sd);
            return body;
        }

        /// obj1 is the parent, obj2 the child. The hinge sits on obj1's COM, so the
        /// child hangs from it at the initial offset.
        uint32_t AddHinge(uint32_t obj1, uint32_t obj2) {
            const uint32_t slot = scene.AllocateHingeJoint();
            HingeJointComDescriptor joint{};
            joint.obj1_index = obj1;
            joint.obj2_index = obj2;
            joint.compliance = 0.0f;
            joint.hinge_axis_obj1 = kAxis;
            joint.hinge_anchor_obj1 = glm::vec4(0.0f);
            joint.initial_rel_pos_local = glm::vec4(
                glm::vec3(bodies[obj2].center_world_position) - glm::vec3(bodies[obj1].center_world_position), 0.0f
            );
            joint.initial_rel_rotation = glm::vec4(0.0f, 0.0f, 0.0f, 1.0f);
            scene.SubmitHingeJoint(slot, joint);
            return slot;
        }

        uint32_t AddFixed(uint32_t obj1, uint32_t obj2) {
            const uint32_t slot = scene.AllocateFixedJoint();
            FixedJointComDescriptor joint{};
            joint.obj1_index = obj1;
            joint.obj2_index = obj2;
            joint.compliance = 0.0f;
            joint.initial_rel_pos_local = glm::vec4(
                glm::vec3(bodies[obj2].center_world_position) - glm::vec3(bodies[obj1].center_world_position), 0.0f
            );
            joint.initial_rel_rotation = glm::vec4(0.0f, 0.0f, 0.0f, 1.0f);
            scene.SubmitFixedJoint(slot, joint);
            return slot;
        }

        /// Upload the scene, then size the readback buffers from the geometry the
        /// scene reports — the slot count is the scene's, not this fixture's.
        void Sync() {
            std::vector<uint32_t> filters(
                bodies.size() * PhysicsScene::MAX_FILTER_ENTRIES, PhysicsScene::INVALID_INDEX
            );
            scene.SetShapeFilters(filters, static_cast<uint32_t>(bodies.size()));
            scene.SyncGpuBuffers(rsys.GetDeviceContext(), *submission);

            slot_count = scene.GetGpuBuffers().rigid_body_slot_count;
            const size_t bytes = static_cast<size_t>(slot_count) * sizeof(glm::vec4);
            auto make_staging = [this, bytes](const char *name) {
                return Rhi::DeviceBuffer::CreateUnique(
                    rsys.GetAllocatorState(), Rhi::BufferType{Rhi::BufferTypeBits::ReadbackFromDevice}, bytes, name
                );
            };
            pos_staging = make_staging("XPBD joint color pos");
            rot_staging = make_staging("XPBD joint color rot");
        }

        void RecordReadback(Rhi::CommandEncoder &encoder) {
            const auto gpu = scene.GetGpuBuffers();
            if (gpu.rigid_body_slot_count == 0u) return;
            const size_t bytes = static_cast<size_t>(gpu.rigid_body_slot_count) * sizeof(glm::vec4);
            encoder.CopyBuffer(gpu.rigid_body_center_world_position->GetBuffer(), pos_staging->GetBuffer(), bytes);
            encoder.CopyBuffer(gpu.rigid_body_center_world_rotation->GetBuffer(), rot_staging->GetBuffer(), bytes);
        }

        /// Hand the readback buffers back to the device before the next copy targets
        /// them: a mapped buffer cannot be a copy destination. The next copy's
        /// submission declares them again, so the windows reopen with its completion.
        void BeforeStep() {
            pos_staging->ReleaseReadback();
            rot_staging->ReleaseReadback();
        }

        glm::quat Rotation(uint32_t body) const {
            const auto *r = reinterpret_cast<const glm::vec4 *>(rot_staging->GetReadbackAddress());
            return glm::quat(r[body].w, r[body].x, r[body].y, r[body].z);
        }

        glm::vec4 Position(uint32_t body) const {
            const auto *p = reinterpret_cast<const glm::vec4 *>(pos_staging->GetReadbackAddress());
            return p[body];
        }
    };

    /// A kinematic anchor with a two-link chain hanging off it.
    std::vector<uint32_t> BuildHingeChain(Fixture &f, glm::vec3 origin) {
        std::vector<uint32_t> chain;
        chain.push_back(f.AddBody(origin, 0.0f, true, {0.2f, 0.2f, 0.2f}));
        for (uint32_t i = 1u; i <= 2u; ++i) {
            chain.push_back(
                f.AddBody(origin + glm::vec3(static_cast<float>(i), 0.0f, 0.0f), 1.0f, false, {0.2f, 0.2f, 0.2f})
            );
        }
        for (uint32_t i = 0u; i + 1u < chain.size(); ++i) {
            f.AddHinge(chain[i], chain[i + 1u]);
        }
        return chain;
    }

    /// Build one case's scene and return the bodies whose motion the case watches.
    std::vector<uint32_t> Build(Fixture &f, SceneKind kind) {
        std::vector<uint32_t> watched;
        switch (kind) {
        case SceneKind::Mixed: {
            watched = BuildHingeChain(f, glm::vec3(0.0f, 0.0f, 0.0f));
            // A fixed pair far enough away not to touch the chain.
            const uint32_t a = f.AddBody({6.0f, 0.0f, 0.0f}, 1.0f, false, {0.2f, 0.2f, 0.2f});
            const uint32_t b = f.AddBody({7.0f, 0.0f, 0.0f}, 1.0f, false, {0.2f, 0.2f, 0.2f});
            f.AddFixed(a, b);
            watched.push_back(a);
            watched.push_back(b);
            break;
        }
        case SceneKind::DeadFixedDescriptors: {
            watched = BuildHingeChain(f, glm::vec3(0.0f, 0.0f, 0.0f));
            // Two alive fixed pairs and two descriptor slots that are unregistered:
            // the fixed ids table is then shorter than the fixed descriptor capacity.
            for (uint32_t pair = 0u; pair < 2u; ++pair) {
                const float x = 6.0f + 4.0f * static_cast<float>(pair);
                const uint32_t a = f.AddBody({x, 0.0f, 0.0f}, 1.0f, false, {0.2f, 0.2f, 0.2f});
                const uint32_t b = f.AddBody({x + 1.0f, 0.0f, 0.0f}, 1.0f, false, {0.2f, 0.2f, 0.2f});
                f.AddFixed(a, b);
                watched.push_back(a);
                watched.push_back(b);
            }
            for (uint32_t dead = 0u; dead < 2u; ++dead) {
                f.scene.UnregisterFixedJoint(f.scene.AllocateFixedJoint());
            }
            break;
        }
        case SceneKind::FixedOnly: {
            for (uint32_t pair = 0u; pair < 2u; ++pair) {
                const float x = 2.0f * static_cast<float>(pair);
                const uint32_t anchor = f.AddBody({x, 0.0f, 0.0f}, 0.0f, true, {0.2f, 0.2f, 0.2f});
                const uint32_t link = f.AddBody({x + 1.0f, 0.0f, 0.0f}, 1.0f, false, {0.2f, 0.2f, 0.2f});
                f.AddFixed(anchor, link);
                watched.push_back(link);
            }
            break;
        }
        case SceneKind::HingeOnly: {
            watched = BuildHingeChain(f, glm::vec3(0.0f, 0.0f, 0.0f));
            break;
        }
        case SceneKind::NoJoints: {
            for (uint32_t i = 0u; i < 3u; ++i) {
                watched.push_back(f.AddBody({static_cast<float>(i), 0.0f, 0.0f}, 1.0f, false, {0.2f, 0.2f, 0.2f}));
            }
            break;
        }
        case SceneKind::LargeColor: {
            // One kinematic body with every joint attached to it: the kinematic side
            // is not writable, so all of these joints share one color, and that
            // color's dispatch spans more than one 64-wide workgroup.
            const uint32_t anchor = f.AddBody({0.0f, 0.0f, 0.0f}, 0.0f, true, {0.2f, 0.2f, 0.2f});
            for (uint32_t i = 0u; i < kWideColorJoints; ++i) {
                const float angle = static_cast<float>(i) * 6.2831853f / static_cast<float>(kWideColorJoints);
                const uint32_t link =
                    f.AddBody({4.0f * std::cos(angle), 4.0f * std::sin(angle), 0.0f}, 1.0f, false, {0.1f, 0.1f, 0.1f});
                f.AddFixed(anchor, link);
                watched.push_back(link);
            }
            break;
        }
        }
        return watched;
    }

    /// Run one case: one scene for kSteps, with the watched bodies required to
    /// stay finite and to move (or, for the fully welded case, not to move).
    void RunCase(RenderSystem &rsys, SceneKind kind) {
        const std::string label = NameOf(kind);
        const int failures_before = g_failures;

        PhysicsSystem physics;
        Fixture fixture(rsys, physics, 1u);

        const std::vector<uint32_t> watched = Build(fixture, kind);
        Check(!watched.empty(), label + ": the case has bodies to watch");

        fixture.Sync();

        // The travel measurement starts from the first step's readback, not from the
        // staging buffers' initial contents: a readback buffer is only meaningful once a
        // copy has landed in it.
        float reference_z = 0.0f;
        float travelled = 0.0f;

        for (uint32_t step = 0u; step < kSteps; ++step) {
            fixture.BeforeStep();

            auto command_buffers =
                Rhi::CommandBuffer::Create(rsys.GetDeviceContext(), Rhi::CommandBufferPool::GraphicsOneTime, 1);
            Rhi::CommandBuffer &command_buffer = command_buffers[0];
            command_buffer.Begin();
            Rhi::CommandEncoder encoder{command_buffer.GetHandle()};
            physics.GPUStep(encoder);
            fixture.RecordReadback(encoder);
            command_buffer.End();

            const Rhi::Fence fence = Rhi::Fence::Create(rsys.GetDeviceContext().GetDeviceInterface(), false);
            Rhi::Submission submission{};
            submission.command_buffers.push_back(command_buffer.GetHandle());
            if (fixture.slot_count > 0u) {
                // The copies the step recorded are declared here: the windows open with
                // this submission's completion, which the wait observes.
                submission.readbacks.push_back(fixture.pos_staging->GetAllocation());
                submission.readbacks.push_back(fixture.rot_staging->GetAllocation());
            }
            rsys.GetDeviceContext().Submit(submission, fence.GetHandle());
            if (!rsys.GetDeviceContext().WaitForFence(fence.GetHandle(), std::numeric_limits<uint64_t>::max())) {
                Check(false, label + ": the step did not complete");
                break;
            }

            for (uint32_t body : watched) {
                const glm::vec4 p = fixture.Position(body);
                if (!std::isfinite(p.x) || !std::isfinite(p.y) || !std::isfinite(p.z)) {
                    std::cerr << "FAIL: " << label << ": position of body " << body << " went non-finite at step "
                              << step << std::endl;
                    ++g_failures;
                    break;
                }
            }

            const float z = fixture.Position(watched.back()).z;
            if (step == 0u) {
                reference_z = z;
            } else {
                travelled = std::max(travelled, std::fabs(z - reference_z));
            }
        }

        // A case whose joints allow motion has to actually move — a scene that
        // never moves proves nothing about the joint solve. The fixed-only case is
        // the opposite assertion: its links are welded to static anchors, so they
        // must stay put.
        const bool expects_motion = kind != SceneKind::FixedOnly && kind != SceneKind::NoJoints;
        if (expects_motion) {
            Check(
                travelled > kJointMotionThreshold,
                label + ": the watched body moves under the joints, so the case exercises the solve"
            );
        } else if (kind == SceneKind::FixedOnly) {
            Check(travelled < kJointMotionThreshold, label + ": a link welded to a static anchor does not fall");
        }

        if (g_failures == failures_before) {
            std::cout << "xpbd joint color regression: " << label << " holds over " << kSteps << " steps (" << travelled
                      << " m travelled)" << std::endl;
        }
    }
} // namespace

int main() {
    SDL_Init(SDL_INIT_VIDEO);
    StartupOptions opt{.resol_x = 640, .resol_y = 480, .headless = true, .title = "XPBD Joint Color Regression"};
    auto cmc = MainClass::GetInstance();
    cmc->Initialize(&opt, SDL_INIT_VIDEO, SDL_LOG_PRIORITY_ERROR);
    auto rsys = &cmc->GetSystem<RenderSystem>();
    if (rsys == nullptr) {
        std::cerr << "xpbd joint color regression FAILED: no render system." << std::endl;
        return 1;
    }

    const SceneKind cases[] = {
        SceneKind::Mixed,
        SceneKind::DeadFixedDescriptors,
        SceneKind::FixedOnly,
        SceneKind::HingeOnly,
        SceneKind::NoJoints,
        SceneKind::LargeColor,
    };
    for (SceneKind kind : cases) {
        RunCase(*rsys, kind);
    }

    if (g_failures > 0) {
        std::cerr << "xpbd joint color regression failed" << std::endl;
        return 1;
    }
    std::cout << "xpbd joint color regression passed" << std::endl;
    return 0;
}
