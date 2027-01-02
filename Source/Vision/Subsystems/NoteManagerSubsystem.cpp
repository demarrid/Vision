#include "Subsystems/NoteManagerSubsystem.h"

#include "Actors/FallingNoteActor.h"
#include "Actors/PianoKeyActor.h"
#include "Engine/World.h"
#include "AudioDevice.h"
#include "Misc/App.h"
#include "Misc/ConfigCacheIni.h"
#include "Notation/Engraver.h"
#include "Parsing/SheetMusicParser.h"
#include "Tickable.h"
#include "Algo/BinarySearch.h"
#include "Misc/ScopeExit.h"
#include "Release/VisionRelease.h"
#include "VisionPaths.h"
#include <algorithm>

// A piece starts after a count-in that lets its first notes fall. Anywhere else the
// lead only has to outlast the pipe and one audio buffer.
static constexpr const TCHAR* PlaybackSection = TEXT("/Script/Vision.Playback");
static constexpr double ResumeLead = .07;
// Events go to the instrument this early. A tempo change has to wait as long.
static constexpr double SendEarly = .4;

/** Real time, like the audio device. Offscreen tests run on their fixed step instead. */
static double ClockNow()
{
	return FApp::UseFixedTimeStep() ? FApp::GetCurrentTime() : FPlatformTime::Seconds();
}

// ---------------------------------------------------------------------------
// Lifecycle
// ---------------------------------------------------------------------------

void UNoteManagerSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	VisionPaths::TellScripts();
	if (!FParse::Param(FCommandLine::Get(), TEXT("RenderOffscreen")))
		bExplicitMode = GConfig->GetBool(PlaybackSection, TEXT("UseML"), bUseML, GGameUserSettingsIni);
	Studio.Load();
	PlaybackRate = Studio.Rate;
	Look = Studio.Current;
	ApplyPreferences();
	bSavePending = false;
	Interpreter.Load();
	Sounds.Load();
	Interpreter.Changed = [this](bool bNewScore)
	{
		if (bNewScore && HasPerformance()) InterpretScore(SharedMidi ? *SharedMidi : TArray<FRecordedEvent>(), SourceClock);
		Reinterpret();
	};
#if PLATFORM_DESKTOP
	const FString Exe = VisionPaths::PianoHost();
	void* ReadEnd = nullptr;
	// A test can have the real instrument write what it plays to a file. Nothing is heard then.
	FString Capture;
	if (FParse::Param(FCommandLine::Get(), TEXT("RenderOffscreen")) && FParse::Value(FCommandLine::Get(), TEXT("ProbeCapture="), Capture)) Capture = FString::Printf(TEXT("--capture \"%s\""), *Capture);
	if ((!FParse::Param(FCommandLine::Get(),TEXT("nosound")) || !Capture.IsEmpty()) && FPaths::FileExists(Exe)
	    && FPlatformProcess::CreatePipe(ReadEnd, HostInput, true))
	{
		Host = FPlatformProcess::CreateProc(*Exe, *Capture, false, true, true, nullptr, 0, nullptr, nullptr, ReadEnd);
		FPlatformProcess::ClosePipe(ReadEnd, nullptr);
		UE_LOG(LogTemp, Log, TEXT("[Vision] Felt host started: %d"), Host.IsValid());
	}
#endif

	ApplyVolume();
	ResetLiveClock();

	// Register a global tick via FTSTicker so we don't rely on the actor tick.
	TickHandle = FTSTicker::GetCoreTicker().AddTicker(
		FTickerDelegate::CreateUObject(this, &UNoteManagerSubsystem::TickInternal),
		0.f);
}

static TWeakObjectPtr<UNoteManagerSubsystem> ButtonAudio;

void PlayVisionClick()
{
	if (auto* NM = ButtonAudio.Get()) NM->ButtonClick();
}

void UNoteManagerSubsystem::InterfaceFeedback(int32 Kind,int32 Mode)
{
    if(Kind<1||Kind>6||Mode<=0||IsPlayingBack()||IsRecording())return;
    if(Mode==1&&(!InterfaceHeld.IsEmpty()||bLivePedal||FPlatformTime::Seconds()-LastInterfaceNote<2.))return;
    SendLine(FString::Printf(TEXT("U %d\n"),Kind));
}

void UNoteManagerSubsystem::ApplyVolume()
{
	Studio.MasterVolume = FMath::Clamp(Studio.MasterVolume, 0.f, 1.f);
	if (FParse::Param(FCommandLine::Get(), TEXT("RenderOffscreen"))) return;
	ButtonAudio = this;
	// The OS resets FApp's multiplier on focus changes. Leave it in charge of focus.
	if (UWorld* World = GetWorld())
		if (FAudioDevice* Device = World->GetAudioDeviceRaw())
			Device->SetTransientPrimaryVolume(Studio.MasterVolume);
	SendLine(FString::Printf(TEXT("M %.3f\n"), Studio.MasterVolume));
}

void UNoteManagerSubsystem::SendNote(int32 Note, int32 Velocity)
{
	SendLine(FString::Printf(TEXT("%d %d\n"), Note, Velocity));
}

void UNoteManagerSubsystem::SendLine(const FString& Line)
{
#if !UE_BUILD_SHIPPING
	// Everything the instrument is told, with the time, for Tools/Performance/check_wire.py.
	static const FString Wire = []() { FString Path; return FParse::Param(FCommandLine::Get(), TEXT("RenderOffscreen")) && FParse::Value(FCommandLine::Get(), TEXT("ProbeWire="), Path) ? Path : FString(); }();
	if (!Wire.IsEmpty())
	{
		static TUniquePtr<FArchive> File(IFileManager::Get().CreateFileWriter(*Wire, FILEWRITE_AllowRead));
		TArray<FString> Lines;
		Line.ParseIntoArrayLines(Lines);
		if (File)
		{
			for (const FString& One : Lines) { const FTCHARToUTF8 Text(*FString::Printf(TEXT("%.6f %s\n"), ClockNow(), *One)); File->Serialize(const_cast<char*>(Text.Get()), Text.Length()); }
			File->Flush();
		}
	}
#endif
	if (HostInput && HasInstrument()) FPlatformProcess::WritePipe(HostInput, Line);
}

void UNoteManagerSubsystem::Deinitialize()
{
	if (bIsRecording) StopRecording();
	FVisionRelease::Get().Shutdown();
	if (bSavePending) SaveStudio();
	if (Interpreter.SaveAt > 0) Interpreter.Save();
	if (Sounds.SaveAt > 0) Sounds.Save();
	Interpreter.Changed = nullptr;
	Interpreter.Close();
	if (Preparing.IsValid()) Preparing.Wait();
	FTSTicker::GetCoreTicker().RemoveTicker(TickHandle);
	SendNote(-1, 0);
	if (HostInput) FPlatformProcess::ClosePipe(nullptr, HostInput);
	HostInput = nullptr;
	if (Host.IsValid()) FPlatformProcess::CloseProc(Host);
	Super::Deinitialize();
}

// Adapter so FTSTicker can call our Tick
bool UNoteManagerSubsystem::TickInternal(float DeltaTime)
{
	Tick(DeltaTime);
	return true;
}

void UNoteManagerSubsystem::Tick(float DeltaTime)
{
	const double Now = ClockNow();
	if (bSavePending && Now >= SaveAt) SaveStudio();
	if (Interpreter.SaveAt > 0 && FPlatformTime::Seconds() >= Interpreter.SaveAt) Interpreter.Save();
	if (Sounds.SaveAt > 0 && FPlatformTime::Seconds() >= Sounds.SaveAt) Sounds.Save();
	CheckInterpretation();
	TellSound();
	if (bIsRecording && Studio.bSaveTakes && Now >= CheckpointAt)
	{
		CheckpointAt = Now + 5.;
		if (RecordingBuffer.Num() != CheckpointCount && SaveMidi(true)) CheckpointCount = RecordingBuffer.Num();
	}
	// The picture follows in UpdateRoll. The instrument is fed here even when nothing is drawn.
	if (bIsPlayingBack) SendAhead();
	if (!LoadedScore.IsEmpty() && CurrentMode == EVisionMode::Live)
	{
		AdvanceScore(DeltaTime);
	}
}

// ---------------------------------------------------------------------------
// Setup
// ---------------------------------------------------------------------------

void UNoteManagerSubsystem::RegisterKeyActor(int32 MidiNote, APianoKeyActor* Actor)
{
	KeyActors.Add(MidiNote, Actor);
}

void UNoteManagerSubsystem::SetNoteBarMaterial(UMaterialInterface* InMaterial)
{
	NoteBarMaterial = InMaterial;
}

void UNoteManagerSubsystem::SetFallingNoteClass(TSubclassOf<AFallingNoteActor> InClass)
{
	FallingNoteClass = InClass;
}

void UNoteManagerSubsystem::SetMode(EVisionMode NewMode)
{
	if (NewMode != CurrentMode)
	{
		// The two directions never share the screen.
		ClearRoll();
		if (NewMode != EVisionMode::Playback) ResetLiveClock();
	}
	CurrentMode = NewMode;
}

APianoKeyActor* UNoteManagerSubsystem::GetKeyActor(int32 MidiNote) const
{
	if (const TObjectPtr<APianoKeyActor>* Found = KeyActors.Find(MidiNote))
	{
		return Found->Get();
	}
	return nullptr;
}

// ---------------------------------------------------------------------------
// Note events
// ---------------------------------------------------------------------------

void UNoteManagerSubsystem::HandleNoteOn(int32 MidiNote, int32 Velocity)
{
	if (Velocity == 0)
	{
		// Some devices send note_on with velocity 0 as note_off
		HandleNoteOff(MidiNote);
		return;
	}
	InterfaceHeld.Add(MidiNote); LastInterfaceNote=FPlatformTime::Seconds();
    // Playing along lights the keys. Playing after the end returns to live mode.
	if (CurrentMode == EVisionMode::Playback && bFinished) StopPlayback();

	if (!bAlreadyMonitored && Look.LiveTouch > 0.f) SendNote(MidiNote, FMath::Clamp(FMath::RoundToInt(Velocity * Look.LiveTouch),1,127));
	if (!Studio.bHasPlayed) { Studio.bHasPlayed = true; QueueSave(); }
	KeyDown(MidiNote, Velocity, -1);
	if (IsWaiting())
	{
		const bool Hit = RequiredKeys.Remove(MidiNote) > 0;
		OnScoreNoteMatched.Broadcast(MidiNote,Hit);
		if (Hit && RequiredKeys.IsEmpty())
		{
			PositionFloor = SentUntil = Position;
			PlaybackClock.Reset(ClockNow(),Position,PlaybackRate);
		}
	}
	if (CurrentMode != EVisionMode::Playback)
	{
		EndLiveNote(MidiNote);
		FRollNote& Note = LiveRoll.AddDefaulted_GetRef();
		Note.Start = LiveTime();
		Note.Pitch = MidiNote;
	}

	if (bIsRecording)
	{
		FRecordedEvent Ev;
		Ev.MidiNote         = MidiNote;
		Ev.Velocity         = Velocity;
		Ev.TimestampSeconds = LiveTime();
		Ev.bIsNoteOn        = true;
		RecordingBuffer.Add(Ev);
	}

	// Score matching
	if (!LoadedScore.IsEmpty() && CurrentMode == EVisionMode::Live)
	{
		const bool bCorrect = TryMatchScoreNote(MidiNote);
		OnScoreNoteMatched.Broadcast(MidiNote, bCorrect);
	}
}

void UNoteManagerSubsystem::HandleNoteOff(int32 MidiNote)
{
    InterfaceHeld.Remove(MidiNote); LastInterfaceNote=FPlatformTime::Seconds();
	SendNote(MidiNote, 0);
	KeyUp(MidiNote);
	EndLiveNote(MidiNote);

	if (bIsRecording)
	{
		FRecordedEvent Ev;
		Ev.MidiNote         = MidiNote;
		Ev.Velocity         = 0;
		Ev.TimestampSeconds = LiveTime();
		Ev.bIsNoteOn        = false;
		RecordingBuffer.Add(Ev);
	}
}

void UNoteManagerSubsystem::HandlePedal(int32 Controller, int32 Value)
{
	if (Controller == 64) bLivePedal = Value >= 64;
	if (!bAlreadyMonitored) SendLine(FString::Printf(TEXT("C %d %d\n"), Controller, Value));
	if (!bIsRecording) return;
	FRecordedEvent Ev;
	Ev.Status           = 0xB0;
	Ev.MidiNote         = Controller;
	Ev.Velocity         = Value;
	Ev.bIsNoteOn        = false;
	Ev.TimestampSeconds = LiveTime();
	RecordingBuffer.Add(Ev);
}

void UNoteManagerSubsystem::KeyDown(int32 MidiNote, int32 Velocity, int32 Hand)
{
    LastInterfaceNote=FPlatformTime::Seconds();
	if (APianoKeyActor* Key = GetKeyActor(MidiNote)) Key->OnNoteOn(Velocity, GetHandColor(MidiNote, Hand), !InRenderedScene());
	OnNoteOn.Broadcast(MidiNote, Velocity);
}

void UNoteManagerSubsystem::KeyUp(int32 MidiNote)
{
    LastInterfaceNote=FPlatformTime::Seconds();
	if (APianoKeyActor* Key = GetKeyActor(MidiNote)) Key->OnNoteOff();
	OnNoteOff.Broadcast(MidiNote);
}

void UNoteManagerSubsystem::ReleaseKeys()
{
	TArray<int32> Held;
	PlaybackHolds.GetKeys(Held);
	PlaybackHolds.Reset();
	for (int32 Note : Held) KeyUp(Note);
}

FLinearColor UNoteManagerSubsystem::GetHandColor(int32 MidiNote, int32 Hand) const
{
	return Look.Color(MidiNote, Hand);
}

void UNoteManagerSubsystem::QueueSave()
{
	bSavePending = true;
	SaveAt = ClockNow() + .65;
}

bool UNoteManagerSubsystem::SaveStudio()
{
	Studio.Current = Look;
	Studio.Rate = PlaybackRate;
	bSavePending = !Studio.Save();
	SaveStatus = bSavePending ? TEXT("Save failed. Retrying") : TEXT("All changes saved");
	SaveAt = ClockNow() + 10.;
	return !bSavePending;
}

void UNoteManagerSubsystem::ApplyPreferences()
{
	QueueSave();
	NoteBarSpeed = Look.Speed;
	if (ActivePractice != Look.Practice)
	{
		ActivePractice = Look.Practice;
		RequiredKeys.Reset();
		if (CurrentMode == EVisionMode::Playback) Seek(FMath::Max(0.,Position));
	}
	// Reassign visible bars on the next tick without losing held or recorded notes.
	for (int32 Index : ShownNotes) HideBar(PlaybackRoll[Index]);
	for (FRollNote& Note : LiveRoll) HideBar(Note);
}

// Roll. Every height is a time difference times NoteBarSpeed.
// ---------------------------------------------------------------------------

void UNoteManagerSubsystem::SetRollView(float KeyZ, float TopZ, float LeftX)
{
	RollKeyZ = KeyZ;
	RollTopZ = TopZ;
	RollLeftX = LeftX;
}

FVector UNoteManagerSubsystem::GetRollPoint(float Seconds) const
{
	return FVector(RollLeftX, -60.f, RollKeyZ + Seconds * NoteBarSpeed);
}

double UNoteManagerSubsystem::LiveTime() const
{
	return ClockNow() - LiveStart;
}

void UNoteManagerSubsystem::ResetLiveClock()
{
	for (FRollNote& Note : LiveRoll) HideBar(Note);
	LiveRoll.Reset();
	LiveStart = ClockNow();
	LiveClock.Reset(0, 0, LiveBPM / 60.);
}

void UNoteManagerSubsystem::ShowBar(FRollNote& Note, double Bottom, double Top, double Struck, double Released)
{
	if (InRenderedScene()) { HideBar(Note); return; }
	AFallingNoteActor* Bar = Note.Bar.Get();
	if (!Bar)
	{
		UWorld* World = GetWorld();
		const APianoKeyActor* Key = GetKeyActor(Note.Pitch);
		if (!World || !FallingNoteClass || !Key) return;
		while (!Bar && !SpareBars.IsEmpty()) Bar = SpareBars.Pop().Get();
		if (!Bar) Bar = World->SpawnActor<AFallingNoteActor>(FallingNoteClass, FTransform::Identity);
		if (!Bar) return;
		Bar->Assign(Note.Pitch, RollKeyZ, Key->GetKeyTopCenter().X, Key->GetActorScale3D().X * 100.f * Look.Width / .85f,
			GetHandColor(Note.Pitch, Note.Hand) * Look.Glow, NoteBarMaterial);
		Note.Bar = Bar;
	}
	const double Horizon = (RollTopZ - RollKeyZ) / NoteBarSpeed;
	const float Entrance = FMath::SmoothStep(0.f, .18f, float(FMath::Clamp(1. - Bottom / Horizon, 0., 1.)));
	Bar->Place(RollKeyZ + float(FMath::Max(Bottom, 0.) * NoteBarSpeed), RollKeyZ + float(Top * NoteBarSpeed), float(Struck), float(Released), Look.bSparks, Look.bBounce && Look.bRoll, Look.bRoll, Look.SparkLevel, Look.SparkTail, Entrance);
}

void UNoteManagerSubsystem::HideBar(FRollNote& Note)
{
	if (AFallingNoteActor* Bar = Note.Bar.Get())
	{
		Bar->Retire();
		SpareBars.Add(Bar);
	}
	Note.Bar.Reset();
}

void UNoteManagerSubsystem::ClearRoll()
{
	for (int32 Index : ShownNotes) if (PlaybackRoll.IsValidIndex(Index)) HideBar(PlaybackRoll[Index]);
	ShownNotes.Reset();
	for (FRollNote& Note : LiveRoll) HideBar(Note);
	LiveRoll.Reset();
}

void UNoteManagerSubsystem::EndLiveNote(int32 MidiNote)
{
	for (int32 i = LiveRoll.Num() - 1; i >= 0; --i)
		if (LiveRoll[i].Pitch == MidiNote && LiveRoll[i].End < 0) { LiveRoll[i].End = LiveTime(); return; }
}

void UNoteManagerSubsystem::UpdateRoll()
{
	if (CurrentMode == EVisionMode::Playback)
	{
		if (bIsPlayingBack) AdvancePlayback(FMath::Max(PositionFloor, bFollowing ? FollowedPosition : PlaybackClock.At(ClockNow())));
		ShowPlaybackBars();
	}
	else ShowLiveBars();
}

double UNoteManagerSubsystem::RollPosition() const
{
	// Only the piano keeps moving after the transport stops at the last beat.
	return bFinished && !bScrubbing ? Position + FMath::Max(0., ClockNow() - RollEndTime) * PlaybackRate : Position;
}

void UNoteManagerSubsystem::ShowPlaybackBars()
{
	const double RollTime = RollPosition();
	const double Ahead = (RollTopZ - RollKeyZ) / NoteBarSpeed;
	const int32 First = Algo::UpperBound(PlaybackRollEnds, RollTime - (Look.bRise ? Ahead : Look.SparkTail));
	TSet<int32> Now;
	for (int32 i = First; i < PlaybackRoll.Num() && PlaybackRoll[i].Start < RollTime + Ahead; ++i)
	{
		FRollNote& Note = PlaybackRoll[i];
		if (Look.bRise)
		{
			if (Note.Start > RollTime) break;
			if (Note.End < RollTime - Ahead) continue;
			ShowBar(Note, RollTime - Note.End, RollTime - Note.Start, RollTime - Note.Start, RollTime - Note.End);
		}
		else
		{
			if (Note.End < RollTime - Look.SparkTail) continue;
			ShowBar(Note, Note.Start - RollTime, Note.End - RollTime, RollTime - Note.Start, RollTime - Note.End);
		}
		Now.Add(i);
	}
	for (int32 i : ShownNotes) if (!Now.Contains(i)) HideBar(PlaybackRoll[i]);
	ShownNotes = MoveTemp(Now);
}

void UNoteManagerSubsystem::ShowLiveBars()
{
	const double Now = LiveTime();
	const double Ahead = (RollTopZ - RollKeyZ) / NoteBarSpeed;
	for (int32 i = 0; i < LiveRoll.Num();)
	{
		FRollNote& Note = LiveRoll[i];
		const double Bottom = Note.End < 0 ? 0 : Now - Note.End;
		if (Bottom > Ahead)
		{
			// Off the top of the screen, at full brightness.
			HideBar(Note);
			LiveRoll.RemoveAt(i);
			continue;
		}
		ShowBar(Note, Bottom, FMath::Max(Now - Note.Start, 0.), Now - Note.Start, Bottom);
		++i;
	}
}

void UNoteManagerSubsystem::GetRollLines(TArray<FRollLine>& Out) const
{
	Out.Reset();
	if (!Look.bGrid) return;
	const double Ahead = (RollTopZ - RollKeyZ) / NoteBarSpeed;
	if (CurrentMode != EVisionMode::Playback)
	{
		// Live beats leave the keyboard and rise with the notes.
		const double Now = LiveTime();
		const int32 Last = FMath::FloorToInt32(LiveClock.At(Now) + 1e-6);
		for (int32 Beat = Last; Beat >= 0; --Beat)
		{
			const double Seconds = Now - LiveClock.Inverse(Beat);
			if (Seconds > Ahead) break;
			Out.Add({float(Seconds), Beat % LiveBeatsPerMeasure == 0, Beat / LiveBeatsPerMeasure + 1});
		}
		return;
	}
	const std::vector<Performer::FBar>& Bars = Page.Played.Bars;
	const double RollTime = RollPosition();
	const double From = Look.bRise ? RollTime - Ahead : RollTime;
	for (int32 b = GetVisitAt(TimeToBeat(From)); b < (int32)Bars.size(); ++b)
	{
		const Performer::FBar& Bar = Bars[b];
		if (b + 1 < (int32)Bars.size() && Bars[b + 1].Beat <= Bar.Beat + 1e-3) continue;
		if (BeatToTime(Bar.Beat) - From > Ahead) return;
		const int32 Top = FMath::RoundToInt32((Bar.Meter > 0 ? Bar.Meter : Bar.Length) * Bar.BeatType / 4);
		const double Step = Bar.BeatType >= 8 && Top % 3 == 0 ? 12. / Bar.BeatType : FMath::Max(4. / Bar.BeatType, .5);
		for (int32 k = 0; k * Step < Bar.Length - .01; ++k)
		{
			const double Seconds = (BeatToTime(Bar.Beat + k * Step) - RollTime) * (Look.bRise ? -1. : 1.);
			if (Seconds >= 0 && Seconds <= Ahead) Out.Add({float(Seconds), k == 0, Engraver::BarNumber(Page.Written.Bars, Bar.Written >= 0 ? Bar.Written : b)});
		}
	}
}

// ---------------------------------------------------------------------------
// Beats and seconds
// ---------------------------------------------------------------------------

double UNoteManagerSubsystem::TimeToBeat(double Seconds) const
{
	if (ActivePlan.Clock.size() < 2) return Seconds * BPM / 60.;
	auto After = std::upper_bound(ActivePlan.Clock.begin() + 1, ActivePlan.Clock.end() - 1, Seconds,
		[](double T, const Performer::FBeatPoint& P) { return T < P.Time; });
	const Performer::FBeatPoint& A = *(After - 1);
	return A.Beat + (Seconds - A.Time) * (After->Beat - A.Beat) / FMath::Max(1e-9, After->Time - A.Time);
}

double UNoteManagerSubsystem::BeatToTime(double Beat) const
{
	if (ActivePlan.Clock.size() < 2) return Beat * 60. / BPM;
	auto After = std::upper_bound(ActivePlan.Clock.begin() + 1, ActivePlan.Clock.end() - 1, Beat,
		[](double B, const Performer::FBeatPoint& P) { return B < P.Beat; });
	const Performer::FBeatPoint& A = *(After - 1);
	return A.Time + (Beat - A.Beat) * (After->Time - A.Time) / FMath::Max(1e-9, After->Beat - A.Beat);
}

double UNoteManagerSubsystem::StartOf(double Beat) const
{
	const double Time = BeatToTime(Beat);
	const int32 Visit = GetVisitAt(Beat);
	if (Beat <= 0. || !VisitOn.IsValidIndex(Visit) || Visit >= int32(Page.Visits.size()) || FMath::Abs(Page.Visits[Visit].Beat - Beat) > 1e-3) return Time;
	// What sounds exactly at the place of a jump counts as played, so it begins a moment before.
	return FMath::Max(0., FMath::Clamp(VisitOn[Visit] - .002, Time - 1., Time));
}

int32 UNoteManagerSubsystem::GetVisitAt(double Beat) const
{
	const auto After = std::upper_bound(Page.Visits.begin(), Page.Visits.end(), Beat + 1e-3,
		[](double B, const Performer::FVisit& Visit) { return B < Visit.Beat; });
	return FMath::Max(0, int32(After - Page.Visits.begin()) - 1);
}

int32 UNoteManagerSubsystem::GetBarAt(double Beat) const
{
	const int32 Visit = GetVisitAt(Beat);
	return Visit < (int32)Page.Visits.size() ? Page.Visits[Visit].Bar : 0;
}

UNoteManagerSubsystem::FSheetPlace UNoteManagerSubsystem::GetSheetPlace(double Seconds) const
{
	const double Beat = FMath::Max(0., TimeToBeat(Seconds));
	int32 Index = GetVisitAt(Beat);
	if (Index >= (int32)Page.Visits.size()) return {0, Beat};
	// A page that shows notes as they are struck turns with an attack ahead of the beat.
	if (NoteView() != Printed && VisitOn.IsValidIndex(Index + 1) && Seconds > 0. && VisitOn[Index + 1] <= Seconds) ++Index;
	const Performer::FVisit& Visit = Page.Visits[Index];
	const bool bLast = Index + 1 == (int32)Page.Visits.size();
	return {Visit.Bar, Page.Written.Bars[Visit.Bar].Beat + FMath::Clamp(Beat - Visit.Beat, 0., bLast ? 1e9 : Visit.Length)};
}

void UNoteManagerSubsystem::SeekSheet(double Beat)
{
	const auto After = std::upper_bound(Page.Written.Bars.begin(), Page.Written.Bars.end(), Beat + 1e-3,
		[](double B, const Performer::FBar& Bar) { return B < Bar.Beat; });
	const int32 Bar = FMath::Max(0, int32(After - Page.Written.Bars.begin()) - 1);
	double Best = -1.;
	for (const Performer::FVisit& Visit : Page.Visits)
	{
		if (Visit.Bar != Bar) continue;
		const double Time = StartOf(Visit.Beat + Beat - Page.Written.Bars[Bar].Beat);
		if (Best < 0. || FMath::Abs(Time - Position) < FMath::Abs(Best - Position)) Best = Time;
	}
	if (Best >= 0.) Seek(Best);
}

void UNoteManagerSubsystem::FollowRepeats()
{
	Page.Follow();
}

float UNoteManagerSubsystem::GetCurrentTempo() const
{
	if (CurrentMode != EVisionMode::Playback) return LiveBPM;
	const double At = FMath::Max(Position, 0.);
	return float((TimeToBeat(At + .01) - TimeToBeat(At)) * 6000. * PlaybackRate);
}

void UNoteManagerSubsystem::SetLiveTempo(float InBPM, int32 InBeatsPerMeasure)
{
	LiveBPM = LiveBPMDefault = FMath::Clamp(InBPM, 20.f, 300.f);
	if (Studio.LiveTempo > 0) LiveBPM = Studio.LiveTempo;
	LiveBeatsPerMeasure = FMath::Max(1, InBeatsPerMeasure);
	LiveClock.SetRate(LiveClock.At(LiveTime()), LiveBPM / 60.);
}

void UNoteManagerSubsystem::StepTempo(int32 Steps)
{
	QueueSave();
	if (CurrentMode != EVisionMode::Playback)
	{
		LiveBPM = FMath::Clamp((FMath::RoundToFloat(LiveBPM / 5.f) + Steps) * 5.f, 20.f, 300.f);
		Studio.LiveTempo = LiveBPM;
		LiveClock.SetRate(LiveClock.At(LiveTime()), LiveBPM / 60.);
		return;
	}
	PlaybackRate = FMath::Clamp((FMath::RoundToFloat(PlaybackRate * 20.f) + Steps) / 20.f, .25f, 2.f);
	// Notes already with the instrument keep their time. The rest move together.
	if (bIsPlayingBack) PlaybackClock.SetRate(FMath::Max(SentUntil, Position), PlaybackRate);
}

void UNoteManagerSubsystem::ResetTempo()
{
	if (CurrentMode != EVisionMode::Playback) LiveBPM = LiveBPMDefault;
	else PlaybackRate = 1.f;
	StepTempo(0);
}

// ---------------------------------------------------------------------------
// Recording
// ---------------------------------------------------------------------------

void UNoteManagerSubsystem::StartRecording()
{
    SendLine(TEXT("U 0\n"));
	if (CurrentMode == EVisionMode::Playback) StopPlayback();
	SetMode(EVisionMode::Recording);
	RecordingBuffer.Reset();
	TakePath.Reset();
	MidiStatus.Reset();
	CheckpointCount = 0;
	CheckpointAt = ClockNow() + 5.;
	// Bar 1 starts now.
	ResetLiveClock();
	bIsRecording = true;
}

void UNoteManagerSubsystem::StopRecording()
{
	if (!bIsRecording) return;
	bIsRecording = false;
	const double End = LiveTime();
	// A key still down when the take ends would otherwise ring on in playback.
	TSet<int32> Down;
	bool bPedal[128] = {};
	for (const FRecordedEvent& Ev : RecordingBuffer)
	{
		if (Ev.Status == 0xB0) bPedal[Ev.MidiNote & 127] = Ev.Velocity > 0;
		else if (Ev.Status == 0) { if (Ev.bIsNoteOn) Down.Add(Ev.MidiNote); else Down.Remove(Ev.MidiNote); }
	}
	for (int32 Note : Down)
	{
		FRecordedEvent& Ev = RecordingBuffer.AddDefaulted_GetRef();
		Ev.MidiNote = Note;
		Ev.bIsNoteOn = false;
		Ev.TimestampSeconds = End;
	}
	for (int32 Control = 0; Control < 128; ++Control) if (bPedal[Control])
	{
		FRecordedEvent& Ev = RecordingBuffer.AddDefaulted_GetRef();
		Ev.Status = 0xB0;
		Ev.MidiNote = Control;
		Ev.bIsNoteOn = false;
		Ev.TimestampSeconds = End;
	}
	RecordingClock.clear();
	for (const FRollClock::FPoint& Point : LiveClock.Points)
		if (Point.From >= 0) RecordingClock.push_back({Point.From, Point.To});
	RecordingClock.push_back({End + 60., LiveClock.At(End + 60.)});
	if (Studio.bSaveTakes && !RecordingBuffer.IsEmpty()) SaveMidi(true);
}

// ---------------------------------------------------------------------------
// Playback
// ---------------------------------------------------------------------------

void UNoteManagerSubsystem::LoadRecording(const TArray<FRecordedEvent>& Events)
{
	LoadTake(Events, {});
}

void UNoteManagerSubsystem::LoadLastRecording()
{
	LoadTake(RecordingBuffer, RecordingClock);
}

void UNoteManagerSubsystem::LoadTake(const TArray<FRecordedEvent>& Events, const std::vector<Performer::FBeatPoint>& Clock)
{
	if (CurrentMode == EVisionMode::Playback) StopPlayback();
	Page.Written = Performer::FScore();
	Page.bPrinted = false;
	FollowRepeats();
	LoadedScore.Reset();
	Interpreter.Close();
	BPM = LiveBPM;
	BuildPlans(Events, Clock);
	// Always derive the take's original sheet from the untouched capture.
	const bool bML = bUseML;
	bUseML = false;
	if (bML) Swap(ActivePlan, Alternate.Plan);
	PreparePlayback();

	TArray<FNoteEvent> Notes;
	for (const FRollNote& Note : PlaybackRoll)
	{
		FNoteEvent& Ev = Notes.AddDefaulted_GetRef();
		Ev.MidiNote = Note.Pitch;
		Ev.StartBeat = float(TimeToBeat(Note.Start));
		Ev.DurationBeats = float(TimeToBeat(Note.End)) - Ev.StartBeat;
		Ev.Staff = Note.Pitch < 60 ? 1 : 0;
	}
	BuildSheet(Notes, false);
	bUseML = bML;
	if (bML) Swap(ActivePlan, Alternate.Plan);
	PreparePlayback();
}

void UNoteManagerSubsystem::PreparePlayback()
{
	auto Next = FPreparedPlayback::Make(MoveTemp(ActivePlan), Page, bUseML, PerformedSheet);
	Exchange(Next);
	++SheetRevision;
	Position = PositionFloor = 0;
	bFinished = false;
	PlaybackEventIndex = SentEventIndex = 0;
}

void UNoteManagerSubsystem::BuildSheet(const TArray<FNoteEvent>& Notes, bool bKeyKnown)
{
	std::vector<Engraver::FPlayed> Strokes;
	double End = 1;
	for (const FNoteEvent& Note : Notes)
	{
		Strokes.push_back({Note.MidiNote, Note.StartBeat, FMath::Max(Note.DurationBeats, .02f), Note.Staff, Note.Hand});
		End = FMath::Max(End, double(Note.StartBeat + Note.DurationBeats));
	}
	if (Page.Written.Bars.empty())
		for (double Beat = 0; Beat < End - .05; Beat += LiveBeatsPerMeasure)
		{
			Performer::FBar& Bar = Page.Written.Bars.emplace_back();
			Bar.Beat = Beat;
			Bar.Length = Bar.Meter = LiveBeatsPerMeasure;
		}
	if (!bKeyKnown)
	{
		const int Fifths = Engraver::GuessKey(Strokes);
		for (Performer::FBar& Bar : Page.Written.Bars) Bar.Fifths = Fifths;
	}
	Page.Written.Sheet = Engraver::Transcribe(Strokes, Page.Written.Bars);
	FollowRepeats();
}

const FSheetSpan& UNoteManagerSubsystem::SheetSpan(int32 Index) const
{
	int32 Found = SheetFirst[Index];
	while (Found + 1 < SheetFirst[Index + 1] && SheetSpans[Found + 1].On <= Position) ++Found;
	return SheetSpans[Found];
}

float UNoteManagerSubsystem::GetSheetKept(int32 Index) const
{
	const FSheetSpan& Span = SheetSpan(Index);
	if (Span.On > Position) return 0.f;
	const int32 Next = int32(&Span - SheetSpans.GetData()) + 1;
	return Next < SheetFirst[Index + 1] ? 1.f - FMath::SmoothStep(0.f, .35f, float(Position - SheetSpans[Next].From)) : 1.f;
}

void UNoteManagerSubsystem::StartPlayback()
{
    SendLine(TEXT("U 0\n"));
	if (bIsPlayingBack) return;
	if (bIsRecording) StopRecording();
	if (ActivePlan.Events.IsEmpty()) return;

	const bool bFromTop = CurrentMode != EVisionMode::Playback || bFinished || Position <= 0;
	if (bFromTop)
	{
		UseClean();
		JumpTo(bLoop ? LoopStart() : 0.);
	}
	else if (Clean)
	{
		const double Beat = TimeToBeat(Position);
		UseClean();
		JumpTo(FMath::Clamp(BeatToTime(Beat), 0., Duration));
	}
	if (bLoop && (Position < LoopStart() || Position >= LoopEnd())) JumpTo(LoopStart());
	SetMode(EVisionMode::Playback);
	bFinished = false;
	bIsPlayingBack = true;
	const bool Intro = bFromTop && Position <= 0;
	const double Lead = Intro && Look.bLead && !bCinema && !Look.bRise ? Look.LeadSeconds : ResumeLead;
	StartAudio(Lead);
	PositionFloor = Intro ? -Lead * PlaybackRate : Position;
	if (Intro) Position = PositionFloor;
}

void UNoteManagerSubsystem::PausePlayback()
{
	if (!bIsPlayingBack) return;
	UpdateRoll();
	if (!bIsPlayingBack) return;
	bIsPlayingBack = bFollowing = false;
	SendLine(TEXT("X\n"));
}

void UNoteManagerSubsystem::TogglePlayback()
{
	if (bIsPlayingBack) PausePlayback();
	else StartPlayback();
}

void UNoteManagerSubsystem::StopPlayback()
{
	// Pedals and tone that a performance left behind do not colour what is played live.
	if (bIsPlayingBack || CurrentMode == EVisionMode::Playback) SendLine(TEXT("X\n"));
	RequiredKeys.Reset();
	const bool bPlayed = CurrentMode == EVisionMode::Playback && Position > 0;
	bIsPlayingBack = bScrubbing = bFinished = bFollowing = false;
	ReleaseKeys();
	UseClean();
	Position = PositionFloor = 0;
	PlaybackEventIndex = 0;
	CurrentBeat = 0;
	ScoreMatchIndex = 0;
	if (CurrentMode == EVisionMode::Playback) SetMode(EVisionMode::Live);
	if (bPlayed) NextTake();
}

void UNoteManagerSubsystem::Seek(double Seconds)
{
	if (ActivePlan.Events.IsEmpty() || bIsRecording) return;
	SetMode(EVisionMode::Playback);
	StopBeat = -1;
	if (Clean)
	{
		const double Beat = TimeToBeat(Seconds);
		const bool bEdge = Seconds <= 0 || Seconds >= Duration;
		UseClean();
		if (!bEdge) Seconds = BeatToTime(Beat);
		else if (Seconds > 0) Seconds = Duration;
	}
	JumpTo(FMath::Clamp(Seconds, 0., Duration));
	FollowedPosition = Position;
	bFollowSeek = bFollowing;
	if (bIsPlayingBack) StartAudio(ResumeLead);
}

void UNoteManagerSubsystem::BeginScrub()
{
	if (bScrubbing || ActivePlan.Events.IsEmpty() || bIsRecording) return;
	bScrubbing = true;
	bResumeAfterScrub = bIsPlayingBack;
	PausePlayback();
}

void UNoteManagerSubsystem::EndScrub()
{
	if (!bScrubbing) return;
	bScrubbing = false;
	if (bResumeAfterScrub && !bFinished) StartPlayback();
}

void UNoteManagerSubsystem::JumpTo(double Seconds)
{
	RequiredKeys.Reset();
	bSongPedal = false;
	Position = PositionFloor = Seconds;
	const bool bWasFinished = bFinished;
	bFinished = Seconds >= Duration && Duration > 0;
	if (bFinished && (!bWasFinished || bScrubbing)) RollEndTime = ClockNow();
	CurrentBeat = float(TimeToBeat(Seconds));
	ReleaseKeys();
	PlaybackEventIndex = 0;
	// At the very start the first notes are still to be struck.
	while (Seconds > 0 && PlaybackEventIndex < ActivePlan.Events.Num() && ActivePlan.Events[PlaybackEventIndex].TimestampSeconds <= Seconds - (Look.Practice ? 1.e-7 : 0.))
	{
		const FRecordedEvent& Ev = ActivePlan.Events[PlaybackEventIndex++];
		if (Ev.Status == 0xB0 && Ev.MidiNote == 64) bSongPedal = Ev.Velocity >= 64;
		if (Ev.Status != 0) continue;
		FHold& Hold = PlaybackHolds.FindOrAdd(Ev.MidiNote);
		if (Ev.bIsNoteOn) { ++Hold.Count; Hold.Velocity = Ev.Velocity; Hold.Hand = Ev.Hand; }
		else if (--Hold.Count <= 0) PlaybackHolds.Remove(Ev.MidiNote);
	}
	for (const auto& Pair : PlaybackHolds) KeyDown(Pair.Key, Pair.Value.Velocity, Pair.Value.Hand);
}

void UNoteManagerSubsystem::StartAudio(double Lead, double PreviousTime)
{
	HostStart = ClockNow() + Lead;
	PlaybackClock.Reset(HostStart, Position, PlaybackRate);
	PositionFloor = Position;
	SentUntil = Position;
	Tone.Reset();
	if (Look.Practice || bFollowing)
	{
		// Guided playback provides a visual score. Only the player's live MIDI goes to Felt.
		SendLine(TEXT("X\n"));
		return;
	}
	const bool bSwitching = PreviousTime > 0 && Position > 0;
	FString Lines = FString::Printf(TEXT("%sS %.4f\n"), bSwitching ? TEXT("") : TEXT("X\n"), Lead);

	// The instrument forgets its state on X. Give back patches, pedals and bends, and
	// hold any note that would still be sounding on a sustained instrument.
	TMap<int32, FRecordedEvent> State;
	TMap<int32, int32> Programs;
	TMap<int32, FRecordedEvent> Held;
	for (SentEventIndex = 0; SentEventIndex < ActivePlan.Events.Num(); ++SentEventIndex)
	{
		const FRecordedEvent& Ev = ActivePlan.Events[SentEventIndex];
		if (Ev.TimestampSeconds > Position || Position <= 0) break;
		if (Ev.Status == 0)
		{
			const int32 Key = Ev.Channel * 128 + Ev.MidiNote;
			if (Ev.bIsNoteOn && Ev.Velocity > 0) Held.Add(Key, Ev);
			else Held.Remove(Key);
			continue;
		}
		if (Ev.Status == 0xC0) Programs.Add(Ev.Channel, Ev.MidiNote);
		State.Add(Ev.Status * 4096 + Ev.Channel * 128 + (Ev.Status == 0xB0 ? Ev.MidiNote : 0), Ev);
	}
	// S discards queued events without silencing the current voices. On a
	// switch leave notes common to both plans ringing through the handoff.
	TSet<int32> Common;
	if (bSwitching)
	{
		TSet<int32> ChangedChannels, Left;
		for (const auto& Ev : Alternate.Plan.Events)
		{
			if (Ev.TimestampSeconds > PreviousTime) break;
			// The controllers of a pianist go over one by one, so that the pedal keeps what it holds.
			// Whatever else a file has set is put back all at once.
			if (Ev.Status == 0xB0 && (Ev.MidiNote == 64 || Ev.MidiNote == 66 || Ev.MidiNote == 67 || (Ev.MidiNote >= 71 && Ev.MidiNote <= 79) || Ev.MidiNote == 91)) { Left.Add(Ev.Channel * 128 + Ev.MidiNote); continue; }
			if (Ev.Status == 0xC0) continue;      // a patch is chosen again below and needs no reset
			if (Ev.Status != 0) { ChangedChannels.Add(Ev.Channel); continue; }
			const int32 Key = Ev.Channel * 128 + Ev.MidiNote;
			if (Ev.bIsNoteOn && Ev.Velocity > 0) Common.Add(Key);
			else Common.Remove(Key);
		}
		for (int32 Key : Common)
			if (!Held.Contains(Key)) Lines += FString::Printf(TEXT("E 0 %d %d 0\n"), 0x80 | (Key / 128), Key % 128);
		for (int32 Channel : ChangedChannels)
			Lines += FString::Printf(TEXT("E 0 %d 121 0\n"), 0xB0 | Channel);
		for (int32 Key : Left)
			if (const int32 Channel = Key / 128, Control = Key % 128; !State.Contains(0xB0 * 4096 + Key) && !ChangedChannels.Contains(Channel))
				Lines += FString::Printf(TEXT("E 0 %d %d %d\n"), 0xB0 | Channel, Control, Control == 91 ? 50 : Control >= 71 && Control <= 79 ? 64 : 0);
	}
	const auto Restore = [this,&Lines](const FRecordedEvent& Ev, int32 Status)
	{
		const int32 Velocity = PlaybackVelocity(Ev);
		if (Status == 0x90 && !Velocity) return;
		Lines += FString::Printf(TEXT("E 0 %d %d %d\n"), Status | Ev.Channel, Ev.MidiNote, Velocity);
	};
	for (int32 Status : {0xC0, 0xB0, 0xE0}) for (const auto& Pair : State) if (Pair.Value.Status == Status) Restore(Pair.Value, Status);
	for (const auto& Pair : Held)
	{
		if (Common.Contains(Pair.Key)) continue;
		const int32* Program = Programs.Find(Pair.Value.Channel);
		if (Program && !Performer::IsKeyboard(*Program)) Restore(Pair.Value, 0x90);
		else if ((bSwitching || bLoop) && Pair.Value.Channel != 9)
		{
			// Rejoin any newly audible held keys at a decayed level.
			auto Key = Pair.Value;
			Key.Velocity = FMath::Max(1, FMath::RoundToInt32(Key.Velocity * FMath::Exp(-1.6 * (Position - Key.TimestampSeconds))));
			Restore(Key, 0x90);
		}
	}
	SendLine(bMediaSound ? FString(TEXT("X\n")) : Lines);
	SendAhead();
}

void UNoteManagerSubsystem::SendAhead()
{
	if (Look.Practice || bFollowing) return;
	double Until = PlaybackClock.At(ClockNow() + SendEarly);
	if (bLoop) Until = FMath::Min(Until, LoopEnd());
	else if (StopBeat > 0) Until = FMath::Min(Until, BeatToTime(StopBeat) - .02);
	FString Lines;
	while (SentEventIndex < ActivePlan.Events.Num() && ActivePlan.Events[SentEventIndex].TimestampSeconds < Until)
	{
		const FRecordedEvent& Ev = ActivePlan.Events[SentEventIndex++];
		const int32 Status = Ev.Status ? Ev.Status : Ev.bIsNoteOn && Ev.Velocity > 0 ? 0x90 : 0x80;
		const int32 Velocity = PlaybackVelocity(Ev);
		if (Status == 0x90 && !Velocity) continue;
		Lines += FString::Printf(TEXT("E %.8f %d %d %d\n"), PlaybackClock.Inverse(Ev.TimestampSeconds) - HostStart,
			Status | Ev.Channel, Ev.MidiNote, Velocity);
	}
	SentUntil = FMath::Max(SentUntil, Until);
	if (!Lines.IsEmpty() && !bMediaSound) SendLine(Lines);
}

void UNoteManagerSubsystem::SetMediaSound(bool bMedia)
{
	if (bMedia == bMediaSound) return;
	bMediaSound = bMedia;
	// StartAudio silences the instrument, or gives it back everything that holds at this place.
	if (bIsPlayingBack && !bFollowing) StartAudio(ResumeLead);
}

void UNoteManagerSubsystem::FollowMedia(double Error, double DeltaTime)
{
	const double Now = ClockNow();
	if (!bIsPlayingBack || !bMediaSound || bFollowing || !RequiredKeys.IsEmpty() || Now < HostStart) return;
	// Nothing was sent ahead, so the clock can bend. It may stand still for a file that starts late, but never runs back.
	const double Most = DeltaTime * PlaybackRate;
	const double Step = FMath::Clamp(Error * FMath::Min(1., DeltaTime * 5.), Error < -.05 ? -Most : -.5 * Most, .5 * Most);
	PlaybackClock.Reset(Now, PlaybackClock.At(Now) + Step, PlaybackRate);
}

void UNoteManagerSubsystem::CycleNoteView()
{
	Look.SetScoreNotes((Look.ScoreNotes + 1) % 3);
	QueueSave();
}

float UNoteManagerSubsystem::GetSurge() const
{
	if (!bCinema || !Look.bFullGlow || CurrentMode != EVisionMode::Playback || Position <= 0) return 0;
	// Taken from the performance itself, so a pause holds the light and a jump brings it back.
	constexpr double Tail = 1.8;
	float Best = 0;
	for (int32 i = int32(Algo::UpperBoundBy(Bursts, Position, &FPageBurst::Time)) - 1; i >= 0; --i)
	{
		const float Age = float(Position - Bursts[i].Time);
		if (Age > Tail) break;
		Best = FMath::Max(Best, Bursts[i].Force * FMath::Exp(-2.4f * Age) * (1.f - FMath::SmoothStep(float(Tail) * .6f, float(Tail), Age)));
	}
	return Best;
}

void UNoteManagerSubsystem::AdvancePlayback(double Song)
{
	if (!RequiredKeys.IsEmpty()) return;
	if (Look.Practice) Song = PracticeLimit(Song);
	if (bLoop && Song >= LoopEnd())
	{
		UseClean();
		JumpTo(LoopStart());
		StartAudio(.015);
		return;
	}
	if (!bLoop && StopBeat > 0 && Song >= BeatToTime(StopBeat) - .02)
	{
		// The piece that was asked for is over. The next one waits.
		JumpTo(BeatToTime(StopBeat));
		StopBeat = -1;
		bIsPlayingBack = bFollowing = false;
		SendLine(TEXT("X\n"));
		return;
	}
	Position = FMath::Min(Song, Duration);
	CurrentBeat = float(TimeToBeat(FMath::Max(Position, 0.)));
	while (PlaybackEventIndex < ActivePlan.Events.Num())
	{
		const FRecordedEvent& Ev = ActivePlan.Events[PlaybackEventIndex];
		if (Ev.TimestampSeconds > Song) break;
		++PlaybackEventIndex;
		if (Ev.Status == 0xB0 && Ev.MidiNote == 64) bSongPedal = Ev.Velocity >= 64;
		if (Ev.Status != 0) continue;
		if (Ev.bIsNoteOn)
		{
			FHold& Hold = PlaybackHolds.FindOrAdd(Ev.MidiNote);
			++Hold.Count;
			Hold.Velocity = Ev.Velocity;
			Hold.Hand = Ev.Hand;
			KeyDown(Ev.MidiNote, Ev.Velocity, Ev.Hand);
		}
		else if (FHold* Hold = PlaybackHolds.Find(Ev.MidiNote); Hold && --Hold->Count <= 0)
		{
			PlaybackHolds.Remove(Ev.MidiNote);
			KeyUp(Ev.MidiNote);
		}
	}

	// Rest on the last bar and let the instrument ring out. Play starts over from here.
	if (PlaybackEventIndex >= ActivePlan.Events.Num() && Song >= Duration)
	{
		bIsPlayingBack = bFollowing = false;
		bFinished = true;
		RollEndTime = ClockNow();
		ReleaseKeys();
		NextTake();
	}
}

// ---------------------------------------------------------------------------
// Score / matching
// ---------------------------------------------------------------------------

void UNoteManagerSubsystem::LoadScore(const TArray<FNoteEvent>& Score, float InBPM)
{
	FParsedScore Plain;
	Plain.Notes = Score;
	Plain.BPM = InBPM;
	Plain.bKeyKnown = false;
	Plain.Written.Programs = {0};
	Plain.Written.Tempos.push_back({0., FMath::Max(InBPM, 20.f)});
	for (const FNoteEvent& Note : Score)
	{
		Performer::FNote& Into = Plain.Written.Notes.emplace_back();
		Into.Pitch  = Note.MidiNote;
		Into.Beat   = Note.StartBeat;
		Into.Length = Note.DurationBeats;
		Into.Staff  = Note.Staff;
		Into.Hand   = Note.Hand;
	}
	LoadParsedScore(Plain);
}

void UNoteManagerSubsystem::LoadParsedScore(const FParsedScore& Score)
{
	if (Score.Performance.IsEmpty() && Score.Written.Notes.empty())
	{
		if (!Score.Notes.IsEmpty()) LoadScore(Score.Notes, Score.BPM);
		return;
	}
	if (CurrentMode == EVisionMode::Playback) StopPlayback();
	LoadedScore = Score.Notes;
	BPM = FMath::Max(Score.BPM, 20.f);
	CurrentBeat = 0.f;
	ScoreMatchIndex = 0;
	Page.Written = Score.Written;
	Page.bPrinted = !Page.Written.Sheet.empty();
	FollowRepeats();
	Interpreter.Open(SourcePath, SourcePage, SourceCut, int32(Page.Written.Bars.size()), bSourceClock);
	SetSource(FString(), 0, 0, false);
	BuildPlans(Score.Performance, Score.MidiClock);
	if (Page.Written.Sheet.empty()) BuildSheet(Score.Notes, Score.bKeyKnown);
	PreparePlayback();
}

FString UNoteManagerSubsystem::MatchInput() const
{
	FString Data;
	for (const auto& E : IsMatched() ? OriginalEvents : ActivePlan.Events)
		if (!E.Status && E.Channel != 9 && E.bIsNoteOn && E.Velocity > 0)
			Data += FString::Printf(TEXT("%.8f %d\n"), E.TimestampSeconds, E.MidiNote);
	return Data;
}

void UNoteManagerSubsystem::ApplyMatch(const FPerformanceMatch& Match)
{
	if (Match.Points.Num() < 3 || IsRecording() || !HasPerformance()) return;
	StopPlayback();
	UseClean();
	if (!IsMatched())
	{
		OriginalEvents = ActivePlan.Events;
		OriginalClock = ActivePlan.Clock;
	}
	ActivePlan.Events = OriginalEvents;
	ActivePlan.Clock = OriginalClock;
	// Keep every tempo boundary and insert every attack. This also covers MIDI
	// takes with just one tempo and recordings with no written note IDs.
	TArray<FVector2D> Knots = Match.Points;
	for (const auto& Point : OriginalClock) Knots.Emplace(Point.Time, Match.At(Point.Time));
	Knots.Sort([](const FVector2D& A, const FVector2D& B){ return A.X < B.X; });
	std::vector<Performer::FBeatPoint> NewClock;
	for (const FVector2D& Point : Knots)
	{
		if (!NewClock.empty() && Point.Y <= NewClock.back().Time + 1.e-7) continue;
		NewClock.push_back({Point.Y, TimeToBeat(Point.X)});
	}
	ActivePlan.Clock = MoveTemp(NewClock);
	for (auto& E : ActivePlan.Events)
		E.TimestampSeconds = FMath::Max(0., Match.At(E.TimestampSeconds));
	PreparePlayback();
	Seek(0.);
	UE_LOG(LogTemp, Display, TEXT("[Vision] Matched %d attacks, first %.3fs, last %.3fs"),
		Match.Points.Num(), Match.Points[0].Y, Match.Points.Last().Y);
}

void UNoteManagerSubsystem::ClearMatch()
{
	if (!IsMatched()) return;
	StopPlayback();
	ActivePlan.Events = MoveTemp(OriginalEvents);
	ActivePlan.Clock = MoveTemp(OriginalClock);
	PreparePlayback();
	Seek(0.);
	if (bAskAgain) Reinterpret();
}

void UNoteManagerSubsystem::BuildPlans(const TArray<FRecordedEvent>& Midi, const std::vector<Performer::FBeatPoint>& Clock)
{
	bLoop = false;
	StopBeat = -1.;
	LoopA = LoopB = -1.;
	OriginalEvents.Reset();
	OriginalClock.clear();
	// Keep the legacy default until the player makes an explicit choice.
	bMidiSource = !Midi.IsEmpty();
	if (!bExplicitMode) bUseML = !bMidiSource && !Page.Written.Notes.empty();
	PerformedSheet.Reset();
	Clean.Reset();
	Shared.Reset();
	++Generation;
	bAskAgain = false;
	SharedMidi = bMidiSource ? MakeShared<TArray<FRecordedEvent>>(Midi) : TSharedPtr<TArray<FRecordedEvent>>();
	SourceClock = Clock;
	InterpretScore(Midi, Clock);
	auto Straight = FPlaybackPlan::Build(Page.Played, Midi, Clock, BPM, false, {});
	auto Expressive = Study ? FInterpreter::Play(*Study, Interpreter.Regions(*Study), Interpreter.GetModel(), Interpreter.Book.Seed, Page.Played, Midi)
		: FPlaybackPlan::Build(Page.Played, Midi, Clock, BPM, true, Interpreter.Simple());
	Alternate = FPreparedPlayback();
	ActivePlan = MoveTemp(bUseML ? Expressive : Straight);
	Alternate.Plan = MoveTemp(bUseML ? Straight : Expressive);
	Interpreter.PrepareMap();
}

void UNoteManagerSubsystem::SetMLPlayback(bool bEnabled)
{
	if (bIsRecording || bMatching || IsMatched()) return;
	if ((!bExplicitMode || bEnabled != bUseML) && !FParse::Param(FCommandLine::Get(), TEXT("RenderOffscreen")))
	{
		GConfig->SetBool(PlaybackSection, TEXT("UseML"), bEnabled, GGameUserSettingsIni);
		GConfig->Flush(false, GGameUserSettingsIni);
	}
	bExplicitMode = true;
	if (bEnabled == bUseML) return;
	const bool bInPlayback = CurrentMode == EVisionMode::Playback;
	FollowRecording(false);
	if (bIsPlayingBack) UpdateRoll();
	const double OldPosition = Position;
	const double Beat = TimeToBeat(OldPosition);
	const bool bAtEnd = bFinished;
	bUseML = bEnabled;
	if (!Alternate.bReady) Alternate = FPreparedPlayback::Make(MoveTemp(Alternate.Plan), Page, bUseML, nullptr);
	Exchange(Alternate);
	Position = PositionFloor = 0;
	bFinished = false;
	PlaybackEventIndex = SentEventIndex = 0;
	// The whole interpretation takes the place of the one that was joined together, once the sound has gone over.
	ON_SCOPE_EXIT
	{
		if (!bUseML && Clean) Alternate = MoveTemp(*Clean);
		Clean.Reset();
	};
	if (!bInPlayback) return;

	// Map by beat so a tempo change, fermata or opening grace note cannot
	// move the player to a different passage. Preserve the remaining count-in.
	JumpTo(bAtEnd ? Duration : OldPosition <= 0 ? 0. : FMath::Clamp(BeatToTime(Beat), 0., Duration));
	if (bIsPlayingBack && (bFinished || ActivePlan.Events.IsEmpty()))
	{
		SendLine(TEXT("X\n"));
		bIsPlayingBack = false;
	}
	if (!bIsPlayingBack) return;
	if (OldPosition < 0)
	{
		StartAudio(-OldPosition / PlaybackRate);
		PositionFloor = Position = OldPosition;
	}
	else StartAudio(.015, OldPosition);
}

void UNoteManagerSubsystem::ClearScore()
{
	LoadedScore.Reset();
	CurrentBeat     = 0.f;
	ScoreMatchIndex = 0;
}

void UNoteManagerSubsystem::AdvanceScore(float DeltaTime)
{
	const float BeatsPerSecond = BPM / 60.f;
	CurrentBeat += BeatsPerSecond * DeltaTime;

	// Advance match index past notes we can no longer hit
	while (ScoreMatchIndex < LoadedScore.Num() &&
	       LoadedScore[ScoreMatchIndex].StartBeat + 0.5f < CurrentBeat)
	{
		++ScoreMatchIndex;
	}
}

bool UNoteManagerSubsystem::TryMatchScoreNote(int32 MidiNote) const
{
	const float ToleranceBeats = 0.25f;

	for (int32 i = ScoreMatchIndex; i < LoadedScore.Num(); ++i)
	{
		const FNoteEvent& Ev = LoadedScore[i];
		if (Ev.StartBeat - ToleranceBeats > CurrentBeat + ToleranceBeats)
		{
			break; // beyond the lookahead window
		}
		if (Ev.MidiNote == MidiNote &&
		    FMath::Abs(Ev.StartBeat - CurrentBeat) <= ToleranceBeats)
		{
			return true;
		}
	}
	return false;
}

int32 UNoteManagerSubsystem::PlaybackVelocity(const FRecordedEvent& E) const
{
	// The tone that a style asks for is only a suggestion. A sound that was chosen takes its place.
	if (E.Status == 0xB0 && bUseML && Study && !Sounds.IsOpen())
		for (int32 k = 0; k < Interpretation::KnobCount; ++k)
			if (Interpretation::Knobs[k].Controller == E.MidiNote) return Interpretation::ToneValue(k, 0);
	if (E.Status != 0 || !E.bIsNoteOn || E.Channel == 9 || E.Velocity == 0) return E.Velocity;
	const bool Left = E.Hand == 1 || (E.Hand < 0 && E.MidiNote < Look.Split);
	const float Touch = Left ? Look.LeftTouch : Look.RightTouch;
	return Touch == 0 ? 0 : FMath::Clamp(FMath::RoundToInt(E.Velocity * Touch),1,127);
}

// Keep markers in beats, so switching performance or matching a video keeps the passage.
double UNoteManagerSubsystem::LoopStart() const
{
	return LoopA < 0 ? 0. : FMath::Clamp(StartOf(LoopA),0.,FMath::Max(0.,Duration-.1));
}

double UNoteManagerSubsystem::LoopEnd() const
{
	return LoopB < 0 ? Duration : FMath::Min(Duration, FMath::Max(LoopStart()+.1,StartOf(LoopB)));
}

void UNoteManagerSubsystem::SetLoopRange(double From,double To,bool bSnapToBars)
{
    if(!HasPerformance()||IsRecording()||Duration<.1||!FMath::IsFinite(From)||!FMath::IsFinite(To))return;
    if(From>To)Swap(From,To);
    From=FMath::Clamp(From,0.,Duration);To=FMath::Clamp(To,0.,Duration);
    if(bSnapToBars&&!Page.Visits.empty()){
        const int32 A=FMath::Clamp(GetVisitAt(TimeToBeat(From)),0,int32(Page.Visits.size())-1);
        const int32 B=FMath::Clamp(GetVisitAt(TimeToBeat(FMath::Max(From,To-.000001))),A,int32(Page.Visits.size())-1);
        From=FMath::Clamp(BeatToTime(Page.Visits[A].Beat),0.,Duration);
        To=FMath::Clamp(BeatToTime(Page.Visits[B].Beat+Page.Visits[B].Length),0.,Duration);
    }
    if(To-From<.1)return;
    LoopA=TimeToBeat(From);LoopB=TimeToBeat(To);bLoop=true;
    if(Position<LoopStart()||Position>=LoopEnd())Seek(LoopStart());else if(bIsPlayingBack)Seek(Position);
}
void UNoteManagerSubsystem::SetLoopPoint(bool bEnd)
{
	if (!HasPerformance() || IsRecording() || Duration < .1) return;
	const double Mark = FMath::Clamp(Position,0.,Duration);
	if (bEnd)
	{
		if (Mark < .1) return;
		if (Mark < LoopStart()+.1) LoopA = -1.;
		LoopB = TimeToBeat(Mark);
		bLoop = true;
	}
	else
	{
		if (Duration - Mark < .1) return;
		if (Mark >= LoopEnd()-.1) LoopB = -1.;
		LoopA = TimeToBeat(Mark);
	}
	if (bLoop && bIsPlayingBack) Seek(Position >= LoopEnd() ? LoopStart() : Position);
}

void UNoteManagerSubsystem::ToggleLoop()
{
	if (!HasPerformance() || IsRecording() || Duration < .1) return;
	bLoop = !bLoop;
	if (bLoop && (Position < LoopStart() || Position >= LoopEnd())) Seek(LoopStart());
	else if (bIsPlayingBack && Position >= 0) Seek(Position);
}

void UNoteManagerSubsystem::ClearLoop()
{
	const bool Restart = bLoop && bIsPlayingBack && Position >= 0;
	bLoop = false;
	LoopA = LoopB = -1.;
	if (Restart) Seek(Position);
}

void UNoteManagerSubsystem::GetRollLabels(TArray<FCaption>& Out) const
{
	auto Add = [&Out](const FRollNote& Note)
	{
		if (auto* Actor = Note.Bar.Get(); Actor && !Actor->IsHidden() && Actor->GetActorScale3D().Z > .12)
			Out.Add({Note.Pitch, Actor->GetActorLocation()});
	};
	if (CurrentMode == EVisionMode::Playback)
	{
		for (int32 I : ShownNotes) if (PlaybackRoll.IsValidIndex(I) && PlaybackRoll[I].End > Position - (Look.bRise ? 100. : 0.))
			Add(PlaybackRoll[I]);
	}
	else for (const auto& Note : LiveRoll) Add(Note);
}

// Stop at the next selected attack. Group a slightly rolled chord, but never
// swallow a repeated attack of the same pitch or look past a loop boundary.
double UNoteManagerSubsystem::PracticeLimit(double Song)
{
	double Limit = Song;
	const double Boundary = bLoop ? LoopEnd() : Duration + 1.;
	for (int32 I = PlaybackEventIndex; I<ActivePlan.Events.Num(); ++I)
	{
		const auto& E = ActivePlan.Events[I];
		if (E.TimestampSeconds >= Boundary || E.TimestampSeconds > Limit) break;
		if (E.Status || E.Channel==9 || !E.bIsNoteOn || !E.Velocity || E.MidiNote<21 || E.MidiNote>108) continue;
		const bool Left = E.Hand == 1 || (E.Hand < 0 && E.MidiNote < Look.Split);
		if ((Look.Practice == 2 && !Left) || (Look.Practice == 3 && Left)) continue;
		if (RequiredKeys.IsEmpty()) Limit = E.TimestampSeconds + .045;
		else if (RequiredKeys.Contains(E.MidiNote) && E.TimestampSeconds > Song) break;
		RequiredKeys.Add(E.MidiNote);
		Song = E.TimestampSeconds;
	}
	return Song;
}

FString UNoteManagerSubsystem::PracticePrompt() const
{
	if (!IsWaiting()) return FString();
	static const TCHAR* Names[] = {TEXT("C"),TEXT("C#"),TEXT("D"),TEXT("D#"),TEXT("E"),TEXT("F"),
		TEXT("F#"),TEXT("G"),TEXT("G#"),TEXT("A"),TEXT("A#"),TEXT("B")};
	auto Keys = RequiredKeys.Array();
	Keys.Sort();
	FString Prompt(TEXT("Play"));
	for (int32 Key : Keys) Prompt += FString::Printf(TEXT("   %s%d"),Names[Key%12],Key/12-1);
	return Prompt;
}
