// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

#include "DirLabFunctionProvider.h"
#include "DirLabProviderWatch.h"
#include "Features/IModularFeatures.h"
#include "Modules/ModuleManager.h"
#include <atomic>

namespace DirLabProviderWatchPrivate
{
	std::atomic<uint32> Generation{1};
}

uint32 DirLabProviderGeneration()
{
	return DirLabProviderWatchPrivate::Generation.load();
}

class FDirectorLabModule : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
		IModularFeatures& Features = IModularFeatures::Get();
		RegisteredHandle = Features.OnModularFeatureRegistered().AddRaw(this, &FDirectorLabModule::OnFeatureChanged);
		UnregisteredHandle = Features.OnModularFeatureUnregistered().AddRaw(this, &FDirectorLabModule::OnFeatureChanged);
	}

	virtual void ShutdownModule() override
	{
		IModularFeatures& Features = IModularFeatures::Get();
		Features.OnModularFeatureRegistered().Remove(RegisteredHandle);
		Features.OnModularFeatureUnregistered().Remove(UnregisteredHandle);
	}

private:
	void OnFeatureChanged(const FName& Type, IModularFeature*)
	{
		if (Type == IDirLabFunctionProvider::GetModularFeatureName()) ++DirLabProviderWatchPrivate::Generation;
	}
	FDelegateHandle RegisteredHandle;
	FDelegateHandle UnregisteredHandle;
};

IMPLEMENT_MODULE(FDirectorLabModule, DirectorLab)
