# Instalacja

## Pakiety

Wydania zawierają:

- `ai-usage-monitor-<wersja>-1-x86_64.pkg.tar.zst` — Arch / Garuda / CachyOS / EndeavourOS / Manjaro
- `ai-usage-monitor_<wersja>_amd64.deb` — Debian / Ubuntu / Linux Mint
- `ai-usage-monitor-<wersja>-1.x86_64.rpm` — Fedora / openSUSE / RHEL
- `ai-usage-monitor-<wersja>-Linux.tar.gz` — uniwersalne archiwum binarne
- `ai-usage-monitor-<wersja>-src.tar` — deterministyczny tarball źródeł używany przez `packaging/arch/PKGBUILD` (jego przypięty SHA-256 jest weryfikowany przez workflow wydania)
- `SHA256SUMS` i `SHA256SUMS.sig` — sumy kontrolne podpisane kluczem Ed25519 Atom-66

Jedna komenda na dowolnej obsługiwanej dystrybucji Linuksa (pobiera i weryfikuje najnowsze stabilne wydanie, wybiera natywny pakiet, doinstalowuje zależności, włącza usługę użytkownika i zachowuje dane użytkownika):

```bash
curl -fsSL https://aiusage.atomcode.pl/install.sh | bash
```

Instalator jest publiczny i czytelny pod adresem <https://aiusage.atomcode.pl/install.sh> oraz w [`install.sh`](../install.sh).

Deinstalacja (domyślnie zachowuje konfigurację, historię i cache):

```bash
curl -fsSL https://aiusage.atomcode.pl/install.sh | bash -s -- --uninstall
# lub usuń też konfigurację, historię i cache:
curl -fsSL https://aiusage.atomcode.pl/install.sh | bash -s -- --uninstall --purge
```

Ponowne uruchomienie komendy instalacyjnej wykonuje bezpieczną aktualizację do najnowszego stabilnego wydania bez duplikowania plików ani usług; starsze instalacje spoza menedżera pakietów są migrowane automatycznie. Ręczne pakiety pozostają dostępne i można je przebudować przez `packaging/arch/PKGBUILD` (przypięty SHA-256 źródłowego tarballa wydania `ai-usage-monitor-<wersja>-src.tar`, `arch=('x86_64')`) lub `scripts/build-packages.sh`, który buduje każdy format, dla którego zainstalowane są narzędzia (DEB, RPM, TGZ, Arch przez `makepkg`), i jawnie raportuje brakujące narzędzia (`--dry-run` pokazuje plan, `--strict` kończy się błędem przy brakującym narzędziu).

### Debian / Ubuntu

```bash
sudo apt install ./ai-usage-monitor_0.5.22_amd64.deb
```

Zależności: Qt 6 (Core, DBus, Gui, Network, Qml, Quick, QuickControls2, Sql, Svg,
Widgets) oraz sterownik SQLite Qt. Zalecane: `kwallet6` (bezpieczne przechowywanie
kluczy) i `plasma-workspace` (aplet Plasma 6).

### Fedora

```bash
sudo dnf install ./ai-usage-monitor-0.5.22-1.*.rpm
```

### Ręczne budowanie i instalacja

```bash
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
ctest --test-dir build --output-on-failure
sudo cmake --install build --prefix /usr
```

Prefiks `/usr` jest wymagany, aby usługa aktywacji D-Bus
(`/usr/share/dbus-1/services/io.github.atom66.AIUsageMonitor.service`) znalazła
`/usr/bin/aium-daemon`.

## Aplet KDE Plasma 6

CMake instaluje KPackage w `/usr/share/plasma/plasmoids/io.github.atom66.aiusagemonitor`.

1. Zrestartuj Plasma Shell lub wyloguj się i zaloguj ponownie.
2. Kliknij prawym przyciskiem na panel → **Enter Edit Mode** → **Add Widgets…** →
   znajdź **AI Usage Monitor** → przeciągnij na panel.
3. Kliknij ikonę, aby otworzyć kompaktowy panel. W konfiguracji wybierz, czy procent
   wybranego limitu ma być pokazywany obok ikony, czy pokazywać wartości pozostałe,
   oraz który dostawca/limit ma być widoczny na pasku.
4. Przycisk przypięcia oznacza panel jako przypięty (`Plasmoid.status` aktywny).
5. Aplet pobiera migawkę przez `aium-ctl applet-json`, który pyta usługę przez D-Bus
   sesji (z krótkim limitem czasu) i korzysta z pliku cache, jeśli usługa nie działa.
   Payload zawiera tylko dane potrzebne apletowi (dostawców, progi i tryb pozostałych,
   język aplikacji, czas ostatniej synchronizacji). Aplet nie uruchamia
   bezpośredniego odświeżania przez sieć wewnątrz plasmashell i zwiększa odstępy między
   próbami (60 s → 120 s → 300 s), gdy demon jest niedostępny. Nazwy limitów, etykiety
   wykorzystane/pozostałe na pasku i w dymku oraz daty idą za językiem aplikacji i
   lokalną strefą czasową. Aplet nie łączy się bezpośrednio z API dostawców.

Plasma 6/Kirigami automatycznie obsługuje jasny/ciemny motyw oraz sesje Wayland i X11.

## Samodzielna aplikacja i usługa w tle

Uruchom aplikację z menu lub:

```bash
aium-app
```

Aplikacja tworzy ikonę w zasobniku i kompaktowe okno. Jeśli usługa D-Bus działa, łączy
się z nią; w przeciwnym razie uruchamia monitor w swoim procesie.

Włącz usługę w tle dla użytkownika (zalecane):

```bash
systemctl --user daemon-reload
systemctl --user enable --now ai-usage-monitor-daemon.service
```

Aktywacja D-Bus uruchomi usługę na żądanie, gdy aplet lub `aium-ctl` zapyta o dane.
Automatyczne uruchamianie można też włączyć w Ustawieniach
(`~/.config/autostart/ai-usage-monitor.desktop`).

## Konfiguracja i diagnostyka

- Konfiguracja: `~/.config/ai-usage-monitor/config.json` (bez sekretów; zapis atomowy z
  uprawnieniami tylko dla właściciela, nieprawidłowe wartości są odrzucane; uszkodzony
  plik jest zachowywany jako `config.json.corrupt-<znacznik czasu>`, a domyślne
  ustawienia są wczytywane z ostrzeżeniem w diagnostyce).
- Historia: `~/.local/share/ai-usage-monitor/history.db`.
- Cache migawek: `~/.cache/ai-usage-monitor/snapshot.json` (zapis atomowy, uprawnienia
  tylko dla właściciela).
- Sekrety: KWallet (portfel `kdewallet`, folder `ai-usage-monitor`) lub Secret Service
  (`secret-tool`). Alternatywnie zmienne środowiskowe i istniejące pliki kluczy CLI.
- CLI:

```bash
aium-ctl snapshot --json     # migawka (demon, cache lub bezpośrednio); kompaktowy JSON
aium-ctl snapshot            # ta sama migawka, wcięty JSON
aium-ctl snapshot --json --no-direct
aium-ctl applet-json
aium-ctl snapshot --direct   # odczyt tylko do odczytu: bez zapisu historii/cache/powiadomień
aium-ctl refresh             # odświeżenie przez demona (lub bezpośrednio)
aium-ctl refresh <id>        # odśwież tylko wybranego dostawcę
aium-ctl refresh <id> --direct # pobierz bezpośrednio tylko tego dostawcę
aium-ctl refresh --no-direct
aium-ctl diagnose
aium-ctl setup-info [--direct] # wykryte logowania, ścieżki CLI i podpowiedzi instalacji
aium-ctl history 30          # historia/statystyki JSON (dni 1-3650)
aium-ctl export 30 out.json
aium-ctl providers
aium-ctl settings get        # bieżące ustawienia (bez sekretów)
```

`--json` wybiera kompaktowy jednoliniowy JSON dla każdej komendy JSON; bez niego
wynik jest wcięty, niezależnie od źródła (demon, cache czy tryb bezpośredni).
Nieznane opcje, błędne `days`/ścieżki i nieznane podkomendy `settings` kończą się
kodem 2; błędy wykonania i przekroczenie czasu trybu bezpośredniego kodem 1.

## Uwierzytelnianie dostawców

- **OpenCode Go**: `OPENCODE_GO_API_KEY` w KWallet (Ustawienia → Dostawcy), logowanie w
  przeglądarce **Zaloguj się do OpenCode Go**, zmienna środowiskowa lub `options.keyFile`.
  Istniejąca sesja OpenCode v2 CLI w `~/.local/share/opencode/opencode.db` (lub starsza
  `auth.json`) jest wykrywana tylko do odczytu. Odświeżanie OAuth aplikacji obraca
  tokeny pod `opencode-auth.lock`; adresy konsoli/API muszą używać HTTPS lub
  localhost/sieci prywatnej, bez danych uwierzytelniających w URL.
- **OpenRouter**: `OPENROUTER_API_KEY` (klucz zarządzania/właściciela dla salda).
- **Google Antigravity**: zaloguj się raz przez `agy login`.
- **GitHub Copilot**: `GH_TOKEN` z uprawnieniem do rozliczeń/planu lub token w
  Ustawieniach. Koszty są tylko miesięczne; dzisiaj/tydzień są pokazywane jako
  niedostępne.
- **Hermes Agent**: działa lokalnie bez konfiguracji; opcjonalnie własne ścieżki
  `dbPath`, `projectsDb`, `kanbanDb`. Zdalny Hermes korzysta z podanego adresu panelu i
  logowania przez przeglądarkę PKCE; tokeny pozostają w KWallet.
- **Codex / Claude Code**: zaloguj się w Ustawieniach przyciskiem **Zaloguj / Zaloguj
  ponownie** (otwiera domyślną przeglądarkę systemową; Codex używa oficjalnego PKCE na
  porcie lokalnym, a sesja aplikacji trafia wyłącznie do KWallet/Secret Service) lub
  użyj istniejącej sesji `codex login` / Claude Code. Istniejące sesje CLI zachowują
  rotujące refresh tokeny w miejscu; odświeżanie używa oficjalnych endpointów pod
  blokadą pliku, ponownie odczytuje poświadczenia pod blokadą, zapisuje atomowo z
  uprawnieniami tylko dla właściciela i nie nadpisuje poświadczeń przy błędzie.
  **Zmień konto** rozpoczyna nowe logowanie, **Użyj istniejącej sesji** przejmuje sesję
  CLI, a **Odłącz** usuwa zapisaną sesję (błędy czyszczenia są pokazywane).
- **DeepSeek / OpenAI Admin / Anthropic Admin**: klucz API (dla OpenAI/Anthropic klucz
  admina) w Ustawieniach lub zmiennych środowiskowych.
- **Polityka adresów**: adresy usług i OAuth muszą używać HTTPS; zwykły HTTP jest
  dopuszczalny tylko dla localhost/sieci prywatnej. Dane uwierzytelniające w URL są
  odrzucane, a adres weryfikacji podany przez serwer musi zgadzać się z origin
  skonfigurowanej konsoli.

## Rozwiązywanie problemów

- `aium-ctl diagnose` pokazuje backend sekretów, stan D-Bus, status dostawców, źródło i
  czas migawki; sekrety nigdy nie są drukowane.
- Gdy aplet nie pokazuje danych, uruchom `aium-ctl snapshot --json` i sprawdź
  `systemctl --user status ai-usage-monitor-daemon`.
- CLI Antigravity musi działać w sesji użytkownika (`agy usage --json`).


## Pierwsze uruchomienie

Po instalacji kreator konfiguracji otworzy się automatycznie przy pierwszym uruchomieniu.
Wykrywa istniejące logowania CLI (OpenCode, Antigravity `agy`, Codex, Claude Code), pozwala
wybrać usługi, zainstalować brakujące komponenty jednym przyciskiem, przetestować połączenia
i uzupełnić opcjonalne dane subskrypcji. Można go otworzyć ponownie przez `aium-app --wizard`
lub przycisk ✨. Zdalny Hermes wymaga podania adresu serwera i logowania przez przeglądarkę
(PKCE); tokeny pozostają w KWallet.