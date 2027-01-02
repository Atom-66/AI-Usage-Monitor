# Monitor AI Usage

Natywny menedżer dla Linuksa (w szczególności KDE Plasma 6) do monitorowania subskrypcji,
limitów i wykorzystania usług AI. Zamiast suwaków jasności kompaktowy panel pokazuje paski
wykorzystania limitów, pozostałe środki, terminy resetowania i informacje o subskrypcjach.

[Strona](https://aiusage.atomcode.pl/pl/) · [English README](README.md) · [Analiza integracji](docs/PROVIDER_INTEGRATION.pl.md) ·
[Architektura](docs/ARCHITECTURE.md) · [Instalacja](docs/INSTALL.pl.md) · [Zmiany](CHANGELOG.md)

![Główny panel](docs/screenshots/usage.png)

## Funkcje

- **Kompaktowy aplet KDE Plasma 6** (`io.github.atom66.aiusagemonitor`): ikona na pasku,
  panel po kliknięciu, opcjonalny procent wybranego limitu lub wartość pozostała na
  pasku (tryb wykorzystane/pozostałe obejmuje pasek, dymek i panel), przypinanie,
  natywne komponenty Plasma/Kirigami (automatyczny jasny/ciemny motyw), odświeżanie i
  ustawienia. Korzysta z języka aplikacji, przetłumaczonych nazw limitów oraz lokalnych
  formatów daty i czasu.
- **Samodzielna aplikacja z ikoną w zasobniku** (`aium-app`) dla innych środowisk
  graficznych Linuksa, korzystająca z tego samego backendu i wyglądu. Menu zasobnika,
  dymki i komunikaty są tłumaczone na wybrany język.
- **Usługa w tle** (`aium-daemon`, D-Bus sesji `io.github.atom66.AIUsageMonitor`):
  cache, harmonogram, rosnące opóźnienia po błędach (także dla odpowiedzi
  „degraded”, HTTP 403/429 i `Retry-After`), obsługa wybudzenia komputera i
  powiadomienia.
- **Model możliwości dostawców**: interfejs dostosowuje się do rzeczywiście dostępnych
  danych; brak danych jest pokazywany jako „niedostępne” z przyczyną, nigdy jako 0%.
- **Wiele niezależnych limitów** jednego dostawcy (5-godzinne, dzienne, tygodniowe,
  miesięczne, modele, limity kluczy API, budżety) bez sprowadzania ich do jednego procentu.
- **Paski postępu (nie interaktywne)** z konfigurowalnymi progami (domyślnie 60% żółty,
  80% pomarańczowy, 95% czerwony) i przełącznikiem wykorzystane/pozostałe.
- **Zarządzanie subskrypcjami**: ceny, daty odnowienia, czas do odnowienia, sumy wg walut
  (bez sumowania różnych walut bez przeliczenia), ręczne dane oznaczone jako RĘCZNE.
  Ręczne daty są dniami kalendarzowymi i pozostają tego samego dnia w każdej strefie
  czasowej.
- **Historia i statystyki**: dzienne/tygodniowe/miesięczne, koszty, tokeny, porównanie
  dostawców i modeli, historia limitów, prognozy wyczerpania dla bieżącego okresu
  (oznaczone jako szacunki), koszty w podziale na waluty, okres przechowywania i
  eksport JSON.
- **Powiadomienia systemowe** z deduplikacją: progi 80%/95%/100%, reset limitów,
  zbliżające się odnowienie, niskie saldo, budżet, utrata autoryzacji — przetłumaczone
  EN/PL, konfigurowalne globalnie i dla dostawcy. Powiadomienie jest zapisywane jako
  wysłane dopiero po potwierdzonej dostawie; nieudane próby są ponawiane.
- **Bezpieczeństwo**: sekrety tylko w KWallet/Secret Service (lub zmienne środowiskowe /
  istniejące pliki poświadczeń CLI, wybrane przez użytkownika), brak telemetrii, brak
  wywołań modeli przy monitorowaniu, brak zakupów i zmian subskrypcji. Odświeżanie
  OAuth ChatGPT/Codex, Claude Code i OpenCode Go korzysta wyłącznie z oficjalnych
  endpointów tokenów, blokady międzyprocesowej i zapisu atomowego z uprawnieniami
  tylko dla właściciela; nieznane pola pliku są zachowywane, a rotujące refresh tokeny
  CLI są współdzielone w miejscu, bez kopiowania. Adresy usług i OAuth muszą używać
  HTTPS (zwykły HTTP tylko dla localhost/sieci prywatnej), dane uwierzytelniające w URL
  są odrzucane, a adres weryfikacji podany przez serwer musi pozostać w konfigurowanym
  origin konsoli. Konfiguracja i cache są zapisywane atomowo z prywatnymi uprawnieniami;
  uszkodzona konfiguracja jest zachowana jako kopia, a domyślne ustawienia są wczytywane
  z ostrzeżeniem w diagnostyce.
- **Język angielski (domyślny) i pełne tłumaczenie polskie** interfejsu, menu
  zasobnika, powiadomień, komunikatów backendu, opisów dostawców i nazw limitów.

## Zweryfikowane integracje

| Dostawca | Co jest pobierane | Autoryzacja | Status weryfikacji |
|---|---|---|---|
| **OpenCode Go** | Kroczące okna 5-godzinne, tygodniowe i miesięczne + czasy resetu (`GET /zen/go/v1/usage`), dostępne modele, lokalne statystyki sesji OpenCode z bazy SQLite | Logowanie przez przeglądarkę (device flow), `OPENCODE_GO_API_KEY`, plik klucza, KWallet lub istniejąca sesja OpenCode v2 CLI (tylko odczyt) | **Zweryfikowane na żywo**; logowanie w przeglądarce i fallback poświadczeń CLI przetestowane |
| **Google Antigravity** | Współdzielone pule Gemini i Claude/GPT (5h + tygodniowo), czasy resetu, modele (`agy usage --json`) | Istniejące `agy login` | **Zweryfikowane na żywo** |
| **GitHub Copilot** | Miesięczne kredyty AI, tokeny i rozkład modeli z oficjalnego API rozliczeń GitHub (tylko sumy miesięczne; dzisiaj/tydzień pokazywane jako niedostępne) | PAT z dostępem do rozliczeń/planu | **Zweryfikowane na żywo** |
| **Hermes Agent** | Tokeny wg modeli/dostawców/projektów, aktywni agenci/zadania, koszty gdy zapisane; lokalny SQLite lub zdalne API panelu (tylko odczyt) | Brak (lokalnie) lub logowanie przez przeglądarkę PKCE (zdalnie, tokeny w KWallet) | **Zweryfikowane lokalnie**; API/parser i endpointy PKCE przetestowane, pełne logowanie wymaga Twojego konta |
| **OpenRouter** | Saldo konta, wydatki klucza dzień/tydzień/miesiąc, limit klucza i budżety | Klucz API (klucz zarządzania dla `/credits`) | Zaimplementowane, testy parsera; **wymaga poświadczeń** |
| **DeepSeek API** | Saldo przedpłacone (`/user/balance`) | Klucz API | Zaimplementowane, testy parsera; **wymaga poświadczeń** |
| **OpenAI API** | Koszty organizacji (`/v1/organization/costs`) | Klucz Admin API | Zaimplementowane, testy parsera; **wymaga poświadczeń** |
| **Anthropic API** | Raport kosztów organizacji | Klucz Admin API | Zaimplementowane, testy parsera; **wymaga poświadczeń** |
| **ChatGPT / Codex** | Okna 5h/tygodniowe, plan, kredyty/pula resetów i czasy resetu + lokalne logi Codex | Logowanie w przeglądarce z Ustawień (PKCE, domyślna przeglądarka systemowa) lub istniejąca sesja Codex CLI (bezpiecznie współdzielona; automatyczne odświeżanie) | Zaimplementowane + testy parsera, odświeżania i blokad; **logowanie na żywo wymaga Twojego konta** |
| **Claude / Claude Code** | Okna 5h/tygodniowe/Opus/Sonnet + lokalne logi Claude Code | Istniejące logowanie Claude Code (automatyczne odświeżanie OAuth) | Zaimplementowane + testy parsera i odświeżania; **wymaga logowania** |
| **Google AI Pro / Gemini API** | Brak publicznego API użycia/limitów → jawny stan niedostępny + ręczna subskrypcja | — | **Niedostępne z założenia** (zweryfikowane) |

Aplikacja nie utożsamia planów konsumenckich ChatGPT/Claude/Google AI Pro z płatnymi
limitami API, nie utożsamia limitów Gemini API z Google AI Pro i nie sumuje podwójnie
wykorzystania raportowanego przez Hermesa i dostawcę. Szczegóły:
[docs/PROVIDER_INTEGRATION.md](docs/PROVIDER_INTEGRATION.md) (wersja polska:
[docs/PROVIDER_INTEGRATION.pl.md](docs/PROVIDER_INTEGRATION.pl.md)).

## Zrzuty ekranu

| Subskrypcje | Historia i szacunki |
|---|---|
| ![Subskrypcje](docs/screenshots/subscriptions.png) | ![Historia](docs/screenshots/history.png) |

| Szczegóły dostawcy | Ustawienia |
|---|---|
| ![Szczegóły dostawcy](docs/screenshots/detail.png) | ![Ustawienia](docs/screenshots/settings.png) |

Polski jasny motyw, tryb pozostałych limitów:

![Polski jasny motyw](docs/screenshots/usage-pl-light.png)

## Architektura w skrócie

- **C++20 / Qt 6 / QML / CMake**, statyczna biblioteka rdzenia współdzielona przez
  usługę, CLI i aplikację.
- `aium-daemon` zarządza dostawcami, harmonogramem, historią SQLite
  (`~/.local/share/ai-usage-monitor/history.db`), cache
  (`~/.cache/ai-usage-monitor/snapshot.json`) i API D-Bus.
- `aium-ctl` to narzędzie CLI (`snapshot --json`, `applet-json`, `refresh`, `diagnose`,
  `history`, `export`, `providers`, `setup-info`, `settings get`).
- `aium-app` to samodzielna aplikacja z zasobnikiem i kompaktowym oknem; korzysta z
  D-Bus lub awaryjnie uruchamia monitor w swoim procesie.
- Aplet Plasma 6 czyta lekki payload `aium-ctl applet-json` (tylko demon/cache, z
  językiem i rosnącym opóźnieniem) i nigdy nie uruchamia zapytań do dostawców wewnątrz
  plasmashell.
- Jeden katalog komunikatów EN/PL (`i18n/en.json`, `i18n/pl.json`) jest wbudowany w
  rdzeń, obejmuje komunikaty backendu oraz generowane mapy nazw limitów dla aplikacji
  i apletu.

Zobacz [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md).

## Budowanie i testy

Wymagania: CMake ≥ 3.21, Ninja, kompilator C++20, Qt 6.5+ (Core, DBus, Gui, Network,
Qml, Quick, QuickControls2, Sql, Svg, Test, Widgets), sterownik SQLite Qt.

```bash
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
ctest --test-dir build --output-on-failure
```

Instalacja (prefiks `/usr` wymagany dla aktywacji D-Bus):

```bash
sudo cmake --install build --prefix /usr
```

Pakiety: `cd build && cpack -G DEB`, `cpack -G RPM`, `cpack -G TGZ` lub
`scripts/build-packages.sh` (buduje każdy format, dla którego zainstalowane są
narzędzia — DEB, RPM, TGZ i pakiet Arch przez `makepkg` — i jawnie raportuje brakujące
narzędzia zamiast po cichu pomijać formaty; `--dry-run` tylko raportuje plan,
`--strict` kończy się błędem przy brakującym narzędziu). Plik `PKGBUILD` (Arch,
przypięty SHA-256 źródłowego tarballa wydania) i `.spec` (Fedora) są w `packaging/`.

### Instalacja jedną komendą (Linux)

```bash
curl -fsSL https://aiusage.atomcode.pl/install.sh | bash
```

Publiczny instalator (do przejrzenia przed uruchomieniem pod adresem
<https://aiusage.atomcode.pl/install.sh> oraz w [`install.sh`](install.sh)) wykrywa
dystrybucję i architekturę, pobiera najnowsze stabilne wydanie GitHub Releases,
weryfikuje podpis Ed25519 pliku `SHA256SUMS` oraz sumę SHA-256 pakietu, a następnie
instaluje natywny pakiet: Arch/Garuda/CachyOS/EndeavourOS/Manjaro otrzymują
`.pkg.tar.zst` przez `pacman -U`; Fedora `.rpm`; Debian/Ubuntu `.deb`. Instalator
włącza/restartuje demona użytkownika, odświeża cache apletu Plasma i zachowuje
konfigurację, historię oraz sekrety podczas aktualizacji.

```bash
# Deinstalacja (zachowuje konfigurację, historię i cache):
curl -fsSL https://aiusage.atomcode.pl/install.sh | bash -s -- --uninstall
# Deinstalacja z usunięciem konfiguracji, historii i cache:
curl -fsSL https://aiusage.atomcode.pl/install.sh | bash -s -- --uninstall --purge
```

Ponowne uruchomienie tej samej komendy aktualizuje do najnowszego stabilnego
wydania. Szczegóły apletu, demona i autostartu: [docs/INSTALL.pl.md](docs/INSTALL.pl.md).

## Uwagi użytkowe

- Klucze API skonfiguruj w **Ustawienia → Dostawcy** (przechowywane w
  KWallet/Secret Service) lub przez zmienne środowiskowe, np.
  `OPENCODE_GO_API_KEY`, `OPENROUTER_API_KEY`, `GH_TOKEN`, `DEEPSEEK_API_KEY`,
  `OPENAI_ADMIN_KEY`, `ANTHROPIC_ADMIN_KEY`.
- Antigravity korzysta z istniejącego logowania `agy`. ChatGPT/Codex i OpenCode Go
  można połączyć bezpośrednio w Ustawieniach (logowanie przez przeglądarkę PKCE lub
  device flow albo ponowne użycie istniejącej sesji CLI). ChatGPT/Codex, Claude Code i
  OpenCode Go odświeżają wygasłe tokeny OAuth automatycznie przez oficjalne endpointy
  pod współdzieloną blokadą pliku i z zapisem atomowym; nieudane odświeżenie nigdy nie
  nadpisuje poświadczeń. Lokalna historia tokenów CLI jest pokazywana osobno od
  wykorzystania limitów.
- Integracja Hermes czyta lokalne bazy Hermesa lub łączy się tylko do odczytu ze
  wskazanym panelem (logowanie przez przeglądarkę PKCE; w projekcie nie ma żadnego
  wbudowanego adresu). Można ustawić własne ścieżki `dbPath`, `projectsDb` i `kanbanDb`.
- Ręczne dane ceny/odnowienia subskrypcji są oznaczone **RĘCZNE**; dane automatyczne to
  **AUTO** lub **AUTO+RĘCZNE**. Daty są walidowane jako prawdziwe daty kalendarzowe.
- Widok Historii odświeża się po aktywacji zakładki lub okna, pokazuje pusty stan
  zamiast zerowych sum, rozdziela koszty wg walut i skaluje wykres wyłącznie po
  tokenach.
- Pełne informacje o wydaniach znajdują się w [CHANGELOG.md](CHANGELOG.md).

## Znane ograniczenia

- Aplet Plasma 6 jest zweryfikowany w bezserwerowym środowisku Plasma 6
  `plasmoidviewer` / `plasmawindowed` na syntetycznych migawkach (ciemny/jasny motyw,
  angielski/polski, 0–8 dostawców, rozwijanie/zwijanie, przewijanie i skalowanie
  100–200%); pełne osadzenie w działającym panelu `plasmashell` oraz Wayland nie były
  testowane na hoście budowania. Samodzielna aplikacja i demon były testowane pod X11
  (Xvfb) i sesją D-Bus.
- Integracje OpenRouter, DeepSeek, OpenAI/Anthropic Admin, Codex i Claude Code są
  zaimplementowane zgodnie z oficjalną dokumentacją i pokryte testami jednostkowymi, ale
  weryfikacja na żywo wymaga odpowiednich danych dostępowych/logowania CLI. Logowanie
  ChatGPT/Codex przez PKCE, odświeżanie tokenów i parsowanie użycia oraz logowanie
  OpenCode przez przeglądarkę (device flow) zweryfikowano wobec lokalnych serwerów
  testowych; pełne logowanie na prawdziwym koncie wymaga Twojego konta.
- Użycie Google AI Pro / Gemini API nie jest publicznie udostępniane; aplikacja pokazuje
  stan niedostępny i pozwala wpisać dane subskrypcji ręcznie.
- Analityka per model OpenRouter (API zarządzania `/api/v1/analytics/*`) nie jest
  pobierana.
- Pełne logowanie do zdalnego Hermesa wymaga zalogowania w przeglądarce do wskazanego
  panelu; endpointy autoryzacji i tokenu są testowane na żywym serwerze, ale pełne
  logowanie zależy od Twojego konta.
- Zwykły `http://` jest dopuszczalny tylko dla localhost lub sieci prywatnej; dla
  publicznych adresów wymagane jest HTTPS. Adresy z danymi uwierzytelniającymi są
  odrzucane, a adres weryfikacji podany przez serwer musi pozostać w konfigurowanym
  origin konsoli.

## Licencja

GPL-3.0-or-later. Qt 6 (LGPL-3.0/GPL-3.0), KDE Frameworks/Plasma (LGPL-2.1+), SQLite
(public domain) są zgodne z tą licencją. Zachowaj informacje o licencjach stron trzecich.
