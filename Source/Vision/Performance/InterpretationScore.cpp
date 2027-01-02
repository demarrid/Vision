#include "Performance/InterpretationParts.h"
#include "Performance/Strokes.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <unordered_map>

// Reading a score before playing it: voices, phrases, harmony, written levels, and the numbers the model sees.

namespace Interpretation
{
using namespace Performer;
using Performer::FEvent;
constexpr double Eps = 4e-3;

float FLevels::Plain(int Hand, double Beat) const
{
	float L = 4;
	for (auto It = std::upper_bound(Line[Hand].begin(), Line[Hand].end(), Beat + Eps, [](double B, const FPoint& P) { return B < P.Beat; }); It != Line[Hand].begin();) { L = (--It)->Level; break; }
	return L;
}

FLevels::FLevels(const ScoreMap::FEnriched& Text)
{
	auto Marks = Text.Score.Dynamics;
	bAny = !Marks.empty();
	for (const auto& [Beat, Level] : Text.Feel)
		if (std::none_of(Marks.begin(), Marks.end(), [&](const FDynamic& D) { return std::abs(D.Beat - Beat) < 2.1; })) Marks.push_back({Beat, 0, 0, Level, false});
	std::stable_sort(Marks.begin(), Marks.end(), [](const FDynamic& A, const FDynamic& B) { return A.Beat < B.Beat; });
	for (size_t i = 0; i < Marks.size();)
	{
		// Two different marks at one moment are for different hands. Otherwise one mark speaks for both.
		size_t End = i + 1;
		while (End < Marks.size() && Marks[End].Beat < Marks[i].Beat + .26) ++End;
		const FDynamic* Upper = &Marks[i], *Lower = &Marks[i];
		for (size_t k = i + 1; k < End; ++k)
			if (Marks[k].Level != Marks[i].Level) (Marks[k].Staff > Marks[i].Staff || (Marks[k].Staff == Marks[i].Staff && !Marks[k].bAbove) ? Lower : Upper) = &Marks[k];
		Line[0].push_back({Upper->Beat, Upper->Level});
		Line[1].push_back({Lower->Beat, Lower->Level});
		i = End;
	}
	auto Written = Text.Score.Hairpins;
	std::stable_sort(Written.begin(), Written.end(), [](const FHairpin& A, const FHairpin& B) { return A.Start < B.Start; });
	double Covered = -1;
	for (const auto& P : Written)
	{
		if (P.Start < Covered - .1) continue;     // the same sign read twice
		Covered = P.End;
		FPin Pin{P.Start, P.End, {}, {}};
		for (int Hand = 0; Hand < 2; ++Hand)
		{
			auto& L = Line[Hand];
			Pin.From[Hand] = Plain(Hand, P.Start);
			const float Way = P.bGrow ? 1.f : -1.f;
			auto Goal = std::find_if(L.begin(), L.end(), [&](const FPoint& Q) { return Q.Beat > P.Start + .3 && Q.Beat < P.End + 1.05; });
			float To = Goal != L.end() ? Goal->Level : Pin.From[Hand] + Way;
			// A misread sign must not turn a crescendo into a drop.
			if ((To - Pin.From[Hand]) * Way < 0) To = Pin.From[Hand] + .7f * Way;
			Pin.To[Hand] = std::clamp(To, 0.f, 7.f);
			// With nothing written at its end it moves one level and stays there.
			if (Goal == L.end()) L.insert(std::upper_bound(L.begin(), L.end(), P.End, [](double B, const FPoint& Q) { return B < Q.Beat; }), {P.End, Pin.To[Hand]});
		}
		Pins.push_back(Pin);
	}
}

float FLevels::At(int Hand, double Beat, float Grow) const
{
	Hand = Hand > 0;
	auto It = std::upper_bound(Pins.begin(), Pins.end(), Beat, [](double B, const FPin& P) { return B < P.Start; });
	if (It != Pins.begin())
	{
		const FPin& P = *(It - 1);
		if (Beat < P.End && Beat > P.Start)
		{
			const float X = float((Beat - P.Start) / std::max(Eps, P.End - P.Start));
			return P.From[Hand] + (P.To[Hand] - P.From[Hand]) * Grow * X * (.65f + .35f * X);
		}
	}
	return Plain(Hand, Beat);
}

int FLevels::Way(double Beat) const
{
	auto It = std::upper_bound(Pins.begin(), Pins.end(), Beat, [](double B, const FPin& P) { return B < P.Start; });
	if (It == Pins.begin()) return 0;
	const FPin& P = *(It - 1);
	return Beat < P.End ? (P.To[0] > P.From[0] ? 1 : -1) : 0;
}

double FAnalysis::Seconds(double Beat) const
{
	auto B = std::upper_bound(Nominal.begin() + 1, Nominal.end() - 1, Beat, [](double X, const FBeatPoint& P) { return X < P.Beat; });
	const auto& A = *(B - 1);
	return A.Time + (Beat - A.Beat) * (B->Time - A.Time) / std::max(1e-9, B->Beat - A.Beat);
}

int FAnalysis::BarAt(double Beat) const
{
	const auto& Bars = Text.Score.Bars;
	if (Bars.empty()) return int(std::floor(Beat / 4 + Eps));
	auto It = std::upper_bound(Bars.begin(), Bars.end(), Beat + Eps, [](double B, const FBar& X) { return B < X.Beat; });
	return It == Bars.begin() ? 0 : int(It - Bars.begin()) - 1;
}

static FBar BarOf(const FAnalysis& A, double Beat)
{
	const auto& Bars = A.Text.Score.Bars;
	const int i = A.BarAt(Beat);
	if (Bars.empty()) { FBar B; B.Beat = i * 4.; return B; }
	return Bars[i];
}

// --- Voices -----------------------------------------------------------------------------------------------------------

static void Roles(FAnalysis& A)
{
	auto& N = A.Notes;
	std::vector<int> Held[2];
	int Lead = -1;
	std::vector<float> Lengths;
	for (const auto& Note : N) Lengths.push_back(float(Note.Length));
	std::nth_element(Lengths.begin(), Lengths.begin() + Lengths.size() / 2, Lengths.end());
	const double Usual = std::max(.05f, Lengths[Lengths.size() / 2]);
	std::map<int, int> LastOf[2];
	for (auto& E : A.Events)
	{
		const int End = E.First + E.Count;
		for (int H = 0; H < 2; ++H)
		{
			Held[H].erase(std::remove_if(Held[H].begin(), Held[H].end(), [&](int i) { return N[i].Beat + N[i].Length < E.Beat + .05; }), Held[H].end());
			int Mine = 0, k = 0;
			for (int i = E.First; i < End; ++i) Mine += N[i].Hand == H;
			for (int i = E.First; i < End; ++i) if (N[i].Hand == H) { N[i].Together = Mine; N[i].Rank = Mine > 1 ? float(k++) / (Mine - 1) : 1.f; }
		}
		// The melody is the note that stands out: high, long, marked. A figure moving under a held melody note accompanies it.
		int Best = -1;
		double Top = -1e9;
		for (int i = E.First; i < End; ++i)
		{
			const auto& Note = N[i];
			const double S = .045 * (Note.Pitch - 60) + .42 * std::clamp(std::log2(Note.Length / Usual), -2., 3.) + (Note.Hand == 0 ? .5 : 0) + (i == End - 1 ? .35 : 0)
				+ (Note.Marks & (Accent | Marcato | Tenuto) ? .5 : 0) + (Lead >= 0 && std::abs(Note.Pitch - N[Lead].Pitch) <= 4 ? .35 : 0);
			if (S > Top) { Top = S; Best = i; }
		}
		if (Lead >= 0 && Best >= 0)
		{
			const auto& Old = N[Lead];
			const double Left = Old.Beat + Old.Length - E.Beat;
			if (Left > .05 && N[Best].Pitch < Old.Pitch + (N[Best].Length < Old.Length * .6 ? 3 : 0) && N[Best].Length < Old.Length * .8) Best = -1;
		}
		if (Best >= 0) { N[Best].bMelody = true; Lead = Best; }
		int Floor = 999;
		for (int H = 0; H < 2; ++H) for (int i : Held[H]) Floor = std::min(Floor, N[i].Pitch);
		if (E.Count > 0 && !N[E.First].bMelody && N[E.First].Pitch <= Floor && N[E.First].Pitch < 62) N[E.First].bBass = true;
		for (int i = E.First; i < End; ++i) Held[N[i].Hand].push_back(i);
	}
	// Neighbours in a voice, and keys struck twice in a row.
	std::map<int, std::vector<int>> Line;
	std::map<int, int> Key;
	for (int i = 0; i < int(N.size()); ++i)
	{
		auto& Note = N[i];
		auto& L = Line[Note.Part * 64 + Note.Hand * 32 + std::min(Note.Voice, 31)];
		if (!L.empty() && N[L.front()].Event != Note.Event)
		{
			int Near = L.front();
			for (int j : L) if (std::abs(N[j].Pitch - Note.Pitch) < std::abs(N[Near].Pitch - Note.Pitch)) Near = j;
			Note.Before = Near;
			for (int j : L) if (N[j].Next < 0) N[j].Next = i;
			L.clear();
		}
		else if (!L.empty()) for (int j : L) { Note.Before = N[j].Before; break; }
		L.push_back(i);
		const auto Old = Key.find(Note.Pitch);
		if (Old != Key.end() && Note.Beat - N[Old->second].Beat < 1.3 && Note.Beat - N[Old->second].Beat - N[Old->second].Length < .3) Note.bRepeat = true;
		Key[Note.Pitch] = i;
	}
	struct FSlur { double End = -1; };
	std::unordered_map<int, FSlur> Slurs;
	for (const auto& Note : N) if (Note.Slur >= 0) { auto& S = Slurs[Note.Slur]; S.End = std::max(S.End, Note.Beat); }
	for (auto& Note : N) Note.bSlurEnd = Note.Slur >= 0 && Note.Beat > Slurs[Note.Slur].End - Eps;
}

// --- Harmony ----------------------------------------------------------------------------------------------------------

static void Harmonies(FAnalysis& A)
{
	const auto& N = A.Notes;
	const int Count = int(A.Events.size());
	for (int e = 0; e < Count; ++e)
	{
		double Was[12] = {}, Now[12] = {};
		const double Beat = A.Events[e].Beat;
		const auto Gather = [&](int From, int Step, double* Out)
		{
			for (int k = From; k >= 0 && k < Count && std::abs(A.Events[k].Beat - Beat) < 1 + Eps && (Step > 0 || k < e); k += Step)
				for (int i = A.Events[k].First; i < A.Events[k].First + A.Events[k].Count; ++i)
					Out[N[i].Pitch % 12] += std::min(1.5, N[i].Length + .15) * (N[i].bBass ? 1.7 : 1);
		};
		Gather(e, 1, Now); Gather(e - 1, -1, Was);
		double AB = 0, AA = 1e-9, BB = 1e-9;
		for (int p = 0; p < 12; ++p) { AB += Was[p] * Now[p]; AA += Was[p] * Was[p]; BB += Now[p] * Now[p]; }
		A.Events[e].Change = e ? float(1 - AB / std::sqrt(AA * BB)) : 1.f;
	}
}

// --- Phrases ----------------------------------------------------------------------------------------------------------

static void FindPhrases(FAnalysis& A)
{
	const auto& N = A.Notes;
	auto& E = A.Events;
	const int Count = int(E.size());
	std::vector<double> Force(Count, 0);
	double Sounding = 0, MelodyEnd = 0, MelodyLength = 0;
	std::vector<double> Lengths;
	for (const auto& Note : N) if (Note.bMelody) Lengths.push_back(Note.Length);
	if (Lengths.empty()) Lengths.push_back(1);
	std::nth_element(Lengths.begin(), Lengths.begin() + Lengths.size() / 2, Lengths.end());
	const double Usual = Lengths[Lengths.size() / 2];
	const auto& Arcs = A.Text.Arcs;
	size_t Section = 0, Piece = 0;
	std::vector<double> Dynamics;
	for (const auto& D : A.Text.Score.Dynamics) Dynamics.push_back(D.Beat);
	std::sort(Dynamics.begin(), Dynamics.end());
	bool bHeld = false;
	for (int e = 0; e < Count; ++e)
	{
		const double B = E[e].Beat;
		double S = 0;
		if (e) S += 1.2 * std::clamp(B - Sounding, 0., 1.);
		if (B - MelodyEnd > .4) S += .8;
		if (MelodyLength >= std::max(1., 2.5 * Usual) && B > MelodyEnd - .1) S += .6;
		if (bHeld) S += 1;
		bool bStart = false, bCross = false;
		for (auto It = std::lower_bound(Arcs.begin(), Arcs.end(), B - 24, [](const ScoreMap::FArc& X, double Y) { return X.Start < Y; }); It != Arcs.end() && It->Start < B + .1; ++It)
		{
			if (std::abs(It->Start - B) < .1 && It->End > B + .9) bStart = true;
			if (It->Start < B - .1 && It->End > B + .1 && It->Staff == 0) bCross = true;
		}
		S += (bStart ? .7 : 0) - (bCross ? .9 : 0);
		if (std::abs(B - BarOf(A, B).Beat) < Eps) S += .5;
		const auto D = std::lower_bound(Dynamics.begin(), Dynamics.end(), B - .3);
		if (D != Dynamics.end() && *D < B + .3) S += .3;
		while (Section + 1 < A.Sections.size() && A.Sections[Section] <= B + Eps) { if (e && A.Sections[Section] > E[e-1].Beat + Eps) S += 3; ++Section; }
		while (Piece + 1 < A.Pieces.size() && A.Pieces[Piece] <= B + Eps) { if (e && A.Pieces[Piece] > E[e-1].Beat + Eps) S += 50; ++Piece; }
		E[e].Piece = int(Piece) - 1;
		Force[e] = S;
		bHeld = false;
		for (int i = E[e].First; i < E[e].First + E[e].Count; ++i)
		{
			Sounding = std::max(Sounding, N[i].Beat + N[i].Length);
			if (N[i].bMelody) { MelodyEnd = N[i].Beat + N[i].Length; MelodyLength = N[i].Length; }
			bHeld |= (N[i].Marks & Fermata) != 0;
		}
		E[e].bSilentAfter = e + 1 == Count || E[e+1].Beat - Sounding > .4;
	}
	std::vector<int> Doors{0};
	for (int e = 1; e < Count; ++e) if (Force[e] > .3) Doors.push_back(e);
	std::vector<double> Best(Doors.size() + 1, -1e18);
	std::vector<int> From(Doors.size() + 1, 0);
	Best[0] = 0;
	for (size_t j = 1; j <= Doors.size(); ++j)
	{
		const double To = j < Doors.size() ? E[Doors[j]].Beat : A.End;
		for (size_t i = j; i-- > 0;)
		{
			const double B = E[Doors[i]].Beat, L = To - B;
			const FBar Bar = BarOf(A, B);
			const double Aim = std::clamp(Bar.Length * 4, 4., 20.);
			// About as long as a breath allows, and not longer than twelve seconds or so.
			const double Seconds = A.Seconds(To) - A.Seconds(B);
			const double Off = std::log2(std::max(.1, L) / Aim), Late = std::max(0., std::log2(std::max(.1, Seconds) / 12));
			const double Gain = Best[i] - .7 * Off * Off - 1.5 * Late + (j < Doors.size() ? Force[Doors[j]] - .75 : 0);
			if (Gain > Best[j]) { Best[j] = Gain; From[j] = int(i); }
			if (L > Aim * 5 || (i && Force[Doors[i]] >= 50)) break;
		}
	}
	std::vector<int> Cut;
	for (int j = int(Doors.size()); j > 0; j = From[j]) Cut.push_back(From[j]);
	std::reverse(Cut.begin(), Cut.end());
	for (size_t k = 0; k < Cut.size(); ++k)
	{
		const int First = Doors[Cut[k]], Last = k + 1 < Cut.size() ? Doors[Cut[k+1]] : Count;
		FPhrase P{E[First].Beat, Last < Count ? E[Last].Beat : A.End, 0, float(std::min(4., Force[First]))};
		const double Span = std::max(Eps, P.End - P.Start);
		double Top = -1e9;
		for (int e = First; e < Last; ++e)
		{
			E[e].Phrase = int(A.Phrases.size());
			const double X = (E[e].Beat - P.Start) / Span;
			for (int i = E[e].First; i < E[e].First + E[e].Count; ++i) if (N[i].bMelody)
			{
				const double V = N[i].Pitch * .12 + std::min(N[i].Length, 2.) * .35 + .5 * A.Levels->At(0, E[e].Beat, 1) - 5 * (X - .58) * (X - .58);
				if (V > Top) { Top = V; P.Peak = E[e].Beat; }
			}
		}
		if (Top < -1e8) P.Peak = P.Start + .58 * Span;
		P.Peak = std::clamp(P.Peak, P.Start + Span * .25, P.Start + Span * .85);
		for (int e = First; e < Last; ++e)
		{
			const double X = E[e].Beat < P.Peak ? (P.Peak - E[e].Beat) / (P.Peak - P.Start) : (E[e].Beat - P.Peak) / std::max(Eps, P.End - P.Peak);
			E[e].Arch = float(1 - X * X);
		}
		A.Phrases.push_back(P);
	}
}

// --- What the model sees ----------------------------------------------------------------------------------------------

static void Describe(FAnalysis& A)
{
	static const float Charge[12] = {0, 6.5f, 2, 4.5f, 4, 2.5f, 6, 1, 5.5f, 3, 3.5f, 5};
	const auto& N = A.Notes;
	const auto& E = A.Events;
	const int Count = int(E.size());
	const auto Log = [](double X) { return float(std::log2(std::max(X, 1e-3))); };
	const auto Fade = [](double X, double Scale) { return float(std::exp(-std::max(0., X) / Scale)); };
	std::vector<int> Line(Count, -1);                 // the melody note in force
	for (int e = 0, L = -1; e < Count; ++e)
	{
		for (int i = E[e].First; i < E[e].First + E[e].Count; ++i) if (N[i].bMelody) L = i;
		Line[e] = L;
	}
	std::map<uint32_t, int> Seen;
	A.EventX.assign(size_t(Count) * EventFeatures, 0.f);
	A.NoteX.assign(N.size() * NoteFeatures, 0.f);
	size_t Section = 0;
	int Lo = 0, Hi = 0, Struck = 0;
	int LastBar = -1, Times = 0;
	const auto& Ramps = A.Text.Score.Ramps;
	for (int e = 0; e < Count; ++e)
	{
		const auto& Ev = E[e];
		const double B = Ev.Beat;
		const auto& P = A.Phrases[Ev.Phrase];
		const FBar Bar = BarOf(A, B);
		const int Index = A.BarAt(B);
		if (Index != LastBar) { LastBar = Index; Times = Seen[Ev.Content]++; }
		const double Before = e ? E[e-1].Gap : Ev.Gap;
		const double Sec = std::max(1e-3, A.Seconds(B + .5) - A.Seconds(B - (B > .5 ? .5 : 0))) / (B > .5 ? 1. : .5);
		float* X = &A.EventX[size_t(e) * EventFeatures];
		int k = 0;
		const auto Put = [&](double V) { X[k++] = float(V); };
		Put(Log(Ev.Gap)); Put(Log(Before)); Put(Log(Ev.Gap * Sec)); Put(std::clamp(Log(Ev.Gap / Before), -3.f, 3.f));
		const double In = B - Bar.Beat, Unit = 4. / std::max(1, Bar.BeatType), Half = std::abs(std::fmod(Bar.Length / Unit, 3.)) < Eps ? Unit * 3 : Bar.Length / 2;
		Put(In / std::max(.1, Bar.Length)); Put(In < Eps); Put(std::abs(std::remainder(In, Half)) < Eps); Put(std::abs(std::remainder(In, Unit)) < Eps); Put(std::abs(std::remainder(In, Unit / 2)) < Eps);
		const double Span = std::max(Eps, P.End - P.Start);
		Put((B - P.Start) / Span); Put(Log(Span)); Put(Fade(P.End - B - Ev.Gap, 1)); Put(Fade(P.End - B - Ev.Gap, 4)); Put(Fade(B - P.Start, 2)); Put(Ev.Arch);
		const double Start = A.Pieces[Ev.Piece], End = A.Pieces[Ev.Piece + 1];
		Put((B - Start) / std::max(1., End - Start)); Put(Fade(End - B - Ev.Gap, 3)); Put(Fade(End - B - Ev.Gap, 12)); Put(Fade(B - Start, 4));
		while (Section + 2 < A.Sections.size() && A.Sections[Section + 1] <= B + Eps) ++Section;
		Put(Fade(A.Sections[Section + 1] - B - Ev.Gap, 4)); Put(Fade(B - A.Sections[Section], 4));
		const int L = Line[e];
		const double Pitch = L >= 0 ? N[L].Pitch : 66;
		double Next = Pitch, Last = Pitch;
		for (int j = e + 1; j < Count && j < e + 12; ++j) if (Line[j] != L) { Next = N[Line[j]].Pitch; break; }
		for (int j = e - 1; j >= 0 && j > e - 12; --j) if (Line[j] != L) { Last = Line[j] >= 0 ? N[Line[j]].Pitch : Pitch; break; }
		Put((Pitch - 70) / 12); Put(std::clamp((Pitch - Last) / 7, -2., 2.)); Put(std::clamp((Next - Pitch) / 7, -2., 2.)); Put(Pitch > Last && Pitch >= Next);
		Put(Log(Ev.Count)); Put((N[Ev.First + Ev.Count - 1].Pitch - N[Ev.First].Pitch) / 24.); Put((N[Ev.First].Pitch - 48) / 12.);
		while (Hi < Count && E[Hi].Beat < B + 2) Struck += E[Hi++].Count;
		while (Lo < e && E[Lo].Beat < B - 2) Struck -= E[Lo++].Count;
		const double Width = std::max(.5, std::min(B + 2, A.End) - std::max(0., B - 2));
		const double Dense = Struck / Width;
		Put(Log(Dense)); Put(Log((Hi - Lo) / Width / Sec));
		int Ahead = 0; for (int j = e; j < Count && E[j].Beat < B + 2; ++j) Ahead += E[j].Count;
		Put(std::clamp(Log(Ahead / 2. / std::max(.3, Dense)), -2.f, 2.f));
		const float Level = A.Levels->At(0, B, 1), Low = A.Levels->At(1, B, 1);
		Put((Level + Low - 8) / 4); Put(A.Levels->bAny); Put(A.Levels->Way(B)); Put((A.Levels->At(0, B + 4, 1) - Level) / 2); Put((Level - A.Levels->At(0, B - 4, 1)) / 2);
		int Marked = 0, Short = 0, Slurred = 0, Held = 0;
		for (int i = Ev.First; i < Ev.First + Ev.Count; ++i)
		{
			Marked += (N[i].Marks & (Accent | Marcato | Sforzando)) != 0; Short += (N[i].Marks & (Staccato | Staccatissimo)) != 0;
			Slurred += N[i].Slur >= 0; Held += (N[i].Marks & Fermata) != 0;
		}
		Put(Marked > 0); Put(double(Short) / Ev.Count); Put(double(Slurred) / Ev.Count); Put(Held > 0);
		Put(Ev.Change);
		const int Tonic = ((Bar.Fifths * 7) % 12 + 12) % 12;
		double Tension = 0;
		for (int i = Ev.First; i < Ev.First + Ev.Count; ++i) Tension += Charge[((N[i].Pitch - Tonic) % 12 + 12) % 12];
		Put(Tension / Ev.Count / 3 - 1);
		double Ramp = 0;
		for (const auto& R : Ramps) if (B >= R.Start && B < R.End) Ramp = -std::log(R.Ratio) * (B - R.Start) / (R.End - R.Start);
		Put(Ramp * 4); Put(std::log(Sec / .6)); Put(std::min(Times, 3)); Put(Ev.bSilentAfter);
		// k is 46 here. The last two stay free for later versions.

		double Mean = 0;
		for (int i = Ev.First; i < Ev.First + Ev.Count; ++i) Mean += N[i].Pitch;
		Mean /= Ev.Count;
		for (int i = Ev.First; i < Ev.First + Ev.Count; ++i)
		{
			const auto& Note = N[i];
			X = &A.NoteX[size_t(i) * NoteFeatures];
			k = 0;
			Put(Note.bMelody); Put(Note.bBass); Put(!Note.bMelody && !Note.bBass); Put(Note.Hand); Put(Note.Rank); Put(double(i - Ev.First) / std::max(1, Ev.Count - 1)); Put(i == Ev.First + Ev.Count - 1);
			Put((Note.Pitch - 60) / 12.); Put((Note.Pitch - Mean) / 12); Put(Log(Note.Length)); Put(std::clamp(Log(Note.Length / Ev.Gap), -2.f, 4.f));
			const double Up = Note.Before >= 0 ? Note.Pitch - N[Note.Before].Pitch : 0, Down = Note.Next >= 0 ? N[Note.Next].Pitch - Note.Pitch : 0;
			Put(std::clamp(Up / 7, -2., 2.)); Put(std::clamp(Down / 7, -2., 2.)); Put(Note.bRepeat);
			Put((Note.Marks & Accent) != 0); Put((Note.Marks & Marcato) != 0); Put((Note.Marks & Sforzando) != 0); Put((Note.Marks & (Staccato | Staccatissimo)) != 0); Put((Note.Marks & Tenuto) != 0);
			Put(Note.Slur >= 0); Put(Note.Slur >= 0 && Note.Before >= 0 && N[Note.Before].Slur != Note.Slur); Put(Note.bSlurEnd);
			Put(Charge[((Note.Pitch - Tonic) % 12 + 12) % 12] / 3 - 1); Put(Log(Note.Together)); Put(Ev.Count > Note.Together); Put(Note.Together == 1 && Ev.Count == 1); Put((Note.Marks & Arpeggio) != 0);
		}
	}
}

// --- Entry ------------------------------------------------------------------------------------------------------------

static void Finish(FAnalysis& A)
{
	std::stable_sort(A.Notes.begin(), A.Notes.end(), [](const FNoteInfo& X, const FNoteInfo& Y) { return X.Beat < Y.Beat; });
	const double Reach = A.bPlayed ? .07 : Eps;
	for (int i = 0; i < int(A.Notes.size()); ++i)
	{
		if (A.Events.empty() || A.Notes[i].Beat - A.Events.back().Beat > Reach) { FEventInfo E; E.Beat = A.Notes[i].Beat; E.First = i; A.Events.push_back(E); }
		++A.Events.back().Count;
		A.End = std::max(A.End, A.Notes[i].Beat + A.Notes[i].Length);
	}
	for (size_t e = 0; e < A.Events.size(); ++e)
	{
		auto& E = A.Events[e];
		std::stable_sort(A.Notes.begin() + E.First, A.Notes.begin() + E.First + E.Count, [](const FNoteInfo& X, const FNoteInfo& Y) { return X.Pitch < Y.Pitch; });
		for (int i = E.First; i < E.First + E.Count; ++i) A.Notes[i].Event = int(e);
		E.Gap = std::max(.01, (e + 1 < A.Events.size() ? A.Events[e+1].Beat : A.End) - E.Beat);
	}
	for (auto* Cuts : {&A.Pieces, &A.Sections})
	{
		Cuts->push_back(0); Cuts->push_back(A.End);
		for (auto& C : *Cuts) C = std::clamp(C, 0., A.End);
		std::sort(Cuts->begin(), Cuts->end());
		Cuts->erase(std::unique(Cuts->begin(), Cuts->end(), [](double X, double Y) { return Y - X < .05; }), Cuts->end());
		if (Cuts->size() < 2) Cuts->push_back(A.End + 1);
		Cuts->back() = std::max(Cuts->back(), A.End);
	}
	// Equal bars get equal numbers wherever they stand.
	std::vector<uint32_t> Bars;
	for (const auto& Note : A.Notes)
	{
		const int B = A.BarAt(Note.Beat);
		if (B >= int(Bars.size())) Bars.resize(B + 1, 2166136261u);
		if (B >= 0) Bars[B] = (Bars[B] ^ uint32_t(std::lround((Note.Beat - BarOf(A, Note.Beat).Beat) * 24)) * 131u ^ uint32_t(Note.Pitch)) * 16777619u;
	}
	A.Levels = std::make_shared<FLevels>(A.Text);
	for (auto& E : A.Events) { E.Content = Bars[std::max(0, A.BarAt(E.Beat))]; E.Written = A.Levels->At(0, E.Beat, 1); }
	A.Foresight = std::make_shared<FForesight>();
	Roles(A);
	Harmonies(A);
	FindPhrases(A);
	Describe(A);
	A.Harmony = PlanHarmony(A);
}

/** From the page to the order in which it is played, with repeats and tremolos between chords written out. */
static void PlayOut(ScoreMap::FEnriched& Text)
{
	const auto Bars = Text.Score.Bars;
	const auto Visits = Route(Bars);
	Text.Score = Unfold(Text.Score, Visits);
	if (IsPlain(Visits)) return;
	auto Arcs = std::move(Text.Arcs);
	auto Soft = std::move(Text.SoftPedal);
	auto Feel = std::move(Text.Feel);
	Text.Arcs.clear(); Text.SoftPedal.clear(); Text.Feel.clear();
	for (size_t v = 0; v < Visits.size();)
	{
		size_t Next = v + 1;
		while (Next < Visits.size() && Visits[Next].Bar == Visits[Next - 1].Bar + 1) ++Next;
		const FBar& Last = Bars[Visits[Next - 1].Bar];
		const double From = Bars[Visits[v].Bar].Beat - Eps, To = Last.Beat + Last.Length, Shift = Visits[v].Beat - Bars[Visits[v].Bar].Beat;
		for (const auto& X : Arcs) if (X.Start > From && X.Start < To - Eps) Text.Arcs.push_back({X.Start + Shift, std::min(X.End, To) + Shift, X.Staff});
		for (const auto& X : Soft) if (X.second > From && X.first < To - Eps) Text.SoftPedal.push_back({std::max(X.first, From + Eps) + Shift, std::min(X.second, To) + Shift});
		for (const auto& X : Feel) if (X.first > From && X.first < To - Eps) Text.Feel.push_back({X.first + Shift, X.second});
		v = Next;
	}
}

int FAnalysis::VisitOf(int Printed) const
{
	const auto& Bars = Text.Score.Bars;
	if (Printed < 0 || Bars.empty()) return -1;
	for (int i = 0; i < int(Bars.size()); ++i) if ((Bars[i].Written >= 0 ? Bars[i].Written : i) >= Printed) return i;
	return -1;
}

FAnalysisPtr Analyse(const FScore& Score, const ScoreMap::FMap* Map, int FirstBar)
{
	auto Out = std::make_shared<FAnalysis>();
	auto& A = *Out;
	A.FirstBar = FirstBar;
	if (Map) A.Text = ScoreMap::Enrich(Score, *Map, FirstBar); else A.Text.Score = Score;
	PlayOut(A.Text);
	const auto& S = A.Text.Score;
	A.Nominal = {{0, 0}};
	double Each = .5;
	for (const auto& T : Performer::Playable(S))
	{
		const auto Last = A.Nominal.back();
		if (T.Beat > Last.Beat) A.Nominal.push_back({Last.Time + (T.Beat - Last.Beat) * Each, T.Beat});
		if (T.BPM > 0) Each = 60. / T.BPM;
	}
	A.Nominal.push_back({A.Nominal.back().Time + Each, A.Nominal.back().Beat + 1});
	std::map<std::pair<int, long long>, int> Same;
	for (int i = 0; i < int(S.Notes.size()); ++i)
	{
		const auto& N = S.Notes[i];
		// MusicXML grace notes have a zero metrical duration; their sounded time
		// is fitted later from the neighbouring notes and printed grace attributes.
		// Do not drop them before the dedicated grace-group scheduler sees them.
		if (N.Pitch < 0 || N.Pitch > 127 || !std::isfinite(N.Length) || !std::isfinite(N.Beat)
			|| N.Length < 0 || (N.Length == 0 && !(N.Marks & Grace)) || N.Beat < 0) continue;
		FNoteInfo Note;
		Note.Id = i; Note.Pitch = N.Pitch; Note.Hand = N.Hand >= 0 ? N.Hand : N.Staff > 0; Note.Voice = N.Voice; Note.Part = N.Part; Note.Slur = N.Slur;
		Note.GraceOrder = N.GraceOrder; Note.bGraceShared = N.bGraceShared; Note.Tremolo = N.Tremolo; Note.Marks = N.Marks; Note.Beat = N.Beat; Note.Length = N.Length;
		if (N.Marks & Grace) { A.Graces.push_back(Note); continue; }
		// One key cannot be struck twice at once: unisons between voices become one note.
		const auto [It, bNew] = Same.try_emplace({N.Part * 128 + N.Pitch, std::llround(N.Beat * 480)}, int(A.Notes.size()));
		if (!bNew)
		{
			auto& First = A.Notes[It->second];
			First.Length = std::max(First.Length, Note.Length); First.Marks |= Note.Marks;
			if (First.Slur < 0) First.Slur = Note.Slur;
			A.Same.push_back({i, First.Id});
			continue;
		}
		A.Notes.push_back(Note);
	}
	if (A.Notes.empty()) return nullptr;
	if (Map)
		for (const auto& P : Map->Pieces)
		{
			const auto Beat = [&](int Bar) { const int At = A.VisitOf(Bar - FirstBar); return At >= 0 ? S.Bars[At].Beat : -1; };
			if (Beat(P.Bar) > 0) { A.Pieces.push_back(Beat(P.Bar)); A.Sections.push_back(Beat(P.Bar)); }
			for (const auto& Q : P.Sections) if (Beat(Q.Bar) > 0) A.Sections.push_back(Beat(Q.Bar));
		}
	Finish(A);
	return Out;
}

FAnalysisPtr Analyse(const std::vector<FEvent>& Midi, const std::vector<FBeatPoint>& Clock, const FScore* Score)
{
	auto Out = std::make_shared<FAnalysis>();
	auto& A = *Out;
	A.bPlayed = true;
	if (Score) { A.Text.Score.Bars = Score->Bars; }
	A.Nominal = Clock;
	if (A.Nominal.size() < 2) A.Nominal = {{0, 0}, {.5, 1}};
	const auto BeatAt = [&](double Time)
	{
		auto B = std::upper_bound(A.Nominal.begin() + 1, A.Nominal.end() - 1, Time, [](double T, const FBeatPoint& P) { return T < P.Time; });
		const auto& L = *(B - 1);
		return L.Beat + (Time - L.Time) * (B->Beat - L.Beat) / std::max(1e-9, B->Time - L.Time);
	};
	std::map<int, std::vector<int>> Open;
	for (int i = 0; i < int(Midi.size()); ++i)
	{
		const auto& E = Midi[i];
		const int Channel = E.Status & 15, Kind = E.Status & 0xf0;
		if ((Kind != 0x90 && Kind != 0x80) || Channel == 9) { auto C = E; C.Time = BeatAt(E.Time); A.Controllers.push_back(C); continue; }
		auto& Stack = Open[Channel * 128 + E.Data1];
		if (E.IsOn())
		{
			FNoteInfo Note;
			Note.Id = E.Note >= 0 ? E.Note : i; Note.Pitch = E.Data1; Note.Part = Channel; Note.Velocity = E.Data2; Note.Beat = std::max(0., BeatAt(E.Time)); Note.Length = .25;
			Stack.push_back(int(A.Notes.size()));
			A.Notes.push_back(Note);
		}
		else if (!Stack.empty()) { auto& Note = A.Notes[Stack.front()]; Note.Length = std::max(.01, BeatAt(E.Time) - Note.Beat); Stack.erase(Stack.begin()); }
	}
	if (A.Notes.empty()) return nullptr;
	// A take locked to the grid has room for shaping. One that was really played keeps most of its own timing.
	double Locked = 0;
	for (const auto& N : A.Notes) Locked += std::max(0., 1 - std::abs(N.Beat * 12 - std::round(N.Beat * 12)) * 8);
	A.Grid = float(Locked / A.Notes.size());
	// Two hands on one track are told apart by the widest gap in each moment, and by register.
	double Middle = 0;
	for (const auto& N : A.Notes) Middle += N.Pitch;
	Middle = std::clamp(Middle / A.Notes.size(), 55., 66.);
	bool bParts = false;
	for (const auto& N : A.Notes) bParts |= N.Part != A.Notes[0].Part;
	for (auto& N : A.Notes) N.Hand = N.Pitch < Middle;
	(void)bParts;
	Finish(A);
	return Out;
}
}
