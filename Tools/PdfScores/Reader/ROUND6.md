# Round 6: source-evidence repair

January 2, 2027. Isolated development from main 6b476e39fbd661f4c93463ca82f7e058de60b2dd. No model retraining, new external score sources, reference edits, score-ID rules, or geometry cache changes. Decoder changes run on already stored optical evidence; clock release is bumped to round-trip-8 so old published pages are distinguishable.

The exact Round 5 census was independently reproduced (the JSON contents match, both yardsticks). Frozen corrected 6,239/7,431 -> **6,249/7,431**, +10/0 lost. Legacy 6,128/7,508 -> **6,138/7,508**, +10/0 lost. Strict attack matches 116,580 -> 116,627 (+47); pitch matches 121,413 -> 121,420 (+7); full duration/onset matches +108. Corrected reference attacks are unchanged at 123,421; read attacks 123,764 -> 123,771; tie matches unchanged 3,563, tie-read count -5; grace matches unchanged 1,437. Every ablation reread 112 scores (1,551 source pages) and passed both exactness yardsticks independently. The cumulative reread also passed.

| Independent repair | Exact gained/lost | Strict delta |
|---|---:|---:|
| Overlapping tall quarter-rest versus arpeggio | +1/0 | +7 |
| Faint full-size beamed head, measured stem extension | +1/0 | +2 |
| Corroborated ottava beginning after a separate preceding head | +1/0 | +1 |
| Distinct horizontal augmentation dots | +4/0 | +27 |
| Partial chord ties, contrary outgoing-head evidence | +2/0 | +5 |
| Complete independent dotted lane against triplets | +1/0 | +5 |
| Cumulative | +10/0 | +47 |

The 18 owner-reviewed development scores (see separately frozen report for exact membership) account for all ten recovered bars; other development and the historical protected set retain exact counts (strict +2 each). The historical protected set is not a new blind dataset. The review case outcomes are not an accuracy estimate. The user's original 30-case annotations and answer keys remain immutable; no reference disagreement has been declared corrected by changing labels.

## Source examples
- N05: tall, almost identical arpeggio and quarter-rest proposals alongside an aligned extended chord; suppress only the rest interpretation, preserve both raw optical proposals. Seven attacks now at the correct pickup onset.
- N01/N20: separately stored full-size note proposal initially failed stem acceptance; measured stem extension and ink confirm attachment. Two restored attacks; N01 exact, N20 still has false chord discrepancy.
- N04: the digit and independent box start to the right of a distinct earlier note; exclude it from the tolerance without splitting shared-stem chord heads.
- N14: two distinct strong single-dot detections in one horizontal row are evidence of double augmentation. Distinct heights or intervening heads are negative controls.
- N19: each staff supplies its own complete rational timing lane; explicit dotted value beats a spurious global triplet alignment. No change to the other staff, no new attack.
- N29: only one chord member owns a curve; explicitly contrary outgoing tie evidence and no candidate for the other member prevents a guessed whole-chord tie.

N10's seven accepted grace heads are all in exported MusicXML; N06's two accepted grace heads are also in XML. The ordinary benchmark attack list is not the written score. The previous review audition was an ordinary-attack approximation, so it must label graces separately. The original local source exports were checked through the previous built commandlet; this is not a new Unreal build or proof of exact per-note scheduling on every score.

## Remaining
N02/N08/N09/N16 pitch ownership, N07 cross-staff interleaving, N15 tuplets, N17/N27/N28 missed curves, N21/N24 tremolo ownership, N22 free-length cadenza, N11 projection/edition ambiguity, N06 actual remaining grace discrepancy, and user-correct reference disputes remain unresolved. A restrictive independent-lane variant requiring no shared detector beam boxes failed to trigger N19; using measured stem-beam identity, rather than overlapping detector rectangles, passed. No score-specific exceptions or guesses from harmony. The local source-only projection in the next review must abstain from precise pins when geometry/clef/staff/time context is ambiguous.
