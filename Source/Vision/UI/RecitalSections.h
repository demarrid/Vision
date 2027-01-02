#pragma once

#include "CoreMinimal.h"
#include "Components/Widget.h"
#include "Parsing/PdfPreview.h"
#include "Parsing/ScoreSection.h"
#include "RecitalSections.generated.h"

class UMainMenuWidget;
class UTexture2D;

/**
 * Marks off part of a score as a virtual sheet, and lists the sheets made so far.
 * A PDF is marked on pictures of its pages, a MIDI or MusicXML file by bar number.
 */
UCLASS()
class URecitalSections : public UWidget
{
	GENERATED_BODY()

public:
	TWeakObjectPtr<UMainMenuWidget> Menu;

	/** Browse the score library without opening or editing a file. */
	void Browse();
	/** Mark sections of this file, starting from the given one. */
	void Edit(const FScoreSection& Section);
	void Refresh();
	void PickPage(int32 Page);
	void SaveAndOpen();
	virtual void ReleaseSlateResources(bool bReleaseChildren) override;


protected:
	virtual TSharedRef<SWidget> RebuildWidget() override;

private:
	void OpenPdf();
	void ClosePdf();
	void EnlargeEnds();
	/** Bring the first marked page into view the next time the grid is built. */
	bool bReveal = false;
	bool Save();
	bool ValidateDraft();
	void WholeScore();
	void NewEntry();
	void Play(const FScoreSection& Section);
	FScoreSection Named() const;
	/** Full-size library browser; the section editor has its own smaller sibling list. */
	TSharedRef<SWidget> Library();
	TSharedRef<SWidget> LibraryFolders();
	TSharedRef<SWidget> LibraryBrowser();
	void RefreshLibraryRows();
	void RefreshLibrarySelection();
	void SelectLibraryScope(int32 Scope, const FString& Folder = FString());
	void AddLibraryFolder();
	void RenameLibraryFolder();
	void RemoveLibraryFolder();
	void MoveSelectedSheet(const FString& Folder);
	void RemoveSelectedSheet();
	bool SaveLibrary(const TArray<FScoreSection>& Next, const TArray<FString>& NextFolders);
	bool InLibraryScope(const FScoreSection& Sheet) const;
	FString TargetLibraryFolder() const;
	FString FolderLabel(const FString& Folder) const;
	TSharedRef<SWidget> PageGrid();
	TSharedRef<SWidget> PageEnd(bool bStart);
	TSharedRef<SWidget> BarRange();
	const FSlateBrush* Picture(int32 Page) const;

	TArray<FScoreSection> Sheets;
	TArray<FString> Folders;
	bool bBrowsing = true, bNewestFirst = true;
	/** Scope: 0 all, 1 unfiled, 2 a folder and its descendants. */
	int32 LibraryScope = 0, LibraryFilter = 0, LibrarySelected = INDEX_NONE, LibraryCount = 0;
	FString CurrentFolder, SearchText, NewFolderText;
	TSharedPtr<class SBox> LibraryRows;
	TSharedPtr<class SBox> LibrarySelection;
	FScoreSection Draft;
	/** The first page is picked and the last is not. */
	bool bPicking = false, bPreviewFailed = false;
	bool bInvalidFirstBar = false, bInvalidLastBar = false;
	FString InvalidFirstBarText, InvalidLastBarText;
	int32 Pages = 0;
	/** The sheet that Save replaces, or none for a new one, and one waiting for a second click on Delete. */
	int32 Editing = INDEX_NONE, Doomed = INDEX_NONE;
	FString Problem, SavedMessage;

	TSharedPtr<FPdfPreview, ESPMode::ThreadSafe> Preview;
	FString PreviewPath;
	UPROPERTY(Transient) TArray<TObjectPtr<UTexture2D>> Textures;
	TArray<TSharedPtr<FSlateBrush>> Small;
	TMap<int32, TSharedPtr<FSlateBrush>> Large;

	TSharedPtr<class SBox> Frame;
	TSharedPtr<class SScrollBox> Scroll;
};
