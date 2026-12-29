// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

#pragma once

#include "CoreMinimal.h"

class UDirLabSettings;

/**
 * Packages the settings reach only through soft references (a config object is no package, so the cooker
 * never sees them): the director config, the scripts, the UI widget classes and the voice routing assets (RadioSubmix,
 * BarkAttenuation, ChannelConcurrency). Sequences, string tables and voice follow as soft references of the scripts.
 * Returns how many packages were added.
 */
DIRECTORLABEDITOR_API int32 DirLabCollectCookPackages(const UDirLabSettings& Settings, TArray<FName>& InOutPackagesToCook);
