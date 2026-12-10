#ifndef EDITOR_ENGINE_IMPL_INSPECTOR_SCRIPTCOMPONENTINSPECTOR_INCLUDED
#define EDITOR_ENGINE_IMPL_INSPECTOR_SCRIPTCOMPONENTINSPECTOR_INCLUDED

#include <Editor/Inspector/ComponentInspectorBase.h>

namespace Editor {
    /**
     * @brief Inspector for `Engine::ScriptComponent`.
     *
     * Renders the properties the bound script class declares, by kind, on top of the
     * component's stored values. An edit goes into the property bag and, while an
     * instance is live, is pushed to it immediately, so a tuned value applies on the
     * next update without a reload. Nothing is saved here: persistence is the normal
     * scene-save flow.
     */
    class ScriptComponentInspector : public ComponentInspectorBase {
    public:
        void Inspect(Engine::Component &component) override;
    };
} // namespace Editor

#endif // EDITOR_ENGINE_IMPL_INSPECTOR_SCRIPTCOMPONENTINSPECTOR_INCLUDED
