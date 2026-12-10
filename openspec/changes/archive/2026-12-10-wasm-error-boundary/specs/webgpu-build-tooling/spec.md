## ADDED Requirements

### Requirement: Browser builds pin the Emscripten toolchain version

The browser build SHALL name one pinned emsdk version (6.0.13). An Emscripten configure SHALL verify at configure time that the toolchain matches the pinned version exactly and SHALL fail configuration with a diagnostic naming the installed version, the pinned version, and the explicit cache-variable override when they differ. Setting that override SHALL be the only sanctioned way to configure against a different emsdk version. Maintained browser build documentation SHALL name the pinned version in its install and activate commands and SHALL NOT instruct installing `latest`.

#### Scenario: Configure with the pinned toolchain

- **WHEN** a developer configures the `emscripten` preset with the pinned emsdk active
- **THEN** configuration SHALL succeed without a version diagnostic

#### Scenario: Configure with a mismatched toolchain

- **WHEN** a developer configures the `emscripten` preset with any other emsdk version active and no override set
- **THEN** configuration SHALL fail with a diagnostic naming the installed version, the pinned version, and the override variable
- **AND** no partial configure SHALL be produced

#### Scenario: Deliberate toolchain upgrade

- **WHEN** a developer sets the override variable to a different version after a deliberate toolchain upgrade
- **THEN** configuration SHALL proceed against that version without editing build files

#### Scenario: Documentation names the version

- **WHEN** a developer follows the browser WebGPU guide from a clean checkout
- **THEN** the guide's emsdk install and activate commands SHALL name the pinned version rather than `latest`
