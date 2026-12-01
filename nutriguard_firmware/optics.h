#pragma once
#include "assay.h"
bool opticsBegin();
unsigned opticsPID();
bool captureDots(const assay::Profile &profile, bool uv, assay::RGB out[], bool (*safe)());
