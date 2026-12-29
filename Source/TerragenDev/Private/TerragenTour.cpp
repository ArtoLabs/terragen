#include "TerragenTour.h"

#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"
#include "Components/DirectionalLightComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "ContentStreaming.h"
#include "DynamicRHI.h"
#include "Engine/DirectionalLight.h"
#include "Engine/Engine.h"
#include "EngineUtils.h"
#include "GameFramework/PlayerController.h"
#include "HAL/IConsoleManager.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/App.h"
#include "Misc/FileHelper.h"
#include "TerragenBiome.h"
#include "TerragenPlanet.h"
#include "TerragenPlanetAsset.h"
#include "TerragenTypes.h"
#include "UObject/UObjectIterator.h"
#include "UnrealClient.h"
#if WITH_EDITOR
#include "AssetCompilingManager.h"
#endif

bool UTerragenTour::ShouldCreateSubsystem(UObject* Outer) const
{
	const UWorld* World = Cast<UWorld>(Outer);
	return World && World->WorldType == EWorldType::Game && FString(FCommandLine::Get()).Contains(TEXT("-TerragenTour="));
}

void UTerragenTour::Plan(const ATerragenPlanet& Planet)
{
	const FTerragenPlanetData& Data = *Planet.GetData();
	const FTerragenGrid& Grid = Data.Grid;
	const FTransform& T = Planet.GetActorTransform();
	const auto Ground = [&](const FVector& Dir, double Above)
	{
		const FTerragenHit Hit = Data.Sample(Dir.GetSafeNormal());
		return Dir.GetSafeNormal() * (Grid.Radius + (Hit.bWater ? Hit.WaterAltitude : Hit.Altitude) + Above);
	};
	const auto Add = [&](const TCHAR* Name, const FVector& Eye, const FVector& Target)
	{
		Stops.Add({Name, T.TransformPosition(Eye), T.TransformPosition(Target), T.TransformVector(Eye.GetSafeNormal())});
	};
	const auto Away = [&](const FVector& Dir, const FVector& Heading, double Metres) { return (Dir * Grid.Radius + Heading.GetSafeNormal() * Metres * 100).GetSafeNormal(); };

	// Best of many random places, by some measure
	const auto Find = [&](TFunctionRef<float(int32 Cell, const FVector& Dir, const FTerragenHit& Hit)> Score)
	{
		FVector Best = FVector::UpVector;
		float Top = -MAX_flt;
		for (uint32 K = 0; K < 30000; ++K)
		{
			const int32 Cell = int32(TerragenHash::Of(K, 7) % uint32(Grid.NumCells()));
			int32 F, X, Y;
			Grid.SplitCell(Cell, F, X, Y);
			const FVector Dir = Grid.CellDir(F, X, Y);
			const FTerragenHit Hit = Data.Sample(Dir);
			const float S = Score(Cell, Dir, Hit);
			if (S > Top)
			{
				Top = S;
				Best = Dir;
			}
		}
		return Best;
	};
	const auto SideOf = [](const FVector& Dir) { return (Dir ^ FVector(0.3, 0.5, 0.81)).GetSafeNormal(); };

	if (Data.Rivers.Num() > 0)
	{
		const FTerragenRiver* Longest = &Data.Rivers[0];
		for (const FTerragenRiver& R : Data.Rivers)
		{
			Longest = R.Points.Num() > Longest->Points.Num() ? &R : Longest;
		}
		const TArray<FTerragenRiverPoint>& P = Longest->Points;
		const FVector At(P[P.Num() / 2].Position), Ahead(P[FMath::Min(P.Num() / 2 + 25, P.Num() - 1)].Position - P[P.Num() / 2].Position);
		const FVector Bank = Away(At.GetSafeNormal(), At.GetSafeNormal() ^ Ahead, P[P.Num() / 2].Width / 200 + 2.5);
		Add(TEXT("River"), Ground(Bank, 190), Ground(Away(At.GetSafeNormal(), Ahead, 14), 0));
	}
	// The largest lake, or with -TourLakes all of them from above too
	TArray<const FTerragenLake*> Lakes;
	for (const FTerragenLake& L : Data.Lakes)
	{
		Lakes.Add(&L);
	}
	Lakes.Sort([](const FTerragenLake& A, const FTerragenLake& B) { return A.Area > B.Area; });
	const bool bAllLakes = FParse::Param(FCommandLine::Get(), TEXT("TourLakes"));
	for (int32 L = 0; L < Lakes.Num() && (L == 0 || bAllLakes); ++L)
	{
		const FVector Middle(Lakes[L]->Direction);
		FVector Shore = Middle;
		for (double D = 0; D < 80 && Data.Sample(Shore).bWater; D += 0.5)
		{
			Shore = Away(Middle, SideOf(Middle), D);
		}
		const double Out = FVector::Dist(Shore, Middle) * Grid.Radius / 100;
		Add(L == 0 ? TEXT("Lake") : *FString::Printf(TEXT("Lake%d"), L + 1), Ground(Away(Middle, SideOf(Middle), Out + 5), 230), Ground(Middle, 0));
		if (bAllLakes)
		{
			Add(*FString::Printf(TEXT("Lake%dAbove"), L + 1), Ground(Away(Middle, SideOf(Middle), Out + 22), 2600), Ground(Middle, 0));
		}
	}
	for (int32 B = 0; B < Planet.Planet->Biomes.Num(); ++B)
	{
		const FVector Dir = Find([&](int32 Cell, const FVector& D, const FTerragenHit& Hit)
		{
			// Somewhere well inside the biome
			float Same = 0;
			for (int32 K = 0; K < 8; ++K)
			{
				const FVector Near = Away(D, SideOf(D).RotateAngleAxis(K * 45, D), K % 2 ? 12 : 28);
				Same += Data.CellBiome[Grid.CellAtDir(Near)] == B;
			}
			return Data.CellBiome[Cell] == B && !Hit.bNearWater ? Same - (1 - float(Hit.Normal | D)) * 8 : -1000.f;
		});
		Add(*FString::Printf(TEXT("Biome%d_%s"), B, *Planet.Planet->Biomes[B]->GetName()), Ground(Dir, 170), Ground(Away(Dir, SideOf(Dir), 15), 130));
	}
	const FVector Cliff = Find([&](int32 Cell, const FVector& D, const FTerragenHit& Hit)
	{
		const FVector Down = (Hit.Normal - D * (Hit.Normal | D)).GetSafeNormal();
		const float Drop = Data.Sample(Away(D, -Down, 6)).Altitude - Data.Sample(Away(D, Down, 6)).Altitude;
		return Hit.bWater ? -1000.f : Drop;
	});
	const FVector CliffDown = Data.Sample(Cliff).Normal;
	Add(TEXT("Cliff"), Ground(Away(Cliff, CliffDown - Cliff * (CliffDown | Cliff), 20), 200), Ground(Cliff, 100));
	const FVector Coast = Find([&](int32 Cell, const FVector& D, const FTerragenHit& Hit)
	{
		return Hit.bNearWater && !Hit.bWater && Hit.WaterAltitude == 0 ? 10 - FMath::Abs(Hit.Altitude - 30) * 0.05f : -1000.f;
	});
	FVector ToSea = SideOf(Coast);
	for (int32 K = 0; K < 16; ++K)
	{
		const FVector H = SideOf(Coast).RotateAngleAxis(K * 22.5, Coast);
		ToSea = Data.Sample(Away(Coast, H, 9)).Altitude < Data.Sample(Away(Coast, ToSea, 9)).Altitude ? H : ToSea;
	}
	Add(TEXT("Coast"), Ground(Away(Coast, -ToSea, 5), 260), Ground(Away(Coast, ToSea.RotateAngleAxis(55, Coast), 25), 0));
	const FVector Peak = Find([&](int32 Cell, const FVector& D, const FTerragenHit& Hit) { return Hit.Altitude; });
	Add(TEXT("Peak"), Ground(Peak, 500), Ground(Away(Peak, SideOf(Peak), 60), 0));
	Add(TEXT("Hover"), Ground(Peak, 6000), Ground(Away(Peak, SideOf(Peak), 110), 0));
	Add(TEXT("Orbit"), FVector(0.6, -0.5, 0.45).GetSafeNormal() * Grid.Radius * 3.1, FVector::ZeroVector);

	FString Only;
	if (FParse::Value(FCommandLine::Get(), TEXT("-TourOnly="), Only, false))
	{
		TArray<FString> Names;
		Only.ParseIntoArray(Names, TEXT(","));
		Stops.RemoveAll([&Names](const FStop& S) { return !Names.ContainsByPredicate([&S](const FString& N) { return S.Name.Contains(N); }); });
	}
}

void UTerragenTour::GoTo(const ATerragenPlanet& Planet, const FStop& Next)
{
	UWorld* World = GetWorld();
	APlayerController* Player = World->GetFirstPlayerController();
	ACameraActor* Camera = Cast<ACameraActor>(UGameplayStatics::GetActorOfClass(World, ACameraActor::StaticClass()));
	Camera = Camera ? Camera : World->SpawnActor<ACameraActor>();
	Camera->GetCameraComponent()->SetFieldOfView(80);
	Camera->GetCameraComponent()->bConstrainAspectRatio = false;
	Camera->SetActorLocationAndRotation(Next.Eye, FRotationMatrix::MakeFromXZ(Next.Target - Next.Eye, Next.Up).Rotator());
	Player->SetViewTarget(Camera);

	// Mid-morning light at every stop
	const FVector Ahead = FVector::VectorPlaneProject(Next.Target - Next.Eye, Next.Up).GetSafeNormal();
	float SunHeight = 41;
	FParse::Value(FCommandLine::Get(), TEXT("-TourSun="), SunHeight);
	const FVector ToSun = ((Next.Up ^ Ahead) * 0.87 - Ahead * 0.49).GetSafeNormal() * FMath::Cos(FMath::DegreesToRadians(SunHeight)) + Next.Up * FMath::Sin(FMath::DegreesToRadians(SunHeight));
	for (TActorIterator<ADirectionalLight> It(World); It; ++It)
	{
		It->SetActorRotation((-ToSun).Rotation());
	}
	Frames = 0;
	FrameTimes.Reset();
	GpuTimes.Reset();
	Arrived = FPlatformTime::Seconds();
}

bool UTerragenTour::Run(ATerragenPlanet& Planet, float DeltaSeconds)
{
	float Seconds = 0;
	FParse::Value(FCommandLine::Get(), TEXT("-TourRun="), Seconds);
	if (Seconds <= 0 || RunTime > Seconds)
	{
		return false;
	}
	UWorld* World = GetWorld();
	const FTerragenPlanetData& Data = *Planet.GetData();
	const FTransform& T = Planet.GetActorTransform();
	APlayerController* Player = World->GetFirstPlayerController();
	const auto Look = [&]
	{
		const FTerragenHit Hit = Data.Sample(RunPlace);
		const FVector Eye = RunPlace * (Data.Grid.Radius + (Hit.bWater ? Hit.WaterAltitude : Hit.Altitude) + 170);
		Player->GetViewTarget()->SetActorLocationAndRotation(T.TransformPosition(Eye), FRotationMatrix::MakeFromXZ(T.TransformVector(RunAxis ^ RunPlace), T.TransformVector(RunPlace)).Rotator());
	};
	if (RunStart == 0)
	{
		// From wherever the player started
		RunStart = FPlatformTime::Seconds();
		RunPlace = T.InverseTransformPosition(Player->GetPawnOrSpectator() ? Player->GetPawnOrSpectator()->GetActorLocation() : FVector::ZeroVector).GetSafeNormal();
		RunAxis = (RunPlace ^ FVector(0.3, 0.8, 0.52)).GetSafeNormal();
		ACameraActor* Camera = World->SpawnActor<ACameraActor>();
		Camera->GetCameraComponent()->SetFieldOfView(80);
		Camera->GetCameraComponent()->bConstrainAspectRatio = false;
		Player->SetViewTarget(Camera);
		Planet.AddStreamingSource(Camera, 4000);
		Look();
		return true;
	}
	if (!bGroundReady)
	{
		bGroundReady = Planet.IsReady(Player->GetViewTarget()->GetActorLocation(), 1000);
		if (bGroundReady)
		{
			UE_LOG(LogTerragen, Display, TEXT("RUN ground to stand on %.2f s after the level started, %.1f s after the program did"), World->GetRealTimeSeconds(), FPlatformTime::Seconds() - GStartTime);
		}
		return true;
	}
	// Give everything in view time to appear, and shaders time to load
	if (FPlatformTime::Seconds() - RunStart < 12)
	{
		return true;
	}
	RunTime += DeltaSeconds;
	FrameTimes.Add(DeltaSeconds * 1000);
	UpdateTimes.Add(Planet.GetUpdateTime());
	RunPlace = RunPlace.RotateAngleAxisRad(600 * DeltaSeconds / Data.Grid.Radius, RunAxis).GetSafeNormal();
	Look();
	if (RunTime > Seconds)
	{
		const auto Text = [](TArray<float>& Times)
		{
			Times.Sort();
			return FString::Printf(TEXT("usually %.2f ms, slowest 1%% over %.2f, longest %.2f"), Times[Times.Num() / 2], Times[Times.Num() * 99 / 100], Times.Last());
		};
		UE_LOG(LogTerragen, Display, TEXT("RUN %.0f m at 6 m/s, %d frames. Frame: %s. Terragen on the game thread: %s"), Seconds * 6, FrameTimes.Num(), *Text(FrameTimes), *Text(UpdateTimes));
		Planet.RemoveStreamingSource(Player->GetViewTarget());
	}
	return true;
}

bool UTerragenTour::RunFilm(ATerragenPlanet& Planet)
{
	int32 Length = 0;
	if (!FParse::Value(FCommandLine::Get(), TEXT("-TourFilm="), Length))
	{
		return false;
	}
	// Frames each view gets to come to rest
	constexpr int32 Rest = 8;
	UWorld* World = GetWorld();
	const FTerragenPlanetData& Data = *Planet.GetData();
	const FTransform& T = Planet.GetActorTransform();
	APlayerController* Player = World->GetFirstPlayerController();
	if (RunStart == 0)
	{
		RunStart = FPlatformTime::Seconds();
		float Turn = 0;
		FParse::Value(FCommandLine::Get(), TEXT("-FilmTurn="), Turn);
		FilmPlace = T.InverseTransformPosition(Player->GetPawnOrSpectator() ? Player->GetPawnOrSpectator()->GetActorLocation() : FVector::ZeroVector).GetSafeNormal();
		FilmAxis = (FilmPlace ^ FVector(0.3, 0.8, 0.52)).GetSafeNormal().RotateAngleAxis(Turn, FilmPlace);
		ACameraActor* Camera = World->SpawnActor<ACameraActor>();
		Camera->GetCameraComponent()->SetFieldOfView(80);
		Camera->GetCameraComponent()->bConstrainAspectRatio = false;
		Player->SetViewTarget(Camera);
		World->GetGameViewport()->OnScreenshotCaptured().AddWeakLambda(this, [this](int32 Width, int32 Height, const TArray<FColor>& Pixels)
		{
			// Half size is plenty
			FilmSize = FIntPoint(Width / 2, Height / 2);
			for (int32 Y = 0; Y < FilmSize.Y; ++Y)
			{
				for (int32 X = 0; X < FilmSize.X; ++X)
				{
					const FColor* P = &Pixels[Y * 2 * Width + X * 2];
					Film.Add(uint8((P[0].R + P[1].R + P[Width].R + P[Width + 1].R) / 4));
					Film.Add(uint8((P[0].G + P[1].G + P[Width].G + P[Width + 1].G) / 4));
					Film.Add(uint8((P[0].B + P[1].B + P[Width].B + P[Width + 1].B) / 4));
				}
			}
		});
	}
	// A fixed time step draws as fast as it can, which NVIDIA's Linux driver does not always survive
	const double Early = FilmDue - FPlatformTime::Seconds();
	if (Early > 0)
	{
		FPlatformProcess::Sleep(float(Early));
	}
	FilmDue = FPlatformTime::Seconds() + 1.0 / 100;
	const bool bSettled = FPlatformTime::Seconds() - RunStart > 14;
	const int32 Step = bSettled ? FilmStep++ : 0;
	if (Step >= Length * (1 + Rest))
	{
		FString Folder;
		FParse::Value(FCommandLine::Get(), TEXT("-TerragenTour="), Folder);
		FFileHelper::SaveArrayToFile(Film, *(Folder / TEXT("film.rgb")));
		FFileHelper::SaveStringArrayToFile(FilmNotes, *(Folder / TEXT("film.txt")));
		UE_LOG(LogTerragen, Display, TEXT("FILM %d frames of %d x %d"), Length, FilmSize.X, FilmSize.Y);
		FPlatformMisc::RequestExit(false);
		return true;
	}
	const bool bMoving = Step < Length;
	const int32 Frame = bMoving ? Step : (Step - Length) / Rest;

	// Walking at 4.5 m/s and looking left, right, up and down, as somebody does who looks around
	float Height = 165;
	FParse::Value(FCommandLine::Get(), TEXT("-FilmHeight="), Height);
	const double Time = Frame / 60.0;
	// The same wind in both
	World->TimeSeconds = 100 + Time;
	const FVector Up = FilmPlace.RotateAngleAxisRad(450 * Time / Data.Grid.Radius, FilmAxis).GetSafeNormal();
	const FTerragenHit Hit = Data.Sample(Up);
	const FVector Eye = Up * (Data.Grid.Radius + (Hit.bWater ? Hit.WaterAltitude : Hit.Altitude) + Height);
	const FVector Ahead = (FilmAxis ^ Up).RotateAngleAxis(100 * FMath::Sin(Time * 2.1), Up);
	const FVector Look = Ahead + Up * (0.2 * FMath::Sin(Time * 1.3) - 0.12);
	Player->GetViewTarget()->SetActorLocationAndRotation(T.TransformPosition(Eye), FRotationMatrix::MakeFromXZ(T.TransformVector(Look), T.TransformVector(Up)).Rotator());
	if (!bSettled)
	{
		return true;
	}

	if (bMoving || (Step - Length) % Rest == Rest - 1)
	{
		FScreenshotRequest::RequestScreenshot(false);
		TSet<FObjectKey> Tiles;
		Planet.ForEachComponent<UPrimitiveComponent>(false, [&Tiles](const UPrimitiveComponent* C)
		{
			if (C->IsVisible() && C->GetClass()->GetName() == TEXT("TerragenTileComponent"))
			{
				Tiles.Add(C);
			}
		});
		FilmNotes.Add(FString::Printf(TEXT("%d %d %d %d"), bMoving, Frame, Tiles.Num(), Tiles.Difference(FilmTiles).Num()));
		FilmTiles = MoveTemp(Tiles);
	}
	return true;
}

bool UTerragenTour::TryNext()
{
	// -TourTry="r.Nanite 0|sg.ShadowQuality 2; sg.EffectsQuality 2" measures each set of settings at every stop, then puts the old values back
	FString Text;
	FParse::Value(FCommandLine::Get(), TEXT("-TourTry="), Text, false);
	TArray<FString> Sets;
	Text.ParseIntoArray(Sets, TEXT("|"));
	const auto Apply = [this](const FString& Set, TArray<FString>* Old)
	{
		TArray<FString> Settings;
		Set.ParseIntoArray(Settings, TEXT(";"));
		for (const FString& Setting : Settings)
		{
			FString Name, Value;
			Setting.TrimStartAndEnd().Split(TEXT(" "), &Name, &Value);
			if (Name == TEXT("Wind"))
			{
				// Not a console setting: how far away plants still sway, in metres
				for (TObjectIterator<UInstancedStaticMeshComponent> It; It; ++It)
				{
					if (It->GetWorld() == GetWorld())
					{
						It->WorldPositionOffsetDisableDistance = FCString::Atoi(*Value) * 100;
						It->MarkRenderStateDirty();
					}
				}
				if (Old)
				{
					Old->Add(TEXT("Wind 40"));
				}
			}
			else if (Name == TEXT("Planet"))
			{
				// Not a console setting either: 0 hides the planet, which shows what the rest of the frame costs
				for (TActorIterator<ATerragenPlanet> It(GetWorld()); It; ++It)
				{
					It->SetActorHiddenInGame(Value == TEXT("0"));
				}
				if (Old)
				{
					Old->Add(TEXT("Planet 1"));
				}
			}
			else if (Name == TEXT("Cascades") || Name == TEXT("ShadowDistance"))
			{
				for (TActorIterator<ADirectionalLight> It(GetWorld()); It; ++It)
				{
					UDirectionalLightComponent* Sun = CastChecked<UDirectionalLightComponent>(It->GetLightComponent());
					const bool bCascades = Name == TEXT("Cascades");
					if (Old)
					{
						Old->Add(Name + TEXT(" ") + LexToString(bCascades ? Sun->DynamicShadowCascades : int32(Sun->DynamicShadowDistanceMovableLight / 100)));
					}
					bCascades ? Sun->SetDynamicShadowCascades(FCString::Atoi(*Value)) : Sun->SetDynamicShadowDistanceMovableLight(FCString::Atoi(*Value) * 100);
				}
			}
			else if (IConsoleVariable* Variable = IConsoleManager::Get().FindConsoleVariable(*Name))
			{
				if (Old)
				{
					Old->Add(Name + TEXT(" ") + Variable->GetString());
				}
				Variable->SetWithCurrentPriority(*Value);
			}
			else
			{
				UE_LOG(LogTerragen, Warning, TEXT("TOUR has no setting called %s"), *Name);
			}
		}
	};
	const int32 Frame = Frames - 127, Set = Frame / 150, Step = Frame % 150;
	if (Step == 0 && Set > 0 && Set <= Sets.Num())
	{
		FrameTimes.Sort();
		GpuTimes.Sort();
		UE_LOG(LogTerragen, Display, TEXT("TRY  %-26s frame %5.1f ms, graphics %5.1f ms | %s"), *Stops[Stop].Name, FrameTimes[FrameTimes.Num() / 2], GpuTimes[GpuTimes.Num() / 2], *Sets[Set - 1]);
		Apply(FString::Join(Before, TEXT(";")), nullptr);
	}
	if (!Sets.IsValidIndex(Set))
	{
		return false;
	}
	if (Step == 0)
	{
		Before.Empty();
		Apply(Sets[Set], &Before);
		FrameTimes.Empty();
		GpuTimes.Empty();
	}
	else if (Step >= 60)
	{
		FrameTimes.Add(FApp::GetDeltaTime() * 1000);
		GpuTimes.Add(FPlatformTime::ToMilliseconds(RHIGetGPUFrameCycles()));
	}
	return true;
}

void UTerragenTour::Tick(float DeltaSeconds)
{
	ATerragenPlanet* Planet = nullptr;
	for (TActorIterator<ATerragenPlanet> It(GetWorld()); It; ++It)
	{
		Planet = *It;
	}
	if (!Planet || !Planet->HasPlanet() || !GetWorld()->GetFirstPlayerController())
	{
		return;
	}
	if (RunFilm(*Planet) || Run(*Planet, DeltaSeconds))
	{
		return;
	}
	if (Stop < 0)
	{
		Plan(*Planet);
		Stop = 0;
		if (Stops.IsValidIndex(0))
		{
			GoTo(*Planet, Stops[0]);
		}
		return;
	}
	if (!Stops.IsValidIndex(Stop))
	{
		FPlatformMisc::RequestExit(false);
		return;
	}

	// Let everything load and shaders settle, then measure, then take the picture
#if WITH_EDITOR
	if (FAssetCompilingManager::Get().GetNumRemainingAssets() > 0)
	{
		Arrived = FPlatformTime::Seconds();
	}
#endif
	const double Waited = FPlatformTime::Seconds() - Arrived;
	float Settle = 6;
	FParse::Value(FCommandLine::Get(), TEXT("-TourSettle="), Settle);
	if (Waited < (Stop == 0 ? Settle * 2 : Settle))
	{
		return;
	}
	++Frames;
	if (Frames == 100 && FParse::Param(FCommandLine::Get(), TEXT("TourProfile")))
	{
		// Writes what the graphics card spent its time on to the log
		GEngine->Exec(GetWorld(), TEXT("ProfileGPU"));
	}
	if (Frames <= 120)
	{
		FrameTimes.Add(DeltaSeconds * 1000);
		GpuTimes.Add(FPlatformTime::ToMilliseconds(RHIGetGPUFrameCycles()));
		return;
	}
	FString Folder;
	FParse::Value(FCommandLine::Get(), TEXT("-TerragenTour="), Folder);
	if (Frames == 121)
	{
		FScreenshotRequest::RequestScreenshot(Folder / Stops[Stop].Name + TEXT(".png"), false, false);
		FrameTimes.Sort();
		GpuTimes.Sort();
		UE_LOG(LogTerragen, Display, TEXT("TOUR %-26s frame %5.1f ms (slowest 5%% %5.1f), graphics %5.1f ms | %s"), *Stops[Stop].Name, FrameTimes[60], FrameTimes[114], GpuTimes[60], *Planet->GetStatusText().Replace(TEXT("\n"), TEXT(", ")));
		FTextureMemoryStats Memory;
		RHIGetTextureMemoryStats(Memory);
		const IRenderAssetStreamingManager& Streaming = IStreamingManager::Get().GetRenderAssetStreamingManager();
		UE_LOG(LogTerragen, Display, TEXT("MEM  %-26s textures: %lld MB streamed (would like %lld, pool %lld), %lld MB fixed"), *Stops[Stop].Name, int64(Memory.StreamingMemorySize >> 20), Streaming.GetRequiredPoolSize() >> 20, Streaming.GetPoolSize() >> 20, int64(Memory.NonStreamingMemorySize >> 20));
		return;
	}
	if (Frames > 126 && !TryNext())
	{
		++Stop;
		if (Stops.IsValidIndex(Stop))
		{
			GoTo(*Planet, Stops[Stop]);
		}
	}
}
