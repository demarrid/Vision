#include "UI/MainMenuWidget.h"
#include "VisionPaths.h"
#if !UE_BUILD_SHIPPING
#include "GameFramework/PlayerController.h"
#include "InputKeyEventArgs.h"
#include "TimerManager.h"
#include "UI/RecitalSettings.h"
#include "UI/Kit/Kit.h"
#include "Engine/GameViewportClient.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SDPIScaler.h"
#include "Blueprint/WidgetLayoutLibrary.h"
#include "HAL/IConsoleManager.h"
#include "Subsystems/NoteManagerSubsystem.h"
#include "Parsing/SheetMusicParser.h"
#include "UI/SheetMusicWidget.h"
#include "Engine/TextureRenderTarget2D.h"
#include "ImageUtils.h"
#include "Misc/FileHelper.h"
#include "Slate/WidgetRenderer.h"
#include "TextureResource.h"

// Stage 1 is intentionally opt-in. The real gameplay HUD remains unchanged in normal runs.
void UMainMenuWidget::ProbeKit(bool bBar)
{
    UGameViewportClient* Viewport=GetGameInstance()?GetGameInstance()->GetGameViewportClient():nullptr;
    if(!Viewport)return;
    FVector2D Size;Viewport->GetViewportSize(Size);
    if(Size.X<1)Size=FVector2D(1920,1080);
    int32 W=int32(Size.X),H=int32(Size.Y);FParse::Value(FCommandLine::Get(),TEXT("ResX="),W);FParse::Value(FCommandLine::Get(),TEXT("ResY="),H);Size=FVector2D(W,H);
    if(auto* Delay=IConsoleManager::Get().FindConsoleVariable(TEXT("Slate.TooltipSummonDelay"))) Delay->Set(Lacquer::T::TooltipDelay);
    UE_LOG(LogTemp,Display,TEXT("[Vision] Lacquer probe %dx%d, DPI %.3f"),W,H,UWidgetLayoutLibrary::GetViewportScale(this));
    bKitOverlay=true;
    SetOpen(Header,false);SetOpen(Transport,false);
    for(UWidget* Part : {Header.Get(),Transport.Get(),EmptyCard.Get()})if(Part){Part->SetVisibility(ESlateVisibility::Collapsed);Part->RemoveFromParent();}
    const auto O=MakeShared<Lacquer::FKitOptions>();
    if(FParse::Param(FCommandLine::Get(),TEXT("ProbeKitContrast"))) O->Theme.Contrast(true);
    O->Sound=[Weak=TWeakObjectPtr<UMainMenuWidget>(this)](Lacquer::ESound Kind,Lacquer::EFeedback Mode){if(auto* HUD=Weak.Get())if(auto* Notes=HUD->GetNoteManager())Notes->InterfaceFeedback(int32(Kind),int32(Mode));};
    const auto Height=[Weak=TWeakObjectPtr<UMainMenuWidget>(this),Viewport]() -> FOptionalSize
    {
        FVector2D Size;Viewport->GetViewportSize(Size);
        FVector2D Point(0,Size.Y*.8);
        if(auto* HUD=Weak.Get())if(auto* Player=HUD->GetOwningPlayer())if(auto* Notes=HUD->GetNoteManager())Player->ProjectWorldLocationToScreen(Notes->GetRollPoint(0),Point);
        return FOptionalSize(FMath::Max(240.f,FMath::Min(float(Size.Y-Lacquer::T::S32),float(Point.Y-2*Lacquer::T::S16))));
    };
    auto Layer=SNew(SOverlay);
    if(bBar) Layer->AddSlot().HAlign(HAlign_Fill).VAlign(VAlign_Top)[Lacquer::MakeBar(O,float(Size.X))];
    else Layer->AddSlot().HAlign(HAlign_Center).VAlign(VAlign_Top).Padding(Lacquer::T::S16)
        [SNew(SBox).WidthOverride(FMath::Min(float(Size.X)-2*Lacquer::T::S16,Lacquer::T::GalleryWidth)).HeightOverride_Lambda(Height)[Lacquer::MakeGallery(O)]];
    Viewport->AddViewportWidgetContent(SNew(SDPIScaler).DPIScale_Lambda([Weak=TWeakObjectPtr<UMainMenuWidget>(this)](){return Weak.IsValid()?1.f/FMath::Max(.2f,UWidgetLayoutLibrary::GetViewportScale(Weak.Get())):1.f;})[Layer],100);
}

// Run only in an offscreen instance without a score. All writes use Saved/Tests.
void UMainMenuWidget::ProbeControls()
{
	auto* NM = GetNoteManager();
	if (!NM || !GetWorld()) return;
	auto Schedule = [this](float At,TFunction<void()> Job)
	{
		FTimerHandle Timer;
		GetWorld()->GetTimerManager().SetTimer(Timer,FTimerDelegate::CreateWeakLambda(this,[Job](){Job();}),At,false);
	};
	auto Press = [this,Schedule](FKey Key,float At,float Length=.09f)
	{
		auto Input = [this,Key](EInputEvent Event)
		{
			if (auto* Player=GetOwningPlayer())
				Player->InputKey(FInputKeyEventArgs(nullptr,FInputDeviceId::CreateFromInternalId(0),Key,Event,
					Event==IE_Pressed ? 1.f : 0.f,false,FPlatformTime::Cycles64()));
		};
		Schedule(At,[Input](){Input(IE_Pressed);});
		Schedule(At+Length,[Input](){Input(IE_Released);});
	};
	Press(EKeys::F4,.55f);
	Press(EKeys::A,.95f,.46f);
	Press(EKeys::LeftControl,1.65f,.36f);
	Press(EKeys::S,1.8f);
	Press(EKeys::F5,2.25f);
	Press(EKeys::D,2.6f);
	Press(EKeys::Escape,2.9f);
	Schedule(3.22f,[NM]()
	{
		UE_LOG(LogTemp,Display,TEXT("Studio input check %s: recording=%d events=%d typing=%d status=%s"),
			NM->IsRecording() && NM->GetRecordingBuffer().Num()==2 && !NM->bTyping && !NM->MidiStatus.IsEmpty() ? TEXT("passed") : TEXT("failed"),
			NM->IsRecording(),NM->GetRecordingBuffer().Num(),NM->bTyping,*NM->MidiStatus);
	});
	Press(EKeys::F4,3.4f);
	Press(EKeys::P,3.8f);
	Schedule(3.95f,[NM](){ NM->Look.bLead=false; });
	Press(EKeys::SpaceBar,4.1f);
	Press(EKeys::D,5.35f);
	Schedule(5.65f,[NM]()
	{
		UE_LOG(LogTemp,Display,TEXT("Studio wrong key check %s: %s"),NM->IsWaiting() ? TEXT("passed") : TEXT("failed"),*NM->PracticePrompt());
	});
	Press(EKeys::A,5.95f,.3f);
	Schedule(6.45f,[this,NM,Schedule]()
	{
		UE_LOG(LogTemp,Display,TEXT("Studio right key check %s: %.3f"),!NM->IsWaiting() && NM->GetPosition()>.6 ? TEXT("passed") : TEXT("failed"),NM->GetPosition());
		TArray<FString> Paths;
		const FString Folder=FPianoStudio::Directory()/TEXT("Takes");
		IFileManager::Get().FindFiles(Paths,*(Folder/TEXT("Take *.mid")),true,false);
		Paths.Sort();
		if (Paths.IsEmpty()) return;
		auto Score=USheetMusicParser::ParseFile(FPaths::ConvertRelativePathToFull(Folder/Paths.Last()));
		const auto& Record=NM->GetRecordingBuffer();
		bool Good=Score.bSuccess && Score.Notes.Num()==1 && Score.Performance.Num()==Record.Num() && Record.Num()==2;
		for (int I=0; Good && I<Record.Num(); ++I)
		{
			const auto& Event=Score.Performance[I];
			Good=Event.MidiNote==Record[I].MidiNote && FMath::Abs(Event.TimestampSeconds-Record[I].TimestampSeconds)<.002;
		}
		UE_LOG(LogTemp,Display,TEXT("Studio take reimport %s: %d notes, %d events"),Good ? TEXT("passed") : TEXT("failed"),Score.Notes.Num(),Score.Performance.Num());

		// Cancel before the worker can publish on the game thread, even for a tiny MIDI.
		NM->Seek(0.);
		NM->StartPlayback();
		const bool Playing = NM->IsPlayingBack();
		PauseForPicker();
		const double PausedAt = NM->GetPosition();
		const FString Before = Loaded.Source;
		ImportScore(FPaths::ConvertRelativePathToFull(Folder/Paths.Last()));
		const bool Started = IsImporting();
		CancelImport();
		Schedule(.45f,[this,NM,Playing,PausedAt,Before,Started]()
		{
			const bool Passed = Playing && Started && !NM->IsPlayingBack() && NM->GetPosition() == PausedAt &&
				!IsImporting() && !NM->bTyping && Loaded.Source == Before;
			UE_LOG(LogTemp,Display,TEXT("Studio picker pause and cancel %s"),Passed ? TEXT("passed") : TEXT("failed"));
		});
	});
}

void UMainMenuWidget::ProbeSounds()
{
	auto* NM = GetNoteManager();
	if (!NM) return;
	auto& S = NM->Sounds;
	const auto Say = [](const TCHAR* What, bool bGood) { UE_LOG(LogTemp, Display, TEXT("Sound %s check %s"), What, bGood ? TEXT("passed") : TEXT("failed")); };
	const int32 Lid = 11;
	if (!FParse::Param(FCommandLine::Get(), TEXT("ProbeSaveStudio")))
	{
		const auto* Mine = S.Find(TEXT("mine:Night lid"));
		const auto* Own = S.Book.Pieces.Find(TEXT("a piece"));
		Say(TEXT("restart"), S.Book.Everywhere.Id == TEXT("mine:Night lid") && Mine && Mine->Text.Contains(TEXT("lid=0.25")) && Own && Own->Id == TEXT("church") && S.Book.bFollowRoom && S.List().Num() > 2);
		return;
	}
	S.Place(FString(), 0);
	Say(TEXT("open"), S.IsOpen() && S.Tell().IsEmpty());
	S.Choose(TEXT("church"));
	Say(TEXT("choice"), !S.IsOpen() && S.Tell().Contains(TEXT("room=1")) && S.Tell().IsEmpty());
	S.Blend(TEXT("neutral"), .5f);
	Say(TEXT("blend"), S.Tell().Contains(TEXT("room=0.75")));
	S.Blend(FString(), 0);
	S.bNeutral = true;
	Say(TEXT("neutral"), S.Tell() == TEXT("V 1\n") && !S.IsOpen());
	S.Set(Lid, .25f);
	Say(TEXT("control"), !S.bNeutral && FMath::IsNearlyEqual(S.Get(Lid), .25f) && S.Tell().Contains(TEXT("lid=0.25")));
	Say(TEXT("save"), S.SaveAs(TEXT("Evening lid")) && S.Current().Id == TEXT("mine:Evening lid") && S.Rename(TEXT("mine:Evening lid"), TEXT("Night lid")) && S.Current().Id == TEXT("mine:Night lid"));
	S.Place(TEXT("a piece"), 0);
	S.bPieceOnly = true;
	S.Choose(TEXT("church"));
	S.Book.bFollowRoom = true;
	S.Place(TEXT("another piece"), 2);
	S.bPieceOnly = false;
	const FString Room = S.Tell();
	S.Place(TEXT("a piece"), 2);
	Say(TEXT("order"), !Room.Contains(TEXT("lid=0.25")) && S.Tell().Contains(TEXT("room=1")));
	S.Place(TEXT("another piece"), 0);
	Say(TEXT("default"), S.Tell().Contains(TEXT("lid=0.25")));
	S.SaveAs(TEXT("Doomed"));
	S.Remove(TEXT("mine:Doomed"));
	Say(TEXT("delete"), !S.Find(TEXT("mine:Doomed")) && S.Tell().IsEmpty());
	S.Choose(TEXT("mine:Night lid"));
	Say(TEXT("file"), S.Save());
}

// What the game draws, line by line, for comparison with the page it was read from.
void UMainMenuWidget::ProbeSheet(const FString& Folder)
{
	auto* NM = GetNoteManager();
	if (!NM || !GetWorld()) return;
	if (IsImporting() || !NM->HasPerformance())
	{
		// An import that failed never brings a performance.
		if (GetWorld()->GetTimeSeconds() > 600.f) { FPlatformMisc::RequestExit(false); return; }
		FTimerHandle Timer;
		GetWorld()->GetTimerManager().SetTimer(Timer, FTimerDelegate::CreateWeakLambda(this, [this, Folder]() { ProbeSheet(Folder); }), .5f, false);
		return;
	}
	const TCHAR* CommandArgs = FCommandLine::Get();
	float Width = 130.f, Space = 20.f;
	FParse::Value(CommandArgs, TEXT("SheetWidth="), Width);
	FParse::Value(CommandArgs, TEXT("SheetSpace="), Space);
	FString Range, From = TEXT("0"), To = TEXT("9999"), Times;
	if (FParse::Value(CommandArgs, TEXT("SheetSystems="), Range) && !Range.Split(TEXT("-"), &From, &To)) From = To = Range;
	FParse::Value(CommandArgs, TEXT("SheetTimes="), Times, false);

	FWidgetRenderer Renderer(true, true);
	auto* Sheet = CreateWidget<USheetMusicWidget>(GetOwningPlayer());
	Sheet->AddToRoot();
	const auto Draw = [&](const FVector2D& Size, const FString& Path)
	{
		auto* Target = NewObject<UTextureRenderTarget2D>();
		Target->AddToRoot();
		Target->ClearColor = FLinearColor::White;
		Target->InitCustomFormat(int32(Size.X), int32(Size.Y), PF_B8G8R8A8, false);
		Target->UpdateResourceImmediate(true);
		// The second pass has every glyph in the font atlas.
		for (int32 Pass = 0; Pass < 2; ++Pass) { Renderer.DrawWidget(Target, Sheet->TakeWidget(), Size, 0.f); FlushRenderingCommands(); }
		TArray<FColor> Pixels;
		Target->GameThread_GetRenderTargetResource()->ReadPixels(Pixels);
		for (FColor& Pixel : Pixels) Pixel.A = 255;
		FImageUtils::SaveImageByExtension(*Path, FImageView(Pixels.GetData(), int32(Size.X), int32(Size.Y)));
		Target->RemoveFromRoot();
	};
	const bool bExpressive = NM->UsesML();
	for (const bool bMode : {false, true})
	{
		NM->SetMLPlayback(bMode);
		const FString Here = Folder / (bMode ? TEXT("expressive") : TEXT("straight"));
		FString Text;
		Sheet->Print.Space = Space;
		Sheet->Print.System = 0;
		const FVector2D Page((Width + 2.f) * Space, 44.f * Space);
		Draw(Page, Here / TEXT("line000.png"));
		const int32 Count = int32(Sheet->GetSystems().size());
		for (int32 Row = FMath::Max(0, FCString::Atoi(*From)); Row < FMath::Min(Count, FCString::Atoi(*To) + 1); ++Row)
		{
			Sheet->Print.System = Row;
			Draw(Page, Here / FString::Printf(TEXT("line%03d.png"), Row));
			const Engraver::FSystem& System = Sheet->GetSystems()[Row];
			Text += FString::Printf(TEXT("line %d bars %d %d space %.3f left %.3f top %.3f treble %.3f bass %.3f\n"), Row, System.First, System.Last, Space, Sheet->LeftEdge(), Sheet->TopOf(System, float(Page.Y), Space), System.Treble, System.Bass);
			// Where each bar begins and ends, for a comparison bar by bar.
			for (const Engraver::FColumn& Column : System.Columns) Text += FString::Printf(TEXT("column %.4f %.3f\n"), Column.Beat, Column.X);
		}
		FFileHelper::SaveStringToFile(Text, *(Here / TEXT("lines.txt")), FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
		// The strip as a player sees it, on the way through the piece.
		Sheet->Print.System = -1;
		TArray<FString> Stops;
		Times.ParseIntoArray(Stops, TEXT(","));
		Text.Empty();
		for (const FString& Stop : Stops)
		{
			NM->Seek(FCString::Atod(*Stop));
			const auto Place = NM->GetSheetPlace(NM->GetPosition());
			Text += FString::Printf(TEXT("time %s bar %d beat %.4f played %.4f\n"), *Stop, Place.Bar + 1, Place.Beat, NM->GetCurrentBeat());
			Draw(FVector2D(1920., USheetMusicWidget::PanelHeight), Here / FString::Printf(TEXT("play%s.png"), *Stop));
		}
		if (Stops.Num()) FFileHelper::SaveStringToFile(Text, *(Here / TEXT("play.txt")), FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
	}
	NM->SetMLPlayback(bExpressive);
	Sheet->RemoveFromRoot();
	UE_LOG(LogTemp, Display, TEXT("[Vision] Sheet lines written to %s"), *Folder);
	FPlatformMisc::RequestExit(false);
}

// Change everything about an interpretation while it plays, and see that the music goes on. With -ProbeWire=<file>
// Tools/Performance/check_wire.py then checks what the instrument was told.
void UMainMenuWidget::ProbeSwitching()
{
	auto* NM = GetNoteManager();
	if (!NM || !GetWorld()) return;
	struct FWatch { double Beat = 0, Clock = 0, Worst = 0, Slowest = 0; bool bJump = true; int32 Ticks = 0, Joins = 0; };
	const auto Watch = MakeShared<FWatch>();
	const auto Say = [NM](const TCHAR* What, bool bGood, const FString& More = FString())
	{
		UE_LOG(LogTemp, Display, TEXT("Switching %s %s: beat %.3f of %.0f s, waited %.0f ms, work %.0f ms %s"), What, bGood ? TEXT("passed") : TEXT("failed"),
			NM->GetCurrentBeat(), NM->GetDuration(), NM->LastWait * 1000, NM->LastWork * 1000, *More);
	};
	const auto At = [this](float Seconds, TFunction<void()> Job)
	{
		FTimerHandle Timer;
		GetWorld()->GetTimerManager().SetTimer(Timer, FTimerDelegate::CreateWeakLambda(this, [Job]() { Job(); }), Seconds + 1, false);   // after the hitch of loading
	};
	// The place in the music may never jump unless somebody asked for it.
	FTimerHandle Every;
	GetWorld()->GetTimerManager().SetTimer(Every, FTimerDelegate::CreateWeakLambda(this, [NM, Watch]()
	{
		const double Beat = NM->GetCurrentBeat(), Now = FPlatformTime::Seconds();
		if (!Watch->bJump && NM->IsPlayingBack() && NM->GetPosition() > 0)
		{
			const double Pace = NM->BeatToTime(Beat + 1) - NM->BeatToTime(Beat), Step = (Beat - Watch->Beat) * Pace / NM->GetPlaybackRate();
			Watch->Worst = FMath::Max(Watch->Worst, FMath::Abs(Step - (Now - Watch->Clock)));
			++Watch->Ticks;
		}
		Watch->bJump = false;
		Watch->Beat = Beat; Watch->Clock = Now;
		if (NM->LastWork > 0) Watch->Slowest = FMath::Max(Watch->Slowest, NM->LastWork);
	}), .02f, true);
	auto* I = &NM->Interpreter;
	const auto Knob = [](const char* Id) { return Interpretation::FindKnob(Id); };
	NM->Look.bLead = false;
	At(0, [NM]() { NM->StartPlayback(); });
	At(3, [I]() { I->Choose(TEXT("romantic")); });
	At(4.5f, [I, Knob]() { I->Set(Knob("rubato"), 220); });
	for (int32 k = 0; k < 30; ++k) At(6 + k * .05f, [I, Knob, k]() { I->Set(Knob("range"), 60 + k * 4); I->Set(Knob("brightness"), k * 3 - 45); });
	At(8.5f, [Say]() { Say(TEXT("a dragged slider"), true); });
	At(9, [I]() { I->Choose(TEXT("practice")); });
	At(9.2f, [I]() { I->Choose(TEXT("baroque")); });
	At(9.4f, [I]() { I->Choose(TEXT("impressionist")); });
	At(9.6f, [I]() { I->Choose(TEXT("precise")); });
	At(9.8f, [I]() { I->Choose(TEXT("highly_expressive")); });
	At(12, [NM, I, Watch, At, Say]()
	{
		NM->PausePlayback();
		const double Beat = NM->GetCurrentBeat();
		I->Choose(TEXT("lyrical"));
		At(1.2f, [NM, Beat, Watch, Say]()
		{
			Say(TEXT("while paused"), !NM->IsPlayingBack() && FMath::Abs(NM->GetCurrentBeat() - Beat) < .01, FString::Printf(TEXT("moved %.4f beats"), NM->GetCurrentBeat() - Beat));
			Watch->bJump = true;
			NM->StartPlayback();
		});
	});
	At(15, [NM]() { NM->StepTempo(2); });
	At(16, [I]() { I->Choose(TEXT("dramatic")); });
	At(18, [NM]() { NM->SetMLPlayback(false); });
	At(18.6f, [I]() { I->Choose(TEXT("delicate")); });
	At(20, [NM]() { NM->SetMLPlayback(true); });
	At(20.05f, [I]() { I->Choose(TEXT("concert")); });
	At(22, [I]() { I->Blend(TEXT("intimate"), .5f); });
	At(23, [NM, I]() { NM->Interpreter.Scope = FInterpreter::EScope::Piece; I->Choose(TEXT("passionate")); });
	At(24.5f, [I]() { I->SwapSides(); });
	At(25, [I]() { I->Set(Interpretation::FindKnob("legato"), 20); });
	At(26, [I]() { I->SwapSides(); });
	At(28, [NM, Watch, Say]()
	{
		Say(TEXT("while playing"), NM->IsPlayingBack() && Watch->Worst < .12 && Watch->Ticks > 200, FString::Printf(TEXT("largest irregularity %.0f ms, slowest work %.0f ms, %d looks"), Watch->Worst * 1000, Watch->Slowest * 1000, Watch->Ticks));
		Watch->bJump = true;
		NM->Seek(NM->GetDuration() * .5);
	});
	At(28.1f, [I]() { I->Choose(TEXT("virtuosic")); });
	At(30, [NM, I, Say]()
	{
		const bool bOwn = I->HasOwn(FInterpreter::EScope::Piece, I->Piece);
		Say(TEXT("after a jump"), NM->IsPlayingBack() && bOwn, FString::Printf(TEXT("piece %d of %d has its own settings: %d"), I->Piece + 1, I->Pieces().Num(), bOwn));
		NM->StopPlayback();
	});
}

// Presets, own settings of a piece, corrections and the order of pieces, in a folder for tests. Wants a score with several pieces.
void UMainMenuWidget::ProbeBook()
{
	auto* NM = GetNoteManager();
	if (!NM || !GetWorld()) return;
	auto& I = NM->Interpreter;
	int32 Failed = 0;
	const auto Say = [&Failed](const TCHAR* What, bool bGood, const FString& More = FString())
	{
		Failed += !bGood;
		UE_LOG(LogTemp, Display, TEXT("Book %s %s %s"), What, bGood ? TEXT("passed") : TEXT("failed"), *More);
	};
	const int Rubato = Interpretation::FindKnob("rubato"), Range = Interpretation::FindKnob("range");
	const auto Now = [&I](int Knob) { return I.Current().Style.V[Knob]; };

	// Presets.
	I.Scope = FInterpreter::EScope::Everywhere;
	int32 Known = 0;
	for (const auto& P : Interpretation::Factory()) { I.Choose(UTF8_TO_TCHAR(P.Id)); Known += I.Current().Style == P.Style; }
	Say(TEXT("factory presets"), Known == int32(Interpretation::Factory().size()), FString::Printf(TEXT("%d of %d"), Known, int32(Interpretation::Factory().size())));
	I.Choose(TEXT("romantic"));
	const float Romantic = Now(Rubato);
	I.Set(Rubato, 33);
	I.Reset(Rubato);
	const bool bOne = Now(Rubato) == Romantic;
	I.Set(Rubato, 44); I.Set(Range, 55);
	I.ResetAll();
	Say(TEXT("reset"), bOne && I.Current().Style == Interpretation::FindPreset("romantic")->Style);
	I.Blend(TEXT("precise"), .5f);
	Say(TEXT("blend"), FMath::IsNearlyEqual(Now(Rubato), (Romantic + Interpretation::FindPreset("precise")->Style.V[Rubato]) / 2, .6f), FString::SanitizeFloat(Now(Rubato)));
	I.Choose(TEXT("lyrical")); I.Set(Rubato, 123);
	const bool bSaved = I.SaveAs(TEXT("Probe one"));
	I.Choose(TEXT("natural")); I.Choose(TEXT("mine:Probe one"));
	const bool bBack = Now(Rubato) == 123;
	const FString File = VisionPaths::Data(TEXT("Tests/Interpretation/probe.pianostyle"));
	const bool bOut = I.Export(File);
	const bool bNamed = I.Rename(TEXT("mine:Probe one"), TEXT("Probe two"));
	I.ToggleFavourite(TEXT("mine:Probe two"));
	const bool bLoved = I.Book.Favourites.Contains(TEXT("mine:Probe two"));
	const FString In = I.Import(File);
	Say(TEXT("own presets"), bSaved && bBack && bOut && bNamed && bLoved && !In.IsEmpty(), In);
	I.Remove(In);
	FInterpretationChoice Gone;
	Say(TEXT("removing"), !I.Resolve(In, Gone) && I.Resolve(TEXT("mine:Probe two"), Gone));
	I.Choose(TEXT("dramatic")); const float A = Now(Range);
	I.SwapSides(); I.Choose(TEXT("intimate")); const float B = Now(Range);
	I.SwapSides(); const bool bA = Now(Range) == A;
	I.SwapSides(); Say(TEXT("A and B"), bA && Now(Range) == B);
	Say(TEXT("rubbish refused"), I.Import(NM->Interpreter.Source).IsEmpty());

	if (!I.bMap || I.Map.Pieces.size() < 3) { Say(TEXT("pieces"), false, TEXT("this score has too few")); return; }
	// A piece with settings of its own, and one with its own section.
	const int32 Count = int32(I.Map.Pieces.size()), Bar = I.Map.Pieces[2].Bar, Next = I.Map.Pieces[2].End;
	I.Scope = FInterpreter::EScope::Piece; I.Piece = 2;
	I.Choose(TEXT("practice"));
	I.Piece = 1;
	const bool bOther = I.Current().Preset != TEXT("practice");
	I.Piece = 2;
	Say(TEXT("settings of one piece"), bOther && I.Current().Preset == TEXT("practice") && I.HasOwn(FInterpreter::EScope::Piece, 2));

	// Corrections.
	const auto Do = [&I](const char* Kind, int32 At, int32 To = 0, const char* Title = "", double BPM = 0)
	{
		ScoreMap::FEdit E; E.Kind = Kind; E.Bar = At; E.ToBar = To; E.Title = Title; E.BPM = BPM;
		return I.Correct(E);
	};
	const int32 Before = int32(I.Edits.List.size()), Middle = (Bar + Next) / 2;
	const bool bSplit = Do("split", Middle, 0, "Probe half") && int32(I.Map.Pieces.size()) == Count + 1 && I.Map.Pieces[3].Bar == Middle && I.Map.Pieces[2].End == Middle;
	const bool bName = Do("name", Middle, 0, "Probe name") && I.Map.Pieces[3].Title == "Probe name";
	const bool bTempo = Do("tempo", Middle, 0, "", 77) && FMath::IsNearlyEqual(I.Map.Pieces[3].BPM, 77., .01);
	const bool bMove = Do("move", Bar, Bar + 2) && I.Map.Pieces[2].Bar == Bar + 2 && I.Map.Pieces[1].End == Bar + 2;
	const bool bKept = I.HasOwn(FInterpreter::EScope::Piece, 2);
	Say(TEXT("corrections"), bSplit && bName && bTempo && bMove && bKept, FString::Printf(TEXT("split %d, name %d, tempo %d, move %d, settings moved along %d"), bSplit, bName, bTempo, bMove, bKept));

	// The same file opened again, by another interpreter.
	const bool bWrote = I.Save();
	FInterpreter Later;
	Later.Load();
	Later.Open(I.Source, NM->GetSourcePage(), NM->GetSourceCut(), int32(I.Bars), true);
	Say(TEXT("opening again"), bWrote && int32(Later.Map.Pieces.size()) == Count + 1 && Later.Map.Pieces[3].Title == "Probe name" && Later.Map.Pieces[2].Bar == Bar + 2
		&& Later.HasOwn(FInterpreter::EScope::Piece, 2) && Later.Book.Mine.Num() == I.Book.Mine.Num() && Later.Book.Everywhere.Style == I.Book.Everywhere.Style,
		FString::Printf(TEXT("%d pieces, %d own presets"), int32(Later.Map.Pieces.size()), Later.Book.Mine.Num()));
	const bool bMerge = Do("merge", Middle) && int32(I.Map.Pieces.size()) == Count;
	while (int32(I.Edits.List.size()) > Before) I.Undo();
	Say(TEXT("merge and undo"), bMerge && int32(I.Map.Pieces.size()) == Count && I.Map.Pieces[2].Bar == Bar && I.Map.Pieces[2].End == Next);
	I.Scope = FInterpreter::EScope::Piece; I.Piece = 2; I.DropOwn();
	I.Remove(TEXT("mine:Probe two"));
	I.Scope = FInterpreter::EScope::Everywhere; I.Choose(TEXT("natural"));
	UE_LOG(LogTemp, Display, TEXT("Book settings: %d failed"), Failed);

	// Playing one piece to its end, and one again and again.
	const auto At = [this](float Seconds, TFunction<void()> Job)
	{
		FTimerHandle Timer;
		GetWorld()->GetTimerManager().SetTimer(Timer, FTimerDelegate::CreateWeakLambda(this, [Job]() { Job(); }), Seconds, false);
	};
	const auto Tell = [](const TCHAR* What, bool bGood, const FString& More) { UE_LOG(LogTemp, Display, TEXT("Book %s %s %s"), What, bGood ? TEXT("passed") : TEXT("failed"), *More); };
	At(4, [NM, Bar, Next]() { NM->PlaySourceBars(Bar, Next, false); });
	At(6, [NM, Bar, Next, Tell]()
	{
		const int32 Here = NM->GetSourceBar();
		Tell(TEXT("playing one piece"), NM->IsPlayingBack() && Here >= Bar && Here < Bar + 6, FString::Printf(TEXT("bar %d, piece from %d"), Here, Bar));
		NM->PlaySourceBars(Next - 1, Next, false);
	});
	At(14, [NM, Bar, Next, Tell]()
	{
		const int32 Here = NM->GetSourceBar();
		Tell(TEXT("stopping at its end"), !NM->IsPlayingBack() && Here >= Next - 1 && Here <= Next, FString::Printf(TEXT("bar %d of %d"), Here, Next));
		NM->PlaySourceBars(Next - 1, Next, true);
	});
	At(24, [NM, Next, Tell]()
	{
		const int32 Here = NM->GetSourceBar();
		Tell(TEXT("repeating"), NM->IsPlayingBack() && Here == Next - 1, FString::Printf(TEXT("bar %d of %d"), Here, Next));
		NM->PausePlayback();
	});
	// The score follows the sound of a recording, and playback goes on from there in the manner of that pianist.
	const auto* Heard = I.Recordings.FindByPredicate([](const FStudiedRecording& R) { return R.bHere && R.Profile && !R.Profile->Sound.empty(); });
	if (!Heard) return;
	const FString Id = Heard->Id;
	const auto Was = MakeShared<double>(0);
	At(25, [this, NM, Id, Bar = Heard->First]() { NM->SeekSourceBar(Bar + 4); HearRecording(Id); });
	At(31, [NM, Was]() { *Was = NM->GetCurrentBeat(); });
	At(35, [this, NM, Was, Id, Tell]()
	{
		const auto* R = NM->Interpreter.Find(Id);
		// Where the study of this recording says the pianist is four seconds later.
		const auto& Sound = R->Profile->Sound;
		const auto Beat = [&](size_t i) { return NM->SourceBeat(Sound[i].Bar) + Sound[i].Beat; };
		double Due = -1;
		for (size_t i = 0; i + 1 < Sound.size(); ++i)
		{
			if (Beat(i + 1) <= *Was || Beat(i + 1) <= Beat(i)) continue;
			const double Then = Sound[i].Time + (*Was - Beat(i)) / (Beat(i + 1) - Beat(i)) * (Sound[i+1].Time - Sound[i].Time) + 4;
			while (i + 2 < Sound.size() && Sound[i+1].Time < Then) ++i;
			Due = Beat(i) + (Beat(i + 1) - Beat(i)) * (Then - Sound[i].Time) / (Sound[i+1].Time - Sound[i].Time);
			break;
		}
		Tell(TEXT("following a recording"), NM->IsFollowing() && NM->GetCurrentBeat() > *Was + .5 && FMath::Abs(NM->GetCurrentBeat() - Due) < .5, FString::Printf(TEXT("from beat %.1f to %.1f in 4 s, the pianist was at %.1f"), *Was, NM->GetCurrentBeat(), Due));
		HearRecording(Id);
		NM->Interpreter.Scope = FInterpreter::EScope::Everywhere;
		NM->Interpreter.UseRecording(Id, 1);
		NM->Interpreter.Set(Interpretation::FindKnob("reference"), 100);
		NM->StartPlayback();
	});
	At(39, [NM, Tell]() { Tell(TEXT("playing after it"), NM->IsPlayingBack() && !NM->IsFollowing(), FString::Printf(TEXT("beat %.1f, waited %.0f ms"), NM->GetCurrentBeat(), NM->LastWait * 1000)); });
}
#endif
