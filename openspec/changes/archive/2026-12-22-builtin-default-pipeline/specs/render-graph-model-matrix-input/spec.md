## REMOVED Requirements

### Requirement: ComplexRenderGraphBuilder imports the render-owned model matrices buffer

**Reason**: `ComplexRenderGraphBuilder` no longer exists. The default frame pipeline is `builtin://pipeline/default_pipeline.asset`, so the same obligation is stated on that script (see the requirement below) and is discharged through the scripting facade rather than a C++ builder.

**Migration**: Nothing an asset author writes changes: the script calls `rg:ImportModelMatrices()` and declares the buffer on the shadow and lit passes, which is what the builder did in C++. Any host that built a graph through the builder installs the default pipeline instead.

## ADDED Requirements

### Requirement: The default pipeline imports the render-owned model matrices buffer

The builtin default SHALL take no model matrices argument. It SHALL always call `rg:ImportModelMatrices()` with the facade's fixed `prev_access = ShaderRandomWrite` and declare reads on every shadow cascade and the main lit pass. The graph SHALL keep the same render-owned buffer object across storage reallocations and require no rebuild when the producer starts writing.

#### Scenario: Lit pass consumes model matrices
- **WHEN** the builtin graph is compiled
- **THEN** the main lit pass declares a read of the buffer imported with previous access `ShaderRandomWrite`

#### Scenario: Model matrices used in the shadow passes

- **WHEN** the default pipeline builds its graph
- **THEN** every shadow cascade pass declares a read of the imported model matrices buffer
- **AND** the compiler inserts a barrier from the producer's write to that read

#### Scenario: The import is unconditional

- **WHEN** the default pipeline is installed before any physics work has been recorded
- **THEN** the model matrices buffer is still imported and declared on the shadow and lit passes
- **AND** the graph is not rebuilt when the producer later starts writing

#### Scenario: Reallocation after graph construction does not dangle

- **WHEN** the model matrices buffer's storage is reallocated after the default graph has been built
- **THEN** the graph still references a live buffer, because the buffer object is not replaced
- **AND** the buffer handle the graph resolves when recording is the current one
