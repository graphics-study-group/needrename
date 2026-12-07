# webgpu-fence-completion Delta

## MODIFIED Requirements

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

## ADDED Requirements

### Requirement: A device-idle drain rides the same future wait

`WaitForIdle` on the browser SHALL drain outstanding submissions through the same form the fence wait uses — arm a wait-only work-done future covering the outstanding work, suspend once through `wgpuInstanceWaitAny`, pump for the ledger — rather than a poll loop with a platform sleep primitive. The drain SHALL NOT return while the completion ledger has not observed the newest registered submission, and its loop SHALL re-arm rather than sleep when an observation is still outstanding.

#### Scenario: Idle pays one suspension per outstanding observation

- **WHEN** the browser drains a device with an unobserved submission in flight
- **THEN** the drain suspends through the platform's future wait until the work resolves and its pump advances the ledger, instead of sleeping between poll rounds

#### Scenario: The drain never answers unobserved work as idle

- **WHEN** the newest registered submission has not been observed complete
- **THEN** the drain keeps waiting rather than returning, and the parked-resource release runs only after the ledger catches up
