// Copyright 2026 Vladimir Alyamkin. All Rights Reserved.

#pragma once

// Import the NDK declarations before hiding the vendored definitions. A
// visibility pragma also applies to any new extern declaration in an include.
#ifdef __cplusplus
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#else
// cutils.h already includes the NDK headers used by all four C units, apart
// from the character helpers and the C11 atomics header.
#include "cutils.h"
#include <ctype.h>
#if !__STDC_NO_ATOMICS__
#include <stdatomic.h>
#endif
#endif
