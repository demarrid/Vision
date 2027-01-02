#pragma once

#include "CoreMinimal.h"
#include "Blueprint/UserWidget.h"
#include "Notation/Engraver.h"
#include "Notation/Harmony.h"
#include "SheetMusicWidget.generated.h"

class UNoteManagerSubsystem;

/**
 * The sheet music strip under the transport and the cinematic overlay share a notation
 * layout and turn to the next page as playback progresses.
 *
 * A line can cross the page at the current beat. Notes are printed from the start, wait
 * faded until they are played, or appear at that moment. Clicking the page moves playback there.
 *
 * NativePaint draws straight into Slate with the Bravura music font.
 */
UCLASS()
class VISION_API USheetMusicWidget : public UUserWidget
{
	GENERATED_BODY()

public:
	virtual bool Initialize() override;
	static constexpr float PanelHeight = 258.f;
	static float StripHeight(const UNoteManagerSubsystem& Notes, float ViewportHeight);
	FString Title;
	void UpdateScene(const UNoteManagerSubsystem& Notes);
	UPROPERTY(Transient) FSlateBrush Film;
	bool bShowFilm = false;
	float FilmAspect = 16.f / 9.f;
	/** Turn pages and bring in rooms softly. Off for pictures of single moments. */
	bool bMotion = false;

	/** For checks against print: one line of music, black on white, with every note shown and no cursor. */
	struct FPrintView { int32 System = -1; float Space = 20.f; bool bSourceLines = true; };
	FPrintView Print;
	/** Lines of the page as last drawn. */
	const std::vector<Engraver::FSystem>& GetSystems() const { return Systems; }
	/** Where the zero height of a line of music sits in a strip this tall, and its left edge, in pixels. */
	float RowSpace(const Engraver::FSystem& System, float Width, float Inset) const;
	float TopOf(const Engraver::FSystem& System, float Height, float Unit) const;
	float LeftEdge() const;

protected:
	virtual int32 NativePaint(const FPaintArgs& Args,
		const FGeometry& AllottedGeometry,
		const FSlateRect& MyCullingRect,
		FSlateWindowElementList& OutDrawElements,
		int32 LayerId,
		const FWidgetStyle& InWidgetStyle,
		bool bParentEnabled) const override;
	virtual FReply NativeOnMouseButtonDown(const FGeometry& Geometry, const FPointerEvent& Event) override;
	/** Where a click would move playback, drawn as a faint line under the mouse. */
	virtual FReply NativeOnMouseMove(const FGeometry& Geometry, const FPointerEvent& Event) override;
	virtual void NativeOnMouseLeave(const FPointerEvent& Event) override;

private:
	UPROPERTY(Transient) FSlateBrush Backdrop;
	TSharedPtr<struct FRecitalScene> Scene;
	int32 SceneIndex = 0;
	/** Whole and in its own colours, or filling the view with the given light behind a score. */
	int32 PaintScene(const UNoteManagerSubsystem& Notes, const FGeometry& Geometry,
		FSlateWindowElementList& Out, int32 Layer, float Alpha, float Light = 1.f, bool bFill = false) const;
	double SceneSince = 0.;
	/** A round spot of light that thins out toward its edge. Stretched along a line it keeps its ends. */
	UPROPERTY(Transient) FSlateBrush Spot;
	UPROPERTY(Transient) FSlateBrush Beam;
	mutable int32 ShownPage = -1;
	mutable double PageSince = 0.;
	UNoteManagerSubsystem* GetNoteManager() const;
	/** Engrave again after a new piece or a change of size. */
	void Refresh(const UNoteManagerSubsystem& Notes, const FVector2f& Size) const;
	const Engraver::FSystem* SystemAt(double Beat) const;

	int32 PageIndex(const UNoteManagerSubsystem& Notes, int32 Rows) const;
	int32 DrawSystem(const UNoteManagerSubsystem& Notes, const Engraver::FSystem& System,
		const FGeometry& Geometry, FSlateWindowElementList& Out, int32 Layer, float Offset, float Inset, float RowHeight, float Alpha) const;
	mutable std::vector<Engraver::FSystem> Systems;
	mutable int32 Revision = -1;
	mutable int32 LaidOutAnalysis = -1;
	mutable int32 LaidOutMeasures = -1;
	/** What the music does, worked out once a piece. */
	mutable TSharedPtr<Harmony::FAnalysis> Analysis;
	mutable FVector2f LaidOutSize = FVector2f::ZeroVector;
	/** Pixels between two staff lines. */
	mutable float Space = 10.f;
	/** The mouse over the sheet, or below zero. */
	float HoverX = -1.f, HoverY = -1.f;
	/** The tooltip that says a click seeks stays until the first click. */
	bool bSeekExplained = false;
};
