#pragma once

#include "CoreMinimal.h"
#include "Blueprint/UserWidget.h"
#include "Components/Button.h"
#include "Components/ComboBoxString.h"
#include "Components/Slider.h"
#include "Parsing/ScoreSection.h"
#include "UI/VisionActions.h"
#include "VisionTypes.h"
#include "PianoPreferences.h"
#include "MainMenuWidget.generated.h"

class UTextBlock;
class USheetMusicWidget;
class UNoteManagerSubsystem;
class URecitalSettings;
class URecitalSections;
class UMediaPlayer;
class UMediaTexture;
class UNativeWidgetHost;
class FLacquerInput;
namespace Lacquer { struct FKitOptions; }

/** How a short message under the transport reads. Each has its own icon and wording, not only a colour. */
enum class EVisionToast : uint8 { Info, Success, Warning, Error };

/** A local video or sound file that goes along with the performance. */
USTRUCT()
struct FMediaClip
{
	GENERATED_BODY()
	UPROPERTY(Transient) TObjectPtr<UMediaPlayer> Player;
	UPROPERTY(Transient) TObjectPtr<class UMediaSoundComponent> Sound;
	FString Path;
	/** It is a performance of this piece and its seconds are those of the notes. Anything else goes round. */
	bool bMatched = false;
	/** The sound component was started. It may call itself idle while it is silent. */
	bool bSounding = false;
	/** Its clock has moved since it was opened. Windows never starts a file that is told to seek before that. */
	bool bAwake = false;
	/** Counts what was opened, so that a conversion that comes too late is dropped. */
	int32 Job = 0;
	double LastSeek = -1., LastTime = -1.;
	/** The place the player last reported and since when, to notice a file that no longer plays. */
	double Seen = -1., SeenAt = 0.;
};

UCLASS()
class UPianoDevicePicker : public UComboBoxString
{
	GENERATED_BODY()
public:
	explicit UPianoDevicePicker(const FObjectInitializer& Initializer);
};

/** Buttons that leave the keyboard alone, so Space always means play or pause. */
UCLASS()
class UPianoButton : public UButton
{
	GENERATED_BODY()
public:
	UPianoButton() { InitIsFocusable(false); }
	virtual void PostInitProperties() override
	{
		Super::PostInitProperties();
		if (!IsTemplate()) OnPressed.AddUniqueDynamic(this, &UPianoButton::ClickSound);
	}
	UFUNCTION() void ClickSound();
};

UCLASS()
class UPianoSlider : public USlider
{
	GENERATED_BODY()
public:
	UPianoSlider() { IsFocusable = false; }
};

/**
 * Overlay HUD widget. The entire UI is built in C++ (see RebuildWidget /
 * BuildUI) so it does NOT depend on any Blueprint widget tree or named slots.
 * It can be instantiated directly from UMainMenuWidget::StaticClass().
 *
 * The top row holds the mode, recording, import and MIDI device. The transport under it
 * has play and pause, the timeline, tempo and the sheet music switches.
 */
UCLASS()
class VISION_API UMainMenuWidget : public UUserWidget
{
	GENERATED_BODY()

public:
	virtual void NativeConstruct() override;
	virtual void NativeDestruct() override;
	void ChooseMedia(bool bMatch);
	void RemoveMedia();
	void OpenMedia(const FString& Path, bool bMatch);
	void ToggleCinema();
	void ToggleSettings();
	/** Who plays in ML mode, and how. The music goes on while it is open. */
	void ShowInterpretation(bool bShow, int32 Tab = -1);
	/** How the piano, the room and the recording sound. */
	void ShowSound(bool bShow);
	/** Hear the chosen sound (0), Neutral (1) or the original recording (2) at the same place and equally loud. -1 goes to the next. */
	void CompareSound(int32 Side = -1);
	int32 SoundSide() const;
	/** The recording of this music that can be compared, or empty. */
	FString Original() const;
	/** Play the original recording at this place in the music, with the score following it. Again to stop. */
	void HearRecording(const FString& Id);
	bool IsHearing(const FString& Id) const { return Hearing == Id; }
	/** Show the panel that marks off virtual sheets and lists the saved ones. */
	void ShowSections(bool bShow, bool bUseLoaded = true);
	/** Pick a file. Scores open the import form; studio takes may open directly. */
	void ChooseScore(bool bSections, bool bTakes=false);
	/** Open a score. A PDF first asks which reader to use. */
	void ImportSection(const FScoreSection& Section);
	void CancelImport();
	void StartImport(const FScoreSection& Section);
	int32 QueuedCount() const { return ImportQueue.Num(); }
	bool IsImporting() const { return bImporting; }
	/** Confirm invalidating the current piece's cached accurate reader result. */
	void AskClockReset();
	/** What is open now, the bars its file has, and how many of them come before it. */
	FScoreSection Loaded;
	int32 LoadedBars = 0, LoadedCut = 0, LoadedNumber = 1;
	FString MediaStatus;
	/** What is heard with a video or audio file: 0 the file alone, 1 the file and the piano, 2 the piano alone. */
	int32 MediaMix = 0;
	float VideoOffset = 0.f;
	bool HasMedia() const { return !Film.Path.IsEmpty() || !Track.Path.IsEmpty(); }
	bool HasFilm() const { return !Film.Path.IsEmpty(); }
	virtual void NativeTick(const FGeometry& MyGeometry, float DeltaTime) override;
	virtual TSharedRef<SWidget> RebuildWidget() override;
	/** Do what a key of the table of actions does. Buttons that stand for an action call it too, so both give the same feedback. */
	void RunAction(Vision::EAction Action);
	/**
	 * A short message below the transport, above the sheet. Errors stay until they are clicked away.
	 * The rest fade after a few seconds. Hint follows the message, such as "Undo (Ctrl+Z)".
	 * A message with the same Topic as the newest one takes its place, so that seeking five times leaves one message.
	 */
	void Toast(const FString& Message, EVisionToast Kind = EVisionToast::Info, const FString& Hint = FString(), FName Topic = NAME_None);
	/** Keep the look as it is now, so that Ctrl+Z can bring it back for a short while. */
	void RememberLook(const FString& What);
	/** Apply a preset the same way from a key, a card or a row: remember the look before it, say so, and offer Undo. */
	void ApplyPreset(const FPianoPreferences& Settings, const FString& Name);
	/** The preset applied last, for "Undo changes" on the Presets page. */
	FPianoPreferences AppliedPreset;
	FString AppliedPresetName;

protected:
	// -----------------------------------------------------------------------
	// Widgets (constructed in C++, not bound from a Blueprint)
	// -----------------------------------------------------------------------

	UPROPERTY(Transient)
	TObjectPtr<UComboBoxString> DeviceComboBox;

	UPROPERTY(Transient)
	TObjectPtr<UButton> BtnLiveMode;

	UPROPERTY(Transient)
	TObjectPtr<UButton> BtnStartRecord;

	/** The middle of the Live, Playback and Record control. */
	UPROPERTY(Transient)
	TObjectPtr<UButton> BtnPlaybackMode;

	/** Look for a MIDI piano again, shown while none is connected. */
	UPROPERTY(Transient)
	TObjectPtr<UButton> BtnRescan;

	UPROPERTY(Transient)
	TObjectPtr<UButton> BtnPlayPause;

	UPROPERTY(Transient)
	TObjectPtr<UTextBlock> TxtPlayPause;

	UPROPERTY(Transient)
	TObjectPtr<USlider> Timeline;

	UPROPERTY(Transient)
	TObjectPtr<UTextBlock> TxtTime;

	UPROPERTY(Transient)
	TObjectPtr<UTextBlock> TxtBar;

	UPROPERTY(Transient)
	TObjectPtr<UButton> BtnSlower;

	UPROPERTY(Transient)
	TObjectPtr<UButton> BtnTempo;

	UPROPERTY(Transient)
	TObjectPtr<UTextBlock> TxtTempo;

	/** Under the speed: the tempo that comes out of it. */
	UPROPERTY(Transient)
	TObjectPtr<UTextBlock> TxtTempoDetail;

	/** The words on the loop, sheet and note display switches. */
	UPROPERTY(Transient)
	TObjectPtr<UTextBlock> TxtLoopName;
	UPROPERTY(Transient)
	TObjectPtr<UTextBlock> TxtSheetName;
	UPROPERTY(Transient)
	TObjectPtr<UTextBlock> TxtRevealName;

	UPROPERTY(Transient)
	TObjectPtr<UButton> BtnFaster;

	UPROPERTY(Transient)
	TObjectPtr<UButton> BtnStraight;

	UPROPERTY(Transient)
	TObjectPtr<UButton> BtnML;

	UPROPERTY(Transient)
	TObjectPtr<UButton> BtnSheet;

	UPROPERTY(Transient)
	TObjectPtr<UTextBlock> TxtSheet;

	UPROPERTY(Transient)
	TObjectPtr<UButton> BtnReveal;

	UPROPERTY(Transient)
	TObjectPtr<UTextBlock> TxtReveal;

	UPROPERTY(Transient)
	TObjectPtr<UButton> BtnImportScore;

	/** The toast area: up to three messages, newest first. */
	UPROPERTY(Transient)
	TObjectPtr<class UVerticalBox> ToastList;
	UPROPERTY(Transient)
	TArray<TObjectPtr<UButton>> ToastRows;
	UPROPERTY(Transient)
	TArray<TObjectPtr<UTextBlock>> ToastIcons;
	UPROPERTY(Transient)
	TArray<TObjectPtr<UTextBlock>> ToastTexts;

	/** What is heard: the Felt piano, a recording, or nothing. */
	UPROPERTY(Transient)
	TObjectPtr<UTextBlock> TxtSound;

	/** Recording, loop, practice and media state, beside the title and never in its place. */
	enum { BadgeRecord, BadgeLoop, BadgePractice, BadgeMedia, NumBadges };
	UPROPERTY(Transient)
	TArray<TObjectPtr<class UBorder>> Badges;
	UPROPERTY(Transient)
	TArray<TObjectPtr<UTextBlock>> BadgeTexts;
	void SetBadge(int32 Which, const FString& Words, FLinearColor Tint, const FString& Tip = FString());

	/** The names beside the header icons. They fold away when the window is too narrow for them. */
	UPROPERTY(Transient)
	TArray<TObjectPtr<UTextBlock>> ToolNames;
	bool bToolNames = true;
	/** The Text and UI size last given to Slate. */
	float AppliedScale = 1.f;
	float FullHeaderWidth = 0.f;
	UPROPERTY(Transient)
	TObjectPtr<UWidget> HeaderRow;

	UPROPERTY(Transient)
	TObjectPtr<UTextBlock> TxtDeviceStatus;

	/** Under the transport while a piece is up. */
	UPROPERTY(Transient)
	TObjectPtr<USheetMusicWidget> SheetMusic;

	// -----------------------------------------------------------------------
	// Button handlers
	// -----------------------------------------------------------------------

	UFUNCTION()
	void OnDeviceSelectionChanged(FString SelectedItem, ESelectInfo::Type SelectionType);

	UFUNCTION()
	void OnLiveModeClicked();

	UFUNCTION()
	void OnStartRecordClicked();

	UFUNCTION()
	void OnStopRecordClicked();

	UFUNCTION()
	void OnPlaybackModeClicked();

	UFUNCTION()
	void OnRescanClicked();

	UFUNCTION()
	void OnRecordClicked();

	UFUNCTION()
	void OnPlayPauseClicked();

	UFUNCTION()
	void OnTimelineGrabbed();

	UFUNCTION()
	void OnTimelineReleased();

	UFUNCTION()
	void OnTimelineMoved(float Value);

	UFUNCTION()
	void OnSlowerClicked();

	UFUNCTION()
	void OnTempoClicked();

	UFUNCTION()
	void OnFasterClicked();

	UFUNCTION()
	void OnStraightClicked();

	UFUNCTION()
	void OnMLClicked();

	UFUNCTION()
	void OnSheetClicked();

	UFUNCTION()
	void OnRevealClicked();

	UFUNCTION()
	void OnImportScoreClicked();
	void ImportScore(const FString& Path);
	UFUNCTION() void OnSectionsClicked();

private:
	UFUNCTION() void OnCinemaClicked();
	UFUNCTION() void OnSaveClicked();
	UFUNCTION() void OnPresetsClicked();
	UFUNCTION() void OnShortcutsClicked();
	UFUNCTION() void OnLoopClicked();
#if !UE_BUILD_SHIPPING
	void ProbeControls();
    void ProbeLacquerTransport();
    bool bProbeLacquerRan=false;
    void ProbeKit(bool bBar);
	/** Chooses, changes, saves, renames and deletes sounds, and looks for them again after a restart. */
	void ProbeSounds();
	/** Writes every line of the sheet as the game draws it to -ProbeSheet=folder, then quits. */
	void ProbeSheet(const FString& Folder);
	void ProbeSwitching();
	void ProbeBook();
#endif
	UPROPERTY(Transient) TObjectPtr<UButton> BtnSave;
	UPROPERTY(Transient) TObjectPtr<UButton> BtnPresets;
	UPROPERTY(Transient) TObjectPtr<UButton> BtnKeys;
	UPROPERTY(Transient) TObjectPtr<UButton> BtnLoop;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> TxtLoop;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> TxtPiece;
	struct FToast { FString Message, Hint; EVisionToast Kind = EVisionToast::Info; double Born = 0.; FName Topic; };
	void BuildToasts(class UCanvasPanel* Root);
	/** "bar 12", or nothing when the piece has no bars. */
	FString BarText(const UNoteManagerSubsystem& NM, double Seconds) const;
	/** The name of the note display now on the screen, in the words of the glossary. */
	static FString NoteViewName(const UNoteManagerSubsystem& NM);
	TArray<FToast> Toasts;
	/** Which toast each row shows, and the kind it was last drawn as. */
	int32 ToastShown[3] = {-1, -1, -1};
	EVisionToast ToastDrawn[3] = {EVisionToast::Info, EVisionToast::Info, EVisionToast::Info};
	void UpdateToasts(const UNoteManagerSubsystem& NM);
	/** Info and success go away, warnings and errors stay. Used when playback starts, for a clean frame. */
	void ClearPassingToasts();
	void DismissToast(int32 Row);
	/** Runs the daily check, tells about a new version or a finished extra, and redraws the page that shows them. */
	void UpdateRelease(class UNoteManagerSubsystem& NM);
public:
	/** "Update and restart". Waits for the download, saves, then closes Vision for the launcher. */
	void UpdateAndRestart();
	/** Opens Settings on a page. The numbers are in RecitalSettings.h. */
	void OpenPage(int32 Index);
private:
	double ReleaseDrawn = 0.;
	UFUNCTION() void OnToast0Clicked();
	UFUNCTION() void OnToast1Clicked();
	UFUNCTION() void OnToast2Clicked();
	/** The look before the last preset or reset, and until when Ctrl+Z brings it back. */
	FPianoPreferences LookBefore;
	double UndoUntil = 0.;
	FString UndoWhat;
	UFUNCTION() void OnSettingsClicked();
	/** Put a file in a clip. An empty path takes out what is there. */
	void OpenClip(FMediaClip& Clip, const FString& Path, bool bMatched);
	void SyncMedia(UNoteManagerSubsystem& NM);
	/** Keep one clip with the music. True while its sound is what is heard. */
	bool SyncClip(UNoteManagerSubsystem& NM, FMediaClip& Clip, bool bVoice);
	static bool IsVideo(const FString& Path);
	/** The media player knows AAC, M4A, WAV and WMA. Any other sound file is written out as WAV with FFmpeg first. */
	static bool IsPlainSound(const FString& Path);
	static FString Convert(const FString& Path);
	void StartClip(FMediaClip& Clip, const FString& File);
	FString MediaName() const;
	void UpdateCinema(UNoteManagerSubsystem& NM, const FGeometry& Geometry);
	/** Reads every key through the table of actions, so one rule decides whether a key is live. */
	void PollActions(UNoteManagerSubsystem& NM, const APlayerController& Player);
	uint32 ActionState(const UNoteManagerSubsystem& NM) const;
	uint32 OpenPanels() const;
	class APianoManager* GetStage();
	TWeakObjectPtr<class APianoManager> Stage;

	UPROPERTY(Transient) TObjectPtr<UWidget> Header;
	UPROPERTY(Transient) TObjectPtr<UWidget> Transport;
	UPROPERTY(Transient) TObjectPtr<UButton> BtnCinema;
	UPROPERTY(Transient) TObjectPtr<UButton> BtnSettings;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> TxtCinema;
	UPROPERTY(Transient) TObjectPtr<URecitalSettings> Preferences;
	UPROPERTY(Transient) TObjectPtr<URecitalSections> Sections;
	UPROPERTY(Transient) TObjectPtr<class UPdfReaderCard> ReaderCard;
	UPROPERTY(Transient) TObjectPtr<UButton> BtnSections;
	UFUNCTION() void OnInterpretationClicked();
	UFUNCTION() void OnSoundClicked();
	void SyncRecording(UNoteManagerSubsystem& NM);
	void StopHearing();
	UPROPERTY(Transient) TObjectPtr<UButton> BtnInterpretation;
	UPROPERTY(Transient) TObjectPtr<class URecitalInterpretation> Interpretation;
	UPROPERTY(Transient) TObjectPtr<UButton> BtnSound;
	UPROPERTY(Transient) TObjectPtr<class URecitalSound> SoundPanel;
	UPROPERTY(Transient) TObjectPtr<UMediaPlayer> Reference;
	UPROPERTY(Transient) TObjectPtr<class UMediaSoundComponent> ReferenceSound;
	FString Hearing;
	double HearFrom = -1., HearSince = 0.;
	bool bWasTyping = false;
	struct FReadyScore
	{
		FScoreSection Section;
		TSharedPtr<const struct FParsedScore> Score;
	};
	TArray<FScoreSection> ImportQueue;
	TArray<FReadyScore> ReadyScores;
	FScoreSection Reading;
	bool bBackgroundRead = false;
	void BeginReading(const FScoreSection& Section, bool bBackground);
	void OpenParsed(const FScoreSection& Section, const struct FParsedScore& Score);
	void OpenReady(const TSharedPtr<const struct FParsedScore>& Score);
	bool bImporting = false;
	TSharedPtr<TAtomic<bool>> ImportCancel;
	void PauseForPicker();
	/** The picture, and a sound file that takes the place of the picture's own sound. */
	UPROPERTY(Transient) FMediaClip Film;
	UPROPERTY(Transient) FMediaClip Track;
	UPROPERTY(Transient) TObjectPtr<UMediaTexture> Frames;
	FVector2D LastMouse = FVector2D::ZeroVector;
	double LastMotion = 0.;
	bool bCursorHidden = false;
	/** The hint about bringing the hidden controls back has been shown this session. */
	bool bHideExplained = false;

	/** What to do first, in live mode with nothing open: connect a piano, open a score, or play the computer keys. */
	void BuildEmptyState(class UCanvasPanel* Root);
	void UpdateEmptyState(UNoteManagerSubsystem& NM);
	bool IsReaderBusy() const;
	UFUNCTION() void OnEmptyKeysClicked();
	UPROPERTY(Transient) TObjectPtr<UWidget> EmptyCard;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> TxtEmptyPiano;
	UPROPERTY(Transient) TObjectPtr<UButton> BtnEmptyOpen;
	UPROPERTY(Transient) TObjectPtr<UButton> BtnEmptyKeys;
	UPROPERTY(Transient) TObjectPtr<UWidget> KeyMap;
	UPROPERTY(Transient) TObjectPtr<UWidget> KeyMapRow;
	/** A note was played live this session, so the card has done its work. */
	/** -ProbeEmpty shows the card in an offscreen render, for a screenshot. */
	bool bProbeEmpty = false;
	/** In the transport when there is nothing to play, in place of a disabled play button and 0:00 / 0:00. */
	UPROPERTY(Transient) TObjectPtr<UTextBlock> TxtNothingToPlay;
	/** A part of the interface that slides and fades. It is Visible from the moment it opens and stops taking clicks when it closes. */
	struct FPart { TWeakObjectPtr<UWidget> Widget; FVector2D Away; float Shown = 0.f; bool bOpen = false; };
	TArray<FPart> Parts;
	void AddPart(UWidget* Widget, const FVector2D& Away, bool bOpen);
	void SetOpen(UWidget* Widget, bool bOpen);
	bool IsOpen(const UWidget* Widget) const;
	void Animate(const UNoteManagerSubsystem& NM, float DeltaTime);
	struct FLively { TWeakObjectPtr<UButton> Button; float Hover = 0.f, Press = 0.f; };
	TArray<FLively> Lively;
	/** The organ pipes beside the name. Each one answers to a fifth of the keyboard. */
	UPROPERTY(Transient) TArray<TObjectPtr<UWidget>> Pipes;
	float PipeLevel[5] = {};
	TWeakObjectPtr<class UGameViewportClient> SuppressedViewport;
	void SuppressPracticeView(bool bSuppress);
	int32 MediaJob = 0;
	/** Builds the whole HUD widget tree in C++. */
	void BuildUI();
    friend class FLacquerInput;
    TSharedPtr<FLacquerInput> LacquerInput;
    void InstallLacquerInput();
    void RemoveLacquerInput();
    bool bLacquer=false;
    int32 LacquerTier=-1;
    UPROPERTY(Transient) TObjectPtr<UNativeWidgetHost> LacquerHost;
    TSharedPtr<Lacquer::FKitOptions> LacquerOptions;
    void BuildLacquerBar(class UCanvasPanel* Root);
    void UpdateLacquerBar(float Width);
    float BarHeight() const;
    bool bKitOverlay=false;
	void UpdateTransport(UNoteManagerSubsystem& NM);
	/** True while the user holds the timeline, so that updates do not fight the mouse. */
	bool bGrabbed = false;
	bool bWasPlaying = false;
	int32 SelectedPerformance = -1;
	/** The mode segment drawn as chosen: 0 live, 1 playback, 2 recording. */
	int32 SelectedMode = -1;
	/** Fill the chosen segment of a choice-of-one control. */
	static void SelectSegment(UButton* Button, bool bActive);
	/** A switch that is on is filled and edged, not only tinted. */
	static void SetToggled(UButton* Button, UTextBlock* Mark, bool bOn);
	int32 ShownToggles = -1;
	/** Creates a styled button with a text label and returns it. */
	UButton* MakeButton(const FString& Label, UTextBlock** OutLabel = nullptr);

	void PopulateDeviceList();
	UNoteManagerSubsystem* GetNoteManager() const;
	class UMidiInputComponent* GetMidiComponent() const;
};
