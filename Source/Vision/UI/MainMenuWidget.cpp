#include "UI/MainMenuWidget.h"
#include "UI/Kit/Tokens.h"
#include "Components/NativeWidgetHost.h"
#include "UI/RecitalTooltips.h"
#include "UI/RecitalSections.h"
#include "UI/RecitalInterpretation.h"
#include "UI/RecitalSound.h"
#include "UI/PdfReaderCard.h"
#include "UI/RecitalSettings.h"
#include "UI/RecitalStyle.h"
#include "GameFramework/PlayerController.h"
#include "MediaPlayer.h"
#include "MediaTexture.h"

#include "Async/Async.h"
#include "Blueprint/WidgetTree.h"
#include "TimerManager.h"
#include "Framework/Application/SlateApplication.h"
#include "Components/MidiInputComponent.h"
#include "Components/Button.h"
#include "Components/Border.h"
#include "Components/CanvasPanel.h"
#include "Components/CanvasPanelSlot.h"
#include "Components/HorizontalBox.h"
#include "Components/HorizontalBoxSlot.h"
#include "Components/ScaleBox.h"
#include "Components/SizeBox.h"
#include "Brushes/SlateRoundedBoxBrush.h"
#include "Components/VerticalBox.h"
#include "Components/VerticalBoxSlot.h"
#include "EngineUtils.h"
#include "Components/ComboBoxString.h"
#include "Components/TextBlock.h"
#include "MIDIDeviceManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Parsing/SheetMusicParser.h"
#include "Subsystems/NoteManagerSubsystem.h"
#include "UI/RollNumbersWidget.h"
#include "UI/SheetMusicWidget.h"
#include "VisionDialogs.h"

// ---------------------------------------------------------------------------
// C++ UI construction (no Blueprint dependency)
// ---------------------------------------------------------------------------

UPianoDevicePicker::UPianoDevicePicker(const FObjectInitializer& Initializer) : Super(Initializer)
{
	InitFont(Recital::UI(13,true));
	InitForegroundColor(Recital::Ink);
	InitIsFocusable(false);
}

TSharedRef<SWidget> UMainMenuWidget::RebuildWidget()
{
	if (WidgetTree && !WidgetTree->RootWidget)
	{
		BuildUI();
	}
	return Super::RebuildWidget();
}

void PlayVisionClick();
void UPianoButton::ClickSound() { PlayVisionClick(); }

UButton* UMainMenuWidget::MakeButton(const FString& Label, UTextBlock** OutLabel)
{
	UButton* Btn = WidgetTree->ConstructWidget<UPianoButton>();

	UTextBlock* Txt = WidgetTree->ConstructWidget<UTextBlock>(UTextBlock::StaticClass());
	Txt->SetText(FText::FromString(Label));
	const bool Symbol = Label.Len() == 1 && Label[0] >= 0xE000;
	const bool Record = Label == TEXT("\uE7C8") || Label == TEXT("\uE71A");
	const bool Primary = Label == TEXT("\uE768");
	Txt->SetFont(Symbol ? Recital::Icon(Primary ? 17.f : 16.f) : Recital::UI(12,true));
	Txt->SetColorAndOpacity(FSlateColor(Primary ? Recital::Ink : Record ? Recital::Color(TEXT("FF948B")) : Recital::Ivory));
	FButtonStyle Style = Btn->GetStyle();
	const FLinearColor Base = Record ? Recital::Color(TEXT("37232C")) : Recital::Panel;
	const FVector4 Shape = Primary ? FVector4(16,16,3,16) : Record ? FVector4(22) : FVector4(3,18,3,18);
	Style.Normal = FSlateRoundedBoxBrush(Primary ? Recital::Brass : Base, Shape, Primary ? Recital::Brass : Recital::Line, 1.f);
	Style.Hovered = FSlateRoundedBoxBrush(Primary ? Recital::Ivory : Recital::HoverFace, Shape, Recital::Brass, 1.f);
	Style.Pressed = FSlateRoundedBoxBrush(Primary ? Recital::Jade : Recital::Ink, Shape);
	Style.NormalPadding = Style.PressedPadding = FMargin(13.f,12.f);
	if(bLacquer){
        const Lacquer::FTheme P;
        Txt->SetFont(Symbol?Lacquer::Icon():Lacquer::SettingsControlFont());
        Txt->SetColorAndOpacity(FSlateColor(Primary?P.Base:Record?P.Coral:P.Ivory));
        Style.Normal=FSlateRoundedBoxBrush(Primary?P.Copper:P.Raised,Lacquer::T::ControlRadius,P.Edge,Lacquer::T::Hair);
        Style.Hovered=FSlateRoundedBoxBrush(Primary?P.Copper:P.Hover,Lacquer::T::ControlRadius,P.Copper,Lacquer::T::Hair);
        Style.Pressed=FSlateRoundedBoxBrush(P.Well,Lacquer::T::ControlRadius,P.Copper,Lacquer::T::Hair);
        Style.NormalPadding=Style.PressedPadding=FMargin(Lacquer::T::S12,Lacquer::T::S8);
    }
    Btn->SetStyle(Style);
	Btn->AddChild(Txt);

	if (OutLabel) *OutLabel = Txt;
	return Btn;
}

void UMainMenuWidget::BuildUI()
{
	UCanvasPanel* Root = WidgetTree->ConstructWidget<UCanvasPanel>(
		UCanvasPanel::StaticClass(), TEXT("RootCanvas"));
	WidgetTree->RootWidget = Root;
    bLacquer=!FParse::Param(FCommandLine::Get(),TEXT("OldInterface"))&&!FParse::Param(FCommandLine::Get(),TEXT("ProbeKit"))&&!FParse::Param(FCommandLine::Get(),TEXT("ProbeKitBar"))&&!FParse::Param(FCommandLine::Get(),TEXT("ProbeKitBottom"))&&!FParse::Param(FCommandLine::Get(),TEXT("ProbeKitContrast"));

	// Behind everything else, over the scene.
	auto* Numbers = WidgetTree->ConstructWidget<URollNumbersWidget>();
	Numbers->SetVisibility(ESlateVisibility::HitTestInvisible);
	auto* NumbersSlot = Root->AddChildToCanvas(Numbers);
	NumbersSlot->SetAnchors(FAnchors(0.f,0.f,1.f,1.f));
	NumbersSlot->SetOffsets(FMargin(0.f));

	auto* Panel = WidgetTree->ConstructWidget<UBorder>();
	Header = Panel;
	Panel->SetBrushColor(Recital::Ink);
	Panel->SetPadding(FMargin(20.f, 9.f));
	auto* Dock = Root->AddChildToCanvas(Panel);
	Dock->SetAnchors(FAnchors(0.f,0.f,1.f,0.f));
	Dock->SetOffsets(FMargin(0.f,0.f,0.f,86.f));
	auto* Fit = WidgetTree->ConstructWidget<UScaleBox>();
	Fit->SetStretch(EStretch::ScaleToFit);
	Fit->SetStretchDirection(EStretchDirection::DownOnly);
	Panel->AddChild(Fit);
	auto* Row = WidgetTree->ConstructWidget<UHorizontalBox>();
	Fit->AddChild(Row);
	HeaderRow = Row;
	auto AddBtn = [&](UWidget* Widget, float Gap = 6.f)
	{
		auto* Cell = Row->AddChildToHorizontalBox(Widget);
		Cell->SetVerticalAlignment(VAlign_Center);
		Cell->SetPadding(FMargin(0.f,0.f,Gap,0.f));
	};
	auto Label = [&](const TCHAR* Text, int32 Size, FLinearColor Color)
	{
		auto* T = WidgetTree->ConstructWidget<UTextBlock>();
		T->SetText(FText::FromString(Text));
		T->SetFont(Size >= 21 ? Recital::Font(Size) : Recital::UI(Size, Size<=11, Size<=11 ? 70 : 0));
		T->SetColorAndOpacity(FSlateColor(Color));
		return T;
	};
	const FLinearColor Mint = Recital::Brass, Muted = Recital::Mist;
	// A small fan of organ pipes beside the engraved wordmark.
	for (int32 H : {15, 27, 40, 31, 21})
	{
		auto* Box = WidgetTree->ConstructWidget<USizeBox>();
		Box->SetWidthOverride(4.f);
		Box->SetHeightOverride(H);
		auto* Pipe = WidgetTree->ConstructWidget<UBorder>();
		Pipe->SetBrush(FSlateRoundedBoxBrush(H > 25 ? Mint : Recital::Ivory, 2.f));
		Box->AddChild(Pipe);
		Box->SetRenderTransformPivot(FVector2D(.5, 1.));
		Pipes.Add(Box);
		AddBtn(Box, H == 21 ? 11.f : 3.f);
	}
	AddBtn(Label(TEXT("Vision"), 28, Recital::Ivory), 22.f);
	// A thin upright line between groups of controls.
	auto Divider = [&]()
	{
		auto* Box = WidgetTree->ConstructWidget<USizeBox>();
		Box->SetWidthOverride(1.f);
		Box->SetHeightOverride(40.f);
		auto* Stroke = WidgetTree->ConstructWidget<UBorder>();
		Stroke->SetBrushColor(Recital::Line);
		Box->AddChild(Stroke);
		AddBtn(Box, 14.f);
	};
	// A control that is a choice of one: the chosen segment is filled, so it reads without colour.
	auto Segments = [&](std::initializer_list<TObjectPtr<UButton>*> Targets, std::initializer_list<const TCHAR*> Names, float Gap)
	{
		auto* Frame = WidgetTree->ConstructWidget<UBorder>();
		Frame->SetBrush(FSlateRoundedBoxBrush(Recital::Panel, FVector4(2,19,2,19)));
		Frame->SetPadding(FMargin(3.f));
		auto* Choices = WidgetTree->ConstructWidget<UHorizontalBox>();
		Frame->AddChild(Choices);
		const TCHAR* const* Name = Names.begin();
		for (TObjectPtr<UButton>* Target : Targets)
		{
			*Target = MakeButton(*Name++);
			Choices->AddChildToHorizontalBox(*Target);
		}
		AddBtn(Frame, Gap);
	};
	// An icon with its name beside it. The name folds away on a narrow window.
	auto Tool = [&](const TCHAR* Symbol, const TCHAR* Name, const FString& Tip, float Gap = 6.f, TObjectPtr<UTextBlock>* OutName = nullptr)
	{
		UTextBlock* Mark = nullptr;
		UButton* Btn = MakeButton(Symbol, &Mark);
		Btn->RemoveChild(Mark);
		auto* Pair = WidgetTree->ConstructWidget<UHorizontalBox>();
		Pair->AddChildToHorizontalBox(Mark)->SetVerticalAlignment(VAlign_Center);
		auto* Words = WidgetTree->ConstructWidget<UTextBlock>();
		Words->SetText(FText::FromString(Name));
		Words->SetFont(Recital::UI(12, true));
		Words->SetColorAndOpacity(FSlateColor(Recital::Ivory));
		auto* WordsSlot = Pair->AddChildToHorizontalBox(Words);
		WordsSlot->SetVerticalAlignment(VAlign_Center);
		WordsSlot->SetPadding(FMargin(8.f, 0.f, 0.f, 0.f));
		Btn->AddChild(Pair);
		FButtonStyle Style = Btn->GetStyle();
		Style.NormalPadding = Style.PressedPadding = FMargin(12.f, 10.f);
		Btn->SetStyle(Style);
		Recital::SetTip(Btn, FText::FromString(Tip));
		ToolNames.Add(Words);
		if (OutName) *OutName = Words;
		AddBtn(Btn, Gap);
		return Btn;
	};

	// Mode: one at a time, and a click switches it.
	Segments({&BtnLiveMode, &BtnPlaybackMode, &BtnStartRecord}, {TEXT("Live"), TEXT("Playback"), TEXT("Record")}, 14.f);
	Recital::SetTip(BtnLiveMode, FText::FromString(Vision::Hint(TEXT("Live: play your piano or the computer keys"), Vision::EAction::Live)));
	Recital::SetTip(BtnPlaybackMode, FText::FromString(Vision::Hint(TEXT("Playback: play the open score or take"), Vision::EAction::PlayPause)));
	Recital::SetTip(BtnStartRecord, FText::FromString(Vision::Hint(TEXT("Record a take, and click again to finish"), Vision::EAction::Record)));
	Divider();
	// File.
	BtnImportScore = Tool(TEXT("\uE8E5"), TEXT("Open"), Vision::Hint(TEXT("Open a PDF, MIDI or MusicXML file"), Vision::EAction::Open));
	BtnSections = Tool(TEXT("\uE8F1"), TEXT("Library"), Vision::Hint(TEXT("Score library: open saved scores and organize sections in folders"), Vision::EAction::Sheets));
	BtnSave = Tool(TEXT("\uE74E"), TEXT("Save"), Vision::Hint(Vision::EAction::Save), 14.f);
	Divider();
	// Playback style.
	Segments({&BtnStraight, &BtnML}, {TEXT("As written"), TEXT("Expressive")}, 14.f);
	Recital::SetTip(BtnStraight, FText::FromString(Vision::Hint(TEXT("As written (Straight): the timing and touch in the file, or the written rhythm"), Vision::EAction::Style)));
	Recital::SetTip(BtnML, FText::FromString(Vision::Hint(TEXT("Expressive (ML): phrasing, timing, touch and pedal worked out from the score. Shape it in Interpretation"), Vision::EAction::Style)));
	Divider();
	// Panels.
	BtnInterpretation = Tool(TEXT("\uE8D6"), TEXT("Interpretation"), Vision::Hint(TEXT("Interpretation: how Expressive plays, from styles and controls"), Vision::EAction::Interpretation));
	BtnSound = Tool(TEXT("\uE767"), TEXT("Sound"), Vision::Hint(TEXT("Sound: piano, lid, room, distance and recording"), Vision::EAction::Sound) + TEXT("\n") + Vision::Hint(Vision::EAction::CompareSound));
	BtnCinema = Tool(TEXT("\uE714"), TEXT("Cinematic"), Vision::Hint(TEXT("Cinematic mode: the score or a rendered piano fills the screen"), Vision::EAction::Cinema), 22.f, &TxtCinema);
	SelectedPerformance = SelectedMode = -1;

	// The piece, and what is going on with it, as badges that never replace the title.
	auto* Title = WidgetTree->ConstructWidget<UVerticalBox>();
	TxtPiece = Label(TEXT(""),13,Recital::Ivory);
	TxtPiece->SetFont(Recital::Font(16,true));
	TxtPiece->SetMinDesiredWidth(250.f);
	Title->AddChildToVerticalBox(TxtPiece);
	auto* BadgeRow = WidgetTree->ConstructWidget<UHorizontalBox>();
	for (int32 I = 0; I < NumBadges; ++I)
	{
		auto* Badge = WidgetTree->ConstructWidget<UBorder>();
		Badge->SetPadding(FMargin(8.f, 2.f));
		auto* Words = Label(TEXT(""), 12, Recital::Ivory);
		Badge->AddChild(Words);
		Badge->SetVisibility(ESlateVisibility::Collapsed);
		BadgeRow->AddChildToHorizontalBox(Badge)->SetPadding(FMargin(0.f, 0.f, 6.f, 0.f));
		Badges.Add(Badge);
		BadgeTexts.Add(Words);
	}
	Title->AddChildToVerticalBox(BadgeRow)->SetPadding(FMargin(0.f, 3.f, 0.f, 0.f));
	AddBtn(Title, 22.f);

	// What is heard, and the piano that is listened to.
	auto* Status = WidgetTree->ConstructWidget<UVerticalBox>();
	TxtSound = Label(TEXT(""), 12, Recital::Brass);
	TxtSound->SetMinDesiredWidth(150.f);
	Status->AddChildToVerticalBox(TxtSound);
	auto* PianoLine = WidgetTree->ConstructWidget<UHorizontalBox>();
	TxtDeviceStatus = Label(TEXT(""), 12, Muted);
	PianoLine->AddChildToHorizontalBox(TxtDeviceStatus)->SetVerticalAlignment(VAlign_Center);
	Status->AddChildToVerticalBox(PianoLine)->SetPadding(FMargin(0.f, 3.f, 0.f, 0.f));
	AddBtn(Status, 8.f);
	BtnRescan = MakeButton(TEXT("Rescan"));
	{
		FButtonStyle Style = BtnRescan->GetStyle();
		Style.NormalPadding = Style.PressedPadding = FMargin(10.f, 6.f);
		BtnRescan->SetStyle(Style);
	}
	Recital::SetTip(BtnRescan, FText::FromString(TEXT("Look for a MIDI piano again. Check the USB cable and that the piano is on first.")));
	AddBtn(BtnRescan, 6.f);
	DeviceComboBox = WidgetTree->ConstructWidget<UPianoDevicePicker>();
	auto Combo = DeviceComboBox->GetWidgetStyle();
	auto& Button = Combo.ComboButtonStyle.ButtonStyle;
	Button.Normal = FSlateRoundedBoxBrush(Recital::Ivory, FVector4(18,2,18,2));
	Button.Hovered = FSlateRoundedBoxBrush(Recital::Jade, FVector4(18,2,18,2));
	Button.Pressed = Button.Hovered;
	Button.NormalPadding = Button.PressedPadding = FMargin(14.f, 7.f);
	Combo.ComboButtonStyle.MenuBorderBrush = FSlateRoundedBoxBrush(Recital::Ivory, FVector4(2,16,2,16), Recital::Brass, 1.f);
	Combo.ComboButtonStyle.MenuBorderPadding = FMargin(6);
	Combo.ComboButtonStyle.DownArrowImage.TintColor = Recital::Ink;
	DeviceComboBox->SetWidgetStyle(Combo);
	auto Items = DeviceComboBox->GetItemStyle();
	Items.EvenRowBackgroundBrush = Items.OddRowBackgroundBrush = FSlateRoundedBoxBrush(Recital::Ivory, 0.f);
	Items.EvenRowBackgroundHoveredBrush = Items.OddRowBackgroundHoveredBrush = FSlateRoundedBoxBrush(Recital::Jade, FVector4(2,12,2,12));
	Items.ActiveBrush = Items.InactiveBrush = Items.ActiveHoveredBrush = Items.InactiveHoveredBrush = FSlateRoundedBoxBrush(Recital::Brass, FVector4(2,12,2,12));
	Items.TextColor = Items.SelectedTextColor = Recital::Ink;
	DeviceComboBox->SetItemStyle(Items);
	auto* DeviceWidth = WidgetTree->ConstructWidget<USizeBox>();
	DeviceWidth->SetWidthOverride(220.f);
	DeviceWidth->AddChild(DeviceComboBox);
	Recital::SetTip(DeviceComboBox, FText::FromString(TEXT("The MIDI piano Vision listens to")));
	AddBtn(DeviceWidth, 22.f);
	Divider();
	// App.
	BtnPresets = Tool(TEXT("\uE790"), TEXT("Presets"), Vision::Hint(TEXT("Presets: saved looks for the roll, keyboard and sheet"), Vision::EAction::Presets));
	BtnKeys = Tool(TEXT("\uE765"), TEXT("Keys"), Vision::Hint(Vision::EAction::Help));
	BtnSettings = Tool(TEXT("\uE713"), TEXT("Settings"), Vision::Hint(Vision::EAction::Settings), 0.f);
	// What just happened, below the transport.
	BuildToasts(Root);
	BuildEmptyState(Root);


	// --- Transport -----------------------------------------------------------
	auto* Strip = WidgetTree->ConstructWidget<UBorder>();
	Transport = Strip;
	Strip->SetBrushColor(Recital::Color(TEXT("2B202E")));
	Strip->SetPadding(FMargin(20.f, 4.f));
	Strip->SetVerticalAlignment(VAlign_Center);
	auto* StripSlot = Root->AddChildToCanvas(Strip);
	StripSlot->SetAnchors(FAnchors(0.f,0.f,1.f,0.f));
	StripSlot->SetOffsets(FMargin(0.f,86.f,0.f,52.f));
	auto* Bar = WidgetTree->ConstructWidget<UHorizontalBox>();
	Strip->AddChild(Bar);
	const auto Add = [&](UWidget* Widget, float Gap = 6.f)
	{
		auto* Cell = Bar->AddChildToHorizontalBox(Widget);
		Cell->SetVerticalAlignment(VAlign_Center);
		Cell->SetPadding(FMargin(0.f,0.f,Gap,0.f));
		return Cell;
	};
	const auto Small = [&](const TCHAR* Text, const FString& Tip, UTextBlock** OutLabel = nullptr)
	{
		UButton* Button = MakeButton(Text, OutLabel);
		FButtonStyle Style = Button->GetStyle();
		Style.NormalPadding = Style.PressedPadding = FMargin(12.f,7.f);
		Button->SetStyle(Style);
		Recital::SetTip(Button, FText::FromString(Tip));
		return Button;
	};
	const auto Fixed = [&](UTextBlock* Text, float Width)
	{
		Text->SetMinDesiredWidth(Width);
		Text->SetJustification(ETextJustify::Center);
		return Text;
	};
	UTextBlock* Text = nullptr;
	BtnPlayPause = Small(TEXT("\uE768"), Vision::Hint(Vision::EAction::PlayPause), &Text);
	TxtPlayPause = Fixed(Text, 21.f);
	Add(BtnPlayPause, 15.f);
	TxtTime = Fixed(Label(TEXT("0:00 / 0:00"), 13, FLinearColor(.8f,.86f,.92f)), 104.f);
	Add(TxtTime, 10.f);

	Timeline = WidgetTree->ConstructWidget<UPianoSlider>();
	FSliderStyle Rail = Timeline->GetWidgetStyle();
	Rail.SetBarThickness(4.f);
	Rail.SetNormalBarImage(FSlateRoundedBoxBrush(FLinearColor(.09f,.12f,.17f), 3.f));
	Rail.SetHoveredBarImage(FSlateRoundedBoxBrush(FLinearColor(.13f,.18f,.24f), 3.f));
	Rail.SetDisabledBarImage(FSlateRoundedBoxBrush(FLinearColor(.035f,.045f,.06f), 3.f));
	Rail.SetNormalThumbImage(FSlateRoundedBoxBrush(Mint, FVector4(2,8,2,8), FVector2f(16.f)));
	Rail.SetHoveredThumbImage(FSlateRoundedBoxBrush(Recital::Jade, FVector4(2,9,2,9), FVector2f(18.f)));
	Rail.SetDisabledThumbImage(FSlateRoundedBoxBrush(FLinearColor(.07f,.09f,.11f), 6.f, FVector2f(12.f)));
	Timeline->SetWidgetStyle(Rail);
	Recital::SetTip(Timeline, FText::FromString(TEXT("Drag to any point. ") + Vision::Hint(Vision::EAction::Back) + TEXT(", ") + Vision::Hint(Vision::EAction::Forward)));
	Add(Timeline, 10.f)->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
	TxtNothingToPlay = Label(TEXT(""), 13, Muted);
	TxtNothingToPlay->SetText(FText::FromString(FString::Printf(TEXT("Nothing to play yet. Open a score (%s) or record a take (%s)."),
		*Vision::KeyText(Vision::EAction::Open), *Vision::KeyText(Vision::EAction::Record))));
	TxtNothingToPlay->SetVisibility(ESlateVisibility::Collapsed);
	Add(TxtNothingToPlay, 10.f)->SetSize(FSlateChildSize(ESlateSizeRule::Fill));

	TxtBar = Fixed(Label(TEXT(""), 13, Muted), 104.f);
	Add(TxtBar, 16.f);
	// Speed in playback, as a share of the written tempo like a media player. The grid tempo in live mode.
	BtnSlower = Small(TEXT("\uE738"), Vision::Hint(Vision::EAction::Slower));
	auto* TempoBlock = WidgetTree->ConstructWidget<UVerticalBox>();
	TxtTempo = Fixed(Label(TEXT("Speed 100%"), 13, Recital::Ivory), 124.f);
	TxtTempo->SetFont(Recital::UI(13, true));
	TxtTempoDetail = Fixed(Label(TEXT(""), 12, Muted), 124.f);
	TempoBlock->AddChildToVerticalBox(TxtTempo);
	TempoBlock->AddChildToVerticalBox(TxtTempoDetail);
	BtnFaster = Small(TEXT("\uE710"), Vision::Hint(Vision::EAction::Faster));
	BtnTempo = Small(TEXT("\uE72C"), FString(TEXT("Back to 100% speed")));
	Add(BtnSlower, 6.f);
	Add(TempoBlock, 6.f);
	Add(BtnFaster, 3.f);
	Add(BtnTempo, 16.f);
	// Switches that say in words whether they are on, and are filled when they are.
	const auto MakeSwitch = [&](const TCHAR* Symbol, const FString& Tip, TObjectPtr<UTextBlock>& OutGlyph, TObjectPtr<UTextBlock>& OutName)
	{
		UTextBlock* Mark = nullptr;
		UButton* Btn = Small(Symbol, Tip, &Mark);
		Btn->RemoveChild(Mark);
		auto* Pair = WidgetTree->ConstructWidget<UHorizontalBox>();
		Pair->AddChildToHorizontalBox(Mark)->SetVerticalAlignment(VAlign_Center);
		auto* Words = Label(TEXT(""), 12, Recital::Ivory);
		Words->SetFont(Recital::UI(12, true));
		auto* WordsSlot = Pair->AddChildToHorizontalBox(Words);
		WordsSlot->SetVerticalAlignment(VAlign_Center);
		WordsSlot->SetPadding(FMargin(7.f, 0.f, 0.f, 0.f));
		Btn->AddChild(Pair);
		OutGlyph = Mark;
		OutName = Words;
		return Btn;
	};
	BtnLoop = MakeSwitch(TEXT("\uE8EE"), Vision::Hint(Vision::EAction::LoopToggle) + TEXT("\n") + Vision::Hint(Vision::EAction::LoopStart) + TEXT("\n") + Vision::Hint(Vision::EAction::LoopEnd), TxtLoop, TxtLoopName);
	BtnSheet = MakeSwitch(TEXT("\uE8A5"), Vision::Hint(Vision::EAction::ToggleSheet) + TEXT("\n") + Vision::Hint(Vision::EAction::ToggleLine), TxtSheet, TxtSheetName);
	BtnReveal = MakeSwitch(TEXT("\uE7B3"), Vision::Hint(Vision::EAction::NoteDisplay), TxtReveal, TxtRevealName);
	Add(BtnLoop);
	Add(BtnSheet);
	Add(BtnReveal, 0.f);

	SheetMusic = WidgetTree->ConstructWidget<USheetMusicWidget>();
	auto* SheetSlot = Root->AddChildToCanvas(SheetMusic);
	SheetSlot->SetAnchors(FAnchors(0.f,0.f,1.f,0.f));
	SheetSlot->SetOffsets(FMargin(0.f,BarHeight(),0.f,USheetMusicWidget::PanelHeight));
	Dock->SetZOrder(2);
	StripSlot->SetZOrder(2);

	Preferences = WidgetTree->ConstructWidget<URecitalSettings>();
	Preferences->Menu = this;
	auto* SettingsSlot = Root->AddChildToCanvas(Preferences);
	SettingsSlot->SetAnchors(FAnchors(0,0,1,1));
	SettingsSlot->SetOffsets(FMargin(0));
	SettingsSlot->SetZOrder(5);

	Sections = WidgetTree->ConstructWidget<URecitalSections>();
	Sections->Menu = this;
	auto* SectionsSlot = Root->AddChildToCanvas(Sections);
	SectionsSlot->SetAnchors(FAnchors(0,0,1,1));
	SectionsSlot->SetOffsets(FMargin(0));
	SectionsSlot->SetZOrder(5);

	Interpretation = WidgetTree->ConstructWidget<URecitalInterpretation>();
	Interpretation->Menu = this;
	auto* MindSlot = Root->AddChildToCanvas(Interpretation);
	MindSlot->SetAnchors(FAnchors(1,0,1,1));
	MindSlot->SetOffsets(FMargin(-URecitalInterpretation::Width,BarHeight(),URecitalInterpretation::Width,0));
	MindSlot->SetZOrder(4);

	SoundPanel = WidgetTree->ConstructWidget<URecitalSound>();
	SoundPanel->Menu = this;
	auto* SoundSlot = Root->AddChildToCanvas(SoundPanel);
	SoundSlot->SetAnchors(FAnchors(1,0,1,1));
	SoundSlot->SetOffsets(FMargin(-URecitalInterpretation::Width,BarHeight(),URecitalInterpretation::Width,0));
	SoundSlot->SetZOrder(4);

	ReaderCard = WidgetTree->ConstructWidget<UPdfReaderCard>();
	ReaderCard->Menu = this;
	ReaderCard->SetVisibility(ESlateVisibility::Collapsed);
	auto* ReaderSlot = Root->AddChildToCanvas(ReaderCard);
	ReaderSlot->SetAnchors(FAnchors(0,0,1,1));
	ReaderSlot->SetOffsets(FMargin(0));
	ReaderSlot->SetZOrder(6);

	// The bars leave upward together and the score comes out from under them.
	AddPart(Header, FVector2D(0., -138.), !bLacquer);
	AddPart(Transport, FVector2D(0., -138.), !bLacquer);
    if(bLacquer)BuildLacquerBar(Root);
	AddPart(SheetMusic, FVector2D(0., -USheetMusicWidget::PanelHeight), false);
	AddPart(Preferences, FVector2D::ZeroVector, false);
	AddPart(Sections, FVector2D::ZeroVector, false);
	AddPart(Interpretation, FVector2D(180., 0.), false);
	AddPart(SoundPanel, FVector2D(180., 0.), false);
	WidgetTree->ForEachWidget([this](UWidget* Widget) { if (auto* Button = Cast<UPianoButton>(Widget)) Lively.Add({Button}); });
}

// Platform-specific file dialog
#if PLATFORM_WINDOWS
#include "Windows/AllowWindowsPlatformTypes.h"
#include <commdlg.h>
#include "Windows/HideWindowsPlatformTypes.h"
#endif

// ---------------------------------------------------------------------------
// Lifecycle
// ---------------------------------------------------------------------------

void UMainMenuWidget::NativeConstruct()
{
	Super::NativeConstruct();
	if (auto* AudioManager = GetNoteManager()) AudioManager->ApplyVolume();

	BtnCinema->OnClicked.AddDynamic(this, &UMainMenuWidget::OnCinemaClicked);
	BtnSettings->OnClicked.AddDynamic(this, &UMainMenuWidget::OnSettingsClicked);
	BtnSections->OnClicked.AddDynamic(this, &UMainMenuWidget::OnSectionsClicked);
	BtnInterpretation->OnClicked.AddDynamic(this, &UMainMenuWidget::OnInterpretationClicked);
	BtnSound->OnClicked.AddDynamic(this, &UMainMenuWidget::OnSoundClicked);
	// Bind buttons
	BtnLiveMode->OnClicked.AddDynamic(this, &UMainMenuWidget::OnLiveModeClicked);
	BtnPlaybackMode->OnClicked.AddDynamic(this, &UMainMenuWidget::OnPlaybackModeClicked);
	BtnStartRecord->OnClicked.AddDynamic(this, &UMainMenuWidget::OnRecordClicked);
	BtnRescan->OnClicked.AddDynamic(this, &UMainMenuWidget::OnRescanClicked);
	BtnEmptyOpen->OnClicked.AddDynamic(this, &UMainMenuWidget::OnImportScoreClicked);
	BtnEmptyKeys->OnClicked.AddDynamic(this, &UMainMenuWidget::OnEmptyKeysClicked);
	BtnLoop->OnClicked.AddDynamic(this, &UMainMenuWidget::OnLoopClicked);
	BtnSave->OnClicked.AddDynamic(this, &UMainMenuWidget::OnSaveClicked);
	BtnPresets->OnClicked.AddDynamic(this, &UMainMenuWidget::OnPresetsClicked);
	BtnKeys->OnClicked.AddDynamic(this, &UMainMenuWidget::OnShortcutsClicked);
	BtnPlayPause->OnClicked.AddDynamic(this, &UMainMenuWidget::OnPlayPauseClicked);
	ToastRows[0]->OnClicked.AddDynamic(this, &UMainMenuWidget::OnToast0Clicked);
	ToastRows[1]->OnClicked.AddDynamic(this, &UMainMenuWidget::OnToast1Clicked);
	ToastRows[2]->OnClicked.AddDynamic(this, &UMainMenuWidget::OnToast2Clicked);
	BtnSlower->OnClicked.AddDynamic(this, &UMainMenuWidget::OnSlowerClicked);
	BtnTempo->OnClicked.AddDynamic(this, &UMainMenuWidget::OnTempoClicked);
	BtnFaster->OnClicked.AddDynamic(this, &UMainMenuWidget::OnFasterClicked);
	BtnStraight->OnClicked.AddDynamic(this, &UMainMenuWidget::OnStraightClicked);
	BtnML->OnClicked.AddDynamic(this, &UMainMenuWidget::OnMLClicked);
	BtnSheet->OnClicked.AddDynamic(this, &UMainMenuWidget::OnSheetClicked);
	BtnReveal->OnClicked.AddDynamic(this, &UMainMenuWidget::OnRevealClicked);
	Timeline->OnMouseCaptureBegin.AddDynamic(this, &UMainMenuWidget::OnTimelineGrabbed);
	Timeline->OnMouseCaptureEnd.AddDynamic(this, &UMainMenuWidget::OnTimelineReleased);
	Timeline->OnValueChanged.AddDynamic(this, &UMainMenuWidget::OnTimelineMoved);
	if (BtnImportScore)
		BtnImportScore->OnClicked.AddDynamic(this, &UMainMenuWidget::OnImportScoreClicked);
	if (DeviceComboBox)
		DeviceComboBox->OnSelectionChanged.AddDynamic(
			this, &UMainMenuWidget::OnDeviceSelectionChanged);

	PopulateDeviceList();
    InstallLacquerInput();
#if !UE_BUILD_SHIPPING
	// No two actions on one key where both could act, and no command on a letter of the computer piano.
	{
		const TArray<FString> Problems = Vision::Check();
		for (const FString& Problem : Problems) UE_LOG(LogTemp, Error, TEXT("[Vision] Action table: %s"), *Problem);
		UE_LOG(LogTemp, Display, TEXT("[Vision] Action table check %s: %d actions"), Problems.IsEmpty() ? TEXT("passed") : TEXT("failed"), Vision::Actions().Num());
		if (FParse::Param(FCommandLine::Get(), TEXT("ProbeActions"))) FPlatformMisc::RequestExit(false);
	}
	if (!FParse::Param(FCommandLine::Get(), TEXT("OldInterface")) && (FParse::Param(FCommandLine::Get(), TEXT("ProbeKit")) || FParse::Param(FCommandLine::Get(), TEXT("ProbeKitBar")))) { FTimerHandle Timer; GetWorld()->GetTimerManager().SetTimer(Timer, FTimerDelegate::CreateWeakLambda(this,[this](){ProbeKit(FParse::Param(FCommandLine::Get(), TEXT("ProbeKitBar")));}), .2f,false); }
    // -ProbeEmpty shows the first-run card, and -ProbeToasts one message of each kind, for screenshots.
	bProbeEmpty = FParse::Param(FCommandLine::Get(), TEXT("ProbeEmpty"));
	if (FParse::Param(FCommandLine::Get(), TEXT("ProbeToasts")))
	{
		Toast(TEXT("Preset Nocturne applied"), EVisionToast::Success, Vision::Hint(TEXT("Undo"), Vision::EAction::UndoLook));
		Toast(TEXT("Loop starts at bar 5"), EVisionToast::Info);
		Toast(TEXT("The notes were read from a picture of the page, so a few may be wrong."), EVisionToast::Warning);
		Toast(TEXT("Could not open Etude.pdf. The file is damaged."), EVisionToast::Error);
	}
	if (FParse::Param(FCommandLine::Get(), TEXT("RenderOffscreen")))
	{
		if (FParse::Param(FCommandLine::Get(), TEXT("ProbeCinema"))) ToggleCinema();
		if (auto* NM = GetNoteManager())
		{
			int32 Scene = 0;
			if (FParse::Value(FCommandLine::Get(), TEXT("ProbeScene="), Scene))
			{
				NM->Look.Scene = FMath::Clamp(Scene,0,4);
				NM->Look.bSceneMotion = FParse::Param(FCommandLine::Get(), TEXT("ProbeMotion"));
				if (!NM->bCinema) ToggleCinema();
			}
			int32 Preset = 0;
			if (FParse::Value(FCommandLine::Get(),TEXT("ProbePreset="),Preset))
			{
				NM->Look = FPianoPreferences::Factory(Preset);
				NM->ApplyPreferences();
			}
			// Any preferences, such as -ProbeLook="(Room=1,ScoreNotes=1,bScoreLine=True)".
			FString Fields;
			if (FParse::Value(FCommandLine::Get(), TEXT("ProbeLook="), Fields, false))
			{
				FPianoPreferences::StaticStruct()->ImportText(*Fields, &NM->Look, nullptr, PPF_None, GWarn, TEXT("ProbeLook"));
				NM->ApplyPreferences();
			}
			if (FParse::Param(FCommandLine::Get(),TEXT("ProbeSaveStudio")))
			{
				auto& Saved = NM->Studio.Presets.AddDefaulted_GetRef();
				Saved.Name=TEXT("Night study");
				Saved.Settings=FPianoPreferences::Factory(2);
				NM->Look.Width=.65f;
				NM->ApplyPreferences();
			}
			if (FParse::Param(FCommandLine::Get(),TEXT("ProbeLoadStudio")))
			{
				const bool Good = NM->Studio.Presets.Num()==1 && NM->Studio.Presets[0].Name==TEXT("Night study") &&
					NM->Studio.Presets[0].Settings.Palette==2 && NM->Look.Width==.65f;
				UE_LOG(LogTemp, Display,TEXT("[Vision] Studio restart %s"),Good ? TEXT("passed") : TEXT("failed"));
			}
		}
		if (FParse::Param(FCommandLine::Get(),TEXT("ProbeControls"))) ProbeControls();
		if (FParse::Param(FCommandLine::Get(), TEXT("ProbeLibrary"))) ShowSections(true);
		int32 Tab = 0;
		if (FParse::Value(FCommandLine::Get(), TEXT("ProbeSettings="), Tab))
		{
			Preferences->Page = FMath::Clamp(Tab, 0, 9);
			ToggleSettings();
		}
		// The interpretation panel, with -ProbeAdvanced for every control.
		if (FParse::Value(FCommandLine::Get(), TEXT("ProbeInterpretation="), Tab))
		{
			if (auto* NM = GetNoteManager()) NM->Interpreter.Book.bAdvanced = FParse::Param(FCommandLine::Get(), TEXT("ProbeAdvanced"));
			ShowInterpretation(true, FMath::Clamp(Tab, 0, 3));
		}
		if (FParse::Param(FCommandLine::Get(), TEXT("ProbeSoundPanel")))
		{
			if (auto* NM = GetNoteManager()) NM->Sounds.Book.bDetails = FParse::Param(FCommandLine::Get(), TEXT("ProbeAdvanced"));
			ShowSound(true);
		}
		if (FParse::Param(FCommandLine::Get(), TEXT("ProbeSounds"))) ProbeSounds();
		int32 Mode = 0;
		if (FParse::Value(FCommandLine::Get(), TEXT("ProbeUseML="), Mode)) if (auto* NM = GetNoteManager()) NM->SetMLPlayback(Mode > 0);
		// Any sound, such as -ProbeSound="1 age=0.5", or the name of one in Content/Performance/Sounds.
		FString Voice;
		if (FParse::Value(FCommandLine::Get(), TEXT("ProbeSound="), Voice, false))
			if (auto* NM = GetNoteManager())
			{
				if (NM->Sounds.Find(Voice)) NM->Sounds.Choose(Voice);
				else { NM->Sounds.Book.Everywhere.Id = TEXT("neutral"); NM->Sounds.Book.Everywhere.Own = Voice; }
			}
		// The sections panel on a file, with -ProbePages=29-39 marked and opened by -ProbeOpen.
		FScoreSection Marked;
		if (FParse::Value(FCommandLine::Get(), TEXT("ProbeSections="), Marked.Source))
		{
			FString Range, From, To;
			FParse::Value(FCommandLine::Get(), TEXT("ProbeTitle="), Marked.Title);
			ShowSections(true, false);
			Sections->Edit(Marked);
			if (FParse::Value(FCommandLine::Get(), TEXT("ProbePages="), Range) && Range.Split(TEXT("-"), &From, &To))
			{
				Sections->PickPage(FCString::Atoi(*From));
				Sections->PickPage(FCString::Atoi(*To));
			}
			if (FParse::Param(FCommandLine::Get(), TEXT("ProbeOpen"))) Sections->SaveAndOpen();
		}
	}
	FString Probe;
	if (FParse::Param(FCommandLine::Get(), TEXT("RenderOffscreen")) &&
		FParse::Value(FCommandLine::Get(), TEXT("ProbeScore="), Probe))
	{
		ImportScore(Probe);
		FString Queued;
		if (FParse::Value(FCommandLine::Get(), TEXT("ProbeQueue="), Queued))
		{
			ImportScore(Queued);
			FTimerHandle Check;
			GetWorld()->GetTimerManager().SetTimer(Check, FTimerDelegate::CreateWeakLambda(this, [this, Probe, Queued]()
			{
				auto* NM = GetNoteManager();
				const bool bPreserved = NM && Loaded.Source == Probe && ReadyScores.Num() == 1
					&& ReadyScores[0].Section.Source == Queued && !IsImporting() && ImportQueue.IsEmpty();
				const bool bEnded = NM && NM->HasFinished() && NM->GetPosition() == NM->GetDuration();
				if (bPreserved) OpenReady(ReadyScores[0].Score);
				UE_LOG(LogTemp, Display, TEXT("Import queue check %s, playhead capped %s"),
					bPreserved && Loaded.Source == Queued && ReadyScores.IsEmpty() ? TEXT("passed") : TEXT("failed"),
					bEnded ? TEXT("yes") : TEXT("no"));
			}), 6.f, false);
		}
		// -ProbeReader shows the reader card, and -ProbeReaderOpen also answers it.
		if (FParse::Param(FCommandLine::Get(), TEXT("ProbeReaderOpen"))) ReaderCard->Confirm();
		// -ProbeSheet=folder writes the engraved lines there and quits.
		FString Folder;
		if (FParse::Value(FCommandLine::Get(), TEXT("ProbeSheet="), Folder)) ProbeSheet(Folder);
	}
#endif
}

void UMainMenuWidget::NativeTick(const FGeometry& MyGeometry, float DeltaTime)
{
	Super::NativeTick(MyGeometry, DeltaTime);
	if (auto* NM = GetNoteManager())
	{
		UpdateRelease(*NM);
		// A dismissed reader prompt, a failure or a cancellation also frees the slot.
		if (!ImportQueue.IsEmpty() && !IsReaderBusy() && !NM->IsRecording() && OpenPanels() == Vision::EPanel::None)
		{
			const FScoreSection Next = ImportQueue[0];
			ImportQueue.RemoveAt(0);
			BeginReading(Next, true);
		}
	}

	// The piano that Vision listens to, in words, as it is plugged in and out.
	if (TxtDeviceStatus)
	{
		if (UMidiInputComponent* Midi = GetMidiComponent())
		{
			const bool bAny = !Midi->GetAvailableDeviceNames().IsEmpty();
			const bool bOpen = Midi->IsDeviceOpen();
			// The picker stays whenever it has something to choose.
			DeviceComboBox->GetParent()->SetVisibility(bAny ? ESlateVisibility::Visible : ESlateVisibility::Collapsed);
			BtnRescan->SetVisibility(bOpen ? ESlateVisibility::Collapsed : ESlateVisibility::Visible);
			const double Since = FPlatformTime::Seconds() - Midi->LastNoteTime;
			const bool bHeard = Midi->LastNoteTime > 0.;
			FString Words, Tip;
			if (!bAny)
			{
				Words = TEXT("No piano found");
				Tip = TEXT("No MIDI piano is connected. Check the USB cable and that the piano is on, then press Rescan. You can also play with the computer keys.");
			}
			else if (!bOpen)
			{
				Words = TEXT("Choose your piano");
				Tip = TEXT("A MIDI device is there but not opened. Pick it in the list beside this.");
			}
			else
			{
				Words = bHeard ? TEXT("Piano connected:") : TEXT("Piano connected, no notes yet:");
				Tip = FString::Printf(TEXT("Listening to %s. %s"), *Midi->GetActiveDeviceName(), *Midi->GetStatusText());
			}
			if (TxtDeviceStatus->GetText().ToString() != Words) TxtDeviceStatus->SetText(FText::FromString(Words));
			Recital::SetTip(TxtDeviceStatus, FText::FromString(Tip));
			// A note that just arrived lights the words, as a sign of life and not as the only sign.
			TxtDeviceStatus->SetColorAndOpacity(FSlateColor(bOpen && bHeard && Since < .28 ? Recital::Jade : bOpen ? Recital::Ivory : Recital::Brass));
			if (DeviceComboBox->GetOptionCount() != Midi->GetAvailableDeviceNames().Num() ||
				(bOpen && Midi->GetActiveDeviceName() != DeviceComboBox->GetSelectedOption()))
			{
				DeviceComboBox->ClearOptions();
				PopulateDeviceList();
			}
		}
	}

	if (UNoteManagerSubsystem* NM = GetNoteManager())
	{
		const bool Recording = NM->IsRecording();
		// Files cannot be opened while a take is being recorded. The buttons stay where they are.
		BtnImportScore->SetIsEnabled(!Recording);
		BtnSections->SetIsEnabled(!Recording);
		BtnStartRecord->SetIsEnabled(!bImporting && (Recording || !NM->bMatching));
		BtnPlaybackMode->SetIsEnabled(NM->HasPerformance() && !Recording);
		const int32 Mode = Recording ? 2 : NM->GetMode() == EVisionMode::Playback ? 1 : 0;
		const bool bPractice = Mode == 1 && NM->Look.Practice;
		if (SelectedMode != Mode * 2 + int32(bPractice))
		{
			SelectedMode = Mode * 2 + int32(bPractice);
			SelectSegment(BtnLiveMode, Mode == 0);
			SelectSegment(BtnPlaybackMode, Mode == 1);
			SelectSegment(BtnStartRecord, Mode == 2);
			CastChecked<UTextBlock>(BtnPlaybackMode->GetChildAt(0))->SetText(FText::FromString(bPractice ? TEXT("Playback + Practice") : TEXT("Playback")));
			CastChecked<UTextBlock>(BtnStartRecord->GetChildAt(0))->SetText(FText::FromString(Mode == 2 ? TEXT("Finish take") : TEXT("Record")));
		}
		if(bLacquer)UpdateLacquerBar(float(MyGeometry.GetLocalSize().X));
        UpdateCinema(*NM, MyGeometry);
		UpdateTransport(*NM);
#if !UE_BUILD_SHIPPING
        ProbeLacquerTransport();
#endif
		UpdateEmptyState(*NM);
		Animate(*NM, DeltaTime);
		// Text and UI size scales every piece of Slate in the window, so layouts grow instead of overlapping.
		const float Scale = FMath::Clamp(NM->Studio.UIScale, .8f, 1.5f);
		if (!FMath::IsNearlyEqual(Scale, AppliedScale) && FSlateApplication::IsInitialized())
		{
			AppliedScale = Scale;
			FSlateApplication::Get().SetApplicationScale(Scale);
		}
	}

	// On a narrow window the header drops the names beside its icons before it shrinks anything.
	if (HeaderRow)
	{
		const float Room = MyGeometry.GetLocalSize().X - 40.f;
		if (bToolNames) FullHeaderWidth = HeaderRow->GetDesiredSize().X;
		const bool bFits = FullHeaderWidth <= Room - (bToolNames ? 0.f : 30.f);
		if (bFits != bToolNames && Room > 0.f)
		{
			bToolNames = bFits;
			for (UTextBlock* Name : ToolNames) Name->SetVisibility(bFits ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
		}
	}
}

void UMainMenuWidget::SelectSegment(UButton* Button, bool bActive)
{
	auto Style = Button->GetStyle();
	Style.Normal = FSlateRoundedBoxBrush(bActive ? Recital::Jade : FLinearColor::Transparent, FVector4(2,16,2,16));
	Style.Hovered = FSlateRoundedBoxBrush(bActive ? Recital::Ivory : Recital::HoverFace, FVector4(2,16,2,16));
	Style.Pressed = FSlateRoundedBoxBrush(bActive ? Recital::Brass : Recital::Ink, FVector4(2,16,2,16));
	Style.NormalPadding = Style.PressedPadding = FMargin(15.f, 8.f);
	Button->SetStyle(Style);
	auto* Words = CastChecked<UTextBlock>(Button->GetChildAt(0));
	Words->SetColorAndOpacity(FSlateColor(bActive ? Recital::Ink : Recital::Ivory));
}

void UMainMenuWidget::SetToggled(UButton* Button, UTextBlock* Mark, bool bOn)
{
	// On is a filled face with a bright edge, off is the plain face: it reads without colour.
	FButtonStyle Style = Button->GetStyle();
	const FMargin Padding = Style.NormalPadding;
	const FVector4 Shape(3,18,3,18);
	Style.Normal = FSlateRoundedBoxBrush(bOn ? Recital::Color(TEXT("673948")) : Recital::Panel, Shape, bOn ? Recital::Ivory : Recital::Line, bOn ? 1.5f : 1.f);
	Style.Hovered = FSlateRoundedBoxBrush(Recital::HoverFace, Shape, Recital::Brass, 1.f);
	Style.Pressed = FSlateRoundedBoxBrush(Recital::Ink, Shape);
	Style.NormalPadding = Style.PressedPadding = Padding;
	Button->SetStyle(Style);
	if (Mark) Mark->SetColorAndOpacity(FSlateColor(bOn ? Recital::Jade : Recital::Mist));
}

void UMainMenuWidget::SetBadge(int32 Which, const FString& Words, FLinearColor Tint, const FString& Tip)
{
	UBorder* Badge = Badges[Which];
	UTextBlock* Text = BadgeTexts[Which];
	Badge->SetVisibility(Words.IsEmpty() ? ESlateVisibility::Collapsed : ESlateVisibility::Visible);
	if (Words.IsEmpty()) return;
	if (Text->GetText().ToString() != Words)
	{
		Text->SetText(FText::FromString(Words));
		Badge->SetBrush(FSlateRoundedBoxBrush(Recital::Panel, 9.f, Tint, 1.f));
		Text->SetColorAndOpacity(FSlateColor(Tint));
	}
	Recital::SetTip(Badge, FText::FromString(Tip.IsEmpty() ? Words : Tip));
}

void UMainMenuWidget::OnPlaybackModeClicked()
{
	auto* NM = GetNoteManager();
	if (!NM || NM->IsRecording()) return;
	if (!NM->HasPerformance()) { ChooseScore(false); return; }
	if (NM->bCinema) ToggleCinema();
	if (!NM->IsPlayingBack()) NM->StartPlayback();
	else Toast(TEXT("Already playing"), EVisionToast::Info);
}

void UMainMenuWidget::OnRecordClicked()
{
	RunAction(Vision::EAction::Record);
}

void UMainMenuWidget::OnRescanClicked()
{
	if (UMidiInputComponent* Midi = GetMidiComponent())
	{
		Midi->RescanDevices();
		const int32 Found = Midi->GetAvailableDeviceNames().Num();
		if (Found) Toast(FString::Printf(TEXT("Found %d MIDI device%s. Pick your piano in the list."), Found, Found == 1 ? TEXT("") : TEXT("s")), EVisionToast::Success, FString(), TEXT("Midi"));
		else Toast(TEXT("Still no piano. Check the USB cable and that the piano is on."), EVisionToast::Warning, FString(), TEXT("Midi"));
	}
}

void UMainMenuWidget::OnStraightClicked()
{
	if (auto* NM = GetNoteManager(); NM && NM->UsesML()) RunAction(Vision::EAction::Style);
}

void UMainMenuWidget::OnMLClicked()
{
	if (auto* NM = GetNoteManager(); NM && !NM->UsesML()) RunAction(Vision::EAction::Style);
}

void UMainMenuWidget::UpdateTransport(UNoteManagerSubsystem& NM)
{
	BtnStraight->SetIsEnabled(!NM.IsRecording() && !NM.bMatching && !NM.IsMatched());
	BtnML->SetIsEnabled(!NM.IsRecording() && !NM.bMatching && !NM.IsMatched());
	if (SelectedPerformance != int32(NM.UsesML()))
	{
		SelectedPerformance = int32(NM.UsesML());
		SelectSegment(BtnStraight, !NM.UsesML());
		SelectSegment(BtnML, NM.UsesML());
	}
	const bool Playback = NM.GetMode() == EVisionMode::Playback;
	const bool Ready = NM.HasPerformance() && !NM.IsRecording();
	const auto SetText = [](UTextBlock* Text, const FString& Value)
	{
		if (Text->GetText().ToString() != Value) Text->SetText(FText::FromString(Value));
	};
	const auto Clock = [](double Seconds)
	{
		const int32 Whole = FMath::Max(0, FMath::FloorToInt32(Seconds));
		return FString::Printf(TEXT("%d:%02d"), Whole / 60, Whole % 60);
	};
	BtnPlayPause->SetIsEnabled(Ready);
	BtnLoop->SetIsEnabled(Ready);
	// With nothing to play the transport says so, instead of showing a play button that does nothing.
	const ESlateVisibility WithScore = Ready || NM.IsRecording() ? ESlateVisibility::Visible : ESlateVisibility::Collapsed;
	BtnPlayPause->SetVisibility(WithScore);
	TxtTime->SetVisibility(WithScore);
	Timeline->SetVisibility(WithScore);
	TxtBar->SetVisibility(WithScore);
	BtnLoop->SetVisibility(WithScore);
	TxtNothingToPlay->SetVisibility(Ready || NM.IsRecording() ? ESlateVisibility::Collapsed : ESlateVisibility::HitTestInvisible);
	BtnSave->SetIsEnabled(true);
	// The title is only ever the title. What is going on with it is a badge beside it.
	const FString Piece = !Loaded.Source.IsEmpty() ? Loaded.GetName() : NM.HasPerformance() ? FString(TEXT("Recorded take")) : FString(TEXT("No score open"));
	SetText(TxtPiece, Piece.Len() > 40 ? Piece.Left(39)+TEXT("\u2026") : Piece);
	TxtPiece->SetColorAndOpacity(FSlateColor(NM.HasPerformance() || !Loaded.Source.IsEmpty() ? Recital::Ivory : Recital::Mist));
	Recital::SetTip(TxtPiece, FText::FromString(!Loaded.Source.IsEmpty() ? Piece + TEXT("\n") + Loaded.Source : Piece));
	static const FLinearColor Coral = Recital::Color(TEXT("FF948B"));
	SetBadge(BadgeRecord, NM.IsRecording() ? TEXT("Recording") : TEXT(""), Coral, Vision::Hint(TEXT("A take is being recorded. Finish it"), Vision::EAction::Record));
	FString LoopWords;
	if (NM.bLoop && Ready)
	{
		const FString From = BarText(NM, NM.LoopStart()), To = BarText(NM, NM.LoopEnd() - .01);
		LoopWords = !From.IsEmpty() ? FString::Printf(TEXT("Loop: %s to %s"), *From, *To.RightChop(4))
			: FString::Printf(TEXT("Loop: %s to %s"), *Clock(NM.LoopStart()), *Clock(NM.LoopEnd()));
	}
	SetBadge(BadgeLoop, LoopWords, Recital::Jade, Vision::Hint(TEXT("The loop repeats this passage. Turn it off"), Vision::EAction::LoopToggle));
	static const TCHAR* Hands[] = {TEXT(""), TEXT("both hands"), TEXT("left hand"), TEXT("right hand")};
	const FString PracticeWords = !(Playback && NM.Look.Practice) ? FString() : NM.IsWaiting() ? TEXT("Waiting for you: ") + NM.PracticePrompt().RightChop(4).TrimStart()
		: FString::Printf(TEXT("Practice: %s"), Hands[FMath::Clamp(NM.Look.Practice, 0, 3)]);
	SetBadge(BadgePractice, PracticeWords, Recital::Brass, Vision::Hint(TEXT("Guided practice waits until you play the marked notes. Change it"), Vision::EAction::Practice));
	SetBadge(BadgeMedia, NM.bMatching ? TEXT("Matching a recording\u2026") : NM.IsMatched() ? TEXT("Follows a recording") : TEXT(""), Recital::Mist,
		TEXT("The timing follows a recording of this piece. Clear it on the Cinematic page of Settings."));
	Timeline->SetIsEnabled(Ready);
	SetText(TxtPlayPause, NM.IsPlayingBack() || (bGrabbed && NM.WillResume()) ? TEXT("\uE769") : TEXT("\uE768"));

	// Keep a clean frame during playback, including after a paused seek.
	if (NM.IsPlayingBack() && !bWasPlaying && BtnImportScore->GetIsEnabled()) ClearPassingToasts();
	bWasPlaying = NM.IsPlayingBack();

	const double Length = NM.GetDuration(), At = FMath::Clamp(NM.GetPosition(), 0., Length);
	SetText(TxtTime, Clock(At) + TEXT(" / ") + Clock(Length));
	if (!bGrabbed) Timeline->SetValue(Length > 0 ? float(At / Length) : 0.f);
	const auto& Bars = NM.GetBars();
	SetText(TxtBar, Ready && !Bars.empty() ? FString::Printf(TEXT("Bar %d / %d"),
		Engraver::BarNumber(Bars, NM.GetBarAt(NM.TimeToBeat(At))), Engraver::BarNumber(Bars, (int32)Bars.size() - 1)) : TEXT(""));
	SetText(TxtTempo, Playback ? FString::Printf(TEXT("Speed %.0f%%"), NM.GetPlaybackRate() * 100.f) : FString::Printf(TEXT("%.0f"), NM.GetCurrentTempo()));
	SetText(TxtTempoDetail, Playback ? FString::Printf(TEXT("tempo %.0f"), NM.GetCurrentTempo()) : FString());
	TxtTempoDetail->SetVisibility(Playback ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
	Recital::SetTip(TxtTempo, FText::FromString(Playback
		? FString::Printf(TEXT("Playing at %.0f%% of the written tempo, %.0f beats a minute here. Down and Up arrows change it."), NM.GetPlaybackRate() * 100.f, NM.GetCurrentTempo())
		: TEXT("The tempo of the beat grid while you play live. Down and Up arrows change it.")));
	Recital::SetTip(BtnTempo, FText::FromString(Playback ? TEXT("Back to 100% speed") : TEXT("Back to the grid tempo of the piece")));
	BtnTempo->SetIsEnabled(Playback ? !FMath::IsNearlyEqual(NM.GetPlaybackRate(), 1.f) : true);

	const bool Sheet = NM.bCinema || (Playback && NM.ShowSheet() && !NM.GetSheet().empty());
	auto* Page = CastChecked<UCanvasPanelSlot>(SheetMusic->Slot);
	Page->SetAnchors(FAnchors(0,0,1,NM.bCinema ? 1.f : 0.f));
	Page->SetOffsets(NM.bCinema ? FMargin(0) : FMargin(0,BarHeight(),IsOpen(Interpretation) || IsOpen(SoundPanel) ? URecitalInterpretation::Width : 0,USheetMusicWidget::StripHeight(NM, GetCachedGeometry().GetLocalSize().Y)));
	SetOpen(SheetMusic, Sheet);
	const bool bStrip = !NM.bCinema;
	const bool bSheetOn = bStrip ? NM.Look.bSheet : NM.Look.bScoreLine;
	SetText(TxtLoopName, NM.bLoop ? TEXT("Loop on") : TEXT("Loop off"));
	TxtSheetName->SetVisibility(ESlateVisibility::Collapsed);
	TxtRevealName->SetVisibility(ESlateVisibility::Collapsed);
	const int32 Toggles = int32(NM.bLoop) | int32(bSheetOn) << 1 | int32(NM.bCinema) << 2;
	if (Toggles != ShownToggles)
	{
		ShownToggles = Toggles;
		SheetMusic->SetCursor(NM.bCinema ? EMouseCursor::Default : EMouseCursor::Hand);
		Recital::SetTip(SheetMusic, NM.bCinema ? FText::GetEmpty() : FText::FromString(TEXT("Click the sheet music to move playback to that place")));
		SetToggled(BtnLoop, TxtLoop, NM.bLoop);
		SetToggled(BtnSheet, TxtSheet, bSheetOn);
		SetToggled(BtnCinema, nullptr, NM.bCinema);
	}
	BtnReveal->SetIsEnabled(NM.bCinema || NM.Look.bSheet);
	BtnSheet->SetVisibility(NM.InRenderedScene() ? ESlateVisibility::Collapsed : ESlateVisibility::Visible);
	BtnReveal->SetVisibility(NM.InRenderedScene() ? ESlateVisibility::Collapsed : ESlateVisibility::Visible);
	SetText(TxtCinema, NM.bCinema ? TEXT("Cinematic on") : TEXT("Cinematic"));
	// What is heard, in words, and what each means on hover.
	const bool bMediaSound = NM.HasMediaSound(), bFelt = NM.HasInstrument();
	SetText(TxtSound, bMediaSound ? TEXT("Sound: recording") : bFelt ? TEXT("Sound: Felt piano") : TEXT("Sound off"));
	Recital::SetTip(TxtSound, FText::FromString(bMediaSound ? TEXT("You hear the video or audio file, and the piano is silent. Change this under Sound with a file on the Cinematic page of Settings.")
		: bFelt ? TEXT("You hear Felt, the piano instrument (VST3). Shape it in the Sound panel (V).")
		: TEXT("No instrument is running, so playback is silent. A MIDI piano still sounds by itself.")));
	TxtSound->SetColorAndOpacity(FSlateColor(bMediaSound || bFelt ? Recital::Brass : Coral));
	UpdateToasts(NM);
}

// ---------------------------------------------------------------------------
// MIDI device list
// ---------------------------------------------------------------------------

void UMainMenuWidget::PopulateDeviceList()
{
	if (!DeviceComboBox) return;

	if (auto* Midi = GetMidiComponent())
	{
		for (auto& Name : Midi->GetAvailableDeviceNames())
			DeviceComboBox->AddOption(Name);
		DeviceComboBox->SetSelectedOption(Midi->GetActiveDeviceName());
	}
}

UMidiInputComponent* UMainMenuWidget::GetMidiComponent() const
{
	if (UWorld* World = GetWorld())
	{
		for (TActorIterator<AActor> It(World); It; ++It)
		{
			if (UMidiInputComponent* Comp =
			    It->FindComponentByClass<UMidiInputComponent>())
			{
				return Comp;
			}
		}
	}
	return nullptr;
}

void UMainMenuWidget::OnDeviceSelectionChanged(FString SelectedItem,
                                                ESelectInfo::Type SelectionType)
{
	if (SelectionType == ESelectInfo::Direct || SelectedItem.IsEmpty()) return;
	// Find the PianoManager's MIDI component and switch device
	if (UWorld* World = GetWorld())
	{
		for (TActorIterator<AActor> It(World); It; ++It)
		{
			if (UMidiInputComponent* Comp =
			    It->FindComponentByClass<UMidiInputComponent>())
			{
				Comp->OpenDeviceByName(SelectedItem);
				break;
			}
		}
	}
}

// ---------------------------------------------------------------------------
// Mode buttons
// ---------------------------------------------------------------------------

void UMainMenuWidget::OnLiveModeClicked()
{
	if (UNoteManagerSubsystem* NM = GetNoteManager())
	{
		if (NM->bCinema) ToggleCinema();
		if (NM->IsRecording()) { OnStopRecordClicked(); return; }
		NM->StopPlayback();
		NM->SetMode(EVisionMode::Live);
	}
}

void UMainMenuWidget::OnStartRecordClicked()
{
	if (UNoteManagerSubsystem* NM = GetNoteManager())
	{
		if (NM->bCinema) ToggleCinema();
		if (BtnImportScore->GetIsEnabled()) ClearPassingToasts();
		NM->StartRecording();
		Toast(TEXT("Recording. Play on your piano."), EVisionToast::Info, Vision::Hint(TEXT("Finish"), Vision::EAction::Record), TEXT("Record"));
	}
}

void UMainMenuWidget::OnStopRecordClicked()
{
	if (UNoteManagerSubsystem* NM = GetNoteManager())
	{
		NM->StopRecording();
		RemoveMedia();
		if (NM->MidiStatus.StartsWith(TEXT("Saved"))) Toast(TEXT("Take finished. ") + NM->MidiStatus, EVisionToast::Success, FString(), TEXT("Record"));
		else if (!NM->MidiStatus.IsEmpty()) Toast(TEXT("Take finished. ") + NM->MidiStatus, EVisionToast::Warning, FString(), TEXT("Record"));
		else Toast(TEXT("Take finished."), EVisionToast::Info, FString(), TEXT("Record"));
		NM->LoadLastRecording();
		SheetMusic->Title = TEXT("Recorded performance");
		Loaded = FScoreSection();
		NM->SetMode(EVisionMode::Live);
	}
}

void UMainMenuWidget::OnPlayPauseClicked()
{
	if (UNoteManagerSubsystem* NM = GetNoteManager())
	{
		NM->TogglePlayback();
	}
}

void UMainMenuWidget::OnLoopClicked()
{
	RunAction(Vision::EAction::LoopToggle);
}

void UMainMenuWidget::OnSaveClicked()
{
	if (auto* NM = GetNoteManager())
	{
		NM->MidiStatus.Reset();
		const bool bTake = NM->IsRecording() || NM->HasPerformance();
		const bool bMidi = bTake && NM->SaveMidi();
		const bool bSettings = NM->SaveStudio();
		if (bTake && !bMidi) Toast(NM->MidiStatus, EVisionToast::Error);
		else if (!bSettings) Toast(TEXT("Could not save settings. ") + NM->SaveStatus, EVisionToast::Error);
		else Toast(bMidi ? NM->MidiStatus + TEXT(" and the settings") : FString(TEXT("Settings saved")), EVisionToast::Success, FString(), TEXT("Save"));
	}
}

void UMainMenuWidget::OpenPage(int32 Index)
{
	Preferences->Page = Index;
	if (!IsOpen(Preferences)) ToggleSettings();
	else Preferences->Refresh();
}

void UMainMenuWidget::OnPresetsClicked() { OpenPage(4); }
void UMainMenuWidget::OnShortcutsClicked() { OpenPage(8); }

void UMainMenuWidget::OnTimelineGrabbed()
{
	bGrabbed = true;
	if (UNoteManagerSubsystem* NM = GetNoteManager()) NM->BeginScrub();
}

void UMainMenuWidget::OnTimelineMoved(float Value)
{
	// The slider also reports the values we set while playing.
	if (!bGrabbed) return;
	if (UNoteManagerSubsystem* NM = GetNoteManager()) NM->Seek(Value * NM->GetDuration());
}

void UMainMenuWidget::OnTimelineReleased()
{
	bGrabbed = false;
	if (UNoteManagerSubsystem* NM = GetNoteManager()) NM->EndScrub();
}

void UMainMenuWidget::OnSlowerClicked()
{
	RunAction(Vision::EAction::Slower);
}

void UMainMenuWidget::OnTempoClicked()
{
	if (UNoteManagerSubsystem* NM = GetNoteManager())
	{
		NM->ResetTempo();
		Toast(NM->GetMode() == EVisionMode::Playback ? FString(TEXT("Speed back to 100%")) : FString::Printf(TEXT("Grid tempo back to %.0f"), NM->GetCurrentTempo()),
			EVisionToast::Info, FString(), TEXT("Tempo"));
	}
}

void UMainMenuWidget::OnFasterClicked()
{
	RunAction(Vision::EAction::Faster);
}

void UMainMenuWidget::OnSheetClicked()
{
	if (UNoteManagerSubsystem* NM = GetNoteManager()) RunAction(NM->bCinema ? Vision::EAction::ToggleLine : Vision::EAction::ToggleSheet);
}

void UMainMenuWidget::OnRevealClicked()
{
	RunAction(Vision::EAction::NoteDisplay);
}

// ---------------------------------------------------------------------------
// Score import (Windows file dialog)
// ---------------------------------------------------------------------------

void UMainMenuWidget::OnImportScoreClicked()
{
	ChooseScore(false);
}

void UMainMenuWidget::OnSectionsClicked()
{
	ShowSections(!IsOpen(Sections));
}

void UMainMenuWidget::ShowSections(bool bShow, bool bUseLoaded)
{
	if (bShow && IsOpen(Preferences)) ToggleSettings();
	const bool bWasShown = IsOpen(Sections);
	SetOpen(Sections, bShow);
	// Letters typed into a name must not play notes or start the piece.
	if (UNoteManagerSubsystem* NM = GetNoteManager()) NM->bTyping = bShow;
	if (bShow && !bWasShown && bUseLoaded) Sections->Browse();
	if (!bShow && bWasShown) FSlateApplication::Get().SetAllUserFocusToGameViewport();
	LastMotion = FPlatformTime::Seconds();
}

void UMainMenuWidget::ChooseScore(bool bSections, bool bTakes)
{
#if PLATFORM_WINDOWS
	if (!bImporting) PauseForPicker();
	OPENFILENAMEW Ofn;
	wchar_t FilePath[4096] = { 0 };
	ZeroMemory(&Ofn, sizeof(Ofn));
	Ofn.lStructSize = sizeof(Ofn);
	Ofn.hwndOwner = static_cast<HWND>(const_cast<void*>(FSlateApplication::Get().FindBestParentWindowHandleForDialogs(nullptr)));
	Ofn.lpstrFilter = L"Sheet music (PDF, MIDI, MusicXML)\0*.pdf;*.mid;*.midi;*.xml;*.musicxml\0Sheet music PDF\0*.pdf\0All Files\0*.*\0";
	FString Folder;
	if (bTakes)
	{
		Folder=FPaths::ConvertRelativePathToFull(FPianoStudio::Directory()/TEXT("Takes"));
		IFileManager::Get().MakeDirectory(*Folder,true);
		FPaths::MakePlatformFilename(Folder);
		Ofn.lpstrInitialDir=*Folder;
		Ofn.lpstrFilter=L"Vision takes\0*.mid;*.midi\0";
	}
	Ofn.lpstrFile   = FilePath;
	Ofn.nMaxFile    = UE_ARRAY_COUNT(FilePath);
	Ofn.Flags       = OFN_PATHMUSTEXIST | OFN_FILEMUSTEXIST | OFN_NOCHANGEDIR;

	if (GetOpenFileNameW(&Ofn))
	{
		const FString Path(FilePath);
		if (bSections || !bTakes)
		{
			FScoreSection Whole;
			Whole.Source = Path;
			ShowSections(true, false);
			Sections->Edit(Whole);
		}
		else ImportScore(Path);
	}
#else
	// No PDF here yet: neither reader has been made to run outside Windows.
	if (!bImporting) PauseForPicker();
	FString Folder;
	if (bTakes)
	{
		Folder = FPaths::ConvertRelativePathToFull(FPianoStudio::Directory() / TEXT("Takes"));
		IFileManager::Get().MakeDirectory(*Folder, true);
	}
	const FString Path = VisionDialogs::File(bTakes ? TEXT("Vision takes\0*.mid;*.midi\0") : TEXT("Sheet music (MIDI, MusicXML)\0*.mid;*.midi;*.xml;*.musicxml\0"), false, FString(), Folder);
	if (Path.IsEmpty()) return;
	if (bSections || !bTakes)
	{
		FScoreSection Whole;
		Whole.Source = Path;
		ShowSections(true, false);
		Sections->Edit(Whole);
	}
	else ImportScore(Path);
#endif
}

void UMainMenuWidget::ImportScore(const FString& Path)
{
	FScoreSection Whole;
	Whole.Source = Path;
	ImportSection(Whole);
}

static bool SameRange(const FScoreSection& A, const FScoreSection& B)
{
	return FPaths::IsSamePath(A.Source, B.Source) && A.FirstPage == B.FirstPage && A.LastPage == B.LastPage
		&& A.FirstBar == B.FirstBar && A.LastBar == B.LastBar && A.StartAt == B.StartAt && A.EndAt == B.EndAt;
}

void UMainMenuWidget::ImportSection(const FScoreSection& Section)
{
	if (auto* NM = GetNoteManager(); NM && NM->HasPerformance() && !Loaded.Source.IsEmpty() && SameRange(Loaded, Section)
		&& bImporting)
	{
		bBackgroundRead = true;
		OnPlaybackModeClicked();
		return;
	}
	for (const auto& Ready : ReadyScores)
		if (SameRange(Ready.Section, Section)) { OpenReady(Ready.Score); return; }
	if (IsReaderBusy() || !ImportQueue.IsEmpty())
	{
		if ((bImporting && SameRange(Reading, Section)) || ImportQueue.ContainsByPredicate(
			[&Section](const FScoreSection& Item) { return SameRange(Item, Section); }))
		{
			Toast(TEXT("This score is already being read or queued."), EVisionToast::Info);
			return;
		}
		ImportQueue.Add(Section);
		Toast(FString::Printf(TEXT("Queued %s (#%d)"), *Section.GetName(), ImportQueue.Num()), EVisionToast::Info);
		return;
	}
	BeginReading(Section, false);
}

void UMainMenuWidget::BeginReading(const FScoreSection& Section, bool bBackground)
{
	Reading = Section;
	bBackgroundRead = bBackground;
	// Renders without a player open the score at once, unless they are there to check the card.
	const bool bNoPlayer = FParse::Param(FCommandLine::Get(), TEXT("RenderOffscreen")) && !FParse::Param(FCommandLine::Get(), TEXT("ProbeReader")) && !FParse::Param(FCommandLine::Get(), TEXT("ProbeReaderOpen"));
	if (Section.IsPdf() && !bNoPlayer) ReaderCard->Ask(Section);
	else StartImport(Section);
}

void UMainMenuWidget::CancelImport()
{
	if (!ImportCancel) return;
	ImportCancel->Store(true);
	ImportCancel.Reset();
	bImporting = false;
	BtnImportScore->SetIsEnabled(true);
	BtnStartRecord->SetIsEnabled(true);
	ReaderCard->Close();
	Toast(TEXT("Reading cancelled. Nothing was opened."), EVisionToast::Info, FString(), TEXT("Import"));
}

void UMainMenuWidget::StartImport(const FScoreSection& Section)
{
	if (bImporting) { ImportSection(Section); return; }
	if (!bBackgroundRead) PauseForPicker();
	bImporting = true;
	const auto Token = MakeShared<TAtomic<bool>>(false);
	ImportCancel = Token;
	BtnStartRecord->SetIsEnabled(false);
	ClearPassingToasts();
	ReaderCard->Show(Section);
	Async(EAsyncExecution::Thread, [Weak = TWeakObjectPtr<UMainMenuWidget>(this), Section, Token]()
	{
		FParsedScore Parsed = USheetMusicParser::ParseSection(Section, [Weak, Token](const FString& Step, float Share)
		{
			AsyncTask(ENamedThreads::GameThread, [Weak, Token, Step, Share]()
			{
				if (UMainMenuWidget* Menu = Weak.Get(); Menu && !Token->Load()) Menu->ReaderCard->Update(Step, Share);
			});
		}, &Token.Get());
		AsyncTask(ENamedThreads::GameThread, [Weak, Section, Token, Score = MoveTemp(Parsed)]() mutable
		{
			UMainMenuWidget* Menu = Weak.Get();
			if (!Menu || Token->Load()) return;
			Menu->ImportCancel.Reset();
			Menu->bImporting = false;
			Menu->BtnImportScore->SetIsEnabled(true);
			Menu->BtnStartRecord->SetIsEnabled(true);
			Menu->ReaderCard->Close();
			if (Score.bClockFailed)
			{
				Menu->ReaderCard->Fail(Section, Score.ErrorMessage);
				UE_LOG(LogTemp, Warning, TEXT("[Vision] Clock: %s"), *Score.ErrorMessage);
				return;
			}
			if (!Score.bSuccess)
			{
				Menu->Toast(FString::Printf(TEXT("Could not open %s. %s"), *Section.GetName(), *Score.ErrorMessage), EVisionToast::Error);
				UE_LOG(LogTemp, Warning, TEXT("[Vision] Score parse error: %s"), *Score.ErrorMessage);
				return;
			}
			auto* NM = Menu->GetNoteManager();
			if (Menu->bBackgroundRead || (NM && (NM->IsPlayingBack() || NM->IsRecording())))
			{
				Menu->ReadyScores.Add(FReadyScore{Section, MakeShared<FParsedScore>(MoveTemp(Score))});
				Menu->Toast(Section.GetName() + TEXT(" is ready. Open it from Library."), EVisionToast::Success);
				UE_LOG(LogTemp, Display, TEXT("Queued score ready: %s"), *Section.GetName());
				return;
			}
			Menu->OpenParsed(Section, Score);
		});
	});
}

void UMainMenuWidget::OpenReady(const TSharedPtr<const FParsedScore>& Score)
{
	const int32 Index = ReadyScores.IndexOfByPredicate([&Score](const FReadyScore& Item) { return Item.Score == Score; });
	if (Index == INDEX_NONE) return;
	if (auto* NM = GetNoteManager(); !NM || NM->IsRecording()) return;
	const FReadyScore Ready = ReadyScores[Index];
	ReadyScores.RemoveAt(Index);
	if (bImporting) bBackgroundRead = true;
	PauseForPicker();
	OpenParsed(Ready.Section, *Ready.Score);
}

void UMainMenuWidget::OpenParsed(const FScoreSection& Section, const FParsedScore& Score)
{
	const bool bPdf = Section.IsPdf();
	if (UNoteManagerSubsystem* NM = GetNoteManager())
	{
		// A backdrop may be chosen before the score. Only timing is piece-specific.
		++MediaJob;
		NM->bMatching = false;
		for (auto* Clip : {&Film, &Track}) if (Clip->bMatched) OpenClip(*Clip, FString(), false);
		MediaStatus = MediaName();
		NM->SetSource(Section.Source, Section.FirstPage, Score.CutBars, bPdf && Section.Reader == 0);
		NM->LoadParsedScore(Score);
		SheetMusic->Title = Section.GetName();
		Loaded = Section;
		LoadedBars = Score.SourceBars;
		LoadedCut = Score.CutBars;
		LoadedNumber = Score.FirstNumber;
		// Show the first page and the first notes, ready to fall.
		NM->Seek(0.);
		UE_LOG(LogTemp, Display, TEXT("Score loaded: %d notes, %.1f BPM"), Score.Notes.Num(), Score.BPM);
#if !UE_BUILD_SHIPPING
		if (FParse::Param(FCommandLine::Get(),TEXT("RenderOffscreen")))
		{
			if (FParse::Param(FCommandLine::Get(),TEXT("ProbeSaveStudio"))) NM->SaveMidi();
			if (FParse::Param(FCommandLine::Get(),TEXT("ProbeSwitching"))) ProbeSwitching();
			if (FParse::Param(FCommandLine::Get(),TEXT("ProbeBook"))) ProbeBook();
			if (FParse::Param(FCommandLine::Get(),TEXT("ProbeGuided"))) { NM->Look.Practice=1; NM->ApplyPreferences(); }
			if (FParse::Param(FCommandLine::Get(),TEXT("ProbeLoop")))
			{
				NM->Seek(.25); NM->SetLoopPoint(false);
				NM->Seek(1.75); NM->SetLoopPoint(true);
				NM->Seek(.25);
			}
		}
		FString Clip;
		if (FParse::Param(FCommandLine::Get(), TEXT("RenderOffscreen")) && FParse::Value(FCommandLine::Get(), TEXT("ProbeMedia="), Clip))
			OpenMedia(Clip, FParse::Param(FCommandLine::Get(), TEXT("ProbeMatch")));
		if (FParse::Param(FCommandLine::Get(), TEXT("RenderOffscreen")) &&
			!NM->bMatching && FParse::Param(FCommandLine::Get(), TEXT("ProbePlayback"))) NM->StartPlayback();
#endif
		Toast(FString::Printf(TEXT("Opened %s: %d notes."), *Section.GetName(), Score.Notes.Num()), EVisionToast::Success,
			Vision::Hint(TEXT("Play"), Vision::EAction::PlayPause), TEXT("Import"));
		if (!Score.Warning.IsEmpty()) Toast(Score.Warning, EVisionToast::Warning);
		else if (bPdf) Toast(TEXT("The notes were read from a picture of the page, so a few may be wrong."), EVisionToast::Warning);
	}
}

// ---------------------------------------------------------------------------
// Helpers
// ---------------------------------------------------------------------------

UNoteManagerSubsystem* UMainMenuWidget::GetNoteManager() const
{
	if (const UWorld* W = GetWorld())
	{
		if (const UGameInstance* GI = W->GetGameInstance())
		{
			return GI->GetSubsystem<UNoteManagerSubsystem>();
		}
	}
	return nullptr;
}
