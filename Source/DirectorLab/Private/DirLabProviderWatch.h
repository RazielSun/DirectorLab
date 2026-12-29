// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

#pragma once

#include "CoreMinimal.h"

/** Changes whenever an IDirLabFunctionProvider is registered or unregistered (cached environment hashes expire). */
uint32 DirLabProviderGeneration();
