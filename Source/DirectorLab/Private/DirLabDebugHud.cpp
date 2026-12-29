// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

#include "DirLabDebugHud.h"

#if !UE_BUILD_SHIPPING
#include "Widgets/Text/STextBlock.h"

void SDirLabDebugHud::Construct(const FArguments& Arguments)
{
	ChildSlot[SNew(STextBlock).Text(FText::FromString(TEXT("DirectorLab")))];
}
#endif
