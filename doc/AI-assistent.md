# AI-assistent in Bambu Studio (Windows en Linux)

De assistent is een paneel rechts naast de 3D-weergave in **Voorbereiden** en **Voorbeeld**. Openen en
sluiten gaat met de knop met sterretjes naast **Slice printbed** (groen als het paneel openstaat), met `Ctrl+Alt+K`
of via **Help > AI-assistent**. De breedte, de gekozen provider en of het
paneel open stond, worden onthouden.

## Vereisten

Installeer minstens een van de twee CLI's en meld je aan met je eigen abonnement:

| Provider | Aanmelden | Waar de app zoekt op Windows | Op Linux |
| - | - | - | - |
| Claude (Claude Code) | `claude auth login` | `%USERPROFILE%\.local\bin`, daarna `PATH` | `PATH`, daarna de gebruikelijke mappen |
| Codex | `codex login` met ChatGPT | de Store-app van Codex, daarna `PATH` | `PATH`, daarna de gebruikelijke mappen |

De gebruikelijke mappen op Linux zijn onder andere `~/.local/bin`, `/usr/local/bin`, `/usr/bin`, en de mappen van npm, nvm en
Homebrew. Een app die je vanaf het bureaublad start, krijgt namelijk niet altijd het `PATH` van je terminal.

Het paneel gebruikt op Windows Microsoft Edge WebView2 en op Linux WebKitGTK, net als de andere webschermen van Bambu Studio.
Op macOS zit het paneel er niet in; de rest van het programma werkt daar gewoon.

Staat de CLI ergens anders, zet dan het volledige pad in `BambuStudio.conf` onder `assistant`, als
`claude_path` of `codex_path`. Het oude bestand `codex-path.txt` naast het programma werkt ook nog.

Houd de CLI's bijgewerkt, bijvoorbeeld met `codex update`. Een oudere Codex kent niet alle opties die de app meegeeft en wordt
dan geweigerd met de melding dat deze versie niet wordt ondersteund. Codex 0.173 was te oud, 0.180 werkt.

Voor elke vraag controleert de assistent de aanmelding. Bij een login met een API-key of een externe
provider wordt niets verstuurd. Vragen tellen mee voor de limieten van je abonnement.

## Provider, model en effort

De knop links onder in het invoerveld toont wie antwoordt, en opent de keuze voor provider, model en effort.
Er antwoordt altijd één provider tegelijk.

Bij het openen van het paneel controleert de app beide CLI's, zonder vraag of projectinformatie mee te sturen.
Is de gekozen provider niet geïnstalleerd of niet aangemeld, dan toont een kaart de reden, met knoppen om opnieuw
te controleren of verder te gaan met de andere provider. Is er nog nooit een provider gekozen, dan begint de app
met een provider die werkt. Daarna wisselt de app nooit zelf.

Het is één gesprek. Na het wisselen krijgt de andere provider bij je volgende vraag het gesprek tot dan toe mee,
inclusief antwoorden van de vorige provider en uitgevoerde of herstelde wijzigingen. Bij lange gesprekken vallen
de oudste berichten weg. Het potlood bovenin begint een leeg gesprek.

- **Model**: bij Codex komt de lijst uit de CLI (`codex debug models`), bij Claude zijn het vaste namen die de
  nieuwste versie volgen. *Standaard* laat de keuze aan de CLI.
- **Effort**: van laag (snel) tot maximaal (traag, telt zwaarder mee in je limiet).
- Beide keuzes worden per provider onthouden. Houd de muis op een antwoord om het gebruikte model en de duur te zien.
- Fable kan buiten je abonnement worden afgerekend. De app vraagt daarom eerst om bevestiging.

De time-out is 3 minuten, bij hoge effort 6 minuten en daarboven 12 minuten.

## Wat de assistent kan

| Actie | Bijzonderheden |
| - | - |
| Printinstellingen wijzigen | een vaste lijst van ongeveer 50 instellingen, voor het project of per object |
| Filament toewijzen | aan een object of onderdeel; beschilderde vlakken houden hun kleur |
| Draaien, schalen, verplaatsen, kopiëren | hele objecten; tot 50 kopieën tegelijk |
| Verwijderen | objecten, of solide onderdelen van een object |
| Automatisch oriënteren en schikken | met de functies van Bambu Studio; schikken geldt voor het huidige printbed |
| Slicen | toont tijd, filament en waarschuwingen, en vergelijkt met de vorige keer |
| Varianten vergelijken | slicet de huidige instellingen en maximaal 4 varianten, en zet daarna alles terug; **Gebruik** kiest een variant |
| Profielen wisselen | procesprofiel en filamentprofielen die bij de printer passen |
| Printbedden | objecten naar een ander of nieuw printbed verplaatsen, elke kopie een eigen printbed geven, een printbed toevoegen of openen |
| Printplaat | het type kiezen dat bij de printer past |
| Snijden | een object horizontaal, van links naar rechts of van voor naar achter doorsnijden, ook in meer dan twee stukken; met of zonder verbindingspennen, of alleen één kant bewaren |
| Support op een bepaalde plek | support blokkeren of juist toevoegen bij een overhang, alleen daar support, en alle blokkeringen weer weghalen; per object |
| Pauze of filamentwissel op een laag | op laagnummer of hoogte, en weer weghalen; een wissel kan alleen als het printbed verder één filament gebruikt |

Bij de vraag of iets goed te printen is, krijgt de provider een snelle meting per object: het raakvlak met het printbed,
vlakken die te ver uitsteken en delen die los in de lucht beginnen. De app snijdt daarvoor het model in maximaal 150
plakken; modellen vanaf 600.000 driehoeken worden overgeslagen. De meting wordt bewaard en duurt per vraag hooguit ongeveer
een seconde; wat dan nog niet gemeten is, volgt bij de volgende vraag. Supports tellen niet mee. Na het slicen gaan ook de
waarschuwingen van Bambu Studio mee.

Uit dezelfde meting komen de plekken voor support: maximaal 12 overhangen per object, met hoogte, plaats, maat en wat eronder
zit (het printbed of het model zelf, zoals in een gat). De assistent kiest daaruit wat je bedoelt met "het gat" of "de arm". De app
maakt op die plek een gewone supportblokkering of -versterker van Bambu Studio, in de vorm van de overhang. Je ziet hem in de objectlijst
en kunt hem zelf aanpassen. Bij "alleen support onder de arm" zet de app het supporttype van dat object op handmatig.

**Mislukte print.** Beschrijf wat er misging, of voeg een foto toe met de cameraknop, door te plakken of door hem in het vraagvak te
slepen. De assistent noemt de waarschijnlijke oorzaak, stelt hooguit een paar wijzigingen voor en zegt wat je bij de printer of
aan het filament moet doen, zoals drogen of de plaat schoonmaken. Zulke wijzigingen bevestig je altijd zelf. Een foto is een
hulpmiddel: de assistent kan zich vergissen in wat hij ziet.

Een opdracht kan meer acties bevatten. De volgorde ligt vast: verwijderen, profiel kiezen, wijzigen, kopiëren, oriënteren,
schikken, slicen. Vergelijken gaat apart, net als een pauze na een andere laaghoogte. In een voorstel kun je elke stap uitvinken. Stelt Bambu Studio zelf een vraag, bijvoorbeeld bij spiraalvaas,
dan wacht de assistent op je antwoord en meldt daarna wat Bambu Studio nog meer heeft aangepast.

Bewust niet mogelijk: een print starten, de printer bedienen, scripts of G-code wijzigen en bestanden openen.

## Wat er wordt gedeeld

Alleen na Verstuur of Enter, en alleen met de gekozen provider: je vraag, het lopende gesprek en
modelgegevens (namen, maten, posities, selectie, filamenten met naam en kleur, printer- en procesprofiel,
printinstellingen, namen van beschikbare profielen, pauzes, een meting van overhang en bedcontact, en
slicestatistieken met waarschuwingen). Geen meshbestanden. Een foto gaat alleen mee als je hem zelf toevoegt,
en alleen met die ene vraag. Het paneel verkleint hem eerst en maakt er een nieuwe JPEG van, zodat locatie en cameragegevens niet
meegaan. Bij volgende vragen, ook aan de andere provider, staat er alleen dat er een foto bij zat. Het gesprek kan antwoorden van de andere provider bevatten. Wisselen van provider stopt een lopende
vraag. Een ander project wist gesprek en voorstel.

## Veiligheid

- De provider levert alleen tekst en voorgestelde acties. De app controleert die tegen het open project en laat
  Bambu Studio ze uitvoeren. Onbekende acties, instellingen, waarden, objecten en filamenten worden geweigerd.
- Een duidelijke opdracht, zoals "verwijder het blauwe onderdeel", wordt meteen uitgevoerd; **Herstellen** draait het terug,
  ook printinstellingen, profielen en pauzes. Vergelijken wijzigt niets en start daarom ook zonder bevestiging. Bij twijfel, bij een voorbeeldvraag of als je vraag zelf niet om die actie vraagt, moet je
  eerst bevestigen. De app kijkt daarvoor per zin naar een werkwoord dat bij de actie past, of naar een algemeen werkwoord
  zoals "zet" met het onderwerp erbij. "Zet de infill op 30%" geeft dus geen toestemming om de wanden te wijzigen, en
  "Moet ik de infill verhogen?" is geen opdracht. Dit werkt in alle talen van Bambu Studio. Herkent de app een opdracht niet, dan bevestig je gewoon.
  Staat er een ander venster van Bambu Studio open, dan moet je ook eerst bevestigen.
- Claude krijgt geen tools, MCP-servers of gebruikersinstellingen. Bij Codex worden shell, apps, plugins,
  browser, subagents en zoeken op internet uitgeschakeld; de sandbox blijft alleen-lezen.
- Het proces krijgt een vaste lijst omgevingsvariabelen, dus geen API-keys of tokens van andere programma's.
  Proxy-instellingen gaan wel mee, omdat de CLI die nodig heeft.
- Het paneel is een lokale pagina die alleen toont en klikken doorgeeft. Namen en antwoorden komen er als tekst in,
  nooit als HTML. De app controleert elke klik opnieuw voordat er iets wordt gewijzigd.
- Tijdelijke bestanden staan in een eigen map die na elk antwoord, elke fout en elke annulering verdwijnt.

## Talen

Het paneel volgt de taal van Bambu Studio en is vertaald in alle talen die Bambu Studio aanbiedt. De provider antwoordt
in de taal van je vraag. De teksten staan, net als de andere teksten van Bambu Studio, in de code in het Engels en per
taal in `bbl/i18n/<taal>/BambuStudio_<taal>.po` en `resources/i18n/<taal>/BambuStudio.mo`.

Bij een nieuwe of gewijzigde tekst:

1. Gebruik in C++ `_L("English text")`, in de code zonder wxWidgets `assistant_text("English text")`. Een tekst van de
   webpagina staat ook in `page_texts()` in `AssistantPanel.hpp`; alleen dan krijgt de pagina de vertaling.
2. Voeg de tekst toe aan `BambuStudio.pot` en aan de `.po`-bestanden, en maak de `.mo`-bestanden opnieuw. Houd de
   plaatsen zoals `%s` en `%d` in dezelfde volgorde. Zonder vertaling toont het paneel de Engelse tekst.

Of een vraag een opdracht is, controleert de app met woorden per taal: Nederlands en Engels in `asks_for()`, de andere talen
in `AssistantWords.hpp`. De test meet dat met de zinnen in `tests/assistant_provider/sentences.json`: per taal minstens 90%
van de opdrachten, en geen enkele vraag of opmerking. Voeg een zin toe als er iets misgaat, en pas dan pas de woorden aan.

De vertalingen, woorden en zinnen buiten het Nederlands en Engels zijn nog niet door moedertaalsprekers nagelezen.

## Code

| Bestand in `src/slic3r/GUI` | Inhoud |
| - | - |
| `AssistantProvider.hpp` | interface, JSON-contract en normalisatie |
| `AssistantWords.hpp` | de woorden waaraan de app een opdracht herkent, per taal |
| `AssistantProcess.hpp` | een programma starten en met alles wat het startte weer stoppen, op Windows en Linux |
| `AssistantCli.hpp` | aanroep, omgeving, time-out en tijdelijke bestanden |
| `AssistantProviders.hpp` | adapters voor Claude en Codex, en de lijst met providers |
| `../../../resources/web/assistant/index.html` | de weergave van het paneel (WebView2 of WebKitGTK), zonder netwerktoegang |
| `AssistantProject.hpp` | de projectgegevens, de controle van voorstellen en het uitvoeren van wijzigingen |
| `AssistantPanel.hpp` | het paneel, het gesprek, de wachtrij (oriënteren, schikken, slicen) en het herstel |

Een nieuwe provider vraagt een adapter (met `models()`) en een regel in `assistant_providers()`.

## Testen

Bouw met `SLIC3R_BUILD_TESTS=ON` het doel `assistant_provider_tests`. De tests gebruiken een nagebootste
CLI, zonder account of netwerk. `assistant_provider_tests [live]` stelt een echte vraag aan beide providers.

In de app, met een kopie van een project en een aparte `--datadir`:

1. Stel in beide providers een vraag over de selectie.
2. Geef opdracht om een onderdeel op naam te verwijderen. Dit gebeurt meteen; klik op Herstellen.
   Vraag "Welke twee onderdelen kan ik het beste verwijderen? Stel ze voor." Annuleer eerst. Vraag het opnieuw, wijzig de selectie
   en controleer dat het voorstel vervalt. Vraag het nogmaals, vink een onderdeel uit, bevestig en klik op Herstellen.
   Doe dit met een meerkleurig, beschilderd model en klik voor Herstellen eerst in de 3D-weergave.
3. Vraag om alle onderdelen te verwijderen. Dit hoort te worden geweigerd.
   Vraag bij een meerkleurig model ook om een onderdeel op kleur te verwijderen en controleer de kleurstippen.
4. Noem een codewoord, wissel van provider en vraag ernaar. Wissel weer terug.
5. Wissel van provider en open een ander project tijdens een lopende vraag.
6. Geef opdracht om in één keer een instelling te wijzigen, het object te draaien, te kopiëren, te schikken en te slicen.
   Klik in Voorbeeld op Herstellen en controleer model en instellingen. Vraag daarna "Hoe maak ik deze print sterker?",
   vink een stap uit en voer de rest uit.
7. Vraag "Wat is sneller: laaghoogte 0,16 of 0,24?". Controleer dat de instellingen daarna zijn teruggezet, kies een
   variant met **Gebruik** en klik op Herstellen. Druk bij een groot model halverwege op Stop.
8. Wissel van filament- en procesprofiel, met een eigen gewijzigde instelling, en klik op Herstellen. Zet een pauze op een
   hoogte, slice en controleer de laagschuif in Voorbeeld.
9. Open een model met een gat en een uitstekend deel, zet support aan en vraag "Geen support in het gat". Slice en controleer dat
   daar geen support komt en elders wel. Klik op Herstellen. Vraag daarna "Alleen support onder de arm".
10. Voeg een foto van een mislukte print toe en vraag wat er misging, bij beide providers. Annuleer het voorstel en stel een
    vervolgvraag: de foto gaat dan niet opnieuw mee. Druk ook een keer op Stop en controleer dat vraag en foto terugkomen.
11. Kies per provider een ander model en een andere effort, herstart en controleer dat de keuze is onthouden.

## Grenzen

- Objecten met snijverbindingen kunnen alleen worden gedraaid, verplaatst en ingesteld. Van een object met meerdere
  kopieën (instanties) kunnen geen losse onderdelen worden verwijderd.
- Snijden kan alleen recht, langs een van de drie assen, en bij objecten met één exemplaar. De stukken liggen daarna los naast elkaar.
  Pennen kunnen bij één snede tegelijk en alleen waar er ruimte voor is; de app kiest zelf plaats en dikte. Het snijden gaat via het
  snijgereedschap van Bambu Studio. Is er op het model geschilderd, dan vraagt de app eerst om bevestiging.
- Support op een plek gaat niet samen met draaien, schalen of oriënteren van hetzelfde object in één opdracht. De app ziet alleen
  overhangen die hij heeft gemeten; geschilderde support ziet en wijzigt hij niet.
- Een gedraaid object kan soms alleen in alle richtingen evenveel worden geschaald.
- Tijdens het slicen, of met een geopend gereedschap dat een eigen herstelgeschiedenis heeft, kan er niets worden
  gewijzigd. Een voorstel blijft dan staan. Vanuit Voorbeeld schakelt de app zelf naar Voorbereiden als dat nodig is.
- Herstellen geldt voor de laatste opdracht, tot de volgende wijziging van het project. Selecteren, opslaan en slicen
  tellen niet als wijziging. Een instelling die je daarna zelf anders zet, blijft staan.
- Wijzig je tijdens een vergelijking zelf iets, open je een ander printbed of sluit je het paneel, dan stopt die. Jouw
  wijziging blijft staan.
- Slicen, schikken en vergelijken gelden voor het huidige printbed, ook als de knop op **Alles slicen** staat.
- Heeft een printbed een eigen printplaat, dan wijzigt de assistent die. Een eigen printvolgorde of spiraalvaas van een
  printbed wijzig je zelf.
- Op één laag past één pauze of filamentwissel. Een ander printbed openen en daar een pauze zetten gaat in twee vragen.
- Stop breekt af wat nog moest beginnen. Wat Bambu Studio al had gestart, maakt het nog af.
- `Ctrl+W` (vensterindeling herstellen) sluit het paneel. `Ctrl+Alt+K` opent het weer.
