# Monitor AI Usage

Natywny menedżer dla Linuksa (w szczególności KDE Plasma 6) do monitorowania subskrypcji,
limitów i wykorzystania usług AI. Zamiast suwaków jasności kompaktowy panel pokazuje paski
wykorzystania limitów, pozostałe środki, terminy resetowania i informacje o subskrypcjach.

[English README](README.md) · [Analiza integracji](docs/PROVIDER_INTEGRATION.pl.md) ·
[Architektura](docs/ARCHITECTURE.md) · [Instalacja](docs/INSTALL.pl.md)

![Główny panel](docs/screenshots/usage.png)

## Funkcje

- **Kompaktowy aplet KDE Plasma 6** (`io.github.atom66.aiusagemonitor`): ikona na pasku,
  panel po kliknięciu, opcjonalny procent wybranego limitu na pasku, przypinanie,
  natywne komponenty Plasma/Kirigami (automatyczny jasny/ciemny motyw), odświeżanie i
  ustawienia.
- **Samodzielna aplikacja z ikoną w zasobniku** (`aium-app`) dla innych środowisk
  graficznych Linuksa.
- **Usługa w tle** (`aium-daemon`, D-Bus sesji `io.github.atom66.AIUsageMonitor`):
  cache, harmonogram, rosnące opóźnienia po błędach, obsługa wybudzenia komputera i
  powiadomienia.
- **Model możliwości dostawców**: interfejs dostosowuje się do rzeczywiście dostępnych
  danych; brak danych jest pokazywany jako „niedostępne” z przyczyną, nigdy jako 0%.
- **Wiele niezależnych limitów** jednego dostawcy (5-godzinne, dzienne, tygodniowe,
  miesięczne, modele, limity kluczy API, budżety) bez sprowadzania ich do jednego procentu.
- **Paski postępu (nie interaktywne)** z konfigurowalnymi progami (domyślnie 60% żółty,
  80% pomarańczowy, 95% czerwony) i przełącznikiem wykorzystane/pozostałe.
- **Zarządzanie subskrypcjami**: ceny, daty odnowienia, czas do odnowienia, sumy wg walut
  (bez sumowania różnych walut bez przeliczenia), ręczne dane oznaczone jako RĘCZNE.
- **Historia i statystyki**: dzienne/tygodniowe/miesięczne, koszty, tokeny, porównanie
  dostawców i modeli, historia limitów, prognozy wyczerpania oznaczone jako szacunki,
  okres przechowywania i eksport JSON.
- **Powiadomienia systemowe** z deduplikacją: progi 80%/95%/100%, reset limitów,
  zbliżające się odnowienie, niskie saldo, budżet, utrata autoryzacji — konfigurowalne
  globalnie i dla dostawcy.
- **Bezpieczeństwo**: sekrety tylko w KWallet/Secret Service (lub zmienne środowiskowe /
  istniejące pliki poświadczeń CLI, wybrane przez użytkownika), brak telemetrii, brak
  wywołań modeli przy monitorowaniu, brak zakupów i zmian subskrypcji. Odświeżanie
  OAuth ChatGPT/Codex i Claude Code korzysta wyłącznie z oficjalnych endpointów tokenów,
  blokady międzyprocesowej i zapisu atomowego; nieznane pola pliku są zachowywane, a
  rotujące refresh tokeny CLI Codex są współdzielone w miejscu, bez kopiowania.
- **Język angielski (domyślny) i pełne tłumaczenie polskie.**

## Zweryfikowane integracje (0.2.0)

| Dostawca | Co jest pobierane | Autoryzacja | Status 0.2.0 |
|---|---|---|---|
| **OpenCode Go** | Kroczące okna 5-godzinne, tygodniowe i miesięczne + czasy resetu (`GET /zen/go/v1/usage`), dostępne modele, lokalne statystyki sesji OpenCode | Logowanie przez przeglądarkę (device flow), `OPENCODE_GO_API_KEY`, plik klucza, KWallet lub istniejąca sesja OpenCode v2 CLI (tylko odczyt) | **Zweryfikowane na żywo**; logowanie w przeglądarce i fallback poświadczeń przetestowane |
| **Google Antigravity** | Współdzielone pule Gemini i Claude/GPT (5h + tygodniowo), czasy resetu, modele (`agy usage --json`) | Istniejące `agy login` | **Zweryfikowane na żywo** |
| **GitHub Copilot** | Miesięczne kredyty AI, tokeny i modele z oficjalnego API rozliczeń GitHub | PAT z dostępem do rozliczeń/planu | **Zweryfikowane na żywo** |
| **Hermes Agent** | Tokeny wg modeli/dostawców/projektów, aktywni agenci/zadania, koszty gdy zapisane; lokalny SQLite lub zdalne API panelu (tylko odczyt) | Brak (lokalnie) lub logowanie przez przeglądarkę PKCE (zdalnie, tokeny w KWallet) | **Zweryfikowane lokalnie**; API/parser i endpointy PKCE przetestowane, pełne logowanie wymaga Twojego konta |
| **OpenRouter** | Saldo konta, wydatki klucza dzień/tydzień/miesiąc, limit klucza i budżety | Klucz API (klucz zarządzania dla `/credits`) | Zaimplementowane + testy parsera; wymaga klucza |
| **DeepSeek API** | Saldo (`/user/balance`) | Klucz API | Zaimplementowane + testy; wymaga klucza |
| **OpenAI API** | Koszty organizacji (`/v1/organization/costs`) | Klucz Admin API | Zaimplementowane + testy; wymaga klucza |
| **Anthropic API** | Raport kosztów organizacji | Klucz Admin API | Zaimplementowane + testy; wymaga klucza |
| **ChatGPT / Codex** | Okna 5h/tygodniowe, plan, kredyty/pula resetów i czasy resetu + lokalne logi Codex | Logowanie w przeglądarce z Ustawień (PKCE, domyślna przeglądarka systemowa) lub istniejąca sesja Codex CLI (bezpiecznie współdzielona; automatyczne odświeżanie) | Zaimplementowane + testy parsera, odświeżania i blokad; logowanie na żywo wymaga Twojego konta |
| **Claude / Claude Code** | Okna 5h/tygodniowe/Opus/Sonnet + lokalne logi Claude Code | Istniejące logowanie Claude Code (automatyczne odświeżanie OAuth) | Zaimplementowane + testy parsera i odświeżania; wymaga logowania |
| **Google AI Pro / Gemini API** | Brak publicznego API użycia/limitów → jawny stan niedostępny + ręczna subskrypcja | — | Niedostępne z założenia (zweryfikowane) |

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
`scripts/build-packages.sh`. Pliki `PKGBUILD` (Arch) i `.spec` (Fedora) są w
`packaging/`.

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

## Znane ograniczenia 0.2.0

- Aplet Plasma 6 jest instalowany przez CMake i używa API Plasma 6/Kirigami, ale host
  deweloperski nie miał środowiska Plasma 6/KF6, więc aplet nie został uruchomiony
  wewnątrz plasmashell. Samodzielna aplikacja i usługa w tle zostały przetestowane na
  żywo pod X11 (Xvfb) i sesją D-Bus. Wsparcie Wayland opiera się na standardowych
  komponentach Qt 6 / Plasma i nie było testowane na tym hoście.
- Integracje OpenRouter, DeepSeek, OpenAI/Anthropic Admin, Codex i Claude Code są
  zaimplementowane zgodnie z oficjalną dokumentacją i pokryte testami jednostkowymi, ale
  weryfikacja na żywo wymaga odpowiednich danych dostępowych/logowania CLI. Prawdziwe
  logowanie ChatGPT OAuth i endpoint użycia Codex sprawdzono na hoście budowania
  (endpointy osiągalne; operacje wymagające poświadczeń poprawnie odrzuciły fałszywe
  tokeny), natomiast pełne logowanie na Twoim koncie wymaga Twojej przeglądarki.
- Użycie Google AI Pro / Gemini API nie jest publicznie udostępniane; aplikacja pokazuje
  stan niedostępny i pozwala wpisać dane subskrypcji ręcznie.
- Zdalny Hermes przez zwykły HTTP jest dopuszczalny tylko dla localhost lub sieci prywatnej
  (192.168.x.x, 10.x.x.x, 172.16-31.x.x); dla publicznych adresów wymagane jest HTTPS.
- Pełne logowanie do zdalnego Hermesa wymaga zalogowania w przeglądarce do wskazanego panelu;
  testowano endpointy autoryzacji/tokenu na żywym serwerze, ale bez Twojego konta.

## Nowości 0.2.0

- Kreator pierwszego uruchomienia (`--wizard` lub przycisk ✨): wybór usług, ponowne użycie wykrytych logowań CLI, klucze tylko tam gdzie konieczne, instalacja brakujących komponentów, test połączenia i ręczne dane subskrypcji.
- Ujednolicony menedżer dostawców w Ustawieniach: status, metoda autoryzacji, ponowne użycie sesji, klucze w KWallet, instalacja/test/logowanie, zmiana konta, odłączenie i diagnostyka.
- Zdalny Hermes (tylko odczyt): konfigurowalny adres HTTPS (HTTP tylko dla localhost/sieci prywatnej), logowanie przez przeglądarkę z PKCE, automatyczne odświeżanie tokenu, tokeny wyłącznie w KWallet; brak adresów w kodzie i brak kopiowania bazy.
- OpenCode Go: wykrywanie istniejącej autoryzowanej sesji OpenCode CLI; klucz API tylko gdy potrzebny; czytelny komunikat 401.
- Antigravity: wykrywanie `agy` także poza PATH (Snap), instalacja oficjalnego CLI za zgodą bez uprawnień administratora, oficjalne logowanie.
- OpenRouter: bezpieczne pole klucza, odnośnik, walidacja, informacja o zakresie uprawnień.
- Główny widok pokazuje wyłącznie skonfigurowane usługi; kompaktowy nagłówek z ikonami i tooltipami; brak zdublowanych komunikatów; spójne tłumaczenia PL/EN.
- Aplet Plasma 6: działający przycisk ustawień, przypinanie panelu, kompaktowy nagłówek, tylko skonfigurowani dostawcy, paski limitów z resetem, przycisk dodawania dostawcy.

## Licencja

GPL-3.0-or-later. Qt 6 (LGPL-3.0/GPL-3.0), KDE Frameworks/Plasma (LGPL-2.1+), SQLite
(public domain) są zgodne z tą licencją. Zachowaj informacje o licencjach stron trzecich.
