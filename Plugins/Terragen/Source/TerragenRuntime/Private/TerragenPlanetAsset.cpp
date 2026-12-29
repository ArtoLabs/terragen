#include "TerragenPlanetAsset.h"

namespace
{
	constexpr int32 FormatVersion = 1;
}

void UTerragenPlanetAsset::Serialize(FArchive& Ar)
{
	Super::Serialize(Ar);
	if (IsTemplate() || !(Ar.IsLoading() || Ar.IsSaving()) || Ar.IsObjectReferenceCollector())
	{
		return;
	}
	int32 Version = Data ? FormatVersion : 0;
	Ar << Version;
	if (Version == 0)
	{
		return;
	}
	if (Ar.IsLoading())
	{
		if (Version != FormatVersion)
		{
			UE_LOG(LogTerragen, Error, TEXT("%s was made by a different version of Terragen. Generate it again."), *GetPathName());
			Ar.SetError();
			return;
		}
		TSharedPtr<FTerragenPlanetData, ESPMode::ThreadSafe> Loaded = MakeShared<FTerragenPlanetData, ESPMode::ThreadSafe>();
		Loaded->Serialize(Ar);
		Data = Loaded;
	}
	else
	{
		const_cast<FTerragenPlanetData&>(*Data).Serialize(Ar);
	}
}

void UTerragenPlanetAsset::GetResourceSizeEx(FResourceSizeEx& Size)
{
	Super::GetResourceSizeEx(Size);
	if (Data)
	{
		Size.AddDedicatedSystemMemoryBytes(Data->GetAllocatedSize());
	}
}
