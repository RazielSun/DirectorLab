// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

#pragma once

#include "CoreMinimal.h"

#if !UE_BUILD_SHIPPING
#include "Widgets/SCompoundWidget.h"

class SDirLabDebugHud final : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SDirLabDebugHud) {}
	SLATE_END_ARGS()
	void Construct(const FArguments& Arguments);
};
#endif
