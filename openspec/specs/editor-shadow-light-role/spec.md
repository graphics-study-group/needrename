# editor-shadow-light-role Specification

## Purpose

Presents the scene's unique shadow-caster role inside the editor: which directional light casts cascaded shadows, why the other flagged lights do not, and which shadow settings are editable where, so that shadow configuration is explicit instead of silently resolved by the engine.

## Requirements

### Requirement: Editing a light never modifies another light

Editing a directional or point light's `m_cast_shadow` flag in the inspector SHALL change only that light. Enabling a second light SHALL NOT clear the first. Among flagged directional lights the earliest created SHALL hold the directional role and every other flagged directional's inspector SHALL warn that the light will not cast shadows.

#### Scenario: Enabling a second light leaves the first one flagged

- **WHEN** the user enables Cast Shadow on directional light B while directional light A holds the role
- **THEN** A's and B's flags both stay set, A keeps casting shadows because it was created first, and the inspector of B warns that it does not cast shadows while A holds the role

#### Scenario: Unchecking the only flagged light releases the role

- **WHEN** the user disables Cast Shadow on the current role holder while no other directional light is flagged
- **THEN** no directional light casts shadows, and directional shadow rendering stops on the following frames while point shadows continue independently

#### Scenario: Another flagged light takes over

- **WHEN** the user disables Cast Shadow on the current role holder while another flagged directional light exists
- **THEN** the earliest created remaining flagged light casts shadows from the following frames

### Requirement: Role state is visible on every light

The inspector SHALL show shadow eligibility for the selected light's type. A directional non-holder SHALL name the current directional holder or state that no directional light casts shadows. A point SHALL show its own assignment or reason for having none. A spot SHALL indicate that its type is unsupported.

#### Scenario: The holder is labelled

- **WHEN** the user selects the directional light that currently holds the shadow-caster role
- **THEN** its inspector labels it as the scene's directional shadow caster and shows its shadow settings

#### Scenario: A flagged non-holder warns

- **WHEN** the user selects a directional light whose `m_cast_shadow` flag is set while another directional light holds the role
- **THEN** its inspector warns that it does not cast shadows and names the light that holds the role

#### Scenario: A non-holder explains itself

- **WHEN** the user selects an unflagged, non-holder directional light
- **THEN** its inspector shows a notice naming the directional light that currently casts shadows

#### Scenario: No light holds the role

- **WHEN** no directional light in the scene has `m_cast_shadow` set
- **THEN** the inspector of a directional light states that no directional light currently casts shadows

#### Scenario: A point gets a slot or a reason

- **WHEN** the user inspects points with different allocation outcomes after the scene updates
- **THEN** each holder shows its assigned slot and other points distinguish disabled shadows, shadow overflow, exclusion by the additional light limit, invalid input or projection failure as applicable
- **AND** a clamped point shows the effective range and no point claims the directional role

#### Scenario: A waiting point takes over

- **WHEN** the user turns off Cast Shadow on one of four assigned points while a fifth eligible point is waiting
- **THEN** the fifth point's inspector reflects the assignment on the next scene update and every other light's stored settings are unchanged

### Requirement: Shadow settings are editable on the holder only

`m_cascade_count` and `m_shadow_distance` SHALL be editable only on the directional holder. They SHALL remain visible and read-only on other directionals. The point inspector SHALL hide cascade controls. Changing type or role SHALL preserve all stored settings.

#### Scenario: Settings disabled on a non-holder

- **WHEN** the user views a directional light that does not hold the role
- **THEN** the cascade count and shadow distance fields are visible but not editable

#### Scenario: Settings preserved when the role passes

- **WHEN** the role moves from light A to light B and back to light A
- **THEN** each light's stored cascade count and shadow distance are unchanged

### Requirement: Point lights have independent editor controls

The editor SHALL offer a Point Light creation preset with range 10 and Cast Shadow off. Every point inspector SHALL allow editing Range and Cast Shadow regardless of assignment. The preset SHALL leave the component defaults and existing directional presets unchanged.

#### Scenario: Create a local light

- **WHEN** the user adds a point through the hierarchy menu
- **THEN** the new light is a point with range 10 and shadows disabled
- **AND** the user can change its range without enabling shadows

#### Scenario: Change type and return

- **WHEN** the user changes a configured directional light to a point, edits its range and switches back
- **THEN** the original cascade settings return and the point range remains stored
