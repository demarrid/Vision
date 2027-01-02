#include "UI/RecitalSound.h"
#include "UI/RecitalTooltips.h"

#include "Engine/GameInstance.h"
#include "Performance/PianoSounds.h"
#include "Subsystems/NoteManagerSubsystem.h"
#include "UI/MainMenuWidget.h"
#include "UI/RecitalInterpretation.h"
#include "UI/RecitalPanel.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/Layout/SUniformGridPanel.h"

THIRD_PARTY_INCLUDES_START
#include "../../../Instrument/Sound.h"
THIRD_PARTY_INCLUDES_END

using namespace RecitalPanel;

namespace
{
FString Words(int32 P, float V)
{
	const auto Percent = [](float X) { return FString::Printf(TEXT("%d%%"), FMath::RoundToInt(X * 100)); };
	const auto Name = [](float X, std::initializer_list<const TCHAR*> List) { return FString(List.begin()[FMath::Clamp(FMath::RoundToInt(X * (List.size() - 1)), 0, int32(List.size()) - 1)]); };
	const FString Unit = UTF8_TO_TCHAR(felt::soundParams()[P].unit);
	switch (P)
	{
	case felt::Age: return Name(V, {TEXT("New"), TEXT("Played in"), TEXT("Worn"), TEXT("Very old")});
	case felt::Lid: return Name(V, {TEXT("Closed"), TEXT("Short stick"), TEXT("Full stick"), TEXT("Removed")});
	case felt::RoomMain: return Name(V, {TEXT("Practice"), TEXT("Salon"), TEXT("Hall"), TEXT("Large hall"), TEXT("Church")});
	case felt::PianoVoicing: return V < .5f ? TEXT("As before") : TEXT("Evened");
	case felt::Era: return Name(V, {TEXT("Modern"), TEXT("Tape"), TEXT("Broadcast"), TEXT("78")});
	}
	if (Unit == TEXT("%")) return Percent(V);
	if (Unit == TEXT("m")) return V < 1 ? FString::Printf(TEXT("%.2f m"), V) : FString::Printf(TEXT("%.1f m"), V);
	if (Unit == TEXT("Hz")) return FString::Printf(TEXT("%.1f Hz"), V);
	if (Unit == TEXT("deg")) return FString::Printf(TEXT("%.0f\u00b0"), V);
	if (Unit == TEXT("dB")) return FString::Printf(TEXT("%+.1f dB"), V);
	const int32 Whole = FMath::RoundToInt(V * 100);
	return Whole > 0 ? FString::Printf(TEXT("+%d"), Whole) : FString::FromInt(Whole);
}
}

UNoteManagerSubsystem* URecitalSound::Manager() const
{
	auto* Game = Menu.IsValid() ? Menu->GetGameInstance() : nullptr;
	return Game ? Game->GetSubsystem<UNoteManagerSubsystem>() : nullptr;
}

FPianoSounds* URecitalSound::Book() const
{
	auto* NM = Manager();
	return NM ? &NM->Sounds : nullptr;
}

TSharedRef<SWidget> URecitalSound::RebuildWidget() { return SAssignNew(Frame, SBox); }

void URecitalSound::ReleaseSlateResources(bool bReleaseChildren)
{
	Super::ReleaseSlateResources(bReleaseChildren);
	Frame.Reset();
	Scroll.Reset();
	Fields.Reset();
}

bool URecitalSound::IsTyping() const
{
	for (const auto& Field : Fields) if (const auto Box = Field.Pin(); Box && Box->HasKeyboardFocus()) return true;
	return false;
}

void URecitalSound::Arrive()
{
	if (auto* S = Book()) S->bPieceOnly = S->HasOwn();
	Place = 0;
	bShown = false;
	Said.Reset(); Doomed.Reset(); Renaming.Reset();
}

void URecitalSound::Update()
{
	auto* S = Book();
	if (!S || !Frame || IsTyping()) return;
	if (SeenPiece != S->PieceKey() || SeenRoom != S->RoomSound() || bSeenRecording != !Menu->Original().IsEmpty())
	{
		if (SeenPiece != S->PieceKey()) S->bPieceOnly = S->HasOwn();
		Refresh();
	}
}

void URecitalSound::Pick(const FString& Id)
{
	auto* S = Book();
	if (!S) return;
	Doomed.Reset();
	if (Place == 1)
	{
		S->Blend(Id, S->Current().Mix > 0 ? S->Current().Mix : .5f);
		Place = 0;
	}
	else S->Choose(Id);
	Refresh();
}

/** Three sides of a comparison at the same place in the music. */
TSharedRef<SWidget> URecitalSound::Sides()
{
	auto* S = Book();
	auto Row = SNew(SHorizontalBox);
	const auto Add = [&](const TCHAR* Name, int32 Side, const TCHAR* Tip)
	{
		auto Chip = Button(Name, [this, Side]() { if (Menu.IsValid()) Menu->CompareSound(Side); }, [this, Side]() { return Menu.IsValid() && Menu->SoundSide() == Side; });
		Chip->SetToolTip(Recital::Tip(Say(Tip)));
		Row->AddSlot().AutoWidth().Padding(0, 0, 5, 0)[Chip];
	};
	Add(TEXT("This sound"), 0, *Vision::Hint(TEXT("What you chose here. Next"), Vision::EAction::CompareSound));
	Add(TEXT("Neutral"), 1, *Vision::Hint(TEXT("The untouched piano, as loud as your sound. Next"), Vision::EAction::CompareSound));
	if (!Menu->Original().IsEmpty()) Add(TEXT("The recording"), 2, *Vision::Hint(TEXT("The original recording at the same place in the music. Next"), Vision::EAction::CompareSound));
	Row->AddSlot().FillWidth(1).VAlign(VAlign_Center).HAlign(HAlign_Right)[SNew(STextBlock).Font(Recital::UI(11)).ColorAndOpacity(Mist)
		.Text_Lambda([S]() { return Say(S->IsWeighing() ? TEXT("Matching the loudness\u2026") : TEXT("Equal loudness")); })];
	return Row;
}

TSharedRef<SWidget> URecitalSound::Places()
{
	auto* S = Book();
	auto Row = SNew(SHorizontalBox);
	Row->AddSlot().AutoWidth().Padding(0, 0, 5, 0)[Button(TEXT("All music"), [this, S]() { S->bPieceOnly = false; Refresh(); }, [S]() { return !S->bPieceOnly; })];
	if (S->HasPiece()) Row->AddSlot().AutoWidth().Padding(0, 0, 5, 0)[Button(TEXT("This piece"), [this, S]() { S->bPieceOnly = true; Refresh(); }, [S]() { return S->bPieceOnly; })];
	Row->AddSlot().FillWidth(1).VAlign(VAlign_Center)[SNew(STextBlock).Font(Recital::UI(11)).ColorAndOpacity(Jade).AutoWrapText(true).Text_Lambda([S]()
	{
		if (!S->bPieceOnly && S->HasOwn()) return Say(TEXT("This piece has its own sound and keeps it."));
		if (!S->bPieceOnly && S->Book.bFollowRoom && !S->RoomSound().IsEmpty()) return Say(TEXT("The room on the screen decides now: ") + S->RoomSound());
		return FText();
	})];
	Row->AddSlot().AutoWidth().VAlign(VAlign_Center)[SNew(SBox).Visibility_Lambda([S]() { return S->bPieceOnly && S->HasOwn() ? EVisibility::Visible : EVisibility::Collapsed; })
		[Tool(TEXT("\uE7A7"), TEXT("Forget the sound of this piece"), [this, S]() { S->DropOwn(); S->bPieceOnly = false; Refresh(); }, []() { return Brass; })]];
	return Row;
}

TSharedRef<SWidget> URecitalSound::Blend()
{
	auto* S = Book();
	const auto Holder = [this, S](int32 Which)
	{
		return SNew(SBox).HeightOverride(42)
			[SNew(SButton).ButtonStyle(&CardStyle()).IsFocusable(false).HAlign(HAlign_Center).VAlign(VAlign_Center).ToolTip(Recital::Tip(Say(Which ? TEXT("Press, then choose the sound to mix in") : TEXT("The sound you start from"))))
				.ButtonColorAndOpacity_Lambda([this, Which]() { return Place == Which ? Color(TEXT("673948")) : Color(TEXT("473447")); })
				.OnClicked_Lambda([this, Which]() { Place = Which; return FReply::Handled(); })
				[SNew(STextBlock).Font(Font(14)).OverflowPolicy(ETextOverflowPolicy::Ellipsis).ColorAndOpacity_Lambda([this, Which]() -> FSlateColor { return Place == Which ? Brass : Ivory; })
					.Text_Lambda([S, Which]()
					{
						const auto& C = S->Current();
						const auto* Found = S->Find(Which ? C.Second : C.Id);
						return Say(Found ? Found->Name : Which ? FString(TEXT("Blend with\u2026")) : S->NameOf(C));
					})]];
	};
	const auto Blended = [S]() { return !S->Current().Second.IsEmpty(); };
	return SNew(SHorizontalBox)
		+SHorizontalBox::Slot().FillWidth(1)[Holder(0)]
		+SHorizontalBox::Slot().AutoWidth().Padding(8, 0).VAlign(VAlign_Center)
		[SNew(SBox).Visibility_Lambda([Blended]() { return Blended() ? EVisibility::Visible : EVisibility::Collapsed; })
			[Track(0, 1, [S]() { return S->Current().Mix; }, [S](float V) { S->Blend(FString(S->Current().Second), V); }, 116)]]
		+SHorizontalBox::Slot().FillWidth(1)[Holder(1)]
		+SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)[SNew(SBox).WidthOverride(28)[SNew(SBox).Visibility_Lambda([Blended]() { return Blended() ? EVisibility::Visible : EVisibility::Collapsed; })
			[Tool(TEXT("\uE711"), TEXT("Stop blending"), [this, S]() { S->Blend(FString(), 0); Place = 0; Refresh(); })]]];
}

TSharedRef<SWidget> URecitalSound::Knob(int32 k)
{
	auto* S = Book();
	const auto& P = felt::soundParams()[k];
	// Distances are heard as ratios.
	const bool bLog = k == felt::Distance || k == felt::Spacing;
	const float Low = bLog ? FMath::Loge(P.low) : P.low, High = bLog ? FMath::Loge(P.high) : P.high;
	const auto Changed = [S, k, Step = (P.high - P.low) * .004f]() { return !FMath::IsNearlyEqual(S->Get(k), S->Origin(k), Step); };
	return SNew(SBox).HeightOverride(P.main ? 42 : 34).ToolTip(Recital::Tip(Say(UTF8_TO_TCHAR(P.hint))))
		[SNew(SHorizontalBox)
			+SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center)
			[SNew(STextBlock).Font(P.main ? Font(17) : Recital::UI(13)).Text(Say(UTF8_TO_TCHAR(P.label))).ColorAndOpacity_Lambda([Changed]() -> FSlateColor { return Changed() ? Brass : Ivory; })]
			+SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)[Track(Low, High, [S, k, bLog]() { const float V = S->Get(k); return bLog ? FMath::Loge(V) : V; },
				[S, k, bLog, Rest = P.neutral, Near = (P.high - P.low) * .012f](float V)
				{
					if (bLog) V = FMath::Exp(V);
					else if (FMath::Abs(V - Rest) < Near) V = Rest;      // the middle is easy to find again
					S->Set(k, V);
				}, P.main ? 270 : 226)]
			+SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)[SNew(SBox).WidthOverride(86).HAlign(HAlign_Right)
				[SNew(STextBlock).Font(Recital::UI(12, true)).ColorAndOpacity(Brass).Text_Lambda([S, k]() { return Say(Words(k, S->Get(k))); })]]
			+SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)[SNew(SBox).WidthOverride(30).HAlign(HAlign_Right)
				[SNew(SBox).Visibility_Lambda([Changed]() { return Changed() ? EVisibility::Visible : EVisibility::Hidden; })
					[Tool(TEXT("\uE7A7"), TEXT("Undo changes to this control"), [S, k]() { S->Undo(k); }, {}, 11)]]]];
}

TSharedRef<SWidget> URecitalSound::Details()
{
	auto* S = Book();
	auto Body = SNew(SVerticalBox);
	Body->AddSlot().AutoHeight().Padding(0, 4, 0, 10)[SNew(SHorizontalBox)
		+SHorizontalBox::Slot().AutoWidth()[Button(S->Book.bDetails ? TEXT("Fewer controls") : TEXT("All controls"), [this, S]() { S->Book.bDetails = !S->Book.bDetails; S->Touch(); Refresh(); }, [S]() { return S->Book.bDetails; })]
		+SHorizontalBox::Slot().FillWidth(1)[SNew(SBox)]
		+SHorizontalBox::Slot().AutoWidth()[SNew(SBox).Visibility_Lambda([S]() { return S->Current().Own.IsEmpty() ? EVisibility::Hidden : EVisibility::Visible; })
			[Button(TEXT("Undo changes"), [this, S]() { S->Undo(); Refresh(); })]]];
	if (!S->Book.bDetails) return Body;
	static const FSlateRoundedBoxBrush Base(Panel, FVector4(2, 14, 2, 14));
	FString Open;
	TSharedPtr<SVerticalBox> Rows;
	for (int32 k = 0; k < felt::SoundCount; ++k)
	{
		const auto& P = felt::soundParams()[k];
		const FString Group = UTF8_TO_TCHAR(P.group);
		if (P.main || Group.IsEmpty()) continue;
		if (Group != Open)
		{
			Open = Group;
			Body->AddSlot().AutoHeight().Padding(0, 0, 0, 8)[SNew(SBorder).BorderImage(&Base).Padding(FMargin(15, 9, 8, 10))[SAssignNew(Rows, SVerticalBox)]];
			Rows->AddSlot().AutoHeight().Padding(0, 0, 0, 4)[Label(Group, 17, Ivory)];
		}
		Rows->AddSlot().AutoHeight()[Knob(k)];
	}
	return Body;
}

TSharedRef<SWidget> URecitalSound::Card(const FPianoSound& Sound)
{
	auto* S = Book();
	const FString Id = Sound.Id, Name = Sound.Name;
	const auto Chosen = [S, Id]() { return S->Current().Id == Id || (!Id.IsEmpty() && S->Current().Second == Id); };
	auto Tools = SNew(SHorizontalBox);
	if (Sound.bMine)
	{
		Tools->AddSlot().AutoWidth()[Tool(TEXT("\uE8AC"), TEXT("Rename"), [this, Id, Name]() { Renaming = Id; NewName = Name; Refresh(); }, {}, 11)];
		Tools->AddSlot().AutoWidth()[Tool(TEXT("\uE74D"), Doomed == Id ? TEXT("Delete? Press again") : TEXT("Delete"), [this, S, Id]()
		{
			if (Doomed == Id) { S->Remove(Id); Doomed.Reset(); }
			else Doomed = Id;
			Refresh();
		}, [this, Id]() { return Doomed == Id ? Brass : Mist; }, 11)];
	}
	const FString Tip = Sound.Note + (Sound.Guessed.IsEmpty() ? FString() : TEXT("\nA guess, not measured: ") + Sound.Guessed);
	return SNew(SBox).HeightOverride(58)
		[SNew(SButton).ButtonStyle(&CardStyle()).IsFocusable(false).ContentPadding(FMargin(13, 5, 4, 5)).HAlign(HAlign_Fill).VAlign(VAlign_Center).ToolTip(Recital::Tip(Say(Tip)))
			.ButtonColorAndOpacity_Lambda([Chosen]() { return Chosen() ? Color(TEXT("673948")) : Panel; })
			.OnClicked_Lambda([this, Id]() { Pick(Id); return FReply::Handled(); })
			[SNew(SHorizontalBox)
				+SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center)
				[SNew(SVerticalBox)
					+SVerticalBox::Slot().AutoHeight()[SNew(STextBlock).Font(Font(15)).Text(Say(Name)).OverflowPolicy(ETextOverflowPolicy::Ellipsis).ColorAndOpacity_Lambda([Chosen]() -> FSlateColor { return Chosen() ? Brass : Ivory; })]
					+SVerticalBox::Slot().AutoHeight().Padding(0, 1, 0, 0)[SNew(STextBlock).Font(Recital::UI(9)).Text(Say(Sound.Note)).ColorAndOpacity(Mist).OverflowPolicy(ETextOverflowPolicy::Ellipsis)]]
				+SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)[Tools]]];
}

TSharedRef<SWidget> URecitalSound::Cards()
{
	auto* S = Book();
	auto Body = SNew(SVerticalBox);
	const auto Grid = [&](const TCHAR* Title, TFunction<bool(const FPianoSound&)> Wanted, const FPianoSound* First = nullptr)
	{
		auto Cells = SNew(SUniformGridPanel).SlotPadding(FMargin(3));
		int32 Count = 0;
		const auto Put = [&](TSharedRef<SWidget> Widget) { Cells->AddSlot(Count % 2, Count / 2)[Widget]; ++Count; };
		if (First) Put(Card(*First));
		for (const auto& Sound : S->List()) if (Wanted(Sound))
		{
			if (Renaming != Sound.Id) { Put(Card(Sound)); continue; }
			TSharedPtr<SEditableTextBox> Field;
			Put(SNew(SBox).HeightOverride(58).VAlign(VAlign_Center)
				[SAssignNew(Field, SEditableTextBox).Style(&FieldStyle()).Font(Font(15)).Text(Say(Sound.Name)).SelectAllTextWhenFocused(true)
					.OnTextChanged_Lambda([this](const FText& Text) { NewName = Text.ToString(); })
					.OnTextCommitted_Lambda([this, S, Id = Sound.Id](const FText&, ETextCommit::Type How)
					{
						if (How == ETextCommit::OnEnter && !S->Rename(Id, NewName)) Said = TEXT("That name is empty or taken.");
						Renaming.Reset();
						Refresh();
					})]);
			Fields.Add(Field);
		}
		if (!Count) return;
		Body->AddSlot().AutoHeight().Padding(0, 0, 0, 4)[Caption(Title)];
		Body->AddSlot().AutoHeight().Padding(0, 0, 0, 12)[Cells];
	};
	static const FPianoSound Open{FString(), TEXT("As the style likes"), TEXT("Nothing chosen: the playing style may colour the tone")};
	Grid(TEXT("To begin with"), [](const auto& Sound) { return Sound.Id == TEXT("neutral"); }, Place == 1 ? nullptr : &Open);
	Grid(TEXT("Your own"), [](const auto& Sound) { return Sound.bMine; });
	Grid(TEXT("Fitted to recordings"), [](const auto& Sound) { return !Sound.Recording.IsEmpty(); });
	Grid(TEXT("Places"), [](const auto& Sound) { return Sound.bPlace; });
	return Body;
}

TSharedRef<SWidget> URecitalSound::Keep()
{
	auto* S = Book();
	auto Body = SNew(SVerticalBox);
	TSharedPtr<SEditableTextBox> Field;
	const auto Save = [this, S]()
	{
		Said = S->SaveAs(NewName) ? TEXT("Saved.") : TEXT("Give it a name first.");
		if (Said == TEXT("Saved.")) NewName.Reset();
		Refresh();
	};
	Body->AddSlot().AutoHeight().Padding(0, 2, 0, 6)[Caption(TEXT("Keep the present sound"))];
	Body->AddSlot().AutoHeight().Padding(0, 0, 0, 14)[SNew(SHorizontalBox)
		+SHorizontalBox::Slot().FillWidth(1)[SAssignNew(Field, SEditableTextBox).Style(&FieldStyle()).Font(Font(14)).HintText(Say(TEXT("Name, such as Grandmother's piano")))
			.OnTextChanged_Lambda([this](const FText& Text) { NewName = Text.ToString(); })
			.OnTextCommitted_Lambda([Save](const FText&, ETextCommit::Type How) { if (How == ETextCommit::OnEnter) Save(); })]
		+SHorizontalBox::Slot().AutoWidth().Padding(6, 0, 0, 0)[Button(TEXT("Save as"), Save)]];
	Fields.Add(Field);
	auto Follow = Button(TEXT("Follow the room on the screen"), [this, S]() { S->Book.bFollowRoom = !S->Book.bFollowRoom; S->Touch(); Refresh(); }, [S]() { return S->Book.bFollowRoom; });
	Follow->SetToolTip(Recital::Tip(Say(TEXT("In cinematic mode the stage, home, upright and library each bring a fitting sound. A piece with its own sound keeps it"))));
	Body->AddSlot().AutoHeight().HAlign(HAlign_Left).Padding(0, 0, 0, 10)[Follow];
	return Body;
}

void URecitalSound::Refresh()
{
	auto* S = Book();
	if (!Frame || !S) return;
	const float Offset = Scroll && bShown ? Scroll->GetScrollOffset() : 0;
	Fields.Reset();
	SeenPiece = S->PieceKey(); SeenRoom = S->RoomSound(); bSeenRecording = !Menu->Original().IsEmpty();
	static const FSlateRoundedBoxBrush Base(Ink, FVector4(20, 0, 0, 20), Line, 1.f);
	auto Page = SNew(SVerticalBox);
	const auto Add = [&Page](TSharedRef<SWidget> Widget, float Below) { Page->AddSlot().AutoHeight().Padding(0, 0, 0, Below)[Widget]; };
	Add(Blend(), 12);
	for (int32 k = 0; k < felt::SoundCount; ++k) if (felt::soundParams()[k].main) Add(Knob(k), 0);
	Add(Details(), 6);
	Add(Cards(), 0);
	Add(Keep(), 0);
	Scroll = Recital::PanelScroll();
	Scroll->AddSlot().Padding(0, 0, 12, 0)[bShown ? StaticCastSharedRef<SWidget>(Page) : StaticCastSharedRef<SWidget>(SNew(SArrive)[Page])];
	Frame->SetContent(SNew(SBorder).BorderImage(&Base).Padding(FMargin(26, 18, 14, 14))
		[SNew(SVerticalBox)
			+SVerticalBox::Slot().AutoHeight().Padding(0, 0, 12, 12)[SNew(SHorizontalBox)
				+SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center)[Label(TEXT("Sound"), 27, Ivory)]
				+SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)[Button(TEXT("  Done  "), [this]() { if (Menu.IsValid()) Menu->ShowSound(false); }, {}, true)]]
			+SVerticalBox::Slot().AutoHeight().Padding(0, 0, 12, 10)[Sides()]
			+SVerticalBox::Slot().AutoHeight().Padding(0, 0, 12, 10)[Places()]
			+SVerticalBox::Slot().AutoHeight().Padding(0, 0, 12, 12)[Rule()]
			+SVerticalBox::Slot().FillHeight(1)[Scroll.ToSharedRef()]
			+SVerticalBox::Slot().AutoHeight().Padding(0, 8, 12, 0)[SNew(STextBlock).Font(Recital::UI(11)).ColorAndOpacity(Mist).AutoWrapText(true)
				.Text_Lambda([this]() { return Say(Said.IsEmpty() ? TEXT("Changes the piano, the room and the recording. Never the playing.") : Said); })]]);
	bShown = true;
	Scroll->SetScrollOffset(Offset);
}
