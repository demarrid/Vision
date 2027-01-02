#pragma once

#include "CoreMinimal.h"
#include "Subsystems/GameInstanceSubsystem.h"
#include "VisionTypes.h"
#include "Performance/PlaybackPlan.h"
#include "Performance/PreparedPlayback.h"
#include "Performance/Interpreter.h"
#include "Performance/PianoSounds.h"
#include "RollClock.h"
#include "PianoPreferences.h"
#include "Performance/PerformanceMatch.h"
#include "Async/Future.h"
#include "NoteManagerSubsystem.generated.h"

/** What comes back from the thread that performs: the whole piece, and a version joined to what is playing. */
struct FInterpretationResult { TSharedPtr<FPreparedPlayback> Whole, Joined; double From = 0, Work = 0; };

class APianoKeyActor;
class AFallingNoteActor;
class UMaterialInterface;
struct FParsedScore;

/**
 * Game-instance subsystem that owns all visualizer state.
 * Lives for the lifetime of the game instance, survives level transitions.
 *
 * Responsibilities:
 *  – Registry of all 88 APianoKeyActor instances
 *  – Dispatching note_on / note_off to key actors and note bar spawning
 *  – Recording: captures a timestamped event stream
 *  – Playback: replays a recorded or loaded MIDI performance
 *  – Score matching: checks live input against a loaded FNoteEvent array
 */
UCLASS()
class VISION_API UNoteManagerSubsystem : public UGameInstanceSubsystem
{
	GENERATED_BODY()

	FProcHandle Host;
	void* HostInput = nullptr;
	bool bAlreadyMonitored = false;
	friend class UMidiInputComponent;
	void SendNote(int32 Note, int32 Velocity);
	void SendLine(const FString& Line);
public:
	bool HasInstrument() { return Host.IsValid() && FPlatformProcess::IsProcRunning(Host); }
	// -----------------------------------------------------------------------
	// Delegates
	// -----------------------------------------------------------------------

	UPROPERTY(BlueprintAssignable, Category = "Vision")
	FOnNoteOnDelegate OnNoteOn;

	UPROPERTY(BlueprintAssignable, Category = "Vision")
	FOnNoteOffDelegate OnNoteOff;

	UPROPERTY(BlueprintAssignable, Category = "Vision")
	FOnScoreNoteMatchedDelegate OnScoreNoteMatched;

	// -----------------------------------------------------------------------
	// Setup
	// -----------------------------------------------------------------------

	/** Register a key actor so the subsystem can drive it. */
	UFUNCTION(BlueprintCallable, Category = "Vision")
	void RegisterKeyActor(int32 MidiNote, APianoKeyActor* Actor);

	/** Where the roll starts, where it leaves the screen, and its left edge. World units. */
	void SetRollView(float KeyZ, float TopZ, float LeftX);
	FVector GetRollPoint(float Seconds) const;

	/** Called by PianoManager to supply materials and the class to spawn note bars. */
	void SetNoteBarMaterial(UMaterialInterface* InMaterial);
	void SetFallingNoteClass(TSubclassOf<AFallingNoteActor> InClass);

	UFUNCTION(BlueprintCallable, Category = "Vision")
	void SetMode(EVisionMode NewMode);

	UFUNCTION(BlueprintPure, Category = "Vision")
	EVisionMode GetMode() const { return CurrentMode; }

	/** One second of the roll in cm. Notes, beat lines and measure numbers all use it. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Vision")
	float NoteBarSpeed = 260.f;

	/** Moves the roll to the present. PianoManager calls this once per frame before drawing. */
	void UpdateRoll();

	/** A beat or bar line that is on screen, in seconds from the keyboard upward. */
	struct FRollLine { float Seconds; bool bBar; int32 Number; };
	void GetRollLines(TArray<FRollLine>& Out) const;

	/** Left hand blue, right hand green, one colour per pitch when the hand is unknown. */
	FLinearColor GetHandColor(int32 MidiNote, int32 Hand) const;
	FPianoPreferences Look;
	FPianoStudio Studio;
	void QueueSave();
	void ApplyVolume();
	void ButtonClick() { InterfaceFeedback(1); }
    void InterfaceFeedback(int32 Kind,int32 Mode=1);
	bool SaveStudio();
	bool SaveMidi(bool bRecordingSnapshot = false);
	FString SaveStatus, MidiStatus;
	bool bSavePending = false;
	void SetLoopPoint(bool bEnd);
    void SetLoopRange(double From,double To,bool bSnapToBars=true);
	void ToggleLoop();
	void ClearLoop();
	bool bLoop = false;
	bool IsWaiting() const { return bIsPlayingBack && !RequiredKeys.IsEmpty(); }
	FString PracticePrompt() const;
	double LoopStart() const;
	double LoopEnd() const;
	int32 Lowest = 108, Highest = 21;
	bool SustainDown() const { return bLivePedal || (CurrentMode == EVisionMode::Playback && bSongPedal); }
	double PulseBeat() const { return CurrentMode == EVisionMode::Playback ? CurrentBeat : LiveClock.At(LiveTime()); }
	struct FCaption { int32 Pitch; FVector Center; };
	void GetRollLabels(TArray<FCaption>& Out) const;
	void ApplyPreferences();
	bool bCinema = false;
	bool InRenderedScene() const { return bCinema && Look.Scene > 0; }
	bool bMatching = false;
	/** A panel with text fields is open, so the computer keyboard is not a piano. */
	bool bTyping = false;
	/** A panel or the PDF reader card is open. The computer piano stays quiet behind it. Set by the HUD every frame. */
	bool bPanelOpen = false;
    bool bSlateKeyboard = false;
	bool IsMatched() const { return !OriginalEvents.IsEmpty(); }
	FString MatchInput() const;
	void ApplyMatch(const FPerformanceMatch& Match);
	void ClearMatch();

	// -----------------------------------------------------------------------
	// Note events (called from MidiInputComponent or playback timer)
	// -----------------------------------------------------------------------

	UFUNCTION(BlueprintCallable, Category = "Vision")
	void HandleNoteOn(int32 MidiNote, int32 Velocity);

	UFUNCTION(BlueprintCallable, Category = "Vision")
	void HandleNoteOff(int32 MidiNote);

	/** Sustain (64), sostenuto (66) or soft (67) pedal from the live player. */
	void HandlePedal(int32 Controller, int32 Value);

	// -----------------------------------------------------------------------
	// Recording
	// -----------------------------------------------------------------------

	UFUNCTION(BlueprintCallable, Category = "Vision")
	void StartRecording();

	UFUNCTION(BlueprintCallable, Category = "Vision")
	void StopRecording();

	UFUNCTION(BlueprintPure, Category = "Vision")
	bool IsRecording() const { return bIsRecording; }

	UFUNCTION(BlueprintPure, Category = "Vision")
	const TArray<FRecordedEvent>& GetRecordingBuffer() const { return RecordingBuffer; }

	// -----------------------------------------------------------------------
	// Playback
	// -----------------------------------------------------------------------

	/** Load a performance (from recorder or MIDI parser) and prime the playback queue. */
	UFUNCTION(BlueprintCallable, Category = "Vision")
	void LoadRecording(const TArray<FRecordedEvent>& Events);

	/** Load the take that StopRecording just finished, with the tempo it was played at. */
	void LoadLastRecording();

	/** Play from the current position. A finished or stopped piece starts over. */
	UFUNCTION(BlueprintCallable, Category = "Vision")
	void StartPlayback();

	/** Silence the instrument and hold the picture. */
	UFUNCTION(BlueprintCallable, Category = "Vision")
	void PausePlayback();

	UFUNCTION(BlueprintCallable, Category = "Vision")
	void TogglePlayback();

	/** Move to a time in seconds, playing or not. */
	UFUNCTION(BlueprintCallable, Category = "Vision")
	void Seek(double Seconds);

	/** Hold playback while the timeline is dragged, then carry on if it was playing. */
	void BeginScrub();
	void EndScrub();
	bool WillResume() const { return bScrubbing && bResumeAfterScrub; }

	/** Leave playback and return to live mode. */
	UFUNCTION(BlueprintCallable, Category = "Vision")
	void StopPlayback();

	UFUNCTION(BlueprintPure, Category = "Vision")
	bool IsPlayingBack() const { return bIsPlayingBack; }
	bool HasFinished() const { return bFinished; }

	/** The sound of a video or audio file takes the place of the instrument. Live playing still sounds. */
	void SetMediaSound(bool bMedia);
	bool HasMediaSound() const { return bMediaSound; }
	/** Bring the picture to the media by so many seconds of music, a little every frame. */
	void FollowMedia(double Error, double DeltaTime);

	/** Affects file and take playback only. Live input always goes directly to Felt. */
	bool UsesML() const { return bUseML; }
	void SetMLPlayback(bool bEnabled);

	/** Who plays in ML mode, and how. A change of its settings is heard at the next beat without stopping. */
	FInterpreter Interpreter;
	/** How the piano sounds, in every mode. It never changes a note, its time, its strength or the pedal. */
	FPianoSounds Sounds;
	/** The file that the next score comes from, so that its pieces, markings and recordings can be found. */
	void SetSource(const FString& Path, int32 FirstPage, int32 Cut, bool bClock);
	/** Perform again with the current settings, away from the game thread. */
	void Reinterpret();
	bool IsInterpreting() const { return Preparing.IsValid() || bAskAgain; }
	/** The interpreter can play this music. Otherwise the plainer performer does. */
	bool HasInterpreter() const { return Study.get() != nullptr; }
	/** Seconds from the last change of a setting to the sound of it, and how long the work took. */
	double LastWait = 0., LastWork = 0.;
	/** Bar of the whole document that sounds now. */
	int32 GetSourcePage() const { return SourcePage; }
	int32 GetSourceCut() const { return SourceCut; }
	int32 GetSourceBar() const { return Interpreter.FirstBar + GetBarAt(CurrentBeat); }
	void SeekSourceBar(int32 Bar);
	/** Play some bars of the document and stop, or go round. End is exclusive. */
	void ReleaseLoop();
	void PlaySourceBars(int32 First, int32 End, bool bRepeat);
	/** Beats of a place in the document. */
	double SourceBeat(int32 Bar) const;

	/** Follow a recording of the music instead of the instrument. Seconds are those of the performance. */
	void FollowRecording(bool bFollow);
	bool IsFollowing() const { return bFollowing; }
	double FollowedPosition = 0.;
	void FollowTo(double Seconds);
	/** The player moved to another place while a recording leads. Read once by whoever plays it. */
	bool TakeFollowSeek() { const bool b = bFollowSeek; bFollowSeek = false; return b; }

	bool HasPerformance() const { return !ActivePlan.Events.IsEmpty(); }
	double GetPosition() const { return Position; }
	double GetDuration() const { return Duration; }

	/** Playback speed (1 is as written), or the beat of the roll in live mode. */
	void StepTempo(int32 Steps);
	void ResetTempo();
	float GetPlaybackRate() const { return PlaybackRate; }
	/** Quarter notes per minute right now, with the playback speed applied. */
	float GetCurrentTempo() const;
	void SetLiveTempo(float InBPM, int32 InBeatsPerMeasure);

	// -----------------------------------------------------------------------
	// Sheet music. Beats come from the score, seconds from this performance.
	// -----------------------------------------------------------------------

	bool ShowSheet() const { return bCinema || Look.bSheet; }
	enum ENoteView { Hidden, Faded, Printed };
	/** What the notes that are not sounding look like. */
	int32 NoteView() const { return Look.ScoreNotes; }
	/** A line crosses the page at the present beat. */
	bool ShowLine() const { return Look.bScoreLine; }
	/** The next way to show notes in both sheet views. */
	void CycleNoteView();
	/** How strongly the last marked attacks still light the whole page, 0 to 1. */
	float GetSurge() const;
	int32 GetSheetVelocity(int32 Index) const { return SheetSpan(Index).Velocity; }

	const std::vector<Performer::FSheetNote>& GetSheet() const { return PerformedSheet ? PerformedSheet->Notes : Page.Written.Sheet; }
	const std::vector<Performer::FBar>& GetBars() const { return Page.Written.Bars; }
	/** Everything the source prints, or null when the sheet was written down from a performance. */
	const Performer::FScore* GetPrinted() const { return Page.bPrinted ? &Page.Written : nullptr; }
	/** When a printed note sounds. Under a repeat, this is the latest time it was struck, or the first if it is still to come. */
	double GetSheetOn(int32 Index) const { return SheetSpan(Index).On; }
	double GetSheetOff(int32 Index) const { return SheetSpan(Index).Off; }
	/** 1 from the attack of a printed note on. It falls to 0 when a repeat goes back to play the note again. */
	float GetSheetKept(int32 Index) const;
	/** Changes on load and whenever the active performance changes. */
	int32 GetSheetRevision() const { return SheetRevision; }
	double BeatToTime(double Beat) const;
	/** Where playing begins so that everything from this beat on is struck: at a bar line, its grace notes and a melody that comes early too. */
	double StartOf(double Beat) const;
	double TimeToBeat(double Seconds) const;
	/** Zero-based printed bar at a beat of the performance. */
	int32 GetBarAt(double Beat) const;
	/** Where playback is on the page. Repeated bars are printed once and visited again. */
	struct FSheetPlace { int32 Bar = 0; double Beat = 0.; };
	FSheetPlace GetSheetPlace(double Seconds) const;
	/** Move to a printed beat, on the visit nearest to where playback is now. */
	void SeekSheet(double Beat);
	const std::vector<Performer::FVisit>& GetVisits() const { return Page.Visits; }

	// -----------------------------------------------------------------------
	// Score / sheet music
	// -----------------------------------------------------------------------

	/**
	 * Load a parsed score. Note matching is active while a score is loaded
	 * and CurrentMode == Live.
	 */
	UFUNCTION(BlueprintCallable, Category = "Vision")
	void LoadScore(const TArray<FNoteEvent>& Score, float InBPM);

	/** Load an imported file. Prepare both interpretations from the original source. */
	void LoadParsedScore(const FParsedScore& Score);

	UFUNCTION(BlueprintCallable, Category = "Vision")
	void ClearScore();

	UFUNCTION(BlueprintPure, Category = "Vision")
	float GetCurrentBeat() const { return CurrentBeat; }

	UFUNCTION(BlueprintPure, Category = "Vision")
	float GetBPM() const { return BPM; }

	// -----------------------------------------------------------------------
	// Utility
	// -----------------------------------------------------------------------

	UFUNCTION(BlueprintPure, Category = "Vision")
	APianoKeyActor* GetKeyActor(int32 MidiNote) const;

protected:
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;

	virtual void Tick(float DeltaTime);

private:
	// -----------------------------------------------------------------------
	// Internal helpers
	// -----------------------------------------------------------------------

	void ShowBar(FRollNote& Note, double Bottom, double Top, double Struck, double Released);
	void HideBar(FRollNote& Note);
	void ClearRoll();
	void EndLiveNote(int32 MidiNote);

	void KeyDown(int32 MidiNote, int32 Velocity, int32 Hand);
	void KeyUp(int32 MidiNote);
	void ReleaseKeys();

	/** Everything that follows from a new list of events: length, note bars, sheet times. */
	void PreparePlayback();
	void LoadTake(const TArray<FRecordedEvent>& Events, const std::vector<Performer::FBeatPoint>& Clock);
	void BuildSheet(const TArray<FNoteEvent>& Notes, bool bKeyKnown);
	/** Find the order in which the printed bars are played, and the notes that are heard. */
	void FollowRepeats();
	int32 GetVisitAt(double Beat) const;
	/** Put a finished performance in the place of the active one, which goes back into it. */
	void Exchange(FPreparedPlayback& Next);
	/** Give up the performance that was joined together while playing for the one it leads into. */
	void UseClean();
	void NextTake();
	void CheckInterpretation();
	void Install(struct FInterpretationResult&& Done);
	void StartInterpreting();
	void InterpretScore(const TArray<FRecordedEvent>& Midi, const std::vector<Performer::FBeatPoint>& Clock);

	/** Bring keys and counters to a position without playing what lies between. */
	void JumpTo(double Seconds);
	/** Start the instrument at the current position. */
	void StartAudio(double Lead, double PreviousTime = -1);
	void SendAhead();
	void AdvancePlayback(double Song);
	void ShowPlaybackBars();
	double RollPosition() const;
	double RollEndTime = 0.;
	void ShowLiveBars();
	void ResetLiveClock();
	double LiveTime() const;

	void BuildPlans(const TArray<FRecordedEvent>& Midi, const std::vector<Performer::FBeatPoint>& Clock);
	void AdvanceScore(float DeltaTime);

	bool TryMatchScoreNote(int32 MidiNote) const;

	// -----------------------------------------------------------------------
	// Data
	// -----------------------------------------------------------------------

	TMap<int32, TObjectPtr<APianoKeyActor>>    KeyActors;
	TArray<TWeakObjectPtr<AFallingNoteActor>>  SpareBars;

	TObjectPtr<UMaterialInterface>             NoteBarMaterial;
	TSubclassOf<AFallingNoteActor>             FallingNoteClass;

	EVisionMode CurrentMode = EVisionMode::Live;

	double SaveAt = 0., CheckpointAt = 0.;
	FString TakePath;
	int32 CheckpointCount = 0;
	double LoopA = -1., LoopB = -1.;
	bool bLivePedal = false, bSongPedal = false;
	TSet<int32> RequiredKeys;
	int32 ActivePractice = 0;
	double PracticeLimit(double Song);
	int32 PlaybackVelocity(const FRecordedEvent& Event) const;
	// Recording
	TSet<int32> InterfaceHeld;
    double LastInterfaceNote=-1e6;
    bool              bIsRecording         = false;
	/** Seconds to beats while recording, so a take keeps its bars. */
	std::vector<Performer::FBeatPoint> RecordingClock;
	TArray<FRecordedEvent> RecordingBuffer;

	// Playback
	bool              bIsPlayingBack        = false;
	bool              bFinished             = false;
	bool              bUseML                = false;
	bool              bExplicitMode         = false;
	bool              bScrubbing            = false;
	bool              bResumeAfterScrub     = false;
	/** Seconds into the piece at normal speed. Slightly negative during the count-in. */
	double            Position              = 0.;
	double            Duration              = 0.;
	/** Playback never shows anything before this, which hides the wait for the instrument. */
	double            PositionFloor         = 0.;
	float             PlaybackRate          = 1.f;
	/** Wall clock to song time. A tempo change adds a point just past what was already sent. */
	FRollClock        PlaybackClock;
	double            HostStart             = 0.;
	double            SentUntil             = 0.;
	int32             PlaybackEventIndex    = 0;
	/** The instrument gets its events early and places them on its own clock. */
	int32             SentEventIndex        = 0;
	bool bMidiSource = false;
	FPlaybackPlan ActivePlan;
	/** The performance that is not selected, Straight or ML. */
	FPreparedPlayback Alternate;
	/** The latest interpretation from beginning to end, while a joined one is still playing. */
	TSharedPtr<FPreparedPlayback> Clean;
	Interpretation::FAnalysisPtr Study;
	TSharedPtr<const FPlayedPage> Shared;           // the score for work on other threads
	TSharedPtr<const TArray<FRecordedEvent>> SharedMidi;
	std::vector<Performer::FBeatPoint> SourceClock;
	TFuture<struct FInterpretationResult> Preparing;
	double StopBeat = -1.;
	int32 PreparingFor = 0, Generation = 0;
	bool bAskAgain = false;
	double AskedAt = 0., JoinMargin = .12;
	bool bFollowing = false, bFollowSeek = false, bMediaSound = false;
	TMap<int32, int32> Tone;
	void SendTone();
	void TellSound();
	bool bToneOpen = true;
	bool bSourceClock = false;
	int32 SourcePage = 0, SourceCut = 0;
	FString SourcePath;
	TArray<FRecordedEvent> OriginalEvents;
	std::vector<Performer::FBeatPoint> OriginalClock;
	/** The page, and what is heard when its repeats and tremolos are played out. */
	FPlayedPage Page;
	TArray<double> VisitOn;                   // first attack of each visit
	TArray<FPageBurst> Bursts;                // marked attacks, by time
	TSharedPtr<const FPerformedSheet> PerformedSheet;
	TMap<int32, int32> RollStrokes;
	/** Several parts may be holding the same physical key. */
	struct FHold { int32 Count = 0, Velocity = 0, Hand = -1; };
	TMap<int32, FHold> PlaybackHolds;

	// Roll
	TArray<FRollNote> PlaybackRoll;           // by start
	TArray<double>    PlaybackRollEnds;       // latest end up to each note
	TSet<int32>       ShownNotes;
	TArray<FRollNote> LiveRoll;
	double            LiveStart             = 0.;
	/** Live seconds to beats. */
	FRollClock        LiveClock;
	int32             LiveBeatsPerMeasure   = 4;
	float             LiveBPM               = 120.f;
	float             LiveBPMDefault        = 120.f;
	float             RollKeyZ              = 110.f;
	float             RollTopZ              = 700.f;
	float             RollLeftX             = -600.f;

	// Sheet
	TArray<FSheetSpan> SheetSpans;            // of every printed note in turn, by time
	TArray<int32>     SheetFirst;             // where the spans of a note begin
	const FSheetSpan& SheetSpan(int32 Index) const;
	int32             SheetRevision         = 0;

	// Score
	TArray<FNoteEvent> LoadedScore;
	float             BPM                  = 120.f;
	float             CurrentBeat          = 0.f;
	/** Index of the next expected note in LoadedScore for matching. */
	int32             ScoreMatchIndex      = 0;

	// Tick handle registered with FTSTicker (game-instance subsystems have no native tick)
	FTSTicker::FDelegateHandle TickHandle;
	bool TickInternal(float DeltaTime);
};
