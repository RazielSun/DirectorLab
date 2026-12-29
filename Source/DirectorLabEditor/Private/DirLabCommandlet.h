// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

#pragma once

#include "CoreMinimal.h"
#include "Commandlets/Commandlet.h"
#include "DirLabCommandlet.generated.h"

class UDirLabScriptAsset;

UCLASS()
class UDirLabCommandlet : public UCommandlet
{
	GENERATED_BODY()
public:
	UDirLabCommandlet();
	virtual int32 Main(const FString& Params) override;
};

namespace FDirLabCommandlet
{
	/** Transactional import of a folder: everything is validated before any asset is touched. Shared with the editor's source watcher. */
	int32 RunImport(const FString& Path, const FString& Destination);
	/** The assets of Assets imported from a source under SourceRoot that no longer exists: a folder import deletes them, so
	 *  a removed or renamed `.dlg.ng` stops playing instead of staying installed from ContentRoot. */
	DIRECTORLABEDITOR_API TArray<UDirLabScriptAsset*> FindOrphans(TConstArrayView<UDirLabScriptAsset*> Assets, const FString& SourceRoot);
}
