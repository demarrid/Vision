#include "UI/MainMenuWidget.h"

#include "Actors/PianoManager.h"
#include "EngineUtils.h"
#include "GameFramework/PlayerController.h"
#include "Subsystems/NoteManagerSubsystem.h"
#include "UI/PdfReaderCard.h"
#include "UI/RecitalInterpretation.h"
#include "UI/RecitalSections.h"
#include "UI/RecitalSettings.h"
#include "UI/RecitalSound.h"
#include "UI/SheetMusicWidget.h"

using Vision::EAction;

namespace
{
FString VisionClock(double Seconds)
{
	const int32 Whole = FMath::Max(0, FMath::FloorToInt32(Seconds));
	return FString::Printf(TEXT("%d:%02d"), Whole / 60, Whole % 60);
}
}

void UMainMenuWidget::ApplyPreset(const FPianoPreferences& Settings, const FString& Name)
{
	auto* NM = GetNoteManager();
	if (!NM) return;
	RememberLook(TEXT("preset ") + Name);
	NM->Look = Settings;
	NM->ApplyPreferences();
	AppliedPreset = Settings;
	AppliedPresetName = Name;
	Toast(FString::Printf(TEXT("Preset %s applied"), *Name), EVisionToast::Success, Vision::Hint(TEXT("Undo"), EAction::UndoLook), TEXT("Preset"));
}

void UMainMenuWidget::RememberLook(const FString& What)
{
	if (auto* NM = GetNoteManager())
	{
		LookBefore = NM->Look;
		UndoUntil = FPlatformTime::Seconds() + 10.;
		UndoWhat = What;
	}
}

uint32 UMainMenuWidget::OpenPanels() const
{
	uint32 Open = Vision::EPanel::None;
	if (IsOpen(Preferences)) Open |= Vision::EPanel::Settings;
	if (IsOpen(Sections)) Open |= Vision::EPanel::Sheets;
	if (IsOpen(Interpretation)) Open |= Vision::EPanel::Interpretation;
	if (IsOpen(SoundPanel)) Open |= Vision::EPanel::Sound;
	return Open;
}

uint32 UMainMenuWidget::ActionState(const UNoteManagerSubsystem& NM) const
{
	using namespace Vision;
	uint32 State = 0;
	if (NM.IsRecording()) State |= EWhen::Recording;
	if (NM.GetMode() == EVisionMode::Playback) State |= EWhen::Playback;
	if (NM.bCinema) State |= EWhen::Cinema;
	if (NM.InRenderedScene()) State |= EWhen::Scene;
	if (IsOpen(SheetMusic)) State |= EWhen::Sheet;
	if (NM.bTyping) State |= EWhen::Typing;
	if (ReaderCard->IsAsking()) State |= EWhen::Reader;
	if (NM.HasPerformance()) State |= EWhen::Score;
	return State;
}

APianoManager* UMainMenuWidget::GetStage()
{
	if (!Stage.IsValid() && GetWorld())
		for (TActorIterator<APianoManager> It(GetWorld()); It; ++It) { Stage = *It; break; }
	return Stage.Get();
}

void UMainMenuWidget::PollActions(UNoteManagerSubsystem& NM, const APlayerController& Player)
{
	// The state is read once, so an action cannot hand its key on to another that it just made possible.
	const uint32 State = ActionState(NM);
	const uint32 Panels = OpenPanels();
	for (const Vision::FActionInfo& Info : Vision::Actions())
		if (Vision::Allowed(Info, State, Panels) && Vision::WasPressed(Info, Player))
			RunAction(Info.Id);
}

void UMainMenuWidget::RunAction(EAction Action)
{
	UNoteManagerSubsystem* NM = GetNoteManager();
	if (!NM) return;
	switch (Action)
	{
	case EAction::Help: OnShortcutsClicked(); break;
	case EAction::Close:
		if (IsOpen(Sections)) ShowSections(false);
		else if (IsOpen(Preferences)) ToggleSettings();
		else if (IsOpen(Interpretation)) ShowInterpretation(false);
		else if (IsOpen(SoundPanel)) ShowSound(false);
		else if (NM->bCinema) ToggleCinema();
		else if (!Toasts.IsEmpty()) DismissToast(0);
		break;
	case EAction::PlayPause: NM->TogglePlayback(); break;
	case EAction::Home:
	case EAction::Back:
	case EAction::Forward:
	{
		const double To = Action == EAction::Home ? 0. : NM->GetPosition() + (Action == EAction::Back ? -5. : 5.);
		NM->Seek(To);
		const double At = FMath::Clamp(NM->GetPosition(), 0., NM->GetDuration());
		const FString Bar = BarText(*NM, At);
		Toast(FString::Printf(TEXT("%s %s%s"), Action == EAction::Home ? TEXT("Beginning,") : Action == EAction::Back ? TEXT("Back to") : TEXT("Forward to"),
			*VisionClock(At), Bar.IsEmpty() ? TEXT("") : *(TEXT(", ") + Bar)), EVisionToast::Info, FString(), TEXT("Seek"));
		break;
	}
	case EAction::Slower:
	case EAction::Faster:
		NM->StepTempo(Action == EAction::Faster ? 1 : -1);
		Toast(NM->GetMode() == EVisionMode::Playback ? FString::Printf(TEXT("Speed %.0f%%"), NM->GetPlaybackRate() * 100.f)
			: FString::Printf(TEXT("%.0f"), NM->GetCurrentTempo()), EVisionToast::Info, FString(), TEXT("Tempo"));
		break;
	case EAction::LoopStart:
	case EAction::LoopEnd:
		if (!NM->HasPerformance()) { Toast(TEXT("Open a score or record a take to set a loop."), EVisionToast::Info, FString(), TEXT("Loop")); break; }
		NM->SetLoopPoint(Action == EAction::LoopEnd);
		{
			const FString From = BarText(*NM, NM->LoopStart()), To = BarText(*NM, NM->LoopEnd() - .01);
			Toast(Action == EAction::LoopStart ? TEXT("Loop starts at ") + (From.IsEmpty() ? VisionClock(NM->LoopStart()) : From)
				: TEXT("Loop ends at ") + (To.IsEmpty() ? VisionClock(NM->LoopEnd()) : To) + (NM->bLoop ? TEXT(". The loop is on.") : TEXT("")),
				EVisionToast::Success, FString(), TEXT("Loop"));
		}
		break;
	case EAction::LoopToggle:
		if (!NM->HasPerformance()) { Toast(TEXT("Open a score or record a take to loop it."), EVisionToast::Info, FString(), TEXT("Loop")); break; }
		NM->ToggleLoop();
		Toast(NM->bLoop ? TEXT("Loop on") : TEXT("Loop off"), EVisionToast::Info, FString(), TEXT("Loop"));
		break;
	case EAction::LoopClear:
		NM->ClearLoop();
		Toast(TEXT("Loop cleared. The whole piece plays."), EVisionToast::Info, FString(), TEXT("Loop"));
		break;
	case EAction::ToggleSheet:
		NM->Look.bSheet = !NM->Look.bSheet;
		NM->QueueSave();
		Toast(NM->Look.bSheet ? TEXT("Sheet music shown") : TEXT("Sheet music hidden"), EVisionToast::Info, FString(), TEXT("Sheet"));
		break;
	case EAction::ToggleLine:
		NM->Look.bScoreLine = !NM->Look.bScoreLine;
		NM->QueueSave();
		Toast(NM->Look.bScoreLine ? TEXT("Moving line shown") : TEXT("Moving line hidden"), EVisionToast::Info, FString(), TEXT("Sheet"));
		break;
	case EAction::NoteDisplay:
		NM->CycleNoteView();
		Toast(TEXT("Notes: ") + NoteViewName(*NM), EVisionToast::Info, FString(), TEXT("NoteView"));
		break;
	case EAction::Practice:
	{
		// The same choices, in the same order, as the control on the Playback page.
		static const TCHAR* Names[] = {TEXT("Guided practice off"), TEXT("Guided practice: both hands"), TEXT("Guided practice: left hand"), TEXT("Guided practice: right hand")};
		NM->Look.Practice = (FMath::Clamp(NM->Look.Practice, 0, 3) + 1) % 4;
		NM->ApplyPreferences();
		Toast(Names[NM->Look.Practice], EVisionToast::Info, Vision::Hint(TEXT("Next"), EAction::Practice), TEXT("Practice"));
		break;
	}
	case EAction::Style:
		NM->SetMLPlayback(!NM->UsesML());
		Toast(NM->UsesML() ? TEXT("Expressive: phrased and pedalled from the score") : TEXT("As written: the timing in the file"), EVisionToast::Info, FString(), TEXT("Style"));
		break;
	case EAction::OctaveDown:
	case EAction::OctaveUp:
		NM->Look.Octave = FMath::Clamp(NM->Look.Octave + (Action == EAction::OctaveUp ? 1.f : -1.f), 1.f, 6.f);
		NM->QueueSave();
		Toast(FString::Printf(TEXT("Computer piano starts at C%d"), FMath::RoundToInt32(NM->Look.Octave)), EVisionToast::Info, FString(), TEXT("Octave"));
		break;
	case EAction::Preset1: case EAction::Preset2: case EAction::Preset3:
	case EAction::Preset4: case EAction::Preset5: case EAction::Preset6:
	{
		const int32 Index = int32(Action) - int32(EAction::Preset1);
		ApplyPreset(FPianoPreferences::Factory(Index), FPianoPreferences::FactoryName(Index));
		break;
	}
	case EAction::UndoLook:
		if (FPlatformTime::Seconds() < UndoUntil)
		{
			NM->Look = LookBefore;
			NM->ApplyPreferences();
			UndoUntil = 0.;
			Toast(TEXT("Undone: ") + UndoWhat, EVisionToast::Success, FString(), TEXT("Preset"));
		}
		else Toast(TEXT("Nothing to undo"), EVisionToast::Info, FString(), TEXT("Preset"));
		break;
	case EAction::Open: OnImportScoreClicked(); break;
	case EAction::Sheets: OnSectionsClicked(); break;
	case EAction::Record:
		if (bImporting) { Toast(TEXT("Finish or cancel the current import before recording."), EVisionToast::Info); break; }
		if (NM->IsRecording()) OnStopRecordClicked();
		else if (!NM->bMatching) OnStartRecordClicked();
		break;
	case EAction::Save: OnSaveClicked(); break;
	case EAction::Live: OnLiveModeClicked(); break;
	case EAction::Presets: OnPresetsClicked(); break;
	case EAction::Lighting:
		if (auto* Piano = GetStage())
		{
			Piano->CycleLighting();
			Toast(TEXT("Lighting: ") + FString(APianoManager::LightingName(Piano->LightingMode())), EVisionToast::Info, FString(), TEXT("Lighting"));
		}
		break;
	case EAction::Sky:
		if (auto* Piano = GetStage())
		{
			Piano->ToggleSky();
			Toast(Piano->IsSkyView() ? TEXT("Perspective sky view on") : TEXT("Perspective sky view off"), EVisionToast::Info, FString(), TEXT("Lighting"));
		}
		break;
	case EAction::Settings: ToggleSettings(); break;
	case EAction::Cinema: ToggleCinema(); break;
	case EAction::Interpretation: OnInterpretationClicked(); break;
	case EAction::Sound: OnSoundClicked(); break;
	case EAction::CompareSound:
		CompareSound();
		{
			static const TCHAR* Sides[] = {TEXT("Hearing your sound"), TEXT("Hearing Neutral, the untouched piano"), TEXT("Hearing the original recording")};
			Toast(Sides[FMath::Clamp(SoundSide(), 0, 2)], EVisionToast::Info, Vision::Hint(TEXT("Next"), EAction::CompareSound), TEXT("Compare"));
		}
		break;
	case EAction::SwapSides:
		NM->Interpreter.SwapSides();
		if (IsOpen(Interpretation)) Interpretation->Refresh();
		break;
	case EAction::PreviousPiece:
	case EAction::NextPiece:
		if (NM->Interpreter.bMap)
		{
			// Back goes to the beginning of this piece first.
			const auto& Mind = NM->Interpreter;
			const int32 At = NM->GetSourceBar(), Piece = FMath::Max(0, Mind.Map.PieceAt(At));
			const int32 To = Action == EAction::NextPiece ? Piece + 1 : At > FMath::Max(Mind.Map.Pieces[Piece].Bar, Mind.FirstBar) ? Piece : Piece - 1;
			if (Mind.Pieces().Contains(To)) NM->SeekSourceBar(FMath::Max(Mind.FirstBar, Mind.Map.Pieces[To].Bar));
		}
		break;
	case EAction::Analysis:
	{
		// Cycle all eight independent combinations, starting with Off.
		static const TCHAR* Levels[] = {TEXT("Off"), TEXT("Numerals"), TEXT("Chord symbols"), TEXT("Numerals + chords"),
			TEXT("Rhythm"), TEXT("Numerals + rhythm"), TEXT("Chords + rhythm"), TEXT("All")};
		NM->Look.Analysis = (NM->Look.Analysis + 1) % UE_ARRAY_COUNT(Levels);
		NM->QueueSave();
		Toast(FString::Printf(TEXT("Music theory: %s"), Levels[NM->Look.Analysis]), EVisionToast::Info, Vision::Hint(TEXT("Next"), EAction::Analysis), TEXT("Analysis"));
		break;
	}
	case EAction::Num: break;
	}
}
