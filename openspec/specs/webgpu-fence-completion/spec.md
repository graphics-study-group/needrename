# webgpu-fence-completion Specification

## Purpose

Defines per-submission completion tracking on the WebGPU backend: a `Fence` that names the submission that carried it, completion observation registered at submit time, the device completion ledger, a poll that is a flag read, the browser's cooperative true wait, and epoch reports that follow observed completion. The browser build is the product; the native desktop build keeps the platform's blocking-wait facility.

## Requirements

### Requirement: A fence names the submission that carried it

The WebGPU backend SHALL give every `Fence` a handle that resolves to the fence's own state. `Submit` SHALL stamp the fence passed alongside a submission with the identifier of that submission. A fence created and never submitted-with SHALL report complete (matching a fence created signaled), and `Reset` SHALL make the fence report not-complete until the next `Submit` stamps it. The handle's validity SHALL equal the `Fence` object's lifetime, the same rule a Vulkan fence handle follows.

#### Scenario: Slot completes independently of later work

- **WHEN** a fence's stamped submission has completed while later submissions are still queued
- **THEN** a poll of that fence reports complete even though the queue is not drained

#### Scenario: Reset opens the not-complete window

- **WHEN** a fence is reset and has not yet been submitted with again
- **THEN** polls of that fence report not-complete

#### Scenario: Unstamped fence answers complete

- **WHEN** a fence created signaled is polled before any submission stamps it
- **THEN** the poll reports complete

### Requirement: Completion observation registers at submit time

Every submission handed to the queue SHALL register its work-done callback when the submission is handed over. The callback SHALL advance the device's completion ledger (the highest completed submission identifier) and SHALL invoke the submission's `on_complete` when present. A submit call whose submission carries no valid command buffer SHALL consume no identifier and register no callback.

#### Scenario: The wait registers nothing

- **WHEN** a caller waits on a fence whose submission was already handed to the queue
- **THEN** the wait path registers no new work-done callback on the caller's behalf

#### Scenario: Ledger advances and riders run

- **WHEN** the queue completes all work up to a registered submission
- **THEN** the ledger advances to that submission's identifier and the submission's `on_complete` runs

#### Scenario: Empty submit stays unbooked

- **WHEN** `Submit` is called with no valid command buffer
- **THEN** no submission identifier is consumed and no completion callback is registered

### Requirement: A poll is a flag read

`WaitForFence` with a zero timeout SHALL answer by comparing the fence's stamped identifier against the completion ledger. A poll SHALL NOT register callbacks, process device events, or sleep, and SHALL answer per-fence rather than queue-wide.

#### Scenario: Poll is side-effect free

- **WHEN** a poll is invoked on the browser
- **THEN** the call performs no event processing, no callback registration, and no sleep

#### Scenario: Busy slot is a per-fence answer

- **WHEN** the frame loop polls a slot whose submission is still executing while an unrelated submission also runs
- **THEN** the poll reports the slot's own completion state, independent of the unrelated submission

### Requirement: A browser wait is a cooperative true wait

`WaitForFence` with a nonzero timeout on the browser SHALL wait without a give-up budget by handing the budget to the platform's future wait: the wait arms one wait-only work-done future and suspends once through `wgpuInstanceWaitAny`, which the browser implements as a single async suspension of the caller, woken when the future's underlying promise resolves. The ledger observation SHALL arrive through the wait's completion pump — one event-processing round after the future resolves, delivering the submit-registered completion callback and, with it, the same drain's riders. The wait SHALL NOT report failure while the submission is merely not yet observed complete. On native desktop WebGPU the wait SHALL keep the platform's blocking-wait facility. No wait path on either target SHALL poll with a platform sleep primitive.

#### Scenario: True wait observes completion

- **WHEN** browser code waits on a fence whose submission completes while the wait is suspended
- **THEN** the wait returns success after its completion pump delivers the ledger observation, and no budget expiration can preempt the wait

#### Scenario: The event loop stays alive during the wait

- **WHEN** the browser wait is suspended inside the platform's future wait
- **THEN** browser events and the completion delivery itself continue to run, because the suspension yields the event loop

#### Scenario: The wait's pump delivers the completion riders

- **WHEN** the waited future resolves and the wait performs its completion pump
- **THEN** the submit-registered completion callback advances the ledger and the submission's readback windows open in the same drain

### Requirement: A device-idle drain rides the same future wait

`WaitForIdle` on the browser SHALL drain outstanding submissions through the same form the fence wait uses — arm a wait-only work-done future covering the outstanding work, suspend once through `wgpuInstanceWaitAny`, pump for the ledger — rather than a poll loop with a platform sleep primitive. The drain SHALL NOT return while the completion ledger has not observed the newest registered submission, and its loop SHALL re-arm rather than sleep when an observation is still outstanding.

#### Scenario: Idle pays one suspension per outstanding observation

- **WHEN** the browser drains a device with an unobserved submission in flight
- **THEN** the drain suspends through the platform's future wait until the work resolves and its pump advances the ledger, instead of sleeping between poll rounds

#### Scenario: The drain never answers unobserved work as idle

- **WHEN** the newest registered submission has not been observed complete
- **THEN** the drain keeps waiting rather than returning, and the parked-resource release runs only after the ledger catches up

### Requirement: Epoch reports follow observed completion

A completion report for a submission's epoch SHALL be issued only after the backend observed that submission's completion. A reporter SHALL NOT issue a report on the basis of a wait that gave up.

#### Scenario: No report before observation

- **WHEN** a physics step's submission has not completed
- **THEN** no epoch report for that step is issued

#### Scenario: Report lands with the observation

- **WHEN** a step's wait observes the submission's completion
- **THEN** the epoch report for that step is issued exactly then
