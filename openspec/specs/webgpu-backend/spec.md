# webgpu-backend Specification

## Purpose

Implements the backend-neutral contract on WebGPU and provides the two build shapes that use it: the browser build that is the product, and a desktop build kept only as a validation and A/B environment.

## Requirements

### Requirement: The backend implements the contract against the standard C interface

The WebGPU backend SHALL be written against the standard WebGPU C interface so that the same implementation compiles for the browser target and for a desktop WebGPU implementation. No browser-only or desktop-only API SHALL leak into the shared backend code.

#### Scenario: One implementation serves both builds

- **WHEN** the browser build and the desktop validation build are produced
- **THEN** they compile the same backend sources and differ only in platform glue and linked library

### Requirement: Dispatches run in their own compute scope and marks are no-ops

Each dispatch SHALL be recorded into a compute scope derived internally by the backend. Consecutive compute commands SHALL share one scope until a command or lifecycle boundary requires that scope to close. A synchronization mark SHALL record nothing: the backend's ordered command execution SHALL preserve the visibility declared by the mark without requiring a scope boundary at that point.

The backend SHALL close the current compute scope before a copy, clear, render scope, command-buffer completion, or encoder destruction. It SHALL NOT expose compute-scope begin/end operations to callers.

#### Scenario: Marked dispatches are ordered

- **WHEN** a recording contains dispatch, mark, dispatch
- **THEN** the second dispatch observes the first dispatch's writes and the mark records no standalone command

#### Scenario: Unmarked dispatches are still ordered

- **WHEN** a recording contains multiple compute dispatches with no mark or other intervening non-compute command
- **THEN** they execute in recording order within one compute scope and each observes the writes required from earlier commands

#### Scenario: Synchronization cost matches the caller's barrier count

- **WHEN** a recording contains N consecutive dispatches and M synchronization marks with no non-compute command between them
- **THEN** the backend uses one shared compute scope rather than N scopes and records no standalone commands for the M marks

#### Scenario: Non-compute command closes the scope

- **WHEN** a recording contains dispatch, a buffer copy or clear, then another dispatch
- **THEN** the first compute scope closes before the copy or clear and the later dispatch observes the completed intermediate operation

#### Scenario: Command-buffer completion closes the scope

- **WHEN** a command buffer is finished while a compute scope is still open
- **THEN** the backend closes the scope before finishing the command buffer and produces a valid submission

### Requirement: Bindings come from the interface description and are cached by content

Bind groups SHALL be built from the interface description's binding table, expanding combined samplers into separate texture and sampler entries and binding per-dispatch constants at the reserved location the description names. A bind group SHALL be reused for any later request with the same binding content, where content is the bound resource identity together with each entry's window offset and size.

#### Scenario: Same content reuses one bind group

- **WHEN** two dispatches bind the same resources with the same windows
- **THEN** one bind group object serves both

#### Scenario: Different window mints a distinct bind group

- **WHEN** two dispatches bind the same buffer at different window offsets
- **THEN** each receives its own bind group and sees its own window

#### Scenario: Name binding is unchanged for callers

- **WHEN** a caller binds a texture by the shader's interface name
- **THEN** the backend resolves it through the description without the caller knowing about group or binding numbers

### Requirement: Host access uses the mapped window with queue-ordered uploads

Host writes SHALL reach the device through queue-ordered uploads issued before the submission that consumes them. Readback SHALL be declared on the submission that fills it and SHALL open its window with that submission's completion, per the `rhi-readback-window` capability: the backend arms the map at submit and delivers it with completion, and the memory layer SHALL NOT pump device events, sleep, or register callbacks to deliver a window. Reading a readback buffer SHALL happen at the consumer's observation point, outside the device's event dispatch. No buffer that is mapped or has a pending map SHALL be consumed by device work.

#### Scenario: Writes are visible to the consuming submission

- **WHEN** a caller writes a buffer's window and a submission consuming it is recorded
- **THEN** the submission observes the written bytes

#### Scenario: Readback opens the window on completion

- **WHEN** the submission carrying a declared readback completes and its completion is observed
- **THEN** the listed buffer's window is open and the consumer reads it directly, with no map wait performed by the memory layer

#### Scenario: An undelivered window retries without blocking

- **WHEN** the frame pump observes the readback submission complete but the window not yet delivered
- **THEN** the registry stays queued and the read is retried on a later frame rather than waited on

#### Scenario: A mapped or pending-map buffer is not consumed by device work

- **WHEN** a buffer is mapped or has a pending map while a submission using it is recorded
- **THEN** the submission is rejected rather than silently invalidating the window

### Requirement: Frame completion advances through callbacks

Submission SHALL return without waiting. Completion SHALL be observed through a callback registered when the submission is handed to the queue (per the `webgpu-fence-completion` capability), which advances the completion ledger and the epoch watermark used for resource retirement. A frame slot whose previous work is not yet complete SHALL be skipped rather than waited on, and a frame slot SHALL be considered free the moment the submission that carried it has completed, regardless of any other work still queued on the device's single ordered queue.

A caller whose host contract requires synchronous completion — such as a physics step whose state must be settled when the call returns — MAY wait for a specific submission's completion on the browser. Such a wait SHALL suspend cooperatively (each round processes instance events and yields the event loop through the platform sleep primitive) rather than invoking a native blocking wait, and completion SHALL be delivered through the event pump. Frame-loop callers SHALL keep the skip-not-wait shape.

An explicit synchronous fence wait on the native desktop backend MAY block through the platform's wait primitive. It SHALL preserve the caller's timeout and completion semantics and SHALL NOT emulate blocking with repeated short sleeps. The browser backend SHALL continue to deliver completion through its event pump.

#### Scenario: Retirement advances from callbacks

- **WHEN** a submission completes
- **THEN** its completion callback advances the completed prefix and retired resources become reclaimable

#### Scenario: Busy frame slot is skipped

- **WHEN** the frame loop finds its next slot still busy
- **THEN** the frame is skipped and retried on the next tick instead of blocking

#### Scenario: Slot freedom is per-submission

- **WHEN** a render slot's submission has completed while later physics submissions are still queued
- **THEN** the frame loop finds the slot free and proceeds with the frame

#### Scenario: Physics page presents while unpaused

- **WHEN** the browser physics example runs unpaused with GPU physics in flight
- **THEN** frames are presented continuously rather than dropped while the physics queue is non-empty

#### Scenario: Native fence wait completes without polling sleeps

- **WHEN** native code explicitly waits for submitted work with a finite or infinite timeout
- **THEN** the backend uses the platform blocking-wait facility and returns the same completion or timeout result without a short-sleep polling loop

#### Scenario: Browser synchronous wait suspends cooperatively

- **WHEN** browser code with a synchronous host contract waits for a submission's completion
- **THEN** the wait yields the event loop each round, completion is delivered through the event pump, and no native blocking wait is invoked

#### Scenario: Frame-loop waits stay non-blocking

- **WHEN** browser code processes an outstanding frame-slot completion
- **THEN** it continues through the event pump without waiting on the slot

### Requirement: Presentation uses the host surface

The backend SHALL present through the host's surface abstraction, taking one surface image per frame and presenting it at the end of the frame. The CPU-side frame ring and its per-frame windows SHALL remain valid regardless of how many surface images the host exposes.

Native presentation SHALL select Mailbox when the surface supports it and SHALL fall back to FIFO otherwise. Browser presentation SHALL use FIFO. Immediate mode SHALL NOT be selected as the default on either target.

#### Scenario: Frame renders to the surface

- **WHEN** a frame is recorded and presented in the browser build
- **THEN** the rendered image reaches the canvas

#### Scenario: Native surface supports Mailbox

- **WHEN** a native surface offers both Mailbox and FIFO
- **THEN** the backend selects Mailbox

#### Scenario: Native surface lacks Mailbox

- **WHEN** a native surface offers FIFO but not Mailbox
- **THEN** the backend configures FIFO and presentation remains valid

#### Scenario: Frame ring is independent of surface image count

- **WHEN** the host exposes one surface image while the frame ring has three slots
- **THEN** per-frame windows stay distinct and no slot's data is overwritten while in flight

### Requirement: Per-command constants are published in batches

The backend SHALL accumulate constant windows recorded into one command buffer and SHALL publish their contiguous used range with at most one queue write immediately before that command buffer is submitted. Commands recorded into different command buffers SHALL retain independent host staging even when their device-side window offsets are identical.

Publication SHALL follow queue order relative to other submissions. Recording command buffers in an interleaved order MUST NOT allow one submission's constants to overwrite values still needed by an earlier submission. Unused bytes in each fixed-size constant window SHALL be zero, and a recording that exceeds the available ring capacity SHALL report an error rather than silently wrapping or splitting publication.

#### Scenario: One submission publishes its constants once

- **WHEN** a command buffer records multiple commands carrying constant blocks and is submitted
- **THEN** the backend publishes all of those windows with one contiguous queue write before the submission

#### Scenario: Interleaved recording preserves submission ordering

- **WHEN** command buffers A and B are recorded with different constants and then submitted in the order A, B
- **THEN** A observes A's values and B observes B's values despite any reuse of device-side window offsets

#### Scenario: Short constant block has deterministic padding

- **WHEN** a command records fewer bytes than its declared constant window
- **THEN** the shader observes the recorded prefix and zeroes in the remainder of the window

#### Scenario: Constant ring capacity is exceeded

- **WHEN** one command buffer records more constant windows than the ring can hold
- **THEN** recording reports an explicit error and does not wrap onto an earlier window

### Requirement: Dispatch validation remains active in every build configuration

The backend SHALL validate named interfaces, supplied resource types, and writable storage-buffer aliasing while recording dispatches in both Release and Debug configurations. Invalid input SHALL produce a diagnostic that identifies the kernel and offending interface or buffers. Performance work MUST NOT disable these checks or defer them solely to the underlying WebGPU implementation.

#### Scenario: Writable storage aliasing is rejected

- **WHEN** one dispatch binds the same buffer through multiple storage interfaces and at least one interface is writable
- **THEN** recording reports an error naming the kernel and conflicting bindings before issuing the dispatch

#### Scenario: Resource type mismatch is rejected

- **WHEN** a dispatch supplies a buffer for an interface that requires a texture or a texture for an interface that requires a buffer
- **THEN** recording reports an error naming the kernel and interface

#### Scenario: Valid dispatch retains identical behavior across configurations

- **WHEN** the same valid dispatch is recorded in Release and Debug builds
- **THEN** both produce the same bound resources, constants, and dispatch grid

### Requirement: Errors and device loss are reported

Invalid usage, uncaptured errors and device loss SHALL be reported through the engine's logging and debug path with enough context to identify the failing operation. Device loss SHALL NOT be silent.

#### Scenario: Validation error is surfaced

- **WHEN** a recorded operation violates the API's validation rules
- **THEN** the error is reported through the logging path and names the failing operation

#### Scenario: Device loss is surfaced

- **WHEN** the device is lost
- **THEN** the loss is reported and the engine does not continue rendering silently

### Requirement: The desktop build is a validation environment only

A desktop build of the WebGPU backend SHALL exist to validate behavior outside a browser and to run headless cross-backend comparisons. It SHALL NOT grow platform features such as its own window management, input handling or editor support; the browser remains the behavioral reference.

#### Scenario: Headless cross-backend comparison runs

- **WHEN** the same scene is rendered by the desktop WebGPU build and by the Vulkan build
- **THEN** both produce an image and the two can be compared pixel by pixel

#### Scenario: No platform feature creep

- **WHEN** the desktop build's surface is inspected
- **THEN** it provides rendering and readback only, with no window, input or editor integration
