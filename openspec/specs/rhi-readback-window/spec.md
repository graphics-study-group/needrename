# rhi-readback-window Specification

## Purpose

TBD - created by archiving change unify-readback-window. Update Purpose after archive.

## Requirements

### Requirement: A readback is declared on the submission that fills it

The caller SHALL list every buffer a submission makes host-readable in that submission's `readbacks` field when the submission is handed to the queue. The declaration is the only mechanism by which the backend learns the list; no resource-usage tracking SHALL be introduced. A listed buffer that was not created as a readback target SHALL be reported with a diagnostic rather than armed. A submit call carrying no valid command buffer SHALL ignore the list: no work exists to observe, so nothing is armed.

#### Scenario: Declared buffer opens with completion

- **WHEN** a submission listing a readback target completes
- **THEN** that buffer's window is open and host-readable

#### Scenario: Non-readback declaration is reported

- **WHEN** a submission's readbacks list names a buffer that is not a readback target
- **THEN** the submit reports a diagnostic naming the buffer and does not arm it

#### Scenario: Empty submit ignores the list

- **WHEN** a submit call carries no valid command buffer
- **THEN** no map is armed for any listed buffer and no submission identifier is consumed

### Requirement: The window opens with the submission's completion

The backend SHALL arm each listed buffer's map when the submission is handed to the queue — on the WebGPU backend immediately after the queue submit, so the map's resolve condition covers the submission's own copy — and SHALL deliver the window when the submission's completion is observed. On the Vulkan backend the delivery SHALL invalidate the listed ranges at the completion observation point, making device writes host-visible without caller ceremony. The memory layer SHALL NOT pump device events, sleep, or register callbacks on a caller's behalf to deliver a window.

#### Scenario: Arming follows the queue submit

- **WHEN** a submission with readbacks is handed to the WebGPU queue
- **THEN** each listed buffer's map is requested after the queue submit, and the map's resolve condition includes the submission's copy

#### Scenario: Vulkan invalidate rides completion

- **WHEN** a submission with readbacks is observed complete on the Vulkan backend
- **THEN** the listed ranges have been invalidated before any host read that follows the observation, with no caller-side invalidate call

#### Scenario: The memory layer holds no wait

- **WHEN** a map's delivery requires event rounds
- **THEN** those rounds belong to the caller's completion wait, and no memory-layer function pumps, sleeps, or arms on the reader's behalf

### Requirement: Reading is a consumer-side act

A read of a readback buffer SHALL answer through a poll-shaped read that reports null while the window is undelivered and performs no side effects. User readback code SHALL run at the consumer's observation point, outside the device's event dispatch. The backend's delivery callbacks SHALL perform bookkeeping only — setting the window state, never invoking user readback code from inside the dispatch.

#### Scenario: Poll before delivery is null and inert

- **WHEN** a readback buffer's window has not been delivered
- **THEN** the read answers null without pumping events, sleeping, or arming a map

#### Scenario: Delivery callbacks stay bookkeeping-only

- **WHEN** a map or completion callback fires inside the event pump
- **THEN** it sets window state only, and user readback code runs at the consumer's observation point after the pump

#### Scenario: A synchronous caller reads after its wait

- **WHEN** a synchronous caller's completion wait returns
- **THEN** every window the submission listed is open and the caller reads directly

### Requirement: Release closes the window

`ReleaseReadback` SHALL close the window on the WebGPU backend and SHALL be a documented no-op on the Vulkan backend, whose window never closes. Releasing an already-unmapped buffer SHALL be harmless. A mapped or pending-map buffer SHALL be released before any later submission targets it.

#### Scenario: Released buffer accepts the next copy

- **WHEN** a readback buffer is released and a later submission records a copy into it
- **THEN** the submission is valid and the new window opens on the new submission's completion

#### Scenario: Double release is harmless

- **WHEN** release is called on an already-unmapped buffer
- **THEN** the call does nothing and reports no error

#### Scenario: Vulkan release is a documented no-op

- **WHEN** release is called on the Vulkan backend
- **THEN** the window stays open and the call's documentation states that this backend's window never closes
