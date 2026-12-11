# resizable-render-targets

Delta spec for resizable render targets. Change: the requirements about the default graph's sizes are stated on the default pipeline asset, now that the C++ builder is gone.

## MODIFIED Requirements

### Requirement: Presentable frame follows the swapchain size

The default frame pipeline SHALL request its Final Color, HDR Color, and Depth textures as resizable render targets (scale 1.0), so they follow the current swapchain size and the present blit is always 1:1 with the swapchain. The window's default size SHALL still be controlled by the caller-provided initialization parameters.

#### Scenario: Window enlarged beyond the initial size

- **WHEN** the runtime window is resized larger than its initial size and the swapchain is recreated
- **THEN** the presented image covers the entire window with correct scaling and SHALL NOT show clamped edge-color smearing

#### Scenario: Window shrunk below the initial size

- **WHEN** the runtime window is resized smaller than its initial size and the swapchain is recreated
- **THEN** the presented image covers the entire window with correct scaling and SHALL NOT be cropped or compressed

#### Scenario: Window restored from minimize

- **WHEN** a minimized window is restored to a non-zero size
- **THEN** the render target textures are recreated at the restored size and rendering continues at the restored size

### Requirement: Default graph derives render-time sizes at record time

The default frame pipeline SHALL NOT take build-time texture dimensions. Its textures SHALL be requested through the facade as resizable (`resizable = true`), and its render-time dimensions (raster viewport and scissor, render area, compute dispatch) SHALL be derived at record time from the currently-resolved textures or the present provider extent, so they remain correct across resizes without rebuilding the graph.

#### Scenario: Resize requires no graph rebuild

- **WHEN** the swapchain size changes while the default graph stays installed
- **THEN** every recorded pass uses dimensions matching the new texture sizes with no graph rebuild and no stale build-time size

#### Scenario: The script declares no absolute size

- **WHEN** the default pipeline script is inspected
- **THEN** every texture it requests is resizable and its passes derive viewport, render area and dispatch counts from `cmd:TextureExtent` or the active camera, never from a literal size
