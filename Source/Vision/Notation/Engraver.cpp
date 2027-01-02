#include "Notation/Engraver.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <set>
#include <string>
#include <tuple>

namespace Engraver
{
using Performer::FBar;
using Performer::FScore;
using Performer::FSheetNote;
using Performer::FSheetSign;

namespace
{
constexpr double Eps = .01;
constexpr float HeadWidth = 1.18f, StemWidth = .13f, BeamWidth = .5f, BeamStep = .75f, Small = .65f;

double Nominal(int Type, int Dots) { return 4. / (1 << Type) * (2 - 1. / (1 << Dots)); }

/** Fills in the note value for a length. True when it is exact. */
bool ValueOf(double Length, FSheetNote& Note)
{
	Note.Actual = Note.Normal = 1;
	for (int Dots = 0; Dots < 3; ++Dots)
		for (int Type = 0; Type < 7; ++Type)
			if (std::abs(Nominal(Type, Dots) - Length) < Eps / 2) { Note.Type = Type; Note.Dots = Dots; return true; }
	static const int Ratios[][2] = {{3, 2}, {5, 4}, {7, 4}};
	for (const auto& Ratio : Ratios)
		for (int Type = 1; Type < 6; ++Type)
			if (std::abs(Nominal(Type, 0) * Ratio[1] / Ratio[0] - Length) < Eps / 2)
			{
				Note.Type = Type; Note.Dots = 0; Note.Actual = Ratio[0]; Note.Normal = Ratio[1];
				return true;
			}
	Note.Dots = 0;
	Note.Type = 6;
	for (int Type = 6; Type >= 0; --Type) if (Nominal(Type, 0) <= Length + Eps) Note.Type = Type;
	return false;
}

/** Sharps or flats the key puts on a step, where 0 is C. */
int KeyAlter(int Step, int Fifths)
{
	static const int Order[7] = {1, 3, 5, 0, 2, 4, 6};    // place of each step in F C G D A E B
	if (Fifths > 0) return Order[Step] < Fifths ? 1 : 0;
	return 6 - Order[Step] < -Fifths ? -1 : 0;
}

void Spell(FSheetNote& Note, int Fifths)
{
	// Pick the name closest to the key on the line of fifths, C = 0.
	const int Class = ((Note.Pitch % 12) + 12) % 12;
	int Fifth = (Class * 7) % 12;
	while (Fifth > Fifths + 7) Fifth -= 12;
	while (Fifth < Fifths - 4) Fifth += 12;
	static const int Steps[7] = {3, 0, 4, 1, 5, 2, 6};    // F C G D A E B
	static const int Natural[7] = {0, 2, 4, 5, 7, 9, 11};
	const int Place = Fifth + 1;
	Note.Step = Steps[((Place % 7) + 7) % 7];
	Note.Alter = int(std::floor(Place / 7.));
	Note.Octave = (Note.Pitch - Note.Alter - Natural[Note.Step]) / 12 - 1;
}

struct FChord
{
	double Beat = 0, Length = 0;
	int Staff = 0, Voice = 0, Bar = 0;
	std::vector<int> Heads;               // sheet notes from low to high
	std::vector<int> Offsets;             // half spaces above the middle line, as printed
	bool bRest = false, bGrace = false, bWholeBar = false;
	int GraceOrder = 0;
	int Type = 2, Dots = 0, Actual = 1, Normal = 1;
	int Forced = 0;                       // stem direction when voices share the staff
	double Above = 0;                     // how much higher it lies than what the other voices play meanwhile
	bool bUp = true, bBeamed = false;
	int Group = -1;                       // notes of a bar under one beam share a number
	int RollNumber = 0;
	bool bSix = false;                    // even six-note division on one staff
	bool bCrosses = false;                // its beam holds notes of both staves
	int Octave = 0;                       // 1 printed an octave low under 8va, -1 for 8vb
	float X = 0, Shift = 0, StemEnd = 0;
	std::vector<int> Marks;               // accidental per head, 9 is none
	std::vector<float> MarkX;
	float Left = 0, Right = 0;            // room around the head column
	// As the source prints it
	int Stem = 0, Beam = -1, BeamLeft = 0, BeamRight = 0, Tremolo = 0, Shake = 0, Side = 0, Tuplet = 0, Order = 0;
	uint32_t Signs = 0;
	bool bSlash = false;
	float Middle = 0, Place = 0;          // the middle line of its staff, and how far a rest is moved
	float Top = 0, Bottom = 0;            // reach of its ink with everything attached

	float Scale() const { return bGrace ? Small : 1.f; }
	bool HasStem() const { return !bRest && (Type > 0 || bGrace); }
};

float YOf(const FChord& Chord, int Offset) { return Chord.Middle - Offset * .5f; }

struct FMidClef { double Beat; int Staff, Clef; };

struct FBarPlan
{
	std::vector<FChord> Chords;
	std::vector<double> Beats;
	std::vector<float> Left, Right;       // room needed beside each column
	std::vector<float> ClefRoom;          // the part of it that a change of clef takes
	std::vector<FMidClef> Clefs;          // that change inside the bar
	int Clef[2] = {0, 1};                 // at its start: 0 treble, 1 bass, 2 alto, 3 tenor
	bool bNewClef = false, bNewKey = false, bNewTime = false;
	int OldFifths = 0;
	float Head = 0, Natural = 0, Tail = 0;
};

uint32_t AccidentalGlyph(int Alter)
{
	switch (Alter)
	{
	case -2: return 0xE264;
	case -1: return 0xE260;
	case 1: return 0xE262;
	case 2: return 0xE263;
	default: return 0xE261;
	}
}

float KeyWidth(int Fifths) { return Fifths ? std::abs(Fifths) * 1.f + .8f : 0.f; }

/** How many figures a time signature has, and its numerator. */
int Numerator(const FBar& Bar) { return std::max(1, int(std::lround((Bar.Meter > 0 ? Bar.Meter : Bar.Length) * Bar.BeatType / 4))); }

double BeamUnit(const FBar& Bar)
{
	const int N = Numerator(Bar);
	return Bar.BeatType >= 8 && N % 3 == 0 ? 12. / Bar.BeatType : 1.;
}

/** Ink of a glyph around its origin in staff spaces: left, right, above, below. */
struct FBounds { float Left, Right, Up, Down; };
FBounds BoundsOf(uint32_t Code)
{
	switch (Code)
	{
	case 0xE050: return {0, 2.68f, 4.39f, 2.63f};
	case 0xE062: return {0, 2.74f, 1.05f, 2.54f};
	case 0xE05C: return {0, 2.8f, 2.02f, 2.02f};
	case 0xE047: return {0, 2.2f, 3.04f, .11f};
	case 0xE048: return {0, 3.82f, 3.59f, .63f};
	case 0xE0A2: return {0, 1.69f, .5f, .5f};
	case 0xE0A3: case 0xE0A4: return {0, 1.18f, .5f, .5f};
	case 0xE1E7: return {0, .4f, .2f, .2f};
	case 0xE260: case 0xE264: return {0, .95f, 1.75f, .7f};
	case 0xE261: return {0, .67f, 1.36f, 1.34f};
	case 0xE262: return {0, 1.f, 1.4f, 1.39f};
	case 0xE263: return {0, 1.f, .5f, .5f};
	case 0xE4A0: return {0, 1.36f, .98f, 0};
	case 0xE4A1: return {0, 1.36f, 0, .98f};
	case 0xE4A2: return {0, .34f, .34f, 0};
	case 0xE4A3: return {0, .34f, 0, .34f};
	case 0xE4A4: return {0, 1.35f, .19f, 0};
	case 0xE4A5: return {0, 1.35f, 0, .19f};
	case 0xE4A8: return {0, .36f, 1.16f, 0};
	case 0xE4A9: return {0, .36f, 0, 1.16f};
	case 0xE4AC: return {0, .94f, 1.01f, 0};
	case 0xE4AD: return {0, .94f, 0, 1.02f};
	case 0xE4C0: return {0, 2.42f, 1.32f, 0};
	case 0xE4C1: return {0, 2.42f, 0, 1.33f};
	case 0xE566: return {0, 2.08f, 1.56f, .04f};
	case 0xE567: case 0xE568: return {0, 1.84f, .87f, 0};
	case 0xE56C: return {0, 2.9f, .98f, 0};
	case 0xE56D: return {0, 2.92f, 1.28f, .29f};
	case 0xE650: return {0, 4.08f, 2.22f, .03f};
	case 0xE655: return {0, 1.8f, 1.8f, 0};
	case 0xE511: return {0, 3.54f, 1.85f, .04f};
	case 0xE510: return {0, 1.54f, 1.85f, .04f};
	case 0xE51C: return {0, 3.18f, 1.85f, .04f};
	case 0xE514: return {0, 2.67f, 1.84f, .04f};
	case 0xE515: return {0, 5.26f, 1.84f, .04f};
	case 0xE51D: return {0, 4.92f, 1.84f, .04f};
	case 0xE4E3: return {0, 1.13f, .03f, .54f};
	case 0xE4E4: return {0, 1.13f, .57f, .01f};
	case 0xE4E5: return {0, 1.08f, 1.5f, 1.5f};
	default: break;
	}
	if (Code >= 0xE4E6 && Code <= 0xE4E9) return {0, 1.4f, .8f + (Code - 0xE4E6) * .5f, 1.f + (Code - 0xE4E6) * .5f};
	if (Code >= 0xE240 && Code <= 0xE247) return Code % 2 == 0 ? FBounds{0, 1.1f, 0, 3.2f} : FBounds{0, 1.1f, 3.2f, 0};
	if (Code >= 0xE880 && Code <= 0xE889) return {0, 1.3f, 1.5f, 0};
	if (Code >= 0xE220 && Code <= 0xE224) return {-.6f, .6f, .37f * (Code - 0xE21F), .37f * (Code - 0xE21F)};
	if (Code >= 0xE520 && Code <= 0xE54F) return {0, 1.4f, 1.78f, .61f};
	return {0, 1, .5f, .5f};
}

/** A dynamic sign as glyphs of the music font, with the width of each. */
std::vector<std::pair<uint32_t, float>> DynamicGlyphs(const std::string& Text)
{
	static const std::map<std::string, std::pair<uint32_t, float>> Whole = {
		{"p", {0xE520, 1.46f}}, {"m", {0xE521, 1.75f}}, {"f", {0xE522, 1.46f}}, {"r", {0xE523, 1.11f}}, {"s", {0xE524, .92f}}, {"z", {0xE525, .98f}},
		{"pp", {0xE52B, 2.91f}}, {"mp", {0xE52C, 3.3f}}, {"mf", {0xE52D, 3.19f}}, {"pf", {0xE52E, 3.08f}}, {"ff", {0xE52F, 2.44f}},
		{"fff", {0xE530, 3.32f}}, {"ffff", {0xE531, 4.28f}}, {"fp", {0xE534, 2.48f}}, {"sf", {0xE536, 2.42f}}, {"sfp", {0xE537, 3.38f}},
		{"sfz", {0xE539, 2.93f}}, {"sffz", {0xE53B, 3.86f}}, {"rf", {0xE53C, 2.5f}}, {"rfz", {0xE53D, 2.98f}}};
	const auto Known = Whole.find(Text);
	if (Known != Whole.end()) return {Known->second};
	std::vector<std::pair<uint32_t, float>> Out;
	for (char Letter : Text)
	{
		const auto One = Whole.find(std::string(1, Letter));
		if (One == Whole.end()) return {};
		Out.push_back(One->second);
	}
	return Out;
}

/** The highest and lowest ink over every part of a line of music, one for each staff. */
struct FSkyline
{
	static constexpr float Step = .25f;
	std::vector<float> Up, Down;

	void Reset(float Width, float Top, float Bottom)
	{
		Up.assign(size_t(std::max(1.f, Width / Step)) + 8, Top);
		Down.assign(Up.size(), Bottom);
	}
	size_t At(float X) const { return size_t(std::max(0.f, std::min(float(Up.size() - 1), X / Step))); }
	void Add(float X0, float X1, float Top, float Bottom)
	{
		for (size_t i = At(std::min(X0, X1)); i <= At(std::max(X0, X1)); ++i) { Up[i] = std::min(Up[i], Top); Down[i] = std::max(Down[i], Bottom); }
	}
	float Highest(float X0, float X1) const { float Y = 1e6f; for (size_t i = At(X0); i <= At(X1); ++i) Y = std::min(Y, Up[i]); return Y; }
	float Lowest(float X0, float X1) const { float Y = -1e6f; for (size_t i = At(X0); i <= At(X1); ++i) Y = std::max(Y, Down[i]); return Y; }
};

/** Height of a slur or tie over the line between its ends, as a share of its lift, and the place along it. */
float ArcRise(float T) { return 3 * T * (1 - T); }
float ArcPlace(float T) { return 3 * T * (1 - T) * (SlurLean * (1 - T) + (1 - SlurLean) * T) + T * T * T; }

class FEngraver
{
	const FScore& Score;
	const std::vector<FSheetNote>& Notes;
	const std::vector<FBar>& Bars;
	const FSetting& Setting;
	const bool bPage;                     // the source's own clefs, stems, beams and numbers are kept
	const bool bPrintedMeter;             // engraved bar widths carry explicit signs; hidden timing lengths are not signs
	struct FTuplet
	{
		std::vector<FChord*> Set;         // in time order, rests included
		double Start = 0, End = 0;
		int Number = 3, Type = 0;
		bool bInner = false;              // inside a wider tuplet
		bool bEven = false;               // equal notes that one beam holds together, and nothing else
		bool bShort = false;              // equal notes with flags or beams
		bool bClear = false;              // the beams show where it begins and ends
		bool bWhole = true;               // from one plain division to the next
		bool bShown = true;
	};
	std::vector<std::vector<FTuplet>> Tuplets;                   // of every bar
	std::vector<FBarPlan> Plans;
	std::vector<std::pair<FChord*, int>> Places;                 // chord and head of every sheet note
	struct FTie { FChord* A; int Head; FChord* B; int Other; };
	std::vector<FTie> Ties;

	FSkyline Sky[2];
	int On = -1;                          // the staff that is being drawn, -1 leaves the skyline alone
	float Drop = 0;                       // extra room between the staves of this line
	std::vector<float> BarX, BarEnd;      // bar lines of the line of music being drawn, from its first bar

public:
	FEngraver(const FScore& InScore, const FSetting& InSetting)
		: Score(InScore), Notes(InScore.Sheet), Bars(InScore.Bars), Setting(InSetting), bPage(InScore.bPage),
		  bPrintedMeter(InScore.bPage || std::any_of(InScore.Bars.begin(), InScore.Bars.end(), [](const FBar& B) { return B.Width > 0.f; })), Tuplets(InScore.Bars.size()), Plans(InScore.Bars.size())
	{
	}

	std::vector<FSystem> Run(float Width)
	{
		std::vector<FSystem> Out;
		if (Bars.empty()) return Out;
		Collect();
		for (size_t b = 0; b < Bars.size(); ++b) JoinVoices(Plans[b]);
		if (bPage) MendBeams();
		if (bPage) SourceClefs();
		else ChooseClefs();
		for (size_t b = 0; b < Bars.size(); ++b) { Prepare(int(b)); Tuplets[b] = FindTuplets(Plans[b], Bars[b]); }
		FindTies();
		const int Count = int(Bars.size());
		for (int First = 0; First < Count;)
		{
			float Used = Opening(First);
			int Last = First;
			while (Last < Count)
			{
				if (Setting.bSourceLines && Last > First && Bars[Last].bSystem) break;
				if (!Setting.bSourceLines && Setting.MaxBars > 0 && Last - First >= Setting.MaxBars) break;
				const float Need = Plans[Last].Natural + (Last > First ? Plans[Last].Head : 0);
				if (!Setting.bSourceLines && Last > First && Used + Need + Caution(Last + 1) > Width - .5f) break;
				Used += Need;
				++Last;
			}
			Out.push_back(Draw(First, Last, Width));
			First = Last;
		}
		return Out;
	}

private:
	float MiddleOf(int Staff) const { return Staff ? BassMiddle + Drop : TrebleMiddle; }

	int BarOf(double Beat) const
	{
		auto It = std::upper_bound(Bars.begin(), Bars.end(), Beat + Eps, [](double B, const FBar& X) { return B < X.Beat; });
		return std::max(0, int(It - Bars.begin()) - 1);
	}

	void Collect()
	{
		// Notes of one voice at one moment form a chord.
		std::map<std::pair<int, long long>, std::vector<size_t>> Found;
		for (size_t i = 0; i < Notes.size(); ++i)
		{
			const FSheetNote& Note = Notes[i];
			const int Bar = Note.Bar >= 0 && Note.Bar < int(Bars.size()) ? Note.Bar : BarOf(Note.Beat);
			auto& Chords = Plans[Bar].Chords;
			FChord* Same = nullptr;
			const auto Key = std::make_pair(Bar * 2 + Note.Staff, (long long)(Note.Voice) * 1000000 + std::llround((Note.Beat - Bars[Bar].Beat) * 960));
			const bool bJoins = !Note.bRest && (!Note.bGrace || Note.Order > 0);
			if (bJoins)
				for (size_t k : Found[Key])
				{
					const FChord& Chord = Chords[k];
					if (!Chord.bRest && Chord.bGrace == Note.bGrace && (Note.bGrace ? Chord.Order == Note.Order : std::abs(Chord.Length - Note.Length) < Eps)) Same = &Chords[k];
				}
			if (!Same)
			{
				FChord Chord;
				Chord.Beat = Note.Beat; Chord.Length = Note.Length;
				Chord.Staff = Note.Staff; Chord.Voice = Note.Voice; Chord.Bar = Bar;
				Chord.bRest = Note.bRest; Chord.bGrace = Note.bGrace; Chord.bWholeBar = Note.bWholeBar;
				FSheetNote Value = Note;
				if (Value.Type < 0 && !Note.bGrace) ValueOf(Note.Length, Value);
				Chord.Type = std::min(6, Value.Type < 0 ? 3 : Value.Type);
				Chord.Dots = std::min(3, Value.Dots); Chord.Actual = Value.Actual; Chord.Normal = Value.Normal;
				Chord.Order = Note.Order; Chord.Stem = Note.Stem; Chord.Shake = Note.Shake; Chord.Place = Note.Place;
				if (Chord.Shake) Chord.Actual = Chord.Normal = 1;
				if (bJoins) Found[Key].push_back(Chords.size());
				Chords.push_back(Chord);
				Same = &Chords.back();
			}
			Same->Heads.push_back(int(i));
			Same->Signs |= Note.Marks;
			if (Note.RollNumber) Same->RollNumber = Note.RollNumber;
			Same->Tuplet |= Note.Tuplet;
			Same->bSlash |= Note.bSlash;
			Same->Tremolo = std::max(Same->Tremolo, Note.Tremolo);
			if (Note.MarksAbove) Same->Side = Note.MarksAbove;
			if (Note.Beam >= 0) { Same->Beam = Note.Beam; Same->BeamLeft = Note.BeamLeft; Same->BeamRight = Note.BeamRight; }
		}
		for (size_t b = 0; b < Plans.size(); ++b)
		{
			auto& Chords = Plans[b].Chords;
			std::stable_sort(Chords.begin(), Chords.end(), [](const FChord& A, const FChord& B) { return A.Beat < B.Beat - 1e-4; });
			// Nothing to play on a staff is still written, unless the page leaves the staff empty.
			for (int Staff = 0; Staff < 2; ++Staff)
				if (!(Bars[b].Blank >> Staff & 1) && std::none_of(Chords.begin(), Chords.end(), [=](const FChord& C) { return C.Staff == Staff; }))
				{
					FChord Rest;
					Rest.Beat = Bars[b].Beat; Rest.Length = Bars[b].Length; Rest.Staff = Staff; Rest.Bar = int(b);
					Rest.bRest = Rest.bWholeBar = true;
					Chords.push_back(Rest);
				}
			// Grace notes count down to the note they lead to.
			std::map<std::pair<int, long long>, int> Order;
			for (size_t k = Chords.size(); k-- > 0;)
				if (Chords[k].bGrace) Chords[k].GraceOrder = ++Order[{Chords[k].Staff, std::llround(Chords[k].Beat * 960)}];
		}
		Places.assign(Notes.size(), {nullptr, 0});
	}

	static int Diatonic(const FSheetNote& Note) { return Note.Octave * 7 + Note.Step; }
	/** The note on the middle line. C4 is 28. */
	static int Centre(int Clef) { static const int Notes[] = {34, 22, 28, 26}; return Notes[std::max(0, std::min(Clef, 3))]; }

	void SourceClefs()
	{
		int Now[2] = {0, 1};
		size_t Next = 0;
		const auto& Clefs = Score.SheetClefs;
		for (size_t b = 0; b < Plans.size(); ++b)
		{
			const double End = Bars[b].Beat + Bars[b].Length;
			FBarPlan& Plan = Plans[b];
			const int Before[2] = {Now[0], Now[1]};
			for (; Next < Clefs.size() && Clefs[Next].Beat < Bars[b].Beat + Eps; ++Next) Now[Clefs[Next].Staff] = Clefs[Next].Clef;
			for (int Staff = 0; Staff < 2; ++Staff) { Plan.Clef[Staff] = Now[Staff]; Plan.bNewClef |= b > 0 && Now[Staff] != Before[Staff]; }
			for (; Next < Clefs.size() && Clefs[Next].Beat < End - Eps; ++Next)
			{
				if (Now[Clefs[Next].Staff] == Clefs[Next].Clef) continue;
				Now[Clefs[Next].Staff] = Clefs[Next].Clef;
				Plan.Clefs.push_back({Clefs[Next].Beat, Clefs[Next].Staff, Clefs[Next].Clef});
			}
		}
	}

	static int ClefAt(const FBarPlan& Plan, int Staff, double Beat)
	{
		int Clef = Plan.Clef[Staff];
		for (const FMidClef& Change : Plan.Clefs) if (Change.Staff == Staff && Change.Beat < Beat + Eps) Clef = Change.Clef;
		return Clef;
	}

	void ChooseClefs()
	{
		for (int Staff = 0; Staff < 2; ++Staff)
		{
			int Clef = Staff;
			for (size_t b = 0; b < Plans.size(); ++b)
			{
				double Sum = 0; int Count = 0, Low = 999, High = -999;
				for (const FChord& Chord : Plans[b].Chords)
				{
					if (Chord.Staff != Staff || Chord.bRest) continue;
					for (int Head : Chord.Heads)
					{
						const int D = Diatonic(Notes[Head]);
						Sum += D; ++Count; Low = std::min(Low, D); High = std::max(High, D);
					}
				}
				// Leave the usual clef only for music that sits well outside it.
				if (Count)
				{
					const double Mean = Sum / Count;
					if (Staff == 1) Clef = Clef == 1 ? (Mean > 31 && Low >= 27 ? 0 : 1) : (Mean < 29.5 || Low < 24 ? 1 : 0);
					else Clef = Clef == 0 ? (Mean < 25 && High <= 29 ? 1 : 0) : (Mean > 27 || High > 32 ? 0 : 1);
				}
				Plans[b].Clef[Staff] = Clef;
				if (b && Plans[b - 1].Clef[Staff] != Clef) Plans[b].bNewClef = true;
			}
		}
	}

	static bool IsShort(const FChord& C) { return !C.bRest && !C.bGrace && !C.bWholeBar && !C.Shake && C.Type >= 3; }
	static bool Follows(const FChord& A, const FChord& B) { return std::abs(A.Beat + A.Length - B.Beat) < .004; }

	/** A run of short notes that a reading or a performance passes from one voice to another is one line again. */
	void JoinVoices(FBarPlan& Plan)
	{
		auto& Chords = Plan.Chords;
		for (size_t j = 1; j < Chords.size(); ++j)
		{
			FChord& B = Chords[j];
			if (!IsShort(B)) continue;
			FChord* From = nullptr;
			bool bLeads = true;
			for (size_t i = 0; i < j && bLeads; ++i)
			{
				FChord& A = Chords[i];
				if (A.Staff != B.Staff || A.bRest || A.bGrace || A.bWholeBar) continue;
				if (A.Voice == B.Voice && (Follows(A, B) || std::abs(A.Beat - B.Beat) < Eps)) bLeads = false;      // its own voice brings it
				if (A.Voice == B.Voice || !IsShort(A) || !Follows(A, B) || A.Type != B.Type || A.Actual != B.Actual || A.Stem * B.Stem < 0) continue;
				const bool bGoesOn = std::any_of(Chords.begin(), Chords.end(), [&](const FChord& C)
				{
					return &C != &B && C.Staff == A.Staff && C.Voice == A.Voice && !C.bRest && !C.bGrace && C.Beat > A.Beat + Eps && C.Beat < B.Beat + B.Length - Eps;
				});
				if (!bGoesOn) From = &A;
			}
			if (!bLeads || !From) continue;
			// What the other voice still brings without a break comes along.
			const int Old = B.Voice, New = From->Voice;
			double End = B.Beat;
			for (size_t k = j; k < Chords.size(); ++k)
			{
				FChord& C = Chords[k];
				if (C.Staff != B.Staff || C.Voice != Old || !IsShort(C) || std::abs(C.Beat - End) > .004) continue;
				if (std::any_of(Chords.begin(), Chords.end(), [&](const FChord& D)
					{ return D.Staff == C.Staff && D.Voice == New && !D.bRest && !D.bGrace && D.Beat < C.Beat + C.Length - Eps && D.Beat + D.Length > C.Beat + Eps; })) break;
				C.Voice = New;
				End = C.Beat + C.Length;
			}
		}
	}

	/** Where the beams of a page go against its own habit, as after a slip of the reader, the habit wins. The same rhythm in
	 *  the same meter is grouped the way it is grouped most often, and neighbours inside one beat belong together. A break
	 *  with a reason in the music stays: the stems turn, the staff or the clef changes, or a slur ends or begins there. */
	void MendBeams()
	{
		struct FJoint { FChord *A, *B; std::string Place; bool bInside, bMay, bJoined; };
		struct FRun { std::string Rhythm, Look; std::vector<FJoint> Joints; };
		struct FVote { int Joined = 0, Apart = 0; };
		std::vector<FRun> Runs;
		std::map<std::string, std::map<std::string, int>> Looks;
		std::map<std::string, FVote> Habits;
		std::set<int> Opens, Closes;
		for (const Performer::FSheetSlur& Slur : Score.SheetSlurs) { Opens.insert(Slur.First); Closes.insert(Slur.Last); }
		const auto Any = [](const FChord& C, const std::set<int>& Of) { return std::any_of(C.Heads.begin(), C.Heads.end(), [&](int Head) { return Of.count(Head) > 0; }); };
		const auto Turns = [this](const FChord& C)
		{
			return std::any_of(Score.SheetClefs.begin(), Score.SheetClefs.end(), [&](const Performer::FSheetClef& Clef) { return Clef.Staff == C.Staff && std::abs(Clef.Beat - C.Beat) < Eps; });
		};
		const auto Name = [](const FChord& C) { return std::to_string(C.Type) + "." + std::to_string(C.Dots) + "." + std::to_string(C.Actual) + "." + std::to_string(C.Normal) + " "; };
		for (size_t b = 0; b < Plans.size(); ++b)
		{
			const FBar& Bar = Bars[b];
			const double Unit = BeamUnit(Bar), Skipped = Bar.Meter > Bar.Length + Eps && b == 0 ? Bar.Meter - Bar.Length : 0;
			const std::string Meter = std::to_string(Numerator(Bar)) + "/" + std::to_string(Bar.BeatType) + " ";
			std::map<int, int> Staves;            // of a beam, as bits
			for (const FChord& C : Plans[b].Chords) if (C.Beam >= 0) Staves[C.Beam] |= 1 << C.Staff;
			std::set<const FChord*> Used;
			for (FChord& First : Plans[b].Chords)
			{
				if (!IsShort(First) || Used.count(&First)) continue;
				std::vector<FChord*> Line = {&First};
				Used.insert(&First);
				for (bool bMore = true; bMore;)
				{
					FChord* Next = nullptr;
					for (FChord& C : Plans[b].Chords)
						if (C.Staff == First.Staff && C.Voice == First.Voice && IsShort(C) && !Used.count(&C) && Follows(*Line.back(), C)
							&& (!Next || (C.Beam >= 0 && C.Beam == Line.back()->Beam))) Next = &C;
					bMore = Next != nullptr;
					if (Next) { Line.push_back(Next); Used.insert(Next); }
				}
				if (Line.size() < 2) continue;
				char Buffer[32];
				std::snprintf(Buffer, sizeof(Buffer), "%.3f ", First.Beat - Bar.Beat + Skipped);
				FRun Run;
				Run.Rhythm = Meter + Buffer;
				for (const FChord* C : Line) Run.Rhythm += Name(*C);
				bool bFree = true;
				for (size_t i = 0; i + 1 < Line.size(); ++i)
				{
					FChord &A = *Line[i], &B = *Line[i + 1];
					const double In = (B.Beat - Bar.Beat + Skipped) / Unit, Off = In - std::floor(In + .004);
					// Thirty-seconds and shorter are often parted at the half beat.
					const bool bHalf = std::abs(Off - .5) < .004 && std::min(A.Type, B.Type) >= 5;
					std::snprintf(Buffer, sizeof(Buffer), "%.3f ", Off);
					FJoint J{&A, &B, Meter + Buffer + Name(A) + Name(B), Off > .004 && !bHalf, true, A.Beam >= 0 && A.Beam == B.Beam};
					const bool bCross = (A.Beam >= 0 && Staves[A.Beam] == 3) || (B.Beam >= 0 && Staves[B.Beam] == 3);
					J.bMay = !bCross && (J.bJoined || (A.Stem * B.Stem >= 0 && !Any(A, Closes) && !Any(B, Opens) && !Turns(B)));
					if (J.bMay) ++(J.bJoined ? Habits[J.Place].Joined : Habits[J.Place].Apart);
					bFree &= J.bMay;
					Run.Look += J.bJoined ? '1' : '0';
					Run.Joints.push_back(J);
				}
				if (bFree) ++Looks[Run.Rhythm][Run.Look];
				Runs.push_back(Run);
			}
		}

		const auto Fits = [&](const FRun& Run, const std::string& Look)
		{
			int Sum = 0;
			for (size_t i = 0; i < Look.size(); ++i) { const FVote& Usual = Habits[Run.Joints[i].Place]; Sum += Look[i] == '1' ? Usual.Joined - Usual.Apart : Usual.Apart - Usual.Joined; }
			return Sum;
		};
		// Decide every run as a whole, then number the beams anew.
		int Next = 0;
		for (const FBarPlan& Plan : Plans) for (const FChord& C : Plan.Chords) Next = std::max(Next, C.Beam + 1);
		std::map<const FChord*, std::pair<FChord*, bool>> Wanted;      // to the chord before
		for (const FRun& Run : Runs)
		{
			std::string Look = Run.Look;
			const auto& Seen = Looks[Run.Rhythm];
			const auto Times = [&](const std::string& Of) { const auto It = Seen.find(Of); return It == Seen.end() ? 0 : It->second; };
			for (const auto& Other : Seen)
			{
				bool bMay = Other.second > Times(Look) || (Other.second == Times(Look) && Fits(Run, Other.first) > Fits(Run, Look));
				for (size_t i = 0; i < Look.size() && bMay; ++i) bMay = Other.first[i] == Run.Look[i] || Run.Joints[i].bMay;
				if (bMay) Look = Other.first;
			}
			const bool bOften = Times(Look) > 2;
			bool bTorn = false;
			for (size_t i = 0; i < Look.size(); ++i)
			{
				const FJoint& J = Run.Joints[i];
				const FVote& Usual = Habits[J.Place];
				if (Look[i] == '1' || !J.bInside || !J.bMay || bOften || (Usual.Apart > 1 && Usual.Apart > Usual.Joined)) continue;
				Look[i] = '1';
				bTorn = true;
			}
			for (size_t i = 0; i < Look.size(); ++i)
			{
				const FJoint& J = Run.Joints[i];
				if (bTorn && !J.bInside && J.bMay) { const FVote& Usual = Habits[J.Place]; if (Usual.Joined != Usual.Apart) Look[i] = Usual.Joined > Usual.Apart ? '1' : '0'; }
				const bool bJoin = Look[i] == '1';
				if (bJoin && J.bJoined && J.bInside && J.A->Type == 4 && J.B->Type == 4 && J.B->Beat - J.A->Beat < .26)
				{
					// Both strokes of sixteenths run on inside a beat.
					J.A->BeamRight = std::max(J.A->BeamRight, 2); J.B->BeamLeft = std::max(J.B->BeamLeft, 2);
				}
				if (bJoin != J.bJoined) Wanted[J.B] = {J.A, bJoin};
			}
		}
		for (FBarPlan& Plan : Plans)
		{
			for (FChord& B : Plan.Chords)
			{
				const auto It = Wanted.find(&B);
				if (It == Wanted.end()) continue;
				FChord& A = *It->second.first;
				if (It->second.second)
				{
					const int Both = std::min(A.Type, B.Type) - 2, Old = B.Beam;
					if (A.Beam < 0) A.Beam = Next++;
					if (Old < 0) B.Beam = A.Beam;
					else for (FChord& C : Plan.Chords) if (C.Beam == Old && !C.bGrace) C.Beam = A.Beam;
					A.BeamRight = std::max(A.BeamRight, Both); B.BeamLeft = std::max(B.BeamLeft, Both);
				}
				else
				{
					const int Old = B.Beam;
					for (FChord& C : Plan.Chords) if (C.Beam == Old && !C.bGrace && C.Beat > A.Beat + Eps) C.Beam = Next;
					++Next;
					A.BeamRight = B.BeamLeft = 0;
				}
			}
			std::map<int, int> Count;
			for (const FChord& C : Plan.Chords) if (C.Beam >= 0) ++Count[C.Beam];
			for (FChord& C : Plan.Chords) if (!C.bGrace && C.Beam >= 0 && Count[C.Beam] == 1) { C.Beam = -1; C.BeamLeft = C.BeamRight = 0; }
		}
	}

	bool ClosesBefore(int b) const { return b > 0 && Bars[b - 1].bRepeatEnd; }

	// A converted score may reduce 6:4 to 3:2 and put the opening rest in
	// another voice. Require a single uninterrupted staff and beam evidence
	// across each pair of triplets before regrouping the display.
	void Sixes(FBarPlan& Plan, int Staff)
	{
		std::vector<FChord*> Line;
		for (FChord& C : Plan.Chords) if (C.Staff == Staff) Line.push_back(&C);
		if (Line.empty() || Line.size() % 6) return;
		const FChord& First = *Line.front();
		if (First.Type != 3 && First.Type != 4) return;
		// A rest exported to a different voice can leave partial brackets in
		// the remaining line. Only override octave-marked beams that hold six.
		const bool bSplitRest = First.bRest && First.Voice != Line[1]->Voice && Line[1]->Beam >= 0 &&
			std::all_of(Line.begin() + 1, Line.end(), [&](const FChord* C)
			{
				return C->Voice == Line[1]->Voice && C->Beam == Line[(std::find(Line.begin(), Line.end(), C) - Line.begin()) / 6 * 6 + 1]->Beam;
			}) &&
			std::any_of(Line.begin() + 1, Line.end(), [this](const FChord* C) { return !C->Heads.empty() && Notes[C->Heads.front()].Shift != 0; });
		const double Step = Nominal(First.Type, 0) * 2 / 3;
		for (size_t i = 0; i < Line.size(); ++i)
		{
			const FChord& C = *Line[i];
			if (C.bGrace || C.bWholeBar || (C.bRest && i) || C.Dots || C.Type != First.Type ||
				std::abs(C.Length - Step) > .002 || std::abs(C.Beat - First.Beat - i * Step) > .002) return;
			if (C.Actual == 6 && C.Normal == 4) continue;
			if (C.Actual != 3 || C.Normal != 2 || (C.Tuplet && !bSplitRest)) return;
			if (!C.bRest && (C.Beam < 0 || C.Beam != Line[i / 6 * 6 + 1]->Beam)) return;
		}
		for (FChord* C : Line)
		{
			C->bSix = true;
			C->Actual = 6;
			C->Normal = 4;
		}
	}

	void Prepare(int b)
	{
		FBarPlan& Plan = Plans[b];
		const FBar& Bar = Bars[b];
		if (b)
		{
			Plan.OldFifths = Bars[b - 1].Fifths;
			Plan.bNewKey = Bar.Fifths != Plan.OldFifths;
			Plan.bNewTime = Bar.BeatType != Bars[b - 1].BeatType || (Bar.Meter > 0 && Bars[b - 1].Meter > 0 && Numerator(Bar) != Numerator(Bars[b - 1]));
		}
		if (bPrintedMeter) Plan.bNewTime = Bar.Sign != FBar::NoSign;
		Plan.Head = (Plan.bNewClef ? 2.6f : 0) + (Plan.bNewKey ? KeyWidth(Bar.Fifths ? Bar.Fifths : Plan.OldFifths) + .4f : 0) + (Plan.bNewTime ? 2.6f : 0)
			+ (Bar.bRepeatStart ? 1.6f : 0);
		Plan.Tail = Bar.bRepeatEnd ? 1.6f : Bar.Line == FBar::Final ? 1.f : Bar.Line == FBar::Heavy ? 1.1f : Bar.Line == FBar::Double ? .6f : 0;

		// Which staves carry more than one voice here, and which voice is on top.
		for (int Staff = 0; Staff < 2; ++Staff)
		{
			std::map<int, std::pair<double, int>> Voices;
			for (const FChord& Chord : Plan.Chords)
				if (Chord.Staff == Staff && !Chord.bRest && !Chord.bGrace)
					for (int Head : Chord.Heads) { auto& V = Voices[Chord.Voice]; V.first += Notes[Head].Pitch; ++V.second; }
			int Top = 0; double Best = -1;
			for (const auto& V : Voices) if (V.second.first / V.second.second > Best) { Best = V.second.first / V.second.second; Top = V.first; }
			for (FChord& Chord : Plan.Chords)
			{
				if (Chord.Staff != Staff || Chord.bWholeBar) continue;
				const bool bShared = std::any_of(Plan.Chords.begin(), Plan.Chords.end(), [&](const FChord& Other)
				{
					return Other.Staff == Staff && Other.Voice != Chord.Voice && !Other.bGrace && !Other.bRest
						&& Other.Beat < Chord.Beat + Chord.Length - Eps && Other.Beat + Other.Length > Chord.Beat + Eps;
				});
				if (!bShared) continue;
				Chord.Forced = Chord.Voice == Top ? 1 : -1;
				if (bPage || Chord.bRest) continue;
				// Voices that cross change places for as long as they do.
				double Sum = 0, Mine = 0;
				int Count = 0;
				for (const FChord& Other : Plan.Chords)
					if (Other.Staff == Staff && Other.Voice != Chord.Voice && !Other.bGrace && !Other.bRest && Other.Beat < Chord.Beat + Chord.Length - Eps && Other.Beat + Other.Length > Chord.Beat + Eps)
						for (int Head : Other.Heads) { Sum += Notes[Head].Pitch; ++Count; }
				for (int Head : Chord.Heads) Mine += Notes[Head].Pitch;
				Chord.Above = Mine / Chord.Heads.size() - Sum / Count;
				if (std::abs(Chord.Above) > .5) Chord.Forced = Chord.Above > 0 ? 1 : -1;
			}
		}

		for (FChord& Chord : Plan.Chords)
		{
			if (Chord.bRest) { if (!Chord.Heads.empty()) Places[Chord.Heads[0]] = {&Chord, 0}; continue; }
			std::sort(Chord.Heads.begin(), Chord.Heads.end(), [this](int A, int B) { return Diatonic(Notes[A]) != Diatonic(Notes[B]) ? Diatonic(Notes[A]) < Diatonic(Notes[B]) : Notes[A].Pitch < Notes[B].Pitch; });
			const int Clef = ClefAt(Plan, Chord.Staff, Chord.Beat);
			if (bPage) Chord.Octave = Notes[Chord.Heads[0]].Shift;
			for (size_t k = 0; k < Chord.Heads.size(); ++k)
			{
				Chord.Offsets.push_back(Diatonic(Notes[Chord.Heads[k]]) - Centre(Clef) - 7 * Chord.Octave);
				Places[Chord.Heads[k]] = {&Chord, int(k)};
			}
		}
		if (!bPage)
		{
			for (int Staff = 0; Staff < 2; ++Staff) Sixes(Plan, Staff);
			Octaves(Plan);
		}
		Accidentals(Plan, Bar);
		Stems(Plan, Bar);

		// Columns of simultaneous events.
		for (const FChord& Chord : Plan.Chords)
			if (!Chord.bWholeBar && std::none_of(Plan.Beats.begin(), Plan.Beats.end(), [&](double B) { return std::abs(B - Chord.Beat) < Eps; }))
				Plan.Beats.push_back(Chord.Beat);
		if (Plan.Beats.empty()) Plan.Beats.push_back(Bar.Beat);
		std::sort(Plan.Beats.begin(), Plan.Beats.end());
		Plan.Left.assign(Plan.Beats.size(), 0);
		Plan.Right.assign(Plan.Beats.size(), 0);
		Plan.ClefRoom.assign(Plan.Beats.size(), 0);
		for (size_t c = 0; c < Plan.Beats.size(); ++c)
			Crowd(Plan, Plan.Beats[c], Plan.Left[c], Plan.Right[c]);
		for (const FMidClef& Change : Plan.Clefs)
			for (size_t c = 0; c < Plan.Beats.size(); ++c)
				if (Plan.Beats[c] > Change.Beat - Eps)
				{
					if (!Plan.ClefRoom[c]) { Plan.ClefRoom[c] = 2.3f; Plan.Left[c] += 2.3f; }
					break;
				}
		Plan.Natural = Advance(Plan, Bar, 1);
	}

	/** Moves voices apart where their heads would touch, and measures the column. */
	void Crowd(FBarPlan& Plan, double Beat, float& Left, float& Right)
	{
		std::vector<FChord*> Here;
		for (FChord& Chord : Plan.Chords) if (!Chord.bWholeBar && std::abs(Chord.Beat - Beat) < Eps) Here.push_back(&Chord);
		for (FChord* A : Here) for (FChord* B : Here)
		{
			if (A == B || A->bRest || B->bRest || A->bGrace || B->bGrace || A->Staff != B->Staff || A->Shift || B->Shift || A->bUp == B->bUp || !A->bUp) continue;
			bool bClash = false;
			for (int X : A->Offsets) for (int Y : B->Offsets)
				bClash |= std::abs(X - Y) == 1 || (X < Y) || (X == Y && (std::min(A->Type, 2) != std::min(B->Type, 2) || A->Dots != B->Dots));
			if (bClash) B->Shift = HeadWidth + .1f;
		}
		// Small notes stand before the column, the nearest one last.
		std::vector<FChord*> Graces;
		bool bFull = Here.empty();
		for (FChord* Chord : Here)
		{
			if (Chord->bGrace) { Graces.push_back(Chord); continue; }
			bFull = true;
			Left = std::max(Left, Chord->Left - Chord->Shift);
			Right = std::max(Right, Chord->Right + Chord->Shift);
		}
		if (bFull) Right = std::max(Right, HeadWidth);
		std::sort(Graces.begin(), Graces.end(), [](const FChord* A, const FChord* B) { return A->GraceOrder < B->GraceOrder; });
		float Used[2] = {.25f, .25f};
		for (FChord* Chord : Graces)
		{
			float& Room = Used[Chord->Staff];
			Room += (Chord->bBeamed ? HeadWidth : Chord->Right) * Small + (Chord->GraceOrder == 1 ? .15f : .35f);
			Chord->Shift = -Left - Room;
			Room += Chord->Left * Small;
		}
		if (!Graces.empty()) Left += std::max(Used[0], Used[1]);
	}

	float Advance(const FBarPlan& Plan, const FBar& Bar, float Stretch, std::vector<float>* Columns = nullptr) const
	{
		float X = 1.1f + Plan.Left[0];
		for (size_t c = 0; c < Plan.Beats.size(); ++c)
		{
			if (Columns) Columns->push_back(X);
			const bool bLast = c + 1 == Plan.Beats.size();
			const double Length = std::max(.05, (bLast ? Bar.Beat + Bar.Length : Plan.Beats[c + 1]) - Plan.Beats[c]);
			const float Free = bLast && Plan.Right[c] == 0 ? 0 : std::max(1.5f, 2.3f * float(std::sqrt(std::min(Length, 6.) / .25))) * Stretch;
			X += std::max(Free, Plan.Right[c] + (bLast ? .5f : Plan.Left[c + 1]) + .35f);
		}
		return X + Plan.Tail;
	}

	void Octaves(FBarPlan& Plan)
	{
		for (int Staff = 0; Staff < 2; ++Staff)
			for (int Way : {1, -1})
			{
				std::vector<FChord*> Line;
				for (FChord& Chord : Plan.Chords) if (Chord.Staff == Staff && !Chord.bRest) Line.push_back(&Chord);
				if (!Line.empty() && Line.front()->bSix && std::any_of(Line.begin(), Line.end(),
					[this](const FChord* C) { return Notes[C->Heads.front()].Shift != 0; }))
				{
					if (Way == 1) for (FChord* C : Line)
					{
						C->Octave = Notes[C->Heads.front()].Shift;
						for (int& Offset : C->Offsets) Offset -= C->Octave * 7;
					}
					continue;
				}
				// What sounds together stands under the same sign.
				std::vector<std::vector<FChord*>> Moments;
				for (FChord* Chord : Line)
				{
					if (Moments.empty() || Chord->Beat > Moments.back()[0]->Beat + Eps) Moments.emplace_back();
					Moments.back().push_back(Chord);
				}
				int Open = -1;
				for (int i = 0; i < int(Moments.size()); ++i)
				{
					int Low = 99, High = -99;
					for (const FChord* Chord : Moments[i]) { Low = std::min(Low, Chord->Offsets.front()); High = std::max(High, Chord->Offsets.back()); }
					const bool bNeeds = Way > 0 ? High >= 12 && Low >= 0 : Low <= -12 && High <= 0;
					const bool bMay = Way > 0 ? Low >= 1 : High <= -1;
					if (bNeeds)
					{
						if (Open < 0) Open = i;
						for (int k = Open; k <= i; ++k) for (FChord* Chord : Moments[k]) Chord->Octave = Way;
						Open = i;
					}
					else if (!bMay) Open = -1;
				}
				for (FChord* Chord : Line) if (Chord->Octave == Way) for (int& Offset : Chord->Offsets) Offset -= Way * 7;
			}
	}

	void Accidentals(FBarPlan& Plan, const FBar& Bar)
	{
		std::map<int, int> State[2];
		std::vector<FChord*> Order;
		for (FChord& Chord : Plan.Chords) if (!Chord.bRest) Order.push_back(&Chord);
		std::stable_sort(Order.begin(), Order.end(), [](const FChord* A, const FChord* B)
		{
			return std::abs(A->Beat - B->Beat) > Eps ? A->Beat < B->Beat : A->bGrace > B->bGrace;
		});
		for (FChord* Chord : Order)
		{
			for (int Head : Chord->Heads)
			{
				const FSheetNote& Note = Notes[Head];
				const int Key = Diatonic(Note);
				auto It = State[Chord->Staff].find(Key);
				const int Now = It == State[Chord->Staff].end() ? KeyAlter(Note.Step, Bar.Fifths) : It->second;
				const bool bShow = (Note.Alter != Now && !Note.bContinued) || Note.bPrinted;
				Chord->Marks.push_back(bShow ? Note.Alter : 9);
				if (bShow) State[Chord->Staff][Key] = Note.Alter;
			}
			// Stack the signs outward so that none overlap.
			Chord->MarkX.assign(Chord->Heads.size(), 0);
			std::vector<int> Lanes;
			for (size_t k = Chord->Heads.size(); k-- > 0;)
			{
				if (Chord->Marks[k] == 9) continue;
				size_t Lane = 0;
				while (Lane < Lanes.size() && Lanes[Lane] - Chord->Offsets[k] < 6) ++Lane;
				if (Lane == Lanes.size()) Lanes.push_back(0);
				Lanes[Lane] = Chord->Offsets[k];
				Chord->MarkX[k] = -1.25f - Lane * 1.05f;
			}
			if (!Lanes.empty()) Chord->Left = .25f + Lanes.size() * 1.05f;
		}
	}

	void Stems(FBarPlan& Plan, const FBar& Bar)
	{
		for (FChord& Chord : Plan.Chords)
		{
			Chord.Right = HeadWidth + (Chord.Dots ? .3f + .55f * Chord.Dots : 0);
			if (Chord.bRest) continue;
			const int Low = Chord.Offsets.front(), High = Chord.Offsets.back();
			Chord.bUp = Chord.Stem ? Chord.Stem > 0 : Chord.bGrace ? true : Chord.Forced ? Chord.Forced > 0 : -Low > High;
			for (size_t k = 1; k < Chord.Offsets.size(); ++k) if (Chord.Offsets[k] - Chord.Offsets[k - 1] <= 1)
			{
				if (Chord.bUp) Chord.Right = std::max(Chord.Right, 2 * HeadWidth + (Chord.Dots ? .8f : 0));
				else Chord.Left = std::max(Chord.Left, HeadWidth);
			}
			if (Chord.Signs & (Performer::Arpeggio | Performer::ArpeggioDown)) Chord.Left += 1.35f;
		}
		int Number = 0;
		for (std::vector<FChord*>& Group : Groups(Plan, Bar))
		{
			int Forced = 0, High = 0, Low = 0;
			double Above = 0;
			for (FChord* Chord : Group) { Chord->Group = Number; Above += Chord->Above; }
			++Number;
			for (FChord* Chord : Group)
			{
				if (Chord->Forced) Forced = Chord->Forced;
				if (Chord->Stem) Forced = Chord->Stem;
				High = std::max(High, Chord->Offsets.back());
				Low = std::min(Low, Chord->Offsets.front());
			}
			if (!bPage && Forced && std::abs(Above) > .5) Forced = Above > 0 ? 1 : -1;
			for (FChord* Chord : Group)
			{
				if (!bPage && Forced) Chord->Forced = Forced;
				if (!Chord->Stem) Chord->bUp = Forced ? Forced > 0 : Chord->bGrace || -Low > High;
				Chord->bBeamed = true;
			}
		}
		// A flag reaches further right than the head it belongs to.
		for (FChord& Chord : Plan.Chords)
			if (!Chord.bRest && !Chord.bBeamed && Chord.Type >= 3 && Chord.bUp) Chord.Right = std::max(Chord.Right, HeadWidth + 1.05f);
	}

	/** Neighbouring short notes under one beam: as printed, or those of one voice inside one beat. */
	std::vector<std::vector<FChord*>> Groups(FBarPlan& Plan, const FBar& Bar) const
	{
		std::vector<std::vector<FChord*>> Out;
		std::map<int, std::vector<FChord*>> Printed, Voices;
		for (FChord& Chord : Plan.Chords)
		{
			if (Chord.bWholeBar) continue;
			if ((bPage || Chord.bGrace) && Chord.Beam >= 0 && !Chord.bRest && Chord.Type >= 3) Printed[Chord.Beam].push_back(&Chord);
			else if (!bPage && !Chord.bGrace) Voices[Chord.Staff * 100000 + (Chord.bSix ? 0 : Chord.Voice)].push_back(&Chord);
		}
		for (auto& Group : Printed)
		{
			std::stable_sort(Group.second.begin(), Group.second.end(), [](const FChord* A, const FChord* B)
			{
				return std::abs(A->Beat - B->Beat) > Eps ? A->Beat < B->Beat : A->GraceOrder > B->GraceOrder;
			});
			if (Group.second.size() > 1) Out.push_back(Group.second);
		}
		const double Unit = BeamUnit(Bar);
		for (auto& Voice : Voices)
		{
			std::vector<FChord*> Group;
			const auto Close = [&]() { if (Group.size() > 1) Out.push_back(Group); Group.clear(); };
			for (FChord* Chord : Voice.second)
			{
				const bool bShort = !Chord->bRest && Chord->Type >= 3;
				if (!Group.empty())
				{
					const FChord* Last = Group.back();
					const double Span = Chord->bSix ? 6 * Chord->Length : Chord->Actual == 9 && Chord->Normal == 4 ? 3 * Nominal(Chord->Type, 0) * 4 / 9 : Unit;
					const auto Slot = [&](double Beat) { return std::floor((Beat - Bar.Beat + Eps) / Span); };
					if (!bShort || std::abs(Last->Beat + Last->Length - Chord->Beat) > .03 || Slot(Last->Beat) != Slot(Chord->Beat)) Close();
				}
				if (bShort) Group.push_back(Chord);
			}
			Close();
		}
		return Out;
	}

	bool ShowsTime(int Bar) const { return bPrintedMeter ? Bars[Bar].Sign != FBar::NoSign : Bar == 0 || Plans[Bar].bNewTime; }
	float Opening(int Bar) const { return 1.2f + 3.2f + KeyWidth(Bars[Bar].Fifths) + (ShowsTime(Bar) ? 2.6f : 0) + (Bars[Bar].bRepeatStart ? 2.f : 0); }

	/** A time signature that only repeats the one in force, as at the head of a variation, is not announced. */
	bool NewMeter(int b) const { return b > 0 && Plans[b].bNewTime && (Bars[b].BeatType != Bars[b - 1].BeatType || Numerator(Bars[b]) != Numerator(Bars[b - 1])); }

	/** Room at the end of a line for the signs that announce a change on the next. */
	float Caution(int Next) const
	{
		if (!bPage || Next >= int(Bars.size())) return 0;
		const FBarPlan& Plan = Plans[Next];
		return (Plan.bNewClef ? 2.4f : 0) + (Plan.bNewKey ? KeyWidth(Bars[Next].Fifths ? Bars[Next].Fifths : Plan.OldFifths) + .6f : 0) + (NewMeter(Next) ? 2.4f : 0);
	}

	void FindTies()
	{
		std::map<std::pair<int, long long>, std::vector<std::pair<FChord*, int>>> Ends;      // continuations by pitch and beat
		for (FBarPlan& Plan : Plans) for (FChord& Chord : Plan.Chords)
			for (int k = 0; k < int(Chord.Heads.size()); ++k)
				if (!Chord.bRest && Notes[Chord.Heads[k]].bContinued)
					Ends[{Notes[Chord.Heads[k]].Pitch, std::llround(Chord.Beat * 20)}].push_back({&Chord, k});
		for (FBarPlan& Plan : Plans) for (FChord& Chord : Plan.Chords)
			for (int k = 0; k < int(Chord.Heads.size()); ++k)
			{
				if (Chord.bRest || !Notes[Chord.Heads[k]].bTie) continue;
				const long long At = std::llround((Chord.Beat + Chord.Length) * 20);
				const std::pair<FChord*, int>* To = nullptr;
				for (long long Near : {At, At - 1, At + 1})
				{
					const auto It = Ends.find({Notes[Chord.Heads[k]].Pitch, Near});
					if (To || It == Ends.end()) continue;
					for (const auto& Place : It->second) if (!To || Place.first->Staff == Chord.Staff) To = &Place;
				}
				if (To) Ties.push_back({&Chord, k, To->first, To->second});
			}
	}

	// --- Drawing -------------------------------------------------------------

	void Mark(float X0, float X1, float Top, float Bottom) { if (On >= 0) Sky[On].Add(X0, X1, Top, Bottom); }

	void Put(FSystem& S, uint32_t Code, float X, float Y, int Note = -1, float Size = 1, bool bHead = false)
	{
		FItem Item;
		Item.Code = Code; Item.X = X; Item.Y = Y; Item.Note = Note; Item.Size = Size; Item.bHead = bHead;
		S.Items.push_back(Item);
		const FBounds B = BoundsOf(Code);
		Mark(X + B.Left * Size, X + B.Right * Size, Y - B.Up * Size, Y + B.Down * Size);
	}
	void Stroke(FSystem& S, float X, float Y, float X2, float Y2, float Thick, int Note = -1, FItem::EKind Kind = FItem::Line, float Second = 0)
	{
		FItem Item;
		Item.Size2 = Second;
		Item.Kind = Kind; Item.X = X; Item.Y = Y; Item.X2 = X2; Item.Y2 = Y2; Item.Size = Thick; Item.Note = Note;
		S.Items.push_back(Item);
		if (On < 0) return;
		if (Kind == FItem::Tie || Kind == FItem::Slur)
		{
			const float Lift = Kind == FItem::Slur ? Thick : LiftOf(Item), Other = Kind == FItem::Slur ? Second : Lift;
			for (int i = 0; i <= 24; ++i)
			{
				const float T = i / 24.f, At = X + (X2 - X) * ArcPlace(T), Rise = Y + (Y2 - Y) * ArcPlace(T) + ArcRise(T) * (Lift * (1 - T) + Other * T);
				Mark(At, At, Rise - .15f, Rise + .15f);
			}
		}
		else if (std::abs(X2 - X) > .5f)
		{
			const int Steps = 1 + int(std::abs(X2 - X) * 4);
			for (int i = 0; i <= Steps; ++i)
			{
				const float T = float(i) / Steps, At = X + (X2 - X) * T, Mid = Y + (Y2 - Y) * T;
				Mark(At, At, Mid - Thick / 2, Mid + Thick / 2);
			}
		}
		else Mark(X, X2, std::min(Y, Y2), std::max(Y, Y2));
	}
	void Write(FSystem& S, const std::string& Text, float X, float Y, float Size, FItem::EStyle Style, int Note = -1)
	{
		FItem Item;
		Item.Kind = FItem::Words; Item.Code = uint32_t(S.Words.size()); Item.X = X; Item.Y = Y; Item.Size = Size; Item.Style = Style; Item.Note = Note;
		S.Words.push_back(Text);
		S.Items.push_back(Item);
		Mark(X, X + WordsWidth(Text, Size), Y - Size * .75f, Y + Size * .2f);
	}
	static float WordsWidth(const std::string& Text, float Size)
	{
		int Letters = 0;
		for (char Byte : Text) Letters += (Byte & 0xC0) != 0x80;
		return Letters * Size * .55f;
	}

	void PutClef(FSystem& S, int Staff, int Clef, float X, float Size)
	{
		// The glyphs sit on the line they name: G4, F3 and C4.
		static const uint32_t Codes[] = {0xE050, 0xE062, 0xE05C, 0xE05C};
		static const float Lines[] = {1, -1, 0, -1};
		Put(S, Codes[Clef], X, MiddleOf(Staff) + Lines[Clef], -1, Size);
	}

	void PutKey(FSystem& S, int Staff, int Clef, int Fifths, float X, bool bCancel)
	{
		static const int Sharps[7] = {4, 1, 5, 2, -1, 3, 0}, Flats[7] = {0, 3, -1, 2, -2, 1, -3};
		static const int Moved[] = {0, -2, -1, 1};
		for (int i = 0; i < std::abs(Fifths); ++i)
		{
			const int Offset = (Fifths > 0 ? Sharps[i] : Flats[i]) + Moved[Clef];
			Put(S, bCancel ? 0xE261 : Fifths > 0 ? 0xE262 : 0xE260, X + i, MiddleOf(Staff) - Offset * .5f);
		}
	}

	void PutTime(FSystem& S, const FBar& Bar, float X)
	{
		const auto Number = [&](int Value, float Y)
		{
			std::vector<int> Digits;
			for (; Value > 0; Value /= 10) Digits.insert(Digits.begin(), Value % 10);
			float At = X + 1 - Digits.size() * .9f;
			for (int Digit : Digits) { Put(S, 0xE080 + Digit, At, Y); At += 1.8f; }
		};
		for (int Staff = 0; Staff < 2; ++Staff)
		{
			if (bPrintedMeter && Bar.Sign >= FBar::Common) { Put(S, Bar.Sign == FBar::Cut ? 0xE08B : 0xE08A, X + .2f, MiddleOf(Staff)); continue; }
			Number(Numerator(Bar), MiddleOf(Staff) - 1);
			Number(Bar.BeatType, MiddleOf(Staff) + 1);
		}
	}

	void Dots(FSystem& S, float X)
	{
		for (int Staff = 0; Staff < 2; ++Staff) for (float Y : {-.5f, .5f}) Put(S, 0xE1E7, X, MiddleOf(Staff) + Y);
	}

	/** Bar line at X, closing one bar and opening another. -1 is the edge of the line of music. */
	void PutBarLine(FSystem& S, float X, int Closed, int Opened, bool bEnd)
	{
		const float Top = TrebleMiddle - 2, Bottom = MiddleOf(1) + 2;
		const auto Thin = [&](float At) { Stroke(S, At, Top, At, Bottom, .16f); };
		const auto Heavy = [&](float At) { Stroke(S, At, Top, At, Bottom, .5f); };
		const bool bBack = Closed >= 0 && Bars[Closed].bRepeatEnd, bFore = Opened >= 0 && Bars[Opened].bRepeatStart;
		FBar::ELine Line = Closed >= 0 ? Bars[Closed].Line : FBar::Plain;
		if (!bPage && bEnd && Line == FBar::Plain) Line = FBar::Final;
		if (bBack && bFore) { Dots(S, X - 1.6f); Thin(X - .73f); Heavy(X); Thin(X + .73f); Dots(S, X + 1.2f); }
		else if (bBack) { Dots(S, X - 1.75f); Thin(X - .98f); Heavy(X - .25f); }
		else if (bFore) { Heavy(X + .25f); Thin(X + .98f); Dots(S, X + 1.35f); }
		else if (Line == FBar::Final) { Thin(X - .98f); Heavy(X - .25f); }
		else if (Line == FBar::Heavy) { Heavy(X - 1.f); Heavy(X - .2f); }
		else if (Line == FBar::Double) { Thin(X - .6f); Thin(X); }
		else if (Line == FBar::Dashed || Line == FBar::Dotted)
			for (float Y = Top; Y < Bottom; Y += 1) Stroke(S, X, Y, X, std::min(Bottom, Y + (Line == FBar::Dashed ? .55f : .2f)), .16f);
		else if (Line != FBar::None) Thin(X);
	}

	FSystem Draw(int First, int Last, float Width)
	{
		Drop = 0;
		FSystem S = Compose(First, Last, Width);
		for (int Pass = 0; Pass < 3; ++Pass)
		{
			// Give the staves more room where something printed between them would touch.
			float Need = 0;
			for (size_t i = 0; i < Sky[0].Down.size(); ++i) Need = std::max(Need, Sky[0].Down[i] + .7f - Sky[1].Up[i]);
			if (Need <= .05f || Drop >= 12.f) break;
			Drop = std::min(Drop + Need, 12.f);
			S = Compose(First, Last, Width);
		}
		S.First = First; S.Last = Last;
		S.Treble = MiddleOf(0); S.Bass = MiddleOf(1);
		S.Top = S.Treble - 2; S.Bottom = S.Bass + 2;
		for (const FItem& Item : S.Items)
		{
			float High = std::min(Item.Y, Item.Y2), Low = std::max(Item.Y, Item.Y2);
			if (Item.Kind == FItem::Glyph) { const FBounds B = BoundsOf(Item.Code); High = Item.Y - B.Up * Item.Size; Low = Item.Y + B.Down * Item.Size; }
			else if (Item.Kind == FItem::Text) { High = Item.Y - .3f; Low = Item.Y + 1.2f; }
			else if (Item.Kind == FItem::Words) { High = Item.Y - Item.Size * .8f; Low = Item.Y + Item.Size * .25f; }
			else if (Item.Kind == FItem::Tie || Item.Kind == FItem::Slur)
			{
				const float Lift = .75f * (Item.Kind == FItem::Slur ? Item.Size : LiftOf(Item));
				High += std::min(0.f, Lift); Low += std::max(0.f, Lift);
			}
			S.Top = std::min(S.Top, High); S.Bottom = std::max(S.Bottom, Low);
		}
		return S;
	}

	FSystem Compose(int First, int Last, float Width)
	{
		FSystem S;
		S.Width = Width;
		S.Start = Bars[First].Beat;
		S.End = Bars[Last - 1].Beat + Bars[Last - 1].Length;
		const float Top = TrebleMiddle - 2, Bottom = MiddleOf(1) + 2;
		const float Start = 1.2f;
		float Printed = 0;
		for (int b = First; b < Last; ++b) Printed += Bars[b].Width;
		const bool bShares = Setting.bSourceLines && Printed > 0;
		if (bShares) S.Width = Width = Start + Printed + Caution(Last) + .5f;
		else
		{
			// A whole cadenza may be a single printed bar. Never compress
			// its column positions below their glyph-clearance minimum.
			// The live view fits that one system with a smaller staff.
			float Minimum = Opening(First) + Caution(Last) + .5f;
			for (int b = First; b < Last; ++b)
				Minimum += Advance(Plans[b], Bars[b], .2f) + (b > First ? Plans[b].Head : 0);
			S.Width = Width = std::max(Width, Minimum);
		}
		Sky[0].Reset(Width + 8, Top, TrebleMiddle + 2);
		Sky[1].Reset(Width + 8, MiddleOf(1) - 2, Bottom);
		BarX.clear(); BarEnd.clear();
		On = -1;

		// Stretch the bars to fill the line.
		const float Room = Width - .5f - Opening(First) - Caution(Last);
		const auto Solve = [](float Target, float Most, const auto& Size)
		{
			float Low = .2f, High = Most;
			for (int i = 0; i < 24; ++i) { const float Mid = (Low + High) / 2; (Size(Mid) > Target ? High : Low) = Mid; }
			return Low;
		};
		const auto Total = [&](float Stretch)
		{
			float Sum = 0;
			for (int b = First; b < Last; ++b) Sum += Advance(Plans[b], Bars[b], Stretch) + (b > First ? Plans[b].Head : 0);
			return Sum;
		};
		float Stretch = Solve(Room, Last == int(Bars.size()) && !Setting.bSourceLines ? 1.7f : 12.f, Total);
		float Squeeze = std::min(1.f, Room / Total(Stretch));

		float X = Start;
		for (int Staff = 0; Staff < 2; ++Staff)
		{
			On = Staff;
			PutClef(S, Staff, Plans[First].Clef[Staff], X + .5f, 1);
			PutKey(S, Staff, Plans[First].Clef[Staff], Bars[First].Fifths, X + 3.5f, false);
		}
		On = -1;
		X += 3.2f + KeyWidth(Bars[First].Fifths);
		if (ShowsTime(First)) { PutTime(S, Bars[First], X + .3f); X += 2.6f; }
		if (Bars[First].bRepeatStart) { PutBarLine(S, X + .3f, -1, First, false); X += 2.f; }
		Stroke(S, Start, Top, Start, Bottom, .16f);
		Put(S, 0xE000, Start - .95f, Bottom, -1, (Bottom - Top) / 4);

		for (int b = First; b < Last; ++b)
		{
			FBarPlan& Plan = Plans[b];
			const FBar& Bar = Bars[b];
			if (b > First && Plan.bNewClef)
			{
				for (int Staff = 0; Staff < 2; ++Staff)
				{
					const int Old = ClefAt(Plans[b - 1], Staff, 1e12);
					On = Staff;
					if (Old != Plan.Clef[Staff]) PutClef(S, Staff, Plan.Clef[Staff], X - .1f, .72f);
				}
				On = -1;
				X += 2.6f;
			}
			if (b > First) PutBarLine(S, X, b - 1, b, false);
			S.Columns.push_back({Bar.Beat, X});
			BarX.push_back(b > First ? X : Start);
			if (b > First) BarEnd.push_back(X);
			if (b > First)
			{
				if (Bar.bRepeatStart) X += 1.6f;
				if (Plan.bNewKey)
				{
					for (int Staff = 0; Staff < 2; ++Staff)
						PutKey(S, Staff, Plan.Clef[Staff], Bar.Fifths ? Bar.Fifths : Plan.OldFifths, X + .7f, Bar.Fifths == 0);
					X += KeyWidth(Bar.Fifths ? Bar.Fifths : Plan.OldFifths) + .4f;
				}
				if (Plan.bNewTime) { PutTime(S, Bar, X + .5f); X += 2.6f; }
			}
			if (bShares)
			{
				// End where the page ends this bar, as far as its notes fit.
				float Before = 0;
				for (int k = First; k <= b; ++k) Before += Bars[k].Width;
				const float Target = std::max(3.f, Start + Before - X);
				Stretch = Solve(Target, 40.f, [&](float Value) { return Advance(Plan, Bar, Value); });
				Squeeze = std::min(1.f, Target / Advance(Plan, Bar, Stretch));
			}
			std::vector<float> Columns;
			const float Size = Advance(Plan, Bar, Stretch, &Columns) * Squeeze;
			for (size_t c = 0; c < Columns.size(); ++c)
			{
				Columns[c] = X + Columns[c] * Squeeze;
				const float Centre = Columns[c] + HeadWidth / 2;
				if (Plan.Beats[c] > Bar.Beat + Bar.Length - Eps) continue;
				if (Plan.Beats[c] > S.Columns.back().Beat + Eps) S.Columns.push_back({Plan.Beats[c], Centre});
				else if (c == 0) S.Columns.back().X = Centre;    // the cursor meets the downbeat, not the bar line
			}
			for (const FMidClef& Change : Plan.Clefs)
				for (size_t c = 0; c < Columns.size(); ++c)
					if (Plan.Beats[c] > Change.Beat - Eps) { On = Change.Staff; PutClef(S, Change.Staff, Change.Clef, Columns[c] - Plan.Left[c] * Squeeze, .72f); On = -1; break; }
			for (FChord& Chord : Plan.Chords)
			{
				Chord.Middle = MiddleOf(Chord.Staff);
				if (Chord.bWholeBar)
				{
					On = Chord.Staff;
					Chord.X = X + (Size - Plan.Tail) / 2 - .55f;
					Chord.Top = Chord.Middle - 1.1f; Chord.Bottom = Chord.Middle - .4f;
					Put(S, 0xE4E3, Chord.X, Chord.Middle - 1, Chord.Heads.empty() ? -1 : Chord.Heads[0]);
					Attach(S, Chord, false);
					On = -1;
					continue;
				}
				size_t c = 0;
				while (c + 1 < Plan.Beats.size() && std::abs(Plan.Beats[c] - Chord.Beat) > Eps) ++c;
				Chord.X = Columns[c] + Chord.Shift * (Chord.bGrace ? Squeeze : 1.f);
			}
			DrawBeams(S, Plan, Bar);
			for (FChord& Chord : Plan.Chords) if (!Chord.bWholeBar) { On = Chord.Staff; DrawChord(S, Chord); }
			On = -1;
			DrawRolls(S, Plan);
			X += Size;
		}
		BarEnd.push_back(X);
		if (Last < int(Bars.size()) && bPage && Plans[Last].bNewClef)
		{
			for (int Staff = 0; Staff < 2; ++Staff)
				if (ClefAt(Plans[Last - 1], Staff, 1e12) != Plans[Last].Clef[Staff]) PutClef(S, Staff, Plans[Last].Clef[Staff], X, .72f);
			X += 2.4f;
		}
		S.Columns.push_back({S.End, X - .3f});
		PutBarLine(S, X, Last - 1, -1, Last == int(Bars.size()));
		if (Last < int(Bars.size()) && bPage)
		{
			const FBarPlan& Next = Plans[Last];
			if (Next.bNewKey)
			{
				const int Fifths = Bars[Last].Fifths ? Bars[Last].Fifths : Next.OldFifths;
				for (int Staff = 0; Staff < 2; ++Staff) PutKey(S, Staff, Next.Clef[Staff], Fifths, X + .7f, Bars[Last].Fifths == 0);
				X += KeyWidth(Fifths) + .6f;
			}
			if (NewMeter(Last)) { PutTime(S, Bars[Last], X + .3f); X += 2.4f; }
		}
		for (int Staff = 0; Staff < 2; ++Staff)
			for (int i = -2; i <= 2; ++i) Stroke(S, Start, MiddleOf(Staff) + i, X, MiddleOf(Staff) + i, .12f);

		DrawTies(S, First, Last);
		DrawSlurs(S, First, Last);
		DrawTuplets(S, First, Last);
		for (int b = First; b < Last; ++b)
			for (FChord& Chord : Plans[b].Chords) { On = Chord.Staff; Attach(S, Chord, true); }
		On = -1;
		DrawOctaves(S, First, Last);
		DrawSigns(S, First, Last);
		DrawEndings(S, First, Last);
		if (Setting.bNumbers)
			for (int b = First; b < (bPage ? First + 1 : Last); ++b)
			{
				FItem Count;
				Count.Kind = FItem::Text; Count.Code = uint32_t(BarNumber(Bars, b)); Count.X = BarX[b - First] + .15f;
				Count.Y = std::min(Top, Sky[0].Highest(Count.X, Count.X + 2.5f)) - 1.65f;
				if (Count.Code) S.Items.push_back(Count);
			}
		return S;
	}

	float StemX(const FChord& Chord) const { return Chord.bUp ? Chord.X + (HeadWidth - StemWidth / 2) * Chord.Scale() : Chord.X + StemWidth / 2 * Chord.Scale(); }

	/** The straight edge that the stems of a group reach. */
	struct FRail { float X, Y, Slope; float At(float To) const { return Y + Slope * (To - X); } };
	FRail Rail(const std::vector<FChord*>& Group, int Levels) const
	{
		const float Scale = Group[0]->Scale();
		const auto Edge = [&](const FChord* Chord) { return YOf(*Chord, Chord->bUp ? Chord->Offsets.back() : Chord->Offsets.front()); };
		const float X0 = StemX(*Group.front()), X1 = StemX(*Group.back());
		const bool bUp = Group[0]->bUp;
		const bool bMixed = std::any_of(Group.begin(), Group.end(), [&](const FChord* Chord) { return Chord->bUp != bUp; });
		if (bMixed)
		{
			// Stems from both sides meet between the heads.
			float High = -1e6f, Low = 1e6f;
			for (const FChord* Chord : Group) if (Chord->bUp) Low = std::min(Low, Edge(Chord)); else High = std::max(High, Edge(Chord));
			return {X0, (High + Low) / 2, 0};
		}
		const float Way = bUp ? -1.f : 1.f, Reach = (2.7f + (Levels - 1) * BeamStep) * Scale;
		float Slope = std::max(-1.f, std::min(1.f, (Edge(Group.back()) - Edge(Group.front())) * .5f)) / std::max(1.f, X1 - X0);
		Slope = std::max(-.2f, std::min(.2f, Slope));
		float Base = bUp ? 1e6f : -1e6f;
		for (const FChord* Chord : Group)
		{
			float Need = Edge(Chord) + Way * Reach;
			// Notes far off the staff keep their beam within its reach.
			if (!Chord->bGrace && bPage) Need = bUp ? std::min(Need, Chord->Middle + .5f) : std::max(Need, Chord->Middle - .5f);
			Need -= Slope * (StemX(*Chord) - X0);
			Base = bUp ? std::min(Base, Need) : std::max(Base, Need);
		}
		return {X0, Base, Slope};
	}

	void DrawBeams(FSystem& S, FBarPlan& Plan, const FBar& Bar)
	{
		for (FChord& Chord : Plan.Chords)
		{
			if (Chord.bRest || Chord.bBeamed) continue;
			const float High = YOf(Chord, Chord.Offsets.back()), Low = YOf(Chord, Chord.Offsets.front()), Mid = Chord.Middle;
			float Length = Chord.bGrace ? 2.6f : 3.5f + std::max(0, Chord.Type - 4) * .75f;
			if (Chord.Tremolo && !Chord.Shake) Length = std::max(Length, 2.6f + .75f * Chord.Tremolo + (Chord.Type >= 3 ? 1.2f : 0));
			Chord.StemEnd = Chord.bUp ? High - Length : Low + Length;
			if (!Chord.bGrace && (!Chord.Forced || bPage)) Chord.StemEnd = Chord.bUp ? std::min(Chord.StemEnd, Mid) : std::max(Chord.StemEnd, Mid);
		}
		for (std::vector<FChord*>& Group : Groups(Plan, Bar))
		{
			const float Scale = Group[0]->Scale();
			int Most = 3;
			bool bCross = false;
			for (FChord* Chord : Group) { Most = std::max(Most, Chord->Type); bCross |= Chord->Staff != Group[0]->Staff; }
			const FRail Edge = Rail(Group, Most - 2);
			for (FChord* Chord : Group) { Chord->StemEnd = Edge.At(StemX(*Chord)); Chord->bCrosses = bCross; }
			On = bCross ? -1 : Group[0]->Staff;
			const float Way = Group[0]->bUp ? -1.f : 1.f, Half = StemWidth / 2 * Scale;
			const auto Joined = [&](size_t i)       // strokes between a note and the next
			{
				const int Both = std::min(Group[i]->Type, Group[i + 1]->Type) - 2;
				const int Shown = bPage || Group[i]->bGrace ? std::min(Group[i]->BeamRight, Group[i + 1]->BeamLeft) : Both;
				return Shown > 0 ? std::min(Shown, Both) : Both;
			};
			for (int Level = 1; Level <= Most - 2; ++Level)
			{
				const float Down = -Way * (BeamWidth / 2 + (Level - 1) * BeamStep) * Scale;
				for (size_t i = 0; i < Group.size(); ++i)
				{
					if (Group[i]->Type - 2 < Level) continue;
					const float A = StemX(*Group[i]);
					const bool bOnward = i + 1 < Group.size() && Joined(i) >= Level, bBack = i > 0 && Joined(i - 1) >= Level;
					if (bOnward)
					{
						const float B = StemX(*Group[i + 1]);
						Stroke(S, A - Half, Edge.At(A) + Down, B + Half, Edge.At(B) + Down, BeamWidth * Scale, Group[i + 1]->Heads[0], FItem::Beam);
					}
					else if (!bBack)
					{
						const bool bRight = i == 0 || (bPage && Group[i]->BeamRight > Group[i]->BeamLeft && i + 1 < Group.size());
						const float B = A + (bRight ? 1.1f : -1.1f) * Scale;
						Stroke(S, std::min(A, B), Edge.At(std::min(A, B)) + Down, std::max(A, B), Edge.At(std::max(A, B)) + Down, BeamWidth * Scale, Group[i]->Heads[0], FItem::Beam);
					}
				}
			}
			On = -1;
		}
		DrawShakes(S, Plan);
	}

	/** Strokes between the two chords of a tremolo. Both show the length of the whole. */
	void DrawShakes(FSystem& S, FBarPlan& Plan)
	{
		for (size_t i = 0; i < Plan.Chords.size(); ++i)
		{
			FChord& A = Plan.Chords[i];
			if (A.Shake != 1 || A.bRest) continue;
			FChord* B = nullptr;
			for (size_t k = i + 1; k < Plan.Chords.size() && !B; ++k)
				if (Plan.Chords[k].Shake == 2 && Plan.Chords[k].Voice == A.Voice && Plan.Chords[k].Beat > A.Beat + Eps) B = &Plan.Chords[k];
			if (!B) continue;
			const int Strokes = std::max(1, A.Tremolo), Note = B->Heads[0];
			On = A.Staff == B->Staff ? A.Staff : -1;
			if (A.Type == 0)
			{
				// Whole notes have no stems to reach. The strokes float between the heads.
				const auto Mid = [](const FChord& Chord) { return (YOf(Chord, Chord.Offsets.front()) + YOf(Chord, Chord.Offsets.back())) / 2; };
				const float X0 = A.X + 2.1f, X1 = B->X - .5f - (B->Left > 0 ? B->Left - .2f : 0), Y0 = Mid(A), Y1 = Mid(*B);
				const float Slope = std::max(-1.f, std::min(1.f, (Y1 - Y0) * .4f)), Y = (Y0 + Y1) / 2 - Slope / 2 - (Strokes - 1) * BeamStep / 2;
				for (int k = 0; k < Strokes; ++k) Stroke(S, X0, Y + k * BeamStep, X1, Y + k * BeamStep + Slope, BeamWidth, Note, FItem::Beam);
			}
			else
			{
				std::vector<FChord*> Pair = {&A, B};
				const FRail Edge = Rail(Pair, Strokes);
				const float X0 = StemX(A), X1 = StemX(*B), Way = A.bUp ? 1.f : -1.f;
				A.StemEnd = Edge.At(X0); B->StemEnd = Edge.At(X1);
				A.bBeamed = B->bBeamed = true;
				// Strokes beyond those of the note value stand clear of the stems. Half notes have none of their own.
				const int Own = A.Type == 1 ? Strokes : std::max(0, A.Type - 2);
				for (int k = 0; k < Strokes; ++k)
				{
					const float In = k < Own ? -StemWidth / 2 : .8f, Down = Way * (BeamWidth / 2 + k * BeamStep);
					Stroke(S, X0 + In, Edge.At(X0 + In) + Down, X1 - In, Edge.At(X1 - In) + Down, BeamWidth, Note, FItem::Beam);
				}
			}
			On = -1;
		}
	}

	void DrawRolls(FSystem& S, const FBarPlan& Plan)
	{
		// Draw one continuous roll to the left of the widest accidental stack.
		std::set<const FChord*> Done;
		for (const FChord& C : Plan.Chords)
		{
			if (C.bRest || !(C.Signs & Performer::Arpeggio) || Done.count(&C)) continue;
			float X = C.X - C.Left + .5f;
			float High = YOf(C, C.Offsets.back()) - .55f, Low = YOf(C, C.Offsets.front()) + .55f;
			if (C.RollNumber)
				for (const FChord& D : Plan.Chords)
				{
					if (D.bRest || D.RollNumber != C.RollNumber || std::abs(C.Beat - D.Beat) > Eps || C.GraceOrder != D.GraceOrder) continue;
					X = std::min(X, D.X - D.Left + .5f);
					High = std::min(High, YOf(D, D.Offsets.back()) - .55f);
					Low = std::max(Low, YOf(D, D.Offsets.front()) + .55f);
					Done.insert(&D);
				}
			Stroke(S, X, High, X, Low, 1, C.Heads.front(), FItem::Wave);
		}
	}

	void DrawChord(FSystem& S, FChord& Chord)
	{
		const int First = Chord.Heads.empty() ? -1 : Chord.Heads[0];
		if (Chord.bRest)
		{
			const float Moved = Chord.Place < 90 ? Chord.Place : Chord.Forced * 2.f;
			float Y = Chord.Middle - Moved;
			static const uint32_t Rests[7] = {0xE4E3, 0xE4E4, 0xE4E5, 0xE4E6, 0xE4E7, 0xE4E8, 0xE4E9};
			const FBounds B = BoundsOf(Rests[Chord.Type]);
			// Another voice's beam pushes it out of the way, a whole space at a time.
			for (int Pass = 0; Pass < 5; ++Pass)
			{
				float Way = 0;
				for (const FItem& I : S.Items)
				{
					if (I.Kind != FItem::Beam || I.X > Chord.X + B.Right || I.X2 < Chord.X || I.X2 <= I.X) continue;
					const float At = I.Y + (I.Y2 - I.Y) * (Chord.X + B.Right / 2 - I.X) / (I.X2 - I.X);
					if (At + I.Size / 2 > Y - B.Up && At - I.Size / 2 < Y + B.Down) Way = Chord.Forced ? -float(Chord.Forced) : At > Y ? -1.f : 1.f;
				}
				if (Way == 0) break;
				Y += Way;
			}
			Chord.Top = Y - B.Up; Chord.Bottom = Y + B.Down;
			Put(S, Rests[Chord.Type], Chord.X, Chord.Type == 0 ? Y - 1 : Y, First);
			for (int d = 0; d < Chord.Dots; ++d) Put(S, 0xE1E7, Chord.X + HeadWidth + .3f + d * .55f, Y - .5f, First);
			Attach(S, Chord, false);
			return;
		}
		const float Scale = Chord.Scale();
		const uint32_t Head = Chord.bGrace || Chord.Type >= 2 ? 0xE0A4 : Chord.Type == 1 ? 0xE0A3 : 0xE0A2;
		// Heads a step apart go on both sides of the stem.
		std::vector<float> Side(Chord.Heads.size(), 0);
		const int N = int(Chord.Heads.size());
		for (int i = 1; i < N; ++i)
		{
			const int k = Chord.bUp ? i : N - 1 - i, Before = Chord.bUp ? k - 1 : k + 1;
			if (std::abs(Chord.Offsets[k] - Chord.Offsets[Before]) <= 1 && Side[Before] == 0) Side[k] = (Chord.bUp ? HeadWidth - StemWidth : -HeadWidth + StemWidth) * Scale;
		}
		std::set<int> Dotted;
		for (int k = 0; k < N; ++k)
		{
			const int Offset = Chord.Offsets[k], Note = Chord.Heads[k];
			const float X = Chord.X + Side[k], Y = YOf(Chord, Offset);
			const float Over = .35f * Scale, Wide = (Chord.Type == 0 && !Chord.bGrace ? 1.69f : HeadWidth) * Scale;
			for (int Line = 6; Line <= Offset; Line += 2) Stroke(S, X - Over, YOf(Chord, Line), X + Wide + Over, YOf(Chord, Line), .16f, Note);
			for (int Line = -6; Line >= Offset; Line -= 2) Stroke(S, X - Over, YOf(Chord, Line), X + Wide + Over, YOf(Chord, Line), .16f, Note);
			Put(S, Head, X, Y, Note, Scale, true);
			if (Chord.Marks[k] != 9) Put(S, AccidentalGlyph(Chord.Marks[k]), Chord.X + Chord.MarkX[k] * Scale, Y, Note, Scale);
			int Space = Offset % 2 == 0 ? Offset + 1 : Offset;
			if (Chord.Dots && !Dotted.insert(Space).second) Dotted.insert(Space -= 2);
			for (int d = 0; d < Chord.Dots; ++d)
				Put(S, 0xE1E7, Chord.X + *std::max_element(Side.begin(), Side.end()) + ((Chord.Type == 0 ? 1.69f : HeadWidth) + .3f + d * .55f) * Scale, YOf(Chord, Space), Note, Scale);
		}
		Chord.Top = YOf(Chord, Chord.Offsets.back()) - .5f * Scale;
		Chord.Bottom = YOf(Chord, Chord.Offsets.front()) + .5f * Scale;
		if (Chord.HasStem())
		{
			const float X = StemX(Chord);
			const float From = YOf(Chord, Chord.bUp ? Chord.Offsets.front() : Chord.Offsets.back()) + (Chord.bUp ? -.17f : .17f) * Scale;
			// A stem that crosses to a beam of both staves needs no room between them.
			const int Staff = On;
			if (Chord.bCrosses) On = -1;
			Stroke(S, X, From, X, Chord.StemEnd, StemWidth * (Chord.bGrace ? .8f : 1.f), First);
			On = Staff;
			if (Chord.Type >= 3 && !Chord.bBeamed)
				Put(S, 0xE240 + 2 * (std::min(Chord.Type, 6) - 3) + (Chord.bUp ? 0 : 1), X - StemWidth / 2, Chord.StemEnd, First, Scale);
			if (Chord.bSlash)
			{
				const float Way = Chord.bUp ? 1.f : -1.f, Y = Chord.StemEnd + Way * 1.1f;
				Stroke(S, X - .6f, Y + Way * .55f, X + .85f, Y - Way * .55f, .1f, First, FItem::Beam);
			}
			if (Chord.Tremolo && !Chord.Shake)
			{
				const float Tip = Chord.StemEnd + (Chord.bUp ? 1.f : -1.f) * (Chord.Type >= 3 ? (Chord.bBeamed ? (Chord.Type - 2) * BeamStep : 1.2f) : 0);
				const float Near = YOf(Chord, Chord.bUp ? Chord.Offsets.back() : Chord.Offsets.front());
				Put(S, 0xE220 + std::min(Chord.Tremolo, 5) - 1, X, (Tip + Near) / 2 + (Chord.bUp ? -.2f : .2f), First);
			}
			Chord.Top = std::min(Chord.Top, Chord.StemEnd); Chord.Bottom = std::max(Chord.Bottom, Chord.StemEnd);
		}
		else if (Chord.Tremolo && !Chord.Shake)
		{
			const float Half = .37f * Chord.Tremolo + .5f;
			Put(S, 0xE220 + std::min(Chord.Tremolo, 5) - 1, Chord.X + .85f, Chord.Top - Half, First);
			Chord.Top -= 2 * Half;
		}
		Attach(S, Chord, false);
	}

	/** Signs of one chord. Those that touch it come first, and those over its slurs come after. */
	void Attach(FSystem& S, FChord& Chord, bool bOver)
	{
		using namespace Performer;
		constexpr uint32_t Near = Staccato | Tenuto | Staccatissimo | Accent | Marcato;
		constexpr uint32_t Far = Performer::Fermata | Trill | Mordent | InvertedMordent | Turn;
		const uint32_t Signs = Chord.Signs & (bOver ? Far : Near);
		if (!Signs) return;
		const int Note = Chord.Heads.empty() ? -1 : Chord.Heads[0];
		const float Centre = Chord.X + (Chord.bRest ? .55f : HeadWidth / 2 * Chord.Scale());
		if (!bOver)
		{
			const bool bAbove = Chord.Side ? Chord.Side > 0 : Chord.HasStem() ? !Chord.bUp : Chord.Forced ? Chord.Forced > 0 : true;
			const bool bAtStem = Chord.HasStem() && bAbove == Chord.bUp;
			const float Way = bAbove ? -1.f : 1.f;
			float Edge = bAbove ? Chord.Top : Chord.Bottom;
			const float X = bAtStem && Chord.bBeamed ? StemX(Chord) : Centre;
			// The nearest sign stands in a space of the staff, never on a line.
			const auto Next = [&](float Size)
			{
				float Y = Edge + Way * (.35f + Size / 2);
				const float Off = Y - Chord.Middle;
				if (std::abs(Off) < 2.3f && Size < .5f)
				{
					float Slot = std::floor(Off) + .5f;
					if ((Slot - Y + Chord.Middle) * Way < -.01f) Slot += Way;
					Y = Chord.Middle + Slot;
				}
				Edge = Y + Way * Size / 2;
				return Y;
			};
			const auto Sign = [&](uint32_t Above, uint32_t Below, float Wide, float Tall)
			{
				const float Y = Next(Tall);
				Put(S, bAbove ? Above : Below, X - Wide / 2, Y - Way * Tall / 2, Note);
			};
			if (Signs & Staccato) Sign(0xE4A2, 0xE4A3, .34f, .34f);
			if (Signs & Staccatissimo) Sign(0xE4A8, 0xE4A9, .36f, 1.16f);
			if (Signs & Tenuto) Sign(0xE4A4, 0xE4A5, 1.35f, .19f);
			if (Signs & Accent) Sign(0xE4A0, 0xE4A1, 1.36f, .98f);
			if (Signs & Marcato) Sign(0xE4AC, 0xE4AD, .94f, 1.01f);
			(bAbove ? Chord.Top : Chord.Bottom) = Edge;
			return;
		}
		const FSkyline& Line = Sky[Chord.Staff];
		const auto Over = [&](uint32_t Code, float Wide, float Tall, float Under, float X)
		{
			const float Y = std::min(Chord.Middle - 2.4f, Line.Highest(X - Wide / 2 + .1f, X + Wide / 2 - .1f) - .4f) - Under;
			Put(S, Code, X - Wide / 2, Y, Note);
			Chord.Top = std::min(Chord.Top, Y - Tall);
		};
		if (Signs & Mordent) Over(0xE56D, 2.92f, 1.28f, .29f, Centre);
		if (Signs & InvertedMordent) Over(0xE56C, 2.9f, .98f, 0, Centre);
		if (Signs & Trill) Over(0xE566, 2.08f, 1.56f, 0, Centre);
		if (Signs & Turn)
		{
			float X = Centre;
			if (Chord.Signs & DelayedTurn) X = (X + S.XAt(Chord.Beat + Chord.Length)) / 2;
			Over(Chord.Signs & InvertedTurn ? 0xE568 : 0xE567, 1.84f, .87f, 0, X);
		}
		if (Signs & Performer::Fermata)
		{
			if (Chord.Side < 0 && !(Chord.Signs & Near))
				Put(S, 0xE4C1, Centre - 1.21f, std::max(Chord.Middle + 2.4f, Line.Lowest(Centre - 1.1f, Centre + 1.1f) + .4f), Note);
			else Over(0xE4C0, 2.42f, 1.32f, 0, Centre);
		}
	}

	void DrawTies(FSystem& S, int First, int Last)
	{
		for (const FTie& Tie : Ties)
		{
			const FChord &A = *Tie.A, &B = *Tie.B;
			const bool bFrom = A.Bar >= First && A.Bar < Last, bTo = B.Bar >= First && B.Bar < Last;
			if (!bFrom && !bTo) continue;
			const int N = int(A.Heads.size());
			const bool bOver = N > 1 ? Tie.Head * 2 >= N : A.Forced ? A.Forced > 0 : !A.bUp;
			const float Bulge = bOver ? -1.f : 1.f;
			const float X = A.X + HeadWidth * .75f, X2 = B.X + HeadWidth * .25f;
			const float Y = YOf(A, A.Offsets[Tie.Head]) + Bulge * .55f, Y2 = YOf(B, B.Offsets[Tie.Other]) + Bulge * .55f;
			On = bFrom ? A.Staff : B.Staff;
			if (bFrom && bTo) Stroke(S, X, Y, X2, Y2, Bulge, A.Heads[Tie.Head], FItem::Tie);
			else if (bFrom) Stroke(S, X, Y, S.Columns.back().X, Y, Bulge, A.Heads[Tie.Head], FItem::Tie);
			else Stroke(S, std::max(1.f, X2 - 2.2f), Y2, X2, Y2, Bulge, B.Heads[Tie.Other], FItem::Tie);
		}
		On = -1;
	}

	void DrawSlurs(FSystem& S, int First, int Last)
	{
		struct FCurve { const FChord *A, *B; bool bFrom, bTo, bOver; float X0, X1; bool bHead0 = false, bHead1 = false; };
		std::vector<FCurve> Curves;
		for (const Performer::FSheetSlur& Slur : Score.SheetSlurs)
		{
			if (Slur.First < 0 || Slur.Last < 0 || Slur.First >= int(Places.size()) || Slur.Last >= int(Places.size())) continue;
			const FChord *A = Places[Slur.First].first, *B = Places[Slur.Last].first;
			if (!A || !B || A == B || A->Bar >= Last || B->Bar < First) continue;
			FCurve C{A, B, A->Bar >= First, B->Bar < Last, true, 0, 0};
			C.bOver = Slur.Above ? Slur.Above > 0 : A->Forced ? A->Forced > 0 : A->bGrace ? !A->bUp : !A->bUp || !B->bUp;
			const auto Anchor = [&](const FChord& Chord, float Lean)
			{
				const bool bAtStem = Chord.HasStem() && Chord.bUp == C.bOver;
				return bAtStem ? StemX(Chord) + Lean : Chord.X + HeadWidth / 2 * Chord.Scale();
			};
			// The small slur of grace notes, and one of a pair above and below the same chords, keep to the heads inside the stems.
			const auto InsideStem = [&](const FChord& Chord) { return Chord.HasStem() && Chord.bUp == C.bOver && !Chord.Offsets.empty(); };
			bool bPair = false;
			for (const Performer::FSheetSlur& Mate : Score.SheetSlurs)
				bPair |= &Mate != &Slur && Mate.First == Slur.First && Mate.Last == Slur.Last && Mate.Above * Slur.Above < 0;
			C.bHead0 = bPair && InsideStem(*A);
			C.bHead1 = (bPair || (A->bGrace && !B->bGrace && A->Staff == B->Staff)) && InsideStem(*B);
			C.X0 = !C.bFrom ? S.Columns.front().X - 2.2f : C.bHead0 ? A->X + HeadWidth * A->Scale() * (A->bUp ? 1.1f : .6f) : Anchor(*A, .15f);
			C.X1 = !C.bTo ? BarEnd.back() - .4f : C.bHead1 ? B->X + HeadWidth * B->Scale() * (B->bUp ? .4f : -.1f) : Anchor(*B, -.15f);
			if (C.X1 < C.X0 + .5f) continue;
			Curves.push_back(C);
		}
		// Short slurs lie inside long ones.
		std::stable_sort(Curves.begin(), Curves.end(), [](const FCurve& A, const FCurve& B) { return A.X1 - A.X0 < B.X1 - B.X0; });
		struct FDrawn { int Staff; bool bOver; float X0, X1, Y0, Y1, Lift, Other; };
		std::vector<FDrawn> Drawn;
		for (const FCurve& C : Curves)
		{
			const float Way = C.bOver ? -1.f : 1.f, Length = C.X1 - C.X0;
			const auto EdgeOf = [&](const FChord& Chord) { return (C.bOver ? Chord.Top : Chord.Bottom) + Way * .35f; };
			const auto HeadOf = [&](const FChord& Chord) { return YOf(Chord, C.bOver ? Chord.Offsets.back() : Chord.Offsets.front()) + Way * .7f; };
			float Y0 = !C.bFrom ? 0 : C.bHead0 ? HeadOf(*C.A) : EdgeOf(*C.A), Y1 = !C.bTo ? 0 : C.bHead1 ? HeadOf(*C.B) : EdgeOf(*C.B);
			struct FPoint { float X, Y; };
			std::vector<FPoint> Under;
			const bool bOneStaff = C.A->Staff == C.B->Staff;
			for (int b = std::max(First, C.A->Bar); b <= std::min(Last - 1, C.B->Bar); ++b)
				for (const FChord& Chord : Plans[b].Chords)
				{
					if (&Chord == C.A || &Chord == C.B || Chord.bWholeBar || Chord.Staff != C.A->Staff || !bOneStaff) continue;
					// Another voice on the far side of the staff is not under this slur.
					if (Chord.Voice != C.A->Voice && Chord.Voice != C.B->Voice && Chord.Forced && (Chord.Forced > 0) != C.bOver) continue;
					const float X = Chord.X + HeadWidth / 2 * Chord.Scale();
					if (X > C.X0 + .2f && X < C.X1 - .2f) Under.push_back({X, EdgeOf(Chord)});
				}
			for (const FDrawn& Inner : Drawn)
				if (Inner.Staff == C.A->Staff && Inner.bOver == C.bOver && Inner.X1 > C.X0 + .3f && Inner.X0 < C.X1 - .3f)
				{
					// Curves that share an end part there.
					if (std::abs(Inner.X0 - C.X0) < .5f) Y0 = C.bOver ? std::min(Y0, Inner.Y0 - .45f) : std::max(Y0, Inner.Y0 + .45f);
					if (std::abs(Inner.X1 - C.X1) < .5f) Y1 = C.bOver ? std::min(Y1, Inner.Y1 - .45f) : std::max(Y1, Inner.Y1 + .45f);
					for (float T : {.2f, .35f, .5f, .65f, .8f})
					{
						const float X = Inner.X0 + (Inner.X1 - Inner.X0) * ArcPlace(T);
						if (X > C.X0 + .5f && X < C.X1 - .5f) Under.push_back({X, Inner.Y0 + (Inner.Y1 - Inner.Y0) * ArcPlace(T) + ArcRise(T) * (Inner.Lift * (1 - T) + Inner.Other * T) + Way * .4f});
					}
				}
			if (!C.bFrom || !C.bTo)
			{
				// Where the line of music ends the curve is still on its way.
				float Far = C.bFrom ? Y0 : C.bTo ? Y1 : MiddleOf(C.A->Staff) + Way * 3;
				for (const FPoint& P : Under) Far = C.bOver ? std::min(Far, P.Y) : std::max(Far, P.Y);
				Far += Way * .6f;
				if (!C.bFrom) Y0 = Far;
				if (!C.bTo) Y1 = Far;
			}
			const float Base = std::min(2.4f, .75f + .07f * Length), Most = std::min(6.f, 1.6f + .2f * Length);
			float Lift = Base, Other = Base;
			for (FPoint& P : Under)
			{
				// Where along the curve this point stands.
				const float Share = (P.X - C.X0) / Length;
				float Low = 0, High = 1;
				for (int i = 0; i < 14; ++i) { const float Mid = (Low + High) / 2; (ArcPlace(Mid) > Share ? High : Low) = Mid; }
				P.X = Low;
			}
			const auto Need = [&]()
			{
				Lift = Other = Base;
				for (int Pass = 0; Pass < 12; ++Pass)
					for (const FPoint& P : Under)
					{
						const float T = P.X, A = ArcRise(T) * (1 - T), B = ArcRise(T) * T;
						const float Short = Way * (P.Y - (Y0 + (Y1 - Y0) * ArcPlace(T))) - A * Lift - B * Other;
						if (Short <= 0) continue;
						const float Step = Short / std::max(.05f, A * A + B * B);
						Lift += Step * A; Other += Step * B;
					}
			};
			Need();
			for (int i = 0; i < 6 && std::max(Lift, Other) > 1.4f * Base; ++i)
			{
				// Too steep to be drawn well: an end moves out instead, both if need be.
				const float A = std::max(0.f, Lift - 1.4f * Base), B = std::max(0.f, Other - 1.4f * Base);
				if (std::max(Lift, Other) <= Most && i > 1) break;
				Y0 += Way * std::min(.8f, A * .3f); Y1 += Way * std::min(.8f, B * .3f);
				Need();
			}
			Lift = std::min(Lift, Most + 1.5f); Other = std::min(Other, Most + 1.5f);
			On = bOneStaff ? C.A->Staff : -1;
			Stroke(S, C.X0, Y0, C.X1, Y1, Way * Lift, C.bFrom ? C.A->Heads[0] : C.B->Heads.empty() ? -1 : C.B->Heads[0], FItem::Slur, Way * Other);
			Drawn.push_back({C.A->Staff, C.bOver, C.X0, C.X1, Y0, Y1, Way * Lift, Way * Other});
		}
		On = -1;
	}

	/** Dynamics, hairpins, words and pedal signs, clear of everything drawn before them. */
	static float DirectionSize(const FSheetSign& Sign)
	{
		const float Limit = Sign.Text.size() > 10 ? 1.42f : 1.75f;
		return Sign.Size > 0 ? std::min(Sign.Size, Limit) : Limit;
	}

	void DrawSigns(FSystem& S, int First, int Last)
	{
		struct FMark
		{
			const FSheetSign* Sign; int Staff; bool bAbove;
			float X0, X1, Y;                         // Y is the middle of its height
			float Up, Down;
			std::vector<std::pair<uint32_t, float>> Glyphs;
		};
		std::vector<FMark> Marks, Feet;
		const auto At = [&](double Beat, bool bClosing)
		{
			// The end of a line, or of what is printed on it.
			if (Beat > S.End - Eps) return BarEnd.back() - .6f;
			const float X = S.XAt(Beat);
			if (!bClosing) return X;
			for (int b = First + 1; b < Last; ++b) if (std::abs(Bars[b].Beat - Beat) < Eps) return BarX[b - First] - .5f;
			return X - .8f;
		};
		for (const FSheetSign& Sign : Score.SheetSigns)
		{
			const bool bSpan = Sign.Kind == FSheetSign::Grow || Sign.Kind == FSheetSign::Fade;
			if (bSpan ? Sign.Beat > S.End - Eps || Sign.End < S.Start + Eps : Sign.Bar < First || Sign.Bar >= Last) continue;
			FMark M{&Sign, std::min(Sign.Staff, 1), Sign.bAbove, 0, 0, 0, .6f, .6f, {}};
			const float X = At(Sign.Beat, false);
			switch (Sign.Kind)
			{
			case FSheetSign::Dynamic:
			{
				M.Glyphs = DynamicGlyphs(Sign.Text);
				float Wide = 0;
				for (const auto& Glyph : M.Glyphs) Wide += Glyph.second;
				if (M.Glyphs.empty()) Wide = WordsWidth(Sign.Text, 2);
				M.X0 = X - std::min(Wide / 2, 1.3f);
				if (Sign.Bar > First) M.X0 = std::max(M.X0, BarX[Sign.Bar - First] + .75f);      // not across the bar line
				M.X1 = M.X0 + Wide; M.Up = 1.15f; M.Down = 1.05f;
				break;
			}
			case FSheetSign::Grow: case FSheetSign::Fade:
				M.X0 = Sign.Beat < S.Start - Eps ? S.Columns.front().X - 1.5f : X - .3f;
				M.X1 = At(Sign.End, true);
				if (M.X1 < M.X0 + 1.2f) M.X1 = M.X0 + 1.2f;
				break;
			case FSheetSign::Words:
			{
				const float Size = DirectionSize(Sign);
				M.X0 = std::max(Sign.Shift ? X + Sign.Shift : X - .5f, .2f); M.X1 = M.X0 + WordsWidth(Sign.Text, Size);
				M.Up = Size * .55f; M.Down = Size * (Sign.Text.find_first_of("gjpqy") != std::string::npos ? .47f : .27f);
				break;
			}
			case FSheetSign::Fermata:
			{
				float Near = X;
				for (size_t k = 0; k < BarEnd.size(); ++k) if (std::abs(Bars[First + k].Beat + Bars[First + k].Length - Sign.Beat) < Eps) Near = BarEnd[k];
				M.X0 = Near - 1.2f; M.X1 = Near + 1.2f; M.Up = M.Down = .7f;
				break;
			}
			case FSheetSign::Segno: M.X0 = X - 1.1f; M.X1 = X + 1.1f; M.Up = M.Down = 1.6f; break;
			case FSheetSign::Coda: M.X0 = X - 1.9f; M.X1 = X + 1.9f; M.Up = M.Down = 2.1f; break;
			case FSheetSign::Pedal: M.X0 = X - .9f; M.X1 = X + 3.1f; Feet.push_back(M); continue;
			case FSheetSign::PedalUp: M.X0 = Sign.Beat > S.End - Eps ? BarEnd.back() - 1.9f : X - 1.6f; M.X1 = M.X0 + 1.8f; Feet.push_back(M); continue;
			}
			const float Mid = MiddleOf(M.Staff), Inner = M.bAbove ? Mid - 2 : Mid + 2;
			const bool bBetween = M.Staff == 0 ? !M.bAbove : M.bAbove;
			// Words name the line they stand on, other signs their middle.
			const float Rise = Sign.Kind == FSheetSign::Words && Sign.Height ? (DirectionSize(Sign)) * .27f : 0;
			M.Y = Sign.Height ? Mid - Sign.Height - Rise : bBetween ? (MiddleOf(0) + MiddleOf(1)) / 2 : Inner + (M.bAbove ? -2.f : 2.f);
			// Never farther from its own staff than room was made for.
			const float Air = Rise > 0 ? .1f : .3f, Far = Sign.Kind == FSheetSign::Words ? 8.f : 5.f;
			M.Y = M.bAbove ? std::max(std::min(M.Y, Inner - M.Down - Air), Inner - Far) : std::min(std::max(M.Y, Inner + M.Up + Air), Inner + Far);
			Marks.push_back(M);
		}
		std::stable_sort(Marks.begin(), Marks.end(), [](const FMark& A, const FMark& B)
		{
			return A.Staff != B.Staff ? A.Staff < B.Staff : A.bAbove != B.bAbove ? A.bAbove < B.bAbove : A.X0 < B.X0;
		});
		for (size_t i = 0; i < Marks.size();)
		{
			// Signs that follow each other closely share a line.
			size_t End = i + 1;
			while (End < Marks.size() && Marks[End].Staff == Marks[i].Staff && Marks[End].bAbove == Marks[i].bAbove &&
				Marks[End].X0 - Marks[End - 1].X1 < 2.5f && std::abs(Marks[End].Y - Marks[End - 1].Y) < 1.8f && Marks[End].Sign->Kind <= FSheetSign::Fade && Marks[End - 1].Sign->Kind <= FSheetSign::Fade) ++End;
			float Y = 0;
			for (size_t k = i; k < End; ++k)
			{
				Y += Marks[k].Y / (End - i);
				if (k + 1 < End && Marks[k].X1 > Marks[k + 1].X0 - .3f)
				{
					// A hairpin gives way to the letters beside it.
					if (Marks[k + 1].Sign->Kind != FSheetSign::Dynamic) Marks[k + 1].X0 = std::min(Marks[k].X1 + .3f, Marks[k + 1].X1 - 1);
					else if (Marks[k].Sign->Kind != FSheetSign::Dynamic) Marks[k].X1 = std::max(Marks[k + 1].X0 - .3f, Marks[k].X0 + 1);
				}
			}
			for (size_t k = i; k < End; ++k)
			{
				const FMark& M = Marks[k];
				const float Air = M.Sign->Kind == FSheetSign::Words ? .5f : .35f, From = M.X0 - (M.Glyphs.empty() ? 0 : .6f);      // the foot of an f
				Y = M.bAbove ? std::min(Y, Sky[M.Staff].Highest(From, M.X1) - Air - M.Down) : std::max(Y, Sky[M.Staff].Lowest(From, M.X1) + Air + M.Up);
			}
			for (size_t k = i; k < End; ++k)
			{
				const FMark& M = Marks[k];
				const FSheetSign& Sign = *M.Sign;
				const size_t BeginMark = S.Items.size();
				On = -1;
				switch (Sign.Kind)
				{
				case FSheetSign::Dynamic:
				{
					float X = M.X0;
					for (const auto& Glyph : M.Glyphs) { Put(S, Glyph.first, X, Y + .5f); X += Glyph.second; }
					if (M.Glyphs.empty()) Write(S, Sign.Text, X, Y + .6f, 2, FItem::Italic);
					break;
				}
				case FSheetSign::Grow: case FSheetSign::Fade:
				{
					const double Long = std::max(1e-6, Sign.End - Sign.Beat);
					const float A = float((std::max(Sign.Beat, S.Start) - Sign.Beat) / Long), B = float((std::min(Sign.End, S.End) - Sign.Beat) / Long);
					const float Open0 = .6f * (Sign.Kind == FSheetSign::Grow ? A : 1 - A), Open1 = .6f * (Sign.Kind == FSheetSign::Grow ? B : 1 - B);
					for (float Side : {-1.f, 1.f}) Stroke(S, M.X0, Y + Side * Open0, M.X1, Y + Side * Open1, .14f, -1, FItem::Beam);
					break;
				}
				case FSheetSign::Words:
				{
					const bool bHeading = M.bAbove && M.Staff == 0;
					// Section headings (including variation names) use the same Source Serif 4 as analysis.
					// Keep genuine italic performance directions in the notation's italic face.
					const bool bVariation = bHeading && (Sign.Text.rfind("Var ", 0) == 0 || Sign.Text.rfind("Var.", 0) == 0 || Sign.Text.rfind("Variation", 0) == 0);
					const FItem::EStyle Style = bVariation ? FItem::AnalysisBold
						: Sign.Style == FSheetSign::Unknown ? (bHeading ? FItem::AnalysisBold : FItem::Italic)
						: Sign.Style & FSheetSign::Italic ? FItem::Italic : Sign.Style & FSheetSign::Bold ? FItem::AnalysisBold : FItem::Analysis;
					Write(S, Sign.Text, M.X0, Y + (DirectionSize(Sign)) * .27f, DirectionSize(Sign), Style);
					break;
				}
				case FSheetSign::Fermata: Put(S, M.bAbove ? 0xE4C0 : 0xE4C1, M.X0, Y + (M.bAbove ? .66f : -.66f)); break;
				case FSheetSign::Segno: Put(S, 0xE047, M.X0, Y + 1.5f); break;
				case FSheetSign::Coda: Put(S, 0xE048, M.X0, Y + 1.5f); break;
				default: break;
				}
				for (size_t j = BeginMark; j < S.Items.size(); ++j)
					S.Items[j].RevealBeat = std::max(S.Start, Sign.Beat);
				Sky[M.Staff].Add(M.X0, M.X1, Y - M.Up, Y + M.Down);
			}
			i = End;
		}
		// Pedal signs stand on one line under the music.
		float Foot = MiddleOf(1) + 5.4f;
		for (const FMark& M : Feet) Foot = std::max(Foot, Sky[1].Lowest(M.X0, M.X1) + 2.6f);
		On = 1;
		std::stable_sort(Feet.begin(), Feet.end(), [](const FMark& A, const FMark& B) { return A.X0 < B.X0; });
		float Free = 0;
		for (const FMark& M : Feet)
		{
			const float X = std::max(M.X0, Free);
			Put(S, M.Sign->Kind == FSheetSign::Pedal ? 0xE650 : 0xE655, X, Foot, -1, .85f);
			S.Items.back().RevealBeat = M.Sign->Beat;
			Free = X + (M.X1 - M.X0) * .85f + .2f;
		}
		On = -1;
	}

	/** Brackets over first and second endings. */
	void DrawEndings(FSystem& S, int First, int Last)
	{
		struct FBracket { int From, To; float Y; };
		std::vector<FBracket> Brackets;
		for (int b = First; b < Last; ++b)
		{
			if (!Bars[b].Ending) continue;
			int To = b;
			while (To + 1 < Last && !Bars[To].bEndingStop && Bars[To + 1].Ending == Bars[b].Ending && !Bars[To + 1].bEndingStart) ++To;
			Brackets.push_back({b, To, 0});
			b = To;
		}
		for (FBracket& B : Brackets) B.Y = std::min(TrebleMiddle - 3.2f, Sky[0].Highest(BarX[B.From - First], BarEnd[B.To - First]) - .5f) - 1.9f;
		for (size_t i = 1; i < Brackets.size(); ++i) if (Brackets[i].From == Brackets[i - 1].To + 1) Brackets[i].Y = std::min(Brackets[i].Y, Brackets[i - 1].Y);
		for (size_t i = Brackets.size(); i-- > 1;) if (Brackets[i].From == Brackets[i - 1].To + 1) Brackets[i - 1].Y = Brackets[i].Y;
		On = 0;
		for (const FBracket& B : Brackets)
		{
			const FBar &From = Bars[B.From], &To = Bars[B.To];
			const float X0 = B.From == First ? S.Columns.front().X - 1.2f : BarX[B.From - First] + .1f, X1 = BarEnd[B.To - First] - .25f;
			Stroke(S, X0, B.Y, X1, B.Y, .16f);
			if (From.bEndingStart || B.From > First) Stroke(S, X0, B.Y, X0, B.Y + 1.9f, .16f);
			if (To.bEndingStop && !To.bEndingOpen) Stroke(S, X1, B.Y, X1, B.Y + 1.9f, .16f);
			if (!From.bEndingStart) continue;
			std::string Text;
			for (int Pass = 0; Pass < 9; ++Pass) if (From.Ending >> Pass & 1) Text += (Text.empty() ? "" : ", ") + std::to_string(Pass + 1);
			Write(S, Text + ".", X0 + .45f, B.Y + 1.75f, 1.9f, FItem::Upright);
		}
		On = -1;
	}

	/** The groups of a bar that share a tuplet number, whatever the source says about them: one for each count, so the same
	 *  rhythm always comes out the same. A group runs from one plain division of the bar to the next. */
	std::vector<FTuplet> FindTuplets(FBarPlan& Plan, const FBar& Bar) const
	{
		const auto Divisor = [](int A, int B) { while (B) { const int C = A % B; A = B; B = C; } return A; };
		// Three in the time of two inside three in the time of two. Nobody prints a nine for it.
		const auto Inner = [](const FChord& C) { return C.Actual == 9 && C.Normal == 4; };
		const auto Kind = [&](const FChord& C)
		{
			const int By = Divisor(C.Actual, C.Normal);
			return Inner(C) ? std::make_pair(-3, 2) : std::make_pair(C.Actual / By, C.Normal / By);
		};
		const double From = std::abs(Bar.Length * 16 - std::round(Bar.Length * 16)) < .03 ? Bar.Beat : Bar.Beat + Bar.Length - std::ceil(Bar.Length);
		const auto Plain = [&](double Beat, bool bInner) { const double At = (Beat - From) * (bInner ? 1.5 : 1) * 16; return std::abs(At - std::round(At)) < .03; };

		// A voice is a line, and so are voices that a beam joins across the staves.
		std::map<int, int> Into;
		const auto Root = [&](int Key) { while (Into.count(Key) && Into[Key] != Key) Key = Into[Key]; return Key; };
		const auto Key = [](const FChord& C) { return C.Staff * 1000000 + (C.bSix ? 0 : C.Voice); };
		std::map<int, const FChord*> Beams;
		for (const FChord& C : Plan.Chords)
			if (C.Group >= 0 && !C.bGrace)
			{
				const auto Found = Beams.emplace(C.Group, &C);
				if (!Found.second && Root(Key(*Found.first->second)) != Root(Key(C))) Into[Root(Key(C))] = Root(Key(*Found.first->second));
			}
		std::map<int, std::vector<FChord*>> Lines;
		for (FChord& C : Plan.Chords) if (!C.bGrace && !C.bWholeBar) Lines[Root(Key(C))].push_back(&C);

		std::vector<FTuplet> Out, Parts;
		const auto Add = [&](std::vector<FTuplet>& To, const std::vector<FChord*>& Set)
		{
			FTuplet T;
			T.Set = Set;
			T.Start = Set.front()->Beat; T.End = Set.back()->Beat + Set.back()->Length;
			T.bInner = Inner(*Set.front());
			T.Number = std::abs(Kind(*Set.front()).first);
			for (const FChord* C : Set) T.Type = std::max(T.Type, C->Type);
			To.push_back(T);
		};
		const auto Split = [&](const std::vector<FChord*>& Line, std::vector<FTuplet>& Rest)
		{
			std::vector<FChord*> Set;
			double Sum = 0;
			const auto Close = [&](bool bFull) { if (!Set.empty()) Add(bFull && Set.size() > 1 ? Out : Rest, Set); Set.clear(); Sum = 0; };
			for (FChord* C : Line)
			{
				if (C->Actual == C->Normal || C->Shake) { Close(false); continue; }
				if (!Set.empty() && (Kind(*C) != Kind(*Set[0]) || !Follows(*Set.back(), *C))) Close(false);
				Set.push_back(C);
				Sum += C->Length;
				// Two in the time of three end on a plain division at every note.
				if (Kind(*C).second % 3 == 0)
				{
					int Least = 0;
					for (const FChord* D : Set) Least = std::max(Least, D->Type);
					if (Sum > Kind(*C).second * Nominal(Least, 0) - .01) Close(true);
				}
				else if (Plain(C->Beat + C->Length, Inner(*C))) Close(Plain(Set[0]->Beat, Inner(*C)));
			}
			Close(false);
		};
		for (const auto& Line : Lines) Split(Line.second, Parts);

		// What one voice begins another may end, first on its own staff, then between the hands.
		for (const bool bHands : {false, true})
		{
			std::vector<FTuplet> Left;
			for (size_t i = 0; i < Parts.size(); ++i)
			{
				if (Parts[i].Set.empty()) continue;
				std::vector<FTuplet*> Chain = {&Parts[i]};
				const bool bInner = Parts[i].bInner;
				while (!Plain(Chain.front()->Start, bInner) || !Plain(Chain.back()->End, bInner))
				{
					FTuplet* More = nullptr;
					const bool bBefore = !Plain(Chain.front()->Start, bInner);
					for (FTuplet& T : Parts)
						if (!T.Set.empty() && !More && Kind(*T.Set[0]) == Kind(*Parts[i].Set[0]) && (bHands || T.Set[0]->Staff == Parts[i].Set[0]->Staff)
							&& std::find(Chain.begin(), Chain.end(), &T) == Chain.end()
							&& std::abs(bBefore ? T.End - Chain.front()->Start : T.Start - Chain.back()->End) < .004) More = &T;
					if (!More) break;
					Chain.insert(bBefore ? Chain.begin() : Chain.end(), More);
				}
				if (Chain.size() > 1 && Plain(Chain.front()->Start, bInner) && Plain(Chain.back()->End, bInner))
				{
					std::vector<FChord*> Whole;
					for (FTuplet* T : Chain) { Whole.insert(Whole.end(), T->Set.begin(), T->Set.end()); T->Set.clear(); }
					Add(Out, Whole);
				}
				else if (!bHands || Parts[i].Set.size() > 1) Left.push_back(Parts[i]);
				if (Chain.size() == 1 || !Parts[i].Set.empty()) Parts[i].Set.clear();
			}
			Parts = Left;
		}
		for (FTuplet& T : Parts) { T.bWhole = false; Out.push_back(T); }

		// Two threes under one beam are a six.
		const auto Alike = [](const FTuplet& T)
		{
			return std::all_of(T.Set.begin(), T.Set.end(), [&](const FChord* C) { return C->Type == T.Type && !C->Dots && (!C->bRest || C == T.Set[0]); });
		};
		const auto BeamOf = [](const FTuplet& T)
		{
			int Group = -1;
			for (const FChord* C : T.Set) if (!C->bRest) { if (C->Group < 0 || (Group >= 0 && C->Group != Group)) return -1; Group = C->Group; }
			return Group;
		};
		std::stable_sort(Out.begin(), Out.end(), [](const FTuplet& A, const FTuplet& B) { return A.Start < B.Start - .004; });
		for (size_t i = 0; i < Out.size(); ++i)
		{
			FTuplet& A = Out[i];
			if (A.Set.size() != 3 || A.Number != 3 || !Alike(A) || BeamOf(A) < 0) continue;
			const double Span = A.End - A.Start, At = (A.Start - From) / (2 * Span);
			if (std::abs(At - std::round(At)) > .01) continue;
			for (size_t k = i + 1; k < Out.size(); ++k)
			{
				FTuplet& B = Out[k];
				if (B.Set.size() != 3 || B.Number != 3 || B.bInner != A.bInner || B.Type != A.Type || !Alike(B) || B.Set[0]->bRest || BeamOf(B) != BeamOf(A) || std::abs(B.Start - A.End) > .004) continue;
				A.Set.insert(A.Set.end(), B.Set.begin(), B.Set.end());
				A.End = B.End;
				A.Number = 6;
				Out.erase(Out.begin() + k);
				break;
			}
		}
		for (FTuplet& T : Out)
		{
			const int Group = BeamOf(T);
			T.bShort = Alike(T) && T.Type >= 3 && T.Set.size() == size_t(T.Number);
			T.bEven = Group >= 0 && Alike(T) && T.Set.size() == size_t(T.Number)
				&& std::count_if(Plan.Chords.begin(), Plan.Chords.end(), [&](const FChord& C) { return !C.bGrace && C.Group == Group; })
					== std::count_if(T.Set.begin(), T.Set.end(), [](const FChord* C) { return !C->bRest; });
			// Its own strokes set it apart from longer notes under the same beam.
			T.bClear = Group >= 0 && Alike(T) && T.Set.size() == size_t(T.Number) && !T.Set[0]->bRest
				&& std::none_of(Plan.Chords.begin(), Plan.Chords.end(), [&](const FChord& C)
				{
					return !C.bGrace && C.Group == Group && C.Type >= T.Type && (Follows(C, *T.Set.front()) || Follows(*T.Set.back(), C));
				});
		}
		// One number for voices that count the same beat of a staff. The one that needs no bracket speaks for the others.
		for (FTuplet& T : Out)
			for (const FTuplet& Other : Out)
			{
				if (&T == &Other || !Other.bShown || T.Set[0]->Staff != Other.Set[0]->Staff || T.bInner != Other.bInner || (T.Number % 3 != Other.Number % 3)
					|| Other.Start > T.Start + .004 || Other.End < T.End - .004) continue;
				const double More = (Other.End - Other.Start) - (T.End - T.Start);
				if (T.Number != Other.Number && !(T.Number == 3 && Other.Number == 6)) continue;
				if (More < .004 && (T.bEven != Other.bEven ? T.bEven : &T < &Other)) continue;
				if (More > .004 && T.bWhole && !(T.Number == 3 && Other.Number == 6)) continue;
				if (More < .004 && !Other.bWhole && T.bWhole) continue;
				T.bShown = false;
				break;
			}
		return Out;
	}

	/** Which numbers a line of music needs. Equal short notes are understood once they have been counted, until other
	 *  short notes come between. Mixed values and rests keep their bracket. */
	void DrawTuplets(FSystem& S, int First, int Last)
	{
		struct FMoment { double Beat; FTuplet* Tuplet; };
		std::vector<FTuplet*> Show;
		for (int Staff = 0; Staff < 2; ++Staff)
		{
			std::vector<FMoment> Moments;
			for (int b = First; b < Last; ++b)
			{
				for (FTuplet& T : Tuplets[b]) if (T.Set[0]->Staff == Staff) Moments.push_back({T.Start, &T});
				for (const FChord& C : Plans[b].Chords)
					if (C.Staff == Staff && IsShort(C) && C.Actual == C.Normal
						&& std::none_of(Tuplets[b].begin(), Tuplets[b].end(), [&](const FTuplet& T) { return T.Set[0]->Staff == Staff && T.Start < C.Beat + C.Length - Eps && T.End > C.Beat + Eps; }))
						Moments.push_back({C.Beat, nullptr});
			}
			std::stable_sort(Moments.begin(), Moments.end(), [](const FMoment& A, const FMoment& B) { return A.Beat < B.Beat - Eps; });
			std::set<std::tuple<int, int, bool>> Known;
			for (const FMoment& M : Moments)
			{
				if (!M.Tuplet) { Known.clear(); continue; }
				const FTuplet& T = *M.Tuplet;
				if (!T.bShown) continue;
				const bool bHidden = (T.Set[0]->Tuplet & FSheetNote::TupletHidden) != 0;
				if (T.bShort)
				{
					// A count of another kind has to be told apart again.
					for (auto It = Known.begin(); It != Known.end();)
						It = std::get<2>(*It) == T.bInner && *It != std::make_tuple(T.Number, T.Type, T.bInner) ? Known.erase(It) : std::next(It);
					if (!Known.emplace(T.Number, T.Type, T.bInner).second) continue;
				}
				// After a mixed group the next even one is counted again.
				else if (T.Type >= 3) Known.erase(std::make_tuple(T.Number, T.Type, T.bInner));
				if (!bHidden) Show.push_back(M.Tuplet);
			}
		}
		if (Show.empty()) return;

		// Everything that stands on the line already, in small boxes.
		struct FBox { float X0, Y0, X1, Y1; };
		std::vector<FBox> Ink;
		for (const FItem& I : S.Items)
		{
			if (I.Kind == FItem::Glyph)
			{
				const FBounds B = BoundsOf(I.Code);
				Ink.push_back({I.X + B.Left * I.Size, I.Y - B.Up * I.Size, I.X + B.Right * I.Size, I.Y + B.Down * I.Size});
			}
			else if (I.Kind == FItem::Wave) Ink.push_back({I.X - .3f, I.Y, I.X + .3f, I.Y2});
			else if (I.Kind == FItem::Line && std::abs(I.X2 - I.X) > .8f * S.Width) continue;      // a staff line. The staves come next
			else if (I.Kind == FItem::Line || I.Kind == FItem::Beam || I.Kind == FItem::Tie || I.Kind == FItem::Slur)
			{
				const bool bCurve = I.Kind == FItem::Tie || I.Kind == FItem::Slur;
				const float Lift = I.Kind == FItem::Slur ? I.Size : bCurve ? LiftOf(I) : 0, Other = I.Kind == FItem::Slur ? I.Size2 : Lift, Half = bCurve ? .15f : I.Size / 2;
				const int Steps = 1 + int(std::abs(I.X2 - I.X) * 2);
				float X = I.X, Y = I.Y;
				for (int k = 1; k <= Steps; ++k)
				{
					const float T = float(k) / Steps, Part = bCurve ? ArcPlace(T) : T;
					const float To = I.X + (I.X2 - I.X) * Part, At = I.Y + (I.Y2 - I.Y) * Part + (bCurve ? ArcRise(T) * (Lift * (1 - T) + Other * T) : 0);
					Ink.push_back({std::min(X, To) - (I.X == I.X2 ? Half : 0), std::min(Y, At) - Half, std::max(X, To) + (I.X == I.X2 ? Half : 0), std::max(Y, At) + Half});
					X = To; Y = At;
				}
			}
		}
		for (int Staff = 0; Staff < 2; ++Staff) Ink.push_back({0, MiddleOf(Staff) - 2, S.Width, MiddleOf(Staff) + 2});
		const auto Free = [&](float X0, float X1, float Y0, float Y1)
		{
			return std::none_of(Ink.begin(), Ink.end(), [&](const FBox& B) { return B.X0 < X1 && B.X1 > X0 && B.Y0 < Y1 && B.Y1 > Y0; });
		};
		// Inner counts stand closer to the notes than outer ones.
		std::stable_sort(Show.begin(), Show.end(), [](const FTuplet* A, const FTuplet* B) { return A->End - A->Start < B->End - B->Start - .004; });
		for (const FTuplet* T : Show)
		{
			bool bCross = false;
			int Up = 0;
			float Top = 1e6f, Bottom = -1e6f;
			for (const FChord* C : T->Set)
			{
				bCross |= C->Staff != T->Set[0]->Staff;
				if (C->bRest) continue;
				Up += C->bUp ? 1 : -1;
				Top = std::min(Top, C->bUp ? C->StemEnd : YOf(*C, C->Offsets.back()) - .6f);
				Bottom = std::max(Bottom, C->bUp ? YOf(*C, C->Offsets.front()) + .6f : C->StemEnd);
			}
			if (Top > 1e5f) continue;
			const bool bBracket = !T->bClear;
			const float X0 = T->Set.front()->X, X1 = T->Set.back()->X + HeadWidth, Centre = (X0 + X1) / 2;
			const float Half = bBracket ? std::max((X1 - X0) / 2, 1.3f) : T->Number >= 10 ? 1.3f : .75f;
			const bool bAbove = bCross || Up >= 0;
			// On the side of the beam if there is room, else on the other.
			const auto Look = [&](bool bOver)
			{
				const float Way = bOver ? -1.f : 1.f;
				float Y = bOver ? Top : Bottom;
				if (!bBracket && bOver == bAbove && !bCross)
				{
					// A slanting beam is nearer in the middle than at its end.
					const FChord &A = *T->Set.front(), &B = *T->Set.back();
					Y = A.bRest ? Y : (A.StemEnd + B.StemEnd) / 2;
				}
				Y += Way * .3f;
				for (int k = 0; k < 60; ++k, Y += Way * .2f)
					if (Free(Centre - Half, Centre + Half, bOver ? Y - 1.4f : Y, bOver ? Y : Y + 1.4f)) break;
				return Y;
			};
			float Over = Look(true), Middle = Centre;
			const float Under = bCross ? 1e6f : Look(false);
			if (bCross && !bBracket)
			{
				// A beam between the staves keeps its number beside it, in the nearest gap between the stems.
				float Best = 4;
				for (float Aside = -3; Aside <= 3; Aside += .25f)
					for (float Way : {-1.f, 1.f})
						for (float Gap = .3f; Gap < 2; Gap += .2f)
						{
							const float X = Centre + Aside, Edge = T->Set.front()->StemEnd + Way * Gap + (Way > 0 ? 1.4f : 0);
							if (Gap + std::abs(Aside) >= Best || !Free(X - Half, X + Half, Edge - 1.4f, Edge)) continue;
							Best = Gap + std::abs(Aside); Over = Edge; Middle = X;
						}
			}
			const float Near = bAbove ? Top - Over : Under - Bottom, Far = bAbove ? Under - Bottom : Over < 1e5f ? Top - Over : 1e6f;
			const bool bOver = Near > Far + 2.5f ? !bAbove : bAbove;
			const float Y = bOver ? Over : Under + 1.4f;
			const int Note = T->Set.back()->Heads.empty() ? -1 : T->Set.back()->Heads[0];
			const size_t Before = S.Items.size();
			On = T->Set[0]->Staff;
			for (const FChord* C : T->Set) if (bOver && C->Staff == 0) On = 0;
			if (T->Number >= 10) Put(S, 0xE880 + T->Number / 10, Middle - 1.f, Y, Note, .9f);
			Put(S, 0xE880 + T->Number % 10, Middle - (T->Number >= 10 ? 0 : .5f), Y, Note, .9f);
			if (bBracket)
			{
				const float Line = Y - .6f, Hook = bOver ? .6f : -.6f;
				if (Middle - .9f > X0) { Stroke(S, X0, Line, Middle - .9f, Line, .12f, Note); Stroke(S, Middle + .9f, Line, X1, Line, .12f, Note); }
				Stroke(S, X0, Line, X0, Line + Hook, .12f, Note);
				Stroke(S, X1, Line, X1, Line + Hook, .12f, Note);
			}
			On = -1;
			if (S.Items.size() > Before) Ink.push_back({Middle - Half, Y - 1.4f, Middle + Half, Y});
		}
	}

	void DrawOctaves(FSystem& S, int First, int Last)
	{
		for (int Staff = 0; Staff < 2; ++Staff)
		{
			std::vector<const FChord*> Run;
			const auto Close = [&]()
			{
				if (Run.empty()) return;
				const int Way = Run[0]->Octave;
				const bool bUp = Way > 0;
				float Y = MiddleOf(Staff) + (bUp ? -3.f : 3.f);
				for (const FChord* Chord : Run)
				{
					const float High = std::min(YOf(*Chord, Chord->Offsets.back()) - .6f, Chord->Type && Chord->bUp ? Chord->StemEnd : 1e6f);
					const float Low = std::max(YOf(*Chord, Chord->Offsets.front()) + .6f, Chord->Type && !Chord->bUp ? Chord->StemEnd : -1e6f);
					Y = bUp ? std::min(Y, High - .4f) : std::max(Y, Low + 1.9f);
				}
				const float X0 = Run.front()->X, X1 = Run.back()->X + HeadWidth + .3f;
				const float Right = std::max(X1, X0 + 3.1f);
				Y = bUp ? std::min(Y, Sky[Staff].Highest(X0 - .3f, Right) - .5f) : std::max(Y, Sky[Staff].Lowest(X0 - .3f, Right) + 1.9f);
				On = Staff;
				Put(S, std::abs(Way) > 1 ? (bUp ? 0xE514 : 0xE51D) : bUp ? 0xE511 : 0xE51C, X0 - .3f, Y, Run[0]->Heads[0], .85f);
				if (X1 > X0 + 3.4f)
				{
					Stroke(S, X0 + 3.1f, Y - .6f, X1, Y - .6f, .12f, Run.back()->Heads[0], FItem::Dash);
					Stroke(S, X1, Y - .6f, X1, Y + (bUp ? .2f : -1.4f), .12f, Run.back()->Heads[0]);
				}
				On = -1;
				Run.clear();
			};
			for (int b = First; b < Last; ++b)
			{
				for (const FChord& Chord : Plans[b].Chords)
				{
					if (Chord.Staff != Staff || Chord.bRest) continue;
					if (!Run.empty() && Chord.Octave != Run[0]->Octave) Close();
					if (Chord.Octave) Run.push_back(&Chord);
				}
				// A page draws one line across its bars.
				if (!bPage) Close();
			}
			Close();
		}
	}
};
}

float LiftOf(const FItem& Tie) { return Tie.Size * std::max(.8f, std::min(1.7f, (Tie.X2 - Tie.X) * .12f)); }

float FSystem::XAt(double Beat) const
{
	if (Columns.empty()) return 0;
	for (size_t i = 1; i < Columns.size(); ++i)
		if (Beat < Columns[i].Beat)
		{
			const FColumn &A = Columns[i - 1], &B = Columns[i];
			const double X = std::max(0., (Beat - A.Beat) / std::max(1e-6, B.Beat - A.Beat));
			return float(A.X + X * (B.X - A.X));
		}
	return Columns.back().X;
}

double FSystem::BeatAt(float X) const
{
	if (Columns.empty()) return Start;
	if (X <= Columns[0].X) return Columns[0].Beat;
	for (size_t i = 1; i < Columns.size(); ++i)
		if (X < Columns[i].X)
		{
			const FColumn &A = Columns[i - 1], &B = Columns[i];
			return A.Beat + (B.Beat - A.Beat) * (X - A.X) / std::max(1e-4f, B.X - A.X);
		}
	return Columns.back().Beat;
}

std::vector<FSystem> Layout(const FScore& Score, float Width, const FSetting& Setting)
{
	return FEngraver(Score, Setting).Run(Width);
}

std::vector<FSystem> Layout(const std::vector<FSheetNote>& Notes, const std::vector<FBar>& Bars, float Width, const FSetting& Setting)
{
	FScore Score;
	Score.Sheet = Notes;
	Score.Bars = Bars;
	return Layout(Score, Width, Setting);
}

int BarNumber(const std::vector<FBar>& Bars, int Index)
{
	const double Full = Bars.empty() ? 0 : Bars[0].Meter > 0 ? Bars[0].Meter : Bars.size() > 1 ? Bars[1].Length : 0;
	return Index + (Bars.size() > 1 && Bars[0].Length < Full - Eps ? 0 : 1);
}

int GuessKey(const std::vector<FPlayed>& Notes)
{
	double Weight[12] = {};
	for (const FPlayed& Note : Notes) Weight[((Note.Pitch % 12) + 12) % 12] += std::min(Note.Length, 2.);
	int Best = 0;
	double Most = -1;
	for (int Fifths : {0, 1, -1, 2, -2, 3, -3, 4, -4, 5, -5, 6})
	{
		double Sum = 0;
		for (int k = -1; k < 6; ++k) Sum += Weight[(((Fifths + k) * 7) % 12 + 12) % 12];
		if (Sum > Most * 1.0001 + 1e-9) { Most = Sum; Best = Fifths; }
	}
	return Best;
}

std::vector<FSheetNote> Transcribe(const std::vector<FPlayed>& Played, const std::vector<FBar>& Bars)
{
	std::vector<FSheetNote> Out;
	if (Played.empty() || Bars.empty()) return Out;
	const double End = Bars.back().Beat + Bars.back().Length;
	const auto BarOf = [&](double Beat)
	{
		auto It = std::upper_bound(Bars.begin(), Bars.end(), Beat + 1e-4, [](double B, const FBar& X) { return B < X.Beat; });
		return size_t(std::max<ptrdiff_t>(0, It - Bars.begin() - 1));
	};

	// Find the simplest subdivision that explains the attacks in each beat.
	std::map<int, std::vector<double>> Attacks;
	for (const FPlayed& Note : Played) Attacks[int(std::floor(Note.Beat + .06))].push_back(Note.Beat);
	std::map<int, int> Grid;
	for (const auto& Beat : Attacks)
	{
		static const std::pair<int, double> Choices[] = {{4, 0.}, {3, .02}, {8, .03}, {6, .035}};
		double Best = 1e9;
		for (const auto& Choice : Choices)
		{
			double Error = 0;
			for (double At : Beat.second) Error += std::abs(At - std::round(At * Choice.first) / Choice.first);
			Error = Error / Beat.second.size() + Choice.second;
			if (Error < Best - 1e-9) { Best = Error; Grid[Beat.first] = Choice.first; }
		}
	}
	const auto Snap = [&](double Beat)
	{
		const auto It = Grid.find(int(std::floor(Beat + .06)));
		const int G = It == Grid.end() ? 4 : It->second;
		return std::make_pair(std::round(Beat * G) / G, 1. / G);
	};

	struct FGroup { double Beat, End; int Voice; std::vector<const FPlayed*> Notes; };
	for (int Staff = 0; Staff < 2; ++Staff)
	{
		std::map<long long, std::vector<FGroup>> Moments;
		std::vector<double> Onsets;
		for (const FPlayed& Note : Played) if (Note.Staff == Staff) Onsets.push_back(Snap(Note.Beat).first);
		std::sort(Onsets.begin(), Onsets.end());
		// Two lengths are two voices where the music goes on under the longer one.
		const auto Parted = [&](double A, double B)
		{
			const auto Next = std::lower_bound(Onsets.begin(), Onsets.end(), std::min(A, B) - .02);
			return Next != Onsets.end() && *Next < std::max(A, B) - .2;
		};
		for (const FPlayed& Note : Played)
		{
			if (Note.Staff != Staff) continue;
			const auto On = Snap(Note.Beat);
			if (On.first > End - .05) continue;
			const auto Off = Snap(Note.Beat + Note.Length);
			const double Stop = std::max(On.first + On.second, Off.first);
			auto& Here = Moments[std::llround(On.first * 960)];
			// One chord unless a note is held clearly longer than the rest.
			FGroup* Same = nullptr;
			for (FGroup& Group : Here) if (std::abs(Group.End - Stop) < 1 && !Parted(Group.End, Stop)) { Same = &Group; break; }
			if (!Same && Here.size() > 1) Same = &Here.back();
			if (!Same) { Here.push_back({On.first, Stop, 0, {}}); Same = &Here.back(); }
			Same->Notes.push_back(&Note);
			Same->End = std::max(Same->End, Stop);
		}

		// Two voices at most. A third line shortens what it interrupts.
		std::vector<FGroup> Lines[2];
		const auto MeanPitch = [](const FGroup& Group) { double Sum = 0; for (const FPlayed* Note : Group.Notes) Sum += Note->Pitch; return Sum / Group.Notes.size(); };
		// A line goes on where it stopped and near its last notes, so that a held note does not take over the run beside it.
		const auto Strain = [&](const FGroup& Group, int v)
		{
			if (Lines[v].empty()) return .2 + .01 * v;
			const FGroup& Last = Lines[v].back();
			if (Last.End >= Group.Beat + .5 || Last.Beat > Group.Beat - 1e-4) return 1e3;
			return std::abs(Last.End - Group.Beat) + std::abs(MeanPitch(Last) - MeanPitch(Group)) * .03;
		};
		for (auto& Moment : Moments)
		{
			auto& Here = Moment.second;
			if (Here.size() == 2)
			{
				const double Kept = Strain(Here[0], 0) + Strain(Here[1], 1), Turned = Strain(Here[0], 1) + Strain(Here[1], 0);
				const bool bNew = Lines[0].empty() || Lines[1].empty() || std::abs(Kept - Turned) < .02;
				if (bNew ? MeanPitch(Here[0]) < MeanPitch(Here[1]) : Turned < Kept) std::swap(Here[0], Here[1]);
			}
			for (FGroup& Group : Here)
			{
				int Voice = -1;
				if (Here.size() == 2 && Strain(Group, int(&Group - Here.data())) < 1e3) Voice = int(&Group - Here.data());
				else if (std::min(Strain(Group, 0), Strain(Group, 1)) < 1e3) Voice = Strain(Group, 1) < Strain(Group, 0) ? 1 : 0;
				if (Voice < 0) Voice = Lines[0].back().Beat < Group.Beat - 1e-4 && Lines[0].back().End <= Lines[1].back().End ? 0 : 1;
				if (!Lines[Voice].empty() && Lines[Voice].back().Beat > Group.Beat - 1e-4)
				{
					auto& Into = Lines[Voice].back().Notes;
					Into.insert(Into.end(), Group.Notes.begin(), Group.Notes.end());
					continue;
				}
				if (!Lines[Voice].empty()) Lines[Voice].back().End = std::min(Lines[Voice].back().End, Group.Beat);
				Lines[Voice].push_back(Group);
			}
		}
		// The second voice alone is the first, but it changes over only where a beat begins or after a silence.
		for (size_t i = 0; i < Lines[1].size();)
		{
			const FGroup Group = Lines[1][i];
			const auto At = std::lower_bound(Lines[0].begin(), Lines[0].end(), Group.Beat, [](const FGroup& A, double Beat) { return A.Beat < Beat; });
			if ((At != Lines[0].end() && At->Beat < Group.End - 1e-3) || (At != Lines[0].begin() && (At - 1)->End > Group.Beat + 1e-3)
				|| (i && std::abs(Lines[1][i - 1].End - Group.Beat) < 1e-3 && std::floor(Lines[1][i - 1].Beat + 1e-3) == std::floor(Group.Beat + 1e-3))) { ++i; continue; }
			Lines[0].insert(At, Group);
			Lines[1].erase(Lines[1].begin() + i);
		}

		// Bars where a second voice has something of its own.
		for (int v = 0; v < 2; ++v)
		{
			auto& Line = Lines[v];
			// Close the small gaps that come from lifting a finger.
			for (size_t i = 0; i < Line.size(); ++i)
			{
				const double Next = i + 1 < Line.size() ? Line[i + 1].Beat : Bars[BarOf(Line[i].Beat)].Beat + Bars[BarOf(Line[i].Beat)].Length;
				const double Gap = Next - Line[i].End;
				if (Gap > 0 && (Gap < .26 || Gap < (Next - Line[i].Beat) * .4) && Next - Line[i].Beat <= 4.01) Line[i].End = Next;
				Line[i].End = std::min(Line[i].End, End);
			}

			const auto Write = [&](double From, double To, const FGroup* Group)
			{
				bool bContinued = false;
				while (From < To - 1e-3)
				{
					const FBar& Bar = Bars[BarOf(From)];
					double Stop = std::min(To, Bar.Beat + Bar.Length);
					if (Stop < From + 1e-3) break;
					FSheetNote Value;
					const double In = From - Bar.Beat, Beat = std::floor(In + 1e-3), Part = In - Beat;
					const bool bThirds = std::abs(Part * 4 - std::round(Part * 4)) > .02 && std::abs(Part * 8 - std::round(Part * 8)) > .02;
					// Rests and triplets do not run over a beat.
					if (Part > 1e-3 && (bThirds || !Group)) Stop = std::min(Stop, Bar.Beat + Beat + 1);
					if (!ValueOf(Stop - From, Value) || (Value.Actual > 1 && Stop - From > 1))
					{
						const double Edge = Bar.Beat + Beat + 1;
						if (Part > 1e-3 && Edge < Stop - 1e-3) Stop = Edge;
						else
						{
							double Longest = 0;
							for (int Type = 0; Type < 6; ++Type) if (Nominal(Type, 0) <= Stop - From + 1e-3) { Longest = Nominal(Type, 0); break; }
							if (Longest > 0) Stop = From + Longest;
						}
						ValueOf(Stop - From, Value);
					}
					Value.Beat = From; Value.Length = Stop - From;
					Value.Staff = Staff; Value.Voice = v + 1;
					if (!Group)
					{
						Value.bRest = true;
						Value.bWholeBar = Value.Length > Bar.Length - 1e-3;
						Out.push_back(Value);
					}
					else for (const FPlayed* Note : Group->Notes)
					{
						FSheetNote Item = Value;
						Item.Pitch = Note->Pitch; Item.Hand = Note->Hand;
						Item.Stroke = Note->Stroke;
						Item.At = Note->Beat; Item.AtEnd = Note->Beat + Note->Length;
						Item.bContinued = bContinued;
						Item.bTie = Stop < To - 1e-3;
						Spell(Item, Bar.Fifths);
						Out.push_back(Item);
					}
					bContinued = true;
					From = Stop;
				}
			};
			double At = 0;
			for (const FGroup& Group : Line)
			{
				if (v == 0) Write(At, Group.Beat, nullptr);
				Write(Group.Beat, Group.End, &Group);
				At = std::max(At, Group.End);
			}
			if (v == 0 && !Line.empty()) Write(At, End, nullptr);
		}
	}
	std::stable_sort(Out.begin(), Out.end(), [](const FSheetNote& A, const FSheetNote& B) { return A.Beat < B.Beat - 1e-4; });
	return Out;
}
}
