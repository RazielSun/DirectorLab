// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

#pragma once

#include "CoreMinimal.h"

/** Pure data stack. Hosts apply Effective() to their own world state. */
template<typename TValue>
class TDirLabStagingLayers
{
public:
	void SetBase(const TValue& Value) { Base = Value; bHasBase = true; }
	void Push(uint32 HandleId, const TValue& Value) { Layers.Add({HandleId, Value}); }
	bool Release(uint32 HandleId)
	{
		const int32 Index = Layers.IndexOfByPredicate([HandleId](const FLayer& Layer) { return Layer.HandleId == HandleId; });
		if (Index == INDEX_NONE) return false;
		Layers.RemoveAt(Index);
		return true;
	}
	const TValue& Effective() const { return Layers.IsEmpty() ? Base : Layers.Last().Value; }
	bool IsEmpty() const { return Layers.IsEmpty(); }
private:
	struct FLayer { uint32 HandleId; TValue Value; };
	TValue Base{};
	bool bHasBase = false;
	TArray<FLayer> Layers;
};
