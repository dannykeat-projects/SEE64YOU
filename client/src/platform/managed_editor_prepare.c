#include "platform/managed_editor_state.h"

uint8_t s64_managed_editor_state_cancel(S64ModuleRuntime* runtime)
{
    if (!runtime) return 0;
    if (!(runtime->reu_control.state_flags & S64_REU_RUNTIME_STATE_APPLICATION_VALID)) return 1;
    return s64_system_state_set_mode(&runtime->system_state,
            S64_SYSTEM_MODE_IO_SAFE) == S64_SYSTEM_OK
        && s64_managed_editor_state_revoke(runtime)
        && s64_system_state_set_mode(&runtime->system_state,
            S64_SYSTEM_MODE_INTERACTIVE) == S64_SYSTEM_OK;
}
