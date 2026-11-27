// Copyright 2026 Vladimir Alyamkin. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

namespace VaCuusTextInput
{
/** Convert an engine UTF-16 index into the character offset used by RmlUi. */
VACUUS_API int32 Utf16IndexToCharacterOffset(const FString& Text, int32 Utf16Index);
}
