# Tasks

## 1. Declaration order and content validity

- [x] 1.1 Change `new_rendergraph_test` to declare the G-Buffer writer first. Capture actual callback order and retain the old ordering as a failing compilation case with pass and resource diagnostics.
- [ ] 1.2 Normalize compatible image and buffer roles per pass. Test duplicate roles, both declaration orders, supported read-write updates, unsupported feedback and absence of self-edges.
- [x] 1.3 Replace pair reversal in `RenderGraphBuilder` with last-writer and outstanding-reader tracking. Verify W1, R1, R2, W2, R3 and consecutive writes for both textures and buffers, including initialized imports.
- [x] 1.4 Distinguish prior-content requirements from device accesses. Test clear with depth tests or blending, first-use load rejection, independent discarded aspects and reinitialization after discard.
- [x] 1.5 Derive transitions and cross-queue dependencies from compiled order. Extend `rendergraph_transient_buffer_test` with readback of both versions and verify per-handle barriers, global markers and reader stage coverage.
- [x] 1.6 Document ordering and migration in `docs/render_pipeline_scripts.md`. Check its examples compile with producers declared before consumers.

## 2. Portable attachments and views

- [ ] 2.1 Add combined format negotiation and aspect-aware target classification. Test supported, unavailable and misspelled requests, plus existing D32 shadow targets.
- [ ] 2.2 Add full attachment and depth-only sampled views. Exercise cache identity and resize with a fixture that reads the new depth value after reallocation.
- [ ] 2.3 Carry independent clear, load, store and read-only intent through graph descriptors, Luau parsing, `RenderPipeline.d.luau` and RHI rendering descriptions. Verify a nonzero stencil clear survives a depth-only clear.
- [x] 2.4 Document the script fields, defaults and invalid combinations. Exercise a valid typed script and reject read-only clears, incompatible draws and sampled writable depth.

## 3. Backend recording and validation

- [ ] 3.1 Wire Vulkan pipeline formats, stencil state, attachment views and read-only transitions. Verify matching descriptor layouts and test-stage plus sampling access under synchronization validation.
- [ ] 3.2 Wire WebGPU depth and stencil actions, read-only flags, face state, masks and per-draw references. Test back-to-back references and report unsupported face differences without recording invalid commands.
- [ ] 3.3 Verify raw depth reflection and shader baking on both backends. Read a known depth via a shader while testing stencil and confirm ordinary depth-comparison shadow sampling still works.
- [ ] 3.4 Add a native overlapping-surface fixture for both backends. Compare color readback in both orders, including masked high bits, stencil failure, depth failure and equality tests with writes disabled.
- [ ] 3.5 Run existing scripted and default pipeline tests, shadow and resize checks, and diagnostic variants. Record backend validation results and update the Wiki's stage 1 status only for verified behavior.
