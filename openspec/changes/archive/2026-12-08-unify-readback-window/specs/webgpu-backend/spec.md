# webgpu-backend Delta

## MODIFIED Requirements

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
