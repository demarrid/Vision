#include "UI/MainMenuWidget.h"
#include "Components/NativeWidgetHost.h"

#include "Actors/PianoKeyActor.h"
#include "Async/Async.h"
#include "Misc/SecureHash.h"
#include "Components/TextBlock.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "Framework/Application/SlateApplication.h"
#include "GameFramework/PlayerController.h"
#include "MediaPlayer.h"
#include "MediaSoundComponent.h"
#include "MediaTexture.h"
#include "Subsystems/NoteManagerSubsystem.h"
#include "UI/RecitalSections.h"
#include "UI/RecitalInterpretation.h"
#include "UI/RecitalSound.h"
#include "UI/PdfReaderCard.h"
#include "UI/RecitalSettings.h"
#include "UI/RecitalWidgets.h"
#include "UI/SheetMusicWidget.h"
#include "VisionDialogs.h"
#include "VisionPaths.h"

#if PLATFORM_WINDOWS
#include "Windows/AllowWindowsPlatformTypes.h"
#include <commdlg.h>
#include "Windows/HideWindowsPlatformTypes.h"
#endif

// Keep key actors and the transport ticking without rendering the hidden
// practice world. Restore only a viewport we disabled ourselves.
void UMainMenuWidget::SuppressPracticeView(bool bSuppress)
{
	if (!bSuppress)
	{
		if (auto* View = SuppressedViewport.Get()) View->bDisableWorldRendering = false;
		SuppressedViewport.Reset();
	}
	else if (!SuppressedViewport.IsValid() && GetWorld())
	{
		if (auto* View = GetWorld()->GetGameViewport(); View && !View->bDisableWorldRendering)
		{
			SuppressedViewport = View;
			View->bDisableWorldRendering = true;
		}
	}
}

void UMainMenuWidget::AddPart(UWidget* Widget, const FVector2D& Away, bool bOpen)
{
	Parts.Add({Widget, Away, bOpen ? 1.f : 0.f, bOpen});
	Widget->SetVisibility(bOpen ? ESlateVisibility::Visible : ESlateVisibility::Collapsed);
}

bool UMainMenuWidget::IsOpen(const UWidget* Widget) const
{
	const auto* Part = Parts.FindByPredicate([Widget](const FPart& P) { return P.Widget == Widget; });
	return Part && Part->bOpen;
}

void UMainMenuWidget::SetOpen(UWidget* Widget, bool bOpen)
{
	auto* Part = Parts.FindByPredicate([Widget](const FPart& P) { return P.Widget == Widget; });
	if (!Part || Part->bOpen == bOpen) return;
	Part->bOpen = bOpen;
	if (bOpen) Widget->SetRenderOpacity(Part->Shown);
	Widget->SetVisibility(bOpen ? ESlateVisibility::Visible : ESlateVisibility::HitTestInvisible);
}

void UMainMenuWidget::Animate(const UNoteManagerSubsystem& NM, float DeltaTime)
{
	const bool bMove = NM.Studio.bMotion;
	Recital::Motion() = bMove;
	SheetMusic->bMotion = bMove;
	// A slow frame, such as one that opens a panel, does not eat the movement.
	const float Step = FMath::Min(DeltaTime, .034f);
	for (FPart& Part : Parts)
	{
		auto* Widget = Part.Widget.Get();
		const float Goal = Part.bOpen ? 1.f : 0.f;
		if (!Widget || (Part.Shown == Goal && (Part.bOpen || Widget->GetVisibility() == ESlateVisibility::Collapsed))) continue;
		Part.Shown = bMove ? FMath::FInterpConstantTo(Part.Shown, Goal, Step, Part.bOpen ? 4.5f : 6.f) : Goal;
		const float Rest = FMath::Cube(1.f - Part.Shown);
		// The score view covers everything, so it has nowhere to come from.
		const FVector2D Away = Widget == SheetMusic && NM.bCinema ? FVector2D::ZeroVector : Part.Away;
		Widget->SetRenderOpacity(1.f - Rest);
		Widget->SetRenderTranslation(Away * Rest);
		if (!Part.bOpen && Part.Shown <= 0.f) Widget->SetVisibility(ESlateVisibility::Collapsed);
	}
	for (FLively& One : Lively)
	{
		auto* Button = One.Button.Get();
		if (!Button) continue;
		const float Hover = Button->IsHovered() && Button->GetIsEnabled() ? 1.f : 0.f, Press = Button->IsPressed() ? 1.f : 0.f;
		if (One.Hover == Hover && One.Press == Press) continue;
		One.Hover = bMove ? FMath::FInterpConstantTo(One.Hover, Hover, Step, 9.f) : 0.f;
		One.Press = bMove ? FMath::FInterpConstantTo(One.Press, Press, Step, 16.f) : 0.f;
		const float Scale = 1.f + .07f * FMath::SmoothStep(0.f, 1.f, One.Hover) - .13f * FMath::SmoothStep(0.f, 1.f, One.Press);
		Button->SetRenderScale(FVector2D(Scale));
	}
	for (int32 I = 0; I < Pipes.Num(); ++I)
	{
		float Down = 0.f;
		for (int32 Key = 21 + I * 88 / 5; bMove && Key < 21 + (I + 1) * 88 / 5; ++Key)
			if (const auto* Actor = NM.GetKeyActor(Key)) Down += Actor->GetPressFraction();
		const float Goal = FMath::Min(1.f, Down * .6f), Was = PipeLevel[I];
		PipeLevel[I] = FMath::FInterpTo(Was, Goal, Step, Goal > Was ? 26.f : 6.f);
		if (FMath::Abs(PipeLevel[I] - Was) > .0005f) Pipes[I]->SetRenderScale(FVector2D(1., 1. + .45 * PipeLevel[I]));
	}
}

void UMainMenuWidget::NativeDestruct()
{
    RemoveLacquerInput();
	SuppressPracticeView(false);
	CancelImport();
	for (auto* Clip : {&Film, &Track})
	{
		++Clip->Job;
		Clip->bSounding = false;
		if (Clip->Sound) Clip->Sound->DestroyComponent();
		Clip->Sound = nullptr;
		if (Clip->Player) Clip->Player->Close();
	}
	StopHearing();
	if (ReferenceSound)
	{
		ReferenceSound->DestroyComponent();
		ReferenceSound = nullptr;
	}
	++MediaJob;
	if (auto* NM = GetNoteManager()) { NM->bMatching = false; NM->SetMediaSound(false); }
	if (bCursorHidden && GetOwningPlayer()) GetOwningPlayer()->CurrentMouseCursor = EMouseCursor::Default;
	Super::NativeDestruct();
}

void UMainMenuWidget::OnCinemaClicked() { ToggleCinema(); }
void UMainMenuWidget::OnInterpretationClicked() { ShowInterpretation(!IsOpen(Interpretation)); }

void UMainMenuWidget::ShowInterpretation(bool bShow, int32 Tab)
{
	if (bShow)
	{
		if (IsOpen(Preferences)) ToggleSettings();
		if (IsOpen(Sections)) ShowSections(false);
		ShowSound(false);
		if (Tab >= 0) Interpretation->Tab = Tab;
		SetOpen(Interpretation, true);
		Interpretation->Refresh();
	}
	else if (IsOpen(Interpretation))
	{
		SetOpen(Interpretation, false);
		if (auto* NM = GetNoteManager()) NM->bTyping = bWasTyping = false;
		FSlateApplication::Get().SetAllUserFocusToGameViewport();
	}
	LastMotion = FPlatformTime::Seconds();
}
void UMainMenuWidget::OnSettingsClicked() { ToggleSettings(); }
void UMainMenuWidget::OnSoundClicked() { ShowSound(!IsOpen(SoundPanel)); }

void UMainMenuWidget::ShowSound(bool bShow)
{
	if (bShow)
	{
		if (IsOpen(Preferences)) ToggleSettings();
		if (IsOpen(Sections)) ShowSections(false);
		ShowInterpretation(false);
		SoundPanel->Arrive();
		SetOpen(SoundPanel, true);
		SoundPanel->Refresh();
	}
	else if (IsOpen(SoundPanel))
	{
		SetOpen(SoundPanel, false);
		if (auto* NM = GetNoteManager()) NM->bTyping = bWasTyping = false;
		FSlateApplication::Get().SetAllUserFocusToGameViewport();
	}
	LastMotion = FPlatformTime::Seconds();
}

FString UMainMenuWidget::Original() const
{
	const auto* NM = GetNoteManager();
	if (!NM || !NM->HasPerformance()) return FString();
	FString Found;
	const auto* Chosen = NM->Sounds.Find(NM->Sounds.Current().Id);
	for (const auto& R : NM->Interpreter.Recordings)
	{
		if (!R.bHere || !R.Profile || R.Profile->Sound.empty()) continue;
		const int32 At = NM->GetSourceBar();
		if (At < R.First || At >= R.End) continue;
		// The recording that the sound was fitted to goes before any other.
		if (Chosen && !Chosen->Recording.IsEmpty() && FPaths::GetBaseFilename(R.File) == Chosen->Recording) return R.Id;
		if (Found.IsEmpty()) Found = R.Id;
	}
	return Found;
}

int32 UMainMenuWidget::SoundSide() const
{
	const auto* NM = GetNoteManager();
	return !Hearing.IsEmpty() ? 2 : NM && NM->Sounds.bNeutral ? 1 : 0;
}

void UMainMenuWidget::CompareSound(int32 Side)
{
	auto* NM = GetNoteManager();
	if (!NM || NM->IsRecording()) return;
	const int32 Now = SoundSide();
	const FString Id = Original();
	if (Side < 0) Side = (Now + 1) % (Id.IsEmpty() ? 2 : 3);
	if (Side == Now) return;
	if (Side == 2) { if (!Id.IsEmpty()) HearRecording(Id); return; }
	if (Now == 2)
	{
		// Back to the piano where the recording stands.
		HearRecording(FString(Hearing));
		NM->StartPlayback();
	}
	NM->Sounds.bNeutral = Side == 1;
}

void UMainMenuWidget::ToggleSettings()
{
	if (IsOpen(Preferences))
	{
		SetOpen(Preferences, false);
		if (auto* NM = GetNoteManager()) { NM->bTyping = false; NM->SaveStudio(); }
		FSlateApplication::Get().SetAllUserFocusToGameViewport();
	}
	else
	{
		ShowSections(false);
		SetOpen(Preferences, true);
		Preferences->Refresh();
	}
	LastMotion = FPlatformTime::Seconds();
}

void UMainMenuWidget::ToggleCinema()
{
	auto* NM = GetNoteManager();
	if (!NM || NM->IsRecording()) return;
	NM->bCinema = !NM->bCinema;
	if (NM->bCinema && NM->HasPerformance() && NM->GetMode() != EVisionMode::Playback) NM->Seek(0);
	LastMotion = FPlatformTime::Seconds();
}

void UMainMenuWidget::UpdateCinema(UNoteManagerSubsystem& NM, const FGeometry& Geometry)
{
	auto* Player = GetOwningPlayer();
	if (!Player) return;
#if !UE_BUILD_SHIPPING
	// Goes round this sound, Neutral and the recording while the music plays. The place may only move with the clock.
	static const bool bProbe = FParse::Param(FCommandLine::Get(), TEXT("RenderOffscreen")) && FParse::Param(FCommandLine::Get(), TEXT("ProbeCompare"));
	if (bProbe && NM.IsPlayingBack())
	{
		static double Next = 0., From = 0.;
		static int32 Turn = 0;
		const double Now = FPlatformTime::Seconds();
		if (!Next) Next = Now + 3.;
		if (Now >= Next && Turn < 7)
		{
			if (Turn % 2 == 0) { From = NM.GetPosition(); CompareSound(); Next = Now + 1.5; }
			else
			{
				UE_LOG(LogTemp, Display, TEXT("Sound compare %d: side %d, %.2f s before, %.2f s now, playing %d"), Turn / 2, SoundSide(), From, NM.GetPosition(), NM.IsPlayingBack());
				Next = Now + .3;
			}
			++Turn;
		}
	}
#endif
	// Only questions are modal. Reading itself runs alongside the current session.
	const bool bAsking = ReaderCard->IsAsking();
	if (bImporting) ReaderCard->SetVisibility(OpenPanels() == Vision::EPanel::None ?
		ESlateVisibility::SelfHitTestInvisible : ESlateVisibility::Collapsed);
	if (bAsking)
	{
		LastMotion = FPlatformTime::Seconds();
		if (Player->WasInputKeyJustPressed(EKeys::Enter)) ReaderCard->Confirm();
		else if (Player->WasInputKeyJustPressed(EKeys::Escape)) ReaderCard->Close();
	}
	if (IsOpen(Interpretation) && !IsOpen(Preferences) && !IsOpen(Sections))
	{
		Interpretation->Update();
		NM.bTyping = Interpretation->IsTyping();
		if (bWasTyping && !NM.bTyping) FSlateApplication::Get().SetAllUserFocusToGameViewport();
		bWasTyping = NM.bTyping;
	}
	if (IsOpen(SoundPanel) && !IsOpen(Preferences) && !IsOpen(Sections))
	{
		SoundPanel->Update();
		NM.bTyping = SoundPanel->IsTyping();
		if (bWasTyping && !NM.bTyping) FSlateApplication::Get().SetAllUserFocusToGameViewport();
		bWasTyping = NM.bTyping;
	}
	NM.bPanelOpen = bAsking || OpenPanels() != Vision::EPanel::None;
	if (!bAsking && !LacquerInput) PollActions(NM, *Player);
	BtnCinema->SetIsEnabled(!NM.IsRecording());
	const double Now = FPlatformTime::Seconds();
	const FVector2D Mouse = Geometry.AbsoluteToLocal(FSlateApplication::Get().GetCursorPos());
	if (!LastMouse.Equals(Mouse, 2.) || bGrabbed || IsOpen(Preferences) || IsOpen(Sections) || IsOpen(Interpretation) || IsOpen(SoundPanel))
	{
		LastMouse = Mouse;
		LastMotion = Now;
	}
	const bool Hide = NM.bCinema && !NM.IsWaiting() && (NM.HasPerformance() || NM.InRenderedScene()) && (Now - LastMotion > NM.Look.HideDelay ||
		(FParse::Param(FCommandLine::Get(), TEXT("RenderOffscreen")) && !IsOpen(Preferences) && !IsOpen(Sections) && !IsOpen(Interpretation) && !IsOpen(SoundPanel)));
	if(bKitOverlay){SetOpen(Header,false);SetOpen(Transport,false);}
    else if(bLacquer)SetOpen(LacquerHost,!Hide);
    else {SetOpen(Header, !Hide);SetOpen(Transport, !Hide);}
	if (Hide != bCursorHidden)
	{
		Player->CurrentMouseCursor = Hide ? EMouseCursor::None : EMouseCursor::Default;
		bCursorHidden = Hide;
		// The first time the controls leave, say how to bring them back. Once a session is enough.
		if (Hide && !bHideExplained && !FParse::Param(FCommandLine::Get(), TEXT("RenderOffscreen")))
		{
			bHideExplained = true;
			Toast(TEXT("Move the mouse to show the controls."), EVisionToast::Info, Vision::Hint(TEXT("Leave cinematic mode"), Vision::EAction::Close), TEXT("CinemaHint"));
		}
	}
	SuppressPracticeView(NM.bCinema);
	SheetMusic->UpdateScene(NM);
	SyncRecording(NM);
	SyncMedia(NM);
}

void UMainMenuWidget::HearRecording(const FString& Id)
{
	auto* NM = GetNoteManager();
	if (!NM || NM->IsRecording() || !GetOwningPlayer()) return;
	const bool bSame = Hearing == Id;
	NM->FollowRecording(false);
	StopHearing();
	if (bSame) return;
	const auto* Recording = NM->Interpreter.Find(Id);
	if (!Recording || !Recording->Profile || Recording->Profile->Sound.empty()) return;
	if (!Reference)
	{
		Reference = NewObject<UMediaPlayer>(this);
		Reference->PlayOnOpen = false;
		ReferenceSound = NewObject<UMediaSoundComponent>(GetOwningPlayer());
		ReferenceSound->SetAutoActivate(false);
		ReferenceSound->SetMediaPlayer(Reference);
		ReferenceSound->RegisterComponent();
		if (FParse::Param(FCommandLine::Get(), TEXT("RenderOffscreen"))) ReferenceSound->SetVolumeMultiplier(0);      // a test that nobody has to hear
	}
	if (!FPaths::FileExists(Recording->File) || !Reference->OpenFile(Recording->File))
	{
		NM->Interpreter.Problem = TEXT("This recording cannot be opened any more.");
		return;
	}
	// As loud as the piano plays the same notes, where that was measured.
	if (const auto* Known = NM->Sounds.OfRecording(Recording->File); Known && !FParse::Param(FCommandLine::Get(), TEXT("RenderOffscreen")))
		ReferenceSound->SetVolumeMultiplier(FMath::Pow(10.f, FMath::Clamp(Known->FeltLoudness - Known->RecordingLoudness, -24.f, 12.f) / 20.f));
	else if (!Known && !FParse::Param(FCommandLine::Get(), TEXT("RenderOffscreen"))) ReferenceSound->SetVolumeMultiplier(1.f);
	NM->FollowRecording(true);
	if (!NM->IsFollowing()) { StopHearing(); return; }
	Hearing = Id;
	HearFrom = 0;
	HearSince = FPlatformTime::Seconds();
	ReferenceSound->Start();
}

void UMainMenuWidget::StopHearing()
{
	Hearing.Reset();
	HearFrom = -1;
	if (ReferenceSound) ReferenceSound->Stop();
	if (Reference) Reference->Close();
}

void UMainMenuWidget::SyncRecording(UNoteManagerSubsystem& NM)
{
	if (Hearing.IsEmpty()) return;
	const auto* Recording = NM.Interpreter.Find(Hearing);
	if (!NM.IsFollowing() || !Recording || !Recording->Profile || Reference->HasError() || FPlatformTime::Seconds() - HearSince > 20 && !Reference->IsReady())
	{
		NM.FollowRecording(false);
		StopHearing();
		return;
	}
	if (!Reference->IsReady()) return;
	const auto& Sound = Recording->Profile->Sound;
	const auto Beat = [&](const auto& Place) { return NM.SourceBeat(Place.Bar) + Place.Beat; };
	if (HearFrom == 0 || NM.TakeFollowSeek())
	{
		// The same place in the sound, or the beginning when the pianist did not play this part.
		const double Now = NM.TimeToBeat(NM.GetPosition());
		HearFrom = Sound.front().Time;
		for (size_t i = 0; i + 1 < Sound.size(); ++i)
		{
			const double A = Beat(Sound[i]), B = Beat(Sound[i+1]);
			if (B > A && Now >= A - .01 && Now < B) { HearFrom = Sound[i].Time + (Now - A) / (B - A) * (Sound[i+1].Time - Sound[i].Time); break; }
		}
		HearFrom = FMath::Max(.001, HearFrom);
		Reference->Seek(FTimespan::FromSeconds(HearFrom));
		Reference->SetRate(1.f);
		HearSince = FPlatformTime::Seconds();
		return;
	}
	const double T = Reference->GetTime().GetTotalSeconds();
	// The decoder reports the old place for a moment after a jump.
	if (HearFrom > 0 && FMath::Abs(T - HearFrom) > 1 && FPlatformTime::Seconds() - HearSince < 2) return;
	HearFrom = -1;
	if (T > Sound.back().Time + .5 || (!Reference->IsPlaying() && FPlatformTime::Seconds() - HearSince > 2))
	{
		NM.FollowRecording(false);
		StopHearing();
		return;
	}
	auto After = std::upper_bound(Sound.begin(), Sound.end(), float(T), [](float Time, const auto& Place) { return Time < Place.Time; });
	if (After == Sound.begin()) return;
	const auto& Last = *(After - 1);
	double At = Beat(Last);
	if (After != Sound.end() && Beat(*After) > At && After->Time > Last.Time) At += (Beat(*After) - At) * (T - Last.Time) / (After->Time - Last.Time);
	NM.FollowTo(NM.BeatToTime(At));
}

void UMainMenuWidget::PauseForPicker()
{
	if (auto* NM = GetNoteManager()) NM->PausePlayback();
	for (auto* Clip : {&Film, &Track})
	{
		if (Clip->bSounding) Clip->Sound->Stop();
		Clip->bSounding = false;
		if (Clip->Player && Clip->Player->IsPlaying()) Clip->Player->Pause();
	}
}

void UMainMenuWidget::ChooseMedia(bool bMatch)
{
#if PLATFORM_WINDOWS
	PauseForPicker();
	OPENFILENAMEW Dialog{};
	Dialog.hwndOwner = static_cast<HWND>(const_cast<void*>(FSlateApplication::Get().FindBestParentWindowHandleForDialogs(nullptr)));
	wchar_t FilePath[4096] = {};
	Dialog.lStructSize = sizeof(Dialog);
	Dialog.lpstrFilter = bMatch
		? L"Performance (video or audio)\0*.mp4;*.mov;*.m4v;*.avi;*.wmv;*.wav;*.flac;*.m4a;*.mp3;*.ogg;*.aac\0"
		: L"Background (video or audio)\0*.mp4;*.mov;*.m4v;*.avi;*.wmv;*.wav;*.flac;*.m4a;*.mp3;*.ogg;*.aac\0";
	Dialog.lpstrFile = FilePath;
	Dialog.nMaxFile = UE_ARRAY_COUNT(FilePath);
	Dialog.Flags = OFN_PATHMUSTEXIST | OFN_FILEMUSTEXIST | OFN_NOCHANGEDIR;
	if (GetOpenFileNameW(&Dialog)) OpenMedia(FilePath, bMatch);
#else
	PauseForPicker();
	const FString Path = VisionDialogs::File(TEXT("Video or audio\0*.mp4;*.mov;*.m4v;*.wav;*.flac;*.m4a;*.mp3;*.ogg;*.aac\0"));
	if (!Path.IsEmpty()) OpenMedia(Path, bMatch);
#endif
}

void UMainMenuWidget::RemoveMedia()
{
	++MediaJob;
	if (auto* NM = GetNoteManager())
	{
		NM->bMatching = false;
		NM->ClearMatch();
	}
	OpenClip(Film, FString(), false);
	OpenClip(Track, FString(), false);
	MediaStatus.Reset();
}

void UMainMenuWidget::OpenMedia(const FString& Path, bool bMatch)
{
	auto* NM = GetNoteManager();
	if (!NM || NM->IsRecording()) return;
	if (!bMatch)
	{
		if (!NM->bCinema) ToggleCinema();
		NM->Look.Scene = 0;
		if (IsVideo(Path))
		{
			// The file chosen last is the one that is heard, unless the notes follow a recording.
			NM->Look.Room = 0;
			if (!Track.bMatched) OpenClip(Track, FString(), false);
			OpenClip(Film, Path, false);
		}
		else OpenClip(Track, Path, false);
		NM->QueueSave();
		return;
	}
	if (!NM->HasPerformance())
	{
		MediaStatus = TEXT("Import the matching score or record a take first.");
		Toast(MediaStatus, EVisionToast::Warning);
		return;
	}
	const int32 Job = ++MediaJob;
	const int32 Revision = NM->GetSheetRevision();
	NM->bMatching = true;
	MediaStatus = TEXT("Matching pitch and timing locally...");
	Toast(TEXT("Matching the recording to the notes..."), EVisionToast::Info, FString(), TEXT("Media"));
	Async(EAsyncExecution::Thread, [Weak = TWeakObjectPtr<UMainMenuWidget>(this), Job, Revision, Path, Input = NM->MatchInput()]()
	{
		auto Match = FPerformanceMatch::Analyse(Path, Input);
		AsyncTask(ENamedThreads::GameThread, [Weak, Job, Revision, Path, Result = MoveTemp(Match)]()
		{
			auto* Menu = Weak.Get();
			if (!Menu || Menu->MediaJob != Job) return;
			auto* Manager = Menu->GetNoteManager();
			if (!Manager) return;
			Manager->bMatching = false;
			if (Manager->GetSheetRevision() != Revision || Manager->IsRecording())
			{
				Menu->MediaStatus = TEXT("The take changed. Match again when ready.");
				Menu->Toast(Menu->MediaStatus, EVisionToast::Warning, FString(), TEXT("Media"));
				return;
			}
			if (!Result.Error.IsEmpty())
			{
				Menu->MediaStatus = Result.Error;
				Menu->Toast(Result.Error, EVisionToast::Error);
				return;
			}
			Manager->ApplyMatch(Result);
			if (!Manager->bCinema) Menu->ToggleCinema();
			const bool bVideo = IsVideo(Path);
			if (bVideo)
			{
				Manager->Look.Scene = Manager->Look.Room = 0;
				Menu->OpenClip(Menu->Track, FString(), false);
			}
			else if (Menu->Film.bMatched) Menu->OpenClip(Menu->Film, FString(), false);
			Menu->OpenClip(bVideo ? Menu->Film : Menu->Track, Path, true);
			if (Menu->HasMedia())
				Menu->MediaStatus = FString::Printf(TEXT("%d attacks matched  /  %s"), Result.Points.Num(), *FPaths::GetCleanFilename(Path).Left(40));
			Menu->Toast(Menu->MediaStatus, EVisionToast::Success, FString(), TEXT("Media"));
#if !UE_BUILD_SHIPPING
			if (FParse::Param(FCommandLine::Get(), TEXT("RenderOffscreen")) && FParse::Param(FCommandLine::Get(), TEXT("ProbePlayback")))
				Manager->StartPlayback();
#endif
		});
	});
}

bool UMainMenuWidget::IsVideo(const FString& Path)
{
	const FString Ext = FPaths::GetExtension(Path).ToLower();
	return Ext == TEXT("mp4") || Ext == TEXT("mov") || Ext == TEXT("m4v") || Ext == TEXT("avi") || Ext == TEXT("wmv");
}

FString UMainMenuWidget::MediaName() const
{
	return FPaths::GetCleanFilename(Track.Path.IsEmpty() ? Film.Path : Track.Path).Left(48);
}

void UMainMenuWidget::OpenClip(FMediaClip& Clip, const FString& Path, bool bMatched)
{
	const bool bFilm = &Clip == &Film;
	if (Clip.Sound) Clip.Sound->Stop();
	if (Clip.Player) Clip.Player->Close();
	Clip.bSounding = false;
	const int32 Job = ++Clip.Job;
	if (bFilm) SheetMusic->bShowFilm = false;
	Clip.LastSeek = Clip.LastTime = Clip.Seen = -1.;
	Clip.SeenAt = 0.;
	Clip.bAwake = false;
	Clip.Path = Path;
	Clip.bMatched = bMatched;
	if (Path.IsEmpty()) return;
	VideoOffset = 0;
	if (!Clip.Player)
	{
		Clip.Player = NewObject<UMediaPlayer>(this);
		Clip.Player->PlayOnOpen = false;
		if (bFilm)
		{
			Frames = NewObject<UMediaTexture>(this);
			Frames->NewStyleOutput = true;
			Frames->AutoClear = true;
			Frames->SetMediaPlayer(Clip.Player);
			Frames->UpdateResource();
			SheetMusic->Film.SetResourceObject(Frames);
			SheetMusic->Film.DrawAs = ESlateBrushDrawType::Image;
		}
	}
	MediaStatus = FPaths::GetCleanFilename(Path).Left(48);
	if (bFilm || IsPlainSound(Path)) { StartClip(Clip, Path); return; }
	MediaStatus = TEXT("Preparing ") + MediaStatus;
	Async(EAsyncExecution::Thread, [Weak = TWeakObjectPtr<UMainMenuWidget>(this), Path, Job]()
	{
		const FString Ready = Convert(Path);
		AsyncTask(ENamedThreads::GameThread, [Weak, Path, Job, Ready]()
		{
			auto* Menu = Weak.Get();
			if (!Menu || Menu->Track.Job != Job) return;
			Menu->MediaStatus = FPaths::GetCleanFilename(Path).Left(48);
			Menu->StartClip(Menu->Track, Ready);
			if (Ready.IsEmpty())
			{
				Menu->MediaStatus = TEXT("Cannot read this file. Use M4A or WAV, or get the recording matcher under Settings, Updates & extras.");
				Menu->Toast(Menu->MediaStatus, EVisionToast::Error);
			}
		});
	});
}

bool UMainMenuWidget::IsPlainSound(const FString& Path)
{
	const FString Ext = FPaths::GetExtension(Path).ToLower();
	return Ext == TEXT("wav") || Ext == TEXT("m4a") || Ext == TEXT("aac") || Ext == TEXT("wma");
}

FString UMainMenuWidget::Convert(const FString& Path)
{
	// The name follows the file and its date, so choosing the same recording again costs nothing.
	const FString Folder = VisionPaths::Data(TEXT("Cinematic"));
	IFileManager::Get().MakeDirectory(*Folder, true);
	const FString Key = FMD5::HashAnsiString(*(Path + LexToString(IFileManager::Get().GetTimeStamp(*Path).GetTicks())));
	const FString Out = Folder / Key + TEXT(".wav"), Part = Folder / Key + FGuid::NewGuid().ToString() + TEXT(".part.wav");
	if (IFileManager::Get().FileExists(*Out)) return Out;
	int32 Code = -1;
	FString Said, Wrong;
	const FString Args = FString::Printf(TEXT("-v error -nostdin -y -i \"%s\" -vn -c:a pcm_s16le \"%s\""), *Path, *Part);
	const FString Decoder = VisionPaths::FFmpeg();
	if (!Decoder.IsEmpty() && FPlatformProcess::ExecProcess(*Decoder, *Args, &Code, &Said, &Wrong) && Code == 0 && IFileManager::Get().Move(*Out, *Part)) return Out;
	UE_LOG(LogTemp, Warning, TEXT("[Vision] FFmpeg could not convert %s (%d): %s"), *FPaths::GetCleanFilename(Path), Code, *Wrong);
	IFileManager::Get().Delete(*Part, false, false, true);
	return IFileManager::Get().FileExists(*Out) ? Out : FString();
}

void UMainMenuWidget::StartClip(FMediaClip& Clip, const FString& File)
{
	if (File.IsEmpty() || !Clip.Player->OpenFile(File))
	{
		MediaStatus = &Clip == &Film ? TEXT("Cannot open video. Try an H.264 MP4.") : TEXT("Cannot open audio. Try M4A or WAV.");
		Toast(MediaStatus, EVisionToast::Error);
		Clip.Path.Reset();
	}
}

void UMainMenuWidget::SyncMedia(UNoteManagerSubsystem& NM)
{
#if !UE_BUILD_SHIPPING
	static int32 Step = FParse::Param(FCommandLine::Get(), TEXT("RenderOffscreen")) && FParse::Param(FCommandLine::Get(), TEXT("ProbeResume")) ? 0 : 9;
	static double Due = 0.;
	const double Clock = FPlatformTime::Seconds(), Place = NM.GetPosition();
	if (Step == 0 && Place > 3. && NM.IsPlayingBack()) { NM.PausePlayback(); Due = Clock + .8; ++Step; }
	else if (Step == 1 && Clock > Due) { NM.Seek(6.); Due = Clock + .6; ++Step; }
	else if (Step == 2 && Clock > Due) { NM.StartPlayback(); ++Step; }
	else if (Step == 3 && Place > 7.5) { NM.Seek(2.); ++Step; }
#endif
	// A sound file speaks for the picture. The picture keeps running silently.
	const bool bTrack = SyncClip(NM, Track, true);
	const bool bFilm = SyncClip(NM, Film, Track.Path.IsEmpty());
	NM.SetMediaSound(MediaMix == 0 && (bTrack || bFilm));
}

bool UMainMenuWidget::SyncClip(UNoteManagerSubsystem& NM, FMediaClip& Clip, bool bVoice)
{
	auto* Player = Clip.Player.Get();
	if (!Player || Clip.Path.IsEmpty()) return false;
	const bool bFilm = &Clip == &Film;
	const auto Rest = [&]()
	{
		if (Clip.bSounding) Clip.Sound->Stop();
		Clip.bSounding = false;
		if (Player->IsReady() && Player->IsPlaying()) Player->Pause();
		return false;
	};
	const auto Drop = [&](const TCHAR* Why)
	{
		OpenClip(Clip, FString(), false);
		MediaStatus = Why;
		Toast(Why, EVisionToast::Error);
		return false;
	};
	if (Player->HasError() || (Player->IsReady() && Player->GetNumTracks(bFilm ? EMediaPlayerTrack::Video : EMediaPlayerTrack::Audio) == 0))
		return Drop(!bFilm ? TEXT("Cannot play this audio file. Try M4A or WAV.") :
			NM.IsMatched() ? TEXT("Timing matched. Could not display video. Try H.264 MP4.") : TEXT("Video failed. Try H.264 MP4."));
	if (!Player->IsReady())
	{
		// The piano does not start a piece that the file is about to take over.
		Rest();
		return bVoice && MediaMix == 0 && NM.bCinema && Player->IsPreparing() && !NM.Look.Practice && !NM.IsFollowing() && !NM.IsRecording();
	}

	const float Rate = NM.GetPlaybackRate();
	const bool Supported = Player->SupportsRate(Rate, false) || Player->SupportsRate(Rate, true);
	const double Length = Player->GetDuration().GetTotalSeconds();
	// Guided practice waits for the player, and a studied recording brings its own sound.
	const bool Voice = bVoice && MediaMix < 2 && NM.bCinema && Supported && !NM.Look.Practice && !NM.IsFollowing() && !NM.IsRecording() &&
		Player->GetNumTracks(EMediaPlayerTrack::Audio) > 0;
	const bool Picture = bFilm && NM.bCinema && !NM.InRenderedScene() && !NM.Look.Room;
	if (Length <= .01 || (!Voice && !Picture)) return Rest();
	if (bFilm)
	{
		const float Aspect = Player->GetVideoTrackAspectRatio(INDEX_NONE, INDEX_NONE);
		SheetMusic->FilmAspect = Aspect > 0 ? Aspect : 16.f/9.f;
		SheetMusic->bShowFilm = true;
	}
	// The last chord of a recording rings out after the last note has been let go.
	if (Voice && Clip.bMatched && NM.HasFinished() && Player->IsPlaying()) return true;

	const bool Lead = Voice && MediaMix == 0;
	const double Now = FPlatformTime::Seconds();
	const double T = NM.GetPosition() + VideoOffset;
	const double Target = Clip.bMatched ? FMath::Clamp(T, 0., Length - .01) : FMath::Fmod(FMath::Max(T, 0.), Length);
	// A file that goes round is as close to its beginning as to its end.
	const auto Apart = [&](double A, double B)
	{
		const double D = A - B;
		return Clip.bMatched ? D : D - Length * FMath::RoundToDouble(D / Length);
	};
	const bool Run = NM.IsPlayingBack() && !NM.IsWaiting() && Supported && T >= 0 && (!Clip.bMatched || T < Length - .1);
	const double Here = Player->GetTime().GetTotalSeconds(), Error = Apart(Here, Target);
	Clip.bAwake |= Here > 0.;
	// A slow frame is no jump: the file has moved on by as much.
	const bool Jumped = Clip.LastTime >= 0 && FMath::Abs(Apart(Target, Clip.LastTime)) > .25 && (!Run || FMath::Abs(Error) > .15);
	const bool Changed = FMath::Abs(Clip.LastTime - Target) > .005;

	if (Voice && Run && !Clip.Sound && GetOwningPlayer())
	{
		Clip.Sound = NewObject<UMediaSoundComponent>(GetOwningPlayer());
		Clip.Sound->SetAutoActivate(false);
		Clip.Sound->SetMediaPlayer(Player);
		Clip.Sound->RegisterComponent();
		if (FParse::Param(FCommandLine::Get(), TEXT("RenderOffscreen"))) Clip.Sound->SetVolumeMultiplier(0);
	}
	if (Clip.Sound && (Voice && Run) != Clip.bSounding)
	{
		Clip.bSounding = Voice && Run;
		if (Clip.bSounding) Clip.Sound->Start();
		else Clip.Sound->Stop();
	}
	// Nothing is heard from the wrong place while the file is on its way to the right one.
	if (Clip.bSounding && !FParse::Param(FCommandLine::Get(), TEXT("RenderOffscreen"))) Clip.Sound->SetVolumeMultiplier(FMath::Abs(Error) < .5 ? 1.f : 0.f);
	if (Player->IsLooping() == Clip.bMatched) Player->SetLooping(!Clip.bMatched);
	// A picture is woken silently, so that it can be seen before the first note.
	if (Run || (bFilm && Supported && !Clip.bAwake))
	{
		if (!FMath::IsNearlyEqual(Player->GetRate(), Rate)) Player->SetRate(Rate);
	}
	else if (Player->IsPlaying()) Player->Pause();

	// Sound that is seeked stutters. When the file leads, the notes bend to it and only a real jump moves the file.
	const double Loose = !Run ? .033 : Lead ? .4 : .095, Wait = Jumped || (!Run && Changed) ? .055 : Lead ? 1. : .45;
	bool Sought = false;
	if (Clip.bAwake && (Clip.LastTime < 0 || Jumped || (!Run && Changed) || ((Run || bFilm) && FMath::Abs(Error) > Loose)) && Now - Clip.LastSeek > Wait)
	{
		Sought = Player->Seek(FTimespan::FromSeconds(Target));
		Clip.LastSeek = Now;
	}
	if (Sought || (Run && !Jumped)) Clip.LastTime = Target;

#if !UE_BUILD_SHIPPING
	static const bool bProbe = FParse::Param(FCommandLine::Get(), TEXT("RenderOffscreen")) && FParse::Param(FCommandLine::Get(), TEXT("ProbeSync"));
	static double Next = 0.;
	if (bProbe && (Sought || Now >= Next))
	{
		Next = Now + .25;
		UE_LOG(LogTemp, Display, TEXT("Media %s %s: notes %.3f, file %.3f, apart %.3f s, rate %.2f, instrument %s%s"), bFilm ? TEXT("film") : TEXT("track"), Run ? TEXT("runs") : TEXT("rests"),
			Target, Here, Error, Player->GetRate(), NM.HasMediaSound() ? TEXT("silent") : TEXT("plays"), Sought ? TEXT(", seeks") : TEXT(""));
	}
#endif
	if (!Run || Jumped || Here != Clip.Seen)
	{
		Clip.Seen = Here;
		Clip.SeenAt = Now;
	}
	else if (Lead && Now - Clip.SeenAt > 4.) return Drop(TEXT("This file stopped playing. The piano has taken over."));
	if (Lead && Run && !Sought && !Jumped && FMath::Abs(Error) < .5) NM.FollowMedia(Error, FMath::Min(GetWorld()->GetDeltaSeconds(), .1f));
	return Voice;
}
