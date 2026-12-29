// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

#include "Misc/AutomationTest.h"
#if WITH_AUTOMATION_TESTS
#include "CQTest.h"
#include "DirLabStagingLayers.h"

TEST_CLASS_WITH_FLAGS(FDirLabStagingLayersSpec, "DirectorLab.Staging", EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
{
	TEST_METHOD(LayersReleaseOrder)
	{
		TDirLabStagingLayers<int32> Layers;
		Layers.SetBase(1); Layers.Push(10, 2); Layers.Push(11, 3);
		ASSERT_THAT(AreEqual(3, Layers.Effective()));
		ASSERT_THAT(IsTrue(Layers.Release(10))); ASSERT_THAT(AreEqual(3, Layers.Effective()));
		ASSERT_THAT(IsTrue(Layers.Release(11))); ASSERT_THAT(AreEqual(1, Layers.Effective()));
		Layers.Push(10, 2); Layers.Push(11, 3);
		ASSERT_THAT(IsTrue(Layers.Release(11))); ASSERT_THAT(AreEqual(2, Layers.Effective()));
		ASSERT_THAT(IsTrue(Layers.Release(10))); ASSERT_THAT(AreEqual(1, Layers.Effective()));
	}

	TEST_METHOD(DuplicateReleaseHarmless)
	{
		TDirLabStagingLayers<int32> Layers;
		Layers.SetBase(1); Layers.Push(10, 2);
		ASSERT_THAT(IsTrue(Layers.Release(10))); ASSERT_THAT(IsFalse(Layers.Release(10)));
		ASSERT_THAT(AreEqual(1, Layers.Effective()));
	}
};
#endif
