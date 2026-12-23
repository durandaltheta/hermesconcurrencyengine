//SPDX-License-Identifier: MIT
//Author: Blayne Dennis 
#ifndef HCEC_MODULE_H
#define HCEC_MODULE_H

#include "hcec/hcec-core.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ------------------------------------------------------------------ */
/*  Modules                                                           */
/* ------------------------------------------------------------------ */

/* Imports a shared library module at `path` and runs its start(context).
 * Returns a valued awaitable yielding a boxed `int` (the module's start()
 * return code; must be freed with hce_destroy_box).
 * Returns NULL with HCE_ERR_INVALID_ARG if `path` is NULL/empty, or
 * HCE_ERR_SYSTEM if an explicit filesystem path does not exist. */
hce_awt_t hce_module_import(const char* path, void* context);

#ifdef __cplusplus
}
#endif

#endif /* HCEC_MODULE_H */
