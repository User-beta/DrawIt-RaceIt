# Circuit banking: the real angles behind data/tracks/world/banking.json

What the built-in circuits' banked and cambered corners really look like, and how the game's table
(`data/tracks/world/banking.json`) was set from that. Researched December 2026 from public web pages
(listed at the end); nothing was copied from them but the numbers.

## How the game uses it

- The road is a plane across at every centre-line point, tilted about the centre line by a bank angle
  (`TrackWorld::bank`, `game/track/track_banking.h`). Positive in the table = the outside of the corner
  is high (normal banking); negative = off-camber.
- Every corner gets an automatic camber: 2.5 degrees for tight corners, fading to 0 at 400 m radius.
  Real circuits are built with about 1-3 degrees of cross slope for drainage, and corners are usually
  sloped towards the inside, so this stands in for "normal" corners on all 34 circuits.
- The table overrides that for named corners. `from_m` / `to_m` are metres along our layout line
  (`data/tracks/world/<id>.json`, from its start line in the racing direction) over which the corner is
  at full bank; the game adds cosine ramps in and out (half the span, at least 2 m per degree, 15..80 m),
  so an 18 degree bank twists in over about 70 m.
- The spans were matched to the layouts by curvature (the corner list of each layout: start, end, apex,
  turn angle, radius), so they sit on the corner as our line draws it.
- `estimate: true` marks corners that are described as banked or off-camber but for which no published
  angle was found; the value is ours, kept modest.

## The table

| Circuit | Corner | Turns | Our span (m) | Bank | Basis |
|---|---|---|---|---|---|
| Zandvoort | Tarzanbocht (T1) | right, 180 deg hairpin | 175-290 | 4 deg (estimate) | Described as "slightly banked" [4]; no angle published |
| Zandvoort | Hugenholtzbocht (T3) | left, ~180 deg | 630-770 | 18 deg | The circuit gives up to 18 deg [2] (official figures after the rebuild: 6-18 deg across the road [20]); pre-opening reports said ~19 deg at the top [1][3][5]. Progressive: about 4.5-6 deg at the inside, rising (Fibonacci steps) to 18-19 deg at the top [5][20] |
| Zandvoort | Arie Luyendykbocht (T14) | right, final corner onto the straight | 3490-3725 | 18 deg | 18 deg, 15-18 deg slope, max gradient 32 % [2][6]; "about 18" [1][3] |
| Nordschleife | Caracciola-Karussell | left, ~210 deg, tight | 11950-12110 | 20 deg | "around 20 degrees" [3]; "around 17 degrees" [8]; concreted 1932, steep, slow, narrow [7] |
| Madring (Madrid) | La Monumental (T12) | 550 m long sweep (a right on our layout) | 2450-2880 | 13.5 deg | 24 % gradient, the FIA maximum, about 13.5 deg [3][10]; [9] |
| Jeddah | Turn 13 | left, long-radius hairpin | 2275-2475 | 12 deg | 12 deg [11][12]; Honda gives "about 12 %" [13] - we follow the two degree figures |
| Le Mans | Indianapolis | left, after the Mulsanne kink right | 9670-9752 | 6 deg (estimate) | Named after the banked US oval; "banked a little more" in 1954 [14][15]; no angle published |
| Interlagos | Subida dos Boxes (final turn) | left, uphill onto the straight | 3560-3750 | 4 deg (estimate) | "banked final turn" [16]; long ascending left [17]; no angle published |
| Brands Hatch | Paddock Hill Bend (T1) | right, downhill | 270-360 | -2 deg (off-camber, estimate) | Off-camber plunging right-hander [18][19] |

Notes per corner:

- **Zandvoort.** The 2020 rebuild for the Dutch GP banked T3 and T14 (by Dromo). T3's bank is
  progressive across the road (steeper towards the outside); our road is a plane across, so it gets the
  circuit's own 18 deg figure throughout (the top of the bank; the earlier ~19 deg was a pre-opening number, and a single plane at the maximum already overstates the inside of the road). T14 is the steeper of the two by some reports and the shallower by others;
  18 deg is the number all sources agree on. Turn 1 (Tarzan) only has a slight bank; it gets 4 deg so it
  reads as banked next to the 2.5 deg automatic camber. Scheivlak once "sloped to the right" [2]; it keeps
  the automatic camber.
- **Nordschleife Karussell.** A concrete bowl on the inside of a tight left; figures vary between 17 and
  20 deg ([3] notes historic figures vary). We use 20 deg over the bowl's span. The surrounding Nordschleife
  corners keep the automatic camber (the real road is often cambered either way, unrecorded).
- **Madring La Monumental.** Several outlets write "24 degrees", which is the 24 % gradient misread
  ([10] gives the conversion, about 13.5 deg). One team preview calls it a left-hander; on our layout the
  long sweep turns right, and the game takes the direction from the layout, so the outside is high either
  way.
- **Jeddah T13.** "Seven degrees less than Zandvoort" and "three degrees steeper than Indianapolis"
  (Indianapolis Motor Speedway's 9 deg) agree with 12 deg.
- **Searched, no banking found:** Monza's Parabolica / Curva Alboreto (the 1950s high-speed oval banking
  of up to 80 % is not part of the GP layout), Austin T16-T18 (a downhill triple apex, not banked),
  Interlagos Curva do Sol (a long left, not described as banked). These keep the automatic camber.
- **Not modelled:** road crown (the centre higher than both edges for drainage on straights, ~1.5-2.5 %)
  - our road is one plane across; the effect on driving is nil and it would double the road's vertex rows.

## Drawn and generated tracks

The editor's Banking panel lists the shape's corners; each can be given 0-30 deg (outside high), 0 =
the automatic camber. Saved in track files (`"banks":[[at,deg],...]`) and share codes (an optional
tail); old files and codes load unchanged with no banked corners.

## Sources

1. Formula 1, "First look: images of Zandvoort's new banked corners revealed" -
   https://www.formula1.com/en/latest/article/first-look-images-of-zandvoorts-new-banked-corners-revealed.5BXXjRKQadkAX35ZOIWR2F
2. Circuit Zandvoort, corners - https://circuitzandvoort.nl/en/corners
3. Formula One History, "F1's 6 steepest banked corners: from Indianapolis to AVUS" -
   https://www.formulaonehistory.com/f1s-6-steepest-banked-corners-from-indianapolis-to-avus/
4. Ferrari, Dutch GP circuit page - https://www.ferrari.com/formula1/dutch-gp (seen as a search
   result summary; the page did not load as text)
5. Motorsport.com, "Why Turn 3's Fibonacci angles could make it Zandvoort's standout" -
   https://www.motorsport.com/f1/news/turn-3-fibonacci-angles-zandvoort-standout/6659050/
6. Motorsport.com, Zandvoort final corner banking vs Indianapolis -
   https://au.motorsport.com/f1/news/zandvoort-final-corner-banking-indianapolis/4597581/
7. Porsche Newsroom, "Banking on the Nürburgring-Nordschleife" -
   https://newsroom.porsche.com/en/2020/motorsports/porsche-nuerburgring-nordschleife-caracciola-karussell-22455.html
8. Oversteer48, "Does the Nurburgring Carousel damage your car?" - https://oversteer48.com/nurburgring-carousel/
9. Formula 1, "Why Madrid's La Monumental corner lives up to its name" -
   https://www.formula1.com/en/latest/article/why-madrids-la-monumental-corner-lives-up-to-its-name.2tbqkIagDDXxFRR48YH4Ih
10. The Race, Madrid's standout corner La Monumental -
    https://the-race.com/formula-1/madrid-f1-track-spanish-gp-standout-corner-la-monumental-our-verdict/
11. Formula 1, "New pictures reveal Jeddah's sweeping Turn 13" -
    https://www.formula1.com/en/latest/article/new-pictures-reveal-jeddahs-sweeping-turn-13-as-construction-continues-ahead.5na8wGmMNk4DDYjMJ5QXV6
12. McLaren, Jeddah track guide - https://www.mclaren.com/racing/formula-1/2021/saudi-arabian-grand-prix/jeddah-track-guide/
13. Honda, Jeddah Corniche Circuit - https://global.honda/en/F1/circuit/jeddah-corniche-circuit/
14. 24h-lemans.com, "The legendary spots on the Circuit de la Sarthe: Indianapolis" -
    https://www.24h-lemans.com/en/news/24-hours-of-le-mans-the-legendary-spots-on-the-circuit-de-la-sarthe-indianapolis-19739
15. lemans.org, "The Arnage Esses become the Indianapolis corner" -
    https://www.lemans.org/en/news/todays-photo-story-the-arnage-esses-become-the-indianapolis-corner-at-le-mans-44719
16. Formula 1, Brazil - Sao Paulo circuit information -
    https://www.formula1.com/en/information/brazil-autodromo-jose-carlos-pace-sao-paulo.5z2RfrmiTTfEP6Wnxv1yIW
17. P1 Travel, Interlagos track guide - https://www.p1travel.com/en/blog/trackguide-read-all-about-the-interlagos-circuit
18. Car Throttle, "What makes Paddock Hill Bend one of the world's scariest corners" -
    https://www.carthrottle.com/news/what-makes-paddock-hill-bend-one-worlds-scariest-corners
19. Fast Car, Brands Hatch track guide - https://www.fastcar.co.uk/motorsportnews/brands-hatch-track-guide/
20. TopGear Nederland, measuring the Arie Luyendijkbocht and Hugenholtzbocht -
    https://topgear.nl/autonieuws/graden-zijn-de-arie-luyendijkbocht-en-hugenholtz
