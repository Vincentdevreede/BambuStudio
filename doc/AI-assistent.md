# AI-assistent in Bambu Studio (Windows)

De assistent is een paneel rechts naast de 3D-weergave in **Voorbereiden** en **Voorbeeld**. Openen en
sluiten gaat met `Ctrl+Alt+K` of via **Help > AI-assistent**. De breedte, de gekozen provider en of het
paneel open stond, worden onthouden.

## Vereisten

Installeer minstens een van de twee CLI's en meld je aan met je eigen abonnement:

| Provider | Aanmelden | Waar de app zoekt |
| - | - | - |
| Claude (Claude Code) | `claude auth login` | `%USERPROFILE%\.local\bin`, daarna `PATH` |
| Codex | `codex login` met ChatGPT | de Store-app van Codex, daarna `PATH` |

Staat de CLI ergens anders, zet dan het volledige pad in `BambuStudio.conf` onder `assistant`, als
`claude_path` of `codex_path`. Het oude bestand `codex-path.txt` naast het programma werkt ook nog.

Voor elke vraag controleert de assistent de aanmelding. Bij een login met een API-key of een externe
provider wordt niets verstuurd. Vragen tellen mee voor de limieten van je abonnement.

## Provider, model en effort

Bij het openen van het paneel controleert de app beide CLI's en toont per provider of die gereed is, niet
is geïnstalleerd of niet is aangemeld. Daarbij gaat geen vraag of projectinformatie mee. Klik op een provider
die niet gereed is om de reden te zien en opnieuw te controleren. Is er nog nooit een provider gekozen, dan
begint de app met een provider die werkt. Daarna wisselt de app nooit zelf.

- **Model**: bij Codex komt de lijst uit de CLI (`codex debug models`), bij Claude zijn het vaste namen die de
  nieuwste versie volgen. *Standaard* laat de keuze aan de CLI.
- **Effort**: van laag (snel) tot maximaal (traag, telt zwaarder mee in je limiet).
- Beide keuzes worden per provider onthouden. Onder elk antwoord staan het gebruikte model en de duur.
- Fable kan buiten je abonnement worden afgerekend. De app vraagt daarom eerst om bevestiging.

De time-out is 3 minuten, bij hoge effort 6 minuten en daarboven 12 minuten.

## Wat er wordt gedeeld

Alleen na Verstuur of Enter, en alleen met de gekozen provider: je vraag, het lopende gesprek en
modelgegevens (namen, maten, posities, selectie, printer- en procesprofiel, slicestatistieken). Geen
meshbestanden. Wisselen van provider of project stopt een lopende vraag en wist gesprek en voorstel.

## Veiligheid

- De provider levert alleen tekst en indices. Verwijderen doet Bambu Studio zelf, na controle en bevestiging.
- Claude krijgt geen tools, MCP-servers of gebruikersinstellingen. Bij Codex worden shell, apps, plugins,
  browser, subagents en zoeken op internet uitgeschakeld; de sandbox blijft alleen-lezen.
- Het proces krijgt een vaste lijst omgevingsvariabelen, dus geen API-keys of tokens van andere programma's.
  Proxy-instellingen gaan wel mee, omdat de CLI die nodig heeft.
- Tijdelijke bestanden staan in een eigen map die na elk antwoord, elke fout en elke annulering verdwijnt.

## Code

| Bestand in `src/slic3r/GUI` | Inhoud |
| - | - |
| `AssistantProvider.hpp` | interface, JSON-contract en normalisatie |
| `AssistantCli.hpp` | proces, omgeving, time-out en tijdelijke bestanden |
| `AssistantProviders.hpp` | adapters voor Claude en Codex, en de lijst met providers |
| `AssistantCard.hpp` | de kaart met naam en status van een provider |
| `AssistantPanel.hpp` | het paneel, de modelgegevens, de controle van voorstellen en het herstel |

Een nieuwe provider vraagt een adapter (met `models()`) en een regel in `assistant_providers()`.

## Testen

Bouw met `SLIC3R_BUILD_TESTS=ON` het doel `assistant_provider_tests`. De tests gebruiken een nagebootste
CLI, zonder account of netwerk. `assistant_provider_tests [live]` stelt een echte vraag aan beide providers.

In de app, met een kopie van een project en een aparte `--datadir`:

1. Stel in beide providers een vraag over de selectie.
2. Vraag om twee van drie onderdelen te verwijderen. Annuleer eerst. Vraag het opnieuw, wijzig de selectie
   en controleer dat het voorstel vervalt. Vraag het nogmaals, bevestig en klik op Herstel.
3. Vraag om alle onderdelen te verwijderen. Dit hoort te worden geweigerd.
4. Wissel van provider en open een ander project tijdens een lopende vraag.
5. Kies per provider een ander model en een andere effort, herstart en controleer dat de keuze is onthouden.

## Grenzen

- De assistent kan adviseren en onderdelen van een object verwijderen. Verplaatsen, schalen en automatisch
  slicen zitten er niet in.
- Objecten met snijverbindingen of meerdere kopieen worden geweigerd, net als bewerkingen tijdens het slicen
  of met een geopend gereedschap dat een eigen herstelgeschiedenis heeft.
- `Ctrl+W` (vensterindeling herstellen) sluit het paneel. `Ctrl+Alt+K` opent het weer.
