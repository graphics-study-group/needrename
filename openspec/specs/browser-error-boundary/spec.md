# browser-error-boundary Specification

## Purpose

Defines how the engine's C++ error handling interfaces with a browser page: exception support and Asyncify are ambient properties of an Emscripten build rather than per-page link flags, any exception escaping the frame loop is contained into a deliberate, visible halt, and startup failures get the same reporting.

## Requirements

### Requirement: Native wasm exception handling is ambient in Emscripten builds

An Emscripten configure SHALL compile every C++ translation unit and link every executable with native wasm exception handling (`-fwasm-exceptions`), declared once at the build root. Executable targets SHALL NOT need to declare exception-mode flags of their own, and no page target SHALL be able to lose working catch behavior by omitting flags. The legacy JavaScript-based exception mode (`-fexceptions` with `-sNO_DISABLE_EXCEPTION_CATCHING=1`) SHALL NOT be used by any page.

#### Scenario: Engine recovery paths work on every engine page

- **WHEN** a browser page loads an asset containing a defect that the engine handles by catching internally (for example a malformed glTF primitive that import skips while continuing with the remaining primitives)
- **THEN** the page SHALL log the recovery and keep running
- **AND** the page SHALL NOT abort or lose the catch behavior that the desktop build of the same code has

#### Scenario: A newly added page inherits working exceptions

- **WHEN** a new Emscripten executable target is added that links the engine and declares no exception flags
- **THEN** its linked page SHALL have functioning C++ catch behavior without any per-target flag edit

#### Scenario: No page carries legacy exception flags

- **WHEN** the link and compile options of any Emscripten executable or its engine dependencies are inspected
- **THEN** no target SHALL pass `-fexceptions` or `-sNO_DISABLE_EXCEPTION_CATCHING`

### Requirement: Asyncify is ambient in Emscripten builds

Every Emscripten executable SHALL link Asyncify support with the documented stack size, declared once at the build root, so that synchronous engine waits can yield to the browser event loop and receive the WebGPU callbacks they poll for. No executable SHALL need a per-target Asyncify declaration to keep working.

#### Scenario: Startup wait completes on a page without local flags

- **WHEN** a browser page performs the startup adapter or device request wait and declares no Asyncify flags of its own
- **THEN** the wait SHALL yield to the browser event loop and complete as it does today

#### Scenario: A non-engine page keeps yielding

- **WHEN** a page that links no engine code (such as the raw WebGPU clear example) is built with its previous local Asyncify declaration removed
- **THEN** its own device-request wait SHALL still yield and complete

### Requirement: The frame loop contains escaping exceptions

The browser frame callback SHALL catch any exception that escapes a frame invocation. On catch, the page SHALL log the failure at critical level to the developer console, report it on the page overlay, and halt the frame loop deliberately; no further frames SHALL run. The page SHALL NOT abort and SHALL NOT freeze without a message.

#### Scenario: A frame-time throw becomes a reported halt

- **WHEN** an exception escapes a frame invocation (for example a throw out of component initialization during frame event processing)
- **THEN** the console SHALL carry a critical log naming the failure
- **AND** the overlay SHALL display a halt message the person looking at the page can read
- **AND** the frame loop SHALL stop issuing callbacks rather than aborting or freezing silently

#### Scenario: Unexceptional frames are unaffected

- **WHEN** frames run without any exception escaping
- **THEN** frame-loop behavior SHALL be indistinguishable from the current build

### Requirement: Deliberate halt reporting uses a guarded shell hook

A deliberate halt (frame-time or startup) SHALL report through a named reporting hook provided by the browser shell, and the report call SHALL be guarded so a page whose shell lacks the hook degrades to console-only reporting without crashing. The engine's per-frame log stream SHALL stay on the developer console; the overlay SHALL be reserved for failure reports.

#### Scenario: Halting with the engine shell

- **WHEN** a deliberate halt fires on a page wrapped in the engine shell
- **THEN** the overlay SHALL show the halt message and the existing dismiss interaction SHALL clear it

#### Scenario: Halting with a shell that has no hook

- **WHEN** a deliberate halt fires on a page whose shell provides no reporting hook
- **THEN** the failure SHALL still be logged to the console at critical level
- **AND** the page SHALL halt cleanly without the reporting call failing

#### Scenario: Verification tooling sees the failure

- **WHEN** a deliberate halt fires while a console capture harness is attached
- **THEN** the critical log line SHALL be present in the captured console output

### Requirement: Startup failures get the same reporting as frame failures

A fatal error during browser page startup, before the frame loop is registered, SHALL produce the same outcome as a frame-time failure: a critical console log, a message on the page overlay, and a deliberate stop. Every browser example SHALL route startup failures through this shared reporting path regardless of whether it previously caught exceptions at startup.

#### Scenario: Startup throw on an example without a top-level catch

- **WHEN** a startup-time exception escapes on a browser example that did not previously catch at top level (the physics example)
- **THEN** the page SHALL report the failure and stop deliberately instead of aborting uncaught

#### Scenario: Startup failure on an example that already caught

- **WHEN** a startup-time exception escapes on a browser example that already catches at startup (the editor and external-resource examples)
- **THEN** the failure SHALL additionally appear on the overlay instead of only in the console
- **AND** the desktop build of the same example SHALL keep failing with a diagnostic and a non-zero exit
