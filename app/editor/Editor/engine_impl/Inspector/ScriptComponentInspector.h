#ifndef EDITOR_ENGINE_IMPL_INSPECTOR_SCRIPTCOMPONENTINSPECTOR_INCLUDED
#define EDITOR_ENGINE_IMPL_INSPECTOR_SCRIPTCOMPONENTINSPECTOR_INCLUDED

#include <Editor/Inspector/ComponentInspectorBase.h>

namespace Editor {
    /** @brief Edits scene overrides for script properties. */
    class ScriptComponentInspector : public ComponentInspectorBase {
    public:
        /**
         * @brief Apply edits to the component and its live script instance.
         *
         * @param component Script component being inspected.
         */
        void Inspect(Engine::Component &component) override;
    };
} // namespace Editor

#endif // EDITOR_ENGINE_IMPL_INSPECTOR_SCRIPTCOMPONENTINSPECTOR_INCLUDED
