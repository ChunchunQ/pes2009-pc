// Pro Evolution Soccer 2009 (Xbox 360, title 4B4E07F0) for PC, recompiled with ReXGlue. Public (offline) build.
#include "generated/default/pes2009_init.h"

#include "pes2009_app.h"

REXCVAR_DEFINE_STRING(gpu_backend, "", "GPU", "ReGPU backend (d3d12 only; set by ApplyStartSettings)");

REX_DEFINE_APP(pes2009, Pes2009App::Create)
