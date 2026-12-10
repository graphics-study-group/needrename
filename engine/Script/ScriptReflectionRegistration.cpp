#include "Script/script_export.h"
#include <AnnoRefl/Type.h>

#include "meta_script/reflection_init.inc"

// The script module's types (the script asset and the script component) are
// registered by the runtime's own bootstrap: the VM must not exist before the whole
// registry does, and the framework cannot link this module to register them for it.
extern "C"
{
    SCRIPT_API void RegisterScriptTypes() {
        RegisterAllTypes();
    }
}
