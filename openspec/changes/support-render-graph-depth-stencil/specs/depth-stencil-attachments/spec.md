# Spec Delta

## Purpose

Give script authors portable control over depth and stencil contents, testing and sampling across graphics passes on Vulkan and WebGPU.

## ADDED Requirements

### Requirement: Portable combined targets preserve their aspects

A script SHALL be able to request one resizable, sampleable depth-stencil attachment with at least 24 depth bits and eight stencil bits. The renderer SHALL support a combined attachment view and a depth-only sampled view of the same storage. Unsupported requests SHALL fail with a format diagnostic. Existing depth-only targets SHALL retain their behavior.

#### Scenario: Resize refreshes both views

- **WHEN** a combined target is resized and used again
- **THEN** tests and sampled reads access the same new storage at the requested extent without stale views

#### Scenario: Combined support is missing

- **WHEN** no available format satisfies the requested attachment and sampling uses
- **THEN** the request fails explicitly without falling back to color or losing stencil

#### Scenario: A shadow map remains depth-only

- **WHEN** an existing D32 shadow attachment is rendered and sampled through a comparison sampler
- **THEN** the original shadow path works without a stencil attachment or stencil operations

### Requirement: Attachment operations are independent per aspect

Script and native graphics passes SHALL express separate depth and stencil load, clear, store and read-only choices. A read-only aspect SHALL preserve incoming contents and prohibit clears, discards and draws that could write it. An unsupported combination SHALL produce a diagnostic.

#### Scenario: A nonzero stencil clear survives a depth clear

- **WHEN** a pass clears stencil to 165 and stores it, and the next pass loads stencil and clears depth
- **THEN** untouched pixels still pass a stencil equality test for 165 and expose the second depth clear

#### Scenario: A read-only draw tries to write

- **WHEN** a draw enables depth writes on read-only depth or stencil replacement with a nonzero write mask on read-only stencil
- **THEN** the renderer reports the incompatible state and does not issue the invalid draw

### Requirement: Simultaneous depth sampling and read-only tests

A graphics pass SHALL be able to bind the same combined texture for read-only depth and stencil attachment use and raw depth sampling. Both uses SHALL hold regardless of declaration order. Unsupported simultaneous sampling and writing of the same aspect SHALL be rejected.

#### Scenario: A shader reads the tested surface

- **WHEN** a pass tests stored stencil and fetches stored depth at the corresponding pixel
- **THEN** only matching pixels receive the sampled numeric depth and neither aspect changes
- **AND** exchanging the order of the sampled and attachment declarations yields the same result

#### Scenario: Conflicting uses cannot overwrite each other

- **WHEN** a pass declares sampled depth and writable depth for the same texture
- **THEN** the graph reports a conflict before recording

### Requirement: Template stencil state controls each draw

Graphics draws SHALL honor enabled stencil testing, front and back comparisons, fail, depth-fail and pass operations, reference, read mask and write mask. Unsupported face-specific combinations SHALL be diagnosed. Changing templates within a pass SHALL apply the new state and reference.

#### Scenario: The nearest successful fragment owns the masked bits

- **WHEN** two overlapping surfaces use different references with masked replacement on success and keep on failure
- **THEN** both draw orders leave the nearer reference in the masked bits and preserve the other bits
- **AND** a depth failure or a failed stencil comparison leaves the stored value unchanged

#### Scenario: Equal tests switch references

- **WHEN** two successive draws use equal comparisons, different references, zero write masks and keep operations
- **THEN** each colors only the pixels matching its own masked reference and the stored stencil stays unchanged
