#pragma once
// From written notes to keys going down: small notes, signs for ornaments, and the same key struck again.
// All performers use this, so that none of them loses a written note. The policy is in docs/playing-notes.md.
#include "Performance/ScorePerformer.h"

#include <functional>
#include <utility>

namespace Performer
{
/** Strokes of a sign closer together than this are not playable, and a note too short for them is struck once. */
constexpr double FastestStroke = .03;

/** What one hand can do over eight strokes in a row, in strokes a second: single notes, and octaves or chords. Measured, see docs/playing-notes.md. */
constexpr double FastestRun = 18., FastestChords = 11.;
/**
 * The tempo map in order, slower for the beats where a hand of a keyboard part would have to play faster than that. A cadenza
 * is written to be free, and a reading of a page can put a passage into too little time. The beats themselves do not move.
 */
std::vector<FTempo> Playable(const FScore& Score);

struct FStroke
{
	double On = 0, Off = 0;
	int Pitch = 60;
	float Level = 4;
	int Channel = 0, Note = -1, Event = 0;
	double Slot = 0;             // when it would sound without expression
	double Beat = -1;            // of the written note when this is its plain attack. Small notes and later strokes have none
};

/** Small notes before one main note, from first to last. Notes of a small chord share a place. */
struct FGraceGroup
{
	int Part = 0, Voice = 1, Hand = 0;
	double Beat = 0;
	bool bShared = false;                      // one row for both hands
	std::vector<std::vector<int>> Places;      // indices into the notes given to GroupGraces
	int Many() const { return int(Places.size()); }
};
struct FGraceNote { int Part, Voice, Hand, Order, Bar; double Beat; bool bShared = false; };
std::vector<FGraceGroup> GroupGraces(const std::vector<FGraceNote>& Graces);

/** What is known about the place where small notes stand. Seconds, or beats in Straight. */
struct FGraceRoom
{
	double Usual = .072;         // from one small note to the next
	double Before = .5;          // since the attack before the beat, in the same voice
	double After = .5;           // until the attack that follows the main note
	double Late = 0;             // share of the small notes that falls on the beat
	double Previous = -1, Following = -1;      // time the score says to take from the note before and from the main note
	double Lean = 0;             // a long appoggiatura takes this much of its main note
};
struct FGraceTiming
{
	double First = 0;            // of the first small note, relative to the beat
	double Each = .072;
	double Main = 0;             // the main note, relative to the beat
};
FGraceTiming FitGraces(const FGraceRoom& Room, int Many);
/** Moves small notes behind Least, where the note before them has really sounded, and lets the main note wait a little longer if they need it. */
void HoldBack(FGraceTiming& Timing, double Least, double After, int Many);

/** This many small notes in a row are a passage of their own, not an ornament of the next note. */
constexpr int LongRun = 8;
/** Seconds from one note of such a row to the next, at most. Pianists take the free runs of Mazeppa's cadenza at 9 to 13 notes a second. */
constexpr double SlowestRow = .14;
/**
 * The beat where a long row of small notes begins, or -1 for a short one. It stays inside its bar, after the last note of its
 * hand and after a row before it. bTight lets it begin while that note is still held.
 */
double RunStart(const FScore& Score, const std::vector<FGraceGroup>& All, const FGraceGroup& Run, bool bTight = false);

/** The length of a long appoggiatura in beats, or 0 if these notes are not one. */
double LongAppoggiatura(const FNote& Small, const FNote& Main);

/** Numbers small notes from the main note backward. Notes stand in the order of the source, and GraceOrder counts up from 1 there, chords sharing a number. */
void NumberGraces(std::vector<FNote>& Notes);
/**
 * Finds rows of small notes that pass from hand to hand, and numbers them through both staves. X is where each note is printed, or
 * less than 0 where that is unknown. Small notes of two hands that stand above each other are two rows and stay as they are.
 * Call it before NumberGraces.
 */
void ShareGraces(std::vector<FNote>& Notes, const std::vector<double>& X);

struct FSign { double On, Off; int Pitch; int Index, Count; };      // strokes of an ornament. Index 0 is the attack of the note
/**
 * The strokes of a trill, mordent or turn that has too little room for its usual speed. Empty if they cannot be played even then.
 * Above and Below are the neighbours of the key.
 */
std::vector<FSign> Squeeze(const FNote& Note, double On, double Room, int Above, int Below);
/** How many times a note with tremolo strokes is struck. Up to sixteenths the strokes are counted. Faster ones may be thinned out. */
int TremoloCount(int Strokes, double Beats, double SecondsPerBeat);

/**
 * Lets a key come up before it is struck again. Sorts by time and joins only notes that are written at the same moment on
 * the same key, each listed in Same as (silent, sounding). Every other stroke keeps its own attack.
 */
std::vector<FStroke> Separate(std::vector<FStroke> Strokes, const std::function<double(const FStroke&, double)>& Air, bool bPlayed, std::vector<std::pair<int, int>>* Same);
}
