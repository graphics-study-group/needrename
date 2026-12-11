# render-graph-model-matrix-input

Delta spec for the default pipeline's model matrices input. Change: `ComplexRenderGraphBuilder` is deleted; the default pipeline is a script asset, so the requirement is restated on the script and the facade it uses.

## REMOVED Requirements

### Requirement: ComplexRenderGraphBuilder imports the render-owned model matrices buffer

**Reason**: `ComplexRenderGraphBuilder` no longer exists. The default frame pipeline is `builtin://pipeline/default_pipeline.asset`, so the same obligation is stated on that script (see the requirement below) and is discharged through the scripting facade rather than a C++ builder.

**Migration**: Nothing an asset author writes changes: the script calls `rg:ImportModelMatrices()` and declares the buffer on the shadow and lit passes, which is what the builder did in C++. Any host that built a graph through the builder installs the default pipeline instead.

## ADDED Requirements

### Requirement: The default pipeline imports the render-owned model matrices buffer

The shipped default pipeline script (`builtin://pipeline/default_pipeline.asset`) SHALL take no model matrices input. It SHALL import the render system's model matrices buffer unconditionally through `rg:ImportModelMatrices()` and SHALL:
1. Import the buffer with `prev_access = ShaderRandomWrite` (the facade's fixed import contract)
2. Declare a read on the shadow cascade passes
3. Declare a read on the main lit pass

The import SHALL NOT depend on any build-time condition, and the built graph SHALL NOT need to be rebuilt when the producer starts writing. The graph SHALL hold a reference to the buffer object, which stays valid for the graph's lifetime because the object is never replaced — only its storage may be reallocated in place.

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
