# AI-assistent in Bambu Studio (Windows)

De assistent is een paneel rechts naast de 3D-weergave in **Voorbereiden** en **Voorbeeld**. Openen en
sluiten gaat met de knop met sterretjes naast **Slice printbed** (groen als het paneel openstaat), met `Ctrl+Alt+K`
of via **Help > AI-assistent**. De breedte, de gekozen provider en of het
paneel open stond, worden onthouden.

## Vereisten

Installeer minstens een van de twee CLI's en meld je aan met je eigen abonnement:

| Provider | Aanmelden | Waar de app zoekt |
| - | - | - |
| Claude (Claude Code) | `claude auth login` | `%USERPROFILE%\.local\bin`, daarna `PATH` |
| Codex | `codex login` met ChatGPT | de Store-app van Codex, daarna `PATH` |

Het paneel gebruikt Microsoft Edge WebView2, net als de andere webschermen van Bambu Studio.

Staat de CLI ergens anders, zet dan het volledige pad in `BambuStudio.conf` onder `assistant`, als
`claude_path` of `codex_path`. Het oude bestand `codex-path.txt` naast het programma werkt ook nog.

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

## Wat er wordt gedeeld

Alleen na Verstuur of Enter, en alleen met de gekozen provider: je vraag, het lopende gesprek en
modelgegevens (namen, maten, posities, selectie, filamenten met naam en kleur, printer- en procesprofiel,
slicestatistieken). Geen meshbestanden. Het gesprek kan antwoorden van de andere provider bevatten. Wisselen van provider stopt een lopende
vraag. Een ander project wist gesprek en voorstel.

## Veiligheid

- De provider levert alleen tekst en indices. Verwijderen doet Bambu Studio zelf, na controle.
- Een duidelijke opdracht, zoals "verwijder het blauwe onderdeel", wordt meteen uitgevoerd; **Herstel** draait het terug.
  Bij twijfel, bij een voorbeeldvraag of als je vraag zelf geen verwijderopdracht bevat, moet je eerst bevestigen.
- Claude krijgt geen tools, MCP-servers of gebruikersinstellingen. Bij Codex worden shell, apps, plugins,
  browser, subagents en zoeken op internet uitgeschakeld; de sandbox blijft alleen-lezen.
- Het proces krijgt een vaste lijst omgevingsvariabelen, dus geen API-keys of tokens van andere programma's.
  Proxy-instellingen gaan wel mee, omdat de CLI die nodig heeft.
- Het paneel is een lokale pagina die alleen toont en klikken doorgeeft. Namen en antwoorden komen er als tekst in,
  nooit als HTML. De app controleert elke klik opnieuw voordat er iets wordt verwijderd.
- Tijdelijke bestanden staan in een eigen map die na elk antwoord, elke fout en elke annulering verdwijnt.

## Code

| Bestand in `src/slic3r/GUI` | Inhoud |
| - | - |
| `AssistantProvider.hpp` | interface, JSON-contract en normalisatie |
| `AssistantCli.hpp` | proces, omgeving, time-out en tijdelijke bestanden |
| `AssistantProviders.hpp` | adapters voor Claude en Codex, en de lijst met providers |
| `../../../resources/web/assistant/index.html` | de weergave van het paneel (WebView2), zonder netwerktoegang |
| `AssistantPanel.hpp` | het paneel, de modelgegevens, de controle van voorstellen en het herstel |

Een nieuwe provider vraagt een adapter (met `models()`) en een regel in `assistant_providers()`.

## Testen

Bouw met `SLIC3R_BUILD_TESTS=ON` het doel `assistant_provider_tests`. De tests gebruiken een nagebootste
CLI, zonder account of netwerk. `assistant_provider_tests [live]` stelt een echte vraag aan beide providers.

In de app, met een kopie van een project en een aparte `--datadir`:

1. Stel in beide providers een vraag over de selectie.
2. Geef opdracht om een onderdeel op naam te verwijderen. Dit gebeurt meteen; klik op Herstel.
   Klik op de voorbeeldvraag over de twee kleinste onderdelen. Annuleer eerst. Vraag het opnieuw, wijzig de selectie
   en controleer dat het voorstel vervalt. Vraag het nogmaals, vink een onderdeel uit, bevestig en klik op Herstel.
   Doe dit met een meerkleurig, beschilderd model en klik voor Herstel eerst in de 3D-weergave.
3. Vraag om alle onderdelen te verwijderen. Dit hoort te worden geweigerd.
   Vraag bij een meerkleurig model ook om een onderdeel op kleur te verwijderen en controleer de kleurstippen.
4. Noem een codewoord, wissel van provider en vraag ernaar. Wissel weer terug.
5. Wissel van provider en open een ander project tijdens een lopende vraag.
6. Kies per provider een ander model en een andere effort, herstart en controleer dat de keuze is onthouden.

## Grenzen

- De assistent kan adviseren en onderdelen van een object verwijderen. Verplaatsen, schalen en automatisch
  slicen zitten er niet in.
- Objecten met snijverbindingen of meerdere kopieen worden geweigerd, net als bewerkingen tijdens het slicen
  of met een geopend gereedschap dat een eigen herstelgeschiedenis heeft.
- Een voorstel blijft tijdens het slicen of in Voorbeeld staan. Bevestigen kan daarna in Voorbereiden.
- Herstel is beschikbaar tot de volgende wijziging van het project. Selecteren en opslaan tellen niet als wijziging.
- `Ctrl+W` (vensterindeling herstellen) sluit het paneel. `Ctrl+Alt+K` opent het weer.
