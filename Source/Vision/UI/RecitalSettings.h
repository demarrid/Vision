#pragma once

#include "CoreMinimal.h"
#include "Components/Widget.h"
#include "RecitalSettings.generated.h"

class UMainMenuWidget;

UCLASS()
class URecitalSettings : public UWidget
{
	GENERATED_BODY()

public:
	TWeakObjectPtr<UMainMenuWidget> Menu;
	/** 0 piano roll, 1 sheet music, 2 playback, 3 cinematic, 4 presets, 5 keyboard, 6 light, 7 hands and takes, 8 shortcuts, 9 updates and extras. Opens on Playback. */
	int32 Page = 2;
	void Refresh();
	virtual void ReleaseSlateResources(bool bReleaseChildren) override;

protected:
	virtual TSharedRef<SWidget> RebuildWidget() override;

private:
	TSharedPtr<class SBox> Frame;
	UPROPERTY(Transient) TArray<FSlateBrush> Previews;
	FString Draft;
	FString PdfStatus;
	bool bExporting = false, bLetter = false, bPdfNumbers = true;
	void ExportSheetPDF(class UNoteManagerSubsystem* NM, bool bAnnotated);
	int32 PendingDelete = -1;
	/** The preset whose name is being edited, and the name as typed. */
	int32 Renaming = -1;
	FString NewName;
	bool bRestore = false;
	TSharedPtr<class SScrollBox> PageScroll;
	TMap<int32, float> PageOffsets;
	int32 ShownPage = -1;
	TSharedRef<SWidget> PresetBrowser(class UNoteManagerSubsystem* NM);
	void SavePreset(class UNoteManagerSubsystem* NM);
	/** The page "Updates & extras", in RecitalRelease.cpp. */
	TSharedRef<SWidget> ReleasePage(class UNoteManagerSubsystem* NM);
	FString PendingRemoval;
	FString ImportStatus;
};
