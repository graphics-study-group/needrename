# headless-present-pipeline

Delta spec for the headless present pipeline. Change: the default frame graph is built by a script asset, so the requirement that enumerated extent consumers is restated without the C++ builder it named.

## REMOVED Requirements

### Requirement: Extent and color format consumers use IPresentProvider

**Reason**: One of its scenarios was "ComplexRenderGraphBuilder accepts explicit extent", and that class no longer exists. Since a modified requirement must keep all of its scenarios, the requirement is restated under a name that does not enumerate the deleted class.

**Migration**: The obligation is unchanged for every remaining consumer; the default pipeline's version of it is stated in the requirement below, and the graph the script builds is still handed the extent by `RenderSystem` at record time.

## ADDED Requirements

### Requirement: Extent and color format consumption goes through IPresentProvider

All engine code that previously called `RenderSystem::GetSwapchain().GetExtent()` or `GetSwapchain().GetColorFormat()` SHALL obtain these values from `IPresentProvider` instead.

#### Scenario: CommandBuffer::DrawRenderers reads extent from provider

- **WHEN** the two-parameter `DrawRenderers` overload is called
- **THEN** it calls `m_system.GetPresentProvider().GetExtent()` instead of `m_system.GetSwapchain().GetExtent()`

#### Scenario: The default pipeline takes its size from the present provider at record time

- **WHEN** the default pipeline's lit pass records
- **THEN** its viewport and scissor come from `RenderSystem::GetPresentProvider().GetExtent()`, read during recording rather than baked into the graph
- **AND** its resizable color, HDR and depth targets resolve to the extent the render system keeps in step with the swapchain

#### Scenario: GUISystem reads color format from provider

- **WHEN** `GUISystem` needs the color attachment format
- **THEN** it calls `render_system.GetPresentProvider().GetColorFormat()` instead of `render_system.GetSwapchain().GetColorFormat()`
