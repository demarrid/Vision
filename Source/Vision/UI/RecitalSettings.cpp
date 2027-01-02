#include "UI/RecitalSettings.h"
#include "UI/RecitalTooltips.h"
#include "Async/Async.h"
#include "HAL/PlatformProcess.h"
#include "Misc/Compression.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Notation/Harmony.h"
#include "Notation/ScorePdf.h"

#include "Actors/PianoManager.h"
#include "Brushes/SlateRoundedBoxBrush.h"
#include "Engine/GameInstance.h"
#include "EngineUtils.h"
#include "Engine/Texture2D.h"
#include "ImageUtils.h"
#include "Widgets/Images/SImage.h"
#include "Subsystems/NoteManagerSubsystem.h"
#include "UI/MainMenuWidget.h"
#include "UI/RecitalStyle.h"
#include "UI/RecitalWidgets.h"
#include "UI/VisionActions.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SSlider.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SScaleBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/SLeafWidget.h"
#include "Rendering/DrawElements.h"
#include "Widgets/Text/STextBlock.h"
#include "VisionPaths.h"
#include "Kismet/KismetSystemLibrary.h"

namespace Recital
{
static TSharedRef<SWidget> Switch(FTest Read, FAction Click)
{
	static const FSlateRoundedBoxBrush Pill(FLinearColor::White, 13.f);
	static const FSlateRoundedBoxBrush Dot(FLinearColor::White, 10.f);
	const auto Slide = MakeShared<FGlide>(), Tint = MakeShared<FGlide>();
	const auto Left = [Read, Slide]() { return FMath::Max(.001f, Slide->To(Read() ? 1.f : 0.f, 18.f)); };
	return SNew(SLiveButton).ButtonStyle(FCoreStyle::Get(), "NoBorder").IsFocusable(false)
		.ContentPadding(FMargin(4, 7)).OnClicked_Lambda([Click](){ Click(); return FReply::Handled(); })
		[
			SNew(SBox).WidthOverride(52).HeightOverride(26)
			[
				SNew(SBorder).BorderImage(&Pill).Padding(3.f)
				.BorderBackgroundColor_Lambda([Read,Tint](){ return FMath::Lerp(Line, Brass, Tint->To(Read() ? 1.f : 0.f)); })
				[
					SNew(SHorizontalBox)
					+SHorizontalBox::Slot().FillWidth(TAttribute<float>::CreateLambda(Left))[SNew(SBox)]
					+SHorizontalBox::Slot().AutoWidth()[SNew(SBox).WidthOverride(20)[SNew(SBorder).BorderImage(&Dot).BorderBackgroundColor(Ink)]]
					+SHorizontalBox::Slot().FillWidth(TAttribute<float>::CreateLambda([Slide]() { return FMath::Max(.001f, 1.f - Slide->Value); }))[SNew(SBox)]
				]
			]
		];
}

/** Display multiplies the value for the readout. Decimals shows 1 or 2 places. Format, when given, writes the readout itself, such as a note name. */
static TSharedRef<SWidget> Slider(float& Value, float Low, float High, float Step, float Display, FString Unit, FAction Changed,
	int32 Decimals = 0, TFunction<FString(float)> Format = {}, TFunction<FString(float)> Tip = {})
{
	static const FSliderStyle Style = []()
	{
		FSliderStyle S;
		S.SetBarThickness(4.f);
		S.SetNormalBarImage(FSlateRoundedBoxBrush(Line, 2.f));
		S.SetHoveredBarImage(FSlateRoundedBoxBrush(Mist, 2.f));
		S.SetNormalThumbImage(FSlateRoundedBoxBrush(Brass, 8.f, FVector2f(16)));
		S.SetHoveredThumbImage(FSlateRoundedBoxBrush(Ivory, 9.f, FVector2f(18)));
		return S;
	}();
	return SNew(SHorizontalBox)
		+SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
		[
			SNew(SBox).WidthOverride(210)
			[
				SNew(SSlider).Style(&Style).IsFocusable(false).MinValue(Low).MaxValue(High)
				.Value_Lambda([&Value](){ return Value; })
				.OnValueChanged_Lambda([&Value, Low, High, Step, Changed](float V)
				{
					Value = FMath::Clamp(FMath::GridSnap(V, Step), Low, High);
					if (Changed) Changed();
				})
			]
		]
		+SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
		[
			SNew(SBox).WidthOverride(110).HAlign(HAlign_Right)
			[
				SNew(STextBlock).Font(Recital::UI(12,true)).ColorAndOpacity(Brass)
				.ToolTip(Recital::Tip(TAttribute<FText>::CreateLambda([&Value, Tip]() { return Tip ? FText::FromString(Tip(Value)) : FText::GetEmpty(); })))
				.Text_Lambda([&Value, Display, Unit, Decimals, Format]()
				{
					if (Format) return FText::FromString(Format(Value));
					const float Shown = Value * Display;
					const FString Number = Decimals <= 0 ? FString::FromInt(FMath::RoundToInt(Shown))
						: Decimals == 1 ? FString::Printf(TEXT("%.1f"), Shown) : FString::Printf(TEXT("%.2f"), Shown);
					return FText::FromString(Number + Unit);
				})
			]
		];
}
}

namespace Recital
{
/** "C4" for MIDI note 60. */
static FString NoteName(int32 Note)
{
	static const TCHAR* Names[] = {TEXT("C"),TEXT("C#"),TEXT("D"),TEXT("D#"),TEXT("E"),TEXT("F"),TEXT("F#"),TEXT("G"),TEXT("G#"),TEXT("A"),TEXT("A#"),TEXT("B")};
	Note = FMath::Clamp(Note, 0, 127);
	return FString::Printf(TEXT("%s%d"), Names[Note % 12], Note / 12 - 1);
}
}

TSharedRef<SWidget> URecitalSettings::RebuildWidget()
{
	return SAssignNew(Frame, SBox);
}

void URecitalSettings::ReleaseSlateResources(bool bReleaseChildren)
{
	Super::ReleaseSlateResources(bReleaseChildren);
	PageScroll.Reset();
	Frame.Reset();
}

void URecitalSettings::ExportSheetPDF(UNoteManagerSubsystem* NM, bool bAnnotated)
{
	if (bExporting) return;
	if (NM->GetBars().empty() || NM->GetSheet().empty())
	{
		PdfStatus = TEXT("Open a score first.");
		Refresh();
		return;
	}
	const FString Folder = VisionPaths::Data(TEXT("SheetExports"));
	IFileManager::Get().MakeDirectory(*Folder, true);
	const FString Stem = Folder / (FDateTime::Now().ToString(TEXT("%Y-%m-%d_%H-%M-%S")) +
		(bAnnotated ? TEXT("_analysis_") : TEXT("_score_")) + FGuid::NewGuid().ToString().Left(6));
	// Snapshot on the game thread so switching pieces cannot change the export.
	const auto* Printed = NM->GetPrinted();
	Performer::FScore Snapshot;
	if (Printed) Snapshot = *Printed;
	else { Snapshot.Sheet = NM->GetSheet(); Snapshot.Bars = NM->GetBars(); }
	const int32 Detail = bAnnotated ? (NM->Look.Analysis > 0 ? NM->Look.Analysis : 7) : 0;
	bExporting = true;
	PdfStatus = TEXT("Writing PDF...");
	Refresh();
	Async(EAsyncExecution::ThreadPool, [Weak = TWeakObjectPtr<URecitalSettings>(this), Score = MoveTemp(Snapshot), Detail, Stem, bPaper = bLetter, bBarNumbers = bPdfNumbers]()
	{
		auto Systems = Engraver::Layout(Score, 126.f);
		if (Detail) Harmony::Annotate(Systems, Harmony::Analyse(Score.Sheet, Score.Bars), Detail);
		const auto Font = [](const TCHAR* Name)
		{
			TArray<uint8> Bytes;
			FFileHelper::LoadFileToArray(Bytes, *(VisionPaths::Content(TEXT("Fonts")) / Name));
			return std::string(reinterpret_cast<const char*>(Bytes.GetData()), size_t(Bytes.Num()));
		};
		ScorePdf::FFonts Fonts;
		Fonts.Music = Font(TEXT("Bravura.otf"));
		const TCHAR* Names[] = {TEXT("Tinos-Regular.ttf"), TEXT("Tinos-Italic.ttf"), TEXT("Tinos-Bold.ttf"), TEXT("SourceSerif4-Regular.ttf"), TEXT("SourceSerif4-Semibold.ttf")};
		for (int32 I = 0; I < 5; ++I) Fonts.Faces[I] = Font(Names[I]);
		ScorePdf::FOptions Options;
		if (bPaper) { Options.Width = 612; Options.Height = 792; }
		Options.bNumbers = bBarNumbers;
		Options.Deflate = [](const std::string& Data)
		{
			int32 Size = FCompression::CompressMemoryBound(NAME_Zlib, int32(Data.size()));
			std::string Packed(size_t(Size), 0);
			if (!FCompression::CompressMemory(NAME_Zlib, Packed.data(), Size, Data.data(), int32(Data.size()))) return std::string();
			Packed.resize(size_t(Size));
			return Packed;
		};
		const std::string Pdf = ScorePdf::Write(Systems, Fonts, Options);
		TArray<uint8> Bytes;
		Bytes.Append(reinterpret_cast<const uint8*>(Pdf.data()), int32(Pdf.size()));
		const bool bOk = !Pdf.empty() && FFileHelper::SaveArrayToFile(Bytes, *(Stem + TEXT(".pdf")));
		if (!bOk) UE_LOG(LogTemp, Warning, TEXT("PDF export failed. %s"), Pdf.empty() ? TEXT("There is no music, or a font is missing.") : TEXT("The file could not be written."));
		AsyncTask(ENamedThreads::GameThread, [Weak, Stem, bOk]()
		{
			if (auto* Self = Weak.Get())
			{
				Self->bExporting = false;
				Self->PdfStatus = bOk ? TEXT("Saved as ") + Stem + TEXT(".pdf") : FString(TEXT("Could not save the PDF. Check that the disk has room, then try again."));
				Self->Refresh();
			}
		});
	});
}

void URecitalSettings::Refresh()
{
	using namespace Recital;
	auto* HUD = Menu.Get();
	auto* Game = HUD ? HUD->GetGameInstance() : nullptr;
	auto* NM = Game ? Game->GetSubsystem<UNoteManagerSubsystem>() : nullptr;
	if (!Frame || !NM) return;
	FPianoPreferences& Look = NM->Look;
	const auto Apply = [NM](){ NM->ApplyPreferences(); };
	NM->bTyping = Page == 4;
	const auto CloseSettings = [HUD](){ HUD->ToggleSettings(); };

	static const FSlateRoundedBoxBrush Base(Ink, 20.f, Line, 1.f);
	static const FSlateRoundedBoxBrush Left(Panel, FVector4(19,0,0,19));
	static const FSlateColorBrush Scrim(FLinearColor(.001f,.002f,.006f,.62f));
	const TCHAR* Pages[] = { TEXT("Piano Roll"), TEXT("Sheet Music"), TEXT("Playback"), TEXT("Cinematic"),
		TEXT("Presets"),TEXT("Keyboard"),TEXT("Light & Effects"),TEXT("Hands & Takes"),TEXT("Shortcuts"),TEXT("Updates & Extras") };
	const TCHAR* Icons[] = {TEXT("\uE9D2"),TEXT("\uE8A5"),TEXT("\uE768"),TEXT("\uE714"),
		TEXT("\uE790"),TEXT("\uE765"),TEXT("\uE706"),TEXT("\uE767"),TEXT("\uE7C9"),TEXT("\uE896")};
	const TCHAR* Help[] = {
		TEXT("Shape the ribbons and choose how notes move across the stage."),
		TEXT("Choose the notation shared by the keyboard strip and the cinematic score overlay."),
		TEXT("Mark a passage with [ and ] or repeat the entire piece with R."),
		TEXT("Watch a rendered piano, or the score in front of a room, a video or a recording of your own."),
		TEXT("Choose a starting point or save your own. Use 1 to 6 while playing."),
		TEXT("Label the keys and ribbons independently. Fit follows the range of the current piece."),
		TEXT("Tune the light cast by the notes and the spark at each strike, and the size of the interface."),
		TEXT("How loud each hand plays back, and where your takes are kept."),
		TEXT("Use these while playing. Press Escape to close a panel or leave cinema."),
		TEXT("Vision is free. New versions and extras are downloaded only when you ask for them.")
	};

	auto Nav = SNew(SVerticalBox);
	Nav->AddSlot().AutoHeight().Padding(13,0,0,4)[TextLabel(TEXT("VISION"),12,Brass,true,180)];
	Nav->AddSlot().AutoHeight().Padding(12,0,0,24)[Label(TEXT("Settings"),31,Ivory)];
	// Most used first. The numbers stay the same, so -ProbeSettings=N and OpenPage still name the same pages.
	for (int32 Index : {2,1,0,5,4,6,3,7,8,9})
	{
		const bool Here = Index==Page;
		auto Tab = Button(Pages[Index], [this,Index](){ if (Page == Index) return; Page=Index; PendingDelete=-1; Renaming=-1; bRestore=false; Refresh(); }, [this,Index](){return Page==Index;});
		Tab->SetContent(SNew(SHorizontalBox)
			+SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)[SNew(SBox).WidthOverride(37)[Glyph(Icons[Index],15,Here ? Brass : Mist)]]
			+SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center)[TextLabel(Pages[Index],13,Here ? Brass : Ivory,Here)]);
		Tab->SetHAlign(HAlign_Fill);
		Tab->SetBorderBackgroundColor(Here ? Color(TEXT("493C31")) : Panel);
		Nav->AddSlot().AutoHeight().Padding(0,2)[SNew(SBox).HeightOverride(44)[Tab]];
	}
	Nav->AddSlot().FillHeight(1)[SNew(SBox)];
	Nav->AddSlot().AutoHeight().Padding(2,8,2,14)[SNew(SHorizontalBox)
		+SHorizontalBox::Slot().AutoWidth().Padding(7,0,10,0)[Glyph(TEXT("\uE73E"),12,Jade)]
		+SHorizontalBox::Slot().FillWidth(1)[SNew(STextBlock).Font(Recital::UI(11)).ColorAndOpacity(Jade)
			.Text_Lambda([NM](){return FText::FromString(NM->bSavePending ? 
				(NM->SaveStatus.Contains(TEXT("failed")) ? NM->SaveStatus : FString(TEXT("Saving..."))) : FString(TEXT("Autosave on")));})]];
	// This goes back to the factory look, not to a preset, so it says so. It asks twice and can be undone.
	auto Restore = Button(bRestore ? TEXT("Reset? Press again") : TEXT("Reset all look settings"), [this,NM,Apply,HUD]()
	{
		if (bRestore)
		{
			HUD->RememberLook(TEXT("reset of all look settings"));
			NM->Look = FPianoPreferences();
			Apply();
			HUD->Toast(TEXT("All look settings are back to the factory look"), EVisionToast::Success, Vision::Hint(TEXT("Undo"), Vision::EAction::UndoLook), TEXT("Preset"));
		}
		bRestore = !bRestore;
		Refresh();
	});
	Restore->SetToolTip(Recital::Tip(FText::FromString(TEXT("Puts the roll, keyboard, sheet, light and cinematic settings back to how Vision comes. Your presets, files and sounds stay."))));
	Nav->AddSlot().AutoHeight()[Restore];

	auto Content = SNew(SVerticalBox);
	Content->AddSlot().AutoHeight()[SNew(SHorizontalBox)
		+SHorizontalBox::Slot().FillWidth(1)[Label(Pages[Page],30,Ivory)]
		+SHorizontalBox::Slot().AutoWidth().Padding(0,0,12,0).VAlign(VAlign_Center)[Button(TEXT("Quit Vision"),[HUD](){
			UKismetSystemLibrary::QuitGame(HUD, HUD->GetOwningPlayer(), EQuitPreference::Quit, false);
		})]
		+SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)[Button(TEXT("    Done    "),CloseSettings,{},true)]];
	Content->AddSlot().AutoHeight().Padding(0,7,0,19)[TextLabel(Help[Page],12,Mist)];
	Content->AddSlot().AutoHeight().Padding(0,0,0,12)[SNew(SHorizontalBox)
		+SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center)[TextLabel(TEXT("Master volume"),14,Ivory)]
		+SHorizontalBox::Slot().AutoWidth()[Slider(NM->Studio.MasterVolume,0,1,.01f,100,TEXT("%"),[NM](){ NM->ApplyVolume(); NM->QueueSave(); })]];
	Content->AddSlot().AutoHeight()[Rule()];
	auto Body = SNew(SVerticalBox);
	if (PageScroll && ShownPage >= 0) PageOffsets.Add(ShownPage, PageScroll->GetScrollOffset());
	ShownPage = Page;
	PageScroll = Recital::PanelScroll();
	PageScroll->AddSlot().Padding(0,0,12,3)[Body];
	PageScroll->SetScrollOffset(PageOffsets.FindRef(Page));
	Content->AddSlot().FillHeight(1).Padding(0,12,0,0)[PageScroll.ToSharedRef()];
	auto Row = [Body](const TCHAR* Caption,TSharedRef<SWidget> Control)
	{
		Body->AddSlot().AutoHeight()[SNew(SBox).HeightOverride(58)
			[SNew(SHorizontalBox)
				+SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center)[TextLabel(Caption)]
				+SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)[Control]]];
		Body->AddSlot().AutoHeight()[Rule()];
	};
	auto Hint = [Body](const TCHAR* Info)
	{
		Body->AddSlot().AutoHeight().Padding(0,13)[SNew(STextBlock).Font(Recital::UI(11)).ColorAndOpacity(Mist).AutoWrapText(true).Text(FText::FromString(Info))];
	};
	auto Toggle = [Row, Apply](const TCHAR* Caption, bool& Value)
	{
		Row(Caption, Switch([&Value](){return Value;}, [&Value,Apply](){ Value = !Value; Apply(); }));
	};
	const auto Choices = [](std::initializer_list<const TCHAR*> Names, TFunction<int32()> Get, TFunction<void(int32)> Set)
	{
		auto List = SNew(SHorizontalBox);
		int32 I = 0;
		for (const auto* Name : Names)
		{
			List->AddSlot().AutoWidth().Padding(4,0,0,0)[Button(Name, [Set,I](){Set(I);}, [Get,I](){return Get()==I;})];
			++I;
		}
		return List;
	};

	// Both settings pages use the very same controls and saved values. Cinematic
	// effects are deliberately outside this section; the regular view never glows.
	const auto Score = [&]()
	{
		Body->AddSlot().AutoHeight().Padding(0,20,0,4)[Label(TEXT("Sheet Appearance (Shared)"),20,Brass)];
		Hint(TEXT("Changes here apply to both the main sheet and cinematic score. Only cinematic mode adds light effects."));
		Row(*Vision::Hint(TEXT("Notes"), Vision::EAction::NoteDisplay), Choices({TEXT("Always shown"), TEXT("Appear when played"), TEXT("Faded, then lit")},
			[&Look](){return (Look.ScoreNotes + 1) % 3;}, [&Look,Apply](int32 I){Look.SetScoreNotes((I + 2) % 3); Apply();}));
		Row(TEXT("Faded note strength"), Slider(Look.FadedInk,.08f,.7f,.02f,100,TEXT("%"),Apply));
		Hint(TEXT("In Faded, then lit, waiting notes are pale. Once struck they stay lit until a repeat comes round to them again."));
		Row(TEXT("Moving line"), Switch([&Look](){return Look.bScoreLine;}, [&Look,Apply](){Look.bScoreLine = !Look.bScoreLine; Apply();}));
		Row(TEXT("Paper / overlay"), Choices({TEXT("Adaptive"), TEXT("Parchment"), TEXT("Midnight")},
			[&Look](){return Look.SheetTheme;}, [&Look,Apply](int32 I){Look.SheetTheme = I; Look.bDarkSheet = I == 2; Apply();}));
		Hint(TEXT("Adaptive keeps light paper in the main view and ivory ink over the cinematic background."));
		Row(TEXT("Staff size"), Slider(Look.SheetScale,.65f,1.35f,.05f,100,TEXT("%"),Apply));
		Toggle(TEXT("Two systems in main view"), Look.bTwoMainSystems);
		Toggle(TEXT("Two systems in cinematic view"), Look.bTwoSystems);
		const auto MeasureLimit = [&](const TCHAR* Caption, int32& Value)
		{
			Row(Caption, SNew(SHorizontalBox)
				+SHorizontalBox::Slot().AutoWidth().Padding(0,0,6,0)[Button(TEXT("Auto"), [&Value,Apply](){Value = 0; Apply();}, [&Value](){return Value == 0;})]
				+SHorizontalBox::Slot().AutoWidth()[Button(TEXT("\u2212"), [&Value,Apply](){Value = FMath::Max(1, Value - 1); Apply();})]
				+SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)[SNew(SBox).WidthOverride(52).HAlign(HAlign_Center)
					[SNew(STextBlock).Font(Recital::UI(13,true)).ColorAndOpacity(Brass).Text_Lambda([&Value](){return Value == 0 ? FText::FromString(TEXT("Auto")) : FText::AsNumber(Value);})]]
				+SHorizontalBox::Slot().AutoWidth()[Button(TEXT("+"), [&Value,Apply](){Value = FMath::Min(8, Value + 1); Apply();})]);
		};
		MeasureLimit(TEXT("Main view: measures / system"), Look.MainMeasures);
		MeasureLimit(TEXT("Cinematic: measures / system"), Look.CinemaMeasures);
		Hint(TEXT("Auto fits to the available width. A number caps the measures in each system; dense music can still wrap earlier. Two systems show up to twice that number per page."));
		Toggle(TEXT("Show piece title"), Look.bTitle);
		Toggle(TEXT("Colour played noteheads"), Look.bHighlight);
		Row(TEXT("Played-note colour"), Choices({TEXT("Adaptive"), TEXT("Piano palette"), TEXT("Custom"), TEXT("Match stem")},
			[&Look](){return Look.PlayedInk;}, [&Look,Apply](int32 I){Look.PlayedInk = I; Look.bHighlight = true; Apply();}));
		const auto Custom = [&Look,Apply](){ Look.PlayedInk = 2; Look.bHighlight = true; Apply(); };
		static const FSlateRoundedBoxBrush Swatch(FLinearColor::White, 5.f);
		Row(TEXT("Custom hue"), SNew(SHorizontalBox)
			+SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0,0,10,0)
			[SNew(SBox).WidthOverride(24).HeightOverride(24)[SNew(SBorder).BorderImage(&Swatch)
				.BorderBackgroundColor_Lambda([&Look](){return Look.CustomPlayedInk();})]]
			+SHorizontalBox::Slot().AutoWidth()[Slider(Look.PlayedHue,0,360,1,1,TEXT("\u00B0"),Custom)]);
		Row(TEXT("Custom saturation"), Slider(Look.PlayedSaturation,0,1,.02f,100,TEXT("%"),Custom));
		Row(TEXT("Custom brightness"), Slider(Look.PlayedBrightness,0,1,.02f,100,TEXT("%"),Custom));
		Hint(TEXT("Adaptive uses the original contrast-aware tints. Select the piano palette to match the roll, or adjust a custom colour. The custom swatch is the same in both views."));
		auto Theory = SNew(SHorizontalBox);
		const TCHAR* TheoryNames[] = {TEXT("Numerals"), TEXT("Chord symbols"), TEXT("Rhythm")};
		for (int32 I = 0; I < 3; ++I)
		{
			const int32 Flag = 1 << I;
			Theory->AddSlot().AutoWidth().Padding(4,0,0,0)[Button(TheoryNames[I], [&Look,Apply,Flag](){Look.Analysis ^= Flag; Apply();},
				[&Look,Flag](){return (Look.Analysis & Flag) != 0;})];
		}
		Row(*Vision::Hint(TEXT("Music theory"), Vision::EAction::Analysis), Theory);
		Hint(TEXT("Rhythm labels repeated patterns and hemiolas where detected. It does not change playback."));
	};
	const auto CinemaScoreEffects = [&]()
	{
		Body->AddSlot().AutoHeight().Padding(0,20,0,4)[Label(TEXT("Light on the Page (Cinematic Only)"),20,Brass)];
		Row(TEXT("Attack glow"), Slider(Look.NoteGlow,0,2,.05f,100,TEXT("%"),Apply));
		Toggle(TEXT("Full glow on marked attacks"), Look.bFullGlow);
		Row(TEXT("Full glow strength"), Slider(Look.FullGlow,.2f,2,.05f,100,TEXT("%"),Apply));
		Hint(TEXT("Faded notes keep a soft afterglow in cinema only. Full glow lights played notes and the staff, not waiting faded notes, on staccato, sforzando, tremolo and accents, in rising order. It grows with velocity and the number of notes struck."));
	};

	if (Page == 0)
	{
		auto Swatches = SNew(SHorizontalBox);
		static const FSlateRoundedBoxBrush Sample(FLinearColor::White, 3.f);
		const TCHAR* Names[] = {TEXT("Classic"), TEXT("Dusk"), TEXT("Gold"), TEXT("Pitch")};
		const TCHAR* Colors[] = {TEXT("53A7FF"),TEXT("61FC98"),TEXT("65CCED"),TEXT("FFB966"),
			TEXT("FFE1A7"),TEXT("E8B473"),TEXT("F18BBC"),TEXT("977DF8")};
		for (int32 I = 0; I < 4; ++I)
		{
			auto Chip = Button(Names[I], [&Look,Apply,I](){ Look.Palette = I; Apply(); }, [&Look,I](){ return Look.Palette == I; });
			auto Samples = SNew(SHorizontalBox);
			for (int32 K = 0; K < 2; ++K)
				Samples->AddSlot().AutoWidth().VAlign(VAlign_Center).Padding(0,0,2,0)
					[SNew(SBox).WidthOverride(6).HeightOverride(K ? 18 : 12)
					[SNew(SBorder).BorderImage(&Sample).BorderBackgroundColor(Color(Colors[2*I+K]))]];
			Samples->AddSlot().AutoWidth().Padding(6,0,0,0)[TextLabel(Names[I], 12, Ivory)];
			Chip->SetContent(Samples);
			Swatches->AddSlot().AutoWidth().Padding(5,0,0,0)[Chip];
		}
		for (int32 I : {4,5})
			Swatches->AddSlot().AutoWidth().Padding(5,0,0,0)[Button(I==4 ? TEXT("Hands") : TEXT("Gradient"),
				[&Look,Apply,I](){ Look.Palette=I; Apply(); },[&Look,I](){return Look.Palette==I;})];
		Row(TEXT("Palette"), Swatches);
		auto Hue = [&](const TCHAR* Name,float& Value)
		{
			static const FSlateRoundedBoxBrush Patch(FLinearColor::White,10.f);
			Row(Name,SNew(SHorizontalBox)
				+SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0,0,14,0)
				[SNew(SBox).WidthOverride(20).HeightOverride(20)[SNew(SBorder).BorderImage(&Patch)
					.BorderBackgroundColor_Lambda([&Value](){return FLinearColor(FMath::Fmod(Value,360.f),.9f,1.f).HSVToLinearRGB();})]]
				+SHorizontalBox::Slot().AutoWidth()[Slider(Value,0,360,1,1,TEXT("\u00B0"),[&Look,Apply](){if (Look.Palette<4) Look.Palette=4; Apply();})]);
		};
		Hue(TEXT("Left hand  /  low hue"),Look.LeftHue);
		Hue(TEXT("Right hand  /  high hue"),Look.RightHue);
		Toggle(TEXT("Show ribbons"),Look.bRoll);
		Row(TEXT("Playback motion"), Choices({TEXT("Falling"), TEXT("Rise on strike")},
			[&Look](){return int32(Look.bRise);}, [&Look,Apply](int32 I){Look.bRise = I == 1; Apply();}));
		Row(TEXT("Roll speed"), Slider(Look.Speed,100,500,10,1,TEXT(" cm/s"),Apply));
		Row(TEXT("Ribbon width"), Slider(Look.Width,.35f,1,.05f,100,TEXT("%"),Apply));
		Toggle(TEXT("Beat grid"), Look.bGrid);
		Toggle(TEXT("Bar numbers"), Look.bNumbers);
		Hint(TEXT("Drag a hue to use your own colours. Gradient blends them across the keyboard."));
	}
	else if (Page == 1)
	{
		Toggle(*Vision::Hint(TEXT("Show sheet above the keyboard"), Vision::EAction::ToggleSheet), Look.bSheet);
		Score();
		Row(TEXT("PDF paper"), Choices({TEXT("A4"), TEXT("Letter")}, [this](){ return int32(bLetter); }, [this](int32 I){ bLetter = I == 1; }));
		Row(TEXT("PDF measure numbers"), Choices({TEXT("Off"), TEXT("On")}, [this](){ return int32(bPdfNumbers); }, [this](int32 I){ bPdfNumbers = I == 1; }));
		Row(TEXT("Export PDF"), SNew(SHorizontalBox)
			+SHorizontalBox::Slot().AutoWidth()[Button(TEXT("Score only"), [this,NM](){ ExportSheetPDF(NM, false); })]
			+SHorizontalBox::Slot().AutoWidth().Padding(8,0)[Button(TEXT("Annotated"), [this,NM](){ ExportSheetPDF(NM, true); })]
			+SHorizontalBox::Slot().AutoWidth()[Button(TEXT("Folder"), [](){
				const FString Folder = VisionPaths::Data(TEXT("SheetExports"));
				IFileManager::Get().MakeDirectory(*Folder, true);
				FPlatformProcess::ExploreFolder(*Folder);
			})]);
		Hint(PdfStatus.IsEmpty() ? TEXT("Annotated uses the selected theory options, or all annotations when theory is off.") : *PdfStatus);
		if (HUD->Loaded.IsPdf())
		{
			Row(TEXT("Clock reader"), Button(TEXT("Clear Clock reading\u2026"), [HUD](){ HUD->AskClockReset(); }));
			Hint(TEXT("Clears the cached Clock reading of the current PDF, so its next open reads it afresh. Your current score and original file stay."));
		}
	}
	else if (Page == 2)
	{
		const auto Heading = [&](const TCHAR* Name) { Body->AddSlot().AutoHeight().Padding(0,16,0,4)[Label(Name,20,Brass)]; };
		// Speed lives in the transport. It is shown here so that the page is complete, not changed in two places.
		Row(TEXT("Speed"), SNew(STextBlock).Font(Recital::UI(13,true)).ColorAndOpacity(Brass).Text_Lambda([NM]()
		{
			return FText::FromString(NM->GetMode() == EVisionMode::Playback
				? FString::Printf(TEXT("%.0f%%   (tempo %.0f)"), NM->GetPlaybackRate() * 100.f, NM->GetCurrentTempo())
				: FString::Printf(TEXT("%.0f"), NM->GetCurrentTempo()));
		}));
		Hint(*FString::Printf(TEXT("Change the speed in the transport, or with %s and %s."), *Vision::KeyText(Vision::EAction::Slower), *Vision::KeyText(Vision::EAction::Faster)));
		Heading(TEXT("Practice"));
		Row(*Vision::Hint(TEXT("Wait for notes"), Vision::EAction::Practice),Choices({TEXT("Off"), TEXT("Both hands"),TEXT("Left"),TEXT("Right")},
			[&Look](){return Look.Practice;},[&Look,Apply](int32 I){Look.Practice=I; Apply();}));
		Hint(TEXT("Guided practice stops until you play the marked notes of the chosen hand. Only your keys sound for that hand."));
		// Which hands the playback sounds. It works through the hand volumes on Hands & takes, and says so.
		Row(TEXT("Hands that play back"),Choices({TEXT("Both"),TEXT("Left only"),TEXT("Right only"),TEXT("Neither")},
			[&Look](){return (Look.LeftTouch==0 ? 2 : 0) + (Look.RightTouch==0 ? 1 : 0);},
			[&Look,Apply](int32 I)
			{
				// Only a hand that changes is touched, so a volume of your own is kept.
				const auto MuteHand = [](float& Touch, bool bMute) { if (bMute) Touch = 0.f; else if (Touch == 0.f) Touch = 1.f; };
				MuteHand(Look.LeftTouch, (I & 2) != 0);
				MuteHand(Look.RightTouch, (I & 1) != 0);
				Apply();
			}));
		Hint(TEXT("This sets the left or right hand volume on Hands & takes to 0%, and back to 100% when you turn the hand on again."));
		Toggle(TEXT("Count-in before falling notes"), Look.bLead);
		Row(TEXT("Count-in length"),Slider(Look.LeadSeconds,.5f,5,.1f,1,TEXT(" s"),Apply,1));
		Heading(TEXT("Repeat a Passage"));
		Row(*Vision::Hint(TEXT("Loop"), Vision::EAction::LoopToggle),Switch([NM](){return NM->bLoop;},[NM](){NM->ToggleLoop();}));
		Row(TEXT("Loop points"),SNew(SHorizontalBox)
			+SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0,0,18,0)
			[SNew(STextBlock).Font(Recital::UI(12,true)).ColorAndOpacity(Brass).Text_Lambda([NM]()
			{
				return FText::FromString(NM->HasPerformance() ? FString::Printf(TEXT("%.1fs    \u2013    %.1fs"),NM->LoopStart(),NM->LoopEnd()) : FString(TEXT("Load a piece first")));
			})]
			+SHorizontalBox::Slot().AutoWidth()[Button(TEXT("Set A"),[NM](){NM->SetLoopPoint(false);})]
			+SHorizontalBox::Slot().AutoWidth().Padding(6,0)[Button(TEXT("Set B"),[NM](){NM->SetLoopPoint(true);})]
			+SHorizontalBox::Slot().AutoWidth()[Button(TEXT("Clear"),[NM](){NM->ClearLoop();})]);
		Heading(TEXT("Playing Style"));
		Row(*Vision::Hint(TEXT("How Expressive plays"), Vision::EAction::Interpretation), Button(TEXT("Open Interpretation"), [HUD](){ HUD->ShowInterpretation(true); }));
		Hint(TEXT("As written (Straight) keeps the timing and touch in the file. Expressive (ML) adds phrasing, timing and pedal worked out from the score, shaped under Interpretation. Switch with B or in the header."));
		Toggle(TEXT("Visual metronome"),Look.bPulse);
	}
	else if (Page==6)
	{
		Row(TEXT("Ribbon brightness"),Slider(Look.Glow,.2f,2,.05f,100,TEXT("%"),Apply));
		Row(TEXT("Bloom"),Slider(Look.Bloom,0,1.5f,.01f,100,TEXT("%"),Apply));
		Toggle(TEXT("Strike sparks"), Look.bSparks);
		Row(TEXT("Spark brightness"),Slider(Look.SparkLevel,.1f,2,.05f,100,TEXT("%"),Apply));
		Row(TEXT("Spark fade"),Slider(Look.SparkTail,.1f,2,.05f,1,TEXT(" s"),Apply,2));
		Toggle(TEXT("Reflected light"), Look.bBounce);
		Body->AddSlot().AutoHeight().Padding(0,16,0,4)[Label(TEXT("Interface"),20,Brass)];
		// Applied by the HUD to every panel and the header at once, and saved with the other settings.
		Row(TEXT("Text and UI size"), Slider(NM->Studio.UIScale,.8f,1.5f,.05f,100,TEXT("%"),[NM](){ NM->QueueSave(); }));
		Row(TEXT("Animated controls"), Switch([NM](){return NM->Studio.bMotion;},[NM](){NM->Studio.bMotion=!NM->Studio.bMotion; NM->QueueSave();}));
		for (TActorIterator<APianoManager> It(GetWorld()); It; ++It)
		{
			TWeakObjectPtr<APianoManager> Stage(*It);
			Row(TEXT("Lighting     F6"), Choices({TEXT("Lumen"), TEXT("ReSTIR"), TEXT("SSGI"), TEXT("SSAO")},
				[Stage](){return Stage.IsValid() ? Stage->LightingMode() : -1;},
				[Stage](int32 I){if (Stage.IsValid()) Stage->ChangeLighting(I);}));
			Row(TEXT("Perspective sky     F7"), Switch([Stage](){return Stage.IsValid() && Stage->IsSkyView();},
				[Stage](){if (Stage.IsValid()) Stage->ToggleSky();}));
			break;
		}
	}
	else if (Page==3)
	{
		Row(TEXT("Cinematic mode     F9"), Switch([NM](){return NM->bCinema;},[HUD](){HUD->ToggleCinema();}));
		Row(TEXT("Sheet appearance (shared)"), Button(TEXT("Notes, colour & layout"), [this](){
			Page = 1; PendingDelete = -1; Renaming = -1; bRestore = false; Refresh();
		}));

		auto Select = [NM,HUD](int32 I)
		{
			NM->Look.Scene = I;
			NM->QueueSave();
			if (!NM->bCinema && !NM->IsRecording()) HUD->ToggleCinema();
		};
		const TCHAR* Names[] = {TEXT("Stage Grand"), TEXT("Home Grand"), TEXT("Home Upright"), TEXT("Grand Library")};
		if (Previews.IsEmpty())
		{
			Previews.SetNum(4);
			for (int32 I=0; I<4; ++I)
			{
				const FString File = FString(Names[I]).Replace(TEXT(" "),TEXT("")) + TEXT(".png");
				auto* Photo = FImageUtils::ImportFileAsTexture2D(VisionPaths::Content(TEXT("RecitalScenes"))/File);
				Previews[I].SetResourceObject(Photo);
				Previews[I].DrawAs = ESlateBrushDrawType::Image;
			}
		}
		auto Rooms = SNew(SHorizontalBox);
		for (int32 I=0; I<4; ++I)
		{
			auto Active = [NM,I](){ return NM->Look.Scene==I+1; };
			auto Card = Button(Names[I],[Select,I](){Select(I+1);},Active);
			Card->SetContentPadding(FMargin(5,5,5,9));
			Card->SetHAlign(HAlign_Fill);
			Card->SetContent(SNew(SVerticalBox)
				+SVerticalBox::Slot().AutoHeight()[SNew(SBox).HeightOverride(96)[SNew(SImage).Image(&Previews[I])]]
				+SVerticalBox::Slot().AutoHeight().Padding(0,8,0,0).HAlign(HAlign_Center)
				[SNew(STextBlock).Font(Recital::UI(12,true)).Text(FText::FromString(Names[I]))
					.ColorAndOpacity_Lambda([Active]()->FSlateColor{return Active() ? Brass : Ivory;})]);
			Rooms->AddSlot().FillWidth(1).Padding(I ? 8.f : 0.f,0,0,0)[Card];
		}
		Body->AddSlot().AutoHeight().Padding(0,14,0,6)[Rooms];
		Row(TEXT("Scene camera"), Choices({TEXT("Fixed"), TEXT("Slow pan and zoom")},
			[NM](){return int32(NM->Look.bSceneMotion);},
			[NM](int32 I){NM->Look.bSceneMotion = I!=0; NM->QueueSave();}));
		Row(TEXT("Sheet music with a background"), Button(TEXT("Score view"), [Select](){Select(0);},
			[NM](){return NM->Look.Scene==0;}));
		Row(TEXT("Behind the score"), Choices({TEXT("Dark stage / video"), TEXT("Stage"), TEXT("Home"), TEXT("Upright"), TEXT("Library")},
			[NM](){return NM->Look.Room;}, [NM,Select](int32 I){NM->Look.Room = I; Select(0);}));
		auto Pick = Button(TEXT("Video or audio"), [HUD](){HUD->ChooseMedia(false);});
		Pick->SetEnabled(TAttribute<bool>::CreateLambda([NM](){return !NM->IsRecording() && !NM->bMatching;}));
		auto Match = Button(TEXT("Follow a recording"), [HUD](){HUD->ChooseMedia(true);});
		Match->SetToolTip(Recital::Tip(FText::FromString(TEXT("Choose a video or audio recording of this piece. The notes then follow its timing (matching a performance)."))));
		Match->SetEnabled(TAttribute<bool>::CreateLambda([NM](){return NM->HasPerformance() && !NM->bMatching && !NM->IsRecording();}));
		auto Clear = Button(TEXT("Clear"), [HUD](){HUD->RemoveMedia();});
		Clear->SetToolTip(Recital::Tip(FText::FromString(TEXT("Remove the video and audio, go back to the timing of the file and unlock As written and Expressive."))));
		Clear->SetEnabled(TAttribute<bool>::CreateLambda([HUD,NM](){return !NM->IsRecording() && (HUD->HasMedia() || NM->IsMatched() || NM->bMatching);}));
		Row(TEXT("Local media"), SNew(SHorizontalBox)
			+SHorizontalBox::Slot().AutoWidth()[Pick]
			+SHorizontalBox::Slot().AutoWidth().Padding(5,0)[Match]
			+SHorizontalBox::Slot().AutoWidth()[Clear]);
		Body->AddSlot().AutoHeight()[SNew(SBox).HeightOverride(52).VAlign(VAlign_Center)
			[SNew(STextBlock).Font(Font(12,true)).AutoWrapText(true).ColorAndOpacity(Jade).Text_Lambda([HUD,NM]()
			{
				if (!HUD->MediaStatus.IsEmpty()) return FText::FromString(HUD->MediaStatus);
				if (NM->Look.Scene) return FText::FromString(TEXT("Play live or press Space for playback. Score view restores notation and its background."));
				return FText::FromString(NM->HasPerformance() ? TEXT("A file is heard instead of the piano. Use Follow a recording for a recording of this piece, so that the notes follow it.") :
					TEXT("A file is heard instead of the piano. Import a score first to match a performance."));
			})]];
		Row(TEXT("Sound with a file"), Choices({TEXT("File only"), TEXT("File and piano"), TEXT("Piano only")},
			[HUD](){return HUD->MediaMix;}, [HUD](int32 I){HUD->MediaMix = I;}));
		Row(TEXT("Background brightness"), Slider(Look.VideoLight,.05f,.9f,.05f,100,TEXT("%"),Apply));
		Row(TEXT("Media offset"), Slider(HUD->VideoOffset,-2,2,.01f,1000,TEXT(" ms"),{}));
		Row(TEXT("Hide controls after"),Slider(Look.HideDelay,1,10,.5f,1,TEXT(" s"),Apply,1));
		Score();
		CinemaScoreEffects();
	}
	else if (Page==4)
	{
		Body->AddSlot().AutoHeight().Padding(0,5)[PresetBrowser(NM)];
	}
	else if (Page==5)
	{
		auto Labels = [&](const TCHAR* Name,int32& Mode)
		{
			Row(Name,Choices({TEXT("Off"),TEXT("C only"),TEXT("ABC"),TEXT("C4"),TEXT("Do re mi"),TEXT("Typing")},
				[&Mode](){return Mode;},[&Mode,Apply](int32 I){Mode=I; Apply();}));
		};
		Labels(TEXT("Key labels"),Look.KeyLabels);
		Labels(TEXT("Ribbon labels"),Look.RollLabels);
		Row(TEXT("Keyboard framing"),Choices({TEXT("88 keys"),TEXT("Fit piece"),TEXT("Centre")},
			[&Look](){return Look.Zoom;},[&Look,Apply](int32 I){Look.Zoom=I; Apply();}));
		Row(TEXT("Hand split"),Slider(Look.Split,21,108,1,1,TEXT(""),Apply,0,
			[](float V) { return TEXT("at ") + NoteName(FMath::RoundToInt32(V)); },
			[](float V) { return FString::Printf(TEXT("MIDI note %d. Lower notes are the left hand."), FMath::RoundToInt32(V)); }));
		Toggle(TEXT("Sustain indicator"),Look.bPedal);
		Toggle(TEXT("Play with computer keys"),Look.bKeys);
		Row(*FString::Printf(TEXT("Computer piano starts at (%s, %s)"), *Vision::KeyText(Vision::EAction::OctaveDown), *Vision::KeyText(Vision::EAction::OctaveUp)),
			Slider(Look.Octave,1,6,1,1,TEXT(""),Apply,0,
			[](float V) { return NoteName(12 * (1 + FMath::RoundToInt32(V))); },
			[](float V) { return FString::Printf(TEXT("A plays MIDI note %d"), 12 * (1 + FMath::RoundToInt32(V))); }));
		Row(TEXT("Computer piano loudness"),Slider(Look.TypingTouch,1,127,1,1,TEXT(" of 127"),Apply,0,{},
			[](float V) { return FString::Printf(TEXT("Every computer key plays at MIDI velocity %d"), FMath::RoundToInt32(V)); }));
		Hint(TEXT("Hand split applies when the file has no hand assignments. Sky view always uses the full keyboard."));
	}
	else if (Page==7)
	{
		Row(TEXT("Left hand volume"),Slider(Look.LeftTouch,0,1.5f,.05f,100,TEXT("%"),Apply));
		Row(TEXT("Right hand volume"),Slider(Look.RightTouch,0,1.5f,.05f,100,TEXT("%"),Apply));
		Row(TEXT("Volume of what you play live"),Slider(Look.LiveTouch,0,1.5f,.05f,100,TEXT("%"),Apply));
		Hint(TEXT("Set a hand to 0% to practise it yourself. Hands that play back on the Playback page does the same in one click."));
		Row(TEXT("Autosave recorded takes"),Switch([NM](){return NM->Studio.bSaveTakes;},[NM](){NM->Studio.bSaveTakes=!NM->Studio.bSaveTakes; NM->QueueSave();}));
		auto Browse = Button(TEXT("Open a take"),[HUD](){ HUD->ToggleSettings(); HUD->ChooseScore(false,true); });
		Browse->SetEnabled(TAttribute<bool>::CreateLambda([NM](){ return !NM->IsRecording(); }));
		Row(TEXT("Performance     Ctrl + S"),SNew(SHorizontalBox)
			+SHorizontalBox::Slot().AutoWidth().Padding(0,0,7,0)[Browse]
			+SHorizontalBox::Slot().AutoWidth()[Button(TEXT("Save MIDI"),[NM](){NM->SaveMidi();})]);
		Body->AddSlot().AutoHeight().Padding(0,13)[SNew(STextBlock).Font(Recital::UI(12)).ColorAndOpacity(Jade)
			.Text_Lambda([NM](){return FText::FromString(NM->MidiStatus.IsEmpty() ? FString(TEXT("Takes update every five seconds and when recording ends.")) : NM->MidiStatus);})];
		Hint(TEXT("Open a take again with F2, or from the list above."));
		Hint(TEXT("Velocity controls affect the monitor. Recordings keep the original touch."));
	}
	else if (Page==9)
	{
		Body->AddSlot().AutoHeight().Padding(0,5)[ReleasePage(NM)];
	}
	else
	{
		// Written from the same table that reads the keys, so it cannot fall behind.
		TArray<const TCHAR*> Groups;
		for (const Vision::FActionInfo& Info : Vision::Actions()) if (!Groups.Contains(Info.Group)) Groups.Add(Info.Group);
		for (const TCHAR* Group : Groups)
		{
			Body->AddSlot().AutoHeight().Padding(0,14,0,8)[Label(Group,20,Brass)];
			for (const Vision::FActionInfo& Info : Vision::Actions())
			{
				if (FCString::Strcmp(Info.Group, Group) != 0) continue;
				Body->AddSlot().AutoHeight().Padding(0,0,0,8)[SNew(SHorizontalBox)
					+SHorizontalBox::Slot().AutoWidth()[SNew(SBox).WidthOverride(190)[TextLabel(Vision::KeyText(Info.Id),13,Jade,true)]]
					+SHorizontalBox::Slot().FillWidth(1)[TextLabel(Info.Name,13)]
					+SHorizontalBox::Slot().AutoWidth().Padding(12,0,0,0)[SNew(SBox).WidthOverride(300)
						[SNew(STextBlock).Font(Recital::UI(12)).ColorAndOpacity(Mist).AutoWrapText(true).Text(FText::FromString(Vision::Where(Info)))]]];
			}
			Body->AddSlot().AutoHeight().Padding(0,5)[Rule()];
		}
		Body->AddSlot().AutoHeight().Padding(0,14,0,8)[Label(TEXT("Computer piano"),20,Brass)];
		FString White, Black;
		for (const Vision::FPianoKey& Piano : Vision::ComputerPianoKeys())
		{
			static const bool bBlack[12] = {false,true,false,true,false,false,true,false,true,false,true,false};
			FString& KeysRow = bBlack[Piano.Offset % 12] ? Black : White;
			KeysRow += (KeysRow.IsEmpty() ? TEXT("") : TEXT(" ")) + Piano.Key.GetDisplayName().ToString();
		}
		Body->AddSlot().AutoHeight().Padding(0,0,0,8)[SNew(SHorizontalBox)
			+SHorizontalBox::Slot().AutoWidth()[SNew(SBox).WidthOverride(190)[TextLabel(White,13,Jade,true)]]
			+SHorizontalBox::Slot().FillWidth(1)[TextLabel(TEXT("White keys, from C"),13)]];
		Body->AddSlot().AutoHeight().Padding(0,0,0,8)[SNew(SHorizontalBox)
			+SHorizontalBox::Slot().AutoWidth()[SNew(SBox).WidthOverride(190)[TextLabel(Black,13,Jade,true)]]
			+SHorizontalBox::Slot().FillWidth(1)[TextLabel(TEXT("Black keys"),13)]];
		Hint(TEXT("The computer piano plays while \"Play with computer keys\" is on and no panel is open. Letters held with Ctrl, Alt or Shift are commands, not notes."));
	}

	Frame->SetContent(SNew(SBorder).BorderImage(&Scrim).Padding(28.f)
		[ SNew(SScaleBox).Stretch(EStretch::ScaleToFit).StretchDirection(EStretchDirection::DownOnly)
			[ SNew(SBox).WidthOverride(1120).HeightOverride(752)
				[ SNew(SBorder).BorderImage(&Base).Padding(1)
					[ SNew(SHorizontalBox)
						+SHorizontalBox::Slot().AutoWidth()[SNew(SBox).WidthOverride(265)[SNew(SBorder).BorderImage(&Left).Padding(24,32)[Nav]]]
						+SHorizontalBox::Slot().FillWidth(1).Padding(36,32)[Content] ] ] ] ]);
}
