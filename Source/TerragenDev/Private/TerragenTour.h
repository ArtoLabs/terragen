#pragma once

#include "Subsystems/WorldSubsystem.h"
#include "TerragenTour.generated.h"

class ATerragenPlanet;

/**
 * Started by -TerragenTour=<folder>. Visits telling places on the planet, saves a picture of each, measures how fast they
 * draw, writes the numbers to the log and quits. -TourOnly=River,Coast limits it. Works in packaged games too.
 * -TourRun=60 starts with a minute's run over the land, and logs how soon there was ground to stand on and the longest pauses.
 * -TourFilm=480 looks for flicker: it walks and looks around for 480 frames, then shows every one of those views again until
 * nothing changes any more. Tools/flicker.py compares the two. -FilmTurn=90 walks another way, -FilmHeight=250 looks from higher up.
 * -TourLakes shows every lake, also from above. -TourSun=-10 puts the sun 10 degrees below the horizon.
 * -TourProfile also logs what the graphics card spent its time on, and -TourTry="r.Nanite 0|sg.ShadowQuality 2" compares settings.
 */
UCLASS()
class UTerragenTour : public UTickableWorldSubsystem
{
	GENERATED_BODY()

public:
	virtual bool ShouldCreateSubsystem(UObject* Outer) const override;
	virtual void Tick(float DeltaSeconds) override;
	virtual TStatId GetStatId() const override { RETURN_QUICK_DECLARE_CYCLE_STAT(UTerragenTour, STATGROUP_Tickables); }

private:
	struct FStop
	{
		FString Name;
		FVector Eye;
		FVector Target;
		FVector Up;
	};
	TArray<FStop> Stops;
	int32 Stop = -1;
	int32 Frames = 0;
	double Arrived = 0;
	TArray<float> FrameTimes, GpuTimes;
	TArray<FString> Before;

	/** The run: where it is, relative to the planet, and what each frame cost */
	FVector RunPlace, RunAxis;
	double RunStart = 0, RunTime = 0;
	TArray<float> UpdateTimes;
	bool bGroundReady = false;

	/** The film: small pictures of the views in motion, then of the same views at rest, and the land tiles in each */
	TArray64<uint8> Film;
	TArray<FString> FilmNotes;
	TSet<FObjectKey> FilmTiles;
	FVector FilmPlace, FilmAxis;
	FIntPoint FilmSize = FIntPoint::ZeroValue;
	int32 FilmStep = 0;
	double FilmDue = 0;

	void Plan(const ATerragenPlanet& Planet);
	void GoTo(const ATerragenPlanet& Planet, const FStop& Next);
	bool TryNext();
	bool Run(ATerragenPlanet& Planet, float DeltaSeconds);
	bool RunFilm(ATerragenPlanet& Planet);
};
