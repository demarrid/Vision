#include "UI/PdfReaderCard.h"
#include "Release/VisionRelease.h"
#include "Parsing/SheetMusicParser.h"
#include "Subsystems/NoteManagerSubsystem.h"
#include "UI/MainMenuWidget.h"
#include "UI/RecitalWidgets.h"
#include "Engine/GameInstance.h"
#include "Framework/Application/SlateApplication.h"
#include "Widgets/Notifications/SProgressBar.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SOverlay.h"

using namespace Recital;

namespace
{
const FSlateBrush* CardBrush()
{
	static const FSlateRoundedBoxBrush Brush(Panel, 14.f, Line, 1.f);
	return &Brush;
}

const FProgressBarStyle& BarStyle()
{
	static const FProgressBarStyle Style = []()
	{
		FProgressBarStyle S = FCoreStyle::Get().GetWidgetStyle<FProgressBarStyle>("ProgressBar");
		S.SetBackgroundImage(FSlateRoundedBoxBrush(Ink, 4.f));
		S.SetFillImage(FSlateRoundedBoxBrush(FLinearColor::White, 4.f));
		return S;
	}();
	return Style;
}
}

TSharedRef<SWidget> UPdfReaderCard::RebuildWidget()
{
	SAssignNew(Frame, SBox);
	Refresh();
	return Frame.ToSharedRef();
}

void UPdfReaderCard::ReleaseSlateResources(bool bReleaseChildren)
{
	Super::ReleaseSlateResources(bReleaseChildren);
	Frame.Reset();
}

void UPdfReaderCard::Enter(EState Next)
{
	const bool bWas = IsAsking();
	State = Next;
	SetVisibility(State == EState::Closed ? ESlateVisibility::Collapsed : IsAsking() ? ESlateVisibility::Visible : ESlateVisibility::SelfHitTestInvisible);
	if (bWas != IsAsking())
	{
		// Keys answer the card. They must not play notes or start the piece.
		if (const UGameInstance* Game = GetWorld() ? GetWorld()->GetGameInstance() : nullptr)
			if (auto* NM = Game->GetSubsystem<UNoteManagerSubsystem>()) NM->bTyping = IsAsking();
		FSlateApplication::Get().SetAllUserFocusToGameViewport();
	}
	Refresh();
}

void UPdfReaderCard::Ask(const FScoreSection& Section)
{
	Pending = Section;
	if (!Pending.Reader) Pending.Reader = LastReader;
	ReadCacheState();
	// The reader that is there, when only one is.
	if (!HasReader(Pending.Reader) && HasReader(1 - Pending.Reader)) Pending.Reader = 1 - Pending.Reader;
	Enter(EState::Ask);
}

void UPdfReaderCard::ReadCacheState()
{
	const EClockCacheState Cache = USheetMusicParser::ClockCacheState(Pending.Source);
	bReady = Cache == EClockCacheState::Ready;
	bHasCache = Cache == EClockCacheState::Ready || Cache == EClockCacheState::Stored;
	bResetPending = Cache == EClockCacheState::ResetPending;
}

void UPdfReaderCard::AskReset(const FScoreSection& Section, bool bReturn)
{
	if (!Menu.IsValid() || Menu->IsImporting()) return;
	Pending = Section;
	bReturnToReader = bReturn;
	ResetError.Empty();
	ReadCacheState();
	if (!bHasCache)
	{
		Menu->Toast(bResetPending ? TEXT("Clock will read this PDF again on its next accurate opening.")
			: TEXT("There is no saved Clock reading for this PDF."), EVisionToast::Info);
		return;
	}
	Enter(EState::ConfirmReset);
}

void UPdfReaderCard::BackFromReset()
{
	if (bReturnToReader) Enter(EState::Ask);
	else Close();
}

void UPdfReaderCard::ResetReading()
{
	if (!Menu.IsValid()) { Close(); return; }
	if (Menu->IsImporting())
		ResetError = TEXT("Another reading is still in progress. Try again when it is done.");
	else ResetError = USheetMusicParser::QueueClockReset(Pending.Source);
	if (!ResetError.IsEmpty())
	{
		Refresh();
		return;
	}
	ReadCacheState();
	if (Menu.IsValid()) Menu->Toast(TEXT("Clock reading cleared. The next accurate opening will read this PDF again."), EVisionToast::Success);
	if (bReturnToReader)
	{
		// The cached reading no longer makes Clock usable without its optional reader.
		Pending.Reader = 0;
		Enter(EState::Ask);
	}
	else Close();
}

void UMainMenuWidget::AskClockReset()
{
	if (bImporting || !ReaderCard || ReaderCard->IsAsking())
	{
		Toast(TEXT("Wait until the reader is finished."), EVisionToast::Info);
		return;
	}
	if (!Loaded.IsPdf())
	{
		Toast(TEXT("Open a PDF score first."), EVisionToast::Info);
		return;
	}
	PauseForPicker();
	ReaderCard->AskReset(Loaded);
}

void UPdfReaderCard::Fail(const FScoreSection& Section, const FString& Why)
{
	Pending = Section;
	Reason = Why;
	Enter(EState::Failed);
}

void UPdfReaderCard::Show(const FScoreSection& Section)
{
	Pending = Section;
	Step = Pending.IsPdf() ? TEXT("Opening the PDF") : TEXT("Reading score");
	Share = 0.f;
	Started = FPlatformTime::Seconds();
	Enter(EState::Working);
}

void UPdfReaderCard::Update(const FString& InStep, float InShare)
{
	Step = InStep;
	Share = FMath::Max(Share, InShare);
}

void UPdfReaderCard::Close()
{
	Enter(EState::Closed);
}

bool UPdfReaderCard::HasReader(int32 Reader) const
{
	return (Reader == 0 && bReady) || FVisionRelease::Get().Has(Reader ? TEXT("basic-pdf") : TEXT("accurate-pdf"));
}

void UPdfReaderCard::Confirm()
{
	if (!IsAsking()) return;
	if (State == EState::ConfirmReset) { ResetReading(); return; }
	if (!HasReader(State == EState::Failed ? 1 : Pending.Reader))
	{
		// The download says its size before it starts. The PDF is opened again afterwards, when the player chooses to.
		Close();
		if (Menu.IsValid()) Menu->OpenPage(9);
		return;
	}
	if (State == EState::Failed) Pending.Reader = 1;
	else LastReader = Pending.Reader;
	const FScoreSection Section = Pending;
	Close();
	if (Menu.IsValid()) Menu->StartImport(Section);
}

TSharedRef<SWidget> UPdfReaderCard::Choice(int32 Reader, const FString& Name, const FString& About)
{
	static const FButtonStyle Style = []()
	{
		FButtonStyle S;
		S.Normal = FSlateRoundedBoxBrush(FLinearColor::White, 7.f);
		S.Hovered = FSlateRoundedBoxBrush(FLinearColor::White, 7.f, Mist, 1.f);
		S.Pressed = FSlateRoundedBoxBrush(FLinearColor::White, 7.f, Brass, 1.5f);
		S.NormalPadding = S.PressedPadding = FMargin(0.f);
		return S;
	}();
	const auto On = [this, Reader]() { return Pending.Reader == Reader; };
	return SNew(SButton).ButtonStyle(&Style).IsFocusable(false).ContentPadding(FMargin(16, 13))
		.ButtonColorAndOpacity_Lambda([On]() { return On() ? Color(TEXT("673948")) : Color(TEXT("473447")); })
		.OnClicked_Lambda([this, Reader]() { Pending.Reader = Reader; Refresh(); return FReply::Handled(); })
		[
			SNew(SHorizontalBox)
			+SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Top).Padding(0, 1, 13, 0)
			[
				SNew(STextBlock).Font(Icon(15)).Text_Lambda([On]() { return FText::FromString(On() ? TEXT("\uECCB") : TEXT("\uECCA")); })
				.ColorAndOpacity_Lambda([On]() -> FSlateColor { return On() ? Brass : Mist; })
			]
			+SHorizontalBox::Slot().FillWidth(1)
			[
				SNew(SVerticalBox)
				+SVerticalBox::Slot().AutoHeight()[TextLabel(Name, 14, Ivory, true)]
				+SVerticalBox::Slot().AutoHeight().Padding(0, 5, 0, 0)
				[SNew(STextBlock).Font(Recital::UI(12)).ColorAndOpacity(Mist).AutoWrapText(true).Text(FText::FromString(About))]
			]
		];
}

void UPdfReaderCard::Refresh()
{
	if (!Frame) return;
	const TSharedRef<SVerticalBox> Body = SNew(SVerticalBox);
	const auto Add = [&Body](const TSharedRef<SWidget>& Widget, float Above) { Body->AddSlot().AutoHeight().Padding(0, Above, 0, 0)[Widget]; };
	const auto Text = [](const FString& Value) { return SNew(STextBlock).Font(Recital::UI(12)).ColorAndOpacity(Mist).AutoWrapText(true).Text(FText::FromString(Value)); };
	const auto Answer = [this](const TCHAR* Yes)
	{
		return SNew(SHorizontalBox)
			+SHorizontalBox::Slot().FillWidth(1)[SNew(SBox)]
			+SHorizontalBox::Slot().AutoWidth().Padding(0, 0, 9, 0)[Button(TEXT("Cancel"), [this]() { Close(); })]
			+SHorizontalBox::Slot().AutoWidth()[Button(Yes, [this]() { Confirm(); }, {}, true)];
	};
	if (State == EState::Ask)
	{
		Add(Label(TEXT("Read sheet music"), 23, Ivory), 0);
		Add(Text(Pending.GetName()), 5);
		Add(Choice(0, TEXT("Accurate reader"), bReady ? TEXT("Clock. This PDF has been read before, so it opens quickly.")
			: !HasReader(0) ? TEXT("Clock. Not installed yet. It is a large download and needs an NVIDIA graphics card.")
			: TEXT("Clock, which uses the graphics card. The first reading takes a while, and later it opens quickly.")), 18);
		if (bHasCache)
		{
			Add(SNew(SHorizontalBox)
				+SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center)[Text(TEXT("Want a fresh reading?"))]
				+SHorizontalBox::Slot().AutoWidth()[Button(TEXT("Clear Clock reading..."), [this](){ AskReset(Pending, true); })], 8);
		}
		else if (bResetPending)
			Add(Text(TEXT("Clock will read this PDF afresh the next time you choose the accurate reader.")), 8);
		Add(Choice(1, TEXT("Basic reader"), HasReader(1) ? TEXT("Audiveris. It works without the graphics card, but makes more mistakes.")
			: TEXT("Audiveris. Not installed yet. It works on any PC, but makes more mistakes.")), 9);
		Add(Answer(HasReader(Pending.Reader) ? TEXT("Open") : TEXT("Get this reader")), 20);
	}
	else if (State == EState::ConfirmReset)
	{
		Add(Label(TEXT("Clear the saved Clock reading?"), 23, Ivory), 0);
		Add(Text(Pending.GetName()), 5);
		Add(Text(TEXT("Clock will start from the original PDF on its next accurate opening. This applies to every saved section of the same PDF (including identical copies). It may take a while to read again.")), 14);
		Add(Text(TEXT("Your PDF, library entries, settings, custom work and basic-reader results stay. The currently open score remains in memory. The old reading is kept for comparison and replaced only when the new reading succeeds.")), 10);
		if (!FVisionRelease::Get().Has(TEXT("accurate-pdf")))
			Add(Text(TEXT("Clock is not currently installed. You will need the accurate-reader download before you can read this PDF again.")), 10);
		if (!ResetError.IsEmpty())
			Add(SNew(STextBlock).Font(Recital::UI(12)).ColorAndOpacity(Brass).AutoWrapText(true).Text(FText::FromString(ResetError)), 12);
		Add(SNew(SHorizontalBox)
			+SHorizontalBox::Slot().FillWidth(1)[SNew(SBox)]
			+SHorizontalBox::Slot().AutoWidth().Padding(0, 0, 9, 0)[Button(TEXT("Cancel"), [this]() { BackFromReset(); })]
			+SHorizontalBox::Slot().AutoWidth()[Button(TEXT("Clear reading"), [this]() { Confirm(); }, {}, true)], 20);
	}
	else if (State == EState::Failed)
	{
		Add(Label(TEXT("The accurate reader could not read this PDF"), 23, Ivory), 0);
		Add(Text(Reason), 9);
		Add(Text(TEXT("You can open it with the basic reader (Audiveris) instead. It may get more notes wrong.")), 7);
		Add(Answer(HasReader(1) ? TEXT("Use the basic reader") : TEXT("Get the basic reader")), 20);
	}
	else if (State == EState::Working)
	{
		Add(SNew(SHorizontalBox)
			+SHorizontalBox::Slot().FillWidth(1)[SNew(STextBlock).Font(Recital::UI(13, true)).ColorAndOpacity(Ivory).OverflowPolicy(ETextOverflowPolicy::Ellipsis).Text(FText::FromString(Pending.GetName()))]
			+SHorizontalBox::Slot().AutoWidth().Padding(12, 0, 0, 0)[TextLabel(!Pending.IsPdf() ? TEXT("") : Pending.Reader ? TEXT("Basic reader") : TEXT("Accurate reader"), 12, Brass)], 0);
		Add(SNew(SBox).HeightOverride(8.f)[SNew(SProgressBar).Style(&BarStyle()).FillColorAndOpacity(Jade)
			.Percent_Lambda([this]() -> TOptional<float> { return Share; })], 12);
		Add(SNew(SHorizontalBox)
			+SHorizontalBox::Slot().FillWidth(1)[SNew(STextBlock).Font(Recital::UI(12)).ColorAndOpacity(Mist).Text_Lambda([this]() { return FText::FromString(Step); })]
			+SHorizontalBox::Slot().AutoWidth().Padding(12, 0, 0, 0)[SNew(STextBlock).Font(Recital::UI(12)).ColorAndOpacity(Mist).Text_Lambda([this]()
			{
				const int32 Seconds = FMath::FloorToInt32(FPlatformTime::Seconds() - Started);
				return FText::FromString(FString::Printf(TEXT("%d%%   %d:%02d"), FMath::FloorToInt32(Share * 100.f), Seconds / 60, Seconds % 60));
			})], 10);
		Add(SNew(SHorizontalBox)
			+SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center)[SNew(STextBlock).Font(Recital::UI(12)).ColorAndOpacity(Mist)
				.Text_Lambda([this]() { const int32 N = Menu.IsValid() ? Menu->QueuedCount() : 0;
					return N ? FText::FromString(FString::Printf(TEXT("%d queued"), N)) : FText::GetEmpty(); })]
			+SHorizontalBox::Slot().AutoWidth().Padding(0,0,8,0)[Button(TEXT("Queue another"), [this]() { if (Menu.IsValid()) Menu->ChooseScore(false); })]
			+SHorizontalBox::Slot().AutoWidth()[Button(TEXT("Cancel"), [this]()
		{
			if (Menu.IsValid()) Menu->CancelImport();
		})], 12);
	}
	const bool bWorking = State == EState::Working;
	// UWidget owns the root visibility, including the closed and background states.
	Frame->SetContent(
		SNew(SBorder).Visibility(bWorking ? EVisibility::SelfHitTestInvisible : EVisibility::Visible).BorderImage(FCoreStyle::Get().GetBrush(bWorking ? "NoBorder" : "WhiteBrush")).BorderBackgroundColor(FLinearColor(0.f, 0.f, 0.f, .55f))
		.HAlign(bWorking ? HAlign_Right : HAlign_Center).VAlign(bWorking ? VAlign_Bottom : VAlign_Center).Padding(bWorking ? FMargin(0, 0, 20, 20) : FMargin(0))
		[
			SNew(SArrive)
			[
				SNew(SBox).WidthOverride(bWorking ? 460.f : 500.f)
				[
					SNew(SBorder).BorderImage(CardBrush()).Padding(bWorking ? FMargin(20, 16) : FMargin(28, 24))[Body]
				]
			]
		]);
}
