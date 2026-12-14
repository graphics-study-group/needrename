#include "Script/script_export.h"
#include <AnnoRefl/Type.h>

#include "meta_script/reflection_init.inc"

extern "C"
{
    SCRIPT_API void RegisterScriptTypes() {
        RegisterAllTypes();
    }
}
