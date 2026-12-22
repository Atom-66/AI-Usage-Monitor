# Analiza integracji dostawców

Dokument opisuje, skąd aplikacja AI Usage Monitor pobiera dane dla każdego dostawcy,
co jest rzeczywiście dostępne, a czego nie ma. Żadna integracja nie jest symulowana;
aplikacja nie przechwytuje haseł, nie używa ciasteczek przeglądarki ani nie pozyskuje
tokenów w nieautoryzowany sposób. Monitor nie wywołuje modeli AI, aby sprawdzić limity,
i nie generuje płatnych zapytań.

Legenda:

- **Zweryfikowane na żywo** — przetestowane z rzeczywistą usługą/CLI na hoście.
- **Zaimplementowane, wymaga danych dostępowych** — oficjalny endpoint i parser
  zaimplementowane i przetestowane jednostkowo na danych przykładowych; w trakcie
  weryfikacji 0.1.0 nie było dostępnych danych uwierzytelniających dla tego dostawcy.
- **Niedostępne z założenia** — brak publicznego lub autoryzowanego interfejsu;
  interfejs pokazuje wyraźny stan „niedostępne” i umożliwia ręczne wpisanie danych
  subskrypcji.

| Dostawca | Autoryzacja | Wykorzystanie / limity | Reset | Informacje o subskrypcji | Koszty / saldo | Częstotliwość | Status 0.1.0 |
|---|---|---|---|---|---|---|---|
| OpenCode Go | Klucz API (`OPENCODE_GO_API_KEY`, plik klucza lub KWallet/Secret Service) | 5-godzinny, tygodniowy i miesięczny % wykorzystania + pozostało | Tak (`resetsAt`) | Cena i odnowienie niedostępne z API — wpis ręczny | Lokalne zużycie tokenów wg modeli; koszt z wpisu ręcznego | Odczyt `GET /zen/go/v1/usage` i `/models`; domyślnie co 5 min | **Zweryfikowane na żywo** |
| OpenRouter | Klucz API (klucz zarządzania/właściciela dla salda konta) | Wydatki klucza (dzień/tydzień/miesiąc), limit klucza, budżety | `limit_reset`, jeśli ustawiony | Brak — wpis ręczny | Saldo konta z `/api/v1/credits`, wydatki z `/api/v1/key` | Odczyt GET co 5 min | **Zaimplementowane, wymaga klucza** |
| Google AI Pro / Gemini | Brak publicznego API | Niedostępne | Nie | Brak — wpis ręczny | Saldo tylko w AI Studio | Brak odpytywania; jawny stan niedostępny | **Niedostępne z założenia** |
| Google Antigravity | Istniejąca sesja CLI (`agy login`) | Współdzielone pule 5-godzinne i tygodniowe: modele Gemini oraz Claude/GPT | Tak (`reset_time`) | Nazwa/status z CLI; cena/odnowienie ręczne | Brak kosztów/salda w CLI | `agy usage --json` (0 tokenów modeli), co 5 min | **Zweryfikowane na żywo** |
| ChatGPT / Codex | Logowanie OAuth w aplikacji przez przeglądarkę systemową (PKCE) lub istniejąca sesja Codex CLI (`~/.codex/auth.json` / `CODEX_HOME`), bezpiecznie współdzielona z CLI | Okna 5-godzinne i tygodniowe, plan, saldo kredytów, czasy resetu; lokalne logi sesji Codex osobno oznaczone | Tak | Typ planu i odnowienie z API, jeśli dostępne; cena ręczna | Saldo kredytów i pula resetów, jeśli podane | `GET` do `/backend-api/wham/usage`; odświeżanie przez oficjalny `/oauth/token` pod blokadą `auth.lock`, zapis atomowy 0600, zachowanie nieznanych pól; nieudane odświeżenie nie zmienia pliku CLI | **Zaimplementowane + testy parsera, odświeżania i blokad; pełne logowanie wymaga Twojego konta** |
| Claude / Claude Code | Istniejąca sesja OAuth Claude Code (`~/.claude/.credentials.json`), odświeżana automatycznie przez oficjalny `/v1/oauth/token` pod blokadą, zapis atomowy | Okna 5-godzinne, tygodniowe, Opus/Sonnet; lokalne logi Claude Code | Tak | Typ planu z pliku sesji; cena/odnowienie ręczne | Limit dodatkowego użycia, jeśli włączony | `GET /api/oauth/usage`; wygasły OAuth odświeżany; klucz API odróżniony od wygasłej sesji; błędy 403/429/5xx nie są zgłaszane jako wygaśnięcie | **Zaimplementowane + testy parsera i odświeżania; wymaga logowania** |
| GitHub Copilot | Osobisty PAT GitHub z uprawnieniem do rozliczeń/planu (`GH_TOKEN` lub plik) | Miesięczne kredyty AI i żądania premium; maksimum limitu nie jest zwracane | Brak resetu z API; widoczny okres miesięczny | Cena/odnowienie ręczne | Kwota rozliczona i wartość cennikowa; tokeny wg modeli | Odczyt oficjalnego API rozliczeń co 5 min | **Zweryfikowane na żywo** |
| DeepSeek API | Klucz API (`DEEPSEEK_API_KEY`) | Brak okien subskrypcji | Nie | Ręcznie | Saldo `GET /user/balance` (CNY/USD) | Odczyt GET co 5 min | **Zaimplementowane, wymaga klucza** |
| OpenAI API | Klucz Admin API (`OPENAI_ADMIN_KEY`) | Brak endpointu użycia dla zwykłego klucza; koszty organizacji | Nie | Ręcznie | Dzienne koszty organizacji `GET /v1/organization/costs` | Wymagany klucz admina | **Zaimplementowane, wymaga klucza** |
| Anthropic API | Klucz Admin API (`ANTHROPIC_ADMIN_KEY`) | Raporty organizacji; zwykłe klucze nie mają dostępu | Nie | Ręcznie | Koszty `GET /v1/organizations/cost_report` | Wymagany klucz admina | **Zaimplementowane, wymaga klucza** |
| Hermes Agent | Lokalne bazy SQLite Hermes (tylko odczyt) lub zdalne API panelu (tylko odczyt) z logowaniem przez przeglądarkę PKCE | Tokeny wg modeli/projektów lub `/api/analytics/usage` (30 dni), `/api/status` | Zdalnie: okres 30 dni; brak okien subskrypcji | Ręcznie | Tokeny, modele, projekty, aktywni agenci/zadania; koszty tylko gdy zapisane | Lokalne odczyty plików lub `GET` do API; tokeny zdalne tylko w KWallet, odświeżanie `/auth/native/refresh`; brak adresów w kodzie | **Lokalnie zweryfikowane na żywo; zdalny parser i przepływ tokenów przetestowane, pełne logowanie zależy od konta** |

Szczegóły techniczne, endpointy i źródła znajdują się w wersji angielskiej:
[`PROVIDER_INTEGRATION.md`](PROVIDER_INTEGRATION.md).

## Kluczowe zasady

- Integracje oparte są wyłącznie na oficjalnych API, istniejących autoryzowanych
  sesjach CLI i lokalnych bazach użytkownika czytanych tylko do odczytu.
- Limity subskrypcji, saldo środków, budżety użytkownika, limity kluczy API i
  rzeczywiste koszty są rozróżniane jako osobne rodzaje danych — nie są sprowadzane do
  jednego procentu.
- Google Antigravity ma osobne pule limitów niż Gemini API i Google AI Pro; nie są one
  utożsamiane.
- ChatGPT/Codex i Claude/Claude Code (plany konsumenckie) są oddzielone od OpenAI API i
  Anthropic API.
- Wykorzystanie raportowane przez Hermesa nie jest dodawane do wykorzystania tego
  samego dostawcy AI — każdy dostawca jest prezentowany osobno.
- Brak danych nigdy nie jest pokazywany jako 0%; interfejs wyświetla wyraźny stan
  „niedostępne” wraz z przyczyną.
- Prognozy wyczerpania limitów są oznaczone jako szacunki.
- Domyślne odświeżanie: 300 s (konfigurowalne, min. 30 s), ręczne odświeżenie z
  ograniczeniem 5 s na dostawcę, rosnące opóźnienie po błędach (do 1800 s).


## Uwagi 0.2.0

- Zdalny Hermes używa wyłącznie żądań GET do `/api/analytics/usage?days=30` i `/api/status`.
- Logowanie: oficjalny przepływ PKCE (`/auth/native/authorize` → lokalny callback → `/auth/native/token`), odświeżanie `/auth/native/refresh`; tokeny trafiają wyłącznie do KWallet/Secret Service.
- Adres serwera konfiguruje użytkownik; w kodzie nie ma żadnego adresu ani kopiowania bazy Hermesa.
- `http://` jest dozwolone tylko dla localhost/sieci prywatnej; publiczne adresy wymagają HTTPS.
