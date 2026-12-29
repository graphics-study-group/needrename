# Spec Delta

## Purpose

Allow a pipeline script to record reusable fullscreen effects with graphics templates, named graph inputs and the current pass attachments.

## ADDED Requirements

### Requirement: Templates can draw directly into a graphics pass

A graphics callback SHALL support `DrawFullscreen` with a material template asset and named resources, without a scene mesh, renderer list, persistent material instance or per-object tag lookup. Each draw SHALL use its own compatible state and shaders and the current attachment set.

#### Scenario: Multiple templates share one target

- **WHEN** the callback records two templates with disjoint stencil tests in one graphics scope
- **THEN** both draws contribute to the same target, untouched pixels preserve the clear or loaded value and the second draw does not clear the first

#### Scenario: A color-only effect runs without a scene object

- **WHEN** a compatible template uses only a declared input and a color attachment
- **THEN** one fullscreen draw covers the attachment without a depth target or active scene renderer

#### Scenario: The command is used outside a graphics scope

- **WHEN** a compute callback requests a fullscreen draw
- **THEN** the command reports the scope error before issuing the draw

### Requirement: Named resources must match the graph and shader

The command SHALL accept the same named image and buffer handle conventions as `Dispatch`. Each provided resource SHALL belong to the active graph, match the pass's declared use and meet the reflected input contract. Recording SHALL reject missing, unknown, incompatible or undeclared bindings with a diagnostic identifying the pass and offending input.

#### Scenario: A pass samples a texture and reads a buffer

- **WHEN** a pass declares both reads and supplies matching handle entries named by the template
- **THEN** the shader sees both current resources and its color output goes to the declared attachment

#### Scenario: A binding cannot establish a graph dependency

- **WHEN** the callback names a sampled texture that the pass never declared for sampling
- **THEN** the draw fails before submission of that draw and follows the existing callback error policy

#### Scenario: Binding and template failures are actionable

- **WHEN** an input is missing, has the wrong kind or names an unknown slot, or the template cannot render to the active formats
- **THEN** the diagnostic identifies the template and mismatched input or attachment and the invalid draw is skipped

### Requirement: Fullscreen draws use current view and resource state

Fullscreen templates SHALL have access to compatible scene, light, shadow and selected camera data. Draws SHALL respect the current rendering extent and active viewport. Graph or target replacement SHALL refresh affected bindings while retaining in-flight resources until safe retirement.

#### Scenario: The selected camera is not slot zero

- **WHEN** the callback selects a camera in a nonzero slot and uses a template with view and scene inputs
- **THEN** that draw receives the selected camera and the same scene light and shadow data as a scene draw for that view

#### Scenario: The offscreen size changes

- **WHEN** a smaller offscreen target is drawn, resized and drawn again using a cached template
- **THEN** each draw covers its actual target extent and reads the corresponding current texture views

#### Scenario: A graph is retired after a draw

- **WHEN** a graph with recorded fullscreen draws is replaced while previous work remains in flight
- **THEN** subsequent frames use the replacement and previously referenced GPU resources remain valid until completion
