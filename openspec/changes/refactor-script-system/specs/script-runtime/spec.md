## MODIFIED Requirements

### Requirement: Per-VM state and module identity

Each ScriptVM SHALL own its VM, sandbox, bindings, caches and live references. Hosts SHALL be able to preload modules and supply a resolver. Repeated loads of a resolved identity SHALL share a result within the VM. A missing resolver or failed load SHALL report a script error without invalidating other modules.

#### Scenario: Isolated hosts
- **WHEN** two systems preload different modules at the same name and the first is destroyed
- **THEN** the second still sees only its own bindings, cached values and valid references

#### Scenario: Load without a project
- **WHEN** a standalone script requires a preload twice and then requests an unknown module
- **THEN** the preload executes once, the unknown name is reported and subsequent valid calls succeed
