#include "UI/RecitalInterpretation.h"
#include "UI/RecitalTooltips.h"

#include "Engine/GameInstance.h"
#include "Framework/Application/SlateApplication.h"
#include "Notation/Engraver.h"
#include "Subsystems/NoteManagerSubsystem.h"
#include "UI/MainMenuWidget.h"
#include "UI/RecitalPanel.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/Input/SSlider.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/Layout/SUniformGridPanel.h"
#include "Widgets/Layout/SWrapBox.h"
#include "VisionDialogs.h"
#include "VisionPaths.h"
#include "Widgets/SBoxPanel.h"

#if PLATFORM_WINDOWS
#include "Windows/AllowWindowsPlatformTypes.h"
#include <commdlg.h>
#include "Windows/HideWindowsPlatformTypes.h"
#endif

using EScope = FInterpreter::EScope;
namespace Music = Interpretation;

using namespace RecitalPanel;

static const TCHAR* const AudioFiles = TEXT("Recordings (audio or video)\0*.m4a;*.mp3;*.wav;*.flac;*.ogg;*.aac;*.opus;*.mp4\0All files\0*.*\0");
static const TCHAR* const StyleFiles = TEXT("Vision interpretation\0*.interpretation\0");

UNoteManagerSubsystem* URecitalInterpretation::Manager() const
{
	auto* Game = Menu.IsValid() ? Menu->GetGameInstance() : nullptr;
	return Game ? Game->GetSubsystem<UNoteManagerSubsystem>() : nullptr;
}

FInterpreter* URecitalInterpretation::Mind() const
{
	auto* NM = Manager();
	return NM ? &NM->Interpreter : nullptr;
}

TSharedRef<SWidget> URecitalInterpretation::RebuildWidget() { return SAssignNew(Frame, SBox); }

void URecitalInterpretation::ReleaseSlateResources(bool bReleaseChildren)
{
	Super::ReleaseSlateResources(bReleaseChildren);
	Frame.Reset();
	Scroll.Reset();
	Fields.Reset();
}

bool URecitalInterpretation::IsTyping() const
{
	for (const auto& Field : Fields) if (const auto Box = Field.Pin(); Box && Box->HasKeyboardFocus()) return true;
	return false;
}

FString URecitalInterpretation::OpenFile(const TCHAR* Filter, bool bSave, const FString& Name)
{
#if PLATFORM_WINDOWS
	OPENFILENAMEW Dialog{};
	wchar_t Path[4096] = {};
	FCString::Strncpy(Path, *Name, 200);
	Dialog.lStructSize = sizeof(Dialog);
	Dialog.hwndOwner = static_cast<HWND>(const_cast<void*>(FSlateApplication::Get().FindBestParentWindowHandleForDialogs(nullptr)));
	Dialog.lpstrFilter = Filter;
	Dialog.lpstrFile = Path;
	Dialog.nMaxFile = UE_ARRAY_COUNT(Path);
	Dialog.lpstrDefExt = bSave ? L"interpretation" : nullptr;
	Dialog.Flags = OFN_NOCHANGEDIR | OFN_PATHMUSTEXIST | (bSave ? OFN_OVERWRITEPROMPT : OFN_FILEMUSTEXIST);
	if (bSave ? GetSaveFileNameW(&Dialog) : GetOpenFileNameW(&Dialog)) return Path;
	return FString();
#else
	FString Path = VisionDialogs::File(Filter, bSave, bSave ? Name + TEXT(".interpretation") : Name);
	if (bSave && !Path.IsEmpty() && FPaths::GetExtension(Path).IsEmpty()) Path += TEXT(".interpretation");
	return Path;
#endif
}

void URecitalInterpretation::SetScope(EScope Scope)
{
	auto* I = Mind();
	if (!I || I->Scope == Scope) return;
	I->Scope = Scope;
	// The two sides of a comparison belong to the place they were made for.
	I->Book.bHasOther = I->Book.bOnB = false;
	Refresh();
}

void URecitalInterpretation::Update()
{
	auto* NM = Manager();
	if (!NM || !Frame) return;
	auto& I = NM->Interpreter;
	int32 Piece = I.Piece, Section = 0;
	if (I.bMap && NM->HasPerformance())
	{
		const int32 At = NM->GetSourceBar();
		Piece = FMath::Max(0, I.Map.PieceAt(At));
		const auto& List = I.Map.Pieces[Piece].Sections;
		for (int32 s = 0; s < int32(List.size()); ++s) if (List[s].Bar <= At) Section = s;
	}
	const bool bMoved = Piece != I.Piece || Section != I.Section;
	if (bMoved && I.Scope != EScope::Everywhere) I.Book.bHasOther = I.Book.bOnB = false;
	I.Piece = Piece;
	I.Section = Section;
	const FString Step = I.Tool ? I.Tool->Step : I.Problem;
	if (bMoved || SeenPiece != Piece || SeenSection != Section || SeenKey != I.Key || bSeenTool != I.Tool.IsValid() || bSeenML != NM->UsesML() || (!I.Tool && SeenStep != Step))
	{
		// A name that is being typed is not thrown away for a new section.
		if (IsTyping() && SeenKey == I.Key) return;
		Refresh();
	}
}

void URecitalInterpretation::Pick(const FString& Id)
{
	auto* I = Mind();
	if (!I) return;
	Doomed.Reset();
	if (Place == 1)
	{
		I->Blend(Id, I->Current().Mix > 0 ? I->Current().Mix : .5f);
		Place = 0;
	}
	else if (!I->Current().Second.IsEmpty())
	{
		const FString Second = I->Current().Second;
		const float Mix = I->Current().Mix;
		I->Choose(Id);
		I->Blend(Second, Mix);
	}
	else I->Choose(Id);
	Refresh();
}

TSharedRef<SWidget> URecitalInterpretation::Card(const FString& Id, const FString& Name, const FString& Note, bool bMine)
{
	auto* I = Mind();
	const auto Chosen = [I, Id]() { return I->Current().Preset == Id || I->Current().Second == Id; };
	const auto Favourite = [I, Id]() { return I->Book.Favourites.Contains(Id); };
	auto Tools = SNew(SHorizontalBox);
	if (bMine)
	{
		Tools->AddSlot().AutoWidth()[Tool(TEXT("\uE8AC"), TEXT("Rename"), [this, Id, Name]() { Renaming = Id; NewName = Name; Refresh(); }, {}, 11)];
		Tools->AddSlot().AutoWidth()[Tool(TEXT("\uE74D"), Doomed == Id ? TEXT("Delete? Press again") : TEXT("Delete"), [this, I, Id]()
		{
			if (Doomed == Id) { I->Remove(Id); Doomed.Reset(); }
			else Doomed = Id;
			Refresh();
		}, [this, Id]() { return Doomed == Id ? Brass : Mist; }, 11)];
	}
	Tools->AddSlot().AutoWidth()[SNew(SButton).ButtonStyle(FCoreStyle::Get(), "NoBorder").IsFocusable(false).ContentPadding(FMargin(6, 5)).ToolTip(Recital::Tip(Say(TEXT("Favourite"))))
		.OnClicked_Lambda([this, I, Id]() { I->ToggleFavourite(Id); Refresh(); return FReply::Handled(); })
		[SNew(STextBlock).Font(Icon(12)).Text_Lambda([Favourite]() { return Say(Favourite() ? TEXT("\uE735") : TEXT("\uE734")); }).ColorAndOpacity_Lambda([Favourite]() -> FSlateColor { return Favourite() ? Brass : Mist; })]];
	return SNew(SBox).HeightOverride(58)
		[SNew(SButton).ButtonStyle(&CardStyle()).IsFocusable(false).ContentPadding(FMargin(13, 5, 4, 5)).HAlign(HAlign_Fill).VAlign(VAlign_Center).ToolTip(Recital::Tip(Say(Note)))
			.ButtonColorAndOpacity_Lambda([Chosen]() { return Chosen() ? Color(TEXT("673948")) : Panel; })
			.OnClicked_Lambda([this, Id]() { Pick(Id); return FReply::Handled(); })
			[SNew(SHorizontalBox)
				+SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center)
				[SNew(SVerticalBox)
					+SVerticalBox::Slot().AutoHeight()[SNew(STextBlock).Font(Font(15)).Text(Say(Name)).ColorAndOpacity_Lambda([Chosen]() -> FSlateColor { return Chosen() ? Brass : Ivory; })]
					+SVerticalBox::Slot().AutoHeight().Padding(0, 1, 0, 0)[SNew(STextBlock).Font(Recital::UI(9)).Text(Say(Note)).ColorAndOpacity(Mist).OverflowPolicy(ETextOverflowPolicy::Ellipsis)]]
				+SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)[Tools]]];
}

TSharedRef<SWidget> URecitalInterpretation::Styles()
{
	auto* I = Mind();
	auto Body = SNew(SVerticalBox);
	const auto Add = [&Body](TSharedRef<SWidget> Widget, float Above = 0, float Below = 8) { Body->AddSlot().AutoHeight().Padding(0, Above, 0, Below)[Widget]; };

	// Two places and a slider between them. Whatever is pressed next goes to the marked place.
	const auto Holder = [this, I](int32 Which)
	{
		const auto Name = [I, Which]()
		{
			const auto& C = I->Current();
			if (Which) return C.Second.IsEmpty() ? FString(TEXT("Blend with\u2026")) : I->NameOf(C.Second);
			return I->NameOf(C.Preset);
		};
		return SNew(SBox).HeightOverride(42).WidthOverride(172)
			[SNew(SButton).ButtonStyle(&CardStyle()).IsFocusable(false).HAlign(HAlign_Center).VAlign(VAlign_Center).ToolTip(Recital::Tip(Say(Which ? TEXT("Press, then choose the style to mix in") : TEXT("The style you start from"))))
				.ButtonColorAndOpacity_Lambda([this, Which]() { return Place == Which ? Color(TEXT("673948")) : Color(TEXT("473447")); })
				.OnClicked_Lambda([this, Which]() { Place = Which; return FReply::Handled(); })
				[SNew(STextBlock).Font(Font(14)).Text_Lambda([Name]() { return Say(Name()); }).ColorAndOpacity_Lambda([this, Which]() -> FSlateColor { return Place == Which ? Brass : Ivory; })]];
	};
	const auto Blended = [I]() { return !I->Current().Second.IsEmpty(); };
	Add(SNew(SHorizontalBox)
		+SHorizontalBox::Slot().AutoWidth()[Holder(0)]
		+SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center).HAlign(HAlign_Center)
		[SNew(SOverlay)
			+SOverlay::Slot()[SNew(SBox).Visibility_Lambda([Blended]() { return Blended() ? EVisibility::Visible : EVisibility::Collapsed; })
				[Track(0, 1, [I]() { return I->Current().Mix; }, [I](float V) { I->Blend(FString(I->Current().Second), V); }, 150)]]
			+SOverlay::Slot().HAlign(HAlign_Center).VAlign(VAlign_Center)[SNew(STextBlock).Font(Icon(14)).ColorAndOpacity(Mist).Text(Say(TEXT("\uE710")))
				.Visibility_Lambda([Blended]() { return Blended() ? EVisibility::Collapsed : EVisibility::HitTestInvisible; })]]
		+SHorizontalBox::Slot().AutoWidth()[Holder(1)]
		+SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)[SNew(SBox).WidthOverride(28)[SNew(SBox).Visibility_Lambda([Blended]() { return Blended() ? EVisibility::Visible : EVisibility::Collapsed; })
			[Tool(TEXT("\uE711"), TEXT("Stop blending"), [this, I]() { I->Blend(FString(), 0); Place = 0; Refresh(); })]]], 2, 14);

	const auto All = I->Presets();
	const auto Chips = [&](const FString& Title, const TArray<FString>& Ids)
	{
		auto Row = SNew(SWrapBox).UseAllottedSize(true).InnerSlotPadding(FVector2D(6, 6));
		int32 Count = 0;
		for (const FString& Id : Ids)
			for (const auto& P : All) if (P.Id == Id)
			{
				Row->AddSlot()[Button(P.Name, [this, Id]() { Pick(Id); }, [I, Id]() { return I->Current().Preset == Id; })];
				++Count;
			}
		if (!Count) return;
		Add(Caption(Title), 0, 6);
		Add(Row, 0, 14);
	};
	Chips(TEXT("Favourites"), I->Book.Favourites);
	Chips(TEXT("Recent"), I->Book.Recent);

	const auto Grid = [&](const FString& Title, TFunction<bool(const FInterpreter::FListed&)> Wanted)
	{
		auto Cards = SNew(SUniformGridPanel).SlotPadding(FMargin(3));
		int32 Count = 0;
		for (const auto& P : All) if (Wanted(P))
		{
			if (Renaming == P.Id)
			{
				TSharedPtr<SEditableTextBox> Field;
				Cards->AddSlot(Count % 2, Count / 2)[SNew(SBox).HeightOverride(58).VAlign(VAlign_Center)
					[SAssignNew(Field, SEditableTextBox).Style(&FieldStyle()).Font(Font(15)).Text(Say(P.Name)).SelectAllTextWhenFocused(true)
						.OnTextChanged_Lambda([this](const FText& Text) { NewName = Text.ToString(); })
						.OnTextCommitted_Lambda([this, I, Id = P.Id](const FText&, ETextCommit::Type How)
						{
							if (How == ETextCommit::OnEnter && !I->Rename(Id, NewName)) Said = TEXT("That name is taken.");
							Renaming.Reset();
							Refresh();
						})]];
				Fields.Add(Field);
			}
			else Cards->AddSlot(Count % 2, Count / 2)[Card(P.Id, P.Name, P.Note, P.bMine)];
			++Count;
		}
		if (!Count) return;
		Add(Caption(Title), 0, 4);
		Add(Cards, 0, 12);
	};
	Grid(TEXT("Your own"), [](const auto& P) { return P.bMine; });
	Grid(TEXT("Styles"), [](const auto& P) { return !P.bMine && !P.bRecording; });
	Grid(TEXT("After recordings"), [](const auto& P) { return P.bRecording; });

	TSharedPtr<SEditableTextBox> Field;
	const auto Keep = [this, I]()
	{
		if (!I->SaveAs(NewName)) { Said = TEXT("Give it a name first."); return; }
		Said = TEXT("Saved.");
		NewName.Reset();
		Refresh();
	};
	Add(Caption(TEXT("Keep the present settings")), 4, 6);
	Add(SNew(SHorizontalBox)
		+SHorizontalBox::Slot().FillWidth(1)[SAssignNew(Field, SEditableTextBox).Style(&FieldStyle()).Font(Font(14)).HintText(Say(TEXT("Name, such as Sunday recital")))
			.OnTextChanged_Lambda([this](const FText& Text) { NewName = Text.ToString(); })
			.OnTextCommitted_Lambda([Keep](const FText&, ETextCommit::Type How) { if (How == ETextCommit::OnEnter) Keep(); })]
		+SHorizontalBox::Slot().AutoWidth().Padding(6, 0, 0, 0)[Button(TEXT("Save as"), Keep)]
		+SHorizontalBox::Slot().AutoWidth().Padding(6, 0, 0, 0)[Button(TEXT("Export"), [this, I]()
		{
			const FString Path = OpenFile(StyleFiles, true, I->NameOf(I->Current().Preset));
			if (!Path.IsEmpty()) Said = I->Export(Path) ? TEXT("Exported.") : TEXT("The file could not be written.");
		})]
		+SHorizontalBox::Slot().AutoWidth().Padding(6, 0, 0, 0)[Button(TEXT("Import"), [this, I]()
		{
			const FString Path = OpenFile(StyleFiles, false);
			if (Path.IsEmpty()) return;
			const FString Id = I->Import(Path);
			Said = Id.IsEmpty() ? TEXT("That file holds no interpretation.") : TEXT("Imported.");
			if (!Id.IsEmpty()) Pick(Id);
		})], 0, 10);
	Fields.Add(Field);
	return Body;
}

TSharedRef<SWidget> URecitalInterpretation::Knob(int32 k)
{
	auto* I = Mind();
	const auto& K = Music::Knobs[k];
	const FString Unit = UTF8_TO_TCHAR(K.Unit), Sign = K.Min < 0 ? TEXT("+") : TEXT("");
	const auto Changed = [I, k]() { return !FMath::IsNearlyEqual(I->Current().Style.V[k], I->Origin(I->Current()).V[k], .01f); };
	return SNew(SBox).HeightOverride(34).ToolTip(Recital::Tip(Say(UTF8_TO_TCHAR(K.Tip))))
		[SNew(SHorizontalBox)
			+SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center)
			[SNew(STextBlock).Font(Recital::UI(13)).Text(Say(UTF8_TO_TCHAR(K.Name))).ColorAndOpacity_Lambda([Changed]() -> FSlateColor { return Changed() ? Brass : Ivory; })]
			+SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)[Track(K.Min, K.Max, [I, k]() { return I->Current().Style.V[k]; }, [I, k](float V) { I->Set(k, V); }, 226)]
			+SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)[SNew(SBox).WidthOverride(74).HAlign(HAlign_Right)
				[SNew(STextBlock).Font(Recital::UI(12, true)).ColorAndOpacity(Brass).Text_Lambda([I, k, Unit, Sign]()
				{
					const int32 V = FMath::RoundToInt(I->Current().Style.V[k]);
					return Say((V > 0 ? Sign : FString()) + FString::FromInt(V) + (Unit == TEXT("%") || Unit.IsEmpty() ? Unit : TEXT(" ") + Unit));
				})]]
			+SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)[SNew(SBox).WidthOverride(30).HAlign(HAlign_Right)
				[SNew(SBox).Visibility_Lambda([Changed]() { return Changed() ? EVisibility::Visible : EVisibility::Hidden; })
					[Tool(TEXT("\uE7A7"), TEXT("Undo changes to this control"), [I, k]() { I->Reset(k); }, {}, 11)]]]];
}

TSharedRef<SWidget> URecitalInterpretation::Controls()
{
	auto* I = Mind();
	auto Body = SNew(SVerticalBox);
	Body->AddSlot().AutoHeight().Padding(0, 2, 0, 10)[SNew(SHorizontalBox)
		+SHorizontalBox::Slot().AutoWidth()[Button(TEXT("Simple"), [this, I]() { I->Book.bAdvanced = false; I->SaveAt = FPlatformTime::Seconds() + .8; Refresh(); }, [I]() { return !I->Book.bAdvanced; })]
		+SHorizontalBox::Slot().AutoWidth().Padding(4, 0)[Button(TEXT("All controls"), [this, I]() { I->Book.bAdvanced = true; I->SaveAt = FPlatformTime::Seconds() + .8; Refresh(); }, [I]() { return I->Book.bAdvanced; })]
		+SHorizontalBox::Slot().FillWidth(1)[SNew(SBox)]
		+SHorizontalBox::Slot().AutoWidth()[Button(TEXT("Undo changes"), [I]() { I->ResetAll(); })]];
	// How the instrument itself sounds has a panel of its own.
	Body->AddSlot().AutoHeight().Padding(0, 0, 0, 10)[Button(Vision::Hint(TEXT("Piano, room and recording: the Sound panel"), Vision::EAction::Sound), [this]() { if (Menu.IsValid()) Menu->ShowSound(true); })];
	for (int32 g = 0; g < int32(Music::EGroup::Instrument); ++g)
	{
		const FString Name = UTF8_TO_TCHAR(Music::GroupNames[g]);
		TArray<int32> In;
		for (int32 k = 0; k < Music::KnobCount; ++k) if (int32(Music::Knobs[k].Group) == g && (VisionPaths::bExperiments || (k != Music::Learned && k != Music::Reference)) && (I->Book.bAdvanced || Music::Knobs[k].bSimple)) In.Add(k);
		if (In.IsEmpty()) continue;
		const bool bFolded = I->Book.Folded.Contains(Name);
		static const FSlateRoundedBoxBrush Base(Panel, FVector4(2, 14, 2, 14));
		auto Rows = SNew(SVerticalBox);
		Rows->AddSlot().AutoHeight()[SNew(SButton).ButtonStyle(FCoreStyle::Get(), "NoBorder").IsFocusable(false).ContentPadding(FMargin(0, 3))
			.OnClicked_Lambda([this, I, Name]()
			{
				if (!I->Book.Folded.Remove(Name)) I->Book.Folded.Add(Name);
				I->SaveAt = FPlatformTime::Seconds() + .8;
				Refresh();
				return FReply::Handled();
			})
			[SNew(SHorizontalBox)
				+SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0, 0, 10, 0)[Glyph(bFolded ? TEXT("\uE76C") : TEXT("\uE70D"), 10, Brass)]
				+SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center)[Label(Name, 17, Ivory)]
				+SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)[SNew(STextBlock).Font(Recital::UI(11)).ColorAndOpacity(Mist).Text_Lambda([I, In]()
				{
					int32 Changed = 0;
					const auto Origin = I->Origin(I->Current());
					for (int32 k : In) Changed += !FMath::IsNearlyEqual(I->Current().Style.V[k], Origin.V[k], .01f);
					return Say(Changed ? FString::Printf(TEXT("%d changed"), Changed) : FString());
				})]]];
		if (!bFolded)
			for (int32 k : In) Rows->AddSlot().AutoHeight()[Knob(k)];
		Body->AddSlot().AutoHeight().Padding(0, 0, 0, 8)[SNew(SBorder).BorderImage(&Base).Padding(FMargin(15, 7, 8, bFolded ? 7 : 10))[Rows]];
	}
	return Body;
}

TSharedRef<SWidget> URecitalInterpretation::Progress()
{
	auto* I = Mind();
	if (I->Tool)
	{
		const auto Tool_ = I->Tool;
		return SNew(SVerticalBox)
			+SVerticalBox::Slot().AutoHeight()[SNew(SHorizontalBox)
				+SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center)[SNew(SVerticalBox)
					+SVerticalBox::Slot().AutoHeight()[TextLabel(Tool_->Title, 13, Ivory)]
					+SVerticalBox::Slot().AutoHeight()[SNew(STextBlock).Font(Recital::UI(11)).ColorAndOpacity(Mist).Text_Lambda([Tool_]() { return Say(Tool_->Step); })]]
				+SHorizontalBox::Slot().AutoWidth()[Button(TEXT("Cancel"), [Tool_]() { Tool_->Cancel(); })]]
			+SVerticalBox::Slot().AutoHeight().Padding(0, 8, 0, 0)[Bar([Tool_]() { return Tool_->Share; })];
	}
	if (I->Problem.IsEmpty()) return SNew(SBox);
	return SNew(STextBlock).Font(Recital::UI(12)).ColorAndOpacity(Jade).AutoWrapText(true).Text(Say(I->Problem));
}

TSharedRef<SWidget> URecitalInterpretation::Take(const FStudiedRecording& R)
{
	auto* I = Mind();
	auto* NM = Manager();
	const FString Id = R.Id;
	const auto Weight = [I, Id]() { const float* W = I->Current().Recordings.Find(Id); return W ? *W : 0.f; };
	const FString Sure = R.bConfirmed ? TEXT("confirmed") : R.Confidence > .85 ? TEXT("certain") : R.Confidence > .65 ? TEXT("likely") : TEXT("uncertain");
	FString Where = R.Piece;
	if (R.bHere)
	{
		const auto& Bars = NM->GetBars();
		const auto Number = [&](int32 Bar) { return Engraver::BarNumber(Bars, FMath::Clamp(Bar - I->FirstBar, 0, FMath::Max(0, int32(Bars.size()) - 1))); };
		Where += FString::Printf(TEXT(", bars %d to %d"), Number(R.First), Number(R.End - 1));
	}
	FString Tip = FPaths::GetCleanFilename(R.File) + FString::Printf(TEXT("\nMatch %s, %.0f%%"), *Sure, R.Confidence * 100);
	if (!R.Others.IsEmpty()) Tip += TEXT("\nMight also be: ") + FString::Join(R.Others, TEXT("; "));
	auto Buttons = SNew(SHorizontalBox), Doubt = SNew(SHorizontalBox);
	const bool bDoubt = R.bHere && !R.bConfirmed && R.Confidence <= .85;
	if (R.bHere && R.Profile && !R.Profile->Sound.empty())
		Buttons->AddSlot().AutoWidth()[Button(TEXT("Hear it"), [this, Id]() { if (Menu.IsValid()) Menu->HearRecording(Id); }, [this, Id]() { return Menu.IsValid() && Menu->IsHearing(Id); })];
	const auto Assign = [I, File = R.File]() { I->Study({File}, I->Piece); };
	const FString Only = I->bMap ? FString::Printf(TEXT("Match it with %s and nothing else"), *Wide(I->Map.Pieces[I->Piece].Title)) : FString();
	const bool bCan = !I->Tool && I->bMap && FPaths::FileExists(R.File);
	if (bDoubt)
	{
		Doubt->AddSlot().FillWidth(1).VAlign(VAlign_Center)[TextLabel(TEXT("Is this the right place?"), 12, Jade)];
		Doubt->AddSlot().AutoWidth()[Button(TEXT("Yes"), [this, I, Id]() { I->Confirm(Id); Refresh(); })];
		if (bCan)
		{
			auto Move = Button(TEXT("No, it is the piece at the playhead"), Assign);
			Move->SetToolTip(Recital::Tip(Say(Only)));
			Doubt->AddSlot().AutoWidth().Padding(5, 0, 0, 0)[Move];
		}
	}
	else if (bCan && !R.bHere) Buttons->AddSlot().AutoWidth()[Tool(TEXT("\uE71B"), Only, Assign)];
	static const FSlateRoundedBoxBrush Base(Panel, FVector4(2, 14, 2, 14));
	return SNew(SBorder).BorderImage(&Base).Padding(FMargin(15, 9, 12, 9)).ToolTip(Recital::Tip(Say(Tip)))
		[SNew(SVerticalBox)
			+SVerticalBox::Slot().AutoHeight()[SNew(SHorizontalBox)
				+SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center)[SNew(SVerticalBox)
					+SVerticalBox::Slot().AutoHeight()[SNew(STextBlock).Font(Font(16)).Text(Say(R.Name)).ColorAndOpacity_Lambda([Weight]() -> FSlateColor { return Weight() > 0 ? Brass : Ivory; })]
					+SVerticalBox::Slot().AutoHeight()[SNew(STextBlock).Font(Recital::UI(11)).ColorAndOpacity(Mist).OverflowPolicy(ETextOverflowPolicy::Ellipsis).Text(Say(Where + (R.bHere ? TEXT("  \u2013  ") + Sure : FString())))]]
				+SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)[Buttons]]
			+SVerticalBox::Slot().AutoHeight().Padding(0, bDoubt ? 6 : 0, 0, 0)[Doubt]
			+SVerticalBox::Slot().AutoHeight().Padding(0, 6, 0, 0)[!R.Profile ? StaticCastSharedRef<SWidget>(TextLabel(TEXT("Matched, but not studied yet."), 11, Mist)) :
				SNew(SHorizontalBox)
				+SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center)[TextLabel(R.bHere ? TEXT("How much of this recording to use") : TEXT("Borrow this pianist's style"), 12, Mist)]
				+SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)[Track(0, 1, Weight, [I, Id](float V) { I->UseRecording(Id, V < .02f ? 0 : V); }, 190)]
				+SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)[SNew(SBox).WidthOverride(56).HAlign(HAlign_Right)
					[SNew(STextBlock).Font(Recital::UI(12, true)).ColorAndOpacity(Brass).Text_Lambda([I, Id, Weight]()
					{
						float Sum = 0;
						for (const auto& Pair : I->Current().Recordings) Sum += Pair.Value;
						return Say(Weight() > 0 ? FString::Printf(TEXT("%.0f%%"), 100 * Weight() / FMath::Max(1.f, Sum)) : FString(TEXT("off")));
					})]]]];
}

TSharedRef<SWidget> URecitalInterpretation::Recordings()
{
	auto* I = Mind();
	auto Body = SNew(SVerticalBox);
	const auto Add = [&Body](TSharedRef<SWidget> Widget, float Above = 0, float Below = 8) { Body->AddSlot().AutoHeight().Padding(0, Above, 0, Below)[Widget]; };
	Add(Knob(Music::Reference), 2, 0);
	Add(Knob(Music::Learned), 0, 8);
	const auto Listen = [this, I]()
	{
		const FString File = OpenFile(AudioFiles, false);
		if (!File.IsEmpty()) I->Study({File});
	};
	const auto Search = [this, I]()
	{
		if (I->Book.RecordingFolder.IsEmpty()) { I->Problem = TEXT("No folder of recordings is set. Use Add a recording."); Refresh(); return; }
		TArray<FString> Names, New;
		IFileManager::Get().FindFiles(Names, *(I->Book.RecordingFolder / TEXT("*.*")), true, false);
		for (const FString& Name : Names)
		{
			static const TSet<FString> Kinds = {TEXT("m4a"), TEXT("mp3"), TEXT("wav"), TEXT("flac"), TEXT("ogg"), TEXT("aac"), TEXT("opus")};
			const FString Path = I->Book.RecordingFolder / Name;
			if (Kinds.Contains(FPaths::GetExtension(Name).ToLower()) && !I->Recordings.ContainsByPredicate([&](const auto& R) { return FPaths::IsSamePath(R.File, Path); })) New.Add(Path);
		}
		if (New.IsEmpty()) I->Problem = FString::Printf(TEXT("Every recording in %s has been compared already."), *I->Book.RecordingFolder);
		else I->Study(New);
		Refresh();
	};
	if (I->Key.IsEmpty()) Add(TextLabel(TEXT("Open a score to see its recordings."), 13, Mist));
	else if (!I->Tool && I->bMap && FPianoTool::IsAvailable())
		Add(SNew(SHorizontalBox)
			+SHorizontalBox::Slot().AutoWidth()[Button(TEXT("Add a recording"), Listen)]
			+SHorizontalBox::Slot().AutoWidth().Padding(6, 0)[Button(TEXT("Search my folder"), Search)]);
	else if (!I->bMap && !I->Tool) Add(TextLabel(TEXT("New recordings can be matched with scores read from a PDF."), 12, Mist));
	Add(Progress(), 2, 10);
	int32 Here = 0, Away = 0;
	for (const auto& R : I->Recordings) (R.bHere ? Here : Away)++;
	if (Here)
	{
		Add(Caption(TEXT("Of this music")), 0, 5);
		for (const auto& R : I->Recordings) if (R.bHere) Add(Take(R), 0, 6);
	}
	if (Away)
	{
		Add(Caption(TEXT("Of other music")), 8, 5);
		for (const auto& R : I->Recordings) if (!R.bHere) Add(Take(R), 0, 6);
	}
	return Body;
}

TSharedRef<SWidget> URecitalInterpretation::Corrections(int32 Piece)
{
	auto* I = Mind();
	auto* NM = Manager();
	const auto& P = I->Map.Pieces[Piece];
	auto Body = SNew(SVerticalBox);
	TSharedPtr<SEditableTextBox> Field;
	NewTitle = Wide(P.Title);
	const auto Here = [NM, I]()
	{
		const int32 At = NM->GetSourceBar() - I->FirstBar;
		const auto& Bars = NM->GetBars();
		return Engraver::BarNumber(Bars, FMath::Max(0, At));
	};
	const auto Correct = [this, I](const char* Kind, int32 Bar, int32 To = 0, const FString& Title = FString(), double BPM = 0)
	{
		ScoreMap::FEdit E;
		E.Kind = Kind; E.Bar = Bar; E.ToBar = To; E.Title = std::string(TCHAR_TO_UTF8(*Title)); E.BPM = BPM;
		Said = I->Correct(E) ? TEXT("Corrected.") : TEXT("That cannot be done here.");
		Refresh();
	};
	const auto Rename = [this, Correct, Bar = P.Bar]() { Correct("name", Bar, 0, NewTitle); };
	Body->AddSlot().AutoHeight().Padding(0, 8, 0, 6)[SNew(SHorizontalBox)
		+SHorizontalBox::Slot().FillWidth(1)[SAssignNew(Field, SEditableTextBox).Style(&FieldStyle()).Font(Font(14)).Text(Say(NewTitle)).SelectAllTextWhenFocused(true)
			.OnTextChanged_Lambda([this](const FText& Text) { NewTitle = Text.ToString(); })
			.OnTextCommitted_Lambda([Rename](const FText&, ETextCommit::Type How) { if (How == ETextCommit::OnEnter) Rename(); })]
		+SHorizontalBox::Slot().AutoWidth().Padding(6, 0, 0, 0)[Button(TEXT("Rename"), Rename)]];
	Fields.Add(Field);
	const auto Pace = [Correct, Bar = P.Bar, BPM = P.BPM > 0 ? P.BPM : 100.](double By) { Correct("tempo", Bar, 0, FString(), FMath::Clamp(FMath::RoundToDouble(BPM + By), 20., 320.)); };
	Body->AddSlot().AutoHeight().Padding(0, 0, 0, 6)[SNew(SHorizontalBox)
		+SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center)[TextLabel(FString::Printf(TEXT("Tempo  %.0f BPM%s"), P.BPM, P.TempoFrom.empty() ? TEXT("") : *(TEXT("   ") + Wide(P.TempoText))), 13, Ivory)]
		+SHorizontalBox::Slot().AutoWidth()[Button(TEXT("-10"), [Pace]() { Pace(-10); })]
		+SHorizontalBox::Slot().AutoWidth().Padding(4, 0)[Button(TEXT("-2"), [Pace]() { Pace(-2); })]
		+SHorizontalBox::Slot().AutoWidth()[Button(TEXT("+2"), [Pace]() { Pace(2); })]
		+SHorizontalBox::Slot().AutoWidth().Padding(4, 0, 0, 0)[Button(TEXT("+10"), [Pace]() { Pace(10); })]];
	auto Split = Button(TEXT(""), [NM, Correct]() { Correct("split", NM->GetSourceBar()); });
	Split->SetContent(SNew(STextBlock).Font(Recital::UI(12)).ColorAndOpacity(Ivory).Text_Lambda([Here]() { return Say(FString::Printf(TEXT("Split at bar %d"), Here())); }));
	Split->SetToolTip(Recital::Tip(Say(TEXT("A new piece begins at the bar where the music stands"))));
	auto Begin = Button(TEXT(""), [NM, Correct, Bar = P.Bar]() { Correct("move", Bar, NM->GetSourceBar()); });
	Begin->SetContent(SNew(STextBlock).Font(Recital::UI(12)).ColorAndOpacity(Ivory).Text_Lambda([Here]() { return Say(FString::Printf(TEXT("Begin at bar %d"), Here())); }));
	Begin->SetToolTip(Recital::Tip(Say(TEXT("Move the beginning of this piece to the bar where the music stands"))));
	auto Row = SNew(SWrapBox).UseAllottedSize(true).InnerSlotPadding(FVector2D(5, 5));
	Row->AddSlot()[Split];
	if (Piece > 0)
	{
		Row->AddSlot()[Begin];
		Row->AddSlot()[Button(TEXT("Join to the previous"), [Correct, Bar = P.Bar]() { Correct("merge", Bar); })];
	}
	if (!I->Edits.List.empty()) Row->AddSlot()[Button(TEXT("Undo correction"), [this, I]() { I->Undo(); Refresh(); })];
	Body->AddSlot().AutoHeight()[Row];
	return Body;
}

TSharedRef<SWidget> URecitalInterpretation::Pieces()
{
	auto* I = Mind();
	auto* NM = Manager();
	auto Body = SNew(SVerticalBox);
	const auto Add = [&Body](TSharedRef<SWidget> Widget, float Above = 0, float Below = 6) { Body->AddSlot().AutoHeight().Padding(0, Above, 0, Below)[Widget]; };
	if (!I->bMap || !NM->HasPerformance())
	{
		Add(SNew(STextBlock).Font(Recital::UI(13)).ColorAndOpacity(Mist).AutoWrapText(true).Text(Say(!NM->HasPerformance() ? TEXT("Open a score to see its pieces.") :
			I->Tool ? TEXT("The titles, tempo marks and dynamics on the pages are being read. Playing goes on meanwhile.") :
			TEXT("This file is one piece. Pieces and movements are found in scores read from a PDF with Clock."))), 2, 12);
		Add(Progress());
		return Body;
	}
	const auto Loaded = I->Pieces();
	const auto Outside = [I](int32 Bar) { return Bar < I->FirstBar || Bar >= I->FirstBar + I->Bars; };
	Add(SNew(SHorizontalBox)
		+SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center)[TextLabel(Loaded.Num() == 1 ? FString(TEXT("One piece")) : FString::Printf(TEXT("%d pieces"), Loaded.Num()), 13, Mist)]
		+SHorizontalBox::Slot().AutoWidth()[Button(TEXT("Play from the beginning"), [NM]() { NM->PausePlayback(); NM->Seek(0); NM->StartPlayback(); })], 2, 8);
	Add(Progress(), 0, 4);
	for (int32 i : Loaded)
	{
		const auto& P = I->Map.Pieces[i];
		const bool bNow = i == I->Piece;
		const int32 First = FMath::Max(P.Bar, I->FirstBar), End = FMath::Min(P.End, I->FirstBar + I->Bars);
		FString Note = FString::Printf(TEXT("Page %d   %.0f BPM"), P.Page, P.BPM);
		if (!P.TempoText.empty() && Wide(P.TempoText) != Wide(P.Title)) Note += TEXT("   ") + Wide(P.TempoText);
		if (I->HasOwn(EScope::Piece, i)) Note += TEXT("   \u2013  ") + I->NameOf(I->Effective(EScope::Piece, i, 0).Preset);
		if (P.bManual) Note += TEXT("   \u2013  corrected");
		else if (P.Confidence < .7) Note += TEXT("   \u2013  please check");
		static const FSlateRoundedBoxBrush Base(Panel, FVector4(2, 14, 2, 14)), Lit(Color(TEXT("493C31")), FVector4(2, 14, 2, 14));
		auto Inside = SNew(SVerticalBox);
		Inside->AddSlot().AutoHeight()[SNew(SHorizontalBox)
			+SHorizontalBox::Slot().FillWidth(1)[SNew(SButton).ButtonStyle(FCoreStyle::Get(), "NoBorder").IsFocusable(false).ContentPadding(0).HAlign(HAlign_Fill)
				.ToolTip(Recital::Tip(Say(FString::Printf(TEXT("%d%% sure that a piece begins here"), FMath::RoundToInt32(P.Confidence * 100)))))
				.OnClicked_Lambda([NM, First]() { NM->SeekSourceBar(First); return FReply::Handled(); })
				[SNew(SVerticalBox)
					+SVerticalBox::Slot().AutoHeight()[SNew(STextBlock).Font(Font(16)).ColorAndOpacity(bNow ? Brass : Ivory).Text(Say(Wide(P.Title))).OverflowPolicy(ETextOverflowPolicy::Ellipsis)]
					+SVerticalBox::Slot().AutoHeight()[TextLabel(Note, 11, Mist)]]]
			+SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)[Tool(TEXT("\uE768"), TEXT("Play this piece and stop"), [NM, First, End]() { NM->PlaySourceBars(First, End, false); }, []() { return Ivory; })]
			+SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)[Tool(TEXT("\uE8EE"), TEXT("Repeat this piece"), [NM, First, End]() { NM->PlaySourceBars(First, End, true); }, []() { return Ivory; })]];
		if (bNow)
		{
			if (P.Sections.size() > 1)
			{
				auto Chips = SNew(SWrapBox).UseAllottedSize(true).InnerSlotPadding(FVector2D(5, 5));
				for (int32 s = 0; s < int32(P.Sections.size()); ++s)
				{
					const auto& S = P.Sections[s];
					if (Outside(S.Bar) && Outside(S.End - 1)) continue;
					const FString Name = Wide(S.Title) + (I->HasOwn(EScope::Section, i, s) ? TEXT(" *") : TEXT(""));
					Chips->AddSlot()[Button(Name, [NM, At = FMath::Max(S.Bar, I->FirstBar)]() { NM->SeekSourceBar(At); }, [I, i, s]() { return I->Piece == i && I->Section == s; })];
				}
				Inside->AddSlot().AutoHeight().Padding(0, 8, 0, 0)[Chips];
			}
			Inside->AddSlot().AutoHeight().Padding(0, 6, 0, 0).HAlign(HAlign_Left)[SNew(SButton).ButtonStyle(FCoreStyle::Get(), "NoBorder").IsFocusable(false).ContentPadding(FMargin(0, 3))
				.OnClicked_Lambda([this]() { bCorrect = !bCorrect; Refresh(); return FReply::Handled(); })
				[TextLabel(bCorrect ? TEXT("Close corrections") : TEXT("Correct this piece\u2026"), 12, Jade)]];
			if (bCorrect) Inside->AddSlot().AutoHeight()[Corrections(i)];
		}
		Add(SNew(SBorder).BorderImage(bNow ? &Lit : &Base).Padding(FMargin(15, 8, 8, 8))[Inside], 0, 5);
	}
	return Body;
}

TSharedRef<SWidget> URecitalInterpretation::Scopes()
{
	auto* I = Mind();
	const bool bScore = !I->Key.IsEmpty(), bSections = I->bMap && I->Map.Pieces[I->Piece].Sections.size() > 1;
	if (!bScore) I->Scope = EScope::Everywhere;
	else if (!bSections && I->Scope == EScope::Section) I->Scope = EScope::Piece;
	const FString Piece = I->bMap ? Wide(I->Map.Pieces[I->Piece].Title) : FString(TEXT("This score"));
	const FString Section = bSections ? Wide(I->Map.Pieces[I->Piece].Sections[I->Section].Title) : FString();
	auto Row = SNew(SHorizontalBox);
	const auto Choice = [&](const FString& Name, EScope Scope, const FString& Tip)
	{
		auto Chip = Button(Name.Len() > 21 ? Name.Left(20) + TEXT("\u2026") : Name, [this, Scope]() { SetScope(Scope); }, [I, Scope]() { return I->Scope == Scope; });
		Chip->SetToolTip(Recital::Tip(Say(Tip)));
		Row->AddSlot().AutoWidth().Padding(0, 0, 5, 0)[Chip];
	};
	Choice(TEXT("All music"), EScope::Everywhere, TEXT("Changes apply to all music without settings of its own"));
	if (bScore) Choice(TEXT("This piece"), EScope::Piece, Piece + TEXT("\nChanges apply to this piece only"));
	if (bSections) Choice(TEXT("This sheet"), EScope::Section, Section + TEXT("\nChanges apply to this sheet only"));
	Row->AddSlot().FillWidth(1)[SNew(SBox)];
	Row->AddSlot().AutoWidth().VAlign(VAlign_Center)[SNew(SBox).Visibility_Lambda([I]() { return I->Scope != EScope::Everywhere && I->HasOwn(I->Scope, I->Piece, I->Section) ? EVisibility::Visible : EVisibility::Collapsed; })
		[Tool(TEXT("\uE7A7"), TEXT("Give up these settings and play like the rest"), [this, I]() { I->DropOwn(); Refresh(); }, []() { return Brass; })]];
	return Row;
}

TSharedRef<SWidget> URecitalInterpretation::Foot()
{
	auto* I = Mind();
	auto* NM = Manager();
	auto Row = SNew(SHorizontalBox);
	Row->AddSlot().FillWidth(1).VAlign(VAlign_Center)[SNew(STextBlock).Font(Recital::UI(11)).ColorAndOpacity(Mist).OverflowPolicy(ETextOverflowPolicy::Ellipsis).Text_Lambda([this, NM, I]()
	{
		if (!Said.IsEmpty()) return Say(Said);
		if (!NM->HasPerformance()) return Say(TEXT("No score is open."));
		if (NM->IsMatched()) return Say(TEXT("The timing of the matched video is kept."));
		if (NM->IsInterpreting()) return Say(TEXT("Rehearsing\u2026"));
		if (!NM->HasInterpreter()) return Say(TEXT("Only expression and freedom apply to other instruments."));
		return Say(I->Book.bLockSeed ? FString::Printf(TEXT("Take %d, the same each time"), I->Book.Seed) : FString::Printf(TEXT("Take %d"), I->Book.Seed));
	})];
	if (!NM->UsesML() && NM->HasPerformance()) Row->AddSlot().AutoWidth().Padding(0, 0, 6, 0)[Button(TEXT("As written is playing. Switch to Expressive"), [this, NM]() { NM->SetMLPlayback(true); Refresh(); }, {}, true)];
	else
	{
		Row->AddSlot().AutoWidth().Padding(0, 0, 4, 0)[Button(TEXT("Another take"), [NM, I]()
		{
			I->Book.Seed = I->Book.Seed % 1000000 + 1;
			I->Touch();
		})];
		auto Lock = Button(TEXT(""), [I]() { I->Book.bLockSeed = !I->Book.bLockSeed; I->SaveAt = FPlatformTime::Seconds() + .8; }, [I]() { return I->Book.bLockSeed; });
		Lock->SetContent(SNew(STextBlock).Font(Icon(13)).Text_Lambda([I]() { return Say(I->Book.bLockSeed ? TEXT("\uE72E") : TEXT("\uE785")); }).ColorAndOpacity_Lambda([I]() -> FSlateColor { return I->Book.bLockSeed ? Brass : Mist; }));
		Lock->SetToolTip(Recital::Tip(Say(TEXT("Locked: every performance is the same. Unlocked: small differences, as between two evenings"))));
		Row->AddSlot().AutoWidth()[Lock];
	}
	return Row;
}

void URecitalInterpretation::Refresh()
{
	auto* NM = Manager();
	if (!Frame || !NM) return;
	auto& I = NM->Interpreter;
	if (Scroll && Shown >= 0) Offsets[Shown] = Scroll->GetScrollOffset();
	Fields.Reset();
	SeenPiece = I.Piece; SeenSection = I.Section; SeenKey = I.Key; bSeenTool = I.Tool.IsValid(); bSeenML = NM->UsesML(); SeenStep = I.Tool ? FString() : I.Problem;
	if (I.bMap) I.Piece = FMath::Clamp(I.Piece, 0, int32(I.Map.Pieces.size()) - 1);

	static const FSlateRoundedBoxBrush Base(Ink, FVector4(20, 0, 0, 20), Line, 1.f);
	auto Head = SNew(SHorizontalBox)
		+SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center)[Label(TEXT("Interpretation"), 27, Ivory)];
	for (int32 Side : {0, 1})
	{
		auto Key = Button(Side ? TEXT("B") : TEXT("A"), [this, &I, Side]() { if (int32(I.Book.bOnB) != Side) { I.SwapSides(); Refresh(); } }, [&I, Side]() { return int32(I.Book.bOnB) == Side; });
		Key->SetToolTip(Recital::Tip(Say(Vision::Hint(TEXT("Compare two settings at the same place in the music"), Vision::EAction::SwapSides) + TEXT("\nThe other side starts as a copy"))));
		Head->AddSlot().AutoWidth().VAlign(VAlign_Center).Padding(0, 0, Side ? 14 : 3, 0)[Key];
	}
	Head->AddSlot().AutoWidth().VAlign(VAlign_Center)[Button(TEXT("  Done  "), [this]() { if (Menu.IsValid()) Menu->ShowInterpretation(false); }, {}, true)];

	auto Tabs = SNew(SHorizontalBox);
	const TCHAR* Names[] = {TEXT("Style"), TEXT("Controls"), TEXT("Recordings"), TEXT("Pieces")};
	for (int32 t = 0; t < 4; ++t)
		if (t != Takes || VisionPaths::bExperiments) Tabs->AddSlot().FillWidth(1)[SNew(SButton).ButtonStyle(FCoreStyle::Get(), "NoBorder").IsFocusable(false).HAlign(HAlign_Center).ContentPadding(FMargin(0, 4))
			.OnClicked_Lambda([this, t]() { Tab = t; Said.Reset(); Doomed.Reset(); Renaming.Reset(); Refresh(); return FReply::Handled(); })
			[SNew(SVerticalBox)
				+SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Center)[TextLabel(Names[t], 14, Tab == t ? Brass : Mist, Tab == t)]
				+SVerticalBox::Slot().AutoHeight().Padding(0, 5, 0, 0)[SNew(SBox).HeightOverride(2).WidthOverride(118)[SNew(SBorder).BorderImage(FCoreStyle::Get().GetBrush("WhiteBrush")).BorderBackgroundColor(Tab == t ? Brass : FLinearColor::Transparent)]]]];

	const auto Page = Tab == Style ? Styles() : Tab == Shape ? Controls() : Tab == Takes ? Recordings() : Pieces();
	Scroll = Recital::PanelScroll();
	Scroll->AddSlot().Padding(0, 0, 12, 0)[Shown == Tab ? Page : StaticCastSharedRef<SWidget>(SNew(SArrive)[Page])];
	Frame->SetContent(SNew(SBorder).BorderImage(&Base).Padding(FMargin(26, 18, 14, 14))
		[SNew(SVerticalBox)
			+SVerticalBox::Slot().AutoHeight().Padding(0, 0, 12, 12)[Head]
			+SVerticalBox::Slot().AutoHeight().Padding(0, 0, 12, 10)[Scopes()]
			+SVerticalBox::Slot().AutoHeight().Padding(0, 0, 12, 0)[Tabs]
			+SVerticalBox::Slot().AutoHeight().Padding(0, 0, 12, 10)[Rule()]
			+SVerticalBox::Slot().FillHeight(1)[Scroll.ToSharedRef()]
			+SVerticalBox::Slot().AutoHeight().Padding(0, 10, 12, 0)[Foot()]]);
	Shown = Tab;
	Scroll->SetScrollOffset(Offsets[Tab]);
}
