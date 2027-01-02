#include "UI/RecitalSections.h"
#include "UI/RecitalTooltips.h"

#include "Engine/GameInstance.h"
#include "Engine/Texture2D.h"
#include "Framework/Application/SlateApplication.h"
#include "ImageUtils.h"
#include "Misc/Paths.h"
#include "Rendering/DrawElements.h"
#include "Subsystems/NoteManagerSubsystem.h"
#include "UI/MainMenuWidget.h"
#include "UI/RecitalWidgets.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/Input/SComboButton.h"
#include "Widgets/Layout/SScaleBox.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/Layout/SUniformGridPanel.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SLeafWidget.h"
#include "Widgets/Views/SListView.h"

namespace Recital
{
/** The first or last page of a section. Drag to move the line where the music is cut. */
class SCutPage : public SLeafWidget
{
public:
	SLATE_BEGIN_ARGS(SCutPage) {}
		SLATE_ARGUMENT(bool, Start)
		SLATE_ARGUMENT(TFunction<const FSlateBrush*()>, Picture)
		SLATE_ARGUMENT(TFunction<float()>, Cut)
		SLATE_ARGUMENT(TFunction<void(float)>, Moved)
	SLATE_END_ARGS()

	void Construct(const FArguments& Args)
	{
		bStart = Args._Start;
		Picture = Args._Picture;
		Cut = Args._Cut;
		Moved = Args._Moved;
		SetCursor(EMouseCursor::ResizeUpDown);
	}
	virtual FVector2D ComputeDesiredSize(float) const override { return FVector2D(236, 334); }

	virtual int32 OnPaint(const FPaintArgs&, const FGeometry& Geo, const FSlateRect&, FSlateWindowElementList& Out,
		int32 Layer, const FWidgetStyle&, bool) const override
	{
		const FSlateRect Page = PageRect(Geo);
		const auto Box = [&](float Top, float Bottom, const FSlateBrush* Brush, FLinearColor Tint, int32 Above)
		{
			const FVector2f Size(Page.GetSize2f().X, FMath::Max(0.f, Bottom - Top));
			FSlateDrawElement::MakeBox(Out, Layer + Above, Geo.ToPaintGeometry(Size, FSlateLayoutTransform(FVector2f(Page.Left, Top))),
				Brush, ESlateDrawEffect::None, Tint);
		};
		const FSlateBrush* White = FCoreStyle::Get().GetBrush("WhiteBrush");
		if (const FSlateBrush* Image = Picture()) Box(Page.Top, Page.Bottom, Image, FLinearColor::White, 0);
		else Box(Page.Top, Page.Bottom, White, Panel, 0);
		const float Y = FMath::Lerp(Page.Top, Page.Bottom, Cut());
		FLinearColor Shade = Ink;
		Shade.A = .72f;
		if (bStart) Box(Page.Top, Y, White, Shade, 1);
		else Box(Y, Page.Bottom, White, Shade, 1);
		Box(FMath::Clamp(Y - 1.5f, Page.Top, Page.Bottom - 3.f), FMath::Clamp(Y + 1.5f, Page.Top + 3.f, Page.Bottom), White, Color(TEXT("C9791F")), 2);
		return Layer + 2;
	}
	virtual FReply OnMouseButtonDown(const FGeometry& Geo, const FPointerEvent& Event) override
	{
		if (Event.GetEffectingButton() != EKeys::LeftMouseButton) return FReply::Unhandled();
		Move(Geo, Event);
		return FReply::Handled().CaptureMouse(SharedThis(this));
	}
	virtual FReply OnMouseMove(const FGeometry& Geo, const FPointerEvent& Event) override
	{
		if (!HasMouseCapture()) return FReply::Unhandled();
		Move(Geo, Event);
		return FReply::Handled();
	}
	virtual FReply OnMouseButtonUp(const FGeometry&, const FPointerEvent&) override
	{
		return HasMouseCapture() ? FReply::Handled().ReleaseMouseCapture() : FReply::Unhandled();
	}

private:
	FSlateRect PageRect(const FGeometry& Geo) const
	{
		const FVector2f Size = Geo.GetLocalSize();
		const FSlateBrush* Image = Picture();
		const FVector2f Shape = Image ? FVector2f(Image->ImageSize) : FVector2f(210, 297);
		const FVector2f Fit = Shape * FMath::Min(Size.X / Shape.X, Size.Y / Shape.Y);
		const FVector2f At = (Size - Fit) * .5f;
		return FSlateRect(At.X, At.Y, At.X + Fit.X, At.Y + Fit.Y);
	}
	void Move(const FGeometry& Geo, const FPointerEvent& Event)
	{
		const FSlateRect Page = PageRect(Geo);
		const float Y = Geo.AbsoluteToLocal(Event.GetScreenSpacePosition()).Y;
		Moved(FMath::Clamp((Y - Page.Top) / FMath::Max(1.f, Page.Bottom - Page.Top), 0.f, 1.f));
	}

	bool bStart = true;
	TFunction<const FSlateBrush*()> Picture;
	TFunction<float()> Cut;
	TFunction<void(float)> Moved;
};

static const FEditableTextBoxStyle& TextBoxStyle()
{
	static const FEditableTextBoxStyle Style = []()
	{
		FEditableTextBoxStyle S = FCoreStyle::Get().GetWidgetStyle<FEditableTextBoxStyle>("NormalEditableTextBox");
		S.SetBackgroundImageNormal(FSlateRoundedBoxBrush(Panel, 5.f, Line, 1.f));
		S.SetBackgroundImageHovered(FSlateRoundedBoxBrush(Panel, 5.f, Mist, 1.f));
		S.SetBackgroundImageFocused(FSlateRoundedBoxBrush(Panel, 5.f, Brass, 1.f));
		S.SetBackgroundColor(FLinearColor::White);
		S.SetForegroundColor(Ivory);
		S.SetFocusedForegroundColor(Ivory);
		S.SetPadding(FMargin(12, 8));
		return S;
	}();
	return Style;
}
}

TSharedRef<SWidget> URecitalSections::RebuildWidget()
{
	return SAssignNew(Frame, SBox);
}

void URecitalSections::ReleaseSlateResources(bool bReleaseChildren)
{
	Super::ReleaseSlateResources(bReleaseChildren);
	ClosePdf();
	Scroll.Reset();
	LibraryRows.Reset();
	LibrarySelection.Reset();
	Frame.Reset();
}

void URecitalSections::ClosePdf()
{
	if (Preview) Preview->Close();
	Preview.Reset();
	PreviewPath.Reset();
	Pages = 0;
	bPreviewFailed = false;
	Small.Reset();
	Large.Reset();
	Textures.Reset();
}

void URecitalSections::Browse()
{
	FScoreSection::LoadScoreLibrary(Sheets, Folders);
	if (LibraryScope == 2 && !Folders.ContainsByPredicate([this](const FString& Folder)
		{ return Folder.Equals(CurrentFolder, ESearchCase::IgnoreCase); }))
	{
		LibraryScope = 0;
		CurrentFolder.Reset();
	}
	ClosePdf();
	Draft = FScoreSection();
	Editing = Doomed = LibrarySelected = INDEX_NONE;
	bBrowsing = true;
	bPicking = false;
	Problem.Reset();
	SavedMessage.Reset();
	Refresh();
}

FString URecitalSections::TargetLibraryFolder() const
{
	return LibraryScope == 2 ? CurrentFolder : FString();
}

FString URecitalSections::FolderLabel(const FString& Folder) const
{
	return Folder.IsEmpty() ? FString(TEXT("Unfiled")) : Folder.Replace(TEXT("/"), TEXT(" / "));
}

void URecitalSections::Edit(const FScoreSection& Section)
{
	if (Section.Source.IsEmpty()) { Browse(); return; }
	FScoreSection::LoadScoreLibrary(Sheets, Folders);
	bBrowsing = false;
	Draft = Section;
	SavedMessage.Reset();
	bInvalidFirstBar = bInvalidLastBar = false;
	bPicking = false;
	bReveal = Draft.FirstPage > 0;
	Doomed = INDEX_NONE;
	Problem.Reset();
	Editing = Draft.Title.IsEmpty() ? INDEX_NONE : Sheets.IndexOfByPredicate([this](const FScoreSection& Sheet)
	{
		return Sheet.Source == Draft.Source && Sheet.Title == Draft.Title;
	});
	if (Sheets.IsValidIndex(Editing)) Draft.Folder = Sheets[Editing].Folder;
	else if (Draft.Folder.IsEmpty()) Draft.Folder = TargetLibraryFolder();
	if (Draft.IsPdf())
	{
		if (PreviewPath != Draft.Source) OpenPdf();
		else if (Pages > 0) EnlargeEnds();
		if (Preview) Preview->DrawAll();
	}
	Refresh();
}

void URecitalSections::OpenPdf()
{
	ClosePdf();
	PreviewPath = Draft.Source;
	Preview = FPdfPreview::Open(PreviewPath, [Weak = TWeakObjectPtr<URecitalSections>(this)](int32 Count)
	{
		URecitalSections* Self = Weak.Get();
		if (!Self || !Self->Preview) return;
		Self->Pages = Count;
		Self->bPreviewFailed = Count == 0;
		if (Count == 0) Self->Problem = FPaths::FileExists(Self->PreviewPath)
			? TEXT("This PDF could not be previewed. Choose another file, or try opening the whole score without saving.") : TEXT("This file has been moved or renamed. Import it again to make new sheets.");
		for (int32 i = 0; i < Count; ++i) Self->Small.Add(nullptr);
		Self->Preview->DrawAll();
		Self->EnlargeEnds();
		Self->Refresh();
	},
	[Weak = TWeakObjectPtr<URecitalSections>(this)](int32 Page, bool bLarge, const FImage& Image)
	{
		URecitalSections* Self = Weak.Get();
		UTexture2D* Texture = Self ? FImageUtils::CreateTexture2DFromImage(Image) : nullptr;
		if (!Texture) return;
		Self->Textures.Add(Texture);
		const TSharedPtr<FSlateBrush> Brush = MakeShared<FSlateBrush>();
		Brush->SetResourceObject(Texture);
		Brush->ImageSize = FVector2D(Image.SizeX, Image.SizeY);
		if (bLarge) Self->Large.Add(Page, Brush);
		else if (Self->Small.IsValidIndex(Page - 1)) Self->Small[Page - 1] = Brush;
	});
}

const FSlateBrush* URecitalSections::Picture(int32 Page) const
{
	if (const TSharedPtr<FSlateBrush>* Brush = Large.Find(Page); Brush && Brush->IsValid()) return Brush->Get();
	return Small.IsValidIndex(Page - 1) ? Small[Page - 1].Get() : nullptr;
}

void URecitalSections::EnlargeEnds()
{
	if (!Preview || Draft.FirstPage <= 0) return;
	for (const int32 Page : {Draft.FirstPage, Draft.LastPage})
	{
		if (Page <= 0 || Large.Contains(Page)) continue;
		Large.Add(Page, nullptr);
		Preview->Enlarge(Page);
	}
}

void URecitalSections::PickPage(int32 Page)
{
	Problem.Reset();
	SavedMessage.Reset();
	if (bPicking && Page >= Draft.FirstPage)
	{
		Draft.LastPage = Page;
		bPicking = false;
	}
	else
	{
		Draft.FirstPage = Draft.LastPage = Page;
		Draft.StartAt = 0.f;
		bPicking = true;
	}
	Draft.EndAt = 1.f;
	EnlargeEnds();
	Refresh();
}

FScoreSection URecitalSections::Named() const
{
	FScoreSection Section = Draft;
	Section.Title.TrimStartAndEndInline();
	if (Section.Title.IsEmpty()) Section.Title = Section.Describe();
	return Section;
}

bool URecitalSections::ValidateDraft()
{
	Problem.Reset();
	if (bInvalidFirstBar || bInvalidLastBar)
	{
		Problem = TEXT("Bar numbers must be valid whole numbers, or choose Whole score.");
		return false;
	}
	TArray<FScoreSection> Empty, Prepared;
	int32 Index = INDEX_NONE;
	return FScoreSection::PrepareSave(Draft, INDEX_NONE, Pages, Empty, Prepared, Index, Problem);
}

void URecitalSections::WholeScore()
{
	Draft.MakeWhole();
	bInvalidFirstBar = bInvalidLastBar = bPicking = false;
	SavedMessage.Reset();
	Problem.Reset();
	Refresh();
}

void URecitalSections::NewEntry()
{
	FScoreSection Next;
	Next.Source = Draft.Source;
	Next.Folder = Draft.Folder;
	Next.Reader = Draft.Reader;
	Edit(Next);
}

bool URecitalSections::Save()
{
	SavedMessage.Reset();
	if (!ValidateDraft()) return false;
	if (Draft.IsPdf() && bPreviewFailed)
	{
		Problem = TEXT("Could not preview this PDF. To avoid saving an unusable score, choose another file or try Open only.");
		return false;
	}
	TArray<FScoreSection> Next;
	int32 SavedIndex = INDEX_NONE;
	if (!FScoreSection::PrepareSave(Draft, Editing, Pages, Sheets, Next, SavedIndex, Problem)) return false;
	if (!SaveLibrary(Next, Folders)) return false;
	Editing = SavedIndex;
	Draft = Sheets[Editing];
	SavedMessage = FString::Printf(TEXT("Saved '%s' to %s. You can open it now or select it in the library later."), *Draft.GetName(), *FolderLabel(Draft.Folder));
	Refresh();
	return true;
}

void URecitalSections::SaveAndOpen()
{
	if (Save())
	{
		if (UMainMenuWidget* HUD = Menu.Get()) HUD->Toast(FString::Printf(TEXT("Saved '%s' to your library."), *Draft.GetName()), EVisionToast::Success);
		Play(Draft);
	}
}

void URecitalSections::Play(const FScoreSection& Section)
{
	UMainMenuWidget* HUD = Menu.Get();
	if (!HUD) return;
	HUD->ShowSections(false);
	HUD->ImportSection(Section);
}

namespace
{
FString ScoreFormat(const FString& Path)
{
	const FString Extension = FPaths::GetExtension(Path).ToLower();
	if (Extension == TEXT("mid") || Extension == TEXT("midi")) return TEXT("MIDI");
	if (Extension == TEXT("xml") || Extension == TEXT("musicxml")) return TEXT("MusicXML");
	if (Extension == TEXT("pdf")) return TEXT("PDF");
	return Extension.IsEmpty() ? FString(TEXT("Score")) : Extension.ToUpper();
}

FString ScoreRange(const FScoreSection& Sheet)
{
	const int32 First = Sheet.IsPdf() ? Sheet.FirstPage : Sheet.FirstBar;
	const int32 Last = Sheet.IsPdf() ? Sheet.LastPage : Sheet.LastBar;
	const TCHAR* Unit = Sheet.IsPdf() ? TEXT("Page") : TEXT("Bar");
	if (First <= 0 && Last <= 0) return TEXT("Whole score");
	if (Last <= 0) return FString::Printf(TEXT("%s %d onward"), Unit, First);
	if (FMath::Max(First, 1) == Last) return FString::Printf(TEXT("%s %d"), Unit, Last);
	return FString::Printf(TEXT("%ss %d–%d"), Unit, FMath::Max(First, 1), Last);
}
}

bool URecitalSections::SaveLibrary(const TArray<FScoreSection>& Next, const TArray<FString>& NextFolders)
{
	if (!FScoreSection::SaveLibrary(Next, NextFolders))
	{
		Problem = TEXT("Could not save the score library. Check that the player data folder can be written.");
		return false;
	}
	Sheets = Next;
	Folders = NextFolders;
	for (FScoreSection& Sheet : Sheets) Sheet.Folder = FScoreSection::EnsureFolder(Folders, Sheet.Folder);
	Problem.Reset();
	return true;
}

bool URecitalSections::InLibraryScope(const FScoreSection& Sheet) const
{
	return LibraryScope == 0 || FScoreSection::IsInFolder(Sheet.Folder, LibraryScope == 1 ? FString() : CurrentFolder);
}

void URecitalSections::SelectLibraryScope(int32 Scope, const FString& Folder)
{
	LibraryScope = Scope;
	CurrentFolder = Folder;
	LibrarySelected = Doomed = INDEX_NONE;
	Problem.Reset();
	RefreshLibraryRows();
}

void URecitalSections::AddLibraryFolder()
{
	FString Name;
	if (!FScoreSection::NormalizeFolder(NewFolderText, Name) || Name.IsEmpty())
	{
		Problem = TEXT("Enter a folder name. Use / to create nested folders.");
		return;
	}
	const FString Parent = TargetLibraryFolder();
	const FString Path = Parent.IsEmpty() ? Name : Parent + TEXT("/") + Name;
	TArray<FString> Next = Folders;
	const FString Created = FScoreSection::EnsureFolder(Next, Path);
	if (Created.IsEmpty())
	{
		Problem = TEXT("That folder path is too long or invalid.");
		return;
	}
	if (SaveLibrary(Sheets, Next))
	{
		LibraryScope = 2;
		CurrentFolder = Created;
		LibrarySelected = Doomed = INDEX_NONE;
		NewFolderText.Reset();
		Refresh();
	}
}

void URecitalSections::RenameLibraryFolder()
{
	if (LibraryScope != 2 || CurrentFolder.IsEmpty()) return;
	FString Name;
	if (!FScoreSection::NormalizeFolder(NewFolderText, Name) || Name.IsEmpty() || Name.Contains(TEXT("/")))
	{
		Problem = TEXT("Enter one new name for the selected folder (not a path).");
		return;
	}
	FString Parent, OldLeaf;
	CurrentFolder.Split(TEXT("/"), &Parent, &OldLeaf, ESearchCase::CaseSensitive, ESearchDir::FromEnd);
	const FString NewPath = Parent.IsEmpty() ? Name : Parent + TEXT("/") + Name;
	if (Folders.ContainsByPredicate([&](const FString& Folder)
		{ return Folder.Equals(NewPath, ESearchCase::IgnoreCase) && !Folder.Equals(CurrentFolder, ESearchCase::IgnoreCase); }))
	{
		Problem = TEXT("A folder with this name already exists here.");
		return;
	}
	const auto Rename = [&](FString& Path)
	{
		if (FScoreSection::IsInFolder(Path, CurrentFolder))
			Path = NewPath + Path.RightChop(CurrentFolder.Len());
		FString Normal;
		return FScoreSection::NormalizeFolder(Path, Normal);
	};
	TArray<FString> NextFolders = Folders;
	TArray<FScoreSection> NextSheets = Sheets;
	for (FString& Folder : NextFolders) if (!Rename(Folder)) { Problem = TEXT("The new folder path is too long."); return; }
	for (FScoreSection& Sheet : NextSheets) if (!Rename(Sheet.Folder)) { Problem = TEXT("The new folder path is too long."); return; }
	if (SaveLibrary(NextSheets, NextFolders))
	{
		CurrentFolder = NewPath;
		NewFolderText.Reset();
		Refresh();
	}
}

void URecitalSections::RemoveLibraryFolder()
{
	if (LibraryScope != 2 || CurrentFolder.IsEmpty()) return;
	if (Sheets.ContainsByPredicate([this](const FScoreSection& Sheet) { return FScoreSection::IsInFolder(Sheet.Folder, CurrentFolder); })
		|| Folders.ContainsByPredicate([this](const FString& Folder)
			{ return !Folder.Equals(CurrentFolder, ESearchCase::IgnoreCase) && FScoreSection::IsInFolder(Folder, CurrentFolder); }))
	{
		Problem = TEXT("Only empty folders can be removed. Move the sheets and remove any subfolders first.");
		return;
	}
	TArray<FString> Next = Folders;
	Next.RemoveAll([this](const FString& Folder) { return Folder.Equals(CurrentFolder, ESearchCase::IgnoreCase); });
	if (SaveLibrary(Sheets, Next))
	{
		FString Parent, Leaf;
		CurrentFolder.Split(TEXT("/"), &Parent, &Leaf, ESearchCase::CaseSensitive, ESearchDir::FromEnd);
		LibraryScope = Parent.IsEmpty() ? 0 : 2;
		CurrentFolder = Parent;
		LibrarySelected = Doomed = INDEX_NONE;
		NewFolderText.Reset();
		Refresh();
	}
}

void URecitalSections::MoveSelectedSheet(const FString& Folder)
{
	if (!Sheets.IsValidIndex(LibrarySelected)) return;
	TArray<FScoreSection> Next = Sheets;
	Next[LibrarySelected].Folder = Folder;
	if (SaveLibrary(Next, Folders))
	{
		LibraryScope = Folder.IsEmpty() ? 1 : 2;
		CurrentFolder = Folder;
		SearchText.Reset();
		LibraryFilter = 0;
		Doomed = INDEX_NONE;
		Refresh();
	}
}

void URecitalSections::RemoveSelectedSheet()
{
	if (!Sheets.IsValidIndex(LibrarySelected)) return;
	if (Doomed != LibrarySelected)
	{
		Doomed = LibrarySelected;
		RefreshLibrarySelection();
		return;
	}
	TArray<FScoreSection> Next = Sheets;
	Next.RemoveAt(LibrarySelected);
	if (SaveLibrary(Next, Folders))
	{
		LibrarySelected = Doomed = INDEX_NONE;
		Refresh();
	}
}

TSharedRef<SWidget> URecitalSections::LibraryFolders()
{
	using namespace Recital;
	const TSharedRef<SScrollBox> Tree = Recital::PanelScroll();
	const auto Add = [&](const FString& Caption, int32 Scope, const FString& Folder, int32 Depth, int32 Count)
	{
		auto Row = Button(FString(), [this, Scope, Folder]() { SelectLibraryScope(Scope, Folder); },
			[this, Scope, Folder]() { return LibraryScope == Scope && (Scope != 2 || CurrentFolder.Equals(Folder, ESearchCase::IgnoreCase)); });
		Row->SetHAlign(HAlign_Fill);
		Row->SetContent(SNew(SHorizontalBox)
			+SHorizontalBox::Slot().AutoWidth().Padding(FMath::Min(Depth, 5) * 10.f,0,10,0).VAlign(VAlign_Center)
			[Glyph(Scope==0 ? TEXT("\uE8F1") : Scope==1 ? TEXT("\uE8A5") : TEXT("\uE8E5"), 13, Mist)]
			+SHorizontalBox::Slot().FillWidth(1).Padding(0, 0, 4, 0)
			[SNew(STextBlock).Font(Recital::UI(14)).ColorAndOpacity(Ivory).OverflowPolicy(ETextOverflowPolicy::Ellipsis).Clipping(EWidgetClipping::ClipToBounds).Text(FText::FromString(Caption))]
			+SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)[TextLabel(FString::FromInt(Count), 12, Mist)]);
		Row->SetToolTip(Tip(FText::FromString(Scope == 2 ? FolderLabel(Folder) + TEXT(" (including subfolders)") : Caption)));
		Tree->AddSlot().Padding(0, 0, 5, 3)[SNew(SBox).HeightOverride(44)[Row]];
	};
	Add(TEXT("All sheets"), 0, FString(), 0, Sheets.Num());
	int32 Unfiled = 0;
	for (const FScoreSection& Sheet : Sheets) if (Sheet.Folder.IsEmpty()) ++Unfiled;
	Add(TEXT("Unfiled"), 1, FString(), 0, Unfiled);
	TArray<FString> Ordered = Folders;
	Ordered.Sort([](const FString& A, const FString& B) { return A.Compare(B, ESearchCase::IgnoreCase) < 0; });
	for (const FString& Folder : Ordered)
	{
		TArray<FString> Parts;
		Folder.ParseIntoArray(Parts, TEXT("/"));
		if (Parts.IsEmpty()) continue;
		int32 Count = 0;
		for (const FScoreSection& Sheet : Sheets) if (FScoreSection::IsInFolder(Sheet.Folder, Folder)) ++Count;
		Add(Parts.Last(), 2, Folder, Parts.Num() - 1, Count);
	}
	const TSharedRef<SButton> Rename = Button(TEXT("Rename"), [this]() { RenameLibraryFolder(); });
	Rename->SetEnabled(TAttribute<bool>::CreateLambda([this]() { return LibraryScope == 2; }));
	const TSharedRef<SButton> Remove = Button(TEXT("Remove empty folder"), [this]() { RemoveLibraryFolder(); });
	Remove->SetEnabled(TAttribute<bool>::CreateLambda([this]() { return LibraryScope == 2; }));
	return SNew(SVerticalBox)
		+SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 4)[TextLabel(TEXT("VIRTUAL FOLDERS"), 13, Brass, true, 80)]
		+SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 10)
		[SNew(STextBlock).Font(Recital::UI(12)).ColorAndOpacity(Mist).AutoWrapText(true).Text(FText::FromString(TEXT("Organize your library without moving any files.")))]
		+SVerticalBox::Slot().FillHeight(1)[Tree]
		+SVerticalBox::Slot().AutoHeight().Padding(0, 10, 0, 8)[Rule()]
		+SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 4)
		[SNew(STextBlock).Font(Recital::UI(12)).ColorAndOpacity(Mist).AutoWrapText(true)
			.Text_Lambda([this]() { return FText::FromString(LibraryScope == 2 ? TEXT("Create inside the selected folder, or rename it.") : TEXT("Create a folder at the top level.")); })]
		+SVerticalBox::Slot().AutoHeight()
		[SNew(SEditableTextBox).Style(&Recital::TextBoxStyle()).Font(Recital::UI(14))
			.HintText(FText::FromString(TEXT("Folder name / path")))
			.Text(FText::FromString(NewFolderText))
			.OnTextChanged_Lambda([this](const FText& Text) { NewFolderText = Text.ToString(); })
			.OnTextCommitted_Lambda([this](const FText&, ETextCommit::Type How) { if (How == ETextCommit::OnEnter) AddLibraryFolder(); })]
		+SVerticalBox::Slot().AutoHeight().Padding(0, 6, 0, 0)
		[SNew(SHorizontalBox)
			+SHorizontalBox::Slot().FillWidth(1)[Button(TEXT("New folder"), [this]() { AddLibraryFolder(); }, {}, true)]
			+SHorizontalBox::Slot().AutoWidth().Padding(5, 0, 0, 0)[Rename]]
		+SVerticalBox::Slot().AutoHeight().Padding(0, 6, 0, 0)[Remove];
}

void URecitalSections::RefreshLibraryRows()
{
	using namespace Recital;
	if (!LibraryRows) return;
	TArray<int32> Matches;
	TArray<FString> Words;
	SearchText.ParseIntoArrayWS(Words);
	for (int32 i = 0; i < Sheets.Num(); ++i)
	{
		const FScoreSection& Sheet = Sheets[i];
		if (!InLibraryScope(Sheet)) continue;
		const FString Format = ScoreFormat(Sheet.Source);
		if ((LibraryFilter == 1 && Format != TEXT("PDF")) || (LibraryFilter == 2 && Format != TEXT("MIDI"))
			|| (LibraryFilter == 3 && Format != TEXT("MusicXML")) || (LibraryFilter == 4 && FPaths::FileExists(Sheet.Source))) continue;
		const FString Haystack = Sheet.GetName() + TEXT(" ") + Sheet.Source + TEXT(" ") + Sheet.Folder + TEXT(" ") + Sheet.Describe() + TEXT(" ") + Format;
		if (Words.ContainsByPredicate([&](const FString& Word) { return !Haystack.Contains(Word, ESearchCase::IgnoreCase); })) continue;
		Matches.Add(i);
	}
	Matches.Sort([this](int32 A, int32 B)
	{
		if (bNewestFirst) return A > B; // insertion order is preserved by the library
		const int32 Compare = Sheets[A].GetName().Compare(Sheets[B].GetName(), ESearchCase::IgnoreCase);
		return Compare == 0 ? A < B : Compare < 0;
	});
	LibraryCount = Matches.Num();
	if (!Matches.Contains(LibrarySelected)) LibrarySelected = Doomed = INDEX_NONE;
	if (Matches.IsEmpty())
	{
		const FString Message = Sheets.IsEmpty()
			? TEXT("Your score library is empty. Add a PDF, MIDI or MusicXML file, then save the whole score or a named section.")
			: TEXT("No scores match this folder and filter. Try a different folder, clear the search or add a file here.");
		LibraryRows->SetContent(SNew(SBox).Padding(20, 32)
		[
			SNew(STextBlock).Font(Recital::UI(16)).ColorAndOpacity(Mist).AutoWrapText(true).Text(FText::FromString(Message))
		]);
		RefreshLibrarySelection();
		return;
	}

	// Keep the data source alive with the list. No filesystem calls during scrolling.
	struct FEntry { int32 Index; bool bExists; };
	using FItem = TSharedPtr<FEntry>;
	const auto Items = MakeShared<TArray<FItem>>();
	Items->Reserve(Matches.Num());
	for (int32 Index : Matches)
		Items->Add(MakeShared<FEntry>(FEntry{Index, FPaths::FileExists(Sheets[Index].Source)}));

	auto List = SNew(SListView<FItem>).ScrollBarStyle(&ScrollStyle())
		.ListItemsSource(&Items.Get()).SelectionMode(ESelectionMode::None)
		.EnableAnimatedScrolling(Motion()).AllowOverscroll(EAllowOverscroll::No)
		.WheelScrollMultiplier(2.f * GetGlobalScrollAmount()).ScrollBarPadding(FMargin(4,2))
		.OnGenerateRow_Lambda([this, Items](FItem Item, const TSharedRef<STableViewBase>& Owner) -> TSharedRef<ITableRow>
		{
			const int32 i = Item->Index;
			const FScoreSection& Sheet = Sheets[i];
			const bool bExists = Item->bExists;
			auto Row = Button(FString(), [this, i]() { LibrarySelected = i; Doomed = INDEX_NONE; RefreshLibrarySelection(); },
				[this, i]() { return LibrarySelected == i; });
			Row->SetHAlign(HAlign_Fill);
			Row->SetBorderBackgroundColor(TAttribute<FSlateColor>::CreateLambda([this, i]() -> FSlateColor
			{
				static const FLinearColor Selected = Color(TEXT("65432F")), Normal = Color(TEXT("292D36"));
				return LibrarySelected == i ? Selected : Normal;
			}));
			Row->SetToolTip(Tip(FText::FromString(Sheet.GetName() + TEXT("\n") + FolderLabel(Sheet.Folder) + TEXT("\n") + Sheet.Source + (bExists ? TEXT("") : TEXT("\nThis source file is missing.")))));
			Row->SetContent(SNew(SHorizontalBox)
				+SHorizontalBox::Slot().FillWidth(1.15f).Padding(0, 0, 14, 0).VAlign(VAlign_Center)
				[SNew(STextBlock).Text(FText::FromString(Sheet.GetName())).Font(Recital::UI(15, true)).OverflowPolicy(ETextOverflowPolicy::Ellipsis).Clipping(EWidgetClipping::ClipToBounds).ColorAndOpacity(Ivory)]
				+SHorizontalBox::Slot().FillWidth(1.f).Padding(0, 0, 12, 0).VAlign(VAlign_Center)
				[SNew(SVerticalBox)
					+SVerticalBox::Slot().AutoHeight()[SNew(STextBlock).Font(Recital::UI(13)).ColorAndOpacity(Ivory).OverflowPolicy(ETextOverflowPolicy::Ellipsis).Clipping(EWidgetClipping::ClipToBounds).Text(FText::FromString(FPaths::GetCleanFilename(Sheet.Source)))]
					+SVerticalBox::Slot().AutoHeight().Padding(0, 3, 0, 0)[TextLabel(ScoreRange(Sheet), 12, Mist)]]
				+SHorizontalBox::Slot().FillWidth(.68f).Padding(0, 0, 8, 0).VAlign(VAlign_Center)
				[SNew(STextBlock).Font(Recital::UI(13)).ColorAndOpacity(Mist).OverflowPolicy(ETextOverflowPolicy::Ellipsis).Clipping(EWidgetClipping::ClipToBounds).Text(FText::FromString(FolderLabel(Sheet.Folder)))]
				+SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)[SNew(SBox).WidthOverride(100)[TextLabel(ScoreFormat(Sheet.Source), 13, Brass, true)]]
				+SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)[SNew(SBox).WidthOverride(70)
					[TextLabel(bExists ? TEXT("Ready") : TEXT("Missing"), 12, bExists ? Jade : Color(TEXT("FF948B")), true)]]);
			return SNew(STableRow<FItem>, Owner).Padding(FMargin(0, 0, 6, 4))
				[SNew(SBox).HeightOverride(63)[Row]];
		});
	LibraryRows->SetContent(List);
#if !UE_BUILD_SHIPPING
	if (FParse::Param(FCommandLine::Get(), TEXT("RenderOffscreen")) && FParse::Param(FCommandLine::Get(), TEXT("ProbeLibraryScroll")))
	{
		LibrarySelected = Matches[0];
		const TWeakPtr<SListView<FItem>> Weak = List;
		List->RegisterActiveTimer(.6f, FWidgetActiveTimerDelegate::CreateLambda([Weak](double, float)
		{
			if (auto View = Weak.Pin())
			{
				const TSet<FKey> Keys;
				const FPointerEvent Wheel(0, FVector2f::ZeroVector, FVector2f::ZeroVector, Keys, EKeys::MouseWheelAxis, -3.f, FModifierKeysState());
				const TSharedRef<SWidget> Widget = View.ToSharedRef();
				Widget->OnMouseWheel(Widget->GetCachedGeometry(), Wheel);
				UE_LOG(LogTemp, Display, TEXT("Library wheel offset %.2f"), View->GetScrollOffset());
			}
			return EActiveTimerReturnType::Stop;
		}));
	}
#endif
	RefreshLibrarySelection();
}

void URecitalSections::RefreshLibrarySelection()
{
	using namespace Recital;
	if (!LibrarySelection) return;
	if (!Sheets.IsValidIndex(LibrarySelected))
	{
		LibrarySelection->SetToolTip(nullptr);
		LibrarySelection->SetContent(TextLabel(TEXT("Select a score to see its file and available actions."), 13, Mist));
		return;
	}
	const FScoreSection& Sheet = Sheets[LibrarySelected];
	const bool bExists = FPaths::FileExists(Sheet.Source);
	auto Open = Button(TEXT("Open score"), [this]() { if (Sheets.IsValidIndex(LibrarySelected)) Play(FScoreSection(Sheets[LibrarySelected])); }, {}, true);
	Open->SetEnabled(bExists);
	auto EditSheet = Button(TEXT("Edit section"), [this]() { if (Sheets.IsValidIndex(LibrarySelected)) Edit(FScoreSection(Sheets[LibrarySelected])); });
	EditSheet->SetEnabled(bExists);
	auto Move = SNew(SComboButton).IsFocusable(false).ContentPadding(FMargin(12, 9))
		.ToolTip(Tip(FText::FromString(TEXT("Organize this reference without moving its source file."))))
		.OnGetMenuContent_Lambda([this]() -> TSharedRef<SWidget>
		{
			const TSharedRef<SScrollBox> List = Recital::PanelScroll();
			TArray<FString> Ordered = Folders;
			Ordered.Sort([](const FString& A, const FString& B) { return A.Compare(B, ESearchCase::IgnoreCase) < 0; });
			Ordered.Insert(FString(), 0);
			for (const FString& Folder : Ordered)
			{
				auto Action = Button(FolderLabel(Folder), [this, Folder]()
				{
					FSlateApplication::Get().DismissAllMenus();
					MoveSelectedSheet(Folder);
				});
				Action->SetHAlign(HAlign_Fill);
				Action->SetToolTip(Tip(FText::FromString(FolderLabel(Folder))));
				Action->SetContent(SNew(SHorizontalBox)
					+SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0,0,10,0)[Glyph(Folder.IsEmpty() ? TEXT("\uE8A5") : TEXT("\uE8E5"), 14, Brass)]
					+SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center)[SNew(STextBlock).Text(FText::FromString(FolderLabel(Folder)))
						.Font(Recital::UI(13)).ColorAndOpacity(Ivory).OverflowPolicy(ETextOverflowPolicy::Ellipsis).Clipping(EWidgetClipping::ClipToBounds)]);
				List->AddSlot().Padding(0, 0, 0, 4)[Action];
			}
			static const FSlateRoundedBoxBrush MenuBack(Panel, 5.f, Line, 1.f);
			return SNew(SBorder).BorderImage(&MenuBack).Padding(10)
				[SNew(SBox).WidthOverride(285).MaxDesiredHeight(350)[List]];
		})
		.ButtonContent()[SNew(SHorizontalBox)
			+SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0,0,8,0)[Glyph(TEXT("\uE8E5"), 14, Brass)]
			+SHorizontalBox::Slot().AutoWidth()[TextLabel(TEXT("Move to folder"), 13, Ivory)]];
	const FString Remove = Doomed == LibrarySelected ? TEXT("Confirm remove") : TEXT("Remove");
	LibrarySelection->SetToolTip(Tip(FText::FromString(Sheet.GetName() + TEXT("\n") + Sheet.Source)));
	LibrarySelection->SetContent(SNew(SVerticalBox)
		+SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 7)
		[SNew(SHorizontalBox)
			+SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center)
			[SNew(STextBlock).Font(Font(18)).ColorAndOpacity(Ivory).OverflowPolicy(ETextOverflowPolicy::Ellipsis).Clipping(EWidgetClipping::ClipToBounds)
				.Text(FText::FromString(Sheet.GetName() + TEXT(" · ") + FolderLabel(Sheet.Folder)))]
			+SHorizontalBox::Slot().AutoWidth().Padding(6, 0, 0, 0)[Open]
			+SHorizontalBox::Slot().AutoWidth().Padding(6, 0, 0, 0)[EditSheet]
			+SHorizontalBox::Slot().AutoWidth().Padding(6, 0, 0, 0)[Move]
			+SHorizontalBox::Slot().AutoWidth().Padding(6, 0, 0, 0)
			[Button(Remove, [this]() { RemoveSelectedSheet(); }, [this]() { return Doomed == LibrarySelected; })]]
		+SVerticalBox::Slot().AutoHeight()
		[SNew(STextBlock).Font(Recital::UI(12)).ColorAndOpacity(bExists ? Mist : Color(TEXT("FF948B"))).OverflowPolicy(ETextOverflowPolicy::Ellipsis).Clipping(EWidgetClipping::ClipToBounds)
			.Text(FText::FromString(Doomed == LibrarySelected ? TEXT("Remove the saved reference only. The original source file and its reader cache remain.")
				: bExists ? Sheet.Source : TEXT("Source file is missing. Restore it to the original location, or add a new copy.")))]);
}

TSharedRef<SWidget> URecitalSections::LibraryBrowser()
{
	using namespace Recital;
	UMainMenuWidget* HUD = Menu.Get();
	const TSharedRef<SVerticalBox> Body = SNew(SVerticalBox);
	Body->AddSlot().AutoHeight()
	[SNew(SHorizontalBox)
		+SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center)[Label(TEXT("Score library"), 32, Ivory)]
		+SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
			[Button(TEXT("Add score file"), [HUD]() { HUD->ChooseScore(true); }, {}, true)]
		+SHorizontalBox::Slot().AutoWidth().Padding(6, 0, 0, 0).VAlign(VAlign_Center)
			[Button(TEXT("Close"), [HUD]() { HUD->ShowSections(false); })]];
	if (HUD && !HUD->Loaded.Source.IsEmpty() && FPaths::FileExists(HUD->Loaded.Source))
	{
		Body->AddSlot().AutoHeight().Padding(0, 8, 0, 0)
		[SNew(SHorizontalBox)
			+SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center)[TextLabel(TEXT("Save the whole score or mark a section of the currently open file."), 13, Mist)]
			+SHorizontalBox::Slot().AutoWidth()[Button(TEXT("Add from current score"), [this, HUD]() { Edit(HUD->Loaded); })]];
	}
	Body->AddSlot().AutoHeight().Padding(0, 7, 0, 15)
	[SNew(STextBlock).Font(Recital::UI(13)).ColorAndOpacity(Mist).AutoWrapText(true)
		.Text(FText::FromString(TEXT("Select a score to open it, edit a passage or move it to a folder.")))];
	Body->AddSlot().AutoHeight()
	[SNew(SHorizontalBox)
		+SHorizontalBox::Slot().FillWidth(1)
		[SNew(SEditableTextBox).Style(&Recital::TextBoxStyle()).Font(Recital::UI(16))
			.HintText(FText::FromString(TEXT("Search titles, source files, folders…")))
			.Text(FText::FromString(SearchText))
			.OnTextChanged_Lambda([this](const FText& Text) { SearchText = Text.ToString(); RefreshLibraryRows(); })]
		+SHorizontalBox::Slot().AutoWidth().Padding(7, 0, 0, 0)
		[Button(TEXT("Clear"), [this]() { SearchText.Reset(); LibraryFilter = 0; Refresh(); })]];
	const TSharedRef<SHorizontalBox> Filters = SNew(SHorizontalBox);
	const TCHAR* Names[] = {TEXT("All formats"), TEXT("PDF"), TEXT("MIDI"), TEXT("MusicXML"), TEXT("Missing files")};
	for (int32 Filter = 0; Filter < UE_ARRAY_COUNT(Names); ++Filter)
	{
		Filters->AddSlot().AutoWidth().Padding(0, 0, 6, 0)
		[Button(Names[Filter], [this, Filter]() { LibraryFilter = Filter; RefreshLibraryRows(); }, [this, Filter]() { return LibraryFilter == Filter; })];
	}
	Filters->AddSlot().FillWidth(1).VAlign(VAlign_Center).HAlign(HAlign_Right)
	[SNew(STextBlock).Font(Recital::UI(13)).ColorAndOpacity(Mist).Text_Lambda([this]()
	{
		return FText::FromString(FString::Printf(TEXT("%d of %d scores"), LibraryCount, Sheets.Num()));
	})];
	Filters->AddSlot().AutoWidth().Padding(12, 0, 0, 0)
	[Button(TEXT("Newest"), [this]() { bNewestFirst = true; RefreshLibraryRows(); }, [this]() { return bNewestFirst; })];
	Filters->AddSlot().AutoWidth().Padding(5, 0, 0, 0)
	[Button(TEXT("A–Z"), [this]() { bNewestFirst = false; RefreshLibraryRows(); }, [this]() { return !bNewestFirst; })];
	Body->AddSlot().AutoHeight().Padding(0, 10, 0, 12)[Filters];
	const auto Up = Button(TEXT("Up one folder"), [this]()
	{
		FString Parent, Leaf;
		CurrentFolder.Split(TEXT("/"), &Parent, &Leaf, ESearchCase::CaseSensitive, ESearchDir::FromEnd);
		SelectLibraryScope(Parent.IsEmpty() ? 0 : 2, Parent);
	});
	Up->SetVisibility(TAttribute<EVisibility>::CreateLambda([this]() { return LibraryScope == 2 ? EVisibility::Visible : EVisibility::Collapsed; }));
	Body->AddSlot().AutoHeight().Padding(0, 0, 0, 8)
	[SNew(SHorizontalBox)
		+SHorizontalBox::Slot().AutoWidth().Padding(0, 0, 8, 0).VAlign(VAlign_Center)[Up]
		+SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center)
		[SNew(STextBlock).Font(Recital::UI(13, true)).ColorAndOpacity(Brass).Text_Lambda([this]()
		{
			return FText::FromString(LibraryScope == 0 ? FString(TEXT("All sheets")) : LibraryScope == 1 ? FString(TEXT("Unfiled")) : FolderLabel(CurrentFolder));
		})]
		+SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
		[SNew(STextBlock).Font(Recital::UI(12)).ColorAndOpacity(Mist).Text_Lambda([this]()
		{
			return FText::FromString(LibraryScope == 2 ? TEXT("Includes subfolders") : TEXT(""));
		})]];
	Body->AddSlot().AutoHeight()[Rule()];
	Body->AddSlot().AutoHeight().Padding(13, 7, 37, 7)
	[SNew(SHorizontalBox)
		+SHorizontalBox::Slot().FillWidth(1.15f).Padding(0,0,14,0)[TextLabel(TEXT("SCORE"), 12, Mist, true)]
		+SHorizontalBox::Slot().FillWidth(1.f).Padding(0,0,12,0)[TextLabel(TEXT("SOURCE / RANGE"), 12, Mist, true)]
		+SHorizontalBox::Slot().FillWidth(.68f).Padding(0,0,8,0)[TextLabel(TEXT("FOLDER"), 12, Mist, true)]
		+SHorizontalBox::Slot().AutoWidth()[SNew(SBox).WidthOverride(100)[TextLabel(TEXT("FORMAT"), 12, Mist, true)]]
		+SHorizontalBox::Slot().AutoWidth()[SNew(SBox).WidthOverride(70)[TextLabel(TEXT("STATUS"), 12, Mist, true)]]];
	Body->AddSlot().FillHeight(1)[SAssignNew(LibraryRows, SBox)];
	Body->AddSlot().AutoHeight().Padding(0, 7, 0, 10)[Rule()];
	Body->AddSlot().AutoHeight()
	[SNew(STextBlock).Font(Recital::UI(13)).ColorAndOpacity(Color(TEXT("FF948B"))).AutoWrapText(true)
		.Visibility_Lambda([this]() { return Problem.IsEmpty() ? EVisibility::Collapsed : EVisibility::HitTestInvisible; })
		.Text_Lambda([this]() { return FText::FromString(Problem); })];
	Body->AddSlot().AutoHeight().Padding(0, 5, 0, 0)[SAssignNew(LibrarySelection, SBox).HeightOverride(80).VAlign(VAlign_Center)];
	RefreshLibraryRows();
	return Body;
}

TSharedRef<SWidget> URecitalSections::Library()
{
	using namespace Recital;
	// Compact context when marking a section; browsing and managing folders is
	// done in the full score library instead of competing with the page grid.
	const auto List = Recital::PanelScroll();
	for (int32 i = 0; i < Sheets.Num(); ++i)
	{
		const FScoreSection& Sheet = Sheets[i];
		if (Sheet.Source != Draft.Source) continue;
		const auto Open = Button(FString(), [this, i]() { Edit(FScoreSection(Sheets[i])); }, [this, i]() { return Editing == i; });
		Open->SetHAlign(HAlign_Fill);
		Open->SetContent(SNew(SVerticalBox)
			+SVerticalBox::Slot().AutoHeight()[SNew(STextBlock).Font(Font(16)).ColorAndOpacity(Ivory).AutoWrapText(true).Text(FText::FromString(Sheet.GetName()))]
			+SVerticalBox::Slot().AutoHeight().Padding(0, 3, 0, 0)[TextLabel(ScoreRange(Sheet), 12, Mist)]);
		List->AddSlot().Padding(0, 0, 5, 6)[Open];
	}
	return SNew(SVerticalBox)
		+SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 15)[Button(TEXT("Back to library"), [this]() { Browse(); }, {}, true)]
		+SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 8)[TextLabel(TEXT("SAVED FROM THIS FILE"), 12, Brass, true)]
		+SVerticalBox::Slot().FillHeight(1)[List];
}

TSharedRef<SWidget> URecitalSections::PageGrid()
{
	using namespace Recital;
	const TSharedRef<SUniformGridPanel> Grid = SNew(SUniformGridPanel).SlotPadding(FMargin(5));
	static const FSlateRoundedBoxBrush Mat(FLinearColor::White, 4.f);
	constexpr int32 Across = 4;
	for (int32 Page = 1; Page <= Pages; ++Page)
	{
		const auto Inside = [this, Page]() { return Draft.FirstPage > 0 && Page >= Draft.FirstPage && Page <= Draft.LastPage; };
		Grid->AddSlot((Page - 1) % Across, (Page - 1) / Across)
		[
			SNew(SButton).ButtonStyle(FCoreStyle::Get(), "NoBorder").IsFocusable(false).ContentPadding(0)
			.OnClicked_Lambda([this, Page]() { PickPage(Page); return FReply::Handled(); })
			[
				SNew(SBorder).BorderImage(&Mat).Padding(FMargin(4, 4, 4, 2)).HAlign(HAlign_Center)
				.BorderBackgroundColor_Lambda([Inside]() { return Inside() ? Brass : Panel; })
				[
					SNew(SVerticalBox)
					+SVerticalBox::Slot().AutoHeight()
					[
						SNew(SBox).WidthOverride(140).HeightOverride(198)
						[
							SNew(SScaleBox).Stretch(EStretch::ScaleToFit)
							[
								SNew(SImage).Image_Lambda([this, Page]() -> const FSlateBrush*
								{
									return Small.IsValidIndex(Page - 1) && Small[Page - 1] ? Small[Page - 1].Get() : FCoreStyle::Get().GetBrush("NoBrush");
								})
							]
						]
					]
					+SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Center).Padding(0, 1)
					[
						SNew(STextBlock).Font(Font(12)).Text(FText::AsNumber(Page))
						.ColorAndOpacity_Lambda([Inside]() -> FSlateColor { return Inside() ? Ink : Mist; })
					]
				]
			]
		];
	}
	constexpr float RowHeight = 233.f;
	float At = Scroll ? Scroll->GetScrollOffset() : 0.f;
	if (bReveal && Pages > 0)
	{
		At = (Draft.FirstPage - 1) / Across * RowHeight;
		bReveal = false;
	}
	Scroll = Recital::PanelScroll();
	Scroll->AddSlot()[Grid];
	Scroll->SetScrollOffset(At);
	return Scroll.ToSharedRef();
}

TSharedRef<SWidget> URecitalSections::PageEnd(bool bStart)
{
	using namespace Recital;
	const int32 Page = bStart ? Draft.FirstPage : Draft.LastPage;
	return SNew(SVerticalBox)
		+SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 5)
		[
			SNew(STextBlock).Font(Font(12, true)).ColorAndOpacity(Mist).Text_Lambda([this, bStart, Page]()
			{
				const bool bWhole = bStart ? Draft.StartAt <= 0.f : Draft.EndAt >= 1.f;
				return FText::FromString(Page <= 0 ? (bStart ? TEXT("First page") : TEXT("Last page"))
					: FString::Printf(TEXT("%s on page %d%s"), bStart ? TEXT("Starts") : TEXT("Ends"), Page, bWhole ? TEXT("") : TEXT(", at the line")));
			})
		]
		+SVerticalBox::Slot().FillHeight(1)
		[
			SNew(SCutPage).Start(bStart)
			.ToolTip(Recital::Tip(FText::FromString(bStart ? TEXT("Drag down if another piece ends on this page. Whole systems are kept.")
				: TEXT("Drag up if the next piece starts on this page. Whole systems are kept."))))
			.IsEnabled(Page > 0)
			.Picture([this, Page]() { return Picture(Page); })
			.Cut([this, bStart]() { return bStart ? Draft.StartAt : Draft.EndAt; })
			.Moved([this, bStart](float Y)
			{
				// The edge of the page means all of it.
				const bool bSame = Draft.FirstPage == Draft.LastPage;
				SavedMessage.Reset();
				if (bStart) Draft.StartAt = Y < .03f ? 0.f : FMath::Min(Y, bSame ? Draft.EndAt - .05f : .97f);
				else Draft.EndAt = Y > .97f ? 1.f : FMath::Max(Y, bSame ? Draft.StartAt + .05f : .03f);
			})
		];
}

TSharedRef<SWidget> URecitalSections::BarRange()
{
	using namespace Recital;
	UMainMenuWidget* HUD = Menu.Get();
	// Typed numbers are the printed ones, where a pickup is bar 0.
	const bool bLoaded = HUD && HUD->Loaded.Source == Draft.Source;
	const int32 Shift = bLoaded ? HUD->LoadedNumber - 1 : 0;
	const auto Row = [this, HUD, bLoaded, Shift](const TCHAR* Caption, int32 FScoreSection::* Bar, const TCHAR* Hint)
	{
		const int32 Value = Draft.*Bar;
		const bool bFirst = Bar == &FScoreSection::FirstBar;
		const FString Input = (bFirst ? bInvalidFirstBar : bInvalidLastBar) ? (bFirst ? InvalidFirstBarText : InvalidLastBarText)
			: Value > 0 ? FString::FromInt(Value + Shift) : FString();
		auto Here = Button(TEXT("Use playback position"), [this, HUD, Bar]()
		{
			if (auto* NM = HUD->GetGameInstance()->GetSubsystem<UNoteManagerSubsystem>())
				Draft.*Bar = HUD->LoadedCut + NM->GetBarAt(NM->TimeToBeat(FMath::Max(0., NM->GetPosition()))) + 1;
			(Bar == &FScoreSection::FirstBar ? bInvalidFirstBar : bInvalidLastBar) = false;
			SavedMessage.Reset();
			Refresh();
		});
		Here->SetEnabled(bLoaded);
		return SNew(SHorizontalBox)
			+SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)[SNew(SBox).WidthOverride(130)[Label(Caption, 15, Ivory)]]
			+SHorizontalBox::Slot().AutoWidth()[SNew(SBox).WidthOverride(130)
			[
				SNew(SEditableTextBox).Style(&TextBoxStyle()).Font(Font(15)).HintText(FText::FromString(Hint))
				.Text(FText::FromString(Input))
				.OnTextChanged_Lambda([this, Bar, Shift](const FText& Text)
				{
					const FString Typed = Text.ToString().TrimStartAndEnd();
					bool bDigits = !Typed.IsEmpty() && Typed.Len() <= 6;
					for (const TCHAR Digit : Typed) if (Digit < '0' || Digit > '9') bDigits = false;
					const int32 Number = bDigits ? FCString::Atoi(*Typed) - Shift : 0;
					(Bar == &FScoreSection::FirstBar ? bInvalidFirstBar : bInvalidLastBar) = !Typed.IsEmpty() && (!bDigits || Number < 1 || Number > 99999);
					(Bar == &FScoreSection::FirstBar ? InvalidFirstBarText : InvalidLastBarText) = Typed;
					Draft.*Bar = bDigits ? FMath::Clamp(Number, 1, 99999) : 0;
					Problem.Reset(); SavedMessage.Reset();
				})
			]]
			+SHorizontalBox::Slot().AutoWidth().Padding(12, 0, 0, 0)[Here];
	};
	return SNew(SVerticalBox)
		+SVerticalBox::Slot().AutoHeight().Padding(0, 20, 0, 12)[Row(TEXT("First bar"), &FScoreSection::FirstBar, TEXT("start"))]
		+SVerticalBox::Slot().AutoHeight()[Row(TEXT("Last bar"), &FScoreSection::LastBar, TEXT("end"))]
		+SVerticalBox::Slot().AutoHeight().Padding(0, 20, 0, 0)[Label(bLoaded && HUD->LoadedBars > 0
			? FString::Printf(TEXT("The file has bars %d to %d."), HUD->LoadedNumber, HUD->LoadedNumber + HUD->LoadedBars - 1)
			: FString(TEXT("Open the file to pick bars from the playback position.")), 13, Mist, true)];
}

void URecitalSections::Refresh()
{
	using namespace Recital;
	UMainMenuWidget* HUD = Menu.Get();
	if (!Frame || !HUD) return;
	static const FSlateRoundedBoxBrush Base(Ink, 12.f, Line, 1.f);
	static const FSlateRoundedBoxBrush Left(Panel, FVector4(11, 0, 0, 11));
	static const FSlateColorBrush Scrim(FLinearColor(.001f, .002f, .006f, .62f));
	if (bBrowsing)
	{
		const TSharedRef<SWidget> Side = LibraryFolders();
		const TSharedRef<SWidget> Browser = LibraryBrowser();
		Frame->SetContent(SNew(SBorder).BorderImage(&Scrim).Padding(20.f)
			[SNew(SScaleBox).Stretch(EStretch::ScaleToFit).StretchDirection(EStretchDirection::DownOnly)
				[SNew(SBox).WidthOverride(1540).HeightOverride(960)
					[SNew(SBorder).BorderImage(&Base).Padding(1)
						[SNew(SHorizontalBox)
							+SHorizontalBox::Slot().AutoWidth()[SNew(SBox).WidthOverride(306)[SNew(SBorder).BorderImage(&Left).Padding(20, 26)[Side]]]
							+SHorizontalBox::Slot().FillWidth(1).Padding(28, 24)[Browser]]]]]);
		return;
	}
	LibraryRows.Reset();
	LibrarySelection.Reset();
	const bool bSource = !Draft.Source.IsEmpty(), bPdf = Draft.IsPdf();

	const TSharedRef<SVerticalBox> Body = SNew(SVerticalBox);
	auto Another = Button(TEXT("Choose another file"), [HUD]() { HUD->ChooseScore(true); });
	Another->SetToolTip(Recital::Tip(FText::FromString(TEXT("Make sheets from another PDF, MIDI or MusicXML file"))));
	Body->AddSlot().AutoHeight()
	[
		SNew(SHorizontalBox)
		+SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center)[Label(bSource ? FPaths::GetBaseFilename(Draft.Source) : FString(TEXT("Sheets")), 30, Ivory)]
		+SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)[Another]
		+SHorizontalBox::Slot().AutoWidth().Padding(6, 0, 0, 0).VAlign(VAlign_Center)[Button(TEXT("Close"), [HUD]() { HUD->ShowSections(false); })]
	];
	const FString Help = !bSource ? TEXT("Choose a score to open or save.")
		: !bPdf ? TEXT("Optional: enter the bars to keep, or choose Whole score.")
		: Pages == 0 ? (bPreviewFailed ? TEXT("PDF preview unavailable.") : TEXT("Loading page previews..."))
		: Draft.FirstPage <= 0 ? TEXT("Whole score selected. To save a section instead, click its first page, then its last.")
		: bPicking ? TEXT("Now click the last page, or keep this page alone.")
		: TEXT("Drag the line on either page to trim its edges. Click a page to start over.");
	Body->AddSlot().AutoHeight().Padding(0, 6, 0, 14)[SNew(STextBlock).Font(Font(13, true))
		.ColorAndOpacity(Mist).AutoWrapText(true).Text(FText::FromString(Help))];
	Body->AddSlot().AutoHeight()[Rule()];

	if (bPdf)
		Body->AddSlot().FillHeight(1).Padding(0, 12)
		[
			SNew(SHorizontalBox)
			+SHorizontalBox::Slot().FillWidth(1)[PageGrid()]
			+SHorizontalBox::Slot().AutoWidth().Padding(20, 0, 0, 0)
			[
				SNew(SBox).WidthOverride(262)
				[
					SNew(SVerticalBox)
					+SVerticalBox::Slot().FillHeight(1).Padding(0, 0, 0, 10)[PageEnd(true)]
					+SVerticalBox::Slot().FillHeight(1)[PageEnd(false)]
				]
			]
		];
	else if (bSource) Body->AddSlot().FillHeight(1)[BarRange()];
	else Body->AddSlot().FillHeight(1)[SNullWidget::NullWidget];

	if (bSource)
	{
		Body->AddSlot().AutoHeight()[Rule()];
		Body->AddSlot().AutoHeight().Padding(0, 10, 0, 0)
		[SNew(SHorizontalBox)
			+SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center)
			[SNew(STextBlock).Font(Recital::UI(13, true)).ColorAndOpacity(Brass).Text_Lambda([this]()
			{
				return FText::FromString(ScoreRange(Draft) + TEXT("  |  Library folder: ") + FolderLabel(Draft.Folder));
			})]
			+SHorizontalBox::Slot().AutoWidth()[Button(TEXT("Whole score"), [this]() { WholeScore(); }, [this]()
			{
				return !bInvalidFirstBar && !bInvalidLastBar && Draft.FirstPage == 0 && Draft.LastPage == 0 && Draft.FirstBar == 0 && Draft.LastBar == 0;
			})]];
		Body->AddSlot().AutoHeight().Padding(0, 10, 0, 4)[TextLabel(TEXT("Score title (optional)"), 13, Ivory, true)];
		Body->AddSlot().AutoHeight()
		[SNew(SEditableTextBox).Style(&TextBoxStyle()).Font(Font(15))
			.HintText_Lambda([this]() { return FText::FromString(Draft.Describe()); })
			.Text(FText::FromString(Draft.Title))
			.OnTextChanged_Lambda([this](const FText& Text) { Draft.Title = Text.ToString(); SavedMessage.Reset(); Problem.Reset(); })
			.ClearKeyboardFocusOnCommit(true)];
		Body->AddSlot().AutoHeight().Padding(0, 6, 0, 0)
		[SNew(STextBlock).Font(Recital::UI(12)).ColorAndOpacity(Mist).AutoWrapText(true)
			.Text(FText::FromString(TEXT("Titles are saved in your library, without renaming or copying the original file. Whole score changes only the range, not the title.")))];
		Body->AddSlot().AutoHeight().Padding(0, 6, 0, 0)
		[SNew(STextBlock).Font(Recital::UI(13)).AutoWrapText(true)
			.Visibility_Lambda([this]() { return Problem.IsEmpty() && SavedMessage.IsEmpty() ? EVisibility::Collapsed : EVisibility::HitTestInvisible; })
			.ColorAndOpacity_Lambda([this]() -> FSlateColor { return Problem.IsEmpty() ? Brass : Color(TEXT("FFB9AA")); })
			.Text_Lambda([this]() { return FText::FromString(Problem.IsEmpty() ? SavedMessage : Problem); })];
		auto Open = Button(HUD->IsImporting() ? TEXT("Queue") : TEXT("Open only"), [this]() { if (ValidateDraft()) Play(Named()); });
		Open->SetToolTip(Tip(FText::FromString(TEXT("Open the shown range using this title, without saving or changing a library entry."))));
		auto SaveOnly = Button(TEXT("Save to library"), [this]() { Save(); });
		SaveOnly->SetToolTip(Tip(FText::FromString(TEXT("Save the shown title and range without opening the score. It will appear in the library immediately."))));
		auto SaveOpen = Button(HUD->IsImporting() ? TEXT("Save & queue") : TEXT("Save & open"), [this]() { SaveAndOpen(); }, {}, true);
		SaveOpen->SetToolTip(Tip(FText::FromString(TEXT("Save the title and range to the library first, then open the score. The saved reference remains if reading is cancelled or fails."))));
		Body->AddSlot().AutoHeight().Padding(0, 11, 0, 0)
		[SNew(SHorizontalBox)
			+SHorizontalBox::Slot().AutoWidth()[Button(TEXT("New entry from this file"), [this]() { NewEntry(); })]
			+SHorizontalBox::Slot().FillWidth(1)[SNew(SBox)]
			+SHorizontalBox::Slot().AutoWidth().Padding(6, 0)[Open]
			+SHorizontalBox::Slot().AutoWidth().Padding(6, 0)[SaveOnly]
			+SHorizontalBox::Slot().AutoWidth().Padding(6, 0, 0, 0)[SaveOpen]];
	}

	const TSharedRef<SWidget> Side = SNew(SVerticalBox)
		+SVerticalBox::Slot().AutoHeight()[Label(TEXT("V I S I O N"), 12, Brass, false, 110)]
		+SVerticalBox::Slot().AutoHeight().Padding(0, 8, 0, 18)[Label(Editing == INDEX_NONE ? TEXT("Import score") : TEXT("Edit saved score"), 26, Ivory)]
		+SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 16)[Rule()]
		+SVerticalBox::Slot().FillHeight(1)[Library()];
	Frame->SetContent(SNew(SBorder).BorderImage(&Scrim).Padding(24.f)
		[ SNew(SScaleBox).Stretch(EStretch::ScaleToFit).StretchDirection(EStretchDirection::DownOnly)
			[ SNew(SBox).WidthOverride(1290).HeightOverride(900)
				[ SNew(SBorder).BorderImage(&Base).Padding(1)
					[ SNew(SHorizontalBox)
						+SHorizontalBox::Slot().AutoWidth()[SNew(SBox).WidthOverride(286)[SNew(SBorder).BorderImage(&Left).Padding(22, 30)[Side]]]
						+SHorizontalBox::Slot().FillWidth(1).Padding(32, 28)[Body] ] ] ] ]);
}
