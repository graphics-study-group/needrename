# webgpu-backend Delta

## MODIFIED Requirements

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
